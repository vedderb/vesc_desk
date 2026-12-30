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

#include "repobox.h"
#include "location.h"
#include "repomodel.h"

using namespace Qt::StringLiterals;

RepoBox::RepoBox(const RepoModel *model, bool withBranch, QWidget *parent) : QComboBox(parent), mModel(model), mWithBranch(withBranch)
{
    setIconSize(QSize(10, 10));
    setFocusPolicy(Qt::TabFocus); // Or the wheel and the arrows would choose another one
    setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    connect(this, &QComboBox::activated, this, [this](int index) {
        if (Repo *repo = mModel->repos().value(index)) {
            emit chosen(repo);
        }
    });
}

QString RepoBox::text(const Repo *repo) const
{
    return repo->name() + (mWithBranch && repo->hasState() ? u"  ·  "_s + repo->state().branch : QString());
}

void RepoBox::updateRepos(const Repo *current)
{
    const QSignalBlocker blocker(this);
    clear();
    for (const Repo *repo : mModel->repos()) {
        addItem(colorIcon(repo->color()), text(repo));
        setItemData(count() - 1, repo->path(), Qt::ToolTipRole);
    }
    setRepo(current);
}

void RepoBox::repoUpdated(const Repo *repo)
{
    const int index = int(mModel->repos().indexOf(repo));
    if (index >= 0 && index < count()) {
        setItemText(index, text(repo));
    }
}

void RepoBox::setRepo(const Repo *repo)
{
    const QSignalBlocker blocker(this);
    setCurrentIndex(int(mModel->repos().indexOf(repo)));
}
