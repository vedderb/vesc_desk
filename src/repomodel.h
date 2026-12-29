#ifndef REPOMODEL_H
#define REPOMODEL_H

#include "repo.h"
#include <QAbstractItemModel>
#include <QStyledItemDelegate>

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

    const QList<Repo *> &repos() const { return mRepos; }
    Repo *repo(const QModelIndex &index) const;
    const FileChange *file(const QModelIndex &index) const; // nullptr for a repository
    QModelIndex find(Repo *repo, const QString &path = QString()) const;
    bool isNewest(const FileChange &file) const { return file.changed > 0 && file.changed == mNewest; }

    QModelIndex index(int row, int column, const QModelIndex &parent = QModelIndex()) const override;
    QModelIndex parent(const QModelIndex &index) const override;
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;

private:
    void findNewest();

    QList<Repo *> mRepos;
    QHash<Repo *, QList<FileChange>> mFiles;
    qint64 mNewest = 0; // When the last change of all repositories was
};

class RepoDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;
};

QColor addedColor(const QPalette &palette);
QColor removedColor(const QPalette &palette);
QString ageText(qint64 changed); // Such as "4 min"

#endif // REPOMODEL_H
