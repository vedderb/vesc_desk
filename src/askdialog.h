#ifndef ASKDIALOG_H
#define ASKDIALOG_H

#include "agents.h"
#include <QDialog>

class QComboBox;
class QListWidget;
class QPlainTextEdit;
class QPushButton;

// The user writes what they want and chooses what it is about. It goes to an agent that waits or to the clipboard.
class AskDialog : public QDialog
{
    Q_OBJECT

public:
    AskDialog(Agents *agents, const Viewer *viewer, const QList<Location> &places, QWidget *parent = nullptr);

    QString text() const; // The request without how to connect

private:
    void updateWaiting();
    void send();
    void copy();

    Agents *mAgents;
    QPlainTextEdit *mWish;
    QListWidget *mList;
    QList<Location> mLocations; // As in the list
    QComboBox *mTo;
    QPushButton *mSend;
};

#endif // ASKDIALOG_H
