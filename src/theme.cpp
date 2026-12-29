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

#include "theme.h"
#include "config.h"
#include <QApplication>
#include <QFile>
#include <QFontDatabase>
#include <QPalette>
#include <QSettings>
#include <QStyleHints>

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
    } else {
        c.frame = {15, 14, 18};
        c.page = {25, 24, 28};
        c.card = {34, 33, 38};
        c.well = {18, 17, 21};
        c.raised = {45, 44, 50};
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
    }
    c.selection = {0, 107, 153};
    c.noteLine = {224, 160, 48};
    return c;
}

Colors current = makeColors(false);

} // namespace

const Colors &colors()
{
    return current;
}

bool isLightWanted()
{
    return QSettings(settingsFile(), QSettings::IniFormat).value("light"_L1, false).toBool();
}

void setLightWanted(bool light)
{
    QSettings(settingsFile(), QSettings::IniFormat).setValue("light"_L1, light);
}

void useOwnPlatformTheme()
{
#ifdef Q_OS_LINUX
    // The desktop shows its own dialogs for files then. Without the second one all of GTK is loaded too, for colors that are
    // not used here, which takes 20 MB and a fifth of the time to start.
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORMTHEME")) {
        qputenv("QT_QPA_PLATFORMTHEME", "xdgdesktopportal");
        QGuiApplication::setDesktopSettingsAware(false);
    }
#endif
}

// Outside of a namespace, as the macro needs that. The files are in a library, where they are not found by themselves.
static void addResources()
{
    Q_INIT_RESOURCE(repowatch);
    Q_INIT_RESOURCE(spelling);
}

void applyTheme(bool light)
{
    static bool hasFonts = false;
    if (!hasFonts) {
        hasFonts = true;
        addResources();
        for (const char *name : {"Roboto-Regular", "Roboto-Medium", "RobotoMono-VariableFont_wght"}) {
            QFontDatabase::addApplicationFont(u":/fonts/"_s + QLatin1StringView(name) + u".ttf"_s);
        }
        QApplication::setStyle(u"Fusion"_s);
        QApplication::setFont(QFont(u"Roboto"_s, 10));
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

    QFile file(u":/style.qss"_s);
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    QString style = QString::fromUtf8(file.readAll());
    // Longer names come before those that they start with
    const QList<QPair<QLatin1StringView, QColor>> names{
        {"@frame"_L1, c.frame}, {"@page"_L1, c.page}, {"@card"_L1, c.card}, {"@well"_L1, c.well}, {"@raised"_L1, c.raised},
        {"@lightest"_L1, c.lightest}, {"@title"_L1, c.title}, {"@text"_L1, c.text}, {"@muted"_L1, c.muted},
        {"@disabled"_L1, c.disabled}, {"@lineStrong"_L1, c.lineStrong}, {"@line"_L1, c.line}, {"@scroll"_L1, c.scroll},
        {"@accentFill"_L1, c.accentFill}, {"@accentText"_L1, c.accentText}, {"@accentDim"_L1, c.accentDim},
        {"@accent"_L1, c.accent}, {"@selection"_L1, c.selection}, {"@noteLine"_L1, c.noteLine}, {"@danger"_L1, c.removed}};
    for (const auto &name : names) {
        const QColor &color = name.second;
        style.replace(name.first, u"rgba(%1,%2,%3,%4)"_s.arg(color.red()).arg(color.green()).arg(color.blue()).arg(color.alpha()));
    }
    qApp->setStyleSheet(style);
}
