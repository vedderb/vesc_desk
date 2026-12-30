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

#ifndef REPOMODEL_H
#define REPOMODEL_H

#include "repo.h"
#include <QAbstractItemModel>
#include <QStyledItemDelegate>
#include <QTreeView>
#include <functional>

// How the files are listed. Older ones are below a line that opens and closes them, so that what was changed long ago is not in
// the way.
struct ListOrder {
    bool byName = false; // Or else what changed last is first
    int olderHours = 24; // 0 when there is no such line

    bool operator==(const ListOrder &) const = default;
};

// The repositories and under each one its changed files
class RepoModel : public QAbstractItemModel
{
    Q_OBJECT

public:
    using QAbstractItemModel::QAbstractItemModel;

    void addRepo(Repo *repo);
    void removeRepo(Repo *repo);
    void moveRepo(int from, int to);
    void updateRepo(Repo *repo); // Takes over its state

    const ListOrder &order() const { return mOrder; }
    void setOrder(const ListOrder &order);
    void updateAges(); // Files get older by themselves
    void setOlderShown(Repo *repo, bool shown);
    bool isOlderShown(Repo *repo) const { return mOlderShown.contains(repo); }
    int olderCount(const QModelIndex &index) const; // For the line above the older ones, and 0 for all other rows

    const QList<Repo *> &repos() const { return mRepos; }
    Repo *repo(const QModelIndex &index) const;
    const FileChange *file(const QModelIndex &index) const; // nullptr for a repository and the line above older ones
    QModelIndex find(Repo *repo, const QString &path = QString()) const;
    bool isNewest(const FileChange &file) const { return file.changed > 0 && file.changed == mNewest; }

    QModelIndex index(int row, int column, const QModelIndex &parent = QModelIndex()) const override;
    QModelIndex parent(const QModelIndex &index) const override;
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;

private:
    QList<FileChange> rows(Repo *repo) const; // The line has no path, and how many there are as its size
    void findNewest();

    QList<Repo *> mRepos;
    QHash<Repo *, QList<FileChange>> mFiles; // As they are listed
    QSet<Repo *> mOlderShown;
    ListOrder mOrder;
    qint64 mNewest = 0; // When the last change of all repositories was
};

// The row of what is selected has its color over the whole width. Files that another program is for have its icon, see RepoSource::program(),
// and a click on that opens them.
class RepoTree : public QTreeView
{
    Q_OBJECT

public:
    explicit RepoTree(QWidget *parent = nullptr);

    // Gives the file of a row, or nothing when it has none that can be opened. The letter for what happened to it can be before the icon.
    void setFiles(const std::function<QString(const QModelIndex &)> &fileOf, bool hasLetter, const std::shared_ptr<RepoSource> &source);
    QRect iconRect(const QModelIndex &index) const; // Empty when it has none
    FileProgram programOf(const QModelIndex &index) const;
    bool isIconUnderMouse(const QModelIndex &index) const { return index == mUnderMouse; }

signals:
    void programWanted(const QModelIndex &index);

protected:
    void drawRow(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    bool viewportEvent(QEvent *event) override;

private:
    QModelIndex iconAt(const QPoint &pos) const;
    void setUnderMouse(const QModelIndex &index);

    std::function<QString(const QModelIndex &)> mFileOf;
    bool mHasLetter = false;
    std::shared_ptr<RepoSource> mSource = RepoSource::local();
    QPersistentModelIndex mUnderMouse, mPressed;
};

constexpr int rowMargin = 5; // At the sides

// Draws the parts of a row, from the right and from the left. Restores the painter at the end.
struct RowPainter {
    RowPainter(QPainter *painter, const QStyleOptionViewItem &option);
    ~RowPainter();
    Q_DISABLE_COPY(RowPainter)

    void drawRight(const QString &text, const QColor &color, int width); // The width is the least one, for columns
    void drawLeft(const QString &text, const QColor &color, const QFont &with, Qt::TextElideMode mode);
    void drawCounts(int added, int removed);
    void drawFile(const FileChange &file, bool strong, bool dotted, bool selected, const RepoTree *tree = nullptr, const QModelIndex &index = {}); // Without its age
    void drawProgram(const RepoTree *tree, const QModelIndex &index); // Its icon, when it has one
    static int letterWidth(const QFontMetrics &metrics); // With the dot before it
    void drawRepo(const Repo *repo);
    int ageWidth() const { return metrics.horizontalAdvance(QStringLiteral("000 min")); }

    QPainter *painter;
    QRect rect; // What is still free
    QFont font, bold;
    QFontMetrics metrics;
    int space;
};

class RepoDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;
};

QString statusText(const FileChange &file); // Such as "New file"
QString aboutRepo(const Repo *repo); // For a tooltip
QString ageText(qint64 changed); // Such as "4 min"
QString hoursText(int hours); // Such as "1 day"

#endif // REPOMODEL_H
