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

#include "terminalhelp.h"
#include "pageview.h"
#include <QDialogButtonBox>
#include <QToolButton>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

// The README has the same with more details
static const char helpText[] = R"(| Key | What it does |
|---|---|
| Ctrl+Shift+C, Ctrl+Shift+V | Copy and paste |
| Shift+Insert, middle button | Paste what is selected |
| Ctrl+click | Open an address or a file, also at a line |
| Shift+Page Up, Shift+Page Down | Scroll. With Home and End to the beginning and the end |
| Ctrl+Page Up, Ctrl+Page Down | The terminal before or after |
| Ctrl+Shift+T, Ctrl+Shift+W | New terminal, close this one |
| Ctrl++, Ctrl+-, Ctrl+0 | Text size |
| Shift+Enter | A new line in Claude Code and Codex |
| Shift with the mouse | Select when the program uses the mouse itself |
| F12 | Show or hide the terminals |

All other keys go to the program.

### Restarts

| | Programs in the terminals |
|---|---|
| The terminals are hidden | Go on |
| **Restart** in the ☰ menu, also to a newer version | Go on, with what is on the screen |
| The terminal, its tab or VESC Desk is closed | End, after a question |
| The computer is turned off, or a crash | End |

The terminals are there again after all of that, with a new shell in the same folder when the old one ended. Only one that you closed yourself is gone. On Linux, Claude Code and Codex then go on with their session when you open their terminal.

### From another computer

- **It is the same terminal in both windows.** The program always runs on the work computer, with its files and USB devices.
- **It has one size**, which is that of the window where you typed last.
- **When the connection is lost**, or VESC Desk is closed or restarted on the other computer, the programs go on. You see what they wrote when it is connected again.
- **On the work computer** it is as in the table above. After a **Restart** there the other one connects again by itself, unless SSH needs your password.

### Programs with windows

Start one in a terminal, such as `vesc_tool`. It runs on the work computer, and its windows open on the computer where you typed in that terminal last. They move along when you type on the other one.

- **Both computers need Xpra** for that. When it is missing the windows open on the work computer, and a button with a window beside the tabs tells how to install it.
- **Terminals that were opened on the work computer** are cleared and get a new shell when you first show them on the other one. One where something runs stays as it is, and its programs open on the work computer. **One per Repository** changes that at once, after a question.
- **They go on** when the connection is lost and after a **Restart** on either computer, and their windows come back. They end when VESC Desk is closed on the work computer, after a question.
- **Some programs only run once**, such as Nautilus and most browsers. They open where they run already. `nautilus -q; nautilus` ends that one first, with its windows. To look at files, the Nautilus on this computer is simpler: press Ctrl+L there and write `sftp://name@computer/`.
- **3D is drawn by the processor** of the work computer. If a large model is slow, install VirtualGL there and start the program with `vglrun -d egl0 <program>`, which uses its graphics card. Simple windows can get slower with it, and a Flatpak or a Snap may not work with it.
- **Too small or too large?** **Text Size in Programs** is in the ☰ menu while the tab of the other computer is in front.
)";

TerminalHelp::TerminalHelp(QWidget *parent) : QDialog(parent)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Terminals"));
    auto *view = new PageView;
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(view, 1);
    layout->addWidget(buttons);
    view->setPage(QString::fromUtf8(helpText), QString());
    const int line = fontMetrics().lineSpacing();
    resize(line * 42, line * 38);
}

QToolButton *TerminalHelp::makeButton()
{
    auto *button = new QToolButton;
    button->setText(u"?"_s);
    button->setAccessibleName(tr("About Terminals"));
    button->setToolTip(tr("The keys in a terminal, and how terminals and programs work from another computer"));
    connect(button, &QToolButton::clicked, button, [button]() {
        auto *open = button->findChild<TerminalHelp *>();
        if (!open) {
            open = new TerminalHelp(button);
        }
        open->show();
        open->raise();
    });
    return button;
}
