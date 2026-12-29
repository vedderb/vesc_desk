#include "askdialog.h"
#include "diffview.h"
#include <QClipboard>
#include <QComboBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

AskDialog::AskDialog(Agents *agents, const Viewer *viewer, const QList<Location> &places, QWidget *parent)
    : QDialog(parent), mAgents(agents)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Ask an Agent"));
    mWish = new QPlainTextEdit;
    mWish->setPlaceholderText(tr("What do you want?"));
    mWish->setTabChangesFocus(true);
    mList = new QListWidget;
    mTo = new QComboBox;
    mTo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    mSend = new QPushButton(tr("Send"));
    auto *copy = new QPushButton(tr("Copy for an Agent"));
    copy->setToolTip(tr("Copies this with how to connect to this window, for any agent. This also turns on Agents."));

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(mWish, 2);
    layout->addWidget(new QLabel(tr("It is about:")));
    layout->addWidget(mList, 2);
    auto *bottom = new QHBoxLayout;
    bottom->addWidget(mTo, 1);
    bottom->addWidget(mSend);
    bottom->addSpacing(12);
    bottom->addWidget(copy);
    layout->addLayout(bottom);
    resize(640, 420);

    auto add = [this](const Location &location, const QString &note, bool checked) {
        QString name = location.path.isEmpty() ? tr("All changes") : location.path;
        if (location.firstLine > 0) {
            name += u":%1"_s.arg(location.firstLine)
                    + (location.lastLine > location.firstLine ? u"-%1"_s.arg(location.lastLine) : QString());
        }
        auto *item = new QListWidgetItem(colorIcon(location.repo->color()), name + u"  –  "_s + location.repo->name()
                                         + (note.isEmpty() ? QString() : u"  –  "_s + note), mList);
        item->setToolTip(location.repo->place());
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
        mLocations.append(location);
    };
    Location current = viewer->current();
    if (current.repo) {
        const auto selected = viewer->view()->selectedNumbers();
        const bool hasSelection = !current.path.isEmpty() && selected.first > 0;
        if (hasSelection) {
            Location lines = current;
            lines.firstLine = selected.first;
            lines.lastLine = selected.second;
            add(lines, tr("selected lines"), true);
        }
        current.firstLine = current.lastLine = 0;
        add(current, tr("shown now"), !hasSelection);
        const QList<Location> tabs = viewer->openTabs();
        for (Location tab : tabs) {
            tab.firstLine = tab.lastLine = 0;
            if (!tab.isSameFile(current)) {
                add(tab, tr("open in a tab"), false);
            }
        }
        if (!current.path.isEmpty()) {
            add({current.repo}, QString(), false);
        }
    }
    for (const Location &place : places) {
        if (place.repo) {
            add(place, tr("shown by an agent"), false);
        }
    }

    connect(mSend, &QPushButton::clicked, this, &AskDialog::send);
    connect(copy, &QPushButton::clicked, this, &AskDialog::copy);
    connect(agents, &Agents::changed, this, &AskDialog::updateWaiting);
    auto *enter = new QShortcut(Qt::CTRL | Qt::Key_Return, this);
    connect(enter, &QShortcut::activated, this, [this]() { mSend->isEnabled() ? send() : this->copy(); });
    updateWaiting();
    mWish->setFocus();
}

void AskDialog::updateWaiting()
{
    const QString before = mTo->currentText();
    mTo->clear();
    for (const Agents::Waiting &waiting : mAgents->waiting()) {
        mTo->addItem(waiting.name);
        mTo->setItemData(mTo->count() - 1, waiting.folder, Qt::ToolTipRole);
    }
    mTo->setCurrentIndex(std::max(0, mTo->findText(before)));
    const bool any = mTo->count() > 0;
    if (!any) {
        mTo->addItem(tr("No agent is waiting. Copy it instead."));
    }
    mTo->setEnabled(any);
    mSend->setEnabled(any);
    mSend->setDefault(any);
}

QString AskDialog::text() const
{
    QString text = mWish->toPlainText().trimmed();
    text += (text.isEmpty() ? u""_s : u"\n\n"_s);
    QString about;
    for (qsizetype i = 0; i < mLocations.size(); i++) {
        if (mList->item(int(i))->checkState() == Qt::Checked && mLocations[i].repo) {
            about += Agents::describe(mLocations[i]);
        }
    }
    if (!about.isEmpty()) {
        text += u"This is about what I have open in RepoWatch, a window that shows the changes in git repositories:\n"_s + about;
    }
    return text;
}

void AskDialog::send()
{
    const int index = mTo->currentIndex();
    if (index >= 0 && index < mAgents->waiting().size() && mAgents->send(mAgents->waiting()[index], text())) {
        accept();
    }
}

void AskDialog::copy()
{
    mAgents->setAllowed(true);
    QGuiApplication::clipboard()->setText(text() + u'\n' + mAgents->connectText());
    accept();
}
