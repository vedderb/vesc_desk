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

#include "folderwatcher.h"
#include <QFile>
#include <QSet>
#include <QSocketNotifier>

#ifdef Q_OS_LINUX
#include <sys/inotify.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

FolderWatcher::FolderWatcher(QObject *parent) : QObject(parent)
{
    mFd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (mFd >= 0) {
        auto *notifier = new QSocketNotifier(mFd, QSocketNotifier::Read, this);
        connect(notifier, &QSocketNotifier::activated, this, &FolderWatcher::readEvents);
    }
}

FolderWatcher::~FolderWatcher()
{
    // The notifier has to go before what it listens to
    qDeleteAll(findChildren<QSocketNotifier *>());
    if (mFd >= 0) {
        close(mFd);
    }
}

bool FolderWatcher::setFolders(const QStringList &folders, const QString &gitDir)
{
    if (mFd < 0) {
        return false;
    }
    readEvents(); // Folders that were removed are forgotten here, also when there is a new one with the same name
    mGitDir = gitDir;

    QSet<QString> wanted(folders.begin(), folders.end());
    wanted.insert(gitDir);
    const QStringList watched = mIds.keys();
    for (const QString &folder : watched) {
        if (!wanted.contains(folder)) {
            inotify_rm_watch(mFd, mIds.value(folder));
            mFolders.remove(mIds.take(folder));
        }
    }

    bool complete = true;
    for (const QString &folder : std::as_const(wanted)) {
        if (mIds.contains(folder)) {
            continue;
        }
        // Not each write, only when the file is closed after it
        int id = inotify_add_watch(mFd, QFile::encodeName(folder).constData(), IN_CLOSE_WRITE | IN_CREATE | IN_DELETE
                                   | IN_MOVED_FROM | IN_MOVED_TO | IN_ATTRIB | IN_DELETE_SELF | IN_MOVE_SELF
                                   | IN_ONLYDIR | IN_EXCL_UNLINK);
        if (id >= 0) {
            mFolders.insert(id, folder);
            mIds.insert(folder, id);
        } else if (errno == ENOSPC || errno == ENOMEM) {
            complete = false; // The limit of the system, fs.inotify.max_user_watches
            break;
        }
    }
    return complete;
}

void FolderWatcher::removeFolder(const QString &folder)
{
    const QStringList watched = mIds.keys();
    for (const QString &name : watched) {
        if (name == folder || name.startsWith(folder + u'/')) {
            inotify_rm_watch(mFd, mIds.value(name));
            mFolders.remove(mIds.take(name));
        }
    }
}

void FolderWatcher::readEvents()
{
    bool any = false;
    bool folders = false;
    alignas(inotify_event) char buffer[16384];
    ssize_t size;
    while ((size = read(mFd, buffer, sizeof(buffer))) > 0) {
        for (ssize_t pos = 0; pos < size;) {
            const auto *event = reinterpret_cast<const inotify_event *>(buffer + pos);
            pos += ssize_t(sizeof(inotify_event) + event->len);
            if (event->mask & IN_Q_OVERFLOW) {
                any = folders = true;
                continue;
            }
            const QString folder = mFolders.value(event->wd);
            if (folder.isEmpty()) {
                continue;
            }
            if (event->mask & IN_IGNORED) { // The folder is gone
                mIds.remove(folder);
                mFolders.remove(event->wd);
                any = folders = true;
                continue;
            }
            const QString name = event->len ? QFile::decodeName(event->name) : QString();
            if (folder == mGitDir) {
                // git status also writes the second one, which would start another git status
                any = any || !(name.endsWith(".lock"_L1) || name.startsWith("sharedindex."_L1));
                continue;
            }
            any = true;
            if (event->mask & IN_ISDIR && event->mask & (IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO)) {
                folders = true;
                if (event->mask & IN_MOVED_FROM) {
                    removeFolder(folder + u'/' + name); // It would be reported with its old name
                }
            }
            folders = folders || name == ".gitignore"_L1;
        }
    }
    if (any) {
        emit changed(folders);
    }
}

#else

FolderWatcher::FolderWatcher(QObject *parent) : QObject(parent) {}
FolderWatcher::~FolderWatcher() {}
bool FolderWatcher::setFolders(const QStringList &, const QString &) { return false; }
void FolderWatcher::readEvents() {}
void FolderWatcher::removeFolder(const QString &) {}

#endif
