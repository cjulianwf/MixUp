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
#include <QElapsedTimer>
#include <QHash>
#include <QSettings>
#include <QList>
#include <QPair>
#include <QStringList>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>

typedef HRESULT(WINAPI *FsGetThreadDescription)(HANDLE, PWSTR *);
typedef HRESULT(WINAPI *FsSetThreadDescription)(HANDLE, PCWSTR);
typedef LONG(NTAPI *FsNtGetNextThread)(HANDLE, HANDLE, ACCESS_MASK, ULONG, ULONG, PHANDLE);

/* Calls visit(handle, id) for each of Mix-Up's own running threads, opened with
 * these rights. visit returns true to keep the handle (and close it later).
 * Windows' usual list (CreateToolhelp32Snapshot) holds every thread on the PC:
 * with 7000 of them, going through it took up to a tenth of a second, a visible
 * stutter on the emulator loop. NtGetNextThread goes through Mix-Up's own
 * threads only (0.4 ms on the same PC); the list is there if it's missing. */
template <typename Visit>
static void fs_each_own_thread(DWORD access, Visit visit)
{
  const auto running = [](HANDLE thread) {
    DWORD code = 0;
    return GetExitCodeThread(thread, &code) && code == STILL_ACTIVE;
  };

  static const auto next = reinterpret_cast<FsNtGetNextThread>(
    reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtGetNextThread")));
  if (next)
  {
    bool any = false, keep = false;
    HANDLE previous = nullptr;
    for (;;)
    {
      HANDLE thread = nullptr;
      const LONG status = next(GetCurrentProcess(), previous, access, 0, 0, &thread);
      if (previous && !keep)
        CloseHandle(previous);
      if (status != 0 || !thread)
        break;
      any = true;
      keep = running(thread) && visit(thread, GetThreadId(thread));
      previous = thread;
    }
    if (any)
      return;
  }

  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  if (snap == INVALID_HANDLE_VALUE)
    return;
  THREADENTRY32 entry;
  entry.dwSize = sizeof(entry);
  for (BOOL ok = Thread32First(snap, &entry); ok; ok = Thread32Next(snap, &entry))
  {
    if (entry.th32OwnerProcessID != GetCurrentProcessId())
      continue;
    HANDLE thread = OpenThread(access, FALSE, entry.th32ThreadID);
    if (!thread)
      continue;
    if (!running(thread) || !visit(thread, entry.th32ThreadID))
      CloseHandle(thread);
  }
  CloseHandle(snap);
}

/* The processors (bit per logical processor) the emulator loop [0] and the
 * core's busy threads [1], [2] were given, for the clock in the report. 0: none. */
static std::atomic<quint64> fs_placed_on[3];
static std::atomic<bool> fs_placed_named{ true }; /* [1] is Dolphin's CPU thread */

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

/* "processor clock: fastest core 3.98 GHz, average of all cores 2.10 GHz", since
 * the last call, and the clock of the processors the emulator's own threads were
 * given: the fastest core may be running something else. */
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

  /* The counters are named "0,3"; the first number is only certain to match the
   * processor numbers used here when there is just one such group */
  bool oneGroup = true;
  for (auto it = percent.constBegin(); it != percent.constEnd(); ++it)
    oneGroup = oneGroup && (it.key() == QLatin1String("_Total") || it.key().startsWith(QLatin1String("0,")));
  QStringList own;
  for (int i = 0; oneGroup && i < 3; i++)
  {
    const quint64 mask = fs_placed_on[i].load();
    QStringList numbers, clocks;
    for (int n = 0; n < 64; n++)
    {
      const QString key = QString("0,%1").arg(n);
      if (!(mask >> n & 1) || !percent.contains(key) || !mhz.contains(key))
        continue;
      numbers << QString::number(n);
      clocks << QString::number(mhz.value(key) * percent.value(key) / 100000.0, 'f', 2);
    }
    if (numbers.isEmpty())
      continue;
    const QString who = i == 0 ? QStringLiteral("emulator loop")
                      : fs_placed_named.load() ? QStringLiteral("CPU thread") : QString("busy thread %1").arg(i);
    own << QString("%1 on %2 at %3 GHz").arg(who, numbers.join(QLatin1Char('+')), clocks.join(QLatin1Char('+')));
  }
  if (!own.isEmpty())
    text += QStringLiteral("; ") + own.join(QStringLiteral(", "));
  return text;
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

/* ---- A processor core each for an emulator's busy threads ------------------
 * Measured on an i7-7800X (6 cores, 12 logical processors) on one unchanging
 * Def Jam screen, three times each: both threads preferring one processor, as
 * Windows had set them up, 45 to 47 fps; SetThreadIdealProcessor with separate
 * cores 52 to 55; CPU sets 60; a hard affinity mask 59 to 60. CPU sets are the
 * default because Windows may still overrule them when it has to.
 * LRPS2 has three (the loop, the PS2's processor and, with MTVU, its VU1): in a
 * MTV Celebrity Deathmatch fight at 60 fps, a core each took a frame from about
 * 10.2 to 8.4 ms, three times out of three.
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

/* As many different physical cores as asked for: the fastest kind the
 * processor has, sharing a cache when possible, and not the first core (Windows
 * does much of its own work there) when there are enough others. Empty when
 * there are too few. */
static QList<FsCore> fs_pick_cores(const QList<FsCore> &all, int count)
{
  BYTE fastest = 0;
  for (const FsCore &c : all)
    fastest = qMax(fastest, c.speed);
  QList<FsCore> cores;
  for (const FsCore &c : all)
    if (c.speed == fastest)
      cores << c;
  if (cores.size() < count)
  {
    cores = all;
    std::stable_sort(cores.begin(), cores.end(), [](const FsCore &a, const FsCore &b) { return a.speed > b.speed; });
  }
  if (cores.size() < count)
    return QList<FsCore>();
  if (cores.size() >= 4 && cores.size() > count)
    cores.removeFirst();
  for (int i = 0; i < cores.size(); i++)
  {
    QList<FsCore> together;
    for (int j = i; j < cores.size() && together.size() < count; j++)
      if (cores[j].cache == cores[i].cache)
        together << cores[j];
    if (together.size() == count)
      return together;
  }
  return cores.mid(0, count);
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

/* A busy thread to place next to the emulator loop */
struct FsBusyThread
{
  DWORD id = 0;
  HANDLE handle = nullptr;
  QString name;
  quint64 busy = 0;
};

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

  HANDLE best = nullptr;
  fs_each_own_thread(THREAD_SET_INFORMATION | THREAD_QUERY_INFORMATION | SYNCHRONIZE, [&](HANDLE thread, DWORD threadId) {
    PWSTR text = nullptr;
    bool match = false;
    if (SUCCEEDED(getDescription(thread, &text)) && text)
    {
      match = QString::fromWCharArray(text).trimmed() == QLatin1String("CPU thread");
      LocalFree(text);
    }
    if (!match || !GetThreadTimes(thread, &created, &exited, &kernel, &user) || fs_filetime(created) < newest)
      return false;
    newest = fs_filetime(created);
    if (best)
      CloseHandle(best);
    best = thread;
    *id = threadId;
    return true;
  });
  return best;
}

/* Whether a thread began in the emulator core's DLL (QRetro loads each core from
 * a copy named qretro_<id>.dll), not in the graphics driver, Qt or Windows */
static bool fs_from_core(HANDLE thread)
{
  typedef LONG(WINAPI *FsNtQueryInformationThread)(HANDLE, int, PVOID, ULONG, PULONG);
  static const auto query = reinterpret_cast<FsNtQueryInformationThread>(
    reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread")));
  PVOID start = nullptr;
  if (!query || query(thread, 9 /* ThreadQuerySetWin32StartAddress */, &start, sizeof(start), nullptr) != 0 || !start)
    return false;
  HMODULE module = nullptr;
  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCWSTR>(start), &module) || !module)
    return false;
  wchar_t path[MAX_PATH * 2];
  const DWORD n = GetModuleFileNameW(module, path, MAX_PATH * 2);
  const QString file = QString::fromWCharArray(path, static_cast<int>(n)).section(QLatin1Char('\\'), -1).toLower();
  return file.startsWith(QLatin1String("qretro_")) || file.contains(QLatin1String("libretro"));
}

#define FS_BUSY_SPAN 30000000ull /* measure for at least 3 s (100 ns units) */
#define FS_BUSY_SHARE 0.15       /* of one processor core */

/* LRPS2 names none of its threads, so they are found by what they do: started
 * by the core, after the calling emulator loop (so never an earlier game's), and
 * busy since the last look. The busiest first, "count" at most. The first look
 * only takes the starting point. */
static QList<FsBusyThread> fs_find_busy_threads(int count, QHash<DWORD, quint64> *last, quint64 *lastWall)
{
  QList<FsBusyThread> found;
  FILETIME created, exited, kernel, user, nowFt;
  GetSystemTimeAsFileTime(&nowFt);
  const quint64 wall = fs_filetime(nowFt);
  const quint64 span = wall - *lastWall;
  if (*lastWall && span < FS_BUSY_SPAN)
    return found;
  if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user))
    return found;
  const quint64 loopCreated = fs_filetime(created);

  QHash<DWORD, quint64> now;
  fs_each_own_thread(THREAD_SET_INFORMATION | THREAD_QUERY_INFORMATION | SYNCHRONIZE, [&](HANDLE thread, DWORD id) {
    if (id == GetCurrentThreadId() || !GetThreadTimes(thread, &created, &exited, &kernel, &user) ||
        fs_filetime(created) < loopCreated || !fs_from_core(thread))
      return false;
    const quint64 total = fs_filetime(kernel) + fs_filetime(user);
    now.insert(id, total);
    const auto before = last->constFind(id);
    if (!*lastWall || before == last->constEnd() || total <= *before ||
        static_cast<double>(total - *before) < FS_BUSY_SHARE * static_cast<double>(span))
      return false;
    FsBusyThread t;
    t.id = id;
    t.handle = thread;
    t.busy = total - *before;
    t.name = QString("the core's %1% busy thread")
               .arg(100.0 * static_cast<double>(t.busy) / static_cast<double>(span), 0, 'f', 0);
    found << t;
    return true;
  });
  *last = now;
  *lastWall = wall;
  std::sort(found.begin(), found.end(), [](const FsBusyThread &a, const FsBusyThread &b) { return a.busy > b.busy; });
  while (found.size() > count)
    CloseHandle(found.takeLast().handle);
  return found;
}

QString fs_place_threads(bool named)
{
  /* One set per emulator loop: every game start runs its own */
  struct State
  {
    QList<HANDLE> placed;
    QHash<DWORD, quint64> busy;
    quint64 wall = 0;
    int tries = 0;
    bool off = false;
    QString method; /* mixup.ini's, read once: this runs on the emulator loop */
    void clear()
    {
      for (HANDLE h : placed)
        CloseHandle(h);
      placed.clear();
      busy.clear();
      wall = 0;
      tries = 0;
    }
    ~State() { clear(); }
  };
  static thread_local State state;

  if (state.off)
    return QString();
  if (!state.placed.isEmpty())
  {
    bool running = true;
    for (HANDLE h : state.placed)
      running = running && WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
    if (running)
      return QString(); /* placed, and still running */
    state.clear(); /* the emulator started over: place the new ones */
  }

  /* Look every call at first, then every tenth: a game in single core has no
   * second busy thread, and looking costs a little */
  state.tries++;
  if (state.tries == 1)
    for (auto &on : fs_placed_on)
      on = 0;
  if (state.tries > 10 && state.tries % 10)
    return QString();

  if (state.method.isEmpty())
    state.method = QSettings(QDir::current().filePath("mixup.ini"), QSettings::IniFormat)
                     .value("performance/thread_placement", "auto").toString().trimmed().toLower();
  QString method = state.method;
  if (method == QLatin1String("off") || method == QLatin1String("false"))
  {
    state.off = true;
    return QStringLiteral("threads: left where Windows puts them (mixup.ini thread_placement)");
  }

  QList<FsBusyThread> others;
  if (named)
  {
    FsBusyThread cpu;
    cpu.handle = fs_find_cpu_thread(&cpu.id);
    cpu.name = QStringLiteral("CPU thread");
    if (!cpu.handle)
      return state.tries == 10
               ? QStringLiteral("threads: no separate CPU thread (single core), nothing to place")
               : QString();
    others << cpu;
  }
  else
  {
    others = fs_find_busy_threads(2, &state.busy, &state.wall);
    /* Wait for both, unless this game clearly keeps only one busy */
    if (others.isEmpty() || (others.size() < 2 && state.tries < 30))
    {
      for (const FsBusyThread &t : others)
        CloseHandle(t.handle);
      return QString();
    }
  }
  const auto closeAll = [&others]() {
    for (const FsBusyThread &t : others)
      CloseHandle(t.handle);
  };

  const int count = static_cast<int>(others.size()) + 1;
  const QList<FsCore> cores = fs_cores();
  const QList<FsCore> picked = fs_pick_cores(cores, count);
  if (picked.isEmpty())
  {
    closeAll();
    state.off = true;
    return QString("threads: fewer than %1 processor cores to choose from, left where Windows puts them").arg(count);
  }

  /* The rest of Windows needs room too: without two cores to spare, or when
   * some of the picked ones are of a slower kind, the threads only get a
   * preference */
  if (method != QLatin1String("cpusets") && method != QLatin1String("ideal") && method != QLatin1String("lock"))
    method = cores.size() >= count + 2 && picked.first().speed == picked.last().speed ? QStringLiteral("cpusets")
                                                                                      : QStringLiteral("ideal");
  const auto placeAll = [&]() {
    bool ok = fs_place_thread(GetCurrentThread(), picked[0], method);
    for (int i = 0; ok && i < others.size(); i++)
      ok = fs_place_thread(others[i].handle, picked[i + 1], method);
    return ok;
  };
  bool done = placeAll();
  QString note;
  if (!done && method != QLatin1String("ideal"))
  {
    note = QString(" (%1 did not work, error %2)").arg(method).arg(GetLastError());
    method = QStringLiteral("ideal");
    done = placeAll();
  }
  const DWORD error = GetLastError();
  for (const FsBusyThread &t : others)
    state.placed << t.handle; /* kept, to notice when they end */
  if (!done)
    return QString("threads: could not be placed, error %1").arg(error) + note;
  fs_placed_named = named;
  for (int i = 0; i < 3; i++)
    fs_placed_on[i] = i < picked.size() ? static_cast<quint64>(picked[i].mask) : 0;
  QString text = QString("threads: Mix-Up's emulator loop (%1) on processors %2")
                   .arg(GetCurrentThreadId()).arg(picked[0].processors.join(QLatin1Char('+')));
  for (int i = 0; i < others.size(); i++)
    text += QString(", ") + others[i].name + QString(" (%1) on processors %2")
                                               .arg(others[i].id).arg(picked[i + 1].processors.join(QLatin1Char('+')));
  return text + QString(": a core each, out of %1, method ").arg(cores.size()) + method + note;
}

static quint64 fs_filetime(const FILETIME &t)
{
  return (static_cast<quint64>(t.dwHighDateTime) << 32) | t.dwLowDateTime;
}

/* self: the emulator loop's thread. Only the report's own thread calls this. */
static QString fs_thread_load_report(DWORD self, bool reset)
{
  static QHash<DWORD, quint64> lastBusy; /* thread id -> kernel + user time, 100 ns units */
  static quint64 lastWall = 0;

  static bool once = false;
  static QString firstNote; /* shown with the first real report */
  if (!once)
  {
    once = true;
    fs_no_power_throttling();
    firstNote = fs_power_plan();
  }
  /* The clock since the last call, so over the same seconds as the threads */
  const QString clock = fs_clock_report();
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

  QHash<DWORD, quint64> busy;
  QHash<DWORD, QString> names;
  fs_each_own_thread(THREAD_QUERY_LIMITED_INFORMATION, [&](HANDLE thread, DWORD id) {
    FILETIME created, exited, kernel, user;
    if (GetThreadTimes(thread, &created, &exited, &kernel, &user))
      busy.insert(id, fs_filetime(kernel) + fs_filetime(user));
    if (getDescription)
    {
      PWSTR text = nullptr;
      if (SUCCEEDED(getDescription(thread, &text)) && text)
      {
        names.insert(id, QString::fromWCharArray(text));
        LocalFree(text);
      }
    }
    return false;
  });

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

/* The report is made on a thread of its own at the lowest priority. The emulator
 * loop only leaves a request and, some frames later, picks up the finished text:
 * it never waits, not even for a lock (try_to_lock). */
struct FsReporter
{
  HANDLE wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  std::atomic<DWORD> loop{ 0 };       /* the emulator loop's thread id */
  std::atomic<bool> reset{ false };
  std::atomic<quint32> round{ 0 };    /* one more with each reset: older text is dropped */
  std::atomic<bool> ready{ false };
  std::mutex lock;                    /* for the two below */
  QString text;
  quint32 textRound = 0;
};

static void fs_reporter_loop(FsReporter *r)
{
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
  if (const auto setDescription = reinterpret_cast<FsSetThreadDescription>(
        reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadDescription"))))
    setDescription(GetCurrentThread(), L"Mix-Up's speed report");
  while (WaitForSingleObject(r->wake, INFINITE) == WAIT_OBJECT_0)
  {
    const quint32 round = r->round.load(); /* before reset, which is set first */
    const bool reset = r->reset.exchange(false);
    QElapsedTimer timer;
    timer.start();
    QString text = fs_thread_load_report(r->loop.load(), reset);
    if (text.isEmpty())
      continue;
    text += QString("; this report took %1 ms on its own thread").arg(timer.nsecsElapsed() / 1e6, 0, 'f', 1);
    {
      std::lock_guard<std::mutex> guard(r->lock);
      r->text = text;
      r->textRound = round;
    }
    r->ready = true;
  }
}

static FsReporter &fs_reporter()
{
  /* Never deleted: its thread runs until the program ends */
  static FsReporter *reporter = []() {
    auto *r = new FsReporter;
    std::thread(fs_reporter_loop, r).detach();
    return r;
  }();
  return *reporter;
}

void fs_thread_load_ask(bool reset)
{
  FsReporter &r = fs_reporter();
  r.loop = GetCurrentThreadId();
  if (reset)
  {
    r.reset = true;
    r.round++;
  }
  SetEvent(r.wake);
}

QString fs_thread_load_take()
{
  FsReporter &r = fs_reporter();
  if (!r.ready.load())
    return QString();
  std::unique_lock<std::mutex> guard(r.lock, std::try_to_lock);
  if (!guard.owns_lock())
    return QString(); /* next frame, then */
  r.ready = false;
  QString text;
  text.swap(r.text);
  return r.textRound == r.round.load() ? text : QString();
}

#else

void fs_thread_load_ask(bool)
{
}

QString fs_thread_load_take()
{
  return QString();
}

QString fs_place_threads(bool)
{
  return QString();
}

#endif
