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

#ifndef TERMINALHELP_H
#define TERMINALHELP_H

#include <QDialog>

class QToolButton;

// The keys in a terminal, what goes on when it is hidden or closed, and how it works from another computer. It stays open beside the window.
class TerminalHelp : public QDialog
{
    Q_OBJECT

public:
    explicit TerminalHelp(QWidget *parent);

    static QToolButton *makeButton(); // Shows it
};

#endif // TERMINALHELP_H
