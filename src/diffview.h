#ifndef DIFFVIEW_H
#define DIFFVIEW_H

#include "diff.h"
#include <QPlainTextEdit>

// Shows a diff with line numbers and colors. The colors are painted for the lines that can be seen and are not a part of
// the document, which keeps long diffs small and fast.
class DiffView : public QPlainTextEdit
{
    Q_OBJECT

public:
    explicit DiffView(QWidget *parent = nullptr);

    void clearDiff(const QString &message);
    // For a new version of the diff that is shown. Only the lines that are different are replaced, and those that the
    // user sees stay where they are. Returns the first line that is different, or -1.
    int updateDiff(const Diff &diff);
    void setDiff(const Diff &diff); // For another one

    void showLine(int line); // With some lines before it
    int findFile(const QString &path) const; // The line with its header, or -1
    const QList<DiffLine> &lines() const { return mLines; } // Without their text

signals:
    void userMoved(); // The user scrolled or clicked

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    class Gutter;
    void paintGutter(QPaintEvent *event);
    void updateGutter();
    void updateFont();
    QColor lineColor(DiffLine::Kind kind) const;
    template <typename Function> void forVisibleLines(Function function);

    QList<DiffLine> mLines; // As many as there are lines in the document, or none
    QWidget *mGutter;
    int mNumberWidth = 0;
};

#endif // DIFFVIEW_H
