#ifndef FOLDERWATCHER_H
#define FOLDERWATCHER_H

#include <QHash>
#include <QObject>
#include <QStringList>

// Tells when something is written in some folders, not including the folders in them. This uses inotify directly, as
// QFileSystemWatcher does not tell when a file that exists is written unless each file is watched too, which is a lot
// in a large repository. On other systems than Linux setFolders always returns false.
class FolderWatcher : public QObject
{
    Q_OBJECT

public:
    explicit FolderWatcher(QObject *parent = nullptr);
    ~FolderWatcher() override;

    // Returns false when not all of them can be watched, then the folders have to be checked in some other way.
    // Changes to folders in gitDir do not count as changed folders.
    bool setFolders(const QStringList &folders, const QString &gitDir);
    int count() const { return int(mFolders.size()); }

signals:
    void changed(bool folders); // folders is true when setFolders has to be called again

private:
    void readEvents();
    void removeFolder(const QString &folder);

    int mFd = -1;
    QString mGitDir;
    QHash<int, QString> mFolders;
    QHash<QString, int> mIds;
};

#endif // FOLDERWATCHER_H
