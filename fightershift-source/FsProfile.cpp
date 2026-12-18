#include "FsProfile.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

bool FsProfile::load(const QString &path)
{
  QFile f(path);

  if (!f.open(QIODevice::ReadOnly))
    return false;

  const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();

  macro.clear();
  for (const QJsonValue &v : root.value("macro").toArray())
  {
    const QJsonArray a = v.toArray();

    if (a.size() < 5)
      continue;
    FsMacroEvent e;
    e.frame = static_cast<quint32>(a[0].toDouble());
    e.port = static_cast<quint8>(a[1].toInt());
    e.mask = static_cast<quint16>(a[2].toInt());
    e.lx = static_cast<qint16>(a[3].toInt());
    e.ly = static_cast<qint16>(a[4].toInt());
    macro.append(e);
  }
  macroEnd = static_cast<quint32>(root.value("macro_end").toDouble());
  hasMacro = root.value("has_macro").toBool(false) && macroEnd > 0;

  const char *keys[2] = { "p1_wins_rule", "p2_wins_rule" };
  for (int r = 0; r < 2; r++)
  {
    rules[r].clear();
    for (const QJsonValue &v : root.value(keys[r]).toArray())
    {
      const QJsonArray a = v.toArray();

      if (a.size() >= 2)
        rules[r].append({ static_cast<quint32>(a[0].toDouble()),
                          static_cast<quint8>(a[1].toInt()) });
    }
  }
  const char *counterKeys[2] = { "p1_counters", "p2_counters" };
  const char *zeroKeys[2] = { "p1_falls", "p2_falls" };
  for (int r = 0; r < 2; r++)
  {
    counters[r].clear();
    for (const QJsonValue &v : root.value(counterKeys[r]).toArray())
      counters[r].append(static_cast<quint32>(v.toDouble()));
    health[r].clear();
    for (const QJsonValue &v : root.value(r == 0 ? "p1_health" : "p2_health").toArray())
    {
      const QJsonArray a = v.toArray();
      if (a.size() >= 2)
        health[r].append({ static_cast<quint32>(a[0].toDouble()), static_cast<quint8>(a[1].toInt()) });
    }
    zeros[r].clear();
    for (const QJsonValue &v : root.value(zeroKeys[r]).toArray())
    {
      const QJsonArray a = v.toArray();
      if (a.size() >= 2)
        zeros[r].append({ static_cast<quint32>(a[0].toDouble()), static_cast<quint8>(a[1].toInt()) });
    }
  }
  /* Rules saved by older versions used a weaker detector; learn them again
   * (the recorded menu steps are kept). */
  manualScoring = root.value("manual").toBool(false);
  misses = root.value("misses").toInt(0);
  learner = root.value("learner").toInt(1);
  dualCore = root.value("dual_core").toBool(false);
  botFps = root.value("bot_fps").toInt(0);
  const int version = root.value("rules_version").toInt(1);
  /* "Manual scoring" decided by version 2 (strict) learning is tried again */
  hasRules = root.value("has_rules").toBool(false) && version >= 2 &&
             !(manualScoring && version < 3) &&
             (manualScoring || (!rules[0].isEmpty() && !rules[1].isEmpty()) ||
              (!counters[0].isEmpty() && !counters[1].isEmpty()) ||
              (!zeros[0].isEmpty() && !zeros[1].isEmpty()) ||
              (!health[0].isEmpty() && !health[1].isEmpty()));
  if (!hasRules)
  {
    manualScoring = false;
    rules[0].clear();
    rules[1].clear();
    counters[0].clear();
    counters[1].clear();
    zeros[0].clear();
    zeros[1].clear();
    health[0].clear();
    health[1].clear();
  }
  return true;
}

bool FsProfile::save(const QString &path) const
{
  QJsonObject root;
  QJsonArray m;

  for (const FsMacroEvent &e : macro)
    m.append(QJsonArray{ static_cast<double>(e.frame), e.port, e.mask, e.lx, e.ly });
  root["has_macro"] = hasMacro;
  root["macro"] = m;
  root["macro_end"] = static_cast<double>(macroEnd);

  const char *keys[2] = { "p1_wins_rule", "p2_wins_rule" };
  for (int r = 0; r < 2; r++)
  {
    QJsonArray a;

    for (const FsCandidate &c : rules[r])
      a.append(QJsonArray{ static_cast<double>(c.addr), c.value });
    root[keys[r]] = a;
  }
  const char *counterKeys[2] = { "p1_counters", "p2_counters" };
  for (int r = 0; r < 2; r++)
  {
    QJsonArray a;

    for (quint32 addr : counters[r])
      a.append(static_cast<double>(addr));
    root[counterKeys[r]] = a;

    QJsonArray z;
    for (const FsCandidate &c : zeros[r])
      z.append(QJsonArray{ static_cast<double>(c.addr), c.value });
    root[r == 0 ? "p1_falls" : "p2_falls"] = z;

    QJsonArray h;
    for (const FsHealth &c : health[r])
      h.append(QJsonArray{ static_cast<double>(c.addr), c.type });
    root[r == 0 ? "p1_health" : "p2_health"] = h;
  }
  root["has_rules"] = hasRules;
  root["manual"] = manualScoring;
  root["misses"] = misses;
  root["learner"] = learner;
  root["dual_core"] = dualCore;
  root["bot_fps"] = botFps;
  root["rules_version"] = manualScoring ? 3 : 2;

  QFile f(path);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
    return false;
  f.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
  return true;
}
