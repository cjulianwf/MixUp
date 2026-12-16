#ifndef FS_CATALOG_H
#define FS_CATALOG_H

#include <QString>
#include <QVector>

/// A game from the list in roms/README.txt (roms_readme.txt)
struct FsCatalogGame
{
  QString name;     // "Soulcalibur II"
  QString file;     // "Soulcalibur II (USA).rvz", the suggested file name
  QString system;   // "GameCube", "Nintendo 64", "Wii", "Dreamcast"
  bool tested = false;
};

/// Every game in the bundled roms list, in its order
QVector<FsCatalogGame> fs_catalog();

/// A name reduced to letters and digits, without "(USA)"-style tags, for matching
/// a game file to a catalog entry
QString fs_match_key(const QString &name);

#endif
