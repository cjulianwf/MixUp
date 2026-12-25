#include "FsLibrary.h"
#include "FsCatalog.h"

#include <algorithm>

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QHash>
#include <QRegularExpression>
#include <QSet>

#if defined(Q_OS_WIN)
#define FS_CORE_EXT ".dll"
#elif defined(Q_OS_MACOS)
#define FS_CORE_EXT ".dylib"
#else
#define FS_CORE_EXT ".so"
#endif

static const QMap<QString, QString> &extensionCores()
{
  /* The core a file of this type goes to when nothing else tells (see
   * fs_core_for_file: the console folder it sits in, or what is on the disc,
   * decides between consoles that share a file type) */
  static const QMap<QString, QString> map = {
    { "rvz", "dolphin" },  { "iso", "dolphin" },  { "gcm", "dolphin" },
    { "gcz", "dolphin" },  { "ciso", "dolphin" }, { "wbfs", "dolphin" },
    { "z64", "mupen64plus" }, { "n64", "mupen64plus" }, { "v64", "mupen64plus" },
    { "gba", "mgba" },
    /* Dreamcast, through Flycast (the core derailleur ships for Sonic Shuffle) */
    { "chd", "flycast" }, { "cdi", "flycast" }, { "gdi", "flycast" },
    /* PlayStation, through SwanStation (swanstation_libretro). Its file types
     * from its retro_get_system_info: cue bin img chd pbp ecm m3u */
    { "cue", "swanstation" }, { "bin", "swanstation" }, { "img", "swanstation" },
    { "pbp", "swanstation" }, { "ecm", "swanstation" }, { "m3u", "swanstation" },
    /* PlayStation 2, through LRPS2 (pcsx2_libretro). Its file types: elf iso
     * ciso cue gz chd cso zso m3u */
    { "cso", "pcsx2" }, { "zso", "pcsx2" }, { "gz", "pcsx2" },
  };
  return map;
}

QString fs_core_for_extension(const QString &ext)
{
  return extensionCores().value(ext.toLower());
}

QString fs_core_file(const QString &coresDir, const QString &core)
{
  static const QMap<QString, QString> names = {
    { "dolphin", "dolphin_libretro" },
    { "mupen64plus", "mupen64plus_next_libretro" },
    { "mgba", "mgba_libretro" },
    { "flycast", "flycast_libretro" },
    { "swanstation", "swanstation_libretro" },
    /* LRPS2's file is still called pcsx2_libretro */
    { "pcsx2", "pcsx2_libretro" },
  };
  const QString exact =
    QDir(coresDir).absoluteFilePath(names.value(core, core + "_libretro") + FS_CORE_EXT);

  if (QFile::exists(exact))
    return exact;

  /* Different build names (e.g. "mupen64plus_libretro") are fine too */
  const QStringList found = QDir(coresDir).entryList(
    QStringList() << ("*" + core + "*" FS_CORE_EXT), QDir::Files, QDir::Name);

  return found.isEmpty() ? exact : QDir(coresDir).absoluteFilePath(found.first());
}

QString fs_core_for_system(const QString &system)
{
  if (system == QLatin1String("GameCube") || system == QLatin1String("Wii"))
    return "dolphin";
  if (system == QLatin1String("Nintendo 64"))
    return "mupen64plus";
  if (system == QLatin1String("Dreamcast"))
    return "flycast";
  if (system == QLatin1String("PlayStation"))
    return "swanstation";
  if (system == QLatin1String("PlayStation 2"))
    return "pcsx2";
  return QString();
}

QString fs_system_for_core(const QString &core)
{
  if (core == QLatin1String("dolphin"))
    return "GameCube / Wii";
  if (core == QLatin1String("mupen64plus"))
    return "Nintendo 64";
  if (core == QLatin1String("flycast"))
    return "Dreamcast";
  if (core == QLatin1String("swanstation"))
    return "PlayStation";
  if (core == QLatin1String("pcsx2"))
    return "PlayStation 2";
  return QString();
}

/* ------------------------------------------------- which console a disc is */

/* The console folder a file sits in, anywhere below roms ("roms\PlayStation 2\
 * Tekken 4.iso" or "roms\PS2\Tekken 4\Tekken 4.iso"), as a core, or empty */
static QString fs_core_for_folder(const QString &path)
{
  const QStringList parts = QDir::fromNativeSeparators(QFileInfo(path).absolutePath()).split('/');
  for (int i = parts.size() - 1; i >= 0; i--)
  {
    const QString d = parts[i].toLower().remove(' ').remove('-').remove('_');
    if (d == "playstation2" || d == "ps2" || d == "sonyplaystation2")
      return "pcsx2";
    if (d == "playstation" || d == "playstation1" || d == "ps1" || d == "psx" || d == "psone" ||
        d == "sonyplaystation")
      return "swanstation";
    if (d == "dreamcast")
      return "flycast";
    if (d == "gamecube" || d == "wii" || d == "gc")
      return "dolphin";
    if (d == "nintendo64" || d == "n64")
      return "mupen64plus";
    if (d == "roms")
      break; /* nothing above roms counts */
  }
  return QString();
}

static quint32 fs_be32(const uchar *p) { return (quint32(p[0]) << 24) | (quint32(p[1]) << 16) | (quint32(p[2]) << 8) | p[3]; }
static quint64 fs_be64(const uchar *p) { return (quint64(fs_be32(p)) << 32) | fs_be32(p + 4); }
static quint32 fs_le32(const uchar *p) { return quint32(p[0]) | (quint32(p[1]) << 8) | (quint32(p[2]) << 16) | (quint32(p[3]) << 24); }

/* A GameCube or Wii disc header at `offset`: Dolphin's magic words */
static bool fs_is_nintendo_disc(QFile &f, qint64 offset)
{
  if (!f.seek(offset))
    return false;
  const QByteArray h = f.read(0x20);
  if (h.size() < 0x20)
    return false;
  const uchar *p = reinterpret_cast<const uchar *>(h.constData());
  return fs_be32(p + 0x1C) == 0xC2339F3Du /* GameCube */ || fs_be32(p + 0x18) == 0x5D1C9EA3u /* Wii */;
}

/* A PlayStation disc (raw CD sectors or a plain 2048-byte image): reads
 * SYSTEM.CNF from the disc's ISO 9660 file system. "BOOT2" is a PS2 game,
 * "BOOT" a PS1 game. Returns "pcsx2", "swanstation", or empty. */
static QString fs_core_for_playstation_image(const QString &path)
{
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly))
    return QString();

  /* Sector size and where the 2048 data bytes start in each sector */
  struct Layout { qint64 size; qint64 data; } layouts[] = {
    { 2048, 0 }, { 2352, 24 } /* Mode 2 (PS1, PS2 CDs) */, { 2352, 16 } /* Mode 1 */, { 2336, 8 },
  };
  for (const Layout &l : layouts)
  {
    auto sector = [&](quint32 lba) -> QByteArray {
      if (!f.seek(qint64(lba) * l.size + l.data))
        return QByteArray();
      return f.read(2048);
    };
    const QByteArray pvd = sector(16);
    if (pvd.size() < 2048 || pvd.mid(1, 5) != "CD001" || uchar(pvd[0]) != 1)
      continue;
    const uchar *root = reinterpret_cast<const uchar *>(pvd.constData()) + 156;
    const quint32 rootLba = fs_le32(root + 2);
    const quint32 rootSize = qMin<quint32>(fs_le32(root + 10), 64 * 2048);
    for (quint32 off = 0; off < rootSize; off += 2048)
    {
      const QByteArray dir = sector(rootLba + off / 2048);
      const uchar *d = reinterpret_cast<const uchar *>(dir.constData());
      for (int i = 0; i + 33 < dir.size();)
      {
        const int len = d[i];
        if (len == 0)
          break; /* the rest of this sector is padding */
        const int nameLen = d[i + 32];
        if (i + 33 + nameLen > dir.size())
          break;
        const QByteArray name = dir.mid(i + 33, nameLen).toUpper();
        if (name.startsWith("SYSTEM.CNF"))
        {
          const QByteArray cnf = sector(fs_le32(d + i + 2)).left(qMin<int>(int(fs_le32(d + i + 10)), 2048)).toUpper();
          if (cnf.contains("BOOT2"))
            return "pcsx2";
          if (cnf.contains("BOOT"))
            return "swanstation";
          return QString();
        }
        i += len;
      }
    }
    /* An ISO 9660 disc without SYSTEM.CNF: not a PlayStation game */
    return QString();
  }
  return QString();
}

/* The first data file a .cue sheet names (the disc's first track) */
static QString fs_cue_first_file(const QString &cuePath)
{
  QFile f(cuePath);
  if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
    return QString();
  static const QRegularExpression fileLine("^\\s*FILE\\s+\"?([^\"]+?)\"?\\s+\\S+\\s*$",
                                           QRegularExpression::CaseInsensitiveOption);
  while (!f.atEnd())
  {
    const QRegularExpressionMatch m = fileLine.match(QString::fromUtf8(f.readLine()).trimmed());
    if (m.hasMatch())
      return QFileInfo(cuePath).dir().absoluteFilePath(m.captured(1));
  }
  return QString();
}

/* A CHD's console from its metadata: 'CHGD' tracks are a Dreamcast GD-ROM,
 * 'DVD ' a PS2 DVD. CD tracks ('CHT2', 'CHTR', 'CHCD') can be a PS1, PS2 or
 * Dreamcast (from .cdi) disc: empty, and the folder or the games list decides. */
static QString fs_core_for_chd(const QString &path)
{
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly))
    return QString();
  const QByteArray h = f.read(124);
  if (h.size() < 60 || !h.startsWith("MComprHD"))
    return QString();
  const uchar *p = reinterpret_cast<const uchar *>(h.constData());
  const quint32 version = fs_be32(p + 12);
  quint64 meta = 0, logical = 0;
  if (version == 5)
  {
    logical = fs_be64(p + 32);
    meta = fs_be64(p + 48);
  }
  else if (version == 3 || version == 4)
  {
    logical = fs_be64(p + 28);
    meta = fs_be64(p + 36);
  }
  else
    return QString();

  bool cd = false;
  for (int n = 0; meta && n < 256; n++)
  {
    if (!f.seek(qint64(meta)))
      break;
    const QByteArray e = f.read(16);
    if (e.size() < 16)
      break;
    const QByteArray tag = e.left(4);
    if (tag == "CHGD" || tag == "CHGT")
      return "flycast";
    if (tag == "DVD ")
      return "pcsx2";
    if (tag == "CHT2" || tag == "CHTR" || tag == "CHCD")
      cd = true;
    meta = fs_be64(reinterpret_cast<const uchar *>(e.constData()) + 8);
  }
  /* No CD tracks and bigger than any CD: a DVD (PS2) */
  if (!cd && logical > 1000ull * 1024 * 1024)
    return "pcsx2";
  return QString();
}

/* What the file's contents say, where they can: "" when they don't */
static QString fs_core_from_contents(const QFileInfo &info)
{
  const QString ext = info.suffix().toLower();
  const QString path = info.absoluteFilePath();

  if (ext == "iso" || ext == "gcm" || ext == "ciso")
  {
    QFile f(path);
    if (f.open(QIODevice::ReadOnly) && (fs_is_nintendo_disc(f, 0) || (ext == "ciso" && fs_is_nintendo_disc(f, 0x8000))))
      return "dolphin";
    f.close();
    if (ext == "ciso")
    {
      /* PS2 CISO (the PSP / PCSX2 format): "CISO" and a 24-byte header */
      QFile c(path);
      if (c.open(QIODevice::ReadOnly) && c.read(4) == "CISO")
      {
        const QByteArray hd = c.read(4);
        if (hd.size() == 4 && fs_le32(reinterpret_cast<const uchar *>(hd.constData())) == 0x18)
          return "pcsx2";
      }
      return QString();
    }
    return fs_core_for_playstation_image(path);
  }
  if (ext == "bin" || ext == "img")
    return fs_core_for_playstation_image(path);
  if (ext == "cue")
  {
    const QString first = fs_cue_first_file(path);
    return first.isEmpty() ? QString() : fs_core_for_playstation_image(first);
  }
  if (ext == "chd")
    return fs_core_for_chd(path);
  if (ext == "m3u")
  {
    /* The first disc in the playlist */
    QFile f(path);
    if (f.open(QIODevice::ReadOnly | QIODevice::Text))
      while (!f.atEnd())
      {
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (line.isEmpty() || line.startsWith('#'))
          continue;
        const QFileInfo disc(info.dir().absoluteFilePath(line));
        return disc.exists() ? fs_core_from_contents(disc) : QString();
      }
  }
  return QString();
}

QString fs_core_for_file(const QFileInfo &info)
{
  const QString ext = info.suffix().toLower();
  const QString fallback = extensionCores().value(ext);
  if (fallback.isEmpty())
    return QString();

  /* File types only one console uses */
  static const QSet<QString> shared = { "iso", "ciso", "chd", "cue", "bin", "img", "m3u" };
  if (!shared.contains(ext))
    return fallback;

  /* 1. What is on the disc, where that is certain (a GameCube disc header,
   *    a PS2 SYSTEM.CNF, a GD-ROM or DVD CHD) */
  const QString contents = fs_core_from_contents(info);
  /* 2. The console folder it is in */
  const QString folder = fs_core_for_folder(info.absoluteFilePath());

  /* A disc the folder can't be right about (a PS2 disc in "PlayStation", a
   * GameCube disc in "PlayStation 2") goes by its contents */
  if (!contents.isEmpty())
    return contents;
  /* Only a console that reads this type of file */
  static const QHash<QString, QSet<QString>> reads = {
    { "dolphin", { "iso", "ciso" } },
    { "flycast", { "chd" } },
    { "swanstation", { "chd", "cue", "bin", "img", "m3u", "iso" } },
    { "pcsx2", { "iso", "ciso", "chd", "cue", "bin", "img", "m3u" } },
  };
  if (!folder.isEmpty() && reads.value(folder).contains(ext))
    return folder;

  /* 3. The games list, by name (the same name can be on two consoles) */
  const QString key = fs_match_key(info.completeBaseName());
  for (const FsCatalogGame &g : fs_catalog())
    if (fs_match_key(g.file) == key)
    {
      const QString core = fs_core_for_system(g.system);
      if (reads.value(core).contains(ext))
        return core;
    }

  /* 4. A CD-sized CHD nothing else placed: PlayStation, the console these are
   *    most often made for (Dreamcast CHDs from GDI dumps say GD-ROM) */
  if (ext == "chd")
    return "swanstation";
  return fallback;
}

/* Track files a .cue, .gdi or .m3u names: part of another game file, not a game */
static QSet<QString> fs_listed_tracks(const QFileInfoList &files)
{
  QSet<QString> listed;
  static const QRegularExpression cueFile("^\\s*FILE\\s+\"?([^\"]+?)\"?\\s+\\S+\\s*$",
                                          QRegularExpression::CaseInsensitiveOption);
  for (const QFileInfo &f : files)
  {
    const QString ext = f.suffix().toLower();
    if (ext != "cue" && ext != "gdi" && ext != "m3u")
      continue;
    QFile file(f.absoluteFilePath());
    if (file.size() > 256 * 1024 || !file.open(QIODevice::ReadOnly | QIODevice::Text))
      continue;
    const QStringList lines = QString::fromUtf8(file.readAll()).split('\n');
    for (const QString &raw : lines)
    {
      const QString line = raw.trimmed();
      QString name;
      if (ext == "cue")
      {
        const QRegularExpressionMatch m = cueFile.match(line);
        if (m.hasMatch())
          name = m.captured(1);
      }
      else if (ext == "m3u")
      {
        if (!line.isEmpty() && !line.startsWith('#'))
          name = line;
      }
      else
      {
        /* .gdi: "1 0 4 2352 track01.bin 0", the name may be quoted */
        const QRegularExpressionMatch m =
          QRegularExpression("^\\d+\\s+\\d+\\s+\\d+\\s+\\d+\\s+\"?(.+?)\"?\\s+-?\\d+$").match(line);
        if (m.hasMatch())
          name = m.captured(1);
      }
      if (!name.isEmpty())
        listed.insert(QDir::cleanPath(f.dir().absoluteFilePath(name)).toLower());
    }
  }
  return listed;
}

QFileInfoList fs_rom_files(const QString &romsDir)
{
  /* Games can sit right in roms, or each in its own folder inside it */
  QFileInfoList all, files;
  QDirIterator it(romsDir, QDir::Files, QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);

  while (it.hasNext())
  {
    it.next();
    if (!fs_core_for_extension(it.fileInfo().suffix()).isEmpty() ||
        it.fileInfo().suffix().compare("gdi", Qt::CaseInsensitive) == 0)
      all << it.fileInfo();
  }

  /* A disc in several files (a .cue with its .bin tracks, a .gdi with its
   * tracks, an .m3u with its discs) is one game: the .cue / .gdi / .m3u */
  const QSet<QString> listed = fs_listed_tracks(all);
  for (const QFileInfo &f : all)
  {
    if (listed.contains(QDir::cleanPath(f.absoluteFilePath()).toLower()))
      continue;
    /* A .bin with a .cue of the same name next to it is that .cue's track */
    if (f.suffix().compare("bin", Qt::CaseInsensitive) == 0 &&
        (QFileInfo::exists(f.dir().absoluteFilePath(f.completeBaseName() + ".cue")) ||
         QFileInfo::exists(f.dir().absoluteFilePath(f.completeBaseName() + ".CUE"))))
      continue;
    /* A .bin with no .cue: only a PlayStation disc image (other .bin files,
     * like a Dreamcast memory card, are not games) */
    if (f.suffix().compare("bin", Qt::CaseInsensitive) == 0 && fs_core_from_contents(f).isEmpty())
      continue;
    files << f;
  }
  std::sort(files.begin(), files.end(), [](const QFileInfo &a, const QFileInfo &b) {
    return a.completeBaseName().compare(b.completeBaseName(), Qt::CaseInsensitive) < 0;
  });
  return files;
}

QVector<FsRom> fs_scan_roms(const QString &romsDir, const QString &profilesDir)
{
  QVector<FsRom> roms;
  const QFileInfoList files = fs_rom_files(romsDir);

  for (const QFileInfo &info : files)
  {
    const QString core = fs_core_for_file(info);

    if (core.isEmpty())
      continue;

    FsRom rom;
    QString name = info.completeBaseName();

    /* "Soulcalibur II (USA)" -> "Soulcalibur II" */
    name.remove(QRegularExpression("\\s*[\\(\\[][^\\)\\]]*[\\)\\]]"));
    rom.name = name.trimmed().isEmpty() ? info.completeBaseName() : name.trimmed();
    rom.path = info.absoluteFilePath();
    rom.core = core;

    QString safe = info.completeBaseName();
    safe.replace(QRegularExpression("[^A-Za-z0-9._-]+"), "_");
    /* PlayStation games share many names with the other consoles' versions
     * (and their checkpoints only load in their own core), so theirs are
     * kept apart. Older consoles keep the names their profiles already have. */
    if (core == QLatin1String("swanstation"))
      safe += "_PS1";
    else if (core == QLatin1String("pcsx2"))
      safe += "_PS2";
    rom.profilePath = QDir(profilesDir).absoluteFilePath(safe + ".json");
    roms.append(rom);
  }
  return roms;
}

/* ------------------------------------------------------- console folders */

static const char *const fs_console_dirs[] = { "GameCube", "Wii", "Nintendo 64", "Dreamcast", "PlayStation", "PlayStation 2" };

/* The 6-letter id of a GameCube / Wii disc image, or empty */
static QString fs_image_id(const QString &path)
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
  for (char ch : id)
    if (!((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')))
      return QString();
  return QString::fromLatin1(id);
}

/* Which console folder a loose game file goes in, or empty to leave it */
static QString fs_console_for_game(const QFileInfo &f)
{
  const QString ext = f.suffix().toLower();

  /* A .gdi, .cue or .m3u needs its track / disc files next to it, and a
   * .bin / .img / .ecm is usually one of those tracks: all are left where
   * they are (Mix-Up finds games in any folder inside roms) */
  if (ext == "gdi" || ext == "cue" || ext == "m3u" || ext == "bin" || ext == "img" || ext == "ecm")
    return QString();
  const QString core = fs_core_for_file(f);
  if (core == "mupen64plus")
    return "Nintendo 64";
  if (core == "flycast")
    return "Dreamcast";
  if (core == "swanstation")
    return "PlayStation";
  if (core == "pcsx2")
    return "PlayStation 2";
  if (core != "dolphin")
    return QString();

  /* GameCube or Wii: the games list knows, then the disc id (Wii ids start R/S) */
  const QString key = fs_match_key(f.completeBaseName());
  for (const FsCatalogGame &g : fs_catalog())
    if (fs_match_key(g.file) == key && fs_core_for_system(g.system) == QLatin1String("dolphin"))
      return g.system;
  const QString id = fs_image_id(f.absoluteFilePath());
  if (id.isEmpty())
    return QString();
  return (id[0] == 'R' || id[0] == 'S') ? "Wii" : "GameCube";
}

/* Which console folder a loose save goes in, or empty to leave it */
static QString fs_console_for_save(const QFileInfo &f)
{
  const QString ext = f.suffix().toLower();

  if (f.isDir())
  {
    /* A folder copied off a Wii's SD card, with a data.bin in it */
    if (QFileInfo::exists(f.absoluteFilePath() + "/data.bin") ||
        QFileInfo::exists(f.absoluteFilePath() + "/DATA.BIN"))
      return "Wii";
    /* An unpacked Wii save folder is named with the game code in hex */
    const QString n = f.fileName();
    if (n.size() != 8)
      return QString();
    for (QChar ch : n)
      if (!ch.isDigit() && !(ch.toLower() >= 'a' && ch.toLower() <= 'f'))
        return QString();
    return "Wii";
  }
  if (ext == "gci" || ext == "gcs")
    return "GameCube";
  if (ext == "sav")
  {
    QFile file(f.absoluteFilePath());
    if (file.open(QIODevice::ReadOnly) && file.read(12) == "DATELGC_SAVE")
      return "GameCube";
    return "Nintendo 64";
  }
  if (ext == "dci" || ext == "vmi" || ext == "vms" || ext == "vmu" || (ext == "bin" && f.size() == 131072))
    return "Dreamcast";
  /* A Wii save off an SD card (data.bin, or renamed): bigger than its
   * 0xF0C0-byte header, and not a Dreamcast card */
  if (ext == "wii" ||
      (ext == "bin" && (f.fileName().compare("data.bin", Qt::CaseInsensitive) == 0 || f.size() >= 0xF1C0)))
    return "Wii";
  if (ext == "eep" || ext == "sra" || ext == "fla" || ext == "mpk" || ext == "mpk1" || ext == "srm")
    return "Nintendo 64";
  return QString();
}

QStringList fs_organize_folders(const QString &baseDir)
{
  QStringList log;

  for (const char *top : { "roms", "saves" })
  {
    const QString root = baseDir + "/" + top;
    const bool roms = QLatin1String(top) == QLatin1String("roms");

    for (const char *console : fs_console_dirs)
      QDir().mkpath(root + "/" + console);

    /* Only what sits right in roms / saves moves; anything already in a
     * folder stays where it is */
    const QFileInfoList loose = QDir(root).entryInfoList(
      roms ? QDir::Files : (QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot), QDir::Name);
    for (const QFileInfo &f : loose)
    {
      const QString console = roms ? fs_console_for_game(f) : fs_console_for_save(f);
      if (console.isEmpty())
        continue;
      const QString dst = root + "/" + console + "/" + f.fileName();
      if (QFileInfo::exists(dst))
      {
        log << QString("folders: %1\\%2 not moved: %1\\%3 already has a file with that name")
                 .arg(top, f.fileName(), console);
        continue;
      }
      if (QDir().rename(f.absoluteFilePath(), dst))
        log << QString("folders: moved %1\\%2 into %1\\%3").arg(top, f.fileName(), console);
      else
        log << QString("folders: could not move %1\\%2 into %1\\%3 (is it open?)").arg(top, f.fileName(), console);
    }
  }
  return log;
}
