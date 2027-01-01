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

#include "updatebar.h"
#include "dialogs.h"
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QUrl>

using namespace Qt::StringLiterals;

UpdateBar::UpdateBar(QWidget *parent) : QWidget(parent), mText(new QLabel), mButton(new QPushButton)
{
    setObjectName(u"newer"_s);
    setAttribute(Qt::WA_StyledBackground);
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(6, 0, 4, 0);
    layout->addWidget(mText);
    layout->addWidget(mButton);
    mText->setTextFormat(Qt::PlainText);
    hide();
    connect(mButton, &QPushButton::clicked, this, [this]() {
        if (mIsHere) {
            emit restartWanted();
        } else if (mUpdater.canReplace()) {
            mUpdater.replace();
            showProgress(0);
        } else {
            QDesktopServices::openUrl(QUrl(Updater::page()));
        }
    });
    connect(&mUpdater, &Updater::checked, this, [this]() {
        update();
        if (std::exchange(mIsAsked, false) && isHidden()) {
            const QString text = mUpdater.state() + u"\n\n"_s + mUpdater.program.version;
            QMetaObject::invokeMethod(this, [this, text]() { // Later, as it is shown until the user closes it
                showMessage(window(), QMessageBox::Information, tr("Check for Updates"), text);
            }, Qt::QueuedConnection);
        }
    });
    connect(&mUpdater, &Updater::progress, this, &UpdateBar::showProgress);
    connect(&mUpdater, &Updater::ended, this, [this](const QString &error) {
        if (error.isEmpty()) {
            offerRestart();
            return;
        }
        update();
        warn(window(), tr("Update"), tr("It was not updated: %1\n\nThe one that is here goes on working. The newest one is also at %2").arg(error, Updater::page()));
        mUpdater.check();
    }, Qt::QueuedConnection); // As it can come from the download, which must not be deleted while the message is shown
}

void UpdateBar::look()
{
    mIsAsked = !mUpdater.isReplacing();
    mUpdater.check();
}

void UpdateBar::offerRestart()
{
    mIsHere = true;
    update();
}

void UpdateBar::update()
{
    if (mUpdater.isReplacing()) {
        return;
    }
    const bool canReplace = mUpdater.canReplace();
    mText->setText(tr("There is a newer %1").arg(QStringLiteral(APP_NAME)));
    mButton->setEnabled(true);
    if (mIsHere) {
        mText->setToolTip(tr("The program was built or downloaded again since this window was opened"));
        mButton->setText(tr("Restart"));
        mButton->setToolTip(tr("Everything that is open is there again after it, and what runs in terminals goes on"));
    } else {
        mText->setToolTip(plainTip(tr("From %1").arg(mUpdater.newer().version)));
        mButton->setText(canReplace ? tr("Update") : tr("Download…"));
        const QString size = QLocale().formattedDataSize(mUpdater.newer().size, 0, QLocale::DataSizeSIFormat);
        mButton->setToolTip(canReplace ? tr("Downloads %1 from GitHub and replaces\n%2\nIt is used after a restart.").arg(size, mUpdater.program.file)
                                       : tr("Opens the page with it in the browser"));
    }
    setVisible(mIsHere || mUpdater.hasNewer());
}

void UpdateBar::showProgress(int percent)
{
    mText->setText(tr("Downloading… %1 %").arg(percent));
    mText->setToolTip(QString());
    mButton->setEnabled(false);
}
