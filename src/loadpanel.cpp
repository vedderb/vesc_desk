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

#include "loadpanel.h"
#include "dialogs.h"
#include "theme.h"
#include <QButtonGroup>
#include <QGridLayout>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QToolButton>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace {

constexpr int wide = 380;
constexpr int much = 90; // Percent, as in ComputerLoad::icon()

int zoomed(double size)
{
    return qRound(size * textZoom());
}

QString sizeText(qint64 bytes)
{
    return QLocale().formattedDataSize(bytes, 1);
}

QLabel *makeLabel(const char *name = "")
{
    auto *label = new QLabel;
    label->setTextFormat(Qt::PlainText);
    label->setObjectName(QLatin1StringView(name));
    return label;
}

} // namespace

// ---- What is drawn ----

LoadGraph::LoadGraph(int LoadSample::*value) : mValue(value)
{
}

void LoadGraph::setSamples(const QList<LoadSample> &samples)
{
    mSamples = samples;
    update();
}

QSize LoadGraph::sizeHint() const
{
    return {zoomed(wide), zoomed(56)};
}

void LoadGraph::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF area = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    painter.setPen(colors().line);
    painter.setBrush(colors().well);
    painter.drawRoundedRect(area, 4, 4);
    painter.drawLine(QPointF(area.left(), area.center().y()), QPointF(area.right(), area.center().y())); // Half of it
    if (mSamples.isEmpty()) {
        return;
    }
    const auto place = [&](const LoadSample &sample) {
        const double part = double(mSamples.last().time - sample.time) / loadHistoryMs;
        return QPointF(area.right() - part * area.width(), area.bottom() - 1 - (area.height() - 2) * qBound(0, sample.*mValue, 100) / 100.0);
    };
    QPainterPath line(place(mSamples.first()));
    for (const LoadSample &sample : std::as_const(mSamples)) {
        line.lineTo(place(sample));
    }
    QPainterPath below = line;
    below.lineTo(area.right(), area.bottom());
    below.lineTo(place(mSamples.first()).x(), area.bottom());
    QPainterPath inside;
    inside.addRoundedRect(area, 4, 4);
    painter.setClipPath(inside);
    const QColor color = mSamples.last().*mValue >= much ? colors().noteLine : colors().accent;
    QColor fill = color;
    fill.setAlphaF(0.2f);
    painter.fillPath(below, fill);
    painter.strokePath(line, QPen(color, 1.5));
}

void CoreBars::setCores(const QList<qint32> &cores)
{
    mCores = cores;
    update();
}

QSize CoreBars::sizeHint() const
{
    return {zoomed(wide), zoomed(26)};
}

void CoreBars::paintEvent(QPaintEvent *)
{
    if (mCores.isEmpty()) {
        return;
    }
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const double step = double(width()) / double(mCores.size()), gap = qMin(3.0, step / 4);
    for (qsizetype i = 0; i < mCores.size(); i++) {
        const QRectF bar(double(i) * step + gap / 2, 0, step - gap, height());
        painter.fillRect(bar, colors().well);
        painter.fillRect(bar.adjusted(0, bar.height() * (1 - qBound(0, mCores[i], 100) / 100.0), 0, 0), mCores[i] >= much ? colors().noteLine : colors().accent);
    }
}

// ---- The panel ----

LoadPanel::LoadPanel(const QString &computer, QWidget *parent) : PopupFrame(parent)
{
    setObjectName(u"loadPanel"_s);
    setAttribute(Qt::WA_NoMouseReplay); // A click on the button closes it, and does not open it again
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(zoomed(12), zoomed(10), zoomed(12), zoomed(12));
    column->setSpacing(zoomed(5));
    column->setSizeConstraint(QLayout::SetFixedSize);
    mProcessor = makeLabel();
    mProcessorGraph = new LoadGraph(&LoadSample::processor);
    mProcessorGraph->setToolTip(tr("All cores together, in the last %1 minutes").arg(loadHistoryMs / 60000));
    mCores = new CoreBars;
    mCores->setToolTip(tr("Each core"));
    mMemory = makeLabel();
    mMemoryGraph = new LoadGraph(&LoadSample::memory);
    mMemoryGraph->setToolTip(tr("In the last %1 minutes. What is only kept to be faster does not count.").arg(loadHistoryMs / 60000));
    mSwap = makeLabel("hint");
    mSwap->setToolTip(tr("Memory that was moved to the disk to make room"));
    mDisks = makeLabel();
    mDisks->setToolTip(tr("Free space on each disk of that computer, but not on those in the network"));
    mHint = makeLabel("hint");
    mHint->setWordWrap(true);
    mHint->setText(tr("Asks for more…"));
    auto *title = makeLabel("menuGroup");
    title->setText(computer);
    for (QWidget *widget : std::initializer_list<QWidget *>{title, mProcessor, mProcessorGraph, mCores, mMemory, mMemoryGraph, mSwap, mDisks, mHint}) {
        column->addWidget(widget);
    }
    mCores->hide();
    mSwap->hide();
    mDisks->hide();

    mTable = new QWidget;
    mTable->hide();
    auto *grid = new QGridLayout(mTable);
    grid->setContentsMargins(0, zoomed(4), 0, 0);
    grid->setHorizontalSpacing(zoomed(14));
    grid->setVerticalSpacing(zoomed(2));
    grid->setColumnStretch(0, 1);
    auto *name = makeLabel("hint");
    name->setText(tr("Programs"));
    grid->addWidget(name, 0, 0);
    mByProcessor = new QToolButton;
    mByProcessor->setText(tr("Processor"));
    mByProcessor->setToolTip(tr("Those first that keep the processor the most busy. 100 % is all cores together."));
    mByMemory = new QToolButton;
    mByMemory->setText(tr("Memory"));
    mByMemory->setToolTip(tr("Those first that have the most memory. What several of them share is counted for each one."));
    auto *order = new QButtonGroup(this);
    int at = 1;
    for (QToolButton *button : {mByProcessor, mByMemory}) {
        button->setObjectName(u"loadOrder"_s);
        button->setCheckable(true);
        order->addButton(button);
        grid->addWidget(button, 0, at++, Qt::AlignRight);
    }
    mByProcessor->setChecked(true);
    connect(order, &QButtonGroup::buttonClicked, this, &LoadPanel::showPrograms);
    for (int row = 0; row < rows; row++) {
        QList<QLabel *> labels{makeLabel(), makeLabel(), makeLabel()};
        for (int i = 0; i < labels.size(); i++) {
            grid->addWidget(labels[i], row + 1, i, i == 0 ? Qt::Alignment() : Qt::AlignRight);
        }
        mRows.append(labels);
    }
    column->addWidget(mTable);
}

void LoadPanel::setLoad(const ComputerLoad &load, const QList<LoadSample> &samples)
{
    mProcessor->setText(tr("Processor: %1 %").arg(load.processor));
    mMemory->setText(tr("Memory: %1 of %2").arg(sizeText(load.memory), sizeText(load.allMemory)));
    mProcessorGraph->setSamples(samples);
    mMemoryGraph->setSamples(samples);
}

void LoadPanel::setDetails(const LoadDetails &details)
{
    mDetails = details;
    mCores->setCores(details.cores);
    mCores->setVisible(!details.cores.isEmpty());
    mSwap->setText(tr("Swap: %1 of %2").arg(sizeText(details.swap), sizeText(details.allSwap)));
    mSwap->setVisible(details.allSwap > 0);
    QStringList disks;
    for (const LoadDetails::Disk &disk : details.disks) {
        disks.append(tr("Free on %1: %2 of %3").arg(visibleText(disk.place), sizeText(disk.free), sizeText(disk.size)));
    }
    mDisks->setText(disks.join(u'\n'));
    mDisks->setVisible(!disks.isEmpty());
    mHint->hide();
    mTable->show();
    showPrograms();
}

void LoadPanel::showNoDetails()
{
    mHint->setText(tr("VESC Desk on that computer is older and does not tell more. Update it to see its cores and programs."));
}

void LoadPanel::showPrograms()
{
    using Program = LoadDetails::Program;
    QList<Program> programs = mDetails.programs;
    const bool byMemory = mByMemory->isChecked();
    std::stable_sort(programs.begin(), programs.end(), [byMemory](const Program &a, const Program &b) {
        return byMemory || a.processor == b.processor ? a.memory > b.memory : a.processor > b.processor;
    });
    for (qsizetype i = 0; i < mRows.size(); i++) {
        const Program program = programs.value(i);
        const bool isThere = i < programs.size();
        mRows[i][0]->setText(visibleText(program.name) + (program.count > 1 ? u" × %1"_s.arg(program.count) : QString()));
        mRows[i][1]->setText(isThere ? tr("%1 %").arg(QLocale().toString(program.processor, 'f', 1)) : QString());
        mRows[i][2]->setText(isThere ? sizeText(program.memory) : QString());
    }
}
