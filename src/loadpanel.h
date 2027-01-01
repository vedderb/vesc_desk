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

#ifndef LOADPANEL_H
#define LOADPANEL_H

#include "computerload.h"
#include "menus.h"
#include <QElapsedTimer>

class QGridLayout;
class QLabel;
class QToolButton;

struct LoadSample {
    qint64 time = 0; // In ms
    int processor = 0; // Both in percent
    int memory = 0;
};
constexpr int loadHistoryMs = 3 * 60 * 1000;

// How one of the two was until now
class LoadGraph : public QWidget
{
public:
    explicit LoadGraph(int LoadSample::*value);
    void setSamples(const QList<LoadSample> &samples);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    int LoadSample::*mValue;
    QList<LoadSample> mSamples;
};

// A bar for each core
class CoreBars : public QWidget
{
public:
    void setCores(const QList<qint32> &cores);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QList<qint32> mCores;
};

// How busy another computer is, below the button with the two bars. It shows what it is given while it is open.
class LoadPanel : public PopupFrame
{
    Q_OBJECT

public:
    LoadPanel(const QString &computer, QWidget *parent);

    void setLoad(const ComputerLoad &load, const QList<LoadSample> &samples);
    void setDetails(const LoadDetails &details);
    void showNoDetails(); // The VESC Desk there does not know them

private:
    static constexpr int rows = 8;
    void showPrograms();

    QLabel *mProcessor, *mMemory, *mSwap, *mDisks, *mHint;
    LoadGraph *mProcessorGraph, *mMemoryGraph;
    CoreBars *mCores;
    QWidget *mTable;
    QToolButton *mByProcessor, *mByMemory; // Which programs are first
    QList<QList<QLabel *>> mRows; // The name and the two numbers
    LoadDetails mDetails;
};

#endif // LOADPANEL_H
