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
