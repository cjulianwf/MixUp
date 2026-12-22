#ifndef FS_SETTINGS_PAGE_H
#define FS_SETTINGS_PAGE_H

#include "FsPage.h"

/**
 * Settings: the look (Midnight or Arcade, the same screens and options in
 * both), controllers with a button test, the ready-up screen, button
 * pictures, and the defaults for a new match. Saved in mixup.ini.
 */
class FsSettingsPage : public FsPage
{
  Q_OBJECT

public:
  explicit FsSettingsPage(QWidget *parent = nullptr);

  bool padPressed(int player, int button) override;

signals:
  /// A default for new matches changed
  void defaultsChanged();

protected:
  qreal buildItems(QVector<Item> &items, qreal width, qreal height) override;
  void paintPage(QPainter &p) override;
  void activate(int id, int player) override;
  bool otherButton(int player, int button) override;

private:
  struct Row
  {
    QString title, help;
    qreal y = 0, h = 0;
  };
  QList<Row> m_rows;
  QRectF m_themeBox, m_padBox;
  qreal m_optX = 300;
  int m_lastButton[4] = { -1, -1, -1, -1 };
};

#endif
