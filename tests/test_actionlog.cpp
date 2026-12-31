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

#include "actionlog.h"
#include "temprepo.h"
#include <QDir>
#include <QJsonArray>
#include <QTest>

using namespace Qt::StringLiterals;

class TestActionLog : public QObject
{
    Q_OBJECT

private slots:
    void log()
    {
        TempHome home;
        ActionLog::start();
        QCOMPARE(ActionLog::folder(), home.dir.path() + u"/vesc_desk/logs"_s);
        auto search = [](const QString &text, const QString &result, int row) {
            ActionLog::add(u"search"_s, {{u"text"_s, text}, {u"result"_s, result}, {u"row"_s, row}, {u"chosen"_s, u"that"_s},
                                         {u"shown"_s, QJsonArray{u"this"_s, u"that"_s}}});
        };
        search(u"good"_s, u"opened"_s, 1);
        search(u"second"_s, u"opened"_s, 2);
        search(u"nothing"_s, u"closed without opening anything"_s, 0);
        search(u"wrong"_s, u"opened"_s, 1);
        ActionLog::add(u"command"_s, {{u"name"_s, u"Back"_s}});
        const QString report = ActionLog::searchReport();
        QVERIFY(report.contains(u"4 searches, and in 1 of them the first hit was opened"_s));
        QVERIFY(!report.contains(u"“good”"_s));
        QVERIFY(report.contains(u"“second”: opened number 2, that\n    1. this\n    2. that\n"_s));
        QVERIFY(report.contains(u"“nothing”: closed"_s));
        QVERIFY(report.contains(u"“wrong”: opened number 1, that, but came back from it"_s));

        // One file for each session
        QCOMPARE(ActionLog::size().count, 1);
#ifndef Q_OS_WIN // The folder of the user is closed for others there
        QCOMPARE(QFile::permissions(QDir(ActionLog::folder()).entryInfoList(QDir::Files)[0].filePath()) & 0x0077, QFile::Permissions());
#endif
        ActionLog::start();
        QCOMPARE(ActionLog::size().count, 1);
        ActionLog::add(u"tab"_s);
        QCOMPARE(ActionLog::size().count, 2);

        // Off, also in the next session
        ActionLog::setEnabled(false);
        ActionLog::start(); // Windows only tells the size of a file that is closed
        const qint64 bytes = ActionLog::size().bytes;
        ActionLog::add(u"tab"_s);
        ActionLog::start();
        ActionLog::add(u"tab"_s);
        QCOMPARE(ActionLog::size().bytes, bytes);
        ActionLog::clear();
        QCOMPARE(ActionLog::size().count, 0);
        ActionLog::setEnabled(true);
        ActionLog::add(u"tab"_s);
        QCOMPARE(ActionLog::size().count, 1);

        // There are never too many
        for (int i = 0; i < 150; i++) {
            QFile file(ActionLog::folder() + u"/2020-01-01_%1.jsonl"_s.arg(i, 3, 10, QChar(u'0')));
            QVERIFY(file.open(QIODevice::WriteOnly));
        }
        ActionLog::start();
        ActionLog::add(u"tab"_s);
        QCOMPARE(ActionLog::size().count, 100);
    }
};

QTEST_MAIN(TestActionLog)
#include "test_actionlog.moc"
