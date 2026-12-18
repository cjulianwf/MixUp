#include "FsCatalog.h"

#include <QFile>
#include <QRegularExpression>

QString fs_match_key(const QString &name)
{
  QString key = name;

  key.remove(QRegularExpression("\\.[A-Za-z0-9]{2,4}$"));
  key.remove(QRegularExpression("\\s*[\\(\\[][^\\)\\]]*[\\)\\]]"));
  key = key.toLower();
  key.remove(QRegularExpression("[^a-z0-9]"));
  return key;
}

FsGameStyle fs_game_style(const QString &matchKey)
{
  /* Listed in roms_readme.txt too ("How each game is won") */
  static const struct
  {
    const char *key;
    FsGameStyle style;
  } styles[] = {
    { "supersmashbros", FsStyleDamage },
    { "supersmashbrosmelee", FsStyleDamage },
    { "supersmashbrosbrawl", FsStyleDamage },
    { "cartoonnetworkpunchtimeexplosionxl", FsStyleDamage },
    { "digimonrumblearena2", FsStyleStocks },
    { "dreamworksshreksuperslam", FsStylePoints },
  };
  for (const auto &s : styles)
    if (matchKey == QLatin1String(s.key))
      return s.style;
  return FsStyleUnknown;
}

QVector<FsCatalogGame> fs_catalog()
{
  QVector<FsCatalogGame> games;
  QFile file(":/mixup/roms_readme.txt");
  QString system;
  bool afterRule = false;
  bool named = false;

  if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    return games;

  const QStringList lines = QString::fromUtf8(file.readAll()).split('\n');
  for (QString line : lines)
  {
    line = line.trimmed();
    if (line.startsWith("-----"))
    {
      afterRule = !afterRule;
      named = false;
      continue;
    }
    /* The line between two rules names the system, e.g. "Dreamcast  (new: ..." */
    if (afterRule)
    {
      if (named || line.isEmpty())
        continue;
      named = true;
      system = line.section("  ", 0, 0).section(" (", 0, 0).trimmed();
      continue;
    }

    static const QRegularExpression entry("^\\[(TESTED| )\\]\\s+(.+)$");
    const QRegularExpressionMatch m = entry.match(line);
    if (!m.hasMatch() || system.isEmpty())
      continue;

    FsCatalogGame g;
    g.file = m.captured(2).trimmed();
    g.name = g.file;
    g.name.remove(QRegularExpression("\\.[A-Za-z0-9]{2,4}$"));
    g.name.remove(QRegularExpression("\\s*[\\(\\[][^\\)\\]]*[\\)\\]]"));
    g.name = g.name.trimmed();
    g.system = system;
    g.tested = m.captured(1) == "TESTED";
    games.append(g);
  }
  return games;
}
