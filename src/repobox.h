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

#ifndef REPOBOX_H
#define REPOBOX_H

#include <QComboBox>

class Repo;
class RepoModel;

// To choose one of the repositories, above the lists that are for one at a time
class RepoBox : public QComboBox
{
    Q_OBJECT

public:
    RepoBox(const RepoModel *model, bool withBranch, QWidget *parent = nullptr);

    void updateRepos(const Repo *current); // They were added, removed or moved
    void repoUpdated(const Repo *repo);
    void setRepo(const Repo *repo);

signals:
    void chosen(Repo *repo); // By the user

private:
    QString text(const Repo *repo) const;

    const RepoModel *mModel;
    bool mWithBranch;
};

#endif // REPOBOX_H
