#include "FsLibrary.h"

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
