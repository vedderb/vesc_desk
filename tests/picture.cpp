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

// Makes the pictures for README.md with made-up repositories: QT_QPA_PLATFORM=offscreen build/picture doc
#include "agentserver.h"
#include "remotehost.h"
#include "remotetab.h"
#include "commitdialog.h"
#include "logpanel.h"
#include "markdownedit.h"
#include "askdialog.h"
#include "chatpage.h"
#include "diffview.h"
#include "loadpanel.h"
#include "mainwindow.h"
#include "pagetab.h"
#include "repomodel.h"
#include "searchdialog.h"
#include "chatpanel.h"
#include "workspace.h"
#include "temprepo.h"
#include "tools.h"
#include "toolsdialog.h"
#include "terminalpanel.h"
#ifdef HAS_TERMINAL
#include "terminalhelp.h"
#endif
#include "theme.h"
#include <QComboBox>
#include <QCursor>
#include <QPainter>
#include <QPushButton>
#include <QToolButton>
#include <QMenu>
#include <QApplication>

using namespace Qt::StringLiterals;

// With branches that were merged, and one that was not
static void fillHistory(const TempRepo &repo)
{
    qint64 time = QDateTime::currentSecsSinceEpoch() - 21 * 24 * 3600;
    const auto commit = [&](const QByteArray &subject, const QString &file, int lines) {
        qputenv("GIT_COMMITTER_DATE", QByteArray::number(time += 31 * 3600) + " +0000");
        qputenv("GIT_AUTHOR_DATE", qgetenv("GIT_COMMITTER_DATE"));
        repo.write(file, numbered(1, lines));
        repo.commit(subject);
    };
    const auto merge = [&](const QByteArray &branch) {
        qputenv("GIT_COMMITTER_DATE", QByteArray::number(time += 3600) + " +0000");
        qputenv("GIT_AUTHOR_DATE", qgetenv("GIT_COMMITTER_DATE"));
        repo.git({"checkout", "-q", "main"});
        repo.git({"merge", "-q", "--no-ff", "-m", "Merge branch '" + branch + "'", branch});
    };
    commit("Pump and soil sensor", u"src/pump.cpp"_s, 40);
    commit("Read the sensor every ten minutes", u"src/sensor.cpp"_s, 25);
    repo.git({"tag", "v1.0"});
    repo.git({"checkout", "-q", "-b", "weather"});
    commit("Read the weather forecast", u"src/weather.cpp"_s, 60);
    repo.git({"checkout", "-q", "main"});
    commit("Stop the pump when the tank is empty", u"src/pump.cpp"_s, 52);
    repo.git({"checkout", "-q", "-b", "battery"});
    commit("Sleep between the readings\n\nThe battery lasted for two days, as the processor waited for the next reading at\n"
           "full speed. It sleeps now, and `wakeUp()` sets the clock again.\n\n- The pump is switched off before it sleeps\n"
           "- A button press still wakes it\n\nMeasured: 0.2 mA instead of 38 mA\nCloses: 12", u"src/sleep.cpp"_s, 30);
    commit("Measure the battery", u"src/battery.cpp"_s, 22);
    repo.git({"checkout", "-q", "weather"});
    commit("Do not water when it is going to rain", u"src/pump.cpp"_s, 47);
    merge("battery");
    repo.git({"checkout", "-q", "weather"});
    repo.write(u"src/pump.cpp"_s, numbered(1, 52));
    commit("Test for the forecast", u"tests/test_weather.cpp"_s, 44);
    merge("weather");
    repo.git({"tag", "v1.1"});
    commit("Water in the evening, as less of it dries then", u"src/schedule.cpp"_s, 35);
    repo.git({"checkout", "-q", "-b", "app"});
    commit("Page for the phone", u"app/page.html"_s, 70);
    repo.git({"checkout", "-q", "main"});
    commit("The tank has a second sensor", u"src/tank.cpp"_s, 28);
    qunsetenv("GIT_COMMITTER_DATE");
    qunsetenv("GIT_AUTHOR_DATE");
}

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

// Of a kettle
static QByteArray drawing(const QByteArray &color, const QByteArray &steam)
{
    return "<svg xmlns='http://www.w3.org/2000/svg' width='160' height='140'>\n" + steam
           + "<path d='M36 50 h64 l14 74 h-92 z' fill='" + color + "'/>\n<path d='M104 62 q36 -6 34 40 q-2 12 -22 14' stroke='" + color
           + "' stroke-width='9' fill='none'/>\n<path d='M32 74 l-20 -18' stroke='" + color + "' stroke-width='11'/>\n<rect x='30' y='38' width='76' height='9' rx='4' fill='#868e96'/>\n</svg>\n";
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    applyTheme(argc > 2 && qstrcmp(argv[2], "light") == 0);

    TempRepo kettle(u"kettle"_s);
    qputenv("HOME", QFileInfo(kettle.path).path().toUtf8()); // So that the folders are as those of a user
    const QString conversations = QDir::homePath() + u"/.claude/projects/kettle"_s; // For the cost in Usage
    QFile conversation(conversations + u"/made-up.jsonl"_s);
    if (QDir().mkpath(conversations) && conversation.open(QIODevice::WriteOnly)) {
        for (int i = 0; i < 20; i++) {
            conversation.write("{\"type\":\"assistant\",\"timestamp\":\"" + QDateTime::currentDateTimeUtc().addDays(-i).toString(Qt::ISODate).toUtf8()
                               + "\",\"message\":{\"id\":\"" + QByteArray::number(i) + "\",\"model\":\"claude-opus-5-6\",\"usage\":{\"input_tokens\":900,"
                               "\"output_tokens\":250000,\"cache_read_input_tokens\":30000000,\"cache_creation_input_tokens\":400000}}}\n");
        }
        conversation.close();
    }
    kettle.write(u"src/kettle.cpp"_s, source(false));
    kettle.write(u"src/kettle.h"_s, "class Kettle\n{\n    void setOn(bool on);\n};\n");
    kettle.write(u"src/oldtimer.cpp"_s, QByteArray(24, '\n'));
    kettle.write(u"kettle.svg"_s, drawing("#5b8def", ""));
    kettle.write(u"README.md"_s, "# Kettle\n\nBoils water.\n\n## Use\n\n- Fill it\n- Turn it on\n- Wait\n\n| Water | Time |\n|---|---|\n| 1 l | 4 min |\n\nIt has no display.\n");
    kettle.write(u"src/display/display.cpp"_s, "#include \"display.h\"\n#include \"kettle.h\"\n\nDisplay::Display(Kettle *kettle) : mKettle(kettle)\n{\n"
                 "    connect(kettle, &Kettle::onChanged, this, &Display::update);\n}\n\n// Shows how warm the water is, or nothing when it is off\n"
                 "void Display::update()\n{\n    if (!mKettle->isOn()) {\n        clear();\n        return;\n    }\n"
                 "    drawText(QString::number(qRound(mKettle->temperature())) + \" °C\");\n}\n");
    kettle.write(u"src/display/display.h"_s, "class Display\n{\n};\n");
    kettle.write(u"src/display/fonts.cpp"_s, "int fonts;\n");
    kettle.write(u"tools/flash.sh"_s, "make flash\n");
    kettle.write(u"LICENSE"_s, "GPL\n");
    kettle.commit("First version");
    kettle.git({"worktree", "add", "-q", "-b", "whistle", "../kettle-whistle"});
    const QString tree = QDir::cleanPath(kettle.path + u"/../kettle-whistle"_s);

    kettle.git({"checkout", "-q", "-b", "heat-rate"});
    kettle.write(u"kettle.svg"_s, drawing("#e8590c", "<path d='M52 30 q-7 -7 0 -13 t0 -13 M74 30 q-7 -7 0 -13 t0 -13' stroke='#9aa0a6' stroke-width='4' fill='none'/>"));
    kettle.write(u"README.md"_s, "# Kettle\n\nBoils water, and knows how long it takes.\n\n## Use\n\n- Fill it\n- Turn it on\n- Read on the display how long it takes\n\n| Water | Time |\n|---|---|\n| 1 l | 3.5 min |\n| 1.7 l | 6 min |\n\n> [!TIP]\n> It turns off when it boils.\n");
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

    const QString to = QString::fromLocal8Bit(argc > 1 ? argv[1] : ".") + u'/';
    kettle.write(u"../kettle.md"_s, "# The Kettle\n\n- [kettle](kettle): What runs in it\n- [kettle-whistle](kettle-whistle): With a whistle\n");
    kettle.write(u"../garden/README.md"_s, "# The Garden\n\n- [pump](pump): Waters it\n- [sensors](sensors): How dry it is\n- [site](site): Shows it\n");
    kettle.write(u"../garden/robot.md"_s, "# The Mowing Robot\n\n- [robot](robot): What runs in it\n- [map](map): Where the grass is\n");
    for (const QString &name : {u"pump"_s, u"sensors"_s, u"site"_s, u"robot"_s, u"map"_s}) {
        kettle.write(u"../garden/%1/.git/HEAD"_s.arg(name), "ref: refs/heads/main\n");
    }
    qputenv("XDG_CONFIG_HOME", qgetenv("HOME") + "/.config");
    QDir::setCurrent(QFileInfo(kettle.path).path());
    MainWindow main;
    main.resize(1100, 620);
    main.show();
    QCursor::setPos(main.mapToGlobal(QPoint(main.width() - 1, main.height() - 1))); // Not on a button
    QTest::qWait(300);
    main.grab().save(to + u"start.png"_s);

    main.open({kettle.path + u"/../kettle.md"_s});
    Workspace &window = *main.current();
    QTest::qWait(1000);
    window.viewer()->open({window.model()->repos()[1], u"src/kettle.h"_s}, Viewer::Keep);
    window.viewer()->open({window.model()->repos()[0], u"src/kettle.h"_s}, Viewer::Keep);
    QTest::qWait(300);
    kettle.write(u"src/kettle.h"_s, "class Kettle\n{\n    void setOn(bool on);\n    float heatRate(int liters) const;\n};\n");
    QTest::qWait(300);
    kettle.write(u"src/kettle.cpp"_s, source(true));
    QTest::qWait(2500);
    main.grab().save(to + u"window.png"_s);

    // All files
    window.showList(Workspace::Files);
    window.viewer()->open({window.model()->repos()[0], u"src/display/display.cpp"_s, true});
    QTest::qWait(500);
    main.grab().save(to + u"files.png"_s);
    window.showList(Workspace::Changes);
    window.viewer()->goBack();
    QTest::qWait(300);

    // Side by side, the changes and the whole file
    window.viewer()->setSides(Sides::Joined, false);
    QTest::qWait(500);
    main.grab().save(to + u"sides-changes.png"_s);
    window.viewer()->toggleWholeFile();
    QTest::qWait(500);
    main.grab().save(to + u"sides.png"_s);
    window.viewer()->setSides(Sides::Aligned, false);
    QTest::qWait(500);
    main.grab().save(to + u"sides-aligned.png"_s);
    window.findChild<QPushButton *>(u"sides"_s)->click();
    QTest::qWait(300);
    if (auto *menu = window.findChild<QMenu *>(u"sidesMenu"_s)) {
        menu->grab().save(to + u"sides-menu.png"_s);
        menu->close();
    }
    window.viewer()->setSides(Sides::One, false);
    window.viewer()->open({window.model()->repos()[0], u"kettle.svg"_s});
    QTest::qWait(700);
    main.grab().save(to + u"drawing.png"_s);
    window.viewer()->closeTab();
    window.viewer()->open({window.model()->repos()[0], u"README.md"_s, true});
    window.viewer()->setSides(Sides::Page, true);
    QTest::qWait(700);
    main.grab().save(to + u"beside-page.png"_s);
    window.viewer()->toggleWholeFile();
    QTest::qWait(500);
    main.grab().save(to + u"beside-page-changes.png"_s);
    window.viewer()->setSides(Sides::One, true);
    window.viewer()->closeTab();
    QTest::qWait(300);
    window.viewer()->toggleWholeFile();
    QTest::qWait(500);

    // The menu of the list, with what is behind it
    const auto grabWith = [&main](QWidget *popup, const QString &file) {
        QPixmap picture = main.grab();
        QPainter painter(&picture);
        painter.drawPixmap(main.mapFromGlobal(popup->pos()), popup->grab());
        painter.end();
        picture.save(file);
    };
    for (QPushButton *button : window.findChildren<QPushButton *>()) {
        if (button->accessibleName() == u"View"_s) {
            button->click();
            QTest::qWait(300);
        }
    }
    if (auto *menu = window.findChild<QMenu *>(u"view"_s)) {
        grabWith(menu, to + u"menu-view.png"_s);
        menu->close();
    }

    window.agents()->setAllowed(true);
    QTest::qWait(200);
    window.grab(QRect(0, 0, 400, 60)).save(to + u"bar.png"_s);
    window.agents()->setAllowed(false);

    // Only one folder, with the menu for it
    {
        QMenu menu;
        window.viewer()->addFolders(&menu, window.model()->repos()[0]);
        menu.grab().save(to + u"menu-folders.png"_s);
        window.viewer()->setFolder(window.model()->repos()[0], u"src"_s);
        window.showChanges(window.model()->repos()[0], QString());
        QTest::qWait(500);
        main.grab().save(to + u"folder.png"_s);
        window.viewer()->setFolder(window.model()->repos()[0], QString());
        window.viewer()->goBack();
        QTest::qWait(500);
    }

    // The menu of the window
    if (QToolButton *button = main.findChild<QToolButton *>(u"menu"_s)) {
        button->click();
        QTest::qWait(300);
        if (QWidget *menu = QApplication::activePopupWidget()) {
            grabWith(menu, to + u"menu.png"_s);
            menu->close();
        }
    }

    // The commits of a branch with the description
    window.showList(Workspace::Review);
    QTest::qWait(500);
    window.showDescription();
    if (window.description()) {
        window.description()->edit()->setPlainText(u"The kettle knows how fast it heats, so that the display can show how long it takes.\n\n"
            "- `heatRate()` gives the degrees per second for the water that is in it\n- It does not heat when it is empty\n\n"
            "Tested with 0.5, 1 and 1.7 liters."_s);
        QTest::qWait(700);
        main.grab().save(to + u"review.png"_s);
    }
    window.showList(Workspace::Changes);
    QTest::qWait(200);

    // A terminal in each repository
    if (QToolButton *button = window.findChild<QToolButton *>(u"terminalButton"_s)) {
        kettle.write(u"../.bashrc"_s, "PS1='\\[\\e[1;32m\\]\\W\\[\\e[0m\\]$ '\n");
        qputenv("SHELL", "/bin/bash");
        kettle.write(u"../.hushlogin"_s, QByteArray());
        button->click();
        QTest::qWait(700);
        for (const QString &line : {u"git --no-pager -c color.ui=always log --oneline --stat"_s, u"grep -sn --color=always setOn src/*"_s}) {
            QTest::keyClicks(QApplication::focusWidget(), line + u'\r');
            QTest::qWait(400);
        }
        main.grab().save(to + u"terminal.png"_s);
#ifdef HAS_TERMINAL
        for (QToolButton *help : window.findChildren<QToolButton *>()) {
            if (help->text() == "?"_L1) {
                help->click();
                window.findChild<TerminalHelp *>()->resize(660, 1500); // All of it
                QTest::qWait(300);
                window.findChild<TerminalHelp *>()->grab().save(to + u"terminal-help.png"_s);
                window.findChild<TerminalHelp *>()->close();
            }
        }
#endif
        window.viewer()->view()->setFocus();
        window.writeCommand(u"make test"_s, window.model()->repos()[0]->path(), u"Claude"_s, [](const QString &) {});
        QTest::qWait(1500);
        main.grab().save(to + u"command.png"_s);
#ifdef FAKE_AGENT
        // What is missing, and what installs it
        ToolsDialog tools(&main, [](const QString &) {});
        ToolsDialog::State state;
        for (const tools::Id id : tools::used()) {
            tools::Tool tool = tools::tool(id);
            tool.file = id == tools::ClaudeChat || id == tools::CodexChat || id == tools::Codex ? QString() : u"/usr/bin/"_s + tool.name;
            state.tools.append(std::pair(id, tool));
        }
        tools.show();
        tools.showState(state);
        QTest::qWait(200);
        tools.grab().save(to + u"install.png"_s);
        button->click(); // The terminals are hidden again
        ChatPanel *panel = window.chats();
        panel->start(u"claude"_s, kettle.path, kettle.path);
        const ChatPage *chat = panel->findChild<ChatPage *>();
        const QSize size = main.size();
        main.resize(1300, 720);
        QTest::qWait(700);
        for (QPushButton *one : chat->findChildren<QPushButton *>()) {
            if (one->text().startsWith("Install"_L1)) {
                one->click();
                break;
            }
        }
        QTest::qWait(1500);
        main.grab().save(to + u"chat-missing.png"_s);

        // A chat, with the agent of the tests
        QDir().mkpath(tools::adapterFolder());
        QFile::link(QStringLiteral(FAKE_AGENT), tools::adapterFolder() + u"/claude-agent-acp"_s);
        QFile loggedOut(tools::adapterFolder() + u"/loggedout"_s);
        [[maybe_unused]] const bool isOut = loggedOut.open(QIODevice::WriteOnly);
        window.terminals()->setOpen(false);
        chat->chat()->start();
        QTest::qWait(700);
        main.grab().save(to + u"chat-login.png"_s);
        loggedOut.remove();
        for (const QString &kind : {u"paid"_s, u"extra"_s}) {
            QFile costs(tools::adapterFolder() + u'/' + kind);
            [[maybe_unused]] const bool isMade = costs.open(QIODevice::WriteOnly);
            ChatPage page(new AgentChat(u"claude"_s, window.model()->repos()[0]->path(), QString()));
            page.resize(520, 420);
            page.chat()->start();
            QTest::qWait(700);
            page.grab().save(to + u"chat-%1.png"_s.arg(kind));
            costs.remove();
        }
        QFile many(tools::adapterFolder() + u"/many"_s);
        [[maybe_unused]] const bool areMany = many.open(QIODevice::WriteOnly);
        chat->chat()->start();
        QTest::qWait(700);
        main.grab().save(to + u"chat-earlier.png"_s);
        for (const QString &text : {u"Plan how the kettle can stop when it boils"_s, u"Stop it at 100 degrees"_s}) {
            chat->chat()->send({text});
            QTest::qWait(500);
        }
        main.grab().save(to + u"chat.png"_s);
        for (QToolButton *other : panel->findChildren<QToolButton *>()) {
            if (other->toolTip().startsWith("Put the chats"_L1)) {
                other->click();
                break;
            }
        }
        QTest::qWait(300);
        main.grab().save(to + u"chat-below.png"_s);
        window.terminals()->setOpen(true);
        QTest::qWait(300);
        main.grab().save(to + u"chat-beside.png"_s);
        window.terminals()->setOpen(false);
#ifdef PROGRAM
        // The same in the window of another computer. A script connects them instead of SSH.
        kettle.write(u"../bin/ssh"_s, "#!/bin/sh\nexec " PROGRAM " link\n");
        const QString folder = QFileInfo(kettle.path).path();
        QFile::setPermissions(folder + u"/bin/ssh"_s, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        const QByteArray path = qgetenv("PATH"), runtime = qgetenv("XDG_RUNTIME_DIR");
        setPath(folder);
        qputenv("XDG_RUNTIME_DIR", folder.toUtf8());
        new AgentServer(&main);
        main.host()->comesFromSsh = [](qintptr) { return true; };
        main.host()->setAllowed(true);
        main.openComputer(u"ben@workshop"_s);
        QTest::qWait(1500);
        qobject_cast<RemoteTab *>(main.currentTab())->showTerminals(true);
        QTest::qWait(5200); // With some numbers in the bars
        main.grab().save(to + u"computer.png"_s);
        if (auto *bars = main.findChild<QToolButton *>(u"tabIcon"_s)) { // How busy it is
            bars->click();
            QTest::qWait(3500);
            if (auto *load = main.findChild<LoadPanel *>()) {
                load->grab().save(to + u"load.png"_s);
                load->close();
            }
        }
        main.closeTab(2);
        main.host()->setAllowed(false);
        qputenv("PATH", path);
        qputenv("XDG_RUNTIME_DIR", runtime);
        main.setCurrent(&window);
        QTest::qWait(300);
#endif
        main.resize(size);
        chat->chat()->send({u"And show me where the whistle is"_s});
        QTest::qWait(300);
        main.grab().save(to + u"chat-unread.png"_s);
        for (QToolButton *usage : chat->findChildren<QToolButton *>()) {
            if (usage->text().startsWith("Usage"_L1)) {
                usage->click();
                QTest::qWait(300);
                if (QWidget *menu = QApplication::activePopupWidget()) {
                    menu->grab().save(to + u"chat-usage.png"_s);
                    menu->close();
                }
            }
        }
        chat->chat()->stop();
        QTest::qWait(300);
        panel->setOpen(false);
        button->click();
#endif
        button->click();
        QTest::qWait(300);
    }

    // Comments, and places from an agent
    Repo *repo = window.model()->repos()[0];
    Comment comment{{repo, u"src/kettle.cpp"_s}, u"+     return 0.48f / float(liters);"_s, u"Make 0.48f a constant with a name"_s};
    comment.location.firstLine = comment.location.lastLine = 23;
    window.viewer()->setComments({comment});
    Location place{repo, u"src/kettle.cpp"_s};
    place.firstLine = 9;
    place.lastLine = 11;
    place.note = u"An empty kettle does not heat now"_s;
    Location other{window.model()->repos()[1], u"src/kettle.h"_s};
    other.note = u"The same class in the other worktree"_s;
    window.showPlaces(u"Claude in kettle shows you 2 places"_s, {place, other});
    QTest::qWait(500);
    DiffView *view = window.viewer()->view();
    QTextCursor cursor = view->document()->find(u"mOn = on;"_s);
    cursor.movePosition(QTextCursor::Down, QTextCursor::KeepAnchor);
    view->setTextCursor(cursor);
    window.viewer()->startComment();
    window.findChild<QPlainTextEdit *>(u"wish"_s)->setPlainText(u"Tell the display too"_s);
    main.grab().save(to + u"agents.png"_s);

    SearchDialog search(window.model()->repos(), repo, u"heat"_s);
    search.setAttribute(Qt::WA_DeleteOnClose, false);
    search.resize(900, 330);
    search.show();
    QTest::qWait(700);
    search.grab().save(to + u"search.png"_s);

    AskDialog ask(window.agents(), nullptr, nullptr, window.viewer(), {place, other}, QString());
    ask.setAttribute(Qt::WA_DeleteOnClose, false);
    ask.show();
    QTest::qWait(200);
    ask.grab().save(to + u"ask.png"_s);
    ask.findChildren<QPushButton *>().last()->click();
    ask.grab().save(to + u"ask-copied.png"_s);

    // A page and its text
    kettle.write(u"doc/boiling.md"_s, "# How long it takes to boil\n\nThe kettle heats with **2 kW**. How fast the water gets warm depends "
                 "on how much there is, see [the code](kettle.md).\n\n| Water | Time from 20 °C |\n|---|--:|\n| 0.5 l | 1 min 24 s |\n"
                 "| 1.0 l | 2 min 48 s |\n\n> [!TIP]\n> Only boil what you need. Half the watr takes half the time.\n\n"
                 "## In a script\n\nThis script switches it on, and off again at 80 °C:\n\n```clj\n; For green tea\n(def limit 80.0)\n\n"
                 "(kettle-on true)\n(loopwhile (< (get-temp) limit)\n    (sleep 0.1))\n(kettle-on false)\n(print \"Ready\")\n```\n\n"
                 "## To do\n\n- [x] Measure the power\n- [ ] Take the height above the sea into account\n");
    PageTab *page = main.openPage(kettle.path + u"/doc/boiling.md"_s);
    page->setMode(PageTab::Both);
    QTest::qWait(500);
    main.grab().save(to + u"page.png"_s);

    // All commits, with branches and merges
    const TempRepo garden(u"garden-pump"_s);
    fillHistory(garden);
    main.openFolders({garden.path}, false);
    main.current()->showList(Workspace::History);
    QTest::qWait(1000);
    auto *log = main.current()->findChild<LogPanel *>();
    auto *commits = log->findChild<RepoTree *>();
    for (QComboBox *box : log->findChildren<QComboBox *>()) {
        if (box->itemText(1) == u"All Branches"_s) {
            box->setCurrentIndex(1);
            emit box->activated(1);
        }
    }
    QTest::qWait(700);
    commits->setCurrentIndex(commits->model()->index(8, 0));
    commits->expand(commits->model()->index(8, 0));
    QTest::qWait(700);
    main.grab().save(to + u"log.png"_s);
    log->showMessage(QString::fromUtf8(garden.git({"rev-parse", "battery~1"})).trimmed());
    QTest::qWait(500);
    log->findChild<CommitDialog *>()->grab().save(to + u"message.png"_s);
    log->findChild<CommitDialog *>()->close();
    return 0;
}
