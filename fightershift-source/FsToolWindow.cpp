#include "FsToolWindow.h"

#include "FsTheme.h"
#include "FsUi.h"

#include <QPainter>
#include <QVBoxLayout>

#include <QCloseEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QListWidget>
#include <QStackedWidget>

FsToolWindow::FsToolWindow(QWidget *parent)
  : QWidget(parent)
{
  setWindowTitle("Mix-Up");
  resize(1320, 860);
  setMinimumSize(1000, 700);

  m_sidebar = new QListWidget();
  m_sidebar->setObjectName("fsSidebar");
  m_sidebar->setFrameShape(QFrame::NoFrame);
  m_sidebar->setFocusPolicy(Qt::NoFocus);
  m_sidebar->setFixedWidth(200);

  /* The Mix-Up name above the sidebar */
  class Head : public QWidget
  {
  public:
    Head()
    {
      setObjectName("fsSidebarHead");
      setFixedSize(200, 92);
      setAttribute(Qt::WA_StyledBackground);
      connect(FsThemeNotifier::instance(), &FsThemeNotifier::changed, this, qOverload<>(&QWidget::update));
    }

  protected:
    void paintEvent(QPaintEvent *e) override
    {
      QWidget::paintEvent(e);
      QPainter p(this);
      p.setRenderHint(QPainter::Antialiasing);
      p.setRenderHint(QPainter::SmoothPixmapTransform);
      p.drawPixmap(18, 26, fs_logo(40));
      fs_draw_wordmark(p, QPointF(68, 58), fs_theme().id == "arcade" ? 30 : 34);
      p.setPen(fs_theme().line);
      p.drawLine(16, height() - 1, width() - 16, height() - 1);
    }
  };
  auto *side = new QWidget(this);
  auto *sideLayout = new QVBoxLayout(side);
  sideLayout->setContentsMargins(0, 0, 0, 0);
  sideLayout->setSpacing(0);
  sideLayout->addWidget(new Head());
  sideLayout->addWidget(m_sidebar, 1);

  m_stack = new QStackedWidget(this);

  connect(m_sidebar, &QListWidget::currentItemChanged, this,
    [this](QListWidgetItem *current, QListWidgetItem *) {
      if (current && current->data(Qt::UserRole).isValid())
        m_stack->setCurrentIndex(current->data(Qt::UserRole).toInt());
    });

  auto *layout = new QHBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  layout->addWidget(side);
  layout->addWidget(m_stack, 1);
}

void FsToolWindow::addTool(const QString &name, QWidget *page)
{
  const int index = m_stack->addWidget(page);
  auto *item = new QListWidgetItem(name);

  item->setData(Qt::UserRole, index);
  m_sidebar->addItem(item);
  if (!m_sidebar->currentItem())
    m_sidebar->setCurrentItem(item);
}

QListWidgetItem *FsToolWindow::toolRow(QWidget *page) const
{
  const int index = m_stack->indexOf(page);

  for (int i = 0; index >= 0 && i < m_sidebar->count(); i++)
    if (m_sidebar->item(i)->data(Qt::UserRole).toInt() == index)
      return m_sidebar->item(i);
  return nullptr;
}

void FsToolWindow::selectTool(QWidget *page)
{
  if (QListWidgetItem *row = toolRow(page))
    m_sidebar->setCurrentItem(row);
}

void FsToolWindow::setToolEnabled(QWidget *page, bool enabled)
{
  QListWidgetItem *row = toolRow(page);

  if (!row)
    return;
  row->setFlags(enabled ? (row->flags() | Qt::ItemIsEnabled) : (row->flags() & ~Qt::ItemIsEnabled));
  page->setEnabled(enabled);
}

QWidget *FsToolWindow::currentTool() const
{
  return m_stack->currentWidget();
}

void FsToolWindow::cycleTool(int step)
{
  const int n = m_sidebar->count();
  if (n == 0)
    return;
  int row = m_sidebar->currentRow();
  for (int k = 0; k < n; k++)
  {
    row = (row + step + n) % n;
    if (m_sidebar->item(row)->flags() & Qt::ItemIsEnabled)
    {
      m_sidebar->setCurrentRow(row);
      return;
    }
  }
}

void FsToolWindow::closeEvent(QCloseEvent *e)
{
  /* Stay open while the game window is up, as derailleur does */
  if (m_closeBlocker && m_closeBlocker->isVisible())
    e->ignore();
  else
    QWidget::closeEvent(e);
}
