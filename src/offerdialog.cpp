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

#include "offerdialog.h"
#include "config.h"
#include "dialogs.h"
#include "repomodel.h"
#include "theme.h"
#include <QButtonGroup>
#include <QDialogButtonBox>
#include <QDir>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace {

enum Role { PathRole = Qt::UserRole, ChangedRole };

class OfferItem : public QListWidgetItem
{
public:
    using QListWidgetItem::QListWidgetItem;
    bool operator<(const QListWidgetItem &other) const override
    {
        const qint64 changed = data(ChangedRole).toLongLong(), otherChanged = other.data(ChangedRole).toLongLong();
        if (latestFirst && changed != otherChanged) {
            return changed > otherChanged;
        }
        return text().compare(other.text(), Qt::CaseInsensitive) < 0;
    }
    bool latestFirst = false;
};

// With the age at the right
class OfferDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const qint64 changed = index.data(ChangedRole).toLongLong();
        const QString age = changed > 0 ? ageText(changed) : QString();
        QStyledItemDelegate::paint(painter, option, index);
        painter->save();
        painter->setPen(colors().muted);
        painter->setFont(option.font);
        painter->drawText(option.rect.adjusted(0, 0, -6, 0), Qt::AlignRight | Qt::AlignVCenter, age);
        painter->restore();
    }
};

} // namespace

OfferDialog::OfferDialog(const QString &text, const QList<Offer> &offers, QWidget *parent) : QDialog(parent)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Add Folder"));
    mFilter = new QLineEdit;
    mFilter->setPlaceholderText(tr("Filter"));
    mFilter->setToolTip(tr("Parts of the name or the branch, in any order. What you checked stays checked when it is not listed."));
    mFilter->setClearButtonEnabled(true);
    mFilter->installEventFilter(this);
    mList = new QListWidget;
    mList->setItemDelegate(new OfferDelegate(mList));
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    mAdd = buttons->addButton(tr("Add"), QDialogButtonBox::AcceptRole);
    mAdd->setDefault(true);

    auto *orders = new QWidget;
    orders->setObjectName(u"lists"_s);
    auto *ordersLayout = new QHBoxLayout(orders);
    ordersLayout->setContentsMargins(0, 0, 0, 0);
    ordersLayout->setSpacing(0);
    auto *group = new QButtonGroup(this);
    const bool latestFirst = settings().value("offersLatestFirst"_L1, false).toBool();
    for (const bool latest : {false, true}) {
        auto *button = new QPushButton(latest ? tr("Latest") : tr("Name"));
        button->setToolTip(latest ? tr("Those with the latest commits first") : tr("In the order of their names"));
        button->setCheckable(true);
        button->setChecked(latest == latestFirst);
        button->setAutoDefault(false);
        button->setFocusPolicy(Qt::TabFocus);
        group->addButton(button, latest);
        ordersLayout->addWidget(button);
    }

    auto *layout = new QVBoxLayout(this);
    auto *bar = new QHBoxLayout;
    bar->addWidget(mFilter, 1);
    bar->addWidget(orders);
    layout->addWidget(new QLabel(text));
    layout->addLayout(bar);
    layout->addWidget(mList);
    layout->addWidget(buttons);
    for (const Offer &offer : offers) {
        QString name = offer.path.section(u'/', -1);
        if (!offer.note.isEmpty() && offer.note != name) {
            name += u"  (%1)"_s.arg(offer.note);
        }
        auto *item = new OfferItem(name, mList);
        item->setToolTip(plainTip(QDir::toNativeSeparators(offer.path)));
        item->setData(PathRole, offer.path);
        item->setData(ChangedRole, offer.changed);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Unchecked);
    }
    setLatestFirst(latestFirst);

    auto showCount = [this]() {
        const qsizetype count = checked().size();
        mAdd->setText(count > 0 ? tr("Add %1").arg(count) : tr("Add"));
        mAdd->setEnabled(count > 0);
    };
    showCount();
    connect(mList, &QListWidget::itemChanged, this, showCount);
    connect(mFilter, &QLineEdit::textChanged, this, &OfferDialog::filter);
    connect(group, &QButtonGroup::idClicked, this, [this](int latest) {
        settings().setValue("offersLatestFirst"_L1, latest == 1);
        setLatestFirst(latest == 1);
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(this, &QDialog::accepted, this, [this]() { emit chosen(checked()); });
    resize(480, 420);
    mFilter->setFocus();
}

// Down goes from the filter to the list
bool OfferDialog::eventFilter(QObject *object, QEvent *event)
{
    if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Down) {
        for (int i = 0; i < mList->count(); i++) {
            if (!mList->item(i)->isHidden()) {
                mList->setCurrentRow(i);
                mList->setFocus();
                return true;
            }
        }
    }
    return QDialog::eventFilter(object, event);
}

void OfferDialog::filter()
{
    const QStringList words = mFilter->text().split(u' ', Qt::SkipEmptyParts);
    for (int i = 0; i < mList->count(); i++) {
        QListWidgetItem *item = mList->item(i);
        item->setHidden(!std::all_of(words.cbegin(), words.cend(), [&](const QString &word) { return item->text().contains(word, Qt::CaseInsensitive); }));
    }
}

void OfferDialog::setLatestFirst(bool latestFirst)
{
    for (int i = 0; i < mList->count(); i++) {
        static_cast<OfferItem *>(mList->item(i))->latestFirst = latestFirst;
    }
    mList->sortItems();
    mList->scrollToTop();
}

QStringList OfferDialog::checked() const
{
    QStringList paths;
    for (int i = 0; i < mList->count(); i++) {
        if (mList->item(i)->checkState() == Qt::Checked) {
            paths.append(mList->item(i)->data(PathRole).toString());
        }
    }
    return paths;
}
