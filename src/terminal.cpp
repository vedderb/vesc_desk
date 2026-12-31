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

#include "terminal.h"
#include "dialogs.h"
#include "agentclient.h"
#include "boxdrawing.h"
#include "menus.h"
#include "theme.h"
#include <QDataStream>
#include <QApplication>
#include <QClipboard>
#include <QGlyphRun>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <cmath>

using namespace Qt::StringLiterals;

namespace {

constexpr int maxHistory = 10000;
constexpr int margin = 3;
constexpr int frameMs = 8; // What is written meanwhile is drawn at once
constexpr int longestWaitMs = 150; // For the rest of a picture
constexpr int mostCells = 1000; // In each direction
constexpr int resizeMs = 40; // Programs draw everything again for each new size
constexpr char32_t firstCluster = 0x110000;
constexpr quint32 savedVersion = 1;
constexpr quint32 indexed = 1u << 24, direct = 2u << 24;

VTermModifier toModifier(Qt::KeyboardModifiers modifiers)
{
    return VTermModifier((modifiers & Qt::ShiftModifier ? VTERM_MOD_SHIFT : 0) | (modifiers & Qt::AltModifier ? VTERM_MOD_ALT : 0)
                         | (modifiers & Qt::ControlModifier ? VTERM_MOD_CTRL : 0));
}

VTermKey toKey(int key)
{
    switch (key) {
    case Qt::Key_Up: return VTERM_KEY_UP;
    case Qt::Key_Down: return VTERM_KEY_DOWN;
    case Qt::Key_Left: return VTERM_KEY_LEFT;
    case Qt::Key_Right: return VTERM_KEY_RIGHT;
    case Qt::Key_Insert: return VTERM_KEY_INS;
    case Qt::Key_Delete: return VTERM_KEY_DEL;
    case Qt::Key_Home: return VTERM_KEY_HOME;
    case Qt::Key_End: return VTERM_KEY_END;
    case Qt::Key_PageUp: return VTERM_KEY_PAGEUP;
    case Qt::Key_PageDown: return VTERM_KEY_PAGEDOWN;
    default: return key >= Qt::Key_F1 && key <= Qt::Key_F12 ? VTermKey(VTERM_KEY_FUNCTION(key - Qt::Key_F1 + 1)) : VTERM_KEY_NONE;
    }
}

// What Ctrl makes of keys, for those keyboards where the text of the key is something else
int controlCode(int key)
{
    if (key >= Qt::Key_A && key <= Qt::Key_Z) {
        return key - Qt::Key_A + 1;
    }
    switch (key) {
    case Qt::Key_Space: case Qt::Key_At: case Qt::Key_2: return 0;
    case Qt::Key_BracketLeft: case Qt::Key_3: return 0x1b;
    case Qt::Key_Backslash: case Qt::Key_4: return 0x1c;
    case Qt::Key_BracketRight: case Qt::Key_5: return 0x1d;
    case Qt::Key_AsciiCircum: case Qt::Key_6: return 0x1e;
    case Qt::Key_Underscore: case Qt::Key_Slash: case Qt::Key_7: return 0x1f;
    default: return -1;
    }
}

quint32 fromTermColor(const VTermColor &color)
{
    if (VTERM_COLOR_IS_DEFAULT_FG(&color) || VTERM_COLOR_IS_DEFAULT_BG(&color)) {
        return 0;
    }
    return VTERM_COLOR_IS_INDEXED(&color) ? indexed | color.indexed.idx
                                          : direct | quint32(color.rgb.red) << 16 | quint32(color.rgb.green) << 8 | color.rgb.blue;
}

QColor mixed(const QColor &a, const QColor &b, double part)
{
    auto mix = [part](int a, int b) { return qRound(a + (b - a) * part); };
    return {mix(a.red(), b.red()), mix(a.green(), b.green()), mix(a.blue(), b.blue())};
}

void removeEmptyEnd(auto &cells)
{
    while (!cells.isEmpty() && cells.last() == typename std::decay_t<decltype(cells)>::value_type()) {
        cells.removeLast();
    }
}

} // namespace

const VTermScreenCallbacks &Terminal::callbacks()
{
    static const VTermScreenCallbacks list = []() {
        VTermScreenCallbacks list = {};
        list.damage = [](VTermRect rect, void *user) {
            auto *self = static_cast<Terminal *>(user);
            self->mDirtyFrom = std::min(self->mDirtyFrom, rect.start_row);
            self->mDirtyTo = std::max(self->mDirtyTo, rect.end_row);
            return 1;
        };
        list.movecursor = [](VTermPos pos, VTermPos, int, void *user) {
            static_cast<Terminal *>(user)->mCursor = pos;
            return 1;
        };
        list.settermprop = [](VTermProp property, VTermValue *value, void *user) {
            static_cast<Terminal *>(user)->propertyChanged(property, *value);
            return 1;
        };
        list.bell = [](void *user) {
            emit static_cast<Terminal *>(user)->bell();
            return 1;
        };
        list.sb_pushline = [](int count, const VTermScreenCell *cells, void *user) {
            static_cast<Terminal *>(user)->pushLine(cells, count);
            return 1;
        };
        list.sb_popline = [](int count, VTermScreenCell *cells, void *user) {
            return int(static_cast<Terminal *>(user)->popLine(cells, count));
        };
        list.sb_clear = [](void *user) {
            static_cast<Terminal *>(user)->clearHistory();
            return 1;
        };
        return list;
    }();
    return list;
}

Terminal::Terminal(QWidget *parent) : QAbstractScrollArea(parent)
{
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn); // Or programs would get another size when it comes and goes
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled);
    setAcceptDrops(true);
    viewport()->setCursor(Qt::IBeamCursor);
    viewport()->setMouseTracking(true);
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    makeTerm();

    mFrameTimer.setSingleShot(true);
    connect(&mFrameTimer, &QTimer::timeout, this, &Terminal::updateScreen);
    mSizeTimer.setSingleShot(true);
    mSizeTimer.setInterval(resizeMs);
    connect(&mSizeTimer, &QTimer::timeout, this, &Terminal::updateCells);
    updateFont();
    updateScreen();
}

void Terminal::makeTerm()
{
    mTerm = vterm_new(mRows, mColumns);
    vterm_set_utf8(mTerm, 1);
    vterm_output_set_callback(mTerm, [](const char *bytes, size_t count, void *user) {
        static_cast<Terminal *>(user)->answer(QByteArray(bytes, qsizetype(count)));
    }, this);
    mTermScreen = vterm_obtain_screen(mTerm);
    vterm_screen_set_callbacks(mTermScreen, &callbacks(), this);
    vterm_screen_enable_altscreen(mTermScreen, 1);
    vterm_screen_enable_reflow(mTermScreen, true);
    vterm_screen_set_damage_merge(mTermScreen, VTERM_DAMAGE_SCROLL);
    static const VTermStateFallbacks fallbacks = []() {
        VTermStateFallbacks list = {};
        list.csi = [](const char *leader, const long args[], int count, const char *intermediate, char command, void *user) {
            auto value = [&](int i, int normal) {
                return i < count && !CSI_ARG_IS_MISSING(args[i]) ? int(std::min(CSI_ARG(args[i]), 1000L)) : normal;
            };
            if (command != 'u' || !leader || !leader[0] || (intermediate && intermediate[0])) {
                return 0;
            }
            return int(static_cast<Terminal *>(user)->changeKeyMode(leader[0], value(0, leader[0] == '<' ? 1 : 0), value(1, 1)));
        };
        list.osc = [](int command, VTermStringFragment part, void *user) {
            static_cast<Terminal *>(user)->answerColor(command, part);
            return 1;
        };
        return list;
    }();
    vterm_screen_set_unrecognised_fallbacks(mTermScreen, &fallbacks, this);
    vterm_screen_reset(mTermScreen, 1);
    mResets = 0;
    noticeReset();
}

Terminal::~Terminal()
{
    vterm_free(mTerm);
}

void Terminal::answer(const QByteArray &bytes)
{
    if (!mIsCopy || !mReceiving) {
        emit typed(bytes);
    }
}

void Terminal::receive(const QByteArray &bytes)
{
    const QScopedValueRollback receiving(mReceiving, true);
    vterm_input_write(mTerm, bytes.constData(), size_t(bytes.size()));
    noticeReset();
    vterm_screen_flush_damage(mTermScreen);
    schedule();
}

void Terminal::noticeReset()
{
    if (const int resets = vterm_state_count_resets(vterm_obtain_state(mTerm)); resets != mResets) {
        mResets = resets;
        mKeyModes.fill({0});
    }
}

void Terminal::schedule()
{
    if (!mFrameTimer.isActive()) {
        mFrameTimer.start(mWaitsForAll ? longestWaitMs : frameMs);
    }
}

void Terminal::propertyChanged(VTermProp property, const VTermValue &value)
{
    switch (property) {
    case VTERM_PROP_CURSORVISIBLE:
        mCursorVisible = value.boolean;
        break;
    case VTERM_PROP_CURSORSHAPE:
        mCursorShape = value.number;
        break;
    case VTERM_PROP_MOUSE:
        mMouse = value.number;
        viewport()->setCursor(mMouse == VTERM_PROP_MOUSE_NONE ? Qt::IBeamCursor : Qt::ArrowCursor);
        break;
    case VTERM_PROP_ALTSCREEN:
        mAlternate = value.boolean;
        clearSelection();
        break;
    case VTERM_PROP_SYNCOUTPUT:
        mWaitsForAll = value.boolean;
        if (!mWaitsForAll) {
            mFrameTimer.stop(); // schedule() starts it for the usual time
        }
        break;
    default:
        break;
    }
}

// Programs ask for the colors to find out whether they are light or dark
void Terminal::answerColor(int command, const VTermStringFragment &part)
{
    if (part.initial) {
        mColorQuestion.clear();
    }
    if (mColorQuestion.size() < 8) {
        mColorQuestion.append(part.str, std::min<qsizetype>(part.len, 8));
    }
    if (part.final && (command == 10 || command == 11) && mColorQuestion == "?") {
        const QColor color = toColor(0, command == 10);
        auto number = [](int value) { return QByteArray::number(value * 257, 16).rightJustified(4, '0'); };
        answer("\x1b]" + QByteArray::number(command) + ";rgb:" + number(color.red()) + '/' + number(color.green()) + '/'
                   + number(color.blue()) + "\x1b\\");
    }
}

// The keyboard protocol of kitty, which many agents and editors know: programs can tell more keys apart, such as Shift+Enter from
// Enter. Only its first part is here. See https://sw.kovidgoyal.net/kitty/keyboard-protocol/
bool Terminal::changeKeyMode(char leader, int first, int second)
{
    constexpr int known = 1;
    constexpr int mostModes = 16;
    noticeReset(); // It can come right before this
    QList<int> &modes = mKeyModes[mAlternate];
    switch (leader) {
    case '?':
        answer("\x1b[?" + QByteArray::number(keyMode()) + 'u');
        return true;
    case '>':
        if (modes.size() >= mostModes) {
            modes.removeFirst();
        }
        modes.append(first & known);
        return true;
    case '<':
        modes.resize(qMax<qsizetype>(0, modes.size() - first));
        if (modes.isEmpty()) {
            modes.append(0);
        }
        return true;
    case '=': // Second is 1 to set it, 2 to add to it and 3 to take away from it
        keyMode() = known & (second == 2 ? keyMode() | first : second == 3 ? keyMode() & ~first : first);
        return true;
    default:
        return false;
    }
}

QByteArray Terminal::unambiguousKey(const QKeyEvent *event) const
{
    const Qt::KeyboardModifiers modifiers = event->modifiers() & (Qt::ShiftModifier | Qt::AltModifier | Qt::ControlModifier);
    int code = 0;
    switch (event->key()) {
    case Qt::Key_Escape: code = 27; break;
    case Qt::Key_Return: case Qt::Key_Enter: code = modifiers ? 13 : 0; break;
    case Qt::Key_Tab: case Qt::Key_Backtab: code = modifiers ? 9 : 0; break;
    case Qt::Key_Backspace: code = modifiers ? 127 : 0; break;
    default:
        if (event->key() < Qt::Key_Escape && modifiers & (Qt::AltModifier | Qt::ControlModifier)) {
            code = int(QChar::toLower(uint(event->key())));
        }
    }
    if (code == 0) {
        return QByteArray();
    }
    const int number = 1 + (modifiers & Qt::ShiftModifier ? 1 : 0) + (modifiers & Qt::AltModifier ? 2 : 0) + (modifiers & Qt::ControlModifier ? 4 : 0);
    return "\x1b[" + QByteArray::number(code) + (number > 1 ? ';' + QByteArray::number(number) : QByteArray()) + 'u';
}

void Terminal::reset()
{
    if (mIsCopy) {
        emit resetWanted();
        return;
    }
    vterm_screen_reset(mTermScreen, 1);
    noticeReset();
    schedule();
    emit wasReset();
    emit typed("\x0c"); // So that the shell writes its line again
}

// ---- To go on in another one ----

bool Terminal::isComplete() const
{
    return vterm_is_between_sequences(mTerm);
}

QByteArray Terminal::toBytes(bool alternate)
{
    const VTermState *state = vterm_obtain_state(mTerm);
    QByteArray bytes, empty;
    Cell look; // The colors and the style that are set
    for (int row = 0; row < mRows; row++) {
        QList<Cell> cells;
        for (int column = 0; column < mColumns; column++) {
            VTermScreenCell cell = {};
            vterm_screen_get_cell_of(mTermScreen, alternate, {row, column}, &cell);
            cells.append(fromScreen(cell));
        }
        // What belongs to the row before it is wrapped again, so that it is known to belong there. For that the row before has to
        // be full, so what is empty is written too and removed at the end.
        const bool belongs = row > 0 && vterm_state_is_continuation(state, alternate, row);
        QList<Cell> used = cells;
        removeEmptyEnd(used);
        if (!vterm_state_is_continuation(state, alternate, row + 1)) {
            cells.resize(qMax<qsizetype>(used.size(), belongs ? 1 : 0));
        }
        if (cells.size() > used.size()) {
            empty += "\x1b[" + QByteArray::number(row + 1) + ';' + QByteArray::number(used.size() + 1) + "H\x1b["
                     + QByteArray::number(cells.size() - used.size()) + 'X';
        }
        if (!belongs) {
            bytes += "\x1b[" + QByteArray::number(row + 1) + ";1H";
        }
        for (qsizetype i = 0; i < cells.size(); i++) {
            const Cell &cell = cells[i];
            if (cell.width == 0) {
                continue;
            }
            if (cell.front != look.front || cell.back != look.back || cell.style != look.style) {
                look = cell;
                bytes += "\x1b[0"; // The colors have their own ones, as terminals only take so many numbers in one
                for (const auto &[style, number] : {std::pair(Bold, 1), {Dim, 2}, {Italic, 3}, {Underline, 4}, {Reverse, 7}, {Concealed, 8},
                                                    {Strike, 9}, {TwoUnderlines, 21}}) {
                    if (cell.style & style) {
                        bytes += ';' + QByteArray::number(number);
                    }
                }
                bytes += 'm';
                for (const auto &[color, number] : {std::pair(cell.front, 38), {cell.back, 48}}) {
                    if (color & direct) {
                        bytes += "\x1b[" + QByteArray::number(number) + ";2;" + QByteArray::number(color >> 16 & 0xff) + ';'
                                 + QByteArray::number(color >> 8 & 0xff) + ';' + QByteArray::number(color & 0xff) + 'm';
                    } else if (color & indexed) {
                        bytes += "\x1b[" + QByteArray::number(number) + ";5;" + QByteArray::number(color & 0xff) + 'm';
                    }
                }
            }
            bytes += cell.text ? toText(cell.text).toUtf8() : " "_ba;
            if (cell.text >= 0x80 && cell.width == 1 && i + 1 < cells.size()) { // It can be a wide one with something over its other half
                bytes += "\x1b[" + QByteArray::number(i + 2) + 'G';
            }
        }
    }
    return bytes + "\x1b[0m" + empty;
}

QByteArray Terminal::save()
{
    const VTermState *state = vterm_obtain_state(mTerm);
    QByteArray screen = toBytes(false);
    if (mAlternate) {
        const VTermPos before = vterm_state_get_savedpos(state);
        screen += "\x1b[" + QByteArray::number(before.row + 1) + ';' + QByteArray::number(before.col + 1) + "H\x1b[?1049h" + toBytes(true);
    }
    char modes[512];
    screen += QByteArray(modes, qsizetype(vterm_state_write_modes(state, modes, sizeof(modes))));

    QByteArray saved;
    QDataStream stream(&saved, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_0); // It can be for another computer
    stream << savedVersion << quint32(sizeof(Cell)) << qint32(mColumns) << qint32(mRows) << screen << mKeyModes[0] << mKeyModes[1] << mClusters
           << qint32(mHistory.size());
    for (const Line &line : std::as_const(mHistory)) {
        stream << line.goesOn << qint32(line.cells.size());
        stream.writeRawData(reinterpret_cast<const char *>(line.cells.constData()), line.cells.size() * qsizetype(sizeof(Cell)));
    }
    return saved;
}

bool Terminal::restore(const QByteArray &saved)
{
    static_assert(std::is_trivially_copyable_v<Cell>);
    QDataStream stream(saved);
    stream.setVersion(QDataStream::Qt_6_0);
    quint32 version = 0, cellSize = 0;
    qint32 columns = 0, rows = 0, count = 0;
    QByteArray screen;
    std::array<QList<int>, 2> keyModes;
    QList<QString> clusters;
    stream >> version >> cellSize;
    if (version != savedVersion || cellSize != sizeof(Cell)) {
        return false;
    }
    stream >> columns >> rows >> screen >> keyModes[0] >> keyModes[1] >> clusters >> count;
    QList<Line> history;
    for (int i = 0; i < count && stream.status() == QDataStream::Ok; i++) {
        Line line;
        qint32 size = 0;
        stream >> line.goesOn >> size;
        if (size < 0 || size > 1000) {
            return false;
        }
        line.cells.resize(size);
        stream.readRawData(reinterpret_cast<char *>(line.cells.data()), size * int(sizeof(Cell)));
        if (std::any_of(line.cells.cbegin(), line.cells.cend(), [](const Cell &cell) { return cell.width > 2; })) {
            return false; // The terminal counts on it, and this can be from another computer
        }
        history.append(line);
    }
    if (stream.status() != QDataStream::Ok || columns < 2 || columns > 1000 || rows < 2 || rows > 1000 || keyModes[0].isEmpty()
        || keyModes[1].isEmpty()) {
        return false;
    }

    const QScopedValueRollback receiving(mReceiving, true);
    const bool isOtherSize = cells() != QSize(columns, rows);
    mColumns = columns;
    mRows = rows;
    clearSelection();
    vterm_free(mTerm);
    mWaitsForAll = mAlternate = false;
    mMouse = VTERM_PROP_MOUSE_NONE;
    mFixedCells = mIsCopy ? cells() : mFixedCells;
    makeTerm(); // Nothing of what was there stays
    mClusters = clusters;
    mClusterNumbers.clear();
    for (qsizetype i = 0; i < clusters.size(); i++) {
        mClusterNumbers.insert(clusters[i], firstCluster + char32_t(i));
    }
    mHistory = history;
    vterm_input_write(mTerm, screen.constData(), size_t(screen.size()));
    vterm_screen_flush_damage(mTermScreen);
    mKeyModes = keyModes;
    mDirtyFrom = 0;
    mDirtyTo = mRows;
    updateScreen();
    updateScrollBar(true);
    if (isOtherSize) {
        updateCells();
    }
    return true;
}

// ---- Lines ----

Terminal::Cell Terminal::fromScreen(const VTermScreenCell &cell)
{
    Cell to;
    if (cell.chars[0] == uint32_t(-1)) {
        to.width = 0;
    } else if (cell.chars[0] && !cell.chars[1]) {
        to.text = cell.chars[0];
    } else if (cell.chars[0]) {
        int count = 0;
        while (count < VTERM_MAX_CHARS_PER_CELL && cell.chars[count]) {
            count++;
        }
        const QString text = QString::fromUcs4(reinterpret_cast<const char32_t *>(cell.chars), count);
        auto known = mClusterNumbers.constFind(text);
        if (known == mClusterNumbers.constEnd()) {
            known = mClusterNumbers.insert(text, firstCluster + char32_t(mClusters.size()));
            mClusters.append(text);
        }
        to.text = *known;
    }
    if (to.width > 0) {
        to.width = quint16(qMax(1, int(cell.width)));
    }
    to.front = fromTermColor(cell.fg);
    to.back = fromTermColor(cell.bg);
    const VTermScreenCellAttrs &from = cell.attrs;
    to.style = quint16((from.bold ? Bold : 0) | (from.italic ? Italic : 0) | (from.dim ? Dim : 0) | (from.strike ? Strike : 0)
                       | (from.reverse ? Reverse : 0) | (from.conceal ? Concealed : 0)
                       | (from.underline == VTERM_UNDERLINE_DOUBLE ? TwoUnderlines : from.underline ? Underline : 0));
    return to;
}

void Terminal::toScreen(const Cell &cell, VTermScreenCell &to) const
{
    to = {};
    to.width = char(qMax<int>(1, cell.width));
    if (cell.width == 0) {
        to.chars[0] = uint32_t(-1);
    } else if (cell.text) {
        const auto text = toText(cell.text).toUcs4();
        std::copy_n(text.cbegin(), std::min<qsizetype>(text.size(), VTERM_MAX_CHARS_PER_CELL), to.chars);
    }
    VTermColor front, back;
    vterm_state_get_default_colors(vterm_obtain_state(mTerm), &front, &back);
    auto convert = [](quint32 color, VTermColor &normal) {
        if (color & indexed) {
            vterm_color_indexed(&normal, quint8(color));
        } else if (color & direct) {
            vterm_color_rgb(&normal, quint8(color >> 16), quint8(color >> 8), quint8(color));
        }
        return normal;
    };
    to.fg = convert(cell.front, front);
    to.bg = convert(cell.back, back);
    to.attrs.bold = bool(cell.style & Bold);
    to.attrs.italic = bool(cell.style & Italic);
    to.attrs.dim = bool(cell.style & Dim);
    to.attrs.strike = bool(cell.style & Strike);
    to.attrs.reverse = bool(cell.style & Reverse);
    to.attrs.conceal = bool(cell.style & Concealed);
    to.attrs.underline = cell.style & TwoUnderlines ? VTERM_UNDERLINE_DOUBLE : cell.style & Underline ? VTERM_UNDERLINE_SINGLE : 0;
}

void Terminal::pushLine(const VTermScreenCell *cells, int count)
{
    Line line;
    line.cells.reserve(count);
    for (int i = 0; i < count; i++) {
        line.cells.append(fromScreen(cells[i]));
    }
    // While it scrolls the line after it is the first one already, and while the size changes all of them are still there
    const int next = mPushed < 0 ? 0 : ++mPushed;
    const bool isKnown = next < mRows && !(mPushed >= 0 && mAlternate); // Those are of the other screen
    const VTermLineInfo *info = isKnown ? vterm_state_get_lineinfo(vterm_obtain_state(mTerm), next) : nullptr;
    line.goesOn = info && info->continuation;
    if (!line.goesOn) {
        removeEmptyEnd(line.cells);
        line.cells.squeeze();
    }
    mHistory.append(line);
    if (mHistory.size() > maxHistory) {
        mHistory.removeFirst();
        mRemoved++;
        if (QScrollBar *bar = verticalScrollBar(); bar->value() < bar->maximum()) { // What the user reads stays where it is
            const QSignalBlocker blocker(bar);
            bar->setValue(bar->value() - 1);
        }
    }
}

bool Terminal::popLine(VTermScreenCell *cells, int count)
{
    if (mHistory.isEmpty()) {
        return false;
    }
    // What was wrapped only comes back when it fits as it is. Otherwise it is wrapped again in the history.
    const Line &last = mHistory.last();
    const bool isWrapped = last.goesOn || (mHistory.size() > 1 && mHistory[mHistory.size() - 2].goesOn);
    if (last.cells.size() > mNewColumns || (isWrapped && (mAlternate || mNewColumns != mColumns))
        || (last.goesOn && last.cells.size() != count)) {
        return false;
    }
    const Line line = mHistory.takeLast();
    mPopped.append(line.goesOn);
    for (int i = 0; i < count; i++) {
        toScreen(line.cells.value(i), cells[i]);
    }
    for (int i = 0; i < count; i++) { // A wide one that does not fit any more
        if (cells[i].width > 1 && i + 1 >= count) {
            cells[i].width = 1;
        }
    }
    return true;
}

qsizetype Terminal::wrapHistory(qsizetype top)
{
    QList<Line> lines;
    lines.reserve(mHistory.size());
    qsizetype newTop = 0;
    for (qsizetype first = 0; first < mHistory.size();) {
        // All of a line that was wrapped
        qsizetype end = first;
        QList<Cell> cells;
        qsizetype topCell = -1;
        bool goesOn = true;
        while (end < mHistory.size() && goesOn) {
            topCell = end == top ? cells.size() : topCell;
            goesOn = mHistory[end].goesOn;
            cells += mHistory[end++].cells;
        }
        qsizetype from = 0;
        do {
            qsizetype size = qMin<qsizetype>(mColumns, cells.size() - from);
            if (from + size < cells.size() && size > 1 && cells[from + size].width == 0) {
                size--; // Not between the halves of a wide one
            }
            if (topCell >= from) {
                newTop = lines.size();
            }
            lines.append({cells.mid(from, size), goesOn || from + size < cells.size()});
            from += size;
        } while (from < cells.size());
        first = end;
    }
    const qsizetype tooMany = qMax<qsizetype>(0, lines.size() - maxHistory);
    lines.remove(0, tooMany);
    mRemoved += tooMany;
    mHistory = lines;
    return qMax<qsizetype>(0, newTop - tooMany);
}

void Terminal::clearHistory()
{
    mRemoved += mHistory.size();
    mHistory.clear();
    clearSelection();
    updateScrollBar(true);
}

void Terminal::updateScreen()
{
    const bool wasAtEnd = verticalScrollBar()->value() >= verticalScrollBar()->maximum();
    if (mScreen.size() != mRows) {
        mScreen.resize(mRows);
        mDirtyFrom = 0;
        mDirtyTo = mRows;
    }
    const VTermState *state = vterm_obtain_state(mTerm);
    const qint64 first = mRemoved + mHistory.size();
    const bool isSelected = mSelectionStart < mSelectionEnd && QApplication::mouseButtons() == Qt::NoButton;
    const QList<Line> before = isSelected ? mScreen : QList<Line>();
    const qint64 firstBefore = std::exchange(mScreenRow, first); // It scrolled when that is another one
    for (int row = qMax(0, mDirtyFrom); row < qMin(mDirtyTo, mRows); row++) {
        Line line;
        line.cells.reserve(mColumns);
        VTermScreenCell cell;
        for (int column = 0; column < mColumns; column++) {
            vterm_screen_get_cell(mTermScreen, {row, column}, &cell);
            line.cells.append(fromScreen(cell));
        }
        removeEmptyEnd(line.cells);
        const VTermLineInfo *next = row + 1 < mRows ? vterm_state_get_lineinfo(state, row + 1) : nullptr;
        line.goesOn = next && next->continuation;
        if (isSelected && first + row >= mSelectionStart.row && first + row <= mSelectionEnd.row
            && line != before.value(first + row - firstBefore)) {
            clearSelection(); // Something else is there now
        }
        if (line != mScreen[row]) {
            mScreen[row] = line;
        }
    }
    mDirtyFrom = mRows;
    mDirtyTo = 0;
    updateScrollBar(wasAtEnd);
    viewport()->update();
}

void Terminal::updateScrollBar(bool toEnd)
{
    QScrollBar *bar = verticalScrollBar();
    const int hidden = hiddenRows();
    toEnd = toEnd || (hidden != mHidden && bar->value() == bar->maximum());
    mHidden = hidden;
    bar->setPageStep(mFixedCells.isEmpty() ? mRows : qMin(mRows, fittingCells().height()));
    bar->setRange(0, (mAlternate ? 0 : int(mHistory.size())) + mHidden);
    bar->setEnabled(bar->maximum() > 0); // It is not drawn without
    if (toEnd) {
        bar->setValue(bar->maximum());
    }
}

void Terminal::scrollContentsBy(int, int)
{
    viewport()->update();
}

const Terminal::Line *Terminal::line(qint64 row) const
{
    const qint64 index = row - mRemoved;
    if (index < 0 || index >= rowCount()) {
        return nullptr;
    }
    return index < mHistory.size() ? &mHistory[index] : &mScreen[index - mHistory.size()];
}

qint64 Terminal::firstRow() const
{
    const QScrollBar *bar = verticalScrollBar();
    return mRemoved + mHistory.size() + mHidden - (bar->maximum() - bar->value());
}

QString Terminal::toText(char32_t text) const
{
    return text >= firstCluster ? mClusters.value(qsizetype(text - firstCluster)) : QString::fromUcs4(&text, 1);
}

QString Terminal::lineText(const Line &line, int from, int to) const
{
    QString text;
    for (qsizetype i = from; i < qMin<qsizetype>(to, line.cells.size()); i++) {
        const Cell &cell = line.cells[i];
        if (cell.width > 0) {
            text += cell.text ? toText(cell.text) : u" "_s;
        }
    }
    return text;
}

QString Terminal::text() const
{
    QString text;
    for (qint64 row = mRemoved; row < mRemoved + rowCount(); row++) {
        const Line *one = line(row);
        text += lineText(*one, 0, mColumns);
        if (!one->goesOn) {
            text += u'\n';
        }
    }
    return text;
}

// ---- Drawing ----

void Terminal::updateFont()
{
    for (int i = 0; i < int(mFonts.size()); i++) {
        QFont font = this->font();
        font.setStyleStrategy(QFont::PreferAntialias);
        font.setBold(i & 1);
        font.setItalic(i & 2);
        mFonts[i] = {font, QRawFont::fromFont(font), {}};
    }
    const QFontMetricsF metrics(mFonts[0].font);
    mCellWidth = qMax(1, qRound(metrics.horizontalAdvance(u'M')));
    mCellHeight = qMax(1, int(std::ceil(metrics.height())));
    mBaseline = qRound(metrics.ascent());
    verticalScrollBar()->setSingleStep(1);
}

QSize Terminal::fittingCells() const
{
    const QSize room = viewport()->size() - QSize(2 * margin, 2 * margin);
    return {qBound(2, room.width() / mCellWidth, mostCells), qBound(2, room.height() / mCellHeight, mostCells)};
}

void Terminal::setFixedCells(QSize cells)
{
    mFixedCells = cells.isEmpty() ? QSize() : cells.expandedTo({2, 2}).boundedTo({mostCells, mostCells});
    updateCells();
    viewport()->update();
}

int Terminal::hiddenRows() const
{
    const int room = mFixedCells.isEmpty() ? mRows : fittingCells().height();
    return qBound(0, mCursor.row + 1 - room, qMax(0, mRows - room)); // The cursor can always be seen
}

void Terminal::updateCells()
{
    if (isVisible() && fittingCells() != mFittingCells) {
        mFittingCells = fittingCells();
        emit fittingChanged(mFittingCells);
    }
    if (mFixedCells.isEmpty() && !isVisible()) {
        return;
    }
    if (hiddenRows() != mHidden) {
        updateScrollBar(false);
    }
    const QSize wanted = mFixedCells.isEmpty() ? fittingCells() : mFixedCells;
    if (wanted != cells()) {
        clearSelection();
        const QScrollBar *bar = verticalScrollBar();
        qsizetype top = bar->value() < bar->maximum() && bar->value() < mHistory.size() ? bar->value() : -1; // The user reads something there
        mPushed = 0;
        mNewColumns = wanted.width();
        mPopped.clear();
        vterm_set_size(mTerm, wanted.height(), wanted.width());
        mPushed = -1;
        const bool isOtherWidth = wanted.width() != mColumns;
        mColumns = wanted.width();
        mRows = wanted.height();
        for (qsizetype i = 0; i < mPopped.size(); i++) { // They are at the top now, and libvterm does not know what belongs together
            if (const int next = int(mPopped.size() - i); mPopped[i] && next < mRows) {
                const_cast<VTermLineInfo *>(vterm_state_get_lineinfo(vterm_obtain_state(mTerm), next))->continuation = 1;
            }
        }
        if (isOtherWidth) {
            const qsizetype place = wrapHistory(top);
            top = top < 0 ? top : place;
        }
        vterm_state_get_cursorpos(vterm_obtain_state(mTerm), &mCursor);
        vterm_screen_flush_damage(mTermScreen);
        mDirtyFrom = 0;
        mDirtyTo = mRows;
        updateScreen();
        updateScrollBar(top < 0);
        if (top >= 0) {
            verticalScrollBar()->setValue(int(top));
        }
        emit cellsChanged(cells());
    }
}

QColor Terminal::toColor(quint32 color, bool front) const
{
    if (color & direct) {
        return QColor(QRgb(color & 0xffffff));
    } else if (!(color & indexed)) {
        return front ? colors().text : colors().well;
    }
    const int index = int(color & 0xff);
    if (index < 16) {
        return colors().terminal[size_t(index)];
    } else if (index >= 232) {
        const int gray = 8 + 10 * (index - 232);
        return {gray, gray, gray};
    }
    auto part = [](int value) { return value ? 55 + 40 * value : 0; };
    return {part((index - 16) / 36), part((index - 16) / 6 % 6), part((index - 16) % 6)};
}

QRect Terminal::cellRect(int row, int column, int width) const
{
    return {margin + column * mCellWidth, margin + (row - mHidden) * mCellHeight, width * mCellWidth, mCellHeight};
}

// Characters that the font does not have come from another one, where they can have any size
void Terminal::drawText(QPainter *painter, const QRect &rect, const QString &text, const Font &font, const QColor &color)
{
    painter->setPen(color);
    painter->setFont(font.font);
    const double width = QFontMetricsF(font.font).horizontalAdvance(text);
    const double scale = width > rect.width() ? rect.width() / width : 1;
    if (scale == 1) {
        painter->drawText(QPointF(rect.left() + (rect.width() - width) / 2, rect.top() + mBaseline), text);
        return;
    }
    painter->save();
    painter->translate(rect.left(), rect.top() + mBaseline * (1 + scale) / 2);
    painter->scale(scale, scale);
    painter->drawText(QPointF(0, 0), text);
    painter->restore();
}

void Terminal::drawLine(QPainter *painter, qint64 row, int y)
{
    const Line *shown = line(row);
    if (!shown) {
        return;
    }
    const bool hasCursor = mCursorVisible && row == mRemoved + mHistory.size() + mCursor.row;
    const bool isBlock = hasCursor && hasFocus() && mCursorShape == VTERM_PROP_CURSORSHAPE_BLOCK;
    // What is drawn at once. The glyphs have their places, so that the columns are right with every font.
    QGlyphRun run;
    QList<quint32> glyphs;
    QList<QPointF> places;
    QColor runColor;
    int runFont = -1;
    auto drawRun = [&]() {
        if (!glyphs.isEmpty()) {
            run.setRawFont(mFonts[size_t(runFont)].raw);
            run.setGlyphIndexes(glyphs);
            run.setPositions(places);
            painter->setPen(runColor);
            painter->drawGlyphRun(QPointF(), run);
            glyphs.clear();
            places.clear();
        }
    };

    struct Look { QColor front, back; bool plain; };
    auto look = [&](const Cell &cell, int column) {
        Look look{toColor(cell.front, true), toColor(cell.back, false), !(cell.back || cell.style & Reverse)};
        if (cell.style & Reverse) {
            std::swap(look.front, look.back);
        }
        if (cell.style & Dim) {
            look.front = mixed(look.front, look.back, 0.45);
        }
        const Place place{row, column};
        if (place >= mSelectionStart && place < mSelectionEnd) {
            look = {Qt::white, colors().selection, false};
        }
        if (isBlock && column == mCursor.col) {
            look = {colors().well, colors().title, false};
        }
        return look;
    };
    const int end = qMax<int>(int(qMin<qsizetype>(shown->cells.size(), mColumns)),
                              qMin(mColumns, qMax(row >= mSelectionStart.row && row < mSelectionEnd.row ? mColumns
                                                  : row == mSelectionEnd.row ? mSelectionEnd.column : 0, isBlock ? mCursor.col + 1 : 0)));
    // All that is behind the text first, as letters can be a bit wider than their cell
    for (int column = 0; column < end; column++) {
        const Look one = look(shown->cells.value(column), column);
        if (!one.plain) {
            painter->fillRect(QRect(margin + column * mCellWidth, y, mCellWidth, mCellHeight), one.back);
        }
    }
    for (int column = 0; column < int(qMin<qsizetype>(end, shown->cells.size())); column++) {
        const Cell &cell = shown->cells[column];
        if (cell.width == 0 || cell.style & Concealed) {
            continue;
        }
        const QRect rect(margin + column * mCellWidth, y, cell.width * mCellWidth, mCellHeight);
        const QColor color = look(cell, column).front;
        if (cell.text && cell.text != U' ' && !drawBox(painter, rect, cell.text, color)) {
            const int number = (cell.style & Bold ? 1 : 0) | (cell.style & Italic ? 2 : 0);
            Font &font = mFonts[size_t(number)];
            quint32 glyph = 0;
            if (cell.text < firstCluster && cell.width == 1) {
                auto known = font.glyphs.constFind(cell.text);
                if (known == font.glyphs.constEnd()) {
                    const QList<quint32> found = font.raw.glyphIndexesForString(toText(cell.text));
                    known = font.glyphs.insert(cell.text, found.size() == 1 ? found[0] : 0);
                }
                glyph = *known;
            }
            if (glyph) {
                if (number != runFont || color != runColor) {
                    drawRun();
                    runFont = number;
                    runColor = color;
                }
                glyphs.append(glyph);
                places.append(QPointF(rect.left(), y + mBaseline));
            } else {
                drawText(painter, rect, toText(cell.text), font, color);
            }
        }
        if (cell.style & (Underline | TwoUnderlines)) {
            const int below = qMin(y + mBaseline + 2, y + mCellHeight - 1);
            painter->fillRect(QRect(rect.left(), below, rect.width(), 1), color);
            if (cell.style & TwoUnderlines) {
                painter->fillRect(QRect(rect.left(), below - 2, rect.width(), 1), color);
            }
        }
        if (cell.style & Strike) {
            painter->fillRect(QRect(rect.left(), y + mCellHeight / 2, rect.width(), 1), color);
        }
    }
    drawRun();

    if (hasCursor && !isBlock) {
        QRect rect(margin + mCursor.col * mCellWidth, y, mCellWidth, mCellHeight);
        if (!hasFocus()) {
            painter->setPen(colors().muted);
            painter->setBrush(Qt::NoBrush);
            painter->drawRect(rect.adjusted(0, 0, -1, -1));
        } else {
            const int thick = qMax(1, mCellWidth / 5);
            mCursorShape == VTERM_PROP_CURSORSHAPE_UNDERLINE ? rect.setTop(rect.bottom() - thick + 1) : rect.setWidth(thick);
            painter->fillRect(rect, colors().title);
        }
    }
    if (hasCursor && !mComposed.isEmpty()) {
        const QFontMetrics metrics(mFonts[0].font);
        const QRect rect(margin + mCursor.col * mCellWidth, y, metrics.horizontalAdvance(mComposed), mCellHeight);
        painter->fillRect(rect, colors().raised);
        drawText(painter, rect, mComposed, mFonts[0], colors().title);
        painter->fillRect(QRect(rect.left(), rect.bottom(), rect.width(), 1), colors().title);
    }
}

void Terminal::paintEvent(QPaintEvent *event)
{
    QPainter painter(viewport());
    painter.fillRect(event->rect(), colors().well);
    const int from = qMax(0, (event->rect().top() - margin) / mCellHeight);
    const int to = qMin(mRows - 1, (event->rect().bottom() - margin) / mCellHeight);
    const qint64 first = firstRow();
    for (int row = from; row <= to; row++) {
        drawLine(&painter, first + row, margin + row * mCellHeight);
    }
    if (!mFixedCells.isEmpty()) { // What the program does not have
        const QRect all = viewport()->rect(), used(0, 0, 2 * margin + mColumns * mCellWidth, 2 * margin + mRows * mCellHeight);
        painter.fillRect(all.adjusted(used.width(), 0, 0, 0), colors().frame);
        painter.fillRect(all.adjusted(0, used.height(), 0, 0), colors().frame);
    }
    if (!isEnabled()) { // It is not known how it looks now
        constexpr double part = 0.55;
        QColor over = colors().frame;
        over.setAlphaF(part);
        painter.fillRect(event->rect(), over);
    }
}

void Terminal::colorsChanged()
{
    viewport()->update();
}

void Terminal::resizeEvent(QResizeEvent *event)
{
    QAbstractScrollArea::resizeEvent(event);
    mSizeTimer.start();
}

void Terminal::showEvent(QShowEvent *event)
{
    QAbstractScrollArea::showEvent(event);
    updateCells();
}

void Terminal::changeEvent(QEvent *event)
{
    QAbstractScrollArea::changeEvent(event);
    if (event->type() == QEvent::FontChange) {
        updateFont();
        mSizeTimer.start();
        viewport()->update();
    }
}

void Terminal::focusInEvent(QFocusEvent *event)
{
    QAbstractScrollArea::focusInEvent(event);
    vterm_state_focus_in(vterm_obtain_state(mTerm));
    viewport()->update();
}

void Terminal::focusOutEvent(QFocusEvent *event)
{
    QAbstractScrollArea::focusOutEvent(event);
    vterm_state_focus_out(vterm_obtain_state(mTerm));
    viewport()->update();
}

// ---- Keys ----

bool Terminal::isForWindow(const QKeyEvent *event) const
{
    const Qt::KeyboardModifiers modifiers = event->modifiers() & ~Qt::KeypadModifier;
    const int key = event->key();
    if (key == Qt::Key_F12) { // Hides the terminal
        return true;
    } else if (modifiers == (Qt::ControlModifier | Qt::ShiftModifier)) {
        return key == Qt::Key_T || key == Qt::Key_W;
    }
    // The size of the text, as in other terminals
    return modifiers.testFlag(Qt::ControlModifier) && !modifiers.testFlag(Qt::AltModifier)
           && (key == Qt::Key_Plus || key == Qt::Key_Equal || key == Qt::Key_Minus || key == Qt::Key_0);
}

bool Terminal::event(QEvent *event)
{
    if (event->type() == QEvent::ShortcutOverride && !isForWindow(static_cast<QKeyEvent *>(event))) {
        event->accept(); // The shortcuts of the window are keys for the program here
        return true;
    }
    return QAbstractScrollArea::event(event);
}

void Terminal::send(const QByteArray &bytes)
{
    verticalScrollBar()->setValue(verticalScrollBar()->maximum());
    clearSelection();
    emit used();
    emit typed(bytes);
}

void Terminal::keyPressEvent(QKeyEvent *event)
{
    const int key = event->key();
    const bool control = event->modifiers() & Qt::ControlModifier, shift = event->modifiers() & Qt::ShiftModifier;
    const bool alt = event->modifiers() & Qt::AltModifier;
    QScrollBar *bar = verticalScrollBar();
    if (isForWindow(event)) {
        event->ignore();
        return;
    } else if (control && shift && key == Qt::Key_C) {
        copy();
        return;
    } else if (control && shift && key == Qt::Key_V) {
        paste(QGuiApplication::clipboard()->text());
        return;
    } else if (shift && !control && key == Qt::Key_Insert) {
        const QClipboard *clipboard = QGuiApplication::clipboard();
        paste(clipboard->text(clipboard->supportsSelection() ? QClipboard::Selection : QClipboard::Clipboard));
        return;
    } else if (control && !alt && (key == Qt::Key_PageUp || key == Qt::Key_PageDown)) {
        emit nextWanted(key == Qt::Key_PageUp ? -1 : 1);
        return;
    } else if (shift && !control && (!mAlternate || mHidden) && (key == Qt::Key_PageUp || key == Qt::Key_PageDown)) {
        bar->setValue(bar->value() + (key == Qt::Key_PageUp ? 1 - bar->pageStep() : bar->pageStep() - 1));
        return;
    } else if (shift && !control && !mAlternate && (key == Qt::Key_Home || key == Qt::Key_End)) {
        bar->setValue(key == Qt::Key_Home ? 0 : bar->maximum());
        return;
    }

    const QByteArray start = alt ? "\x1b" : "";
    if (const QByteArray bytes = keyMode() ? unambiguousKey(event) : QByteArray(); !bytes.isEmpty()) {
        send(bytes);
    } else if (key == Qt::Key_Return || key == Qt::Key_Enter) {
        // Agents take it with Alt as a new line. A program that uses the whole screen gets the usual one.
        const bool isNewLine = shift && !mAlternate && mIsInShell && !mIsInShell();
        send((isNewLine ? "\x1b" : start) + '\r');
    } else if (key == Qt::Key_Backspace) {
        send(start + (control ? '\x08' : '\x7f'));
    } else if (key == Qt::Key_Escape) {
        send(start + '\x1b');
    } else if (key == Qt::Key_Backtab || (key == Qt::Key_Tab && shift)) {
        send("\x1b[Z");
    } else if (key == Qt::Key_Tab) {
        send(start + '\t');
    } else if (const VTermKey special = toKey(key)) {
        bar->setValue(bar->maximum());
        clearSelection();
        emit used();
        vterm_keyboard_key(mTerm, special, toModifier(event->modifiers()));
    } else if (control && controlCode(key) >= 0) {
        send(start + char(controlCode(key)));
    } else if (!event->text().isEmpty()) {
        send(start + event->text().toUtf8());
    } else {
        event->ignore(); // Such as Shift on its own
    }
}

void Terminal::inputMethodEvent(QInputMethodEvent *event)
{
    mComposed = event->preeditString();
    if (!event->commitString().isEmpty()) {
        send(event->commitString().toUtf8());
    }
    viewport()->update();
    event->accept();
}

QVariant Terminal::inputMethodQuery(Qt::InputMethodQuery query) const
{
    if (query == Qt::ImCursorRectangle) {
        return cellRect(mCursor.row, mCursor.col).translated(viewport()->pos());
    }
    return QAbstractScrollArea::inputMethodQuery(query);
}

void Terminal::paste(const QString &text)
{
    // Text can not end the paste by itself or press other keys
    QString plain = text;
    plain.replace("\r\n"_L1, "\r"_L1).replace(u'\n', u'\r');
    plain.removeIf([](QChar c) { return (c.unicode() < 0x20 && c != u'\r' && c != u'\t') || (c.unicode() >= 0x7f && c.unicode() < 0xa0); });
    if (!plain.isEmpty()) {
        vterm_keyboard_start_paste(mTerm);
        send(plain.toUtf8());
        vterm_keyboard_end_paste(mTerm);
    }
}

bool Terminal::takesLines() const
{
    return vterm_state_has_bracketed_paste(vterm_obtain_state(mTerm));
}

// ---- Mouse ----

Terminal::Place Terminal::placeAt(const QPoint &pos, bool between) const
{
    const double column = double(pos.x() - margin) / mCellWidth;
    return {firstRow() + qBound(0, int(std::floor(double(pos.y() - margin) / mCellHeight)), mRows - 1),
            qBound(0, int(std::floor(column + (between ? 0.5 : 0))), between ? mColumns : mColumns - 1)};
}

bool Terminal::isForProgram(Qt::KeyboardModifiers modifiers) const
{
    return mMouse != VTERM_PROP_MOUSE_NONE && !(modifiers & Qt::ShiftModifier)
           && verticalScrollBar()->value() == verticalScrollBar()->maximum();
}

void Terminal::sendMouse(const QPoint &pos, int button, bool pressed, Qt::KeyboardModifiers modifiers)
{
    const Place place = placeAt(pos, false);
    vterm_mouse_move(mTerm, qBound(0, int(place.row - mRemoved - mHistory.size()), mRows - 1), place.column, toModifier(modifiers));
    if (button > 0) {
        vterm_mouse_button(mTerm, button, pressed, toModifier(modifiers));
    }
}

static int buttonNumber(Qt::MouseButton button)
{
    return button == Qt::LeftButton ? 1 : button == Qt::MiddleButton ? 2 : button == Qt::RightButton ? 3 : 0;
}

void Terminal::mousePressEvent(QMouseEvent *event)
{
    const QPoint pos = event->position().toPoint();
    if (event->button() == Qt::LeftButton && event->modifiers() == Qt::ControlModifier && !linkAt(pos).isEmpty()) {
        emit linkClicked(linkAt(pos));
        return;
    } else if (isForProgram(event->modifiers())) {
        mPressedButtons |= event->button();
        sendMouse(pos, buttonNumber(event->button()), true, event->modifiers());
        return;
    } else if (event->button() == Qt::MiddleButton && QGuiApplication::clipboard()->supportsSelection()) {
        paste(QGuiApplication::clipboard()->text(QClipboard::Selection));
        return;
    } else if (event->button() != Qt::LeftButton) {
        return;
    }
    const Place place = placeAt(pos, true);
    const bool again = mSinceClick.isValid() && mSinceClick.elapsed() < QApplication::doubleClickInterval()
                       && place.row == mPressed.row && qAbs(place.column - mPressed.column) <= 1;
    mClicks = again ? mClicks % 3 + 1 : 1;
    mSinceClick.start();
    if (event->modifiers() & Qt::ShiftModifier && mSelectionStart < mSelectionEnd) {
        select(mPressed, place);
        return;
    }
    mPressed = place;
    clearSelection();
    if (mClicks > 1) {
        selectAround(placeAt(pos, false), mClicks);
    }
}

void Terminal::mouseDoubleClickEvent(QMouseEvent *event)
{
    mClicks = 1;
    mPressed = placeAt(event->position().toPoint(), true);
    mSinceClick.start();
    mousePressEvent(event);
}

void Terminal::mouseMoveEvent(QMouseEvent *event)
{
    const QPoint pos = event->position().toPoint();
    if (mPressedButtons || (event->buttons() == Qt::NoButton && isForProgram(event->modifiers()))) {
        sendMouse(pos, 0, false, event->modifiers());
    } else if (event->buttons() & Qt::LeftButton && mClicks == 1) {
        if (pos.y() < 0 || pos.y() > viewport()->height()) {
            verticalScrollBar()->setValue(verticalScrollBar()->value() + (pos.y() < 0 ? -1 : 1));
        }
        select(mPressed, placeAt(pos, true));
    }
    if (event->buttons() == Qt::NoButton) {
        const bool isLink = event->modifiers() == Qt::ControlModifier && !linkAt(pos).isEmpty();
        viewport()->setCursor(isLink ? Qt::PointingHandCursor : mMouse == VTERM_PROP_MOUSE_NONE ? Qt::IBeamCursor : Qt::ArrowCursor);
    }
}

void Terminal::mouseReleaseEvent(QMouseEvent *event)
{
    if (mPressedButtons & event->button()) {
        mPressedButtons &= ~event->button();
        sendMouse(event->position().toPoint(), buttonNumber(event->button()), false, event->modifiers());
    } else if (event->button() == Qt::LeftButton) {
        copySelection();
    }
}

void Terminal::wheelEvent(QWheelEvent *event)
{
    constexpr int step = 120;
    constexpr int linesPerStep = 3;
    mWheel += event->angleDelta().y();
    const int steps = mWheel / step;
    mWheel -= steps * step;
    for (int i = 0; i < qAbs(steps); i++) {
        if (isForProgram(event->modifiers())) {
            sendMouse(event->position().toPoint(), steps > 0 ? 4 : 5, true, event->modifiers());
        } else if (mAlternate && !mHidden) { // Such as less, which has no use for the mouse
            for (int j = 0; j < linesPerStep; j++) {
                vterm_keyboard_key(mTerm, steps > 0 ? VTERM_KEY_UP : VTERM_KEY_DOWN, VTERM_MOD_NONE);
            }
        } else {
            verticalScrollBar()->setValue(verticalScrollBar()->value() + (steps > 0 ? -linesPerStep : linesPerStep));
        }
    }
    event->accept();
}

void Terminal::select(const Place &from, const Place &to)
{
    mSelectionStart = std::min(from, to);
    mSelectionEnd = std::max(from, to);
    viewport()->update();
}

void Terminal::clearSelection()
{
    mSelectionStart = mSelectionEnd = Place();
    viewport()->update();
}

static bool isInWord(const QString &text)
{
    return !text.isEmpty() && !text[0].isSpace() && !u"\"'`()[]{}<>|;,│"_s.contains(text[0]);
}

void Terminal::selectAround(const Place &place, int clicks)
{
    const Line *one = line(place.row);
    if (!one) {
        return;
    } else if (clicks == 3) {
        Place from{place.row, 0}, to{place.row, mColumns};
        while (line(from.row - 1) && line(from.row - 1)->goesOn) {
            from.row--;
        }
        while (line(to.row) && line(to.row)->goesOn) {
            to.row++;
        }
        select(from, to);
        return;
    }
    auto isWord = [&](int column) { return isInWord(lineText(*one, column, column + 1)) || one->cells.value(column).width == 0; };
    int from = place.column, to = place.column;
    while (from > 0 && isWord(from - 1) && isWord(place.column)) {
        from--;
    }
    while (to < mColumns && to < one->cells.size() && isWord(to)) {
        to++;
    }
    select({place.row, from}, {place.row, qMax(to, from + 1)});
}

QString Terminal::selectedText() const
{
    QString text;
    for (qint64 row = mSelectionStart.row; row <= mSelectionEnd.row && mSelectionStart < mSelectionEnd; row++) {
        const Line *one = line(row);
        if (!one) {
            continue;
        }
        const bool isLast = row == mSelectionEnd.row;
        QString part = lineText(*one, row == mSelectionStart.row ? mSelectionStart.column : 0, isLast ? mSelectionEnd.column : mColumns);
        if (!one->goesOn) {
            while (part.endsWith(u' ')) {
                part.chop(1);
            }
        }
        text += part;
        if (!isLast && !one->goesOn) {
            text += u'\n';
        }
    }
    return text;
}

void Terminal::copy() const
{
    if (const QString text = selectedText(); !text.isEmpty()) {
        QGuiApplication::clipboard()->setText(text);
    }
}

void Terminal::copySelection() const
{
    if (const QString text = selectedText(); !text.isEmpty() && QGuiApplication::clipboard()->supportsSelection()) {
        QGuiApplication::clipboard()->setText(text, QClipboard::Selection);
    }
}

QString Terminal::linkAt(const QPoint &pos) const
{
    constexpr int longest = 4000;
    auto isWord = [this](const Place &place) {
        const Line *one = line(place.row);
        return one && place.column < one->cells.size()
               && (one->cells[place.column].width == 0 || isInWord(lineText(*one, place.column, place.column + 1)));
    };
    Place from = placeAt(pos, false);
    if (!isWord(from)) {
        return QString();
    }
    Place to = from;
    for (int i = 0; i < longest; i++) {
        Place before{from.row, from.column - 1};
        if (from.column == 0 && line(from.row - 1) && line(from.row - 1)->goesOn) {
            before = {from.row - 1, mColumns - 1};
        }
        if (before.column < 0 || !isWord(before)) {
            break;
        }
        from = before;
    }
    for (int i = 0; i < longest; i++) {
        const bool isLast = to.column + 1 >= mColumns && line(to.row)->goesOn;
        const Place after = isLast ? Place{to.row + 1, 0} : Place{to.row, to.column + 1};
        if (!isWord(after)) {
            break;
        }
        to = after;
    }
    QString text;
    for (qint64 row = from.row; row <= to.row; row++) {
        text += lineText(*line(row), row == from.row ? from.column : 0, row == to.row ? to.column + 1 : mColumns);
    }
    static const QRegularExpression link(u"^(https?://\\S+|[^:]*[/.][^:]*(:\\d+){0,2})$"_s);
    while (text.endsWith(u'.') || text.endsWith(u':')) {
        text.chop(1);
    }
    return link.match(text).hasMatch() ? text : QString();
}

bool Terminal::viewportEvent(QEvent *event)
{
    // The clicks with the right button are for the program too
    if (event->type() == QEvent::ContextMenu && mMouse != VTERM_PROP_MOUSE_NONE
        && !(static_cast<QContextMenuEvent *>(event)->modifiers() & Qt::ShiftModifier)
        && static_cast<QContextMenuEvent *>(event)->reason() == QContextMenuEvent::Mouse) {
        return true;
    }
    return QAbstractScrollArea::viewportEvent(event);
}

void Terminal::contextMenuEvent(QContextMenuEvent *event)
{
    auto *menu = makeMenu(this);
    if (const QString link = linkAt(event->pos()); !link.isEmpty()) {
        menu->addAction(buttonText(tr("Open %1").arg(link.size() > 50 ? link.left(50) + u'…' : link)) + tr("\tCtrl+Click"),
                        this, [this, link]() { emit linkClicked(link); });
        menu->addSeparator();
    }
    menu->addAction(tr("Copy\tCtrl+Shift+C"), this, &Terminal::copy)->setEnabled(mSelectionStart < mSelectionEnd);
    menu->addAction(tr("Paste\tCtrl+Shift+V"), this, [this]() { paste(QGuiApplication::clipboard()->text()); });
    menu->addSeparator();
    menu->addAction(tr("Reset"), this, &Terminal::reset)->setToolTip(tr("When a program left it in a strange state"));
    menu->popup(event->globalPos());
}

// The names of files, for programs that work with them
void Terminal::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls() ? !mIsCopy : event->mimeData()->hasText()) { // The files are not on the other computer
        event->acceptProposedAction();
    }
}

void Terminal::dropEvent(QDropEvent *event)
{
    QStringList files;
    for (const QUrl &url : event->mimeData()->urls()) {
        if (url.isLocalFile()) {
            files.append(shellQuoted(url.toLocalFile()));
        }
    }
    paste(files.isEmpty() ? event->mimeData()->text() : files.join(u' ') + u' ');
    event->setDropAction(Qt::CopyAction);
    event->accept();
    setFocus();
}
