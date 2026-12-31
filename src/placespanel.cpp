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

#include "placespanel.h"
#include "actionlog.h"
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace {
constexpr qint64 unusedMs = 60 * 60 * 1000; // An hour after they were used last
}

PlacesPanel::PlacesPanel(QWidget *parent) : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    mTitle = new QLabel;
    mTitle->setTextFormat(Qt::PlainText);
    mTitle->setWordWrap(true);
    mTitle->setObjectName(u"placesTitle"_s);
    mList = new QListWidget;
    mList->setObjectName(u"places"_s);
    mList->setIconSize(QSize(10, 10));
    mList->setFrameShape(QFrame::NoFrame);
    mList->setWordWrap(true);
    mList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *buttons = new QHBoxLayout;
    buttons->setContentsMargins(4, 2, 4, 2);
    buttons->setSpacing(3);
    auto *back = new QPushButton(tr("Back"));
    back->setToolTip(tr("To where you were before this list (Alt+Home)"));
    auto *previous = new QToolButton;
    auto *next = new QToolButton;
    previous->setArrowType(Qt::UpArrow);
    previous->setToolTip(tr("Previous place (Alt+Up)"));
    next->setArrowType(Qt::DownArrow);
    next->setToolTip(tr("Next place (Alt+Down)"));
    auto *close = new QPushButton(tr("Close"));
    close->setToolTip(tr("Remove this list and stay here"));
    buttons->addWidget(back);
    buttons->addWidget(previous);
    buttons->addWidget(next);
    buttons->addStretch();
    buttons->addWidget(close);
    layout->addWidget(mTitle);
    layout->addWidget(mList);
    layout->addLayout(buttons);
    hide();

    connect(back, &QPushButton::clicked, this, &PlacesPanel::leave);
    connect(previous, &QToolButton::clicked, this, [this]() { changePlace(-1); });
    connect(next, &QToolButton::clicked, this, [this]() { changePlace(1); });
    connect(close, &QPushButton::clicked, this, &PlacesPanel::clear);
    connect(mList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < mPlaces.size()) {
            ActionLog::add(u"place"_s, {{u"number"_s, row + 1}, {u"of"_s, mPlaces.size()}});
            open(row);
        }
    });
    // Also when it is the current one but the user went somewhere else
    connect(mList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) { open(mList->row(item)); });
    mTimer.setSingleShot(true);
    mTimer.setTimerType(Qt::VeryCoarseTimer);
    connect(&mTimer, &QTimer::timeout, this, &PlacesPanel::clear);
}

void PlacesPanel::open(int row)
{
    used();
    const Location place = mPlaces.value(row); // The list can be gone when this is done
    emit opened(place);
}

void PlacesPanel::fill(const QString &title, const QList<Location> &places)
{
    mPlaces.clear(); // Nothing is opened while the list changes
    mList->clear();
    for (const Location &place : places) {
        QString text = u"%1. %2"_s.arg(mList->count() + 1)
                       .arg(!place.path.isEmpty() ? place.path.section(u'/', -1)
                            : place.commit.isEmpty() ? tr("All changes") : tr("Commit %1").arg(place.commit));
        if (place.firstLine > 0) {
            text += u":%1"_s.arg(place.firstLine);
        }
        text += u"  –  "_s + place.repo->name();
        if (!place.note.isEmpty() || !place.label.isEmpty()) {
            text += u'\n' + (place.note.isEmpty() ? place.label : place.note);
        }
        mList->addItem(new QListWidgetItem(colorIcon(place.repo->color()), text));
    }
    mPlaces = places;
    mTitle->setText(title);
    show();
}

void PlacesPanel::setPlaces(const QString &title, const QList<Location> &places, const Before &before)
{
    // Not when the user was at a place of the list that is there now
    const bool isPlace = std::any_of(mPlaces.cbegin(), mPlaces.cend(), [&](const Location &place) { return place.isSamePlace(before.location); });
    if (!isPlace || !mBefore.location.repo) {
        mBefore = before;
    }
    ActionLog::add(u"places"_s, {{u"title"_s, title}, {u"count"_s, places.size()}});
    fill(title, places);
    mList->setCurrentRow(0);
}

void PlacesPanel::clear()
{
    mPlaces.clear();
    mList->clear();
    hide();
    mTimer.stop();
    mBefore = Before();
    emit changed();
}

void PlacesPanel::used(const QDateTime &when)
{
    mUsed = when;
    mTimer.start(int(qBound(qint64(0), unusedMs - when.msecsTo(QDateTime::currentDateTime()), unusedMs)));
}

void PlacesPanel::changePlace(int step)
{
    const int row = mList->currentRow() + step;
    if (row >= 0 && row < mPlaces.size()) {
        mList->setCurrentRow(row);
    }
}

void PlacesPanel::leave()
{
    if (!isHidden()) {
        const Before before = mBefore;
        clear();
        emit left(before);
    }
}

void PlacesPanel::save(QSettings &settings) const
{
    settings.remove("places"_L1);
    settings.beginWriteArray("places"_L1, int(mPlaces.size()));
    for (int i = 0; i < mPlaces.size(); i++) {
        settings.setArrayIndex(i);
        writeLocation(settings, mPlaces[i]);
    }
    settings.endArray();
    settings.setValue("place"_L1, mList->currentRow());
    settings.setValue("placesTitle"_L1, mTitle->text());
    settings.setValue("placesUsed"_L1, mUsed.toUTC()); // The window on another computer can be in another time zone
    settings.beginGroup("before"_L1);
    writeLocation(settings, mBefore.location);
    settings.endGroup();
    settings.setValue("followBefore"_L1, mBefore.follow);
}

void PlacesPanel::load(QSettings &settings, const QList<Repo *> &repos)
{
    QList<Location> places;
    int current = settings.value("place"_L1, -1).toInt();
    const int wanted = current;
    const int count = settings.beginReadArray("places"_L1);
    for (int i = 0; i < count; i++) {
        settings.setArrayIndex(i);
        const Location place = readLocation(settings, repos);
        if (place.repo) {
            places.append(place);
        }
        if (i == wanted) {
            current = int(places.size()) - 1;
        }
    }
    settings.endArray();
    const QDateTime when = settings.value("placesUsed"_L1).toDateTime();
    if (places.isEmpty() || !when.isValid() || when.msecsTo(QDateTime::currentDateTime()) >= unusedMs) {
        if (!mPlaces.isEmpty()) { // In the other window they were closed
            clear();
        }
        return;
    }
    used(when);
    const QSignalBlocker blocker(mList); // The view is where the user was, which can be somewhere else
    fill(settings.value("placesTitle"_L1).toString(), places);
    mList->setCurrentRow(current);
    settings.beginGroup("before"_L1);
    mBefore.location = readLocation(settings, repos);
    settings.endGroup();
    mBefore.follow = settings.value("followBefore"_L1).toBool();
}
