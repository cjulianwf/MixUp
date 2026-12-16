#include "FsToolWindow.h"

#include <QCloseEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QListWidget>
#include <QStackedWidget>

FsToolWindow::FsToolWindow(QWidget *parent)
  : QWidget(parent)
{
  setWindowTitle("Mix-Up");
  resize(1000, 640);

  m_sidebar = new QListWidget(this);
  m_sidebar->setFrameShape(QFrame::NoFrame);
  m_sidebar->setStyleSheet("QListWidget::item { padding: 6px 10px; }");
  m_sidebar->setFixedWidth(160);

  m_stack = new QStackedWidget(this);

  connect(m_sidebar, &QListWidget::currentItemChanged, this,
    [this](QListWidgetItem *current, QListWidgetItem *) {
      if (current && current->data(Qt::UserRole).isValid())
        m_stack->setCurrentIndex(current->data(Qt::UserRole).toInt());
    });

  auto *layout = new QHBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  layout->addWidget(m_sidebar);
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

void FsToolWindow::closeEvent(QCloseEvent *e)
{
  /* Stay open while the game window is up, as derailleur does */
  if (m_closeBlocker && m_closeBlocker->isVisible())
    e->ignore();
  else
    QWidget::closeEvent(e);
}
