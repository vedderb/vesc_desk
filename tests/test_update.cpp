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

#include "twowindows.h"
#include "temprepo.h"
#include <QDialog>
#include <QBuffer>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalSpy>
#include <QTimer>

using namespace Qt::StringLiterals;

// The older one of two programs gets the newer one. Here they are scripts.
class TestUpdate : public QObject, private TwoWindows
{
    Q_OBJECT

    std::unique_ptr<TempRepo> mRepo;
    QStringList mShown; // The questions and messages

    Program make(const QString &name, qint64 time, const QByteArray &end = "exit 0", qsizetype size = 3000000)
    {
        const QString path = mDir.filePath(name);
        QFile file(path);
        file.remove();
        const QByteArray text = "#!/bin/sh\necho " + name.toUtf8() + "\n" + end + "\n#" + QByteArray(size, 'x') + QByteArray::number(time);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(text);
            file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        }
        return {name, time, text.size(), u"test"_s, true, path};
    }
    static QByteArray content(const Program &program)
    {
        QFile file(program.file);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    QPushButton *button() const
    {
        for (auto *one : mTab->findChildren<QPushButton *>()) {
            if (one->text().startsWith("Update"_L1) && !one->isHidden()) {
                return one;
            }
        }
        return nullptr;
    }
    void connectWith(const Program &here, const Program &there)
    {
        QTest::qWait(200); // Nothing is on its way any more
        mMain->host()->program = here;
        mTab->program = there;
        mTab->connectNow(false);
        QVERIFY(QTest::qWaitFor([this]() { return mTab->isConnected(); }));
    }
    // What they ask is answered with yes
    void answerAll()
    {
        auto *timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, [this]() {
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                mShown.append(box->text());
                QAbstractButton *yes = box->button(QMessageBox::Yes);
                yes ? yes->click() : box->reject();
            }
        });
        timer->start(50);
    }

private slots:
    void initTestCase()
    {
        QVERIFY(prepare());
        mRepo = std::make_unique<TempRepo>();
        openHere({mRepo->path});
        disconnect(mMain->host(), &RemoteHost::restartWanted, nullptr, nullptr);
        openThere();
        answerAll();
        QTRY_VERIFY(mTab->isConnected());
        QVERIFY(!button()); // They are the same
    }
    void cleanupTestCase() { closeBoth(); }
    void init() { mShown.clear(); }

    void newer()
    {
        Program one = make(u"one"_s, 100), two = make(u"two"_s, 200);
        QVERIFY(two.canReplace(one) && !one.canReplace(two) && !one.canReplace(one));
        QVERIFY(Program::from(two.toJson()).canReplace(one));
        two.system = u"other"_s;
        QVERIFY(!two.canReplace(one));
        two.system.clear();
        one.system.clear();
        QVERIFY(!two.canReplace(one)); // They are no AppImages
        QVERIFY(!Program::own().canBeReplaced); // Nor is this
    }

    void fromThere() // The one on the work computer is newer
    {
        const Program newer = make(u"newer"_s, 200), older = make(u"older"_s, 100);
        connectWith(newer, older);
        QTRY_VERIFY(button());
        QCOMPARE(button()->text(), u"Update Here"_s);
        QSignalSpy replaced(mTab.get(), &RemoteTab::programReplaced);
        button()->click();
        QTRY_COMPARE(content(older), content(newer));
        QCOMPARE(mShown.size(), 1);
        QVERIFY(mShown[0].contains(older.file) && mShown[0].contains(u"newer"_s));
        QTRY_COMPARE(replaced.count(), 1);
        QTRY_VERIFY(mTab->isConnected());
        QTest::qWait(200);
        QVERIFY(!button()); // It only needs a restart
        QVERIFY(QFileInfo(older.file).isExecutable() && !QFile::exists(older.file + u".new"_s));
        mTab->showTerminals(true);
        QTRY_VERIFY(mTab->current()); // It is used as before
    }

    void toThere()
    {
        const Program newer = make(u"newer"_s, 200), older = make(u"older"_s, 100);
        connectWith(older, newer);
        QTRY_VERIFY(button());
        QCOMPARE(button()->text(), u"Update There"_s);
        QSignalSpy replaced(mMain->host(), &RemoteHost::programReplaced), restart(mMain->host(), &RemoteHost::restartWanted);
        button()->click();
        QTRY_COMPARE(content(older), content(newer));
        QTRY_COMPARE(replaced.count(), 1);
        QTRY_COMPARE(restart.count(), 1);
        QTRY_VERIFY(mTab->isConnected());
        QCOMPARE(mShown.size(), 1);
        QVERIFY(!button());
    }

    // It does not start again while something is asked or a chat works, but after that. Until then an even newer one can come.
    void later()
    {
        const Program newest = make(u"newest"_s, 300), newer = make(u"newer"_s, 200), older = make(u"older"_s, 100);
        QDialog asks(mMain.get());
        QSignalSpy restart(mMain->host(), &RemoteHost::restartWanted);
        for (const Program &next : {newer, newest}) {
            mShown.clear();
            const bool isFirst = next.time == newer.time;
            connectWith(isFirst ? older : mMain->host()->program, next);
            QTRY_VERIFY(button());
            asks.open();
            button()->click();
            QTRY_COMPARE(content(older), content(next));
            QTRY_COMPARE(mShown.size(), 2);
            QVERIFY(mShown[1].contains(u"starts again"_s));
            QTRY_VERIFY(mTab->isConnected());
            QTest::qWait(200);
            QVERIFY(!button()); // It has the same
        }
        QCOMPARE(restart.count(), 0);
        asks.close();
        QTRY_COMPARE_WITH_TIMEOUT(restart.count(), 1, 7000);
    }

    // Two at the same time would write to the same file
    void twice()
    {
        const Program newer = make(u"newer"_s, 200), older = make(u"older"_s, 100);
        QFile from(newer.file);
        QVERIFY(from.open(QIODevice::ReadOnly));
        QBuffer nothing;
        QVERIFY(nothing.open(QIODevice::ReadOnly));
        ProgramReceiver first(&nothing, older, newer, FileSender::hashOf(newer.file));
        ProgramReceiver second(&from, older, newer, FileSender::hashOf(newer.file));
        const QSignalSpy ended(&second, &ProgramReceiver::ended);
        const QByteArray before = content(older);
        first.read();
        second.read();
        QTRY_COMPARE(ended.count(), 1);
        QVERIFY(!ended[0][0].toString().isEmpty());
        QCOMPARE(content(older), before);
        QVERIFY(QFile::exists(older.file + u".new"_s)); // Of the first one
    }

    // The one that works stays when the new one does not start or does not arrive
    void bad()
    {
        const Program broken = make(u"broken"_s, 200, "exit 1");
        for (const bool isHere : {false, true}) {
            mShown.clear();
            const Program older = make(u"older"_s, 100);
            const QByteArray before = content(older);
            isHere ? connectWith(older, broken) : connectWith(broken, older);
            QTRY_VERIFY(button());
            button()->click();
            QTRY_COMPARE(mShown.size(), 2);
            QVERIFY(mShown[1].contains(u"not updated"_s) && mShown[1].contains(u"does not start"_s));
            QCOMPARE(content(older), before);
            QVERIFY(!QFile::exists(older.file + u".new"_s));
            QTRY_VERIFY(mTab->isConnected() && button()); // It can be tried again
        }
    }

    void lost()
    {
        const Program newer = make(u"newer"_s, 200, "exit 0", 200000000);
        for (const bool isHere : {false, true}) {
            mShown.clear();
            const Program older = make(u"older"_s, 100);
            const QByteArray before = content(older);
            isHere ? connectWith(older, newer) : connectWith(newer, older);
            QTRY_VERIFY(button());
            const QString last = link();
            button()->click();
            QTRY_VERIFY(QFileInfo(older.file + u".new"_s).size() > 0);
            QVERIFY(link() != last);
            cut();
            QTRY_COMPARE(mShown.size(), 2);
            QVERIFY2(mShown[1].contains(u"connection was lost"_s), qPrintable(mShown[1]));
            QCOMPARE(content(older), before);
            QTRY_VERIFY(!QFile::exists(older.file + u".new"_s));
            QTRY_VERIFY(mTab->isConnected());
        }
    }

    // Only the one who may connect may do this
    void notAllowed()
    {
        const Program newer = make(u"newer"_s, 200), older = make(u"older"_s, 100);
        connectWith(older, newer);
        QTRY_VERIFY(button());
        mMain->host()->comesFromSsh = [](qintptr) { return false; };
        const QByteArray before = content(older);
        button()->click();
        QTRY_COMPARE(mShown.size(), 2);
        QVERIFY(mShown[1].contains(u"SSH server"_s));
        QCOMPARE(content(older), before);
    }
};

QTEST_MAIN(TestUpdate)
#include "test_update.moc"
