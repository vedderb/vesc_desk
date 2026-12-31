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

#ifndef TOOLSDIALOG_H
#define TOOLSDIALOG_H

#include "tools.h"
#include <QDialog>
#include <QTimer>
#include <functional>

class QScrollArea;
class QVBoxLayout;

// Which of the programs that this one uses are on this computer, and how to get the others and log in. It sees it by itself when
// something was installed.
class ToolsDialog : public QDialog
{
    Q_OBJECT

public:
    // Run gets the name of a task for a terminal, see tools::task(). Without it the commands can only be copied.
    ToolsDialog(QWidget *parent, const std::function<void(const QString &task)> &run);

    struct State {
        QList<std::pair<tools::Id, tools::Tool>> tools;
        bool isLoggedIn = false; // To Claude
    };
    static State read(State state); // What was there already is not looked for again. Takes a moment.
    void showState(const State &state);

protected:
    void showEvent(QShowEvent *event) override;

private:
    void fit();
    void readAgain();
    QWidget *makeRow(tools::Id id, const tools::Tool &tool);
    void run(const QString &task);

    const std::function<void(const QString &task)> mRun;
    State mState;
    QScrollArea *mScroll;
    QVBoxLayout *mRows;
    QTimer mTimer;
    bool mIsReading = false;
};

#endif // TOOLSDIALOG_H
