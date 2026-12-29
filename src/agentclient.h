#ifndef AGENTCLIENT_H
#define AGENTCLIENT_H

#include <QString>
#include <QStringList>

// The part that is started from a shell. It sends the command to the window that is open and prints the answer.

// What the commands are, see main.cpp for the ones that open a window
bool isAgentCommand(const QString &name);
int runAgentCommand(const QStringList &arguments);
QString helpText(const QString &program);

// Asks the window that is open already to come forward. Returns false when there is none.
bool activateOther(const QString &window, const QStringList &folders);

// Shared with the window
QString windowIdFor(const QString &settingsFile); // Windows with other settings are other ones
QString socketPath(const QString &window);
QString programPath(); // For the commands that others are told to run
QString shellQuoted(const QString &text);

#endif // AGENTCLIENT_H
