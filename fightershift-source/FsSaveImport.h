#ifndef FS_SAVE_IMPORT_H
#define FS_SAVE_IMPORT_H

#include "FsLibrary.h"

#include <QStringList>
#include <QVector>

/**
 * Brings in game saves dropped in the "saves" folder, each time Mix-Up starts:
 *  GameCube   .gci .gcs .sav  -> save/User/GC/<region>/Card A/
 *  Wii        an unpacked save folder (8 letters/digits, like 52534245)
 *                             -> save/User/Wii/title/00010000/
 *  Dreamcast  .dci .vmi+.vms, or a whole card .vmu/.bin
 *                             -> added to the shared card system/dc/vmu_save_A1.bin
 *  N64        .eep .sra .fla .mpk .srm -> save/<ROM name>.sav
 * Each file brought in is moved to saves/imported. A game that gets a new save
 * has its menu recording and checkpoint reset (its round-result setup is
 * kept), since its menus may look different with the save.
 *
 * Returns lines for the log.
 */
QStringList fs_import_saves(const QString &baseDir, const QVector<FsRom> &roms);

#endif
