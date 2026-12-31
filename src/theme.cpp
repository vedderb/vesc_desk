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

#include "theme.h"
#include "tooltips.h"
#include "config.h"
#include "menus.h"
#include <QApplication>
#include <QFile>
#include <QFontDatabase>
#include <QPalette>
#include <QRegularExpression>
#include <QStyle>
#include <QStyleHints>
#include <QWidget>

using namespace Qt::StringLiterals;

namespace {

Colors makeColors(bool light)
{
    Colors c;
    c.dark = !light;
    if (light) {
        c.frame = {233, 233, 236};
        c.page = {250, 250, 251};
        c.card = {255, 255, 255};
        c.well = {255, 255, 255};
        c.raised = {239, 239, 242};
        c.menu = {246, 246, 248, 230};
        c.lightest = {226, 226, 231};
        c.title = {17, 17, 20};
        c.text = {51, 51, 58};
        c.muted = {107, 107, 116};
        c.disabled = {154, 154, 163};
        c.line = {216, 216, 219};
        c.lineStrong = {180, 180, 184};
        c.scroll = {190, 190, 196};
        c.accent = {232, 80, 26};
        c.accentFill = {194, 65, 12};
        c.accentText = {178, 58, 10};
        c.accentDim = {232, 80, 26, 36};
        c.info = {0, 105, 160};
        c.added = {10, 125, 55};
        c.removed = {185, 35, 35};
        c.addedLine = {226, 247, 232};
        c.removedLine = {255, 233, 231};
        c.addedMark = {168, 234, 186};
        c.removedMark = {255, 190, 184};
        c.changedLine = {13, 150, 65};
        c.hunkLine = {238, 238, 243};
        c.fileLine = {222, 222, 229};
        c.infoLine = {244, 244, 246};
        c.noteRow = {255, 232, 170};
        c.markedRow = {255, 247, 224};
        c.terminal = {QColor(30, 30, 35), {190, 35, 35}, {10, 125, 55}, {150, 100, 0}, {0, 90, 190}, {150, 40, 160}, {0, 120, 140},
                      {180, 180, 186}, {107, 107, 116}, {215, 50, 50}, {20, 150, 70}, {175, 120, 0}, {30, 115, 220}, {175, 65, 190},
                      {0, 145, 170}, {250, 250, 251}};
    } else {
        c.frame = {15, 14, 18};
        c.page = {25, 24, 28};
        c.card = {34, 33, 38};
        c.well = {18, 17, 21};
        c.raised = {45, 44, 50};
        c.menu = {40, 39, 45, 230};
        c.lightest = {58, 57, 64};
        c.title = {244, 244, 245};
        c.text = {200, 199, 205};
        c.muted = {140, 139, 147};
        c.disabled = {104, 103, 111};
        c.line = {46, 45, 49};
        c.lineStrong = {78, 77, 82};
        c.scroll = {66, 65, 72};
        c.accent = {240, 90, 34};
        c.accentFill = {210, 68, 15};
        c.accentText = {255, 138, 92};
        c.accentDim = {240, 90, 34, 38};
        c.info = {92, 200, 240};
        c.added = {91, 217, 138};
        c.removed = {255, 122, 122};
        c.addedLine = {17, 45, 30};
        c.removedLine = {56, 25, 28};
        c.addedMark = {24, 92, 53};
        c.removedMark = {118, 41, 46};
        c.changedLine = {13, 177, 75};
        c.hunkLine = {28, 27, 32};
        c.fileLine = {45, 44, 50};
        c.infoLine = {25, 24, 28};
        c.noteRow = {78, 58, 20};
        c.markedRow = {44, 36, 22};
        c.terminal = {QColor(70, 69, 77), {255, 110, 103}, {91, 217, 138}, {229, 181, 103}, {97, 160, 255}, {210, 140, 245},
                      {92, 200, 240}, {200, 199, 205}, {104, 103, 111}, {255, 145, 135}, {130, 235, 165}, {250, 210, 130},
                      {140, 185, 255}, {230, 170, 255}, {140, 225, 255}, {255, 255, 255}};
    }
    c.selection = {0, 107, 153};
    c.noteLine = {224, 160, 48};
    return c;
}

constexpr double textSize = 10;

Colors current = makeColors(false);
double currentZoom = 1;

} // namespace

const Colors &colors()
{
    return current;
}

bool isLightWanted()
{
    return settings().value("light"_L1, false).toBool();
}

void setLightWanted(bool light)
{
    settings().setValue("light"_L1, light);
}

double textZoom()
{
    return currentZoom;
}

double zoomWanted()
{
    return qBound(smallestZoom, settings().value("zoom"_L1, 1.0).toDouble(), largestZoom);
}

void setZoomWanted(double zoom)
{
    settings().setValue("zoom"_L1, zoom);
}

// Outside of a namespace, as the macro needs that. The files are in a library, where they are not found by themselves.
static void addResources()
{
    Q_INIT_RESOURCE(vesc_desk);
    Q_INIT_RESOURCE(spelling);
}

// Each window has the style sheet. When the program has it, Qt gives it to a widget again for each of its parents, which is ten
// times for most of them and made another text size slow.
class WindowStyle : public QObject
{
public:
    using QObject::QObject;

    void give(QWidget *window) { window->setStyleSheet(mStyle); }

    void set(const QString &style)
    {
        const QString before = mStyle;
        mStyle = style;
        for (QWidget *widget : QApplication::allWidgets()) {
            if (widget->styleSheet() == before && !before.isEmpty()) {
                widget->setStyleSheet(widget->parentWidget() ? QString() : style); // It can be in a window since then
            }
        }
    }

protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if ((event->type() == QEvent::Polish || event->type() == QEvent::Show) && object->isWidgetType()) {
            auto *widget = static_cast<QWidget *>(object);
            // Before it is shown, a part that is not in its window yet looks like a window too, but not like a menu or a dialog
            const bool isOther = widget->windowType() == Qt::Widget || widget->windowType() == Qt::Window;
            if (widget->isWindow() && !widget->parentWidget() && widget->styleSheet().isEmpty() && (event->type() == QEvent::Show || !isOther)) {
                give(widget);
            }
        }
        return false;
    }

private:
    QString mStyle;
};

static WindowStyle *windowStyle()
{
    static WindowStyle *style = nullptr;
    if (!style) {
        style = new WindowStyle(qApp);
        qApp->installEventFilter(style);
    }
    return style;
}

void styleWindow(QWidget *window)
{
    windowStyle()->give(window);
}

static void applyStyle()
{
    const Colors &c = current;
    QFile file(u":/style.qss"_s);
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    QString style = QString::fromUtf8(file.readAll());
    // Everything grows with the text, but lines stay thin
    static const QRegularExpression sizeOf(u"\\b(\\d+)(px|pt)\\b"_s);
    QString sized;
    qsizetype last = 0;
    for (const QRegularExpressionMatch &match : sizeOf.globalMatch(style)) {
        const int size = match.capturedView(1).toInt();
        const bool isText = match.capturedView(2) == "pt"_L1;
        sized += QStringView(style).sliced(last, match.capturedStart() - last);
        sized += isText ? QString::number(size * currentZoom) : QString::number(size > 2 ? qRound(size * currentZoom) : size);
        sized += match.capturedView(2);
        last = match.capturedEnd();
    }
    style = sized + QStringView(style).sliced(last);
    // Longer names come before those that they start with
    const QList<QPair<QLatin1StringView, QColor>> names{
        {"@frame"_L1, c.frame}, {"@page"_L1, c.page}, {"@card"_L1, c.card}, {"@well"_L1, c.well}, {"@raised"_L1, c.raised}, {"@menu"_L1, c.menu},
        {"@lightest"_L1, c.lightest}, {"@title"_L1, c.title}, {"@text"_L1, c.text}, {"@muted"_L1, c.muted},
        {"@disabled"_L1, c.disabled}, {"@lineStrong"_L1, c.lineStrong}, {"@line"_L1, c.line}, {"@scroll"_L1, c.scroll},
        {"@accentFill"_L1, c.accentFill}, {"@accentText"_L1, c.accentText}, {"@accentDim"_L1, c.accentDim},
        {"@accent"_L1, c.accent}, {"@selection"_L1, c.selection}, {"@noteLine"_L1, c.noteLine}, {"@danger"_L1, c.removed}};
    for (const auto &name : names) {
        const QColor &color = name.second;
        style.replace(name.first, u"rgba(%1,%2,%3,%4)"_s.arg(color.red()).arg(color.green()).arg(color.blue()).arg(color.alpha()));
    }
    windowStyle()->set(style);
}

void applyZoom(double zoom)
{
    currentZoom = zoom;
    QFont font(u"Roboto"_s);
    font.setPointSizeF(textSize * zoom);
    QApplication::setFont(font);
    applyStyle(); // Gives it to all widgets, and the size to those that have another font
}

void applyTheme(bool light, double zoom)
{
    static bool hasFonts = false;
    if (!hasFonts) {
        hasFonts = true;
        addResources();
        for (const char *name : {"Roboto-Regular", "Roboto-Medium", "RobotoMono-VariableFont_wght"}) {
            QFontDatabase::addApplicationFont(u":/fonts/"_s + QLatin1StringView(name) + u".ttf"_s);
        }
        QApplication::setStyle(u"Fusion"_s);
        // The first style sheet makes another style, and with a new style the lists, buttons and more get the fonts of the desktop.
        // So that has to be done before applyZoom() sets the font, which is then for all of them.
        qApp->setStyleSheet(u"* {}"_s);
        setUpMenus();
        setUpTooltips();
    }
    current = makeColors(light);
    QGuiApplication::styleHints()->setColorScheme(light ? Qt::ColorScheme::Light : Qt::ColorScheme::Dark); // The frame

    const Colors &c = current;
    QPalette palette;
    palette.setColor(QPalette::Window, c.page);
    palette.setColor(QPalette::WindowText, c.text);
    palette.setColor(QPalette::Base, c.well);
    palette.setColor(QPalette::AlternateBase, c.card);
    palette.setColor(QPalette::ToolTipBase, c.raised);
    palette.setColor(QPalette::ToolTipText, c.title);
    palette.setColor(QPalette::Text, c.text);
    palette.setColor(QPalette::PlaceholderText, c.muted);
    palette.setColor(QPalette::Button, c.raised);
    palette.setColor(QPalette::ButtonText, c.title);
    palette.setColor(QPalette::Highlight, c.selection);
    palette.setColor(QPalette::HighlightedText, Qt::white);
    palette.setColor(QPalette::Link, c.info);
    palette.setColor(QPalette::Accent, c.accent);
    for (QPalette::ColorRole role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) {
        palette.setColor(QPalette::Disabled, role, c.disabled);
    }
    QApplication::setPalette(palette);
    applyZoom(zoom);
}

void setStyleProperty(QWidget *widget, const char *name, bool value)
{
    if (widget->property(name).toBool() != value) {
        widget->setProperty(name, value);
        widget->style()->unpolish(widget);
        widget->style()->polish(widget);
    }
}
