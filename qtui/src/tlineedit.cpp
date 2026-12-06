#include "qtui/displaytext.h"
#include "qtui/tlineedit.h"
#include <QTextBoundaryFinder>
#include <ncurses.h>

namespace qtui {

TLineEdit::TLineEdit(const QString &text, Widget *parent) noexcept
    : Widget(parent), editText(text), cursorPos(text.length())
{
}

TLineEdit::~TLineEdit() = default;

void TLineEdit::setText(const QString &text) noexcept
{
    if (editText != text) {
        editText = text;
        cursorPos = text.length();
        displayOffset = 0;
        adjustOffset();
        emit textChanged(editText);
    }
}

void TLineEdit::clear() noexcept
{
    setText(QString());
}

QString TLineEdit::getDisplayText() const noexcept
{
    if (echoMode == NoEcho) {
        return QString();
    } else if (echoMode == Password || echoMode == PasswordEchoOnEdit) {
        return QString(editText.length(), '*');
    }
    return editText;
}

void TLineEdit::setWidth(int width) noexcept
{
    if (width > displayWidth) displayOffset = 0;
    displayWidth = qMax(1, width);
}

void TLineEdit::adjustOffset() noexcept
{
    const QString display = getDisplayText();
    if (cursorPos < displayOffset) displayOffset = cursorPos;
    if (display.isEmpty()) { displayOffset = 0; return; }
    const auto prefix = QStringView(display).left(cursorPos);
    if (qtui::displayWidth(prefix.sliced(displayOffset)) < displayWidth) return;

    QTextBoundaryFinder boundary(QTextBoundaryFinder::Grapheme, editText);
    boundary.setPosition(cursorPos);
    int columns = 0;
    displayOffset = cursorPos;
    for (int previous; (previous = boundary.toPreviousBoundary()) >= 0; ) {
        columns += qtui::displayWidth(prefix.sliced(previous, displayOffset - previous));
        if (columns >= displayWidth) break; // Reserve a cell for the cursor.
        displayOffset = previous;
    }
}

void TLineEdit::moveCursorLeft() noexcept
{
    if (!cursorPos) return;
    QTextBoundaryFinder boundary(QTextBoundaryFinder::Grapheme, editText);
    boundary.setPosition(cursorPos);
    cursorPos = boundary.toPreviousBoundary();
    adjustOffset();
}

void TLineEdit::moveCursorRight() noexcept
{
    if (cursorPos == editText.size()) return;
    QTextBoundaryFinder boundary(QTextBoundaryFinder::Grapheme, editText);
    boundary.setPosition(cursorPos);
    cursorPos = boundary.toNextBoundary();
    adjustOffset();
}

void TLineEdit::moveCursorHome() noexcept
{
    cursorPos = 0;
    adjustOffset();
}

void TLineEdit::moveCursorEnd() noexcept
{
    cursorPos = editText.length();
    adjustOffset();
}

void TLineEdit::insertChar(QChar ch) noexcept
{
    if (editText.length() >= maxLen) return;
    
    editText.insert(cursorPos, ch);
    cursorPos++;
    adjustOffset();
    emit textChanged(editText);
    emit textEdited(editText);
}

void TLineEdit::deleteChar() noexcept
{
    if (cursorPos < editText.length()) {
        QTextBoundaryFinder boundary(QTextBoundaryFinder::Grapheme, editText);
        boundary.setPosition(cursorPos);
        editText.remove(cursorPos, boundary.toNextBoundary() - cursorPos);
        emit textChanged(editText);
        emit textEdited(editText);
    }
}

void TLineEdit::backspace() noexcept
{
    if (cursorPos > 0) {
        const int end = cursorPos;
        moveCursorLeft();
        editText.remove(cursorPos, end - cursorPos);
        adjustOffset();
        emit textChanged(editText);
        emit textEdited(editText);
    }
}

void TLineEdit::render() noexcept
{
    if (!visible) return;

    if (!enabled) {
        attron(A_DIM);
    }

    if (focused && enabled) {
        attron(COLOR_PAIR(2));
    }

    adjustOffset();
    const QString display = getDisplayText();
    const bool hint = display.isEmpty() && !focused;
    const QString visible = displayLeft(hint ? QStringView(placeholder) : QStringView(display).sliced(displayOffset), displayWidth);
    mvaddch(row, col, '[');
    if (hint) attron(A_DIM);
    mvhline(row, col + 1, ' ', displayWidth);
    mvaddstr(row, col + 1, visible.toUtf8().constData());
    if (hint && enabled) attroff(A_DIM);
    mvaddch(row, col + displayWidth + 1, ']');

    if (focused && enabled) showCursor();
    else curs_set(0);

    if (focused && enabled) {
        attroff(COLOR_PAIR(2));
    }

    if (!enabled) {
        attroff(A_DIM);
    }
}

bool TLineEdit::handleMouse(int mouseY, int mouseX) noexcept
{
    if (!enabled || !visible) return false;
    
    if (mouseY == row && mouseX >= col + 1 && mouseX < col + displayWidth + 1) {
        const QString display = getDisplayText();
        if (display.isEmpty()) return true;
        QTextBoundaryFinder boundary(QTextBoundaryFinder::Grapheme, editText);
        boundary.setPosition(displayOffset);
        cursorPos = displayOffset;
        int available = mouseX - col - 1;
        for (int end; (end = boundary.toNextBoundary()) >= 0; ) {
            const int width = qtui::displayWidth(QStringView(display).sliced(cursorPos, end - cursorPos));
            if (width > available) break;
            cursorPos = end;
            available -= width;
        }
        return true;
    }
    return false;
}

bool TLineEdit::handleKey(int key) noexcept
{
    if (!enabled || !visible || !focused) return false;

    switch (key) {
        case KEY_LEFT:
            moveCursorLeft();
            return true;
            
        case KEY_RIGHT:
            moveCursorRight();
            return true;
            
        case KEY_HOME:
            moveCursorHome();
            return true;
            
        case KEY_END:
            moveCursorEnd();
            return true;
            
        case KEY_BACKSPACE:
        case 127:
        case 8:
            backspace();
            return true;
            
        case KEY_DC:
            deleteChar();
            return true;
            
        case '\n':
        case KEY_ENTER:
            emit returnPressed();
            emit editingFinished();
            return true;
            
        default:
            if (key >= 32 && key < 127) {
                insertChar(QChar(key));
                return true;
            }
            break;
    }
    
    return false;
}

void TLineEdit::showCursor() noexcept
{
    if (focused && enabled && visible) {
        const QString display = getDisplayText();
        const int visualCursor = display.isEmpty() ? 0
            : qtui::displayWidth(QStringView(display).sliced(displayOffset, cursorPos - displayOffset));
        move(row, col + 1 + visualCursor);
        curs_set(1);
    }
}

} // namespace qtui
