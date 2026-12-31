#include "FsProfile.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

bool FsFixedTest::compare(double a, quint8 op, double b)
{
  switch (op)
  {
  case Eq: return a == b;
  case Ne: return a != b;
  case Lt: return a < b;
  case Le: return a <= b;
  case Gt: return a > b;
  case Ge: return a >= b;
  default: return false;
  }
}

/* A number, or a string such as "0x801897b4" */
static bool fs_json_uint(const QJsonValue &v, quint32 *out)
{
  if (v.isDouble())
  {
    *out = static_cast<quint32>(v.toDouble());
    return true;
  }
  bool ok = false;
  const quint32 n = v.toString().trimmed().toUInt(&ok, 0);
  if (ok)
    *out = n;
  return ok;
}

bool fs_fixed_value(const QJsonObject &o, FsFixedValue *out)
{
  static const char *types[] = { "u8", "s8", "u16", "s16", "u32", "s32", "f32" };
  FsFixedValue v;
  bool typeOk = false;

  if (!fs_json_uint(o.value("addr"), &v.addr))
    return false;
  for (const QJsonValue &f : o.value("follow").toArray())
  {
    quint32 n = 0;
    if (!fs_json_uint(f, &n))
      return false;
    v.follow.append(n);
  }
  const QString type = o.value("type").toString("u8").toLower();
  for (quint8 t = 0; t < sizeof(types) / sizeof(types[0]); t++)
    if (type == QLatin1String(types[t]))
    {
      v.type = t;
      typeOk = true;
    }
  if (!typeOk)
    return false;
  if (o.contains("mask") && !fs_json_uint(o.value("mask"), &v.mask))
    return false;
  *out = v;
  return true;
}

bool FsFixed::load(const QJsonObject &o)
{
  static const char *ops[] = { "==", "!=", "<", "<=", ">", ">=", "rises", "in" };
  const char *keys[2] = { "p1_lost", "p2_lost" };

  source = o.value("source").toString();
  traceSeconds = o.value("trace_seconds").toInt(0);
  snapshots = o.value("snapshots").toBool(false);
  holdFrames = static_cast<int>(o.value("hold_seconds").toDouble(0) * 60.0);
  drawRestarts = o.value("draw_restarts").toBool(false);
  dualCore = o.value("dual_core").toBool(false);
  singleCore = o.value("dual_core").isBool() && !dualCore;
  coreOptions.clear();
  const QJsonObject options = o.value("core_options").toObject();
  for (auto it = options.constBegin(); it != options.constEnd(); ++it)
    coreOptions.insert(it.key(), it.value().toString());
  patches.clear();
  for (const QJsonValue &pv : o.value("dolphin_onframe").toArray())
  {
    const QJsonObject p = pv.toObject();
    Patch patch;
    const QString type = p.value("type").toString("u8");
    patch.name = p.value("name").toString();
    patch.gameId = p.value("game_id").toString();
    patch.size = type == QLatin1String("u32") ? 4 : type == QLatin1String("u16") ? 2 : 1;
    if (patch.gameId.size() != 6 || !fs_json_uint(p.value("addr"), &patch.addr) ||
        !fs_json_uint(p.value("value"), &patch.value))
      return false;
    patches.append(patch);
  }
  core = o.value("core").toString();
  rawN64 = o.value("n64_addresses").toString() == QLatin1String("retroachievements");
  for (int r = 0; r < 2; r++)
  {
    lost[r].clear();
    QJsonArray groups;
    if (o.value(keys[r]).isArray())
      groups.append(o.value(keys[r]).toArray());
    for (const QJsonValue &gv : o.value(QString(keys[r]) + "_any").toArray())
      groups.append(gv.toArray());
    for (const QJsonValue &groupValue : groups)
    {
      QVector<FsFixedTest> group;
      for (const QJsonValue &tv : groupValue.toArray())
      {
        const QJsonObject t = tv.toObject();
        FsFixedTest test;
        bool opOk = false;

        if (!fs_fixed_value(t, &test.value))
          return false;
        const QString op = t.value("op").toString("==");
        for (quint8 i = 0; i < sizeof(ops) / sizeof(ops[0]); i++)
          if (op == QLatin1String(ops[i]))
          {
            test.op = i;
            opOk = true;
          }
        if (!opOk)
          return false;
        if (t.value("than").isObject())
        {
          test.hasOther = true;
          if (!fs_fixed_value(t.value("than").toObject(), &test.other))
            return false;
        }
        else if (test.op == FsFixedTest::Rises)
          test.number = 0;
        else if (test.op == FsFixedTest::In)
        {
          for (const QJsonValue &nv : t.value("values").toArray())
          {
            quint32 n = 0;
            if (nv.isDouble())
              test.numbers.append(nv.toDouble());
            else if (fs_json_uint(nv, &n))
              test.numbers.append(n);
            else
              return false;
          }
          if (test.numbers.isEmpty())
            return false;
        }
        else if (t.value("value").isDouble())
          test.number = t.value("value").toDouble();
        else
        {
          quint32 n = 0;
          if (!fs_json_uint(t.value("value"), &n))
            return false;
          test.number = n;
        }
        group.append(test);
      }
      if (group.isEmpty())
        return false;
      lost[r].append(group);
    }
  }
  show.clear();
  showNames.clear();
  for (const QJsonValue &sv : o.value("also_log").toArray())
  {
    FsFixedValue v;
    if (fs_fixed_value(sv.toObject(), &v))
    {
      show.append(v);
      showNames.append(sv.toObject().value("name").toString(QString("value %1").arg(show.size())));
    }
  }
  return valid();
}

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
  fixed = FsFixed();
  if (root.value("fixed").isObject() && !fixed.load(root.value("fixed").toObject()))
    fixed = FsFixed();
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

  const QByteArray json = QJsonDocument(root).toJson(QJsonDocument::Compact);
  QFile f(path);

  /* Every game's profile is saved at each start: one that hasn't changed is
   * left alone */
  if (f.open(QIODevice::ReadOnly))
  {
    const bool same = f.size() == json.size() && f.readAll() == json;
    f.close();
    if (same)
      return true;
  }
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
    return false;
  return f.write(json) == json.size();
}
