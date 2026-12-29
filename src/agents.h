#ifndef AGENTS_H
#define AGENTS_H

#include "viewer.h"
#include <QJsonObject>
#include <QLocalServer>
#include <QThreadPool>

class MainWindow;
class QLocalSocket;

// Takes the commands of agents, see agentclient.h, and has those that wait for something from the user
class Agents : public QObject
{
    Q_OBJECT

public:
    Agents(const QString &windowId, MainWindow *window);
    ~Agents() override;

    struct Waiting {
        QLocalSocket *socket;
        QString name; // Such as "Claude in vesc_tool"
        QString folder;
    };
    const QList<Waiting> &waiting() const { return mWaiting; }
    bool send(const Waiting &to, const QString &text); // False when it is not there any more

    bool allowed() const { return mAllowed; }
    void setAllowed(bool allowed);
    QString lastAction() const { return mLastAction; }

    // What an agent has to know about something that is open
    static QString describe(const Location &location);
    // For the clipboard, with how to connect to this window
    QString connectText() const;

signals:
    void changed(); // Who waits and what was done last
    void asked(const QString &name); // An agent that is not allowed yet

private:
    void newConnection();
    void handle(QLocalSocket *socket, const QJsonObject &request);
    void show(QLocalSocket *socket, const QString &name, const QJsonArray &places, bool onlyAdd);
    QString status() const;
    QString command(const QString &name) const; // The whole command line
    static void answer(QLocalSocket *socket, bool ok, const QString &text);

    QString mWindowId;
    MainWindow *mWindow;
    QLocalServer mServer;
    QThreadPool mPool;
    bool mAllowed = false;
    QList<Waiting> mWaiting;
    QString mLastAction;
};

#endif // AGENTS_H
