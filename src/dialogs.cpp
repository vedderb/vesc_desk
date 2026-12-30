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

#include "dialogs.h"
#include "config.h"
#include <QFileDialog>
#include <QTextDocument>

using namespace Qt::StringLiterals;

QMessageBox::StandardButton showMessage(QWidget *parent, QMessageBox::Icon icon, const QString &title, const QString &text,
                                        QMessageBox::StandardButtons buttons, QMessageBox::StandardButton normal)
{
    QMessageBox box(icon, title, text, buttons, parent);
    box.setTextFormat(Qt::PlainText);
    box.setDefaultButton(normal);
    return QMessageBox::StandardButton(box.exec());
}

void warn(QWidget *parent, const QString &title, const QString &text)
{
    showMessage(parent, QMessageBox::Warning, title, text);
}

bool confirm(QWidget *parent, const QString &title, const QString &question)
{
    return showMessage(parent, QMessageBox::Question, title, question, QMessageBox::Yes | QMessageBox::No) == QMessageBox::Yes;
}

QString plainTip(const QString &text)
{
    return Qt::mightBeRichText(text) ? "<span style='white-space: pre-wrap'>"_L1 + text.toHtmlEscaped() + "</span>"_L1 : text;
}

QString askForFolder(QWidget *parent, const QString &title)
{
    const QString folder = QFileDialog::getExistingDirectory(parent, title, settings().value("lastFolder"_L1).toString());
    if (!folder.isEmpty()) {
        settings().setValue("lastFolder"_L1, QFileInfo(folder).path());
    }
    return folder;
}
