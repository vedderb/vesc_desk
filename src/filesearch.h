#ifndef FILESEARCH_H
#define FILESEARCH_H

#include "repo.h"
#include <QDialog>
#include <QPointer>
#include <QThreadPool>

class QLabel;
class QLineEdit;
class QListWidget;

// Finds a repository or a file in any of them by a part of its name
class FileSearch : public QDialog
{
    Q_OBJECT

public:
    explicit FileSearch(const QList<Repo *> &repos, QWidget *parent = nullptr);

signals:
    void chosen(Repo *repo, const QString &path, int line, bool keep); // Without a path the repository

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    struct Entry {
        QPointer<Repo> repo;
        QString path; // Empty for the repository
        qint64 changed; // 0 when it has no changes
    };

    void search();
    void choose(bool keep);

    QList<Entry> mEntries;
    QLineEdit *mText;
    QListWidget *mList;
    QThreadPool mPool;
};

// How well a name fits to the words that were typed, or -1 when it does not. Lower is better.
int matchScore(const QString &path, const QStringList &words);

#endif // FILESEARCH_H
