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

#include <QHash>
#include <QList>
#include <QPair>
#include <QStringList>
#include <algorithm>
#include <mutex>

typedef HRESULT(WINAPI *FsGetThreadDescription)(HANDLE, PWSTR *);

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

  lastBusy = busy;
  lastWall = wall;
  return report;
}

#else

QString fs_thread_load_report(bool)
{
  return QString();
}

#endif
