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

#ifndef PAGEVIEW_H
#define PAGEVIEW_H

#include "../markdown/markdown.h"
#include "reposource.h"
#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QTextBrowser>
#include <QThreadPool>
#include <functional>

// The page with what function gives for each of its pictures
QString withPictures(const MarkdownPage &page, const std::function<QString(int index)> &function);
MarkdownLook pageLook(); // The colors and the size of the text

// Shows Markdown as a page to read. It knows which line of the text is where, so that it can be next to an editor.
class PageView : public QTextBrowser
{
    Q_OBJECT

public:
    explicit PageView(QWidget *parent = nullptr);
    ~PageView() override;

    void setSource(const std::shared_ptr<RepoSource> &source) { mSource = source; } // Where the files are
    void askAgain() { mAsked.clear(); } // Whether pictures from another computer were changed there

    void setPage(const QString &text, const QString &folder); // Links and pictures are relative to the folder
    const QString &folder() const { return mFolder; }
    const QList<MarkdownPage::Heading> &headings() const { return mPage.headings; }

    double topLine() const;
    void showLine(double line);
    // The place of a line in the page, from its top, also for a part of a line. The scroll bar has the same pixels.
    double yAt(double line) const;
    double lineAt(double y) const;
    std::pair<double, double> rangeOf(int first, int last) const; // Of the paragraphs that have these lines
    bool showAnchor(const QString &name);
    int lineOf(const QString &anchor) const; // 0 when there is none
    void setChanges(const QList<int> &lines); // Points out the paragraphs that have them
    std::pair<int, int> selectedLines() const; // Those that the paragraphs begin with, and 0 without a selection

signals:
    void linkClicked(const QUrl &url, bool newTab);
    void pictureCame(); // From another computer, and the page has to be set again to show it

protected:
    void changeEvent(QEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    bool event(QEvent *event) override;
    QVariant loadResource(int type, const QUrl &url) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    // The files are only read again when they were changed
    struct Picture {
        QDateTime time;
        QImage image;
        QByteArray svg;
        QSize size;
    };
    struct Place {
        int line;
        int position;
    };

    int pictureIndex(const QUrl &url) const; // -1 when it is not one of this page
    static Picture read(const QString &name, const FileNow &file);
    const Picture &picture(const QString &address);
    void askFor(const QString &path);
    int pageRoom() const;
    void shareRoom();
    QSize sizeOf(int index); // As it is shown
    QImage drawn(int index);
    void placeText(); // In the middle when there is a lot of room
    void placePictures();
    double yOf(int position) const;
    int placeOf(double line) const; // The last one that starts there or before, or -1

    MarkdownPage mPage;
    QString mFolder;
    QList<Place> mPlaces;
    int mLineCount = 0;
    QHash<QString, int> mAnchors;
    QList<int> mPicturePositions;
    QHash<int, int> mPictureRoom; // The largest width of those in tables that would be too wide
    QHash<QString, Picture> mPictures;
    std::shared_ptr<RepoSource> mSource = RepoSource::local();
    QSet<QString> mAsked; // The pictures
    QThreadPool mPool; // To wait for them
    CancelFlag mClosed = std::make_shared<std::atomic_bool>(false);
};

#endif // PAGEVIEW_H
