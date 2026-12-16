#ifndef FS_LOADING_H
#define FS_LOADING_H

#include <QElapsedTimer>
#include <QLabel>
#include <QPixmap>
#include <QTimer>

/**
 * The screen shown while the next game loads, modelled on derailleur's loading
 * overlay (DrOverlay): a card with the Mix-Up wordmark and the text set with
 * setText(), plus the Mix-Up emblem bouncing in the bottom-right corner. Like
 * derailleur, the emblem only appears after a short delay, so a quick load
 * never flashes it.
 */
class FsLoading : public QLabel
{
public:
  explicit FsLoading(QWidget *parent = nullptr);

protected:
  void paintEvent(QPaintEvent *event) override;
  void showEvent(QShowEvent *event) override;
  void hideEvent(QHideEvent *event) override;

private:
  QPixmap m_wordmark;
  QPixmap m_emblem;
  QTimer m_tick;
  QElapsedTimer m_shown;
};

#endif
