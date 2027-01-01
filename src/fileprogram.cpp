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

#include "fileprogram.h"
#include "diff.h"
#include "highlight.h"
#include "reposet.h"
#include <QFile>
#include <QHash>
#include <QMimeDatabase>
#include <QStandardPaths>

using namespace Qt::StringLiterals;

#ifdef Q_OS_LINUX
namespace {

// The files that say which program is for what, and the programs, are described at specifications.freedesktop.org
using Group = QHash<QString, QString>;

Group readGroup(const QString &path, const QString &name)
{
    Group group;
    QFile file(path);
    bool isIn = false;
    if (!path.isEmpty() && file.open(QIODevice::ReadOnly)) {
        while (!file.atEnd()) {
            const QString line = QString::fromUtf8(file.readLine()).trimmed();
            const qsizetype equals = line.indexOf(u'=');
            if (line.startsWith(u'[')) {
                isIn = line == u'[' + name + u']';
            } else if (isIn && equals > 0 && !line.startsWith(u'#')) {
                group.insert(line.left(equals).trimmed(), line.mid(equals + 1).trimmed());
            }
        }
    }
    return group;
}

QString desktopFile(const QString &id)
{
    const QString path = QStandardPaths::locate(QStandardPaths::ApplicationsLocation, id);
    return !path.isEmpty() || !id.contains(u'-') ? path // It can also be in a folder, which is a part of its name then
           : QStandardPaths::locate(QStandardPaths::ApplicationsLocation, QString(id).replace(id.indexOf(u'-'), 1, u'/'));
}

// What the user chose is first, then what the desktop has chosen, and then any that can open it
Group findProgram(const QString &type)
{
    QStringList files;
    const QStringList desktops = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toLower().split(u':', Qt::SkipEmptyParts);
    QStringList folders = QStandardPaths::standardLocations(QStandardPaths::GenericConfigLocation);
    folders += QStandardPaths::standardLocations(QStandardPaths::ApplicationsLocation);
    for (const QString &folder : std::as_const(folders)) {
        for (const QString &desktop : desktops) {
            files.append(folder + u'/' + desktop + u"-mimeapps.list"_s);
        }
        files.append(folder + u"/mimeapps.list"_s);
    }
    QStringList programs, added;
    for (const QString &file : std::as_const(files)) {
        programs += readGroup(file, u"Default Applications"_s).value(type).split(u';', Qt::SkipEmptyParts);
        added += readGroup(file, u"Added Associations"_s).value(type).split(u';', Qt::SkipEmptyParts);
    }
    programs += added;
    for (const QString &folder : std::as_const(folders)) {
        programs += readGroup(folder + u"/mimeinfo.cache"_s, u"MIME Cache"_s).value(type).split(u';', Qt::SkipEmptyParts);
    }
    for (const QString &program : std::as_const(programs)) {
        const Group entry = readGroup(desktopFile(program), u"Desktop Entry"_s);
        if (!entry.isEmpty()) {
            return entry;
        }
    }
    return {};
}

// Opening one starts it
bool isProgram(const QMimeType &type, const QString &ending)
{
    static const QStringList programs{u"application/x-executable"_s, u"application/x-sharedlib"_s, u"application/x-ms-dos-executable"_s,
        u"application/x-msdownload"_s, u"application/vnd.microsoft.portable-executable"_s, u"application/x-msi"_s, u"application/x-ms-shortcut"_s,
        u"application/x-bat"_s, u"application/java-archive"_s, u"application/x-java-archive"_s, u"application/vnd.appimage"_s,
        u"application/x-iso9660-appimage"_s, u"application/x-desktop"_s, u"application/x-shellscript"_s,
        u"text/vbscript"_s, u"text/x-ms-regedit"_s, u"application/hta"_s};
    static const QStringList endings{u"vbs"_s, u"vbe"_s, u"wsf"_s, u"wsh"_s, u"reg"_s, u"msp"_s, u"hta"_s, u"scr"_s, u"cpl"_s, u"jnlp"_s}; // Some have no type of their own
    return endings.contains(ending) || std::any_of(programs.cbegin(), programs.cend(), [&](const QString &one) { return type.inherits(one); });
}

FileProgram findFor(const QString &file)
{
    const QMimeType type = QMimeDatabase().mimeTypeForFile(file, QMimeDatabase::MatchExtension);
    const QString ending = file.section(u'.', -1).toLower();
    if (type.name() == "text/plain"_L1 || isProgram(type, ending)) {
        return {};
    }
    // Types that are not described can still have a program
    const Group entry = findProgram(type.isDefault() ? u"application/x-extension-"_s + ending : type.name());
    const bool isEditor = entry.value(u"MimeType"_s).split(u';').contains("text/plain"_L1);
    if (entry.isEmpty() || isEditor) {
        return {};
    }
    // The icon of the type when it has one of its own, or else that of the program
    for (const QString &name : {type.iconName(), type.genericIconName()}) {
        if (!name.isEmpty() && !name.endsWith("-x-generic"_L1) && QIcon::hasThemeIcon(name)) {
            return {entry.value(u"Name"_s), QIcon::fromTheme(name)};
        }
    }
    const QString icon = entry.value(u"Icon"_s);
    return {entry.value(u"Name"_s), icon.startsWith(u'/') ? QIcon(icon) : QIcon::fromTheme(icon)};
}

} // namespace
#else
static FileProgram findFor(const QString &)
{
    return {}; // Only the right-click menu opens them there
}
#endif

QString programEnding(const QString &file)
{
    static QHash<QString, bool> shown; // Here, for each ending, as there can be thousands of files
    const QString name = file.section(u'/', -1);
    const qsizetype dot = name.lastIndexOf(u'.');
    if (dot <= 0) {
        return QString();
    }
    const QString ending = name.mid(dot).toLower();
    auto found = shown.constFind(ending);
    if (found == shown.cend()) {
        // A PDF keeps the button for its own program, which can also print it
        found = shown.insert(ending, languageOf(file) != Language::None || (isPicture(file) && !isPdf(file)) || isMarkdown(file));
    }
    return *found ? QString() : ending;
}

const FileProgram &programFor(const QString &file)
{
    static const FileProgram none;
    static QHash<QString, FileProgram> known;
    const QString ending = programEnding(file);
    if (ending.isEmpty()) {
        return none;
    }
    auto found = known.constFind(ending);
    if (found == known.cend()) {
        found = known.insert(ending, findFor(u'a' + ending));
    }
    return found->icon.isNull() || found->name.isEmpty() ? none : *found;
}
