#include "FsMatch.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

static int g_matchWins[2] = { 0, 0 };

int FsMatch::matchWins(int player)
{
  return player >= 1 && player <= 2 ? g_matchWins[player - 1] : 0;
}

void FsMatch::addMatchWin(int player)
{
  if (player >= 1 && player <= 2)
    g_matchWins[player - 1]++;
}

static QString fs_match_path(const QString &baseDir)
{
  return QDir(baseDir).filePath("match.json");
}

bool FsMatch::save(const QString &baseDir) const
{
  QJsonObject o;
  o["version"] = 1;
  o["target"] = target;
  o["pool"] = pool;
  o["blind"] = blind;
  o["p1_picks"] = QJsonArray::fromStringList(picks[0]);
  o["p2_picks"] = QJsonArray::fromStringList(picks[1]);
  o["p1_score"] = score[0];
  o["p2_score"] = score[1];
  o["games_played"] = gamesPlayed;
  o["p1_match_wins"] = g_matchWins[0];
  o["p2_match_wins"] = g_matchWins[1];
  QJsonArray h;
  for (const Result &r : history)
    h.append(QJsonObject{ { "game", r.game }, { "winner", r.winner } });
  o["history"] = h;

  /* Written to a temporary file and swapped in, so a crash mid-write never
   * leaves a broken file */
  QSaveFile f(fs_match_path(baseDir));
  if (!f.open(QIODevice::WriteOnly))
    return false;
  f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
  return f.commit();
}

bool FsMatch::load(const QString &baseDir, FsMatch *m, bool restoreWins)
{
  QFile f(fs_match_path(baseDir));
  if (!f.open(QIODevice::ReadOnly))
    return false;
  const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
  if (o.isEmpty())
    return false;
  m->target = qBound(1, o["target"].toInt(5), 100);
  m->pool = qBound(2, o["pool"].toInt(6), 40);
  m->blind = o["blind"].toBool();
  m->picks[0].clear();
  m->picks[1].clear();
  for (const QJsonValue &v : o["p1_picks"].toArray())
    m->picks[0] << v.toString();
  for (const QJsonValue &v : o["p2_picks"].toArray())
    m->picks[1] << v.toString();
  m->score[0] = o["p1_score"].toInt();
  m->score[1] = o["p2_score"].toInt();
  m->gamesPlayed = o["games_played"].toInt();
  m->history.clear();
  for (const QJsonValue &v : o["history"].toArray())
    m->history.append(Result{ v.toObject()["game"].toString(), v.toObject()["winner"].toInt() });
  /* The match wins so far come back too, if Mix-Up was closed mid-match */
  if (restoreWins && g_matchWins[0] == 0 && g_matchWins[1] == 0)
  {
    g_matchWins[0] = o["p1_match_wins"].toInt();
    g_matchWins[1] = o["p2_match_wins"].toInt();
  }
  return !m->allPicks().isEmpty() && !m->over();
}

void FsMatch::clearSaved(const QString &baseDir)
{
  QFile::remove(fs_match_path(baseDir));
}

bool FsMatch::hasSaved(const QString &baseDir)
{
  FsMatch m;
  return load(baseDir, &m, false);
}
