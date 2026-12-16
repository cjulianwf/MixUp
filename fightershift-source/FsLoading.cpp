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
  , m_wordmark(":/mixup/mixup_wordmark.png")
  , m_emblem(":/mixup/mixup_icon.png")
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

  /* Background: near-black with the logo's orange / blue split, cut on a slant */
  p.fillRect(rect(), QColor("#0B0B10"));
  {
    QPainterPath top;
    top.moveTo(0, 0);
    top.lineTo(w, 0);
    top.lineTo(w, h * 0.38);
    top.lineTo(0, h * 0.62);
    top.closeSubpath();
    QLinearGradient g(0, 0, 0, h * 0.62);
    g.setColorAt(0.0, QColor(255, 74, 28, 0));
    g.setColorAt(1.0, QColor(255, 74, 28, 38));
    p.fillPath(top, g);

    QPainterPath bottom;
    bottom.moveTo(0, h * 0.62 + 8);
    bottom.lineTo(w, h * 0.38 + 8);
    bottom.lineTo(w, h);
    bottom.lineTo(0, h);
    bottom.closeSubpath();
    QLinearGradient g2(0, h * 0.38, 0, h);
    g2.setColorAt(0.0, QColor(31, 182, 255, 38));
    g2.setColorAt(1.0, QColor(31, 182, 255, 0));
    p.fillPath(bottom, g2);

    /* the white cut */
    QPainterPath cut;
    cut.moveTo(0, h * 0.62);
    cut.lineTo(w, h * 0.38);
    cut.lineTo(w, h * 0.38 + 8);
    cut.lineTo(0, h * 0.62 + 8);
    cut.closeSubpath();
    p.fillPath(cut, QColor(245, 245, 240, 40));
  }

  /* Wordmark, then the text lines, stacked and centred */
  const QStringList lines = text().split('\n', Qt::SkipEmptyParts);
  QFont big = font();
  big.setPixelSize(qMax(20, h / 16));
  big.setBold(true);
  QFont small = font();
  small.setPixelSize(qMax(14, h / 30));

  const int markW = qMin(w * 6 / 10, 900);
  const QPixmap mark = m_wordmark.isNull()
    ? QPixmap()
    : m_wordmark.scaledToWidth(markW, Qt::SmoothTransformation);
  int total = mark.height() + h / 14;
  const int flags = Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap;
  auto lineHeight = [&](int i) {
    return QFontMetrics(i == 0 ? big : small).boundingRect(QRect(0, 0, w - 80, 10000), flags, lines[i]).height();
  };
  for (int i = 0; i < lines.size(); i++)
    total += lineHeight(i) + h / 80;

  int y = (h - total) / 2;
  if (!mark.isNull())
  {
    p.drawPixmap((w - mark.width()) / 2, y, mark);
    y += mark.height();
  }
  y += h / 14;

  for (int i = 0; i < lines.size(); i++)
  {
    const QFont &f = (i == 0) ? big : small;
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
    const int size = qBound(64, h / 7, 160);
    const qint64 phase = (t - FS_LOADING_ICON_DELAY_MS) % FS_LOADING_HOP_EVERY_MS;
    const double hop = phase < FS_LOADING_HOP_MS
      ? qSin(M_PI * double(phase) / FS_LOADING_HOP_MS) : 0.0;
    const int lift = int(size * 0.25 * hop);

    p.drawPixmap(QRect(w - size - 32, h - size - 32 - lift, size, size), m_emblem);
  }
}
