#include "FsGameFilter.h"

#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

static const char *k_LastKey = "settings/game_list_last";

static QString fs_filter_ini() { return QDir::current().filePath("mixup.ini"); }
static QString fs_filter_dir() { return QDir::current().filePath("game_lists"); }
static QString fs_filter_path(const QString &name)
{
  return QDir(fs_filter_dir()).filePath(name + ".json");
}

/* A list name must be usable as a file name on every platform (derailleur's rule) */
static bool fs_filter_name_valid(const QString &name)
{
  static const QString bad = QStringLiteral("\\/:*?\"<>|");

  if (name.isEmpty() || name.startsWith('.') || name.endsWith('.'))
    return false;
  for (const QChar c : name)
    if (bad.contains(c) || c.unicode() < 0x20)
      return false;
  return true;
}

FsGameFilter::FsGameFilter(const QStringList &games, QWidget *parent)
  : QWidget(parent)
{
  auto *layout = new QVBoxLayout(this);
  auto *listRow = new QHBoxLayout;
  auto *saveButton = new QPushButton(tr("Save As..."), this);
  auto *deleteButton = new QPushButton(tr("Delete"), this);

  m_lists = new QComboBox(this);
  m_lists->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  listRow->addWidget(new QLabel(tr("List:"), this));
  listRow->addWidget(m_lists, 1);
  listRow->addWidget(saveButton);
  listRow->addWidget(deleteButton);
  layout->addLayout(listRow);

  m_tree = new QTreeWidget(this);
  m_tree->setHeaderHidden(true);
  m_tree->setRootIsDecorated(false);
  QStringList sorted = games;
  sorted.sort(Qt::CaseInsensitive);
  sorted.removeDuplicates();
  for (const QString &name : sorted)
  {
    auto *item = new QTreeWidgetItem(m_tree, { name });
    item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
    item->setCheckState(0, Qt::Checked);
  }
  layout->addWidget(m_tree, 1);

  auto *note = new QLabel(tr("Unticked games are left out of the pool. The game you pick on "
                             "Start Game always plays round 1."), this);
  note->setWordWrap(true);
  layout->addWidget(note);

  connect(m_lists, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
    &FsGameFilter::onListSelected);
  connect(saveButton, &QPushButton::clicked, this, &FsGameFilter::saveList);
  connect(deleteButton, &QPushButton::clicked, this, &FsGameFilter::deleteList);
  connect(m_tree, &QTreeWidget::itemChanged, this, &FsGameFilter::onItemChanged);

  reloadLists(QString());
}

QSet<QString> FsGameFilter::disabled() const
{
  QSet<QString> off = m_hidden;

  for (int i = 0; i < m_tree->topLevelItemCount(); i++)
    if (m_tree->topLevelItem(i)->checkState(0) != Qt::Checked)
      off.insert(m_tree->topLevelItem(i)->text(0));
  return off;
}

QStringList FsGameFilter::listNames() const
{
  QStringList names;
  const QStringList files =
    QDir(fs_filter_dir()).entryList({ "*.json" }, QDir::Files, QDir::Name | QDir::IgnoreCase);

  for (const QString &file : files)
    names.append(file.left(file.size() - 5));
  return names;
}

bool FsGameFilter::readList(const QString &name, QSet<QString> &disabled) const
{
  QFile file(fs_filter_path(name));
  QJsonParseError error;

  if (!file.open(QIODevice::ReadOnly))
    return false;
  const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &error);
  if (error.error != QJsonParseError::NoError || !doc.isObject())
    return false;

  disabled.clear();
  for (const QJsonValue &value : doc.object().value("disabled").toArray())
    disabled.insert(value.toString());
  return true;
}

bool FsGameFilter::writeList(const QString &name) const
{
  QStringList off = disabled().values();
  QJsonArray array;
  QJsonObject root;
  QSaveFile file(fs_filter_path(name));

  /* Sorted so a re-save of the same selection writes the same file */
  off.sort(Qt::CaseInsensitive);
  for (const QString &game : off)
    array.append(game);
  root.insert("disabled", array);

  if (!QDir().mkpath(fs_filter_dir()) || !file.open(QIODevice::WriteOnly))
    return false;
  file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
  return file.commit();
}

void FsGameFilter::reloadLists(const QString &name)
{
  const QSignalBlocker blocker(m_lists);

  m_lists->clear();
  m_lists->addItem(tr("(unsaved)"), QString());
  for (const QString &list : listNames())
    m_lists->addItem(list, list);

  const int index = name.isEmpty() ? 0 : m_lists->findData(name);
  m_lists->setCurrentIndex(index < 0 ? 0 : index);
}

void FsGameFilter::applyDisabled(const QSet<QString> &off)
{
  QSet<QString> unmatched = off;

  m_applying = true;
  for (int i = 0; i < m_tree->topLevelItemCount(); i++)
  {
    QTreeWidgetItem *item = m_tree->topLevelItem(i);

    item->setCheckState(0, off.contains(item->text(0)) ? Qt::Unchecked : Qt::Checked);
    unmatched.remove(item->text(0));
  }
  m_applying = false;
  m_hidden = unmatched;
}

void FsGameFilter::onListSelected(int index)
{
  const QString name = m_lists->itemData(index).toString();
  QSet<QString> off;

  /* The unsaved slot is where hand-edited ticks live; it has nothing to load */
  if (name.isEmpty() || !readList(name, off))
    return;

  applyDisabled(off);

  QSettings settings(fs_filter_ini(), QSettings::IniFormat);
  settings.setValue(k_LastKey, name);
  settings.sync();

  emit filterChanged(disabled());
}

void FsGameFilter::onItemChanged(QTreeWidgetItem *, int)
{
  if (m_applying)
    return;

  /* Hand-edited ticks are no longer the list that was loaded; the saved one is
   * left alone until Save As is used */
  if (!m_lists->currentData().toString().isEmpty())
  {
    const QSignalBlocker blocker(m_lists);
    m_lists->setCurrentIndex(0);
  }
  emit filterChanged(disabled());
}

void FsGameFilter::saveList()
{
  bool accepted = false;
  const QString name = QInputDialog::getText(this, tr("Save Game List"), tr("Name:"),
    QLineEdit::Normal, m_lists->currentData().toString(), &accepted).trimmed();

  if (!accepted || name.isEmpty())
    return;

  if (!fs_filter_name_valid(name))
  {
    QMessageBox::warning(this, tr("Save Game List"),
      tr("A list name cannot contain any of \\ / : * ? \" < > | or start or end with a period."));
    return;
  }

  if (!writeList(name))
  {
    QMessageBox::warning(this, tr("Save Game List"),
      tr("Could not write %1.").arg(QDir::toNativeSeparators(fs_filter_path(name))));
    return;
  }

  QSettings settings(fs_filter_ini(), QSettings::IniFormat);
  settings.setValue(k_LastKey, name);
  settings.sync();

  reloadLists(name);
}

void FsGameFilter::deleteList()
{
  const QString name = m_lists->currentData().toString();

  if (name.isEmpty() || !QFile::remove(fs_filter_path(name)))
    return;

  QSettings settings(fs_filter_ini(), QSettings::IniFormat);
  settings.remove(k_LastKey);
  settings.sync();

  reloadLists(QString());
}

void FsGameFilter::restoreLastList()
{
  QSettings settings(fs_filter_ini(), QSettings::IniFormat);
  const QString last = settings.value(k_LastKey).toString();

  if (last.isEmpty())
    return;

  reloadLists(last);
  if (!m_lists->currentData().toString().isEmpty())
    onListSelected(m_lists->currentIndex());
}
