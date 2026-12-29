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

// Makes the picture for README.md with made-up repositories: QT_QPA_PLATFORM=offscreen ./picture ../doc/window.png
#include "mainwindow.h"
#include "temprepo.h"
#include <QApplication>
#include <QStyleHints>

using namespace Qt::StringLiterals;

static QByteArray source(bool changed)
{
    QByteArray text = "#include \"kettle.h\"\n\nKettle::Kettle(int liters) : mLiters(liters)\n{\n}\n\n"
                      "void Kettle::update(float seconds)\n{\n";
    text += changed ? "    if (!mOn || mLiters <= 0) {\n        return;\n    }\n"
                    : "    if (!mOn) {\n        return;\n    }\n";
    text += changed ? "    mTemperature += heatRate(mLiters) * seconds;\n" : "    mTemperature += 0.4f * seconds;\n";
    text += "\n    if (mTemperature >= 100.0f) {\n        mOn = false;\n        emit boiled();\n    }\n}\n\n";
    if (changed) {
        text += "// Degrees per second. More water takes longer.\nfloat Kettle::heatRate(int liters) const\n{\n"
                "    return 0.48f / float(liters);\n}\n\n";
    }
    text += "void Kettle::setOn(bool on)\n{\n";
    text += changed ? "    if (on == mOn) {\n        return;\n    }\n" : "";
    return text + "    mOn = on;\n    emit onChanged(on);\n}\n";
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QFont font(u"Ubuntu"_s, 10);
    QApplication::setFont(font);

    TempRepo kettle(u"kettle"_s);
    kettle.write(u"src/kettle.cpp"_s, source(false));
    kettle.write(u"src/kettle.h"_s, "class Kettle\n{\n    void setOn(bool on);\n};\n");
    kettle.write(u"src/oldtimer.cpp"_s, QByteArray(24, '\n'));
    kettle.write(u"README.md"_s, "# Kettle\n\nBoils water.\n");
    kettle.commit("First version");
    kettle.git({"worktree", "add", "-q", "-b", "whistle", "../kettle-whistle"});
    const QString tree = QDir::cleanPath(kettle.path + u"/../kettle-whistle"_s);

    kettle.git({"checkout", "-q", "-b", "heat-rate"});
    kettle.write(u"README.md"_s, "# Kettle\n\nBoils water, and knows how long it takes.\n");
    kettle.write(u"tests/test_heat.cpp"_s, numbered(1, 31));
    QFile::remove(kettle.path + u"/src/oldtimer.cpp"_s);
    kettle.commit("Heat rate");

    auto writeTree = [&](const QString &name, const QByteArray &data) {
        QFile file(tree + u'/' + name);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(data);
        }
    };
    writeTree(u"src/whistle.cpp"_s, numbered(1, 58));
    writeTree(u"src/kettle.h"_s, "class Whistle;\n\nclass Kettle\n{\n    void setOn(bool on);\n    Whistle *mWhistle;\n};\n");

    QTemporaryDir dir;
    MainWindow window(dir.filePath(u"settings.ini"_s));
    window.resize(1240, 700);
    window.addRepo(kettle.path);
    window.addRepo(tree);
    window.show();
    QTest::qWait(1000);
    window.viewer()->open({window.model()->repos()[1], u"src/kettle.h"_s}, Viewer::Keep);
    window.viewer()->open({window.model()->repos()[0], u"src/kettle.h"_s}, Viewer::Keep);
    QTest::qWait(300);
    kettle.write(u"src/kettle.h"_s, "class Kettle\n{\n    void setOn(bool on);\n    float heatRate(int liters) const;\n};\n");
    QTest::qWait(300);
    kettle.write(u"src/kettle.cpp"_s, source(true));
    QTest::qWait(2500);
    return window.grab().save(QString::fromLocal8Bit(argc > 1 ? argv[1] : "window.png")) ? 0 : 1;
}
