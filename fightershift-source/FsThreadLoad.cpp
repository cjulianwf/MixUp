#include "FsThreadLoad.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>

#include <QDir>
#include <QHash>
#include <QSettings>
#include <QList>
#include <QPair>
#include <QStringList>
#include <algorithm>
#include <mutex>
#include <thread>

typedef HRESULT(WINAPI *FsGetThreadDescription)(HANDLE, PWSTR *);


/* ---- Where the busy threads spend their time --------------------------------
 * A light sampling profiler: about 250 times a second it pauses each watched
 * thread for a few microseconds, reads which instruction it is at, and lets it
 * go. The instruction's place tells whose code it is: the game's own code that
 * Dolphin translated (JIT), Dolphin's core DLL, the graphics driver, Windows,
 * Qt or Mix-Up. That shows what holds a slow game back without guessing.
 * Nothing is looked up while a thread is paused, because a paused thread may
 * hold a lock (the heap's, the loader's) that the lookup needs. */

#define FS_PROF_EVERY_MS 5      /* ~200 samples a second per watched thread */
#define FS_PROF_IDLE_MS 15000   /* stop when no report has asked for 15 s */

struct FsProfThread
{
  DWORD id = 0;
  QString name;
  QHash<QString, quint32> where; /* kind of code -> samples */
  QHash<quint64, quint32> coreSpots; /* core function (start offset in the DLL) -> samples */
  quint32 samples = 0;
};

struct FsProfiler
{
  std::mutex lock;
  QList<FsProfThread> threads;
  quint64 lastAsk = 0; /* GetTickCount64 of the last report */
  bool running = false;
  DWORD samplerId = 0; /* the profiler's own thread, never watched */
  QString coreFile;
};

static FsProfiler &fs_prof()
{
  static FsProfiler p;
  return p;
}

static QString fs_prof_kind(quint64 rip, quint64 *coreOffset, QString *coreFile)
{
  static QHash<quintptr, QPair<QString, QString>> modules; /* base -> kind, file */
  *coreOffset = ~0ull;
  HMODULE module = nullptr;
  if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCWSTR>(rip), &module) && module)
  {
    const quintptr base = reinterpret_cast<quintptr>(module);
    if (!modules.contains(base))
    {
      wchar_t path[MAX_PATH * 2];
      const DWORD n = GetModuleFileNameW(module, path, MAX_PATH * 2);
      const QString full = QString::fromWCharArray(path, static_cast<int>(n));
      const QString file = full.section(QLatin1Char('\\'), -1).section(QLatin1Char('/'), -1);
      const QString low = file.toLower();
      QString kind;
      /* QRetro loads each core from a copy named qretro_<id>.dll */
      if (low.startsWith("dolphin") || low.contains("libretro") || low.startsWith("qretro_"))
        kind = QStringLiteral("Dolphin core");
      else if (low.startsWith("nvogl") || low.startsWith("nvd3d") || low.startsWith("nvwgf") ||
               low.startsWith("nvoglv") || low.startsWith("atio") || low.startsWith("amdxx") ||
               low.startsWith("atig") || low.startsWith("ig") || low == "opengl32.dll" ||
               low.startsWith("gdi32") || low.startsWith("win32u"))
        kind = QStringLiteral("graphics driver (") + file + QLatin1Char(')');
      else if (low == "ntdll.dll" || low == "kernelbase.dll" || low == "kernel32.dll")
        kind = QStringLiteral("Windows (") + file + QLatin1Char(')');
      else if (low.startsWith("qt"))
        kind = QStringLiteral("Qt");
      else if (low.endsWith(".exe"))
        kind = QStringLiteral("Mix-Up");
      else
        kind = file;
      modules.insert(base, qMakePair(kind, full));
    }
    const QPair<QString, QString> &m = modules[base];
    if (m.first == QLatin1String("Dolphin core"))
    {
      /* The function the instruction belongs to, from the DLL's own unwind
       * table (.pdata), as an offset that matches the DLL file on disk */
      *coreOffset = rip - base;
#if defined(_M_X64) || defined(__x86_64__)
      DWORD64 imageBase = 0;
      if (PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(rip, &imageBase, nullptr))
        *coreOffset = fn->BeginAddress;
#endif
      *coreFile = m.second;
    }
    return m.first;
  }
  MEMORY_BASIC_INFORMATION info;
  if (VirtualQuery(reinterpret_cast<LPCVOID>(rip), &info, sizeof(info)) &&
      (info.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))
    return QStringLiteral("game code translated by Dolphin (JIT)");
  return QStringLiteral("unknown");
}

typedef HRESULT(WINAPI *FsSetThreadDescription)(HANDLE, PCWSTR);

static void fs_prof_loop()
{
  FsProfiler &p = fs_prof();
  {
    std::lock_guard<std::mutex> guard(p.lock);
    p.samplerId = GetCurrentThreadId();
  }
  if (const FsSetThreadDescription setDescription = reinterpret_cast<FsSetThreadDescription>(
        reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadDescription"))))
    setDescription(GetCurrentThread(), L"Mix-Up's profiler");
  QHash<DWORD, HANDLE> handles;
  for (;;)
  {
    Sleep(FS_PROF_EVERY_MS);
    QList<DWORD> ids;
    {
      std::lock_guard<std::mutex> guard(p.lock);
      if (GetTickCount64() - p.lastAsk > FS_PROF_IDLE_MS)
        p.threads.clear();
      for (const FsProfThread &t : p.threads)
        if (t.id != p.samplerId && t.id != GetCurrentThreadId())
          ids << t.id;
    }
    /* Forget handles of threads no longer watched */
    for (auto it = handles.begin(); it != handles.end();)
    {
      if (!ids.contains(it.key()))
      {
        CloseHandle(it.value());
        it = handles.erase(it);
      }
      else
        ++it;
    }
    if (ids.isEmpty())
      continue;

    quint64 rips[8];
    int count = 0;
    for (const DWORD id : ids)
    {
      if (count >= 8)
        break;
      HANDLE h = handles.value(id, nullptr);
      if (!h)
      {
        h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, id);
        if (!h)
        {
          rips[count++] = 0;
          continue;
        }
        handles.insert(id, h);
      }
      quint64 rip = 0;
      if (SuspendThread(h) != static_cast<DWORD>(-1))
      {
        CONTEXT ctx;
        ZeroMemory(&ctx, sizeof(ctx));
        ctx.ContextFlags = CONTEXT_CONTROL;
        if (GetThreadContext(h, &ctx))
#if defined(_M_X64) || defined(__x86_64__)
          rip = ctx.Rip;
#elif defined(_M_ARM64) || defined(__aarch64__)
          rip = ctx.Pc;
#else
          rip = ctx.Eip;
#endif
        ResumeThread(h);
      }
      rips[count++] = rip;
    }

    /* Look the places up with every thread running again */
    QString coreFile;
    QList<QPair<QString, quint64>> found;
    for (int i = 0; i < count; i++)
    {
      quint64 offset = ~0ull;
      found << qMakePair(rips[i] ? fs_prof_kind(rips[i], &offset, &coreFile) : QString(), offset);
    }
    std::lock_guard<std::mutex> guard(p.lock);
    if (!coreFile.isEmpty())
      p.coreFile = coreFile;
    for (int i = 0; i < count && i < found.size(); i++)
    {
      if (found[i].first.isEmpty())
        continue;
      for (FsProfThread &t : p.threads)
      {
        if (t.id != ids[i])
          continue;
        t.samples++;
        t.where[found[i].first]++;
        if (found[i].second != ~0ull)
          t.coreSpots[found[i].second]++;
      }
    }
  }
}

/* Watch these threads from now on, and say where the watched ones spent their
 * time since the last call */
static QString fs_prof_report(const QList<QPair<DWORD, QString>> &watch)
{
  FsProfiler &p = fs_prof();
  std::lock_guard<std::mutex> guard(p.lock);
  p.lastAsk = GetTickCount64();
  if (!p.running)
  {
    p.running = true;
    std::thread(fs_prof_loop).detach();
  }

  QStringList parts;
  for (const FsProfThread &t : p.threads)
  {
    if (t.samples < 100)
      continue;
    QList<QPair<quint32, QString>> rows;
    for (auto it = t.where.constBegin(); it != t.where.constEnd(); ++it)
      rows.append(qMakePair(it.value(), it.key()));
    std::sort(rows.begin(), rows.end(),
              [](const QPair<quint32, QString> &a, const QPair<quint32, QString> &b) { return a.first > b.first; });
    QStringList kinds;
    for (const auto &row : rows)
    {
      const double share = 100.0 * row.first / t.samples;
      if (share < 2.0)
        continue;
      kinds << QString("%1 %2%").arg(row.second).arg(share, 0, 'f', 0);
    }
    /* The busiest places inside the core, so they can be matched to Dolphin's
     * functions afterwards */
    QList<QPair<quint32, quint64>> spots;
    for (auto it = t.coreSpots.constBegin(); it != t.coreSpots.constEnd(); ++it)
      spots.append(qMakePair(it.value(), it.key()));
    std::sort(spots.begin(), spots.end(),
              [](const QPair<quint32, quint64> &a, const QPair<quint32, quint64> &b) { return a.first > b.first; });
    QStringList hot;
    for (int i = 0; i < spots.size() && i < 12; i++)
    {
      const double share = 100.0 * spots[i].first / t.samples;
      if (share < 1.0)
        break;
      hot << QString("+0x%1 %2%").arg(spots[i].second, 0, 16).arg(share, 0, 'f', 1);
    }
    parts << QString("%1 [%2 samples]: %3%4")
               .arg(t.name).arg(t.samples).arg(kinds.join(", "))
               .arg(hot.isEmpty() ? QString() : QString(" (busiest core functions %1)").arg(hot.join(" ")));
  }

  /* Start over with the threads to watch now */
  p.threads.clear();
  for (const auto &w : watch)
  {
    if (w.first == p.samplerId)
      continue;
    FsProfThread t;
    t.id = w.first;
    t.name = w.second;
    p.threads.append(t);
  }

  if (parts.isEmpty())
    return QString();
  return QString("where the time went: %1").arg(parts.join("; "));
}

/* ---- Processor clock, Windows power plan, power throttling ----------------
 * The same fight runs anywhere from about 42 to 59 fps, so each speed line
 * also says how fast the processor was really running. Windows' own counter
 * "% Processor Performance" (what Task Manager's "Speed" uses) times the
 * nominal "Processor Frequency" gives each logical processor's actual clock.
 * pdh.dll and powrprof.dll are loaded on demand, so nothing is linked in. */

typedef LONG(WINAPI *FsPdhOpenQuery)(LPCWSTR, DWORD_PTR, HANDLE *);
typedef LONG(WINAPI *FsPdhAddEnglishCounter)(HANDLE, LPCWSTR, DWORD_PTR, HANDLE *);
typedef LONG(WINAPI *FsPdhCollectQueryData)(HANDLE);
typedef LONG(WINAPI *FsPdhGetFormattedCounterArray)(HANDLE, DWORD, LPDWORD, LPDWORD, void *);

struct FsPdhValue
{
  DWORD status;
  double value; /* PDH_FMT_COUNTERVALUE with PDH_FMT_DOUBLE */
};
struct FsPdhItem
{
  LPWSTR name;
  FsPdhValue value;
};

static QHash<QString, double> fs_pdh_values(FsPdhGetFormattedCounterArray get, HANDLE counter)
{
  QHash<QString, double> out;
  DWORD bytes = 0, count = 0;
  const DWORD FS_PDH_FMT_DOUBLE = 0x00000200, FS_PDH_FMT_NOCAP100 = 0x00008000;
  get(counter, FS_PDH_FMT_DOUBLE | FS_PDH_FMT_NOCAP100, &bytes, &count, nullptr);
  if (!bytes)
    return out;
  QByteArray buffer(static_cast<int>(bytes), 0);
  if (get(counter, FS_PDH_FMT_DOUBLE | FS_PDH_FMT_NOCAP100, &bytes, &count, buffer.data()) != 0)
    return out;
  const FsPdhItem *items = reinterpret_cast<const FsPdhItem *>(buffer.constData());
  for (DWORD i = 0; i < count; i++)
    if (items[i].name && items[i].value.status == 0)
      out.insert(QString::fromWCharArray(items[i].name), items[i].value.value);
  return out;
}

/* "processor clock: fastest core 3.98 GHz, average 2.10 GHz", since the last call */
static QString fs_clock_report()
{
  static bool tried = false;
  static HANDLE query = nullptr, perf = nullptr, freq = nullptr;
  static FsPdhCollectQueryData collect = nullptr;
  static FsPdhGetFormattedCounterArray getArray = nullptr;
  if (!tried)
  {
    tried = true;
    HMODULE pdh = LoadLibraryW(L"pdh.dll");
    if (!pdh)
      return QString();
    const auto open = reinterpret_cast<FsPdhOpenQuery>(reinterpret_cast<void *>(GetProcAddress(pdh, "PdhOpenQueryW")));
    const auto add = reinterpret_cast<FsPdhAddEnglishCounter>(reinterpret_cast<void *>(GetProcAddress(pdh, "PdhAddEnglishCounterW")));
    collect = reinterpret_cast<FsPdhCollectQueryData>(reinterpret_cast<void *>(GetProcAddress(pdh, "PdhCollectQueryData")));
    getArray = reinterpret_cast<FsPdhGetFormattedCounterArray>(reinterpret_cast<void *>(GetProcAddress(pdh, "PdhGetFormattedCounterArrayW")));
    if (!open || !add || !collect || !getArray || open(nullptr, 0, &query) != 0 ||
        add(query, L"\\Processor Information(*)\\% Processor Performance", 0, &perf) != 0 ||
        add(query, L"\\Processor Information(*)\\Processor Frequency", 0, &freq) != 0)
    {
      query = nullptr;
      return QString();
    }
    collect(query); /* starting point */
    return QString();
  }
  if (!query || collect(query) != 0)
    return QString();
  const QHash<QString, double> percent = fs_pdh_values(getArray, perf);
  const QHash<QString, double> mhz = fs_pdh_values(getArray, freq);
  double fastest = 0, total = -1;
  for (auto it = percent.constBegin(); it != percent.constEnd(); ++it)
  {
    if (!mhz.contains(it.key()))
      continue;
    const double actual = mhz.value(it.key()) * it.value() / 100.0;
    if (it.key().endsWith(QLatin1String("_Total")))
    {
      if (it.key() == QLatin1String("_Total"))
        total = actual;
      continue;
    }
    fastest = qMax(fastest, actual);
  }
  if (fastest <= 0)
    return QString();
  QString text = QString("processor clock: fastest core %1 GHz").arg(fastest / 1000.0, 0, 'f', 2);
  if (total > 0)
    text += QString(", average of all cores %1 GHz").arg(total / 1000.0, 0, 'f', 2);
  return text;
}

/* The counters are read on a thread of their own every 10 seconds, so the
 * emulator loop never waits on them. */
static std::mutex fs_clock_lock;
static QString fs_clock_latest;

static void fs_clock_loop()
{
  fs_clock_report(); /* starting point */
  for (;;)
  {
    Sleep(10000);
    const QString text = fs_clock_report();
    std::lock_guard<std::mutex> guard(fs_clock_lock);
    fs_clock_latest = text;
  }
}

static QString fs_clock_last()
{
  std::lock_guard<std::mutex> guard(fs_clock_lock);
  return fs_clock_latest;
}

/* "Windows power plan: Balanced", once */
static QString fs_power_plan()
{
  typedef DWORD(WINAPI *FsPowerGetActiveScheme)(HKEY, GUID **);
  typedef DWORD(WINAPI *FsPowerReadFriendlyName)(HKEY, const GUID *, const GUID *, const GUID *, UCHAR *, DWORD *);
  HMODULE powrprof = LoadLibraryW(L"powrprof.dll");
  if (!powrprof)
    return QString();
  const auto getActive = reinterpret_cast<FsPowerGetActiveScheme>(reinterpret_cast<void *>(GetProcAddress(powrprof, "PowerGetActiveScheme")));
  const auto readName = reinterpret_cast<FsPowerReadFriendlyName>(reinterpret_cast<void *>(GetProcAddress(powrprof, "PowerReadFriendlyName")));
  GUID *scheme = nullptr;
  if (!getActive || !readName || getActive(nullptr, &scheme) != 0 || !scheme)
    return QString();
  QString name;
  DWORD bytes = 0;
  if (readName(nullptr, scheme, nullptr, nullptr, nullptr, &bytes) == 0 && bytes)
  {
    QByteArray buffer(static_cast<int>(bytes), 0);
    if (readName(nullptr, scheme, nullptr, nullptr, reinterpret_cast<UCHAR *>(buffer.data()), &bytes) == 0)
      name = QString::fromWCharArray(reinterpret_cast<const wchar_t *>(buffer.constData()));
  }
  LocalFree(scheme);
  return name.isEmpty() ? QString() : QString("Windows power plan: %1").arg(name);
}

/* Ask Windows never to slow Mix-Up down to save power ("EcoQoS" / power
 * throttling, Windows 10 1709 and later): ControlMask on, StateMask off. */
static void fs_no_power_throttling()
{
  struct
  {
    ULONG Version, ControlMask, StateMask;
  } state = {1, 0x1 /* PROCESS_POWER_THROTTLING_EXECUTION_SPEED */, 0};
  typedef BOOL(WINAPI *FsSetProcessInformation)(HANDLE, int, LPVOID, DWORD);
  const auto set = reinterpret_cast<FsSetProcessInformation>(
    reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessInformation")));
  if (set)
    set(GetCurrentProcess(), 4 /* ProcessPowerThrottling */, &state, sizeof(state));
}

/* ---- A processor core each for Dolphin's two busy threads ------------------
 * Measured on an i7-7800X (6 cores, 12 logical processors) on one unchanging
 * Def Jam screen, three times each: both threads preferring one processor, as
 * Windows had set them up, 45 to 47 fps; SetThreadIdealProcessor with separate
 * cores 52 to 55; CPU sets 60; a hard affinity mask 59 to 60. CPU sets are the
 * default because Windows may still overrule them when it has to.
 * mixup.ini [performance] thread_placement = auto, cpusets, ideal, lock, off */

struct FsCore
{
  BYTE index = 0;           /* physical core, within the processor group */
  BYTE cache = 0;           /* cores with the same number share a last level cache */
  BYTE speed = 0;           /* efficiency class: higher is faster */
  KAFFINITY mask = 0;       /* its logical processors */
  QList<ULONG> sets;        /* their CPU set ids */
  QStringList processors;   /* their numbers, for the log */
};

typedef BOOL(WINAPI *FsGetSystemCpuSetInformation)(PSYSTEM_CPU_SET_INFORMATION, ULONG, PULONG, HANDLE, ULONG);
typedef BOOL(WINAPI *FsSetThreadSelectedCpuSets)(HANDLE, const ULONG *, ULONG);

/* The physical cores Mix-Up may use, in the processor group it runs in */
static QList<FsCore> fs_cores()
{
  QList<FsCore> cores;
  const auto get = reinterpret_cast<FsGetSystemCpuSetInformation>(
    reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetSystemCpuSetInformation")));
  if (!get)
    return cores;
  ULONG bytes = 0;
  get(nullptr, 0, &bytes, GetCurrentProcess(), 0);
  if (!bytes)
    return cores;
  QByteArray buffer(static_cast<int>(bytes), 0);
  if (!get(reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buffer.data()), bytes, &bytes, GetCurrentProcess(), 0))
    return cores;

  PROCESSOR_NUMBER here;
  GetCurrentProcessorNumberEx(&here);
  DWORD_PTR allowed = 0, system = 0;
  if (!GetProcessAffinityMask(GetCurrentProcess(), &allowed, &system))
    allowed = 0; /* 0 also means "more than one processor group": no limit known */

  for (ULONG at = 0; at + sizeof(SYSTEM_CPU_SET_INFORMATION) <= bytes;)
  {
    const auto *info = reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION *>(buffer.constData() + at);
    if (!info->Size)
      break;
    at += info->Size;
    if (info->Type != CpuSetInformation || info->CpuSet.Group != here.Group)
      continue;
    if (info->CpuSet.Allocated && !info->CpuSet.AllocatedToTargetProcess)
      continue; /* reserved for another program */
    const KAFFINITY bit = static_cast<KAFFINITY>(1) << info->CpuSet.LogicalProcessorIndex;
    if (allowed && !(allowed & bit))
      continue;
    int found = -1;
    for (int i = 0; i < cores.size(); i++)
      if (cores[i].index == info->CpuSet.CoreIndex)
        found = i;
    if (found < 0)
    {
      FsCore core;
      core.index = info->CpuSet.CoreIndex;
      core.cache = info->CpuSet.LastLevelCacheIndex;
      core.speed = info->CpuSet.EfficiencyClass;
      cores.append(core);
      found = static_cast<int>(cores.size()) - 1;
    }
    cores[found].mask |= bit;
    cores[found].sets << info->CpuSet.Id;
    cores[found].processors << QString::number(info->CpuSet.LogicalProcessorIndex);
  }
  std::sort(cores.begin(), cores.end(), [](const FsCore &a, const FsCore &b) { return a.index < b.index; });
  return cores;
}

/* Two different physical cores: the fastest kind the processor has, sharing a
 * cache when possible, and not the first core (Windows does much of its own
 * work there) when there are enough others */
static bool fs_pick_cores(const QList<FsCore> &all, FsCore *first, FsCore *second)
{
  BYTE fastest = 0;
  for (const FsCore &c : all)
    fastest = qMax(fastest, c.speed);
  QList<FsCore> cores;
  for (const FsCore &c : all)
    if (c.speed == fastest)
      cores << c;
  if (cores.size() < 2)
    cores = all;
  if (cores.size() < 2)
    return false;
  if (cores.size() >= 4)
    cores.removeFirst();
  for (int i = 0; i < cores.size(); i++)
    for (int j = i + 1; j < cores.size(); j++)
      if (cores[i].cache == cores[j].cache)
      {
        *first = cores[i];
        *second = cores[j];
        return true;
      }
  *first = cores[0];
  *second = cores[1];
  return true;
}

static bool fs_place_thread(HANDLE thread, const FsCore &core, const QString &method)
{
  if (method == QLatin1String("lock"))
    return SetThreadAffinityMask(thread, core.mask) != 0;
  if (method == QLatin1String("cpusets"))
  {
    static const auto set = reinterpret_cast<FsSetThreadSelectedCpuSets>(
      reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadSelectedCpuSets")));
    return set && set(thread, core.sets.constData(), static_cast<ULONG>(core.sets.size()));
  }
  return SetThreadIdealProcessor(thread, core.processors.first().toUInt()) != static_cast<DWORD>(-1);
}

static quint64 fs_filetime(const FILETIME &t);

/* Dolphin's newest "CPU thread", started after the calling emulator loop, so a
 * thread left over from an earlier game is never taken for this one's */
static HANDLE fs_find_cpu_thread(DWORD *id)
{
  static const auto getDescription = reinterpret_cast<FsGetThreadDescription>(
    reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription")));
  if (!getDescription)
    return nullptr;
  FILETIME created, exited, kernel, user;
  if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user))
    return nullptr;
  quint64 newest = fs_filetime(created);

  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  if (snap == INVALID_HANDLE_VALUE)
    return nullptr;
  HANDLE best = nullptr;
  THREADENTRY32 entry;
  entry.dwSize = sizeof(entry);
  for (BOOL ok = Thread32First(snap, &entry); ok; ok = Thread32Next(snap, &entry))
  {
    if (entry.th32OwnerProcessID != GetCurrentProcessId())
      continue;
    HANDLE thread = OpenThread(THREAD_SET_INFORMATION | THREAD_QUERY_INFORMATION | SYNCHRONIZE, FALSE, entry.th32ThreadID);
    if (!thread)
      continue;
    PWSTR text = nullptr;
    bool match = false;
    if (SUCCEEDED(getDescription(thread, &text)) && text)
    {
      match = QString::fromWCharArray(text).trimmed() == QLatin1String("CPU thread");
      LocalFree(text);
    }
    if (match && GetThreadTimes(thread, &created, &exited, &kernel, &user) && fs_filetime(created) >= newest)
    {
      newest = fs_filetime(created);
      if (best)
        CloseHandle(best);
      best = thread;
      *id = entry.th32ThreadID;
    }
    else
      CloseHandle(thread);
  }
  CloseHandle(snap);
  return best;
}

QString fs_place_threads()
{
  /* One set per emulator loop: every game start runs its own */
  struct State
  {
    HANDLE cpuThread = nullptr;
    int tries = 0;
    bool off = false;
    ~State()
    {
      if (cpuThread)
        CloseHandle(cpuThread);
    }
  };
  static thread_local State state;

  if (state.off)
    return QString();
  if (state.cpuThread)
  {
    if (WaitForSingleObject(state.cpuThread, 0) == WAIT_TIMEOUT)
      return QString(); /* placed, and still running */
    CloseHandle(state.cpuThread); /* Dolphin started over: place the new one */
    state.cpuThread = nullptr;
    state.tries = 0;
  }

  /* Look every call at first, then every tenth: a game in single core has no
   * second busy thread, and looking costs a little */
  state.tries++;
  if (state.tries > 10 && state.tries % 10)
    return QString();

  QString method = QSettings(QDir::current().filePath("mixup.ini"), QSettings::IniFormat)
                     .value("performance/thread_placement", "auto").toString().trimmed().toLower();
  if (method == QLatin1String("off") || method == QLatin1String("false"))
  {
    state.off = true;
    return QStringLiteral("threads: left where Windows puts them (mixup.ini thread_placement)");
  }

  DWORD id = 0;
  HANDLE cpuThread = fs_find_cpu_thread(&id);
  if (!cpuThread)
    return state.tries == 10
             ? QStringLiteral("threads: no separate CPU thread (single core), nothing to place")
             : QString();

  const QList<FsCore> cores = fs_cores();
  FsCore first, second;
  if (!fs_pick_cores(cores, &first, &second))
  {
    CloseHandle(cpuThread);
    state.off = true;
    return QStringLiteral("threads: fewer than two processor cores to choose from, left where Windows puts them");
  }

  /* With two or three cores the rest of Windows needs room too, so there the
   * threads only get a preference */
  if (method != QLatin1String("cpusets") && method != QLatin1String("ideal") && method != QLatin1String("lock"))
    method = cores.size() >= 4 ? QStringLiteral("cpusets") : QStringLiteral("ideal");
  bool done = fs_place_thread(GetCurrentThread(), first, method) && fs_place_thread(cpuThread, second, method);
  QString note;
  if (!done && method != QLatin1String("ideal"))
  {
    note = QString(" (%1 did not work, error %2)").arg(method).arg(GetLastError());
    method = QStringLiteral("ideal");
    done = fs_place_thread(GetCurrentThread(), first, method) && fs_place_thread(cpuThread, second, method);
  }
  state.cpuThread = cpuThread; /* kept, to notice when it ends */
  if (!done)
    return QString("threads: could not be placed, error %1").arg(GetLastError()) + note;
  return QString("threads: Mix-Up's emulator loop (%1) on processors %2, CPU thread (%3) on processors %4: "
                 "a core each, out of %5, method %6%7")
           .arg(GetCurrentThreadId()).arg(first.processors.join(QLatin1Char('+')))
           .arg(id).arg(second.processors.join(QLatin1Char('+')))
           .arg(cores.size()).arg(method, note);
}

static quint64 fs_filetime(const FILETIME &t)
{
  return (static_cast<quint64>(t.dwHighDateTime) << 32) | t.dwLowDateTime;
}

QString fs_thread_load_report(bool reset)
{
  static std::mutex lock;
  static QHash<DWORD, quint64> lastBusy; /* thread id -> kernel + user time, 100 ns units */
  static quint64 lastWall = 0;
  std::lock_guard<std::mutex> guard(lock);

  static bool once = false;
  static QString firstNote; /* shown with the first real report */
  if (!once)
  {
    once = true;
    fs_no_power_throttling();
    firstNote = fs_power_plan();
    std::thread(fs_clock_loop).detach();
  }
  if (reset)
  {
    lastBusy.clear();
    lastWall = 0;
  }

  FILETIME nowFt;
  GetSystemTimeAsFileTime(&nowFt);
  const quint64 wall = fs_filetime(nowFt);

  static const FsGetThreadDescription getDescription = reinterpret_cast<FsGetThreadDescription>(
    reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription")));

  const DWORD pid = GetCurrentProcessId();
  const DWORD self = GetCurrentThreadId();
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  if (snap == INVALID_HANDLE_VALUE)
    return QString();

  QHash<DWORD, quint64> busy;
  QHash<DWORD, QString> names;
  THREADENTRY32 entry;
  entry.dwSize = sizeof(entry);
  for (BOOL ok = Thread32First(snap, &entry); ok; ok = Thread32Next(snap, &entry))
  {
    if (entry.th32OwnerProcessID != pid)
      continue;
    HANDLE thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ThreadID);
    if (!thread)
      continue;
    FILETIME created, exited, kernel, user;
    if (GetThreadTimes(thread, &created, &exited, &kernel, &user))
      busy.insert(entry.th32ThreadID, fs_filetime(kernel) + fs_filetime(user));
    if (getDescription)
    {
      PWSTR text = nullptr;
      if (SUCCEEDED(getDescription(thread, &text)) && text)
      {
        names.insert(entry.th32ThreadID, QString::fromWCharArray(text));
        LocalFree(text);
      }
    }
    CloseHandle(thread);
  }
  CloseHandle(snap);

  QString report;
  QList<QPair<DWORD, QString>> watch;
  if (lastWall && wall > lastWall)
  {
    const double span = static_cast<double>(wall - lastWall);
    QList<QPair<double, QString>> rows;
    double total = 0;
    for (auto it = busy.constBegin(); it != busy.constEnd(); ++it)
    {
      const quint64 before = lastBusy.value(it.key(), 0);
      if (!lastBusy.contains(it.key()) || it.value() < before)
        continue;
      const double share = 100.0 * static_cast<double>(it.value() - before) / span;
      total += share;
      if (share < 15.0)
        continue;
      QString name = it.key() == self ? QStringLiteral("Mix-Up's emulator loop") : names.value(it.key()).trimmed();
      if (name.isEmpty())
        name = QString("thread %1").arg(it.key());
      rows.append(qMakePair(share, name));
      if (watch.size() < 4)
        watch.append(qMakePair(it.key(), name));
    }
    std::sort(rows.begin(), rows.end(),
              [](const QPair<double, QString> &a, const QPair<double, QString> &b) { return a.first > b.first; });
    QStringList parts;
    for (const auto &row : rows)
      parts << QString("%1 %2%").arg(row.second).arg(row.first, 0, 'f', 0);
    report = QString("busiest threads (100% = one processor core fully used): %1; all of Mix-Up %2%")
               .arg(parts.isEmpty() ? QStringLiteral("none above 15%") : parts.join(", "))
               .arg(total, 0, 'f', 0);
  }

  /* Always watch the emulator loop and Dolphin's CPU thread once they're known */
  bool haveSelf = false;
  for (const auto &w : watch)
    haveSelf = haveSelf || w.first == self;
  if (!haveSelf)
    watch.prepend(qMakePair(self, QStringLiteral("Mix-Up's emulator loop")));
  for (auto it = names.constBegin(); it != names.constEnd(); ++it)
  {
    bool have = false;
    for (const auto &w : watch)
      have = have || w.first == it.key();
    if (!have && it.value().trimmed() == QLatin1String("CPU thread"))
      watch.append(qMakePair(it.key(), it.value().trimmed()));
  }
  /* The profiler costs about a fifth of a processor core while it runs, so
   * it only runs when mixup.ini asks for it: [debug] profile=true */
  static const bool profiling = QSettings(QDir::current().filePath("mixup.ini"), QSettings::IniFormat)
                                  .value("debug/profile", false).toBool();
  const QString where = profiling ? fs_prof_report(watch) : QString(); /* after a reset, report is empty and this only starts over */
  if (!report.isEmpty())
  {
    const QString clock = fs_clock_last();
    if (!clock.isEmpty())
      report += QStringLiteral("; ") + clock;
    if (!where.isEmpty())
      report += QStringLiteral("; ") + where;
  }
  if (!report.isEmpty() && !firstNote.isEmpty())
  {
    report = firstNote + QStringLiteral("; ") + report;
    firstNote.clear();
  }

  lastBusy = busy;
  lastWall = wall;
  return report;
}

#else

QString fs_thread_load_report(bool)
{
  return QString();
}

QString fs_place_threads()
{
  return QString();
}

#endif
