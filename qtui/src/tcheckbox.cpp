#include "qtui/displaytext.h"
#include "qtui/tcheckbox.h"
#include <ncurses.h>

namespace qtui {

TCheckBox::TCheckBox(const QString &text, Widget *parent) noexcept
    : Widget(parent), labelText(text)
{
}

TCheckBox::~TCheckBox() = default;

void TCheckBox::setChecked(bool checked) noexcept
{
    if (this->checked != checked) {
        this->checked = checked;
        emit toggled(checked);
        emit stateChanged(checked ? 2 : 0);
    }
}

void TCheckBox::toggle() noexcept
{
    setChecked(!checked);
    emit clicked();
}

void TCheckBox::render() noexcept
{
    if (!visible) return;
    
    if (focused) {
        attron(COLOR_PAIR(2));
    }
    
    QString checkMark = checked ? "[X]" : "[ ]";
    mvprintw(row, col, "%s %s", checkMark.toUtf8().constData(), 
             displayLeft(labelText, COLS - col - 4).toUtf8().constData());
    
    if (focused) {
        attroff(COLOR_PAIR(2));
    }
}

bool TCheckBox::handleMouse(int mouseY, int mouseX) noexcept
{
    if (!enabled || !visible) return false;
    
    int textLen = 4 + displayWidth(labelText);
    if (mouseY == row && mouseX >= col && mouseX < col + textLen) {
        toggle();
        return true;
    }
    return false;
}

bool TCheckBox::handleKey(int key) noexcept
{
    if (!enabled || !visible || !focused) return false;
    
    if (key == ' ' || key == '\n' || key == KEY_ENTER) {
        toggle();
        return true;
    }
    return false;
}

} // namespace qtui
