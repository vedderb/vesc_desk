/*
    Copyright 2026 Benjamin Vedder	benjamin@vedder.se

    This file is part of RepoWatch.

    RepoWatch is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    RepoWatch is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
    */

#include "repomodel.h"
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QLocale>
#include <QPainter>

using namespace Qt::StringLiterals;

namespace {

constexpr qint64 recentMs = 60000; // Files that changed less than this ago are marked

bool isDark(const QPalette &palette)
{
    return palette.color(QPalette::Base).lightness() < 128;
}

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

} // namespace

QColor addedColor(const QPalette &palette)
{
    return isDark(palette) ? QColor(0x6c, 0xc6, 0x7c) : QColor(0x1a, 0x7f, 0x37);
}

QColor removedColor(const QPalette &palette)
{
    return isDark(palette) ? QColor(0xf0, 0x80, 0x78) : QColor(0xc6, 0x28, 0x28);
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
    return u"%1 d"_s.arg(minutes / (24 * 60));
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

// Removes, moves and inserts single rows, so that the view keeps what is selected and where it is
void RepoModel::updateRepo(Repo *repo)
{
    const QModelIndex parent = find(repo);
    if (!parent.isValid()) {
        return;
    }
    QList<FileChange> &files = mFiles[repo];
    const QList<FileChange> &wanted = repo->state().files;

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
    for (const QList<FileChange> &files : std::as_const(mFiles)) {
        if (!files.isEmpty()) {
            mNewest = std::max(mNewest, files.first().changed);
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
    return files != mFiles.constEnd() && index.row() < files->size() ? &files->at(index.row()) : nullptr;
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
        return file ? file->path : repo->name();
    } else if (role == Qt::ToolTipRole) {
        if (file) {
            QString text = file->path + u'\n' + statusText(*file);
            if (file->changed > 0) {
                text += u'\n' + QLocale().toString(QDateTime::fromMSecsSinceEpoch(file->changed), QLocale::ShortFormat);
            }
            return text;
        }
        QString text = QDir::toNativeSeparators(repo->path());
        if (!repo->about().isEmpty()) {
            text += u'\n' + repo->about();
        }
        if (!repo->state().error.isEmpty()) {
            text += u'\n' + repo->state().error;
        }
        if (repo->state().fileCount > repo->state().files.size()) {
            text += u"\nOnly the %1 files that changed last are in the list"_s.arg(repo->state().files.size());
        }
        return text;
    }
    return QVariant();
}

QSize RepoDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    int height = option.fontMetrics.height();
    return QSize(200, index.parent().isValid() ? height + 6 : 2 * height + 12);
}

void RepoDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    const auto *model = static_cast<const RepoModel *>(index.model());
    const Repo *repo = model->repo(index);
    const FileChange *file = model->file(index);
    const QWidget *widget = option.widget;

    QStyleOptionViewItem background = option;
    background.index = index;
    QStyle *style = widget ? widget->style() : QApplication::style();
    style->drawPrimitive(QStyle::PE_PanelItemViewItem, &background, painter, widget);

    const bool selected = option.state & QStyle::State_Selected;
    const QPalette &palette = option.palette;
    const QColor textColor = palette.color(selected ? QPalette::HighlightedText : QPalette::Text);
    QColor weakColor = textColor;
    weakColor.setAlphaF(0.6f);
    const QColor green = selected ? textColor : addedColor(palette);
    const QColor red = selected ? textColor : removedColor(palette);

    painter->save();
    QFont font = option.font;
    QFont bold = font;
    bold.setBold(true);
    const QFontMetrics metrics(font);
    const int space = metrics.horizontalAdvance(u' ');
    QRect rect = option.rect.adjusted(4, 0, -6, 0);

    // From the right to the left
    auto drawRight = [&](const QString &text, const QColor &color, int width) {
        painter->setPen(color);
        painter->setFont(font);
        painter->drawText(rect, Qt::AlignRight | Qt::AlignVCenter, text);
        rect.setRight(rect.right() - std::max(width, metrics.horizontalAdvance(text)));
    };
    auto drawLeft = [&](const QString &text, const QColor &color, const QFont &with, Qt::TextElideMode mode) {
        const QFontMetrics fm(with);
        const QString shown = fm.elidedText(text, mode, rect.width());
        painter->setPen(color);
        painter->setFont(with);
        painter->drawText(rect, Qt::AlignLeft | Qt::AlignVCenter, shown);
        rect.setLeft(rect.left() + fm.horizontalAdvance(shown));
    };
    auto drawCounts = [&](int added, int removed) {
        const int width = metrics.horizontalAdvance(u"−0000"_s);
        drawRight(removed > 0 ? u"−%1"_s.arg(removed) : QString(), red, width);
        drawRight(added > 0 ? u"+%1"_s.arg(added) : QString(), green, width);
    };
    const int ageWidth = metrics.horizontalAdvance(u"000 min"_s);

    if (file) {
        const bool recent = QDateTime::currentMSecsSinceEpoch() - file->changed < recentMs;
        const bool newest = model->isNewest(*file);
        const QColor markColor = selected ? textColor : palette.color(QPalette::Link);

        drawRight(ageText(file->changed), recent || newest ? markColor : weakColor, ageWidth);
        if (file->binary) {
            drawRight(u"binary"_s, weakColor, 0);
        } else {
            drawCounts(file->added, file->removed);
        }
        rect.setRight(rect.right() - space);

        // A dot at the file that changed last
        const int dot = metrics.height() / 2;
        if (newest) {
            painter->setRenderHint(QPainter::Antialiasing);
            painter->setPen(Qt::NoPen);
            painter->setBrush(markColor);
            painter->drawEllipse(QRectF(rect.left(), rect.center().y() - dot / 2.0 + 0.5, dot, dot));
        }
        rect.setLeft(rect.left() + dot + space);

        const bool isNew = file->status == 'A' || file->status == '?';
        const QString status = isNew ? u"N"_s : QString(QLatin1Char(file->status));
        const int statusEnd = rect.left() + metrics.horizontalAdvance(u'M') + space;
        drawLeft(status, isNew ? green : file->status == 'D' || file->status == 'U' ? red : weakColor, font,
                 Qt::ElideRight);
        rect.setLeft(statusEnd);

        const qsizetype slash = file->path.lastIndexOf(u'/');
        QFont nameFont = recent || newest ? bold : font;
        nameFont.setStrikeOut(file->status == 'D');
        drawLeft(file->path.mid(slash + 1), textColor, nameFont, Qt::ElideMiddle);
        if (slash > 0) {
            rect.setLeft(rect.left() + 2 * space);
            if (rect.width() > 6 * space) {
                drawLeft(file->path.left(slash), weakColor, font, Qt::ElideLeft);
            }
        }
    } else if (repo) {
        const RepoState &state = repo->state();
        const QRect all = rect;
        const int middle = rect.center().y();
        rect.setTop(rect.top() + 4);
        rect.setBottom(middle);
        const int top = rect.top();

        if (!state.files.isEmpty()) {
            int added = 0, removed = 0;
            for (const FileChange &file : state.files) {
                added += std::max(file.added, 0);
                removed += std::max(file.removed, 0);
            }
            drawRight(ageText(state.files.first().changed), weakColor, ageWidth);
            drawCounts(added, removed);
            rect.setRight(rect.right() - 2 * space);
            drawRight(state.fileCount == 1 ? u"1 file"_s : u"%1 files"_s.arg(QLocale().toString(state.fileCount)),
                      weakColor, 0);
            rect.setRight(rect.right() - 2 * space);
        }
        const int chip = metrics.height() * 2 / 3;
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(repo->color());
        painter->drawRoundedRect(QRectF(rect.left(), rect.center().y() - chip / 2.0 + 0.5, chip, chip), 3, 3);
        rect.setLeft(rect.left() + chip + 2 * space);
        drawLeft(repo->name(), state.missing ? weakColor : textColor, bold, Qt::ElideMiddle);

        const int indent = chip + 2 * space;
        rect = QRect(all.left() + indent, middle + 1, all.width() - indent, middle - top);
        QStringList parts;
        if (!state.project.isEmpty() && state.project != repo->name()) {
            parts.append(state.project);
        }
        if (!state.branch.isEmpty()) {
            parts.append(state.branch);
        }
        if (!state.operation.isEmpty()) {
            parts.append(state.operation);
        }
        if (!state.base.isEmpty()) {
            parts.append(u"since %1"_s.arg(state.base));
        }
        if (!state.error.isEmpty()) {
            drawLeft(state.error + (parts.isEmpty() ? u""_s : u" · "_s), red, font, Qt::ElideRight);
        }
        drawLeft(repo->hasState() ? parts.join(u" · "_s) : u"Reading…"_s, weakColor, font, Qt::ElideRight);
    }
    painter->restore();
}
