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

#include "sharedtab.h"
#include "pagetab.h"
#include "remotelink.h"
#include "workspace.h"
#include <QApplication>
#include <QMouseEvent>

using namespace Qt::StringLiterals;

namespace {
constexpr int tellMs = 100; // While the user scrolls
}

SharedTab::SharedTab(Tab *tab, bool leads) : QObject(tab), mTab(tab), mKnown(tab->shared()), mLeads(leads)
{
    mTimer.setSingleShot(true);
    mTimer.setInterval(tellMs);
    connect(&mTimer, &QTimer::timeout, this, &SharedTab::tellNow);
    connect(tab, &Tab::stateChanged, this, [this]() {
        if (!mTimer.isActive()) {
            mTimer.start();
        }
    });
    if (auto *workspace = qobject_cast<Workspace *>(tab)) {
        connect(workspace, &Workspace::placesShown, this, [this]() { mLeads = true; }); // The user asked an agent for it here
    }
    qApp->installEventFilter(this);
}

bool SharedTab::eventFilter(QObject *object, QEvent *event)
{
    const bool isDrag = event->type() == QEvent::MouseMove && static_cast<QMouseEvent *>(event)->buttons();
    if (isDrag || event->type() == QEvent::MouseButtonPress || event->type() == QEvent::KeyPress || event->type() == QEvent::Wheel) {
        const auto *widget = qobject_cast<const QWidget *>(object);
        while (widget && widget != mTab->window()) { // Also from a menu or another window that belongs to it
            widget = widget->parentWidget();
        }
        if (widget && mTab->isVisible()) {
            mLeads = true;
            mSinceUse.start();
        }
    }
    return QObject::eventFilter(object, event);
}

bool SharedTab::isBeingUsed() const
{
    constexpr int soonMs = 500;
    return mTimer.isActive() && mSinceUse.isValid() && mSinceUse.elapsed() < soonMs;
}

bool SharedTab::isKnown(const Repo *repo) const
{
    return mTab->alwaysTold(mKnown).value("repositories"_L1).toStringList().contains(repo->path());
}

QVariantMap SharedTab::state()
{
    mKnown = mTab->shared();
    return mKnown;
}

void SharedTab::take(const QVariantMap &state)
{
    mTimer.stop();
    mLeads = false;
    mTab->setShared(state);
    mKnown = state;
}

void SharedTab::tellNow()
{
    mTimer.stop();
    const QVariantMap state = mTab->shared();
    if (state != mKnown && (mLeads || mTab->alwaysTold(state) != mTab->alwaysTold(mKnown))) {
        mLeads = true;
        mKnown = state;
        emit changed(state);
    }
}

// ---- What the other one has ----

QByteArray SharedPeer::pack(const QString &tab, const QVariantMap &state)
{
    mOnTheWay.insert(++mSent, state);
    return packMessage(tab, mSent, mTaken, qCompress(packMessage(state), 1));
}

bool SharedPeer::read(const QByteArray &bytes, QString &tab, quint32 &number, quint32 &taken, QVariantMap &state)
{
    QByteArray packed;
    return readMessage(bytes, tab, number, taken, packed) && readMessage(qUncompress(packed), state);
}

void SharedPeer::wasTaken(quint32 number)
{
    if (mOnTheWay.contains(number)) {
        mAgreed = mOnTheWay.value(number);
        mOnTheWay.removeIf([number](const auto &one) { return one.key() <= number; });
    }
}

void SharedPeer::startAgain()
{
    mSent = mTaken = 0;
    mUnsure += mOnTheWay.values();
    mOnTheWay.clear();
}

QVariantMap SharedPeer::merge(quint32 number, const QVariantMap &theirs, const QVariantMap &mine)
{
    // What belongs together, and in a list how to find one of it again
    struct Part { QStringList groups; QString key; };
    static const QList<Part> parts{{{u"repositories"_s}, u"path"_s}, {{u"comments"_s}, u"text"_s}, {{u"wish"_s}, {}},
                                   {{u"page"_s}, {}}, {{u"chats"_s}, u"id"_s}, {{u"agents"_s, u"pictures"_s}, {}},
                                   {{u"before"_s, u"place"_s, u"places"_s, u"placesTitle"_s, u"placesUsed"_s, u"followBefore"_s}, {}}};
    const QVariantMap before = mAgreed;
    mAgreed = theirs;
    const QList<QVariantMap> unsure = mUnsure;
    mUnsure = {};
    mTaken = number;
    QVariantMap merged = theirs;
    for (const Part &part : parts) {
        const auto in = [&](const QVariantMap &state) {
            QVariantMap found = state;
            found.removeIf([&](const auto &one) { return !part.groups.contains(one.key().section(u'/', 0, 0)); });
            return found;
        };
        const QVariantMap here = in(mine), there = in(theirs);
        const bool isPage = part.groups.contains(u"page"_s);
        const auto sent = std::find_if(unsure.cbegin(), unsure.cend(), [&](const QVariantMap &state) {
            return isPage ? state["page/text"_L1] == theirs["page/text"_L1] && state["page/disk"_L1] == theirs["page/disk"_L1] : in(state) == there;
        });
        const QVariantMap old = in(sent == unsure.cend() ? before : *sent);
        if (here == old || here == there) {
            continue;
        } else if (there == old) {
            merged.removeIf([&](const auto &one) { return there.contains(one.key()); });
            merged.insert(here);
        } else if (isPage) {
            merged.removeIf([&](const auto &one) { return there.contains(one.key()); });
            merged.insert(PageTab::merged(old, there, here));
        } else if (!part.key.isEmpty()) { // Both changed it, so what is new here comes after the others
            const QString size = part.groups[0] + "/size"_L1;
            const auto keyOf = [&](int i) { return u"%1/%2/"_s.arg(part.groups[0]).arg(i); };
            const auto has = [&](const QVariantMap &state, const QVariant &wanted) {
                for (int i = 1; i <= state.value(size).toInt(); i++) {
                    if (state.value(keyOf(i) + part.key) == wanted) {
                        return true;
                    }
                }
                return false;
            };
            int count = there.value(size).toInt();
            for (int i = 1; i <= here.value(size).toInt(); i++) {
                const QVariant value = here.value(keyOf(i) + part.key);
                if (has(old, value) || has(there, value)) {
                    continue;
                }
                count++;
                for (auto it = here.cbegin(); it != here.cend(); ++it) {
                    if (it.key().startsWith(keyOf(i))) {
                        merged.insert(keyOf(count) + it.key().sliced(keyOf(i).size()), it.value());
                    }
                }
            }
            merged.insert(size, QString::number(count));
        }
    }
    // Each chat has its own draft
    const QString drafts = u"drafts/"_s;
    for (const QVariantMap *state : {&before, &mine}) {
        for (auto it = state->lowerBound(drafts); it != state->cend() && it.key().startsWith(drafts); ++it) {
            const QVariant old = before.value(it.key()), here = mine.value(it.key()), there = theirs.value(it.key());
            const bool isFromHere = std::any_of(unsure.cbegin(), unsure.cend(), [&](const QVariantMap &sent) { return sent.value(it.key()) == there; });
            if ((there == old || isFromHere) && here != there) {
                if (here.isValid()) {
                    merged.insert(it.key(), here);
                } else {
                    merged.remove(it.key());
                }
            }
        }
    }
    return merged;
}
