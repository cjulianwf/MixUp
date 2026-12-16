#include "FsLoading.h"

#include <QFont>
#include <QFontMetrics>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>

/* derailleur: the icon appears after 400 ms, then hops every 500 ms for 300 ms */
#define FS_LOADING_ICON_DELAY_MS 400
#define FS_LOADING_HOP_EVERY_MS 500
#define FS_LOADING_HOP_MS 300

FsLoading::FsLoading(QWidget *parent)
  : QLabel(parent)
  , m_emblem(":/mixup/mixup_emblem.png")
{
  m_tick.setInterval(16);
  connect(&m_tick, &QTimer::timeout, this, [this]() { update(); });
}

void FsLoading::showEvent(QShowEvent *event)
{
  QLabel::showEvent(event);
  m_shown.start();
  m_tick.start();
}

void FsLoading::hideEvent(QHideEvent *event)
{
  m_tick.stop();
  QLabel::hideEvent(event);
}

void FsLoading::paintEvent(QPaintEvent *)
{
  QPainter p(this);
  const int w = width();
  const int h = height();

  p.setRenderHint(QPainter::Antialiasing, true);
  p.setRenderHint(QPainter::SmoothPixmapTransform, true);

  /* Plain black, with only the text and the emblem */
  p.fillRect(rect(), Qt::black);

  /* The text lines, stacked and centred */
  const QStringList lines = text().split('\n', Qt::SkipEmptyParts);
  QFont big = font();
  big.setPixelSize(qMax(20, h / 16));
  big.setBold(true);
  QFont smallFont = font();
  smallFont.setPixelSize(qMax(14, h / 30));

  int total = 0;
  const int flags = Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap;
  auto lineHeight = [&](int i) {
    return QFontMetrics(i == 0 ? big : smallFont).boundingRect(QRect(0, 0, w - 80, 10000), flags, lines[i]).height();
  };
  for (int i = 0; i < lines.size(); i++)
    total += lineHeight(i) + h / 80;

  int y = (h - total) / 2;

  for (int i = 0; i < lines.size(); i++)
  {
    const QFont &f = (i == 0) ? big : smallFont;
    const int lh = lineHeight(i);
    const QRect r(40, y, w - 80, lh);

    p.setFont(f);
    p.setPen(QColor(0, 0, 0, 160));
    p.drawText(r.translated(2, 2), flags, lines[i]);
    p.setPen(i == 0 ? QColor("#F5F5F0") : QColor("#B4B4C0"));
    p.drawText(r, flags, lines[i]);
    y += lh + h / 80;
  }

  /* The bouncing emblem, bottom-right, as derailleur's loading sprite */
  const qint64 t = m_shown.isValid() ? m_shown.elapsed() : 0;
  if (!m_emblem.isNull() && t >= FS_LOADING_ICON_DELAY_MS)
  {
    const int size = qBound(40, h / 11, 96);
    const qint64 phase = (t - FS_LOADING_ICON_DELAY_MS) % FS_LOADING_HOP_EVERY_MS;
    const double hop = phase < FS_LOADING_HOP_MS
      ? qSin(M_PI * double(phase) / FS_LOADING_HOP_MS) : 0.0;
    const int lift = int(size * 0.25 * hop);

    p.drawPixmap(QRect(w - size - 40, h - size - 40 - lift, size, size), m_emblem);
  }
}
