#ifndef TEMPREPO_H
#define TEMPREPO_H

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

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

#endif // TEMPREPO_H
