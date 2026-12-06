#include "qtui/displaytext.h"
#include <QList>
#include <cwchar>
#include <ncurses.h>

namespace qtui {

int displayWidth(QStringView text)
{
    int columns = 0;
    for (char32_t c : text.toUcs4()) columns += qMax(0, wcwidth(c));
    return columns;
}

QString displayLeft(QStringView text, int columns)
{
    QString visible;
    for (char32_t c : text.toUcs4()) {
        const int width = wcwidth(c);
        if (c == 0 || width < 0) continue;
        if (width > columns) break;
        visible.append(QChar::fromUcs4(c));
        columns -= width;
    }
    return visible;
}

QString displayElided(QStringView text, int columns)
{
    if (displayWidth(text) <= columns) return displayLeft(text, columns);
    if (columns < 3) return displayLeft(u"...", columns);
    return displayLeft(text, columns - 3) + QStringLiteral("...");
}

bool terminalTooSmall()
{
    // Allow room for the partition table, unlock controls, and footer.
    return COLS < 60 || LINES < 16;
}

void drawSizeHint()
{
    erase();
    curs_set(0);
    mvaddstr(0, 0, displayLeft(u"Terminal too small (need 60 x 16)", COLS - 1).toUtf8().constData());
}

} // namespace qtui
