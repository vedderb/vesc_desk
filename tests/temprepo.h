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

#ifndef TEMPREPO_H
#define TEMPREPO_H

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

// Changes are seen at once on Linux, where folders are watched. On other systems the program looks every few seconds.
#ifdef Q_OS_LINUX
constexpr bool isWatched = true;
#else
constexpr bool isWatched = false;
#endif
constexpr int soonMs = isWatched ? 2000 : 12000;

// A repository in a temporary folder
class TempRepo
{
public:
    explicit TempRepo(const QString &name = QStringLiteral("repo"), bool init = true)
    {
        // Nothing from the settings of the user
        qputenv("GIT_CONFIG_GLOBAL", "/dev/null");
        qputenv("GIT_CONFIG_NOSYSTEM", "1");
        for (const char *who : {"AUTHOR", "COMMITTER"}) {
            qputenv(QByteArray("GIT_") + who + "_NAME", "Test");
            qputenv(QByteArray("GIT_") + who + "_EMAIL", "test@example.com");
        }
        path = QDir(mDir.path()).canonicalPath() + u'/' + name;
        QDir().mkpath(path);
        if (init) {
            git({"init", "-q", "-b", "main"});
        }
    }

    QByteArray git(const QList<QByteArray> &args, const QString &folder = QString()) const
    {
        QStringList list;
        for (const QByteArray &arg : args) {
            list.append(QString::fromUtf8(arg));
        }
        QProcess process;
        process.setWorkingDirectory(folder.isEmpty() ? path : folder);
        process.start(QStringLiteral("git"), list);
        process.waitForFinished();
        return process.readAllStandardOutput();
    }

    void write(const QString &name, const QByteArray &data) const
    {
        const QString file = path + u'/' + name;
        QDir().mkpath(QFileInfo(file).path());
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }

    void commit(const QByteArray &message = "Change") const
    {
        git({"add", "-A"});
        git({"commit", "-q", "-m", message});
    }

    QString path;

private:
    QTemporaryDir mDir;
};

inline QByteArray numbered(int from, int to)
{
    QByteArray data;
    for (int i = from; i <= to; i++) {
        data += "line " + QByteArray::number(i) + '\n';
    }
    return data;
}

// So that a test has its own windows and nothing of the user
struct TempHome
{
    TempHome()
    {
        qputenv("XDG_CONFIG_HOME", dir.path().toUtf8());
        qputenv("XDG_RUNTIME_DIR", dir.path().toUtf8());
        QDir::setCurrent(dir.path()); // Home looks for repository sets around it
    }
    ~TempHome()
    {
        QDir::setCurrent(before);
        qputenv("XDG_CONFIG_HOME", "/dev/null"); // What is still written would make the folder again, and nothing removes that
    }
    QTemporaryDir dir;
    QString before = QDir::currentPath();
};

// Programs are found in the folder bin of this one, and then where they are, but without Xpra. The real one would show windows on the
// screen of the user.
inline void setPath(const QString &folder)
{
    const QString others = folder + QStringLiteral("/others");
    QDir().mkpath(others);
    static const QString path = qEnvironmentVariable("PATH");
    for (const QString &from : path.split(QDir::listSeparator())) {
        for (const QFileInfo &file : QDir(from).entryInfoList(QDir::Files)) {
            if (file.fileName() != QStringLiteral("xpra")) {
                QFile::link(file.filePath(), others + u'/' + file.fileName()); // The first one counts
            }
        }
    }
    qputenv("PATH", (folder + QStringLiteral("/bin") + QDir::listSeparator() + others).toUtf8());
}

#endif // TEMPREPO_H
