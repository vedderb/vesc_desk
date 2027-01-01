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

#include "lowerpanel.h"
#include "partsplitter.h"
#include "theme.h"
#include <QHBoxLayout>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QToolButton>

using namespace Qt::StringLiterals;

constexpr int slideMs = 120;
constexpr double normalPart = 0.4; // Of the tab

LowerPanel::LowerPanel(QWidget *parent) : QWidget(parent)
{
    setObjectName(u"terminals"_s);
    setAttribute(Qt::WA_StyledBackground);
    mButton = new QToolButton;
    mButton->setObjectName(u"terminalButton"_s);
    mButton->setText(tr("Terminal"));
    mButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    mButton->setArrowType(Qt::UpArrow);
    mButton->setToolTip(tr("Show or hide the terminals (F12). Programs in them go on when they are hidden."));
    mLeft = keepWidth(mButton);
    mBar = new QHBoxLayout;
    mBar->setContentsMargins(4, 0, 4, 0);
    mBar->setSpacing(4);
    mBar->addWidget(mLeft);
    mStack = new QStackedWidget;
    mStack->setMinimumHeight(1); // It slides
    mStack->hide();
    mOwn = new QWidget;
    auto *own = new QVBoxLayout(mOwn);
    own->setContentsMargins(0, 0, 0, 0);
    own->setSpacing(0);
    own->addLayout(mBar);
    own->addWidget(mStack, 1);
    mParts = new PartSplitter(0.5);
    mParts->addWidget(mOwn);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(mParts);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

    connect(mParts, &PartSplitter::partChanged, this, &LowerPanel::resized);
    connect(mParts, &PartSplitter::draggedAway, this, [this](const QWidget *widget) { widget == mOwn ? emit draggedAway() : emit guestDraggedAway(); });
    mSlide.setDuration(slideMs);
    mSlide.setEasingCurve(QEasingCurve::OutCubic);
    connect(&mSlide, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        setHeight(value.toInt());
    });
    connect(&mSlide, &QVariantAnimation::finished, this, [this]() {
        if (!isUp()) {
            showParts();
            // What is hidden must not count any more. With a limit below what it seems to need the splitter puts them anywhere.
            mParts->refresh();
            mParts->updateGeometry();
            this->layout()->activate();
            setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
            mSplitter->handle(1)->setEnabled(false);
            setHeight(barHeight());
        }
    });
}

void LowerPanel::setHeight(int height)
{
    const int all = mSplitter->height() - mSplitter->handleWidth();
    mSplitter->setSizes({all - height, height});
}

// The style allows less than the text needs, but the tabs should get narrow and not this
QWidget *LowerPanel::keepWidth(QWidget *button)
{
    auto *widget = new QWidget;
    widget->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    auto *layout = new QHBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    layout->addWidget(button);
    return widget;
}

QSplitter *LowerPanel::placeBelow(QWidget *upper)
{
    mSplitter = new QSplitter(Qt::Vertical);
    mSplitter->addWidget(upper);
    mSplitter->addWidget(this);
    mSplitter->setStretchFactor(0, 1);
    mSplitter->setChildrenCollapsible(false);
    mSplitter->handle(1)->setEnabled(false);
    connect(mSplitter, &QSplitter::splitterMoved, this, [this]() {
        if (isUp()) {
            mHeight = height(); // To save it also when another tab is in front then
        }
        emit resized();
    });
    return mSplitter;
}

int LowerPanel::barHeight() const
{
    return mBar->sizeHint().height();
}

void LowerPanel::showTerminals(bool shown)
{
    mOpen = shown;
    mButton->setArrowType(shown ? Qt::DownArrow : Qt::UpArrow);
    setStyleProperty(mButton, "marked", false);
}

void LowerPanel::addButton(QWidget *button)
{
    if (mRight) {
        mRight->layout()->addWidget(button);
    } else {
        mRight = keepWidth(button);
        showParts();
    }
}

void LowerPanel::setGuest(QWidget *guest, QBoxLayout *bar)
{
    if (mGuest) {
        mSlide.stop();
        mGuestShown = false;
        mGuest->hide();
        mGuest->setParent(nullptr);
        mGuest = nullptr;
        showParts(); // Before its bar is gone
        updateParts();
    }
    mGuestBar = bar;
    if (guest) {
        mGuest = guest;
        mGuest->hide();
        mParts->addWidget(mGuest);
    }
}

void LowerPanel::showGuest(bool shown)
{
    if (mGuest && shown != mGuestShown) {
        mGuestShown = shown;
        updateParts();
    }
}

// What is hidden last stays there until it is down
void LowerPanel::updateParts()
{
    const bool wasUp = mWasUp;
    mWasUp = isUp();
    if (isUp()) {
        showParts();
    }
    if (!mSplitter || isUp() == wasUp) {
        return;
    }
    const int all = mSplitter->height();
    const int from = height();
    if (isUp()) {
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
        mSplitter->handle(1)->setEnabled(true);
        if (mHeight <= barHeight()) {
            mHeight = qRound(all * normalPart);
        }
    } else {
        mHeight = mSlide.state() == QVariantAnimation::Running ? mHeight : from;
    }
    mSlide.stop();
    mSlide.setStartValue(from);
    mSlide.setEndValue(isUp() ? qMin(mHeight, all * 9 / 10) : barHeight());
    mSlide.setDuration(isVisible() ? slideMs : 0);
    mSlide.start();
}

void LowerPanel::showParts()
{
    const bool onlyGuest = mGuestShown && !mOpen;
    QBoxLayout *bar = onlyGuest ? mGuestBar : mBar;
    if (bar->indexOf(mLeft) < 0) {
        bar->insertWidget(0, mLeft);
    }
    QBoxLayout *last = mGuestShown ? mGuestBar : mBar;
    if (mRight && last->indexOf(mRight) < 0) {
        last->addWidget(mRight);
    }
    mStack->setVisible(mOpen);
    mOwn->setVisible(!onlyGuest);
    if (mGuest) {
        mGuest->setVisible(mGuestShown);
    }
    mParts->place();
}

void LowerPanel::loadSizes(const QSettings &settings)
{
    mHeight = settings.value("terminalHeight"_L1, 0).toInt();
    mParts->setPart(settings.value("partBesideTerminals"_L1, 0.5).toDouble());
}

void LowerPanel::saveSizes(QSettings &settings) const
{
    settings.setValue("terminalHeight"_L1, isUp() && isVisible() && mSlide.state() == QVariantAnimation::Stopped ? height() : mHeight);
    settings.setValue("partBesideTerminals"_L1, mParts->part());
}
