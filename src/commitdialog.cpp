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

#include "commitdialog.h"
#include "pageview.h"
#include "repomodel.h"
#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QGuiApplication>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextDocument>
#include <QVBoxLayout>
#include <QtMath>
#include <memory>

using namespace Qt::StringLiterals;

// What is between ` stays as it is, as nothing in that is HTML
static QString escaped(const QString &line, const QString &letters)
{
    QString text;
    bool isCode = false;
    for (qsizetype i = 0; i < line.size(); i++) {
        if (line[i] == u'`' && (isCode || line.indexOf(u'`', i + 1) > 0)) {
            isCode = !isCode;
        } else if (!isCode && (letters.contains(line[i]) || (line[i] == u'!' && line.mid(i + 1, 1) == "["_L1))) {
            text += u'\\';
        }
        text += line[i];
    }
    return text;
}

QString messageMarkdown(const QString &subject, const QString &body)
{
    constexpr int mostInTitle = 100; // Longer ones are easier to read as text
    static const QRegularExpression startsNew(u"^\\s*([-*+] |\\d+[.)] |>|\\||```|[A-Za-z][A-Za-z-]*: )"_s); // A list, a quote, or such as Signed-off-by:
    QString text = (subject.size() > mostInTitle ? QString() : u"### "_s) + escaped(subject, u"\\*_<[]#&~|"_s) + u"\n\n"_s;
    const QStringList lines = body.split(u'\n');
    qsizetype width = 0; // Where the lines were broken
    for (const QString &line : lines) {
        width = std::max(width, line.size());
    }
    bool isCode = false, canIndent = true; // Lines with spaces in front are only code after an empty one
    for (qsizetype i = 0; i < lines.size(); i++) {
        const QString &line = lines[i], next = lines.value(i + 1);
        const bool isFence = line.trimmed().startsWith("```"_L1);
        isCode = isCode != isFence;
        const bool isIndented = canIndent && (line.startsWith("    "_L1) || line.startsWith(u'\t'));
        canIndent = isIndented || line.trimmed().isEmpty();
        if (isCode || isFence || isIndented) {
            text += line + u'\n';
            continue;
        }
        text += escaped(line, u"<&"_s);
        const bool hadRoom = line.size() + 1 + next.trimmed().section(u' ', 0, 0).size() <= width;
        if (!line.trimmed().isEmpty() && !next.trimmed().isEmpty() && (hadRoom || startsNew.match(next).hasMatch())) {
            text += u"  "_s; // A new line there too
        }
        text += u'\n';
    }
    return text;
}

CommitDialog::CommitDialog(QWidget *parent) : QDialog(parent)
{
    mAbout = new QLabel;
    mAbout->setObjectName(u"hint"_s);
    mAbout->setTextFormat(Qt::PlainText);
    mAbout->setWordWrap(true);
    mAbout->setTextInteractionFlags(Qt::TextSelectableByMouse);
    mView = new PageView;
    connect(mView, &PageView::linkClicked, this, [](const QUrl &url) {
        if (url.scheme() == "https"_L1 || url.scheme() == "http"_L1) {
            QDesktopServices::openUrl(url);
        }
    });

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    const auto addCopy = [&](const QString &name, const QString &help, auto textOf) {
        QPushButton *button = buttons->addButton(name, QDialogButtonBox::ActionRole);
        button->setToolTip(help);
        button->setAutoDefault(false);
        connect(button, &QPushButton::clicked, this, [textOf]() { QGuiApplication::clipboard()->setText(textOf()); });
    };
    addCopy(tr("Copy Message"), tr("As it was written"), [this]() {
        return mCommit.body.isEmpty() ? mCommit.subject : mCommit.subject + u"\n\n"_s + mCommit.body;
    });
    addCopy(tr("Copy Hash"), tr("The ID of the commit"), [this]() { return mCommit.hash; });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(mAbout);
    layout->addWidget(mView, 1);
    layout->addWidget(buttons);
}

void CommitDialog::setCommit(const Commit &commit, const QString &names, const QString &repo)
{
    mCommit = commit;
    setWindowTitle(tr("Commit in %1").arg(repo));
    QStringList about{commit.author, u"%1 (%2)"_s.arg(QLocale().toString(QDateTime::fromMSecsSinceEpoch(commit.time), QLocale::ShortFormat), ageText(commit.time)),
                      commit.hash.left(10)};
    if (!names.isEmpty()) {
        about.append(names);
    }
    mAbout->setText(about.join(u" · "_s));
    mView->setPage(messageMarkdown(commit.subject, commit.body), QString());
    if (!isVisible()) { // As high as it has to be. The user can choose another size, which stays for the next ones.
        const int line = fontMetrics().lineSpacing();
        resize(line * 40, line * 30);
        layout()->activate();
        const std::unique_ptr<QTextDocument> text(mView->document()->clone()); // Its own one has no size before it is shown
        text->setTextWidth(mView->width() - mView->verticalScrollBar()->sizeHint().width());
        resize(width(), height() - mView->height() + qBound(line * 6, qCeil(text->size().height()) + line, line * 28));
    }
    mView->verticalScrollBar()->setValue(0);
}
