#include "FsLibrary.h"
#include "FsCatalog.h"

#include <algorithm>

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>

#if defined(Q_OS_WIN)
#define FS_CORE_EXT ".dll"
#elif defined(Q_OS_MACOS)
#define FS_CORE_EXT ".dylib"
#else
#define FS_CORE_EXT ".so"
#endif

static const QMap<QString, QString> &extensionCores()
{
  static const QMap<QString, QString> map = {
    { "rvz", "dolphin" },  { "iso", "dolphin" },  { "gcm", "dolphin" },
    { "gcz", "dolphin" },  { "ciso", "dolphin" }, { "wbfs", "dolphin" },
    { "z64", "mupen64plus" }, { "n64", "mupen64plus" }, { "v64", "mupen64plus" },
    { "gba", "mgba" },
    /* Dreamcast, through Flycast (the core derailleur ships for Sonic Shuffle) */
    { "chd", "flycast" }, { "cdi", "flycast" }, { "gdi", "flycast" },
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

QFileInfoList fs_rom_files(const QString &romsDir)
{
  /* Games can sit right in roms, or each in its own folder inside it */
  QFileInfoList files;
  QDirIterator it(romsDir, QDir::Files, QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);

  while (it.hasNext())
  {
    it.next();
    if (!fs_core_for_extension(it.fileInfo().suffix()).isEmpty())
      files << it.fileInfo();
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
    const QString ext = info.suffix().toLower();

    if (!extensionCores().contains(ext))
      continue;

    FsRom rom;
    QString name = info.completeBaseName();

    /* "Soulcalibur II (USA)" -> "Soulcalibur II" */
    name.remove(QRegularExpression("\\s*[\\(\\[][^\\)\\]]*[\\)\\]]"));
    rom.name = name.trimmed().isEmpty() ? info.completeBaseName() : name.trimmed();
    rom.path = info.absoluteFilePath();
    rom.core = extensionCores().value(ext);

    QString safe = info.completeBaseName();
    safe.replace(QRegularExpression("[^A-Za-z0-9._-]+"), "_");
    rom.profilePath = QDir(profilesDir).absoluteFilePath(safe + ".json");
    roms.append(rom);
  }
  return roms;
}

/* ------------------------------------------------------- console folders */

static const char *const fs_console_dirs[] = { "GameCube", "Wii", "Nintendo 64", "Dreamcast" };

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
  const QString core = fs_core_for_extension(ext);

  /* A .gdi needs its track files next to it: left where it is */
  if (ext == "gdi")
    return QString();
  if (core == "mupen64plus")
    return "Nintendo 64";
  if (core == "flycast")
    return "Dreamcast";
  if (core != "dolphin")
    return QString();

  /* GameCube or Wii: the games list knows, then the disc id (Wii ids start R/S) */
  const QString key = fs_match_key(f.completeBaseName());
  for (const FsCatalogGame &g : fs_catalog())
    if (fs_match_key(g.file) == key)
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
