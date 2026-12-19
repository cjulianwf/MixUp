#include "FsSaveImport.h"

#include "FsCatalog.h"
#include "FsProfile.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QSet>

#include <cstring>

/* ------------------------------------------------------------------ helpers */

static QByteArray fs_read(const QString &path)
{
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

static bool fs_write(const QString &path, const QByteArray &data)
{
  QFileInfo(path).dir().mkpath(".");
  QFile f(path);
  return f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(data) == data.size();
}

static int fs_u16le(const QByteArray &b, int o)
{
  return static_cast<quint8>(b[o]) | (static_cast<quint8>(b[o + 1]) << 8);
}

static void fs_set_u16le(QByteArray &b, int o, int v)
{
  b[o] = static_cast<char>(v & 0xFF);
  b[o + 1] = static_cast<char>((v >> 8) & 0xFF);
}

/* Game ID from a GameCube/Wii disc image ("GNNE01"), or empty */
static QString fs_disc_id(const QString &path)
{
  QFile f(path);
  const QString ext = QFileInfo(path).suffix().toLower();
  qint64 offset = -1;

  if (ext == "iso" || ext == "gcm")
    offset = 0;
  else if (ext == "rvz" || ext == "wia")
    offset = 0x58; /* the disc header kept in the WIA/RVZ file header */
  else if (ext == "ciso")
    offset = 0x8000;
  else if (ext == "wbfs")
    offset = 0x200;
  if (offset < 0 || !f.open(QIODevice::ReadOnly) || !f.seek(offset))
    return QString();

  const QByteArray id = f.read(6);
  for (char c : id)
    if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')))
      return QString();
  return QString::fromLatin1(id);
}

/* ----------------------------------------------------------------- GameCube */

#define FS_GCI_DENTRY 0x40
#define FS_GC_BLOCK 0x2000

static void fs_swap_pair(QByteArray &b, int o)
{
  const char t = b[o];
  b[o] = b[o + 1];
  b[o + 1] = t;
}

/* A .gci, or a .gcs/.sav (GameShark / Action Replay) turned into one, the
 * same way Dolphin's memory card manager imports them */
static QByteArray fs_to_gci(const QByteArray &raw, const QString &ext, QString *why)
{
  int offset = 0;
  bool swapped = false;

  if (ext == "gcs")
  {
    if (!raw.startsWith("GCSAVE"))
      return *why = "not a GameShark .gcs file", QByteArray();
    offset = 0x110;
  }
  else if (ext == "sav")
  {
    offset = 0x80;
    swapped = true;
  }

  QByteArray gci = raw.mid(offset);
  if (gci.size() < FS_GCI_DENTRY + FS_GC_BLOCK)
    return *why = "too small to be a GameCube save", QByteArray();

  if (swapped)
  {
    /* MaxDrive/Action Replay .sav files keep some entry fields byte-swapped
     * (Dolphin: ByteswapDEntrySavHeader) */
    for (int o : { 0x06, 0x2C, 0x2E, 0x30, 0x32, 0x34, 0x36, 0x38, 0x3A, 0x3C, 0x3E })
      fs_swap_pair(gci, o);
  }

  if (ext == "gcs")
  {
    /* A .gcs always says "1 block" in its entry (Dolphin: ReadSavefileInternalGCS):
     * the real count comes from the file size */
    const int dataSize = gci.size() - FS_GCI_DENTRY;
    if (dataSize % FS_GC_BLOCK != 0)
      return *why = "its size doesn't match a GameCube save", QByteArray();
    const int count = dataSize / FS_GC_BLOCK;
    gci[0x38] = static_cast<char>((count >> 8) & 0xFF);
    gci[0x39] = static_cast<char>(count & 0xFF);
  }

  const int blocks = (static_cast<quint8>(gci[0x38]) << 8) | static_cast<quint8>(gci[0x39]);
  if (blocks < 1 || gci.size() < FS_GCI_DENTRY + blocks * FS_GC_BLOCK)
    return *why = "its size doesn't match a GameCube save", QByteArray();
  return gci.left(FS_GCI_DENTRY + blocks * FS_GC_BLOCK);
}

static QString fs_gc_region(char c)
{
  if (c == 'J')
    return "JAP";
  if (c == 'E')
    return "USA";
  return "EUR";
}

static bool fs_import_gc(const QString &baseDir, const QString &path, bool restoreOnly, bool *skipped,
  QString *gameCode, QString *why)
{
  const QString ext = QFileInfo(path).suffix().toLower();
  const QByteArray gci = fs_to_gci(fs_read(path), ext, why);
  if (gci.isEmpty())
    return false;

  const QString code = QString::fromLatin1(gci.left(4));
  const QString maker = QString::fromLatin1(gci.mid(4, 2));
  const QByteArray fileName = gci.mid(0x08, 32);
  QString name = QString::fromLatin1(fileName.left(fileName.indexOf('\0') < 0 ? 32 : fileName.indexOf('\0')));
  for (QChar &ch : name)
    if (!ch.isLetterOrNumber() && ch != '-' && ch != '_' && ch != '.')
      ch = '_';

  const QString dir = baseDir + "/save/User/GC/" + fs_gc_region(gci[3]) + "/Card A";
  const QString dst = QString("%1/%2-%3-%4.gci").arg(dir, maker, code, name);
  *gameCode = code;
  if (restoreOnly && QFile::exists(dst))
    return *skipped = true, true;
  /* Exactly this save is on the card already: nothing changes for the game */
  if (QFile::exists(dst) && fs_read(dst) == gci)
    return *skipped = true, true;
  QDir().mkpath(dir);

  /* Same save already on the card (same game, maker and save name): replace it */
  const QFileInfoList existing = QDir(dir).entryInfoList({ "*.gci" }, QDir::Files);
  for (const QFileInfo &f : existing)
  {
    const QByteArray other = fs_read(f.absoluteFilePath());
    if (other.size() >= FS_GCI_DENTRY && other.left(6) == gci.left(6) &&
        other.mid(0x08, 32) == fileName)
      QFile::rename(f.absoluteFilePath(), f.absoluteFilePath() + ".bak");
  }

  if (!fs_write(dst, gci))
    return *why = "could not write to " + QDir::toNativeSeparators(dir), false;
  return true;
}

/* ---------------------------------------------------------------------- Wii */

static bool fs_is_wii_title(const QString &name)
{
  if (name.size() != 8)
    return false;
  for (QChar c : name)
    if (!c.isDigit() && !(c.toLower() >= 'a' && c.toLower() <= 'f'))
      return false;
  return true;
}

static bool fs_copy_dir(const QString &from, const QString &to)
{
  QDir().mkpath(to);
  QDirIterator it(from, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
  while (it.hasNext())
  {
    const QString src = it.next();
    const QString dst = to + "/" + QDir(from).relativeFilePath(src);
    QDir().mkpath(QFileInfo(dst).absolutePath());
    QFile::remove(dst);
    if (!QFile::copy(src, dst))
      return false;
  }
  return true;
}

/* A Wii save folder as Dolphin keeps it: <title>/data/banner.bin ... */
static bool fs_import_wii(const QString &baseDir, const QString &folder, bool restoreOnly, bool *skipped,
  QString *gameCode, QString *why)
{
  /* The folder name is the game code in hex: 52534245 = "RSBE" */
  const QString title = QFileInfo(folder).fileName().toLower();
  const QString dst = baseDir + "/save/User/Wii/title/00010000/" + title;
  const bool hasData = QFileInfo(folder + "/data").isDir();

  if (!hasData && !QFile::exists(folder + "/banner.bin"))
    return *why = "no banner.bin or data folder inside", false;
  *gameCode = QString::fromLatin1(QByteArray::fromHex(title.toLatin1()));
  if (restoreOnly && QFileInfo(dst).exists())
    return *skipped = true, true;
  if (QFileInfo(dst).exists())
    QDir(dst).rename(dst, dst + ".bak-" + QDateTime::currentDateTime().toString("yyyyMMdd-hhmmss"));
  if (!fs_copy_dir(folder, hasData ? dst : dst + "/data"))
    return *why = "could not copy it to " + QDir::toNativeSeparators(dst), false;

  return true;
}

/* ---------------------------------------------------------------- Dreamcast */

#define FS_VMU_SIZE 131072
#define FS_VMU_FAT 254
#define FS_VMU_DIR_FIRST 253
#define FS_VMU_DIR_LAST 241
#define FS_VMU_USER_BLOCKS 200
#define FS_VMU_FREE 0xFFFC
#define FS_VMU_END 0xFFFA

struct FsVmuSave
{
  QByteArray entry; /* 32-byte directory entry */
  QByteArray data;  /* whole 512-byte blocks */
};

static int fs_fat(const QByteArray &vmu, int blk) { return fs_u16le(vmu, FS_VMU_FAT * 512 + blk * 2); }
static void fs_set_fat(QByteArray &vmu, int blk, int v) { fs_set_u16le(vmu, FS_VMU_FAT * 512 + blk * 2, v); }

static QList<int> fs_vmu_entries()
{
  QList<int> offsets;
  for (int blk = FS_VMU_DIR_FIRST; blk >= FS_VMU_DIR_LAST; blk--)
    for (int n = 0; n < 16; n++)
      offsets << blk * 512 + n * 32;
  return offsets;
}

static QByteArray fs_vmu_name(const QByteArray &entry) { return entry.mid(4, 12); }

static void fs_vmu_remove(QByteArray &vmu, int entryOffset)
{
  int blk = fs_u16le(vmu, entryOffset + 2);
  for (int guard = 0; blk < FS_VMU_USER_BLOCKS && guard < 256; guard++)
  {
    const int next = fs_fat(vmu, blk);
    fs_set_fat(vmu, blk, FS_VMU_FREE);
    memset(vmu.data() + blk * 512, 0, 512);
    if (next == FS_VMU_END)
      break;
    blk = next;
  }
  memset(vmu.data() + entryOffset, 0, 32);
}

static quint8 fs_bcd(int v) { return static_cast<quint8>(((v / 10) << 4) | (v % 10)); }

static bool fs_read_vmi(const QString &vmiPath, FsVmuSave *save, QString *why)
{
  const QByteArray vmi = fs_read(vmiPath);
  if (vmi.size() < 108)
    return *why = "not a valid .vmi file", false;

  const QString resource = QString::fromLatin1(vmi.mid(0x50, 8)).remove(QChar('\0')).trimmed();
  QString vmsPath;
  for (const QFileInfo &f : QFileInfo(vmiPath).dir().entryInfoList(QDir::Files))
    if (f.fileName().compare(resource + ".vms", Qt::CaseInsensitive) == 0)
      vmsPath = f.absoluteFilePath();
  if (vmsPath.isEmpty())
    return *why = QString("its %1.VMS file isn't next to it").arg(resource), false;

  const QByteArray vms = fs_read(vmsPath);
  const int mode = fs_u16le(vmi, 0x64);
  const int blocks = (vms.size() + 511) / 512;
  QByteArray e(32, '\0');

  e[0] = static_cast<char>((mode & 2) ? 0xCC : 0x33);
  e[1] = static_cast<char>((mode & 1) ? 0xFF : 0x00);
  e.replace(4, 12, vmi.mid(0x58, 12));
  const int year = fs_u16le(vmi, 0x44);
  e[0x10] = static_cast<char>(fs_bcd(year / 100));
  e[0x11] = static_cast<char>(fs_bcd(year % 100));
  for (int i = 0; i < 6; i++)
    e[0x12 + i] = static_cast<char>(fs_bcd(static_cast<quint8>(vmi[0x46 + i])));
  fs_set_u16le(e, 0x18, blocks);

  save->entry = e;
  save->data = vms;
  save->data.resize(blocks * 512);
  return true;
}

static bool fs_read_dci(const QString &path, FsVmuSave *save, QString *why)
{
  const QByteArray raw = fs_read(path);
  if (raw.size() < 32 + 512)
    return *why = "too small to be a .dci save", false;

  save->entry = raw.left(32);
  const int blocks = fs_u16le(save->entry, 0x18);
  save->data = QByteArray(blocks * 512, '\0');
  const int len = qMin(save->data.size(), static_cast<int>(raw.size() - 32));
  /* .dci keeps each group of 4 bytes reversed */
  for (int i = 0; i < len; i++)
    save->data[i] = raw[32 + (i & ~3) + 3 - (i & 3)];
  return true;
}

static bool fs_read_card(const QString &path, QList<FsVmuSave> *saves, QString *why)
{
  const QByteArray card = fs_read(path);
  if (card.size() != FS_VMU_SIZE)
    return *why = "not a 128 KB memory card image", false;

  for (int o : fs_vmu_entries())
  {
    if (card[o] == 0)
      continue;
    FsVmuSave s;
    const int blocks = fs_u16le(card, o + 0x18);
    int blk = fs_u16le(card, o + 2);

    s.entry = card.mid(o, 32);
    for (int i = 0; i < blocks; i++)
    {
      if (blk >= 256)
        return *why = "the card image is damaged", false;
      s.data += card.mid(blk * 512, 512);
      blk = fs_fat(card, blk);
    }
    saves->append(s);
  }
  return true;
}

static bool fs_vmu_add(QByteArray &vmu, FsVmuSave save, QString *why)
{
  QByteArray &e = save.entry;
  if (static_cast<quint8>(e[0]) == 0xCC)
    return *why = "it's a VMU mini-game, not a save", false;
  e[0] = 0x33;
  fs_set_u16le(e, 0x1A, 0);
  const int blocks = fs_u16le(e, 0x18);
  if (blocks < 1 || blocks > FS_VMU_USER_BLOCKS || save.data.size() < blocks * 512)
    return *why = "its size is wrong", false;

  /* Replace an older save with the same name */
  for (int o : fs_vmu_entries())
    if (vmu[o] != 0 && fs_vmu_name(vmu.mid(o, 32)) == fs_vmu_name(e))
      fs_vmu_remove(vmu, o);

  QList<int> freeBlocks;
  for (int b = FS_VMU_USER_BLOCKS - 1; b >= 0; b--)
    if (fs_fat(vmu, b) == FS_VMU_FREE)
      freeBlocks << b;
  if (freeBlocks.size() < blocks)
    return *why = QString("the memory card is full (needs %1 blocks, %2 free)").arg(blocks).arg(freeBlocks.size()), false;

  int slot = -1;
  for (int o : fs_vmu_entries())
    if (vmu[o] == 0)
    {
      slot = o;
      break;
    }
  if (slot < 0)
    return *why = "the memory card's file list is full", false;

  for (int i = 0; i < blocks; i++)
  {
    const int blk = freeBlocks[i];
    memcpy(vmu.data() + blk * 512, save.data.constData() + i * 512, 512);
    fs_set_fat(vmu, blk, i == blocks - 1 ? FS_VMU_END : freeBlocks[i + 1]);
  }
  fs_set_u16le(e, 2, freeBlocks[0]);
  memcpy(vmu.data() + slot, e.constData(), 32);
  return true;
}

/* ---------------------------------------------------------------------- N64 */

/* mupen64plus-next's save memory, as in RetroArch .srm files */
#define FS_N64_EEP 0
#define FS_N64_EEP_MAX 0x800
#define FS_N64_MPK 0x800
#define FS_N64_MPK_SIZE 0x8000
#define FS_N64_SRA 0x20800
#define FS_N64_SRA_SIZE 0x8000
#define FS_N64_FLA 0x28800
#define FS_N64_FLA_SIZE 0x20000
#define FS_N64_TOTAL 0x48800

/* An empty controller pak, as mupen64plus's format_mempak() */
static void fs_format_mempak(QByteArray &m, int o)
{
  memset(m.data() + o, 0, FS_N64_MPK_SIZE);
  quint8 id[32];
  for (int i = 0; i < 24; i++)
    id[i] = static_cast<quint8>(QRandomGenerator::global()->bounded(256));
  id[24] = 0x00; id[25] = 0x01; id[26] = 0x01; id[27] = 0x00;
  int sum = 0;
  for (int i = 0; i < 28; i += 2)
    sum = (sum + ((id[i] << 8) | id[i + 1])) & 0xFFFF;
  const int isum = (0xFFF2 - sum) & 0xFFFF;
  id[28] = static_cast<quint8>(sum >> 8); id[29] = static_cast<quint8>(sum & 0xFF);
  id[30] = static_cast<quint8>(isum >> 8); id[31] = static_cast<quint8>(isum & 0xFF);
  for (int slot : { 1, 3, 4, 6 })
    memcpy(m.data() + o + slot * 32, id, 32);
  const int page1 = o + 256;
  int tsum = 0;
  for (int i = 5; i < 128; i++)
  {
    m[page1 + 2 * i] = 0x00;
    m[page1 + 2 * i + 1] = 0x03;
    tsum += 3;
  }
  m[page1 + 1] = static_cast<char>(tsum & 0xFF);
  memcpy(m.data() + o + 512, m.constData() + page1, 256);
}

static QByteArray fs_swap32(const QByteArray &b)
{
  QByteArray r = b;
  for (int i = 0; i + 3 < b.size(); i += 4)
    for (int k = 0; k < 4; k++)
      r[i + k] = b[i + 3 - k];
  return r;
}

static bool fs_import_n64(const QString &baseDir, const QString &path, const FsRom &rom, bool restoreOnly,
  bool *skipped, QString *why)
{
  const QString ext = QFileInfo(path).suffix().toLower();
  const QString out = baseDir + "/save/" + QFileInfo(rom.path).completeBaseName() + ".sav";
  if (restoreOnly && QFile::exists(out))
    return *skipped = true, true;
  QByteArray data = fs_read(path);
  QByteArray mem = fs_read(out);

  if (mem.size() != FS_N64_TOTAL)
  {
    mem = QByteArray(FS_N64_TOTAL, static_cast<char>(0xFF));
    for (int p = 0; p < 4; p++)
      fs_format_mempak(mem, FS_N64_MPK + p * FS_N64_MPK_SIZE);
  }

  if (ext == "eep")
  {
    if (data.size() > FS_N64_EEP_MAX)
      return *why = "an .eep save can't be bigger than 2 KB", false;
    mem.replace(FS_N64_EEP, data.size(), data);
  }
  else if (ext == "mpk" || ext == "mpk1")
  {
    if (data.size() < FS_N64_MPK_SIZE)
      return *why = "an .mpk save must be 32 KB", false;
    mem.replace(FS_N64_MPK, FS_N64_MPK_SIZE, data.left(FS_N64_MPK_SIZE));
  }
  else if (ext == "sra" || ext == "fla")
  {
    const int off = ext == "sra" ? FS_N64_SRA : FS_N64_FLA;
    const int max = ext == "sra" ? FS_N64_SRA_SIZE : FS_N64_FLA_SIZE;
    if (data.size() > max)
      return *why = QString("an .%1 save can't be bigger than %2 KB").arg(ext).arg(max / 1024), false;
    /* Project64 keeps these byte-swapped; RetroArch's come as .srm */
    data = fs_swap32(data);
    mem.replace(off, data.size(), data);
  }
  else /* srm, or a .sav already in this format */
  {
    if (data.size() != FS_N64_TOTAL)
      return *why = "not a RetroArch N64 save (should be 296 KB)", false;
    mem = data;
  }

  /* The game's save holds exactly this already: nothing changes */
  if (QFile::exists(out) && fs_read(out) == mem)
    return *skipped = true, true;
  if (QFile::exists(out))
  {
    QFile::remove(out + ".bak");
    QFile::rename(out, out + ".bak");
  }
  if (!fs_write(out, mem))
    return *why = "could not write " + QDir::toNativeSeparators(out), false;
  return true;
}

/* ------------------------------------------------------------------- driver */

static const char *const fs_saves_readme =
  "Drop game saves here\n"
  "====================\n\n"
  "Put save files (or folders) in the folder for their console (GameCube, Wii,\n"
  "Nintendo 64, Dreamcast) and start Mix-Up; a save dropped right in this folder\n"
  "is moved into its console folder by itself. Each one is added to the right\n"
  "place by itself. Leave them here: if a save goes missing (for\n"
  "example in a new Mix-Up folder) it is put back, without undoing progress\n"
  "saved since. applied.txt lists the saves already added.\n"
  "The Log page says what was added, or why a file was skipped.\n\n"
  "GameCube   .gci  .gcs  .sav\n"
  "Wii        an unpacked save folder named with 8 letters/digits, e.g. 52534245\n"
  "           (a data.bin from an SD card can't be read: import it with the\n"
  "           Dolphin emulator first, then copy the folder it makes)\n"
  "Dreamcast  .dci, .vmi with its .vms, or a whole memory card .vmu / .bin\n"
  "           (all Dreamcast games share one memory card)\n"
  "N64        .eep  .sra  .fla  .mpk  .srm\n"
  "           Name an N64 save like the game, e.g. \"Super Smash Bros. (USA).eep\",\n"
  "           so Mix-Up knows which game it's for.\n\n"
  "Unzip .zip downloads first. Never run an .exe that comes with a save.\n\n"
  "A game that gets a new save does its menu setup once more (play to character\n"
  "select and press F9), because its menus may look different now. What it\n"
  "learned about who wins is kept, and the old menu setup is kept in profiles as\n"
  ".before-save files. A save that's already there changes nothing.\n";

static void fs_reset_menus(const FsRom &rom, QStringList *log)
{
  FsProfile profile;
  QString state = rom.profilePath;

  if (state.endsWith(".json", Qt::CaseInsensitive))
    state.chop(5);
  /* Kept, not deleted: renaming the .before-save files back undoes this */
  if (QFile::exists(state + ".state"))
  {
    QFile::remove(state + ".state.before-save");
    QFile::rename(state + ".state", state + ".state.before-save");
  }

  if (profile.load(rom.profilePath) && profile.hasMacro)
  {
    QFile::remove(rom.profilePath + ".before-save");
    QFile::copy(rom.profilePath, rom.profilePath + ".before-save");
    profile.hasMacro = false;
    profile.macro.clear();
    profile.macroEnd = 0;
    profile.save(rom.profilePath);
    log->append(QString("saves: %1 will ask for its menu setup again (F9 at character select); "
                        "the old menu setup is kept as .before-save files in profiles").arg(rom.name));
  }
}

/* Content hash of a save file, or of every file in a save folder */
static QString fs_save_hash(const QFileInfo &f)
{
  QCryptographicHash h(QCryptographicHash::Sha1);

  if (f.isDir())
  {
    QStringList files;
    QDirIterator it(f.absoluteFilePath(), QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
      files << it.next();
    files.sort();
    for (const QString &p : files)
    {
      h.addData(QDir(f.absoluteFilePath()).relativeFilePath(p).toUtf8());
      h.addData(fs_read(p));
    }
  }
  else
    h.addData(fs_read(f.absoluteFilePath()));
  return QString::fromLatin1(h.result().toHex());
}

QStringList fs_import_saves(const QString &baseDir, const QVector<FsRom> &roms)
{
  const QString savesDir = baseDir + "/saves";
  const QString ledgerPath = savesDir + "/applied.txt";
  QStringList log;
  QSet<int> reset;

  QDir().mkpath(savesDir);
  {
    QByteArray text(fs_saves_readme);
#ifdef Q_OS_WIN
    text.replace("\n", "\r\n");
#endif
    if (fs_read(savesDir + "/README.txt") != text)
      fs_write(savesDir + "/README.txt", text);
  }

  /* Saves added before are listed in applied.txt, by content */
  QSet<QString> known;
  for (const QByteArray &line : fs_read(ledgerPath).split('\n'))
    if (line.trimmed().size() >= 40)
      known.insert(QString::fromLatin1(line.trimmed().left(40)));
  const int knownBefore = known.size();

  /* An older build moved saves into saves/imported: put them back. They were
   * added already, so they don't reset any game's setup. */
  const QString oldDir = savesDir + "/imported";
  if (QFileInfo(oldDir).isDir())
  {
    for (const QFileInfo &f : QDir(oldDir).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot))
    {
      known.insert(fs_save_hash(f));
      const QString dst = savesDir + "/" + f.fileName();
      if (QFileInfo::exists(dst))
        continue;
      QDir().rename(f.absoluteFilePath(), dst);
    }
    QDir(oldDir).removeRecursively();
    log << "saves: moved the saves from saves\\imported back into saves";
  }

  /* Game IDs of the GameCube/Wii games, to know whose save is whose */
  QHash<QString, int> byCode;
  for (int i = 0; i < roms.size(); i++)
    if (roms[i].core == "dolphin")
    {
      const QString id = fs_disc_id(roms[i].path);
      if (!id.isEmpty())
        byCode.insert(id.left(4), i);
    }

  /* Dreamcast saves all go on one card, written once at the end */
  const QString vmuPath = baseDir + "/system/dc/vmu_save_A1.bin";
  QByteArray vmu;
  bool vmuChanged = false;
  bool vmuNew = false;
  auto card = [&]() -> QByteArray & {
    if (vmu.isEmpty())
    {
      vmu = fs_read(vmuPath);
      if (vmu.size() != FS_VMU_SIZE)
        vmu = fs_read(":/mixup/blank_vmu.bin");
    }
    return vmu;
  };

  QList<QFileInfo> items;
  QDirIterator it(savesDir, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
  while (it.hasNext())
  {
    it.next();
    const QFileInfo f = it.fileInfo();
    const QString rel = QDir(savesDir).relativeFilePath(f.absoluteFilePath());
    if (rel.compare("README.txt", Qt::CaseInsensitive) == 0 || rel.compare("applied.txt", Qt::CaseInsensitive) == 0)
      continue;
    /* Files inside a Wii save folder belong to it */
    bool insideWii = false;
    for (const QString &part : rel.split('/').mid(0, rel.count('/')))
      insideWii |= fs_is_wii_title(part);
    if (!insideWii)
      items << f;
  }

  for (const QFileInfo &f : items)
  {
    const QString path = f.absoluteFilePath();
    const QString ext = f.suffix().toLower();
    QString why;
    QString code;
    QString what;
    int game = -1;
    bool ok = false;
    bool skipped = false;
    bool isSave = true;
    const QString hash = fs_save_hash(f);
    /* A save added before is only put back if it has gone missing (a new
     * Mix-Up folder, say). It doesn't overwrite progress saved since. */
    const bool restoreOnly = known.contains(hash);

    if (f.isDir())
    {
      if (!fs_is_wii_title(f.fileName()))
        continue;
      ok = fs_import_wii(baseDir, path, restoreOnly, &skipped, &code, &why);
      what = QString("Wii save %1 (%2)").arg(f.fileName(), code);
      game = byCode.value(code, -1);
    }
    else if (ext == "gci" || ext == "gcs" ||
             (ext == "sav" && fs_read(path).startsWith("DATELGC_SAVE")))
    {
      ok = fs_import_gc(baseDir, path, restoreOnly, &skipped, &code, &why);
      what = QString("GameCube save %1 (%2)").arg(f.fileName(), code);
      game = byCode.value(code, -1);
    }
    else if (ext == "dci" || ext == "vmi" || ext == "vmu" ||
             (ext == "bin" && f.size() == FS_VMU_SIZE))
    {
      QList<FsVmuSave> saves;
      FsVmuSave one;
      if (ext == "dci")
        ok = fs_read_dci(path, &one, &why), saves << one;
      else if (ext == "vmi")
        ok = fs_read_vmi(path, &one, &why), saves << one;
      else
        ok = fs_read_card(path, &saves, &why);
      if (ok)
      {
        QByteArray &vm = card();
        skipped = true;
        for (const FsVmuSave &s : saves)
        {
          QString err;
          const QString name = QString::fromLatin1(fs_vmu_name(s.entry)).remove(QChar('\0')).trimmed();
          bool present = false;
          for (int o : fs_vmu_entries())
            present |= vm[o] != 0 && fs_vmu_name(vm.mid(o, 32)) == fs_vmu_name(s.entry);
          if (restoreOnly && present)
            continue;
          if (fs_vmu_add(vm, s, &err))
          {
            vmuChanged = true;
            vmuNew |= !restoreOnly;
            skipped = false;
            log << QString("saves: Dreamcast save %1 %2 the memory card")
                     .arg(name, restoreOnly ? "put back on" : "added to");
          }
          else
            log << QString("saves: Dreamcast save %1 from %2 skipped: %3").arg(name, f.fileName(), err);
        }
        what.clear(); /* logged per save above */
      }
    }
    else if (ext == "eep" || ext == "sra" || ext == "fla" || ext == "mpk" || ext == "mpk1" ||
             ext == "srm" || ext == "sav")
    {
      /* Which N64 game: the save is named like the game or its file */
      const QString key = fs_match_key(f.completeBaseName());
      for (int i = 0; i < roms.size(); i++)
        if (roms[i].core == "mupen64plus" &&
            (fs_match_key(QFileInfo(roms[i].path).completeBaseName()) == key ||
             fs_match_key(roms[i].name) == key))
          game = i;
      if (game < 0)
      {
        log << QString("saves: %1 skipped: no N64 game in roms has that name. Rename the save "
                       "like the game's file, e.g. \"Super Smash Bros. (USA).%2\"").arg(f.fileName(), ext);
        continue;
      }
      ok = fs_import_n64(baseDir, path, roms[game], restoreOnly, &skipped, &why);
      what = QString("N64 save %1 for %2").arg(f.fileName(), roms[game].name);
    }
    else if (f.fileName().compare("data.bin", Qt::CaseInsensitive) == 0)
    {
      log << QString("saves: %1 skipped: a Wii data.bin must be imported with the Dolphin "
                     "emulator first (see saves\\README.txt)").arg(QDir::toNativeSeparators(path));
      continue;
    }
    else if (ext == "zip" || ext == "rar" || ext == "7z")
    {
      log << QString("saves: %1 skipped: unzip it first").arg(f.fileName());
      continue;
    }
    else
      isSave = false;

    if (!isSave)
      continue;
    if (!ok)
    {
      log << QString("saves: %1 skipped: %2").arg(f.fileName(), why);
      continue;
    }
    known.insert(hash);
    if (skipped)
      continue;
    if (!what.isEmpty())
      log << QString("saves: %1 %2").arg(what, restoreOnly ? "was missing and has been put back" : "added");
    /* Only a save that is new to Mix-Up changes how the game's menus look */
    if (!restoreOnly && game >= 0)
      reset.insert(game);
  }

  if (vmuChanged)
  {
    if (QFile::exists(vmuPath))
    {
      QFile::remove(vmuPath + ".bak");
      QFile::copy(vmuPath, vmuPath + ".bak");
    }
    if (fs_write(vmuPath, vmu))
    {
      /* Every Dreamcast game reads this card */
      if (vmuNew)
        for (int i = 0; i < roms.size(); i++)
          if (roms[i].core == "flycast")
            reset.insert(i);
    }
    else
      log << "saves: could not write " + QDir::toNativeSeparators(vmuPath);
  }

  if (known.size() != knownBefore || !QFile::exists(ledgerPath))
  {
    QStringList lines = QStringList(known.begin(), known.end());
    lines.sort();
    fs_write(ledgerPath, (lines.join("\n") + "\n").toLatin1());
  }

  for (int i : reset)
    fs_reset_menus(roms[i], &log);
  return log;
}
