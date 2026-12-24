#include "FsLog.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QFile>

#include <condition_variable>
#include <mutex>
#include <thread>

namespace
{

class FsLogWriter
{
public:
  FsLogWriter()
    : m_path(QCoreApplication::applicationDirPath() + "/mixup.log")
    , m_thread([this]() { run(); })
  {
  }

  /* Runs when Mix-Up ends: writes what is left, then stops the thread */
  ~FsLogWriter()
  {
    {
      std::lock_guard<std::mutex> guard(m_lock);
      m_stop = true;
    }
    m_wake.notify_one();
    if (m_thread.joinable())
      m_thread.join();
  }

  void add(const QByteArray &text)
  {
    {
      std::lock_guard<std::mutex> guard(m_lock);
      m_pending += text;
    }
    m_wake.notify_one();
  }

private:
  void run()
  {
    for (;;)
    {
      QByteArray text;
      bool stop = false;
      {
        std::unique_lock<std::mutex> guard(m_lock);
        m_wake.wait(guard, [this]() { return m_stop || !m_pending.isEmpty(); });
        text.swap(m_pending);
        stop = m_stop;
      }
      /* Opened for each write, not kept open, so the log can be copied, moved
       * or deleted while Mix-Up runs */
      if (!text.isEmpty())
      {
        QFile file(m_path);
        if (file.open(QIODevice::Append | QIODevice::Text))
          file.write(text);
      }
      if (stop)
        return;
    }
  }

  const QString m_path;
  std::mutex m_lock;
  std::condition_variable m_wake;
  QByteArray m_pending;
  bool m_stop = false;
  std::thread m_thread; /* last: it uses everything above */
};

} // namespace

void fs_log_write(const QString &line)
{
  static FsLogWriter writer;
  writer.add((line + QLatin1Char('\n')).toUtf8());
}
