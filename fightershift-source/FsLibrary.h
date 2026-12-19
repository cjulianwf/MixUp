#ifndef FS_LIBRARY_H
#define FS_LIBRARY_H

#include <QFileInfo>
#include <QString>
#include <QStringList>
#include <QVector>

struct FsRom
{
  QString name;        // shown on screen
  QString path;        // full path to the game file
  QString core;        // "dolphin", "mupen64plus", "mgba"
  QString profilePath; // where what has been learned is saved
};

/// Every game file in `romsDir` or its subfolders, whose extension a core runs
QFileInfoList fs_rom_files(const QString &romsDir);

/// Every game file in `romsDir` that one of the bundled cores can run
QVector<FsRom> fs_scan_roms(const QString &romsDir, const QString &profilesDir);

/// The console folders inside roms and saves ("GameCube", "Wii", "Nintendo 64",
/// "Dreamcast"): makes them, and moves game files and saves that sit loose in
/// roms or saves into the right one. Returns lines for mixup.log.
QStringList fs_organize_folders(const QString &baseDir);

/// The core that runs files with this extension ("rvz", "chd"...), or empty
QString fs_core_for_extension(const QString &ext);

/// The libretro core file for a core name, inside `coresDir`
QString fs_core_file(const QString &coresDir, const QString &core);

#endif
