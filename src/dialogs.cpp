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
#include <QPointer>
#include <QTextDocument>
#include <algorithm>

using namespace Qt::StringLiterals;

QMessageBox::StandardButton showMessage(QWidget *parent, QMessageBox::Icon icon, const QString &title, const QString &text,
                                        QMessageBox::StandardButtons buttons, QMessageBox::StandardButton normal)
{
    // It is gone with its parent, which can be closed from another computer while this waits
    const QPointer<QMessageBox> box = new QMessageBox(icon, title, text, buttons, parent);
    box->setTextFormat(Qt::PlainText);
    box->setDefaultButton(normal);
    const int answer = box->exec();
    delete box;
    return QMessageBox::StandardButton(answer);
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

QString buttonText(QString text)
{
    return text.replace(u'&', "&&"_L1);
}

// Or something that changes how the rest looks
bool isInvisible(uint character)
{
    switch (QChar::category(character)) {
    case QChar::Other_Control: // Also new lines and tabs
    case QChar::Other_Format: // Such as those that change the order of what is seen
    case QChar::Other_Surrogate:
    case QChar::Other_PrivateUse:
    case QChar::Other_NotAssigned:
    case QChar::Separator_Line:
    case QChar::Separator_Paragraph:
        return true;
    case QChar::Separator_Space:
        return character != ' '; // The others are not spaces for the shell
    default:
        // Letters and marks that are drawn as nothing
        return QList<uint>{0x34f, 0x115f, 0x1160, 0x17b4, 0x17b5, 0x2800, 0x3164, 0xffa0}.contains(character) || (character >= 0x180b && character <= 0x180f)
               || (character >= 0xfe00 && character <= 0xfe0f) || (character >= 0xe0100 && character <= 0xe01ef);
    }
}

QString visibleText(const QString &text)
{
    if (std::none_of(text.cbegin(), text.cend(), [](QChar c) { return c.isSurrogate() || (c != u'\n' && c != u'\t' && isInvisible(c.unicode())); })) {
        return text;
    }
    QString result;
    const QList<uint> characters = text.toUcs4();
    for (const uint c : characters) {
        result += c == '\n' || c == '\t' || !isInvisible(c) ? QString::fromUcs4(reinterpret_cast<const char32_t *>(&c), 1)
                                                            : u"[U+%1]"_s.arg(QString::number(c, 16).toUpper(), 4, QChar(u'0'));
    }
    return result;
}

QString askForFolder(QWidget *parent, const QString &title)
{
    const QString folder = QFileDialog::getExistingDirectory(parent, title, settings().value("lastFolder"_L1).toString());
    if (!folder.isEmpty()) {
        settings().setValue("lastFolder"_L1, QFileInfo(folder).path());
    }
    return folder;
}
