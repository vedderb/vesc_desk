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

#include "offerdialog.h"
#include "dialogs.h"
#include <QDialogButtonBox>
#include <QDir>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

OfferDialog::OfferDialog(const QString &text, const QList<Offer> &offers, QWidget *parent) : QDialog(parent)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Add Folder"));
    auto *layout = new QVBoxLayout(this);
    mList = new QListWidget;
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    buttons->addButton(tr("Add"), QDialogButtonBox::AcceptRole)->setDefault(true);
    layout->addWidget(new QLabel(text));
    layout->addWidget(mList);
    layout->addWidget(buttons);
    for (const Offer &offer : offers) {
        QString name = offer.path.section(u'/', -1);
        if (!offer.note.isEmpty() && offer.note != name) {
            name += u"  (%1)"_s.arg(offer.note);
        }
        auto *item = new QListWidgetItem(name, mList);
        item->setToolTip(plainTip(QDir::toNativeSeparators(offer.path)));
        item->setData(Qt::UserRole, offer.path);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Unchecked);
    }
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(this, &QDialog::accepted, this, [this]() {
        QStringList paths;
        for (int i = 0; i < mList->count(); i++) {
            if (mList->item(i)->checkState() == Qt::Checked) {
                paths.append(mList->item(i)->data(Qt::UserRole).toString());
            }
        }
        emit chosen(paths);
    });
    resize(480, 320);
}
