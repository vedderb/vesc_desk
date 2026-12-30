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

#ifndef OFFERDIALOG_H
#define OFFERDIALOG_H

#include <QDialog>

class QLineEdit;
class QListWidget;
class QPushButton;

// Repositories that can be added, where the user chooses some
class OfferDialog : public QDialog
{
    Q_OBJECT

public:
    struct Offer {
        QString path;
        QString note; // Such as the branch
        qint64 changed = 0; // When its last commit was made, as in FileChange
    };
    OfferDialog(const QString &text, const QList<Offer> &offers, QWidget *parent);

signals:
    void chosen(const QStringList &paths);

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    void filter();
    void setLatestFirst(bool latestFirst);
    QStringList checked() const; // Also those that the filter hides

    QLineEdit *mFilter;
    QListWidget *mList;
    QPushButton *mAdd;
};

#endif // OFFERDIALOG_H
