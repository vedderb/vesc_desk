/*
    Copyright 2026 Benjamin Vedder	benjamin@vedder.se

    This file is part of VESC Desk.

    VESC Desk is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    VESC Desk is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
    */

#include "repomodel.h"
#include "dialogs.h"
#include "fileprogram.h"
#include "theme.h"
#include "tooltips.h"
#include <QDateTime>
#include <QDir>
#include <QHelpEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace {

constexpr qint64 recentMs = 60000; // Files that changed less than this ago are marked


} // namespace

QString statusText(const FileChange &file)
{
    switch (file.status) {
    case 'A': return u"New file"_s;
    case '?': return u"New file that git does not track yet"_s;
    case 'D': return u"Removed"_s;
    case 'R': return u"Renamed from %1"_s.arg(file.oldPath);
    case 'C': return u"Copied from %1"_s.arg(file.oldPath);
    case 'T': return u"The type of the file changed"_s;
    case 'U': return u"Has conflicts"_s;
    default: return u"Changed"_s;
    }
}

QString aboutRepo(const Repo *repo)
{
    QString text = QDir::toNativeSeparators(repo->path()) + u'\n' + repo->place() + u" · "_s + repo->comparedWith();
    if (!repo->about().isEmpty()) {
        text += u'\n' + repo->about();
    }
    if (!repo->state().error.isEmpty()) {
        text += u'\n' + repo->state().error;
    }
    return text;
}

QString ageText(qint64 changed)
{
    if (changed <= 0) {
        return QString();
    }
    qint64 minutes = (QDateTime::currentMSecsSinceEpoch() - changed) / 60000;
    if (minutes < 1) {
        return u"now"_s;
    } else if (minutes < 60) {
        return u"%1 min"_s.arg(minutes);
    } else if (minutes < 24 * 60) {
        return u"%1 h"_s.arg(minutes / 60);
    }
    const qint64 days = minutes / (24 * 60);
    return days < 2 * 365 ? u"%1 d"_s.arg(days) : u"%1 y"_s.arg(days / 365);
}

QString hoursText(int hours)
{
    const auto count = [](int number, const QString &unit) {
        return u"%1 %2"_s.arg(number).arg(number == 1 ? unit : unit + u's');
    };
    return hours % (7 * 24) == 0 ? count(hours / (7 * 24), u"week"_s) : hours % 24 == 0 ? count(hours / 24, u"day"_s) : count(hours, u"hour"_s);
}

void RepoModel::addRepo(Repo *repo)
{
    int row = int(mRepos.size());
    beginInsertRows({}, row, row);
    mRepos.append(repo);
    mFiles.insert(repo, {});
    endInsertRows();
}

void RepoModel::removeRepo(Repo *repo)
{
    int row = int(mRepos.indexOf(repo));
    beginRemoveRows({}, row, row);
    mRepos.removeAt(row);
    mFiles.remove(repo);
    mOlderShown.remove(repo);
    endRemoveRows();
    findNewest();
}

void RepoModel::moveRepo(int from, int to)
{
    if (from != to && from >= 0 && to >= 0 && from < mRepos.size() && to < mRepos.size()) {
        beginMoveRows({}, from, from, {}, to > from ? to + 1 : to);
        mRepos.move(from, to);
        endMoveRows();
    }
}

QList<FileChange> RepoModel::rows(Repo *repo) const
{
    QList<FileChange> files = repo->state().files; // What changed last is first
    const int hours = mOrder.olderHours > 0 ? mOrder.olderHours : ListOrder().olderHours;
    const qint64 limit = QDateTime::currentMSecsSinceEpoch() - hours * qint64(3600000);
    const auto isOlder = [limit](const FileChange &file) { return file.changed < limit; };
    qsizetype recent = std::find_if(files.cbegin(), files.cend(), isOlder) - files.cbegin();
    const qsizetype older = files.size() - recent;
    if (mOrder.olderHours == 0) {
        recent = files.size(); // They stay where they are, and the line comes last
    }
    if (mOrder.byName) {
        const auto before = [](const FileChange &a, const FileChange &b) {
            const int names = a.path.section(u'/', -1).compare(b.path.section(u'/', -1), Qt::CaseInsensitive);
            return names != 0 ? names < 0 : a.path < b.path;
        };
        std::sort(files.begin(), files.begin() + recent, before);
        std::sort(files.begin() + recent, files.end(), before);
    }
    if (older > 0) {
        FileChange line;
        line.size = older;
        if (!mOlderShown.contains(repo)) {
            files.resize(recent);
        }
        files.insert(recent, line);
    }
    return files;
}

void RepoModel::setOrder(const ListOrder &order)
{
    if (order != mOrder) {
        mOrder = order;
        for (Repo *repo : std::as_const(mRepos)) {
            updateRepo(repo);
        }
    }
}

void RepoModel::updateAges()
{
    for (Repo *repo : std::as_const(mRepos)) {
        if (mFiles.value(repo).size() != rows(repo).size() || (mOlderShown.contains(repo) && mFiles.value(repo) != rows(repo))) {
            updateRepo(repo);
        }
    }
}

void RepoModel::setOlderShown(Repo *repo, bool shown)
{
    if (shown) {
        mOlderShown.insert(repo);
    } else {
        mOlderShown.remove(repo);
    }
    updateRepo(repo);
}

int RepoModel::olderCount(const QModelIndex &index) const
{
    if (!index.isValid() || !index.internalPointer()) {
        return 0;
    }
    const FileChange row = mFiles.value(static_cast<Repo *>(index.internalPointer())).value(index.row());
    return row.path.isEmpty() ? int(row.size) : 0;
}

Qt::ItemFlags RepoModel::flags(const QModelIndex &index) const
{
    // Dragging and the arrow keys go over the line, but it can be clicked
    return olderCount(index) > 0 ? Qt::NoItemFlags : QAbstractItemModel::flags(index);
}

// Removes, moves and inserts single rows, so that the view keeps what is selected and where it is
void RepoModel::updateRepo(Repo *repo)
{
    const QModelIndex parent = find(repo);
    if (!parent.isValid()) {
        return;
    }
    QList<FileChange> &files = mFiles[repo];
    const QList<FileChange> wanted = rows(repo);

    QSet<QString> names;
    for (const FileChange &file : wanted) {
        names.insert(file.path);
    }
    for (qsizetype last = files.size() - 1; last >= 0; last--) {
        if (names.contains(files[last].path)) {
            continue;
        }
        qsizetype first = last;
        while (first > 0 && !names.contains(files[first - 1].path)) {
            first--;
        }
        beginRemoveRows(parent, int(first), int(last));
        files.remove(first, last - first + 1);
        endRemoveRows();
        last = first;
    }

    if (files.isEmpty() && !wanted.isEmpty()) {
        beginInsertRows(parent, 0, int(wanted.size()) - 1);
        files = wanted;
        endInsertRows();
    }
    names.clear();
    for (const FileChange &file : std::as_const(files)) {
        names.insert(file.path);
    }
    for (qsizetype row = 0; row < wanted.size(); row++) {
        const QString &path = wanted[row].path;
        if (row < files.size() && files[row].path == path) {
            continue;
        }
        if (names.contains(path)) {
            qsizetype from = row + 1;
            while (files[from].path != path) {
                from++;
            }
            beginMoveRows(parent, int(from), int(from), parent, int(row));
            files.move(from, row);
            endMoveRows();
        } else {
            beginInsertRows(parent, int(row), int(row));
            files.insert(row, wanted[row]);
            endInsertRows();
        }
    }
    files = wanted;
    if (!files.isEmpty()) {
        emit dataChanged(index(0, 0, parent), index(int(files.size()) - 1, 0, parent));
    }
    emit dataChanged(parent, parent);
    findNewest();
}

void RepoModel::findNewest()
{
    mNewest = 0;
    for (const Repo *repo : std::as_const(mRepos)) {
        if (!repo->state().files.isEmpty()) {
            mNewest = std::max(mNewest, repo->state().files.first().changed);
        }
    }
}

Repo *RepoModel::repo(const QModelIndex &index) const
{
    if (!index.isValid()) {
        return nullptr;
    }
    auto *parent = static_cast<Repo *>(index.internalPointer());
    return parent ? parent : mRepos.value(index.row());
}

const FileChange *RepoModel::file(const QModelIndex &index) const
{
    if (!index.isValid() || !index.internalPointer()) {
        return nullptr;
    }
    auto files = mFiles.constFind(static_cast<Repo *>(index.internalPointer()));
    const FileChange *file = files != mFiles.constEnd() && index.row() < files->size() ? &files->at(index.row()) : nullptr;
    return file && !file->path.isEmpty() ? file : nullptr;
}

QModelIndex RepoModel::find(Repo *repo, const QString &path) const
{
    int row = int(mRepos.indexOf(repo));
    if (row < 0) {
        return QModelIndex();
    } else if (path.isEmpty()) {
        return createIndex(row, 0);
    }
    const QList<FileChange> files = mFiles.value(repo);
    for (int i = 0; i < files.size(); i++) {
        if (files[i].path == path) {
            return createIndex(i, 0, repo);
        }
    }
    return QModelIndex();
}

QModelIndex RepoModel::index(int row, int column, const QModelIndex &parent) const
{
    if (row < 0 || column != 0 || row >= rowCount(parent)) {
        return QModelIndex();
    }
    return parent.isValid() ? createIndex(row, 0, mRepos[parent.row()]) : createIndex(row, 0);
}

QModelIndex RepoModel::parent(const QModelIndex &index) const
{
    return index.isValid() && index.internalPointer() ? find(static_cast<Repo *>(index.internalPointer()))
                                                      : QModelIndex();
}

int RepoModel::rowCount(const QModelIndex &parent) const
{
    if (!parent.isValid()) {
        return int(mRepos.size());
    }
    return parent.internalPointer() ? 0 : int(mFiles.value(mRepos.value(parent.row())).size());
}

int RepoModel::columnCount(const QModelIndex &) const
{
    return 1;
}

QVariant RepoModel::data(const QModelIndex &index, int role) const
{
    Repo *repo = this->repo(index);
    const FileChange *file = this->file(index);
    if (!repo) {
        return QVariant();
    } else if (role == Qt::DisplayRole) {
        const int older = olderCount(index);
        if (older > 0 && mOrder.olderHours == 0) {
            return tr("Put older files away…");
        }
        return file ? file->path : older == 1 ? tr("1 older file") : older > 1 ? tr("%1 older files").arg(older) : repo->name();
    } else if (role == Qt::ToolTipRole) {
        if (olderCount(index) > 0 && mOrder.olderHours == 0) {
            return tr("Files that did not change for some time can be below a line that opens and closes them.\nClick to choose for how long.");
        } else if (olderCount(index) > 0) {
            return tr("These files were changed more than %1 ago. Click to show or hide them.\n"
                      "A file moves up again as soon as it changes. Right-click for another age.").arg(hoursText(mOrder.olderHours));
        }
        if (file) {
            QString text = file->path + u'\n' + statusText(*file);
            if (file->changed > 0) {
                text += u'\n' + QLocale().toString(QDateTime::fromMSecsSinceEpoch(file->changed), QLocale::ShortFormat);
            }
            return plainTip(text);
        }
        QString text = aboutRepo(repo);
        if (index.row() < 9) {
            text += u'\n' + tr("Ctrl+%1 goes here").arg(index.row() + 1);
        }
        if (repo->state().fileCount > repo->state().files.size()) {
            text += u"\nOnly the %1 files that changed last are in the list"_s.arg(repo->state().files.size());
        }
        return plainTip(text);
    }
    return QVariant();
}

RepoTree::RepoTree(QWidget *parent) : QTreeView(parent)
{
    setMouseTracking(true);
    setHeaderHidden(true);
    setIndentation(12);
    setFrameShape(QFrame::NoFrame);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setContextMenuPolicy(Qt::CustomContextMenu);
}

void RepoTree::setFiles(const std::function<QString(const QModelIndex &)> &fileOf, bool hasLetter, const std::shared_ptr<RepoSource> &source)
{
    mFileOf = fileOf;
    mHasLetter = hasLetter;
    mSource = source;
}

FileProgram RepoTree::programOf(const QModelIndex &index) const
{
    const QString file = mFileOf && index.isValid() ? mFileOf(index) : QString();
    return file.isEmpty() ? FileProgram() : mSource->program(file);
}

QRect RepoTree::iconRect(const QModelIndex &index) const
{
    if (programOf(index).name.isEmpty()) {
        return QRect();
    }
    const QFontMetrics metrics(font());
    const QRect row = visualRect(index);
    const int size = metrics.height();
    return {row.left() + rowMargin + (mHasLetter ? RowPainter::letterWidth(metrics) : 0), row.center().y() - size / 2 + 1, size, size};
}

QModelIndex RepoTree::iconAt(const QPoint &pos) const
{
    const QModelIndex index = indexAt(pos);
    return iconRect(index).adjusted(-1, -2, 1, 2).contains(pos) ? index : QModelIndex();
}

void RepoTree::setUnderMouse(const QModelIndex &index)
{
    if (index != mUnderMouse) {
        mUnderMouse = index;
        viewport()->update();
    }
}

void RepoTree::mousePressEvent(QMouseEvent *event)
{
    mPressed = event->button() == Qt::LeftButton ? iconAt(event->pos()) : QModelIndex();
    if (!mPressed.isValid()) { // Or else the row stays as it is
        QTreeView::mousePressEvent(event);
    }
}

void RepoTree::mouseReleaseEvent(QMouseEvent *event)
{
    if (!mPressed.isValid()) {
        QTreeView::mouseReleaseEvent(event);
        return;
    }
    const QModelIndex index = mPressed;
    mPressed = QPersistentModelIndex();
    if (iconAt(event->pos()) == index) {
        emit programWanted(index);
    }
}

void RepoTree::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (!iconAt(event->pos()).isValid()) { // The first click opened it
        QTreeView::mouseDoubleClickEvent(event);
    }
}

void RepoTree::mouseMoveEvent(QMouseEvent *event)
{
    setUnderMouse(iconAt(event->pos()));
    if (!mPressed.isValid()) {
        QTreeView::mouseMoveEvent(event);
    }
}

bool RepoTree::viewportEvent(QEvent *event)
{
    if (event->type() == QEvent::Leave) {
        setUnderMouse(QModelIndex());
    } else if (event->type() == QEvent::ToolTip) {
        auto *help = static_cast<QHelpEvent *>(event);
        const QModelIndex index = iconAt(help->pos());
        if (index.isValid()) {
            const QString name = programOf(index).name;
            QToolTip::showText(help->globalPos(), plainTip(inLines(mSource->isLocal() ? tr("Open in %1").arg(name) : tr("Open in %1. It runs on the other computer, and its windows are here.").arg(name))),
                               viewport(), iconRect(index));
            return true;
        }
    }
    return QTreeView::viewportEvent(event);
}

void RepoTree::drawRow(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    if (selectionModel()->isSelected(index)) {
        painter->fillRect(option.rect, colors().accentDim);
        painter->fillRect(QRect(option.rect.topLeft(), QSize(2, option.rect.height())), colors().accent);
    } else if (!index.parent().isValid()) {
        painter->fillRect(option.rect, colors().page);
    }
    QTreeView::drawRow(painter, option, index);
}

RowPainter::RowPainter(QPainter *painter, const QStyleOptionViewItem &option)
    : painter(painter), rect(option.rect.adjusted(rowMargin, 0, -rowMargin, 0)), font(option.font), bold(option.font), metrics(option.font)
{
    bold.setWeight(QFont::Medium);
    space = metrics.horizontalAdvance(u' ');
    painter->save();
}

RowPainter::~RowPainter()
{
    painter->restore();
}

void RowPainter::drawRight(const QString &text, const QColor &color, int width)
{
    painter->setPen(color);
    painter->setFont(font);
    painter->drawText(rect, Qt::AlignRight | Qt::AlignVCenter, text);
    rect.setRight(rect.right() - std::max(width, text.isEmpty() ? 0 : metrics.horizontalAdvance(text) + space));
}

void RowPainter::drawLeft(const QString &text, const QColor &color, const QFont &with, Qt::TextElideMode mode)
{
    const QFontMetrics fm(with);
    const QString shown = fm.elidedText(text, mode, rect.width());
    painter->setPen(color);
    painter->setFont(with);
    painter->drawText(rect, Qt::AlignLeft | Qt::AlignVCenter, shown);
    rect.setLeft(rect.left() + fm.horizontalAdvance(shown));
}

void RowPainter::drawCounts(int added, int removed)
{
    const int width = metrics.horizontalAdvance(u"−0000 "_s);
    drawRight(removed > 0 ? u"−%1"_s.arg(removed) : QString(), colors().removed, width);
    drawRight(added > 0 ? u"+%1"_s.arg(added) : QString(), colors().added, width);
}

int RowPainter::letterWidth(const QFontMetrics &metrics)
{
    return metrics.height() / 3 + metrics.horizontalAdvance(u'M') + 2 * metrics.horizontalAdvance(u' ');
}

void RowPainter::drawProgram(const RepoTree *tree, const QModelIndex &index)
{
    const QRect icon = tree ? tree->iconRect(index) : QRect();
    if (!icon.isEmpty()) {
        if (tree->isIconUnderMouse(index)) {
            painter->setRenderHint(QPainter::Antialiasing);
            painter->setPen(Qt::NoPen);
            painter->setBrush(colors().lightest);
            painter->drawRoundedRect(icon.adjusted(-2, -1, 2, 1), 3, 3);
        }
        tree->programOf(index).icon.paint(painter, icon);
        rect.setLeft(icon.right() + 1 + 2 * space);
    }
}

void RowPainter::drawFile(const FileChange &file, bool strong, bool dotted, bool selected, const RepoTree *tree, const QModelIndex &index)
{
    const Colors &c = colors();
    if (file.binary) {
        drawRight(u"binary"_s, c.muted, 0);
    } else {
        drawCounts(file.added, file.removed);
    }
    rect.setRight(rect.right() - space);

    const int dot = metrics.height() / 3;
    if (dotted) {
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(c.accent);
        painter->drawEllipse(QRectF(rect.left(), rect.center().y() - dot / 2.0 + 0.5, dot, dot));
    }
    rect.setLeft(rect.left() + dot + space);

    const bool isNew = file.status == 'A' || file.status == '?';
    const QString status = isNew ? u"N"_s : QString(QLatin1Char(file.status));
    const int statusEnd = rect.left() + metrics.horizontalAdvance(u'M') + space;
    drawLeft(status, isNew ? c.added : file.status == 'D' || file.status == 'U' ? c.removed : c.muted, font, Qt::ElideRight);
    rect.setLeft(statusEnd);
    drawProgram(tree, index);

    const qsizetype slash = file.path.lastIndexOf(u'/');
    QFont nameFont = strong ? bold : font;
    nameFont.setStrikeOut(file.status == 'D');
    drawLeft(file.path.mid(slash + 1), strong || selected ? c.title : c.text, nameFont, Qt::ElideMiddle);
    if (slash > 0) {
        rect.setLeft(rect.left() + 2 * space);
        if (rect.width() > 6 * space) {
            drawLeft(file.path.left(slash), c.muted, font, Qt::ElideLeft);
        }
    }
}

void RowPainter::drawRepo(const Repo *repo)
{
    const Colors &c = colors();
    const RepoState &state = repo->state();
    if (!state.files.isEmpty()) {
        int added = 0, removed = 0;
        for (const FileChange &file : state.files) {
            added += std::max(file.added, 0);
            removed += std::max(file.removed, 0);
        }
        drawRight(ageText(state.files.first().changed), c.muted, ageWidth());
        drawCounts(added, removed);
        rect.setRight(rect.right() - 2 * space);
        drawRight(QLocale().toString(state.fileCount), c.muted, 0);
        rect.setRight(rect.right() - 2 * space);
    }
    const int chip = metrics.height() * 2 / 3;
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(Qt::NoPen);
    painter->setBrush(repo->color());
    painter->drawRoundedRect(QRectF(rect.left(), rect.center().y() - chip / 2.0 + 0.5, chip, chip), 3, 3);
    rect.setLeft(rect.left() + chip + 2 * space);
    drawLeft(repo->name(), state.missing ? c.muted : c.title, bold, Qt::ElideMiddle);
    rect.setLeft(rect.left() + 2 * space);

    // The branch is what tells worktrees apart, so it is easier to see than the rest
    const bool failed = !state.error.isEmpty();
    if (repo->hasState() && !failed && rect.width() > 6 * space) {
        drawLeft(state.branch, c.info, font, Qt::ElideMiddle);
        rect.setLeft(rect.left() + 2 * space);
    }
    QStringList parts;
    if (!state.base.isEmpty()) {
        parts.append(repo->comparedWith());
    }
    if (!state.operation.isEmpty()) {
        parts.append(state.operation);
    }
    if (!state.project.isEmpty() && state.project != repo->name()) {
        parts.append(state.project);
    }
    if (rect.width() > 6 * space) {
        drawLeft(!repo->hasState() ? u"Reading…"_s : failed ? state.error : parts.join(u" · "_s),
                 failed ? c.removed : c.muted, font, Qt::ElideRight);
    }
}

QSize RepoDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    int height = option.fontMetrics.height();
    return QSize(200, index.parent().isValid() ? height + 3 : height + 7);
}

void RepoDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    const auto *model = static_cast<const RepoModel *>(index.model());
    const Repo *repo = model->repo(index);
    const FileChange *file = model->file(index);
    const Colors &c = colors();
    const bool selected = option.state & QStyle::State_Selected;
    RowPainter row(painter, option);
    QRect &rect = row.rect;
    const int space = row.space;
    if (file) {
        const bool recent = QDateTime::currentMSecsSinceEpoch() - file->changed < recentMs;
        const bool newest = model->isNewest(*file);
        row.drawRight(ageText(file->changed), recent || newest ? c.accentText : c.muted, row.ageWidth());
        row.drawFile(*file, recent || newest, newest, selected, qobject_cast<const RepoTree *>(option.widget), index);
    } else if (model->olderCount(index) > 0) {
        const double size = row.metrics.height() / 3.5;
        const QPointF middle(rect.left() + size / 2, rect.center().y() + 0.5);
        const bool shown = model->isOlderShown(model->repo(index));
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(option.state & QStyle::State_MouseOver ? c.title : c.muted);
        painter->drawPolygon(model->order().olderHours == 0 ? QPolygonF() : shown ? QPolygonF({middle + QPointF(-size, -size / 2), middle + QPointF(size, -size / 2), middle + QPointF(0, size / 2)})
                                   : QPolygonF({middle + QPointF(-size / 2, -size), middle + QPointF(size / 2, 0), middle + QPointF(-size / 2, size)}));
        rect.setLeft(rect.left() + row.metrics.height() / 3 + 2 * space);
        row.drawLeft(index.data().toString(), option.state & QStyle::State_MouseOver ? c.title : c.muted, row.font, Qt::ElideRight);
    } else if (repo) {
        row.drawRepo(repo);
    }
}
