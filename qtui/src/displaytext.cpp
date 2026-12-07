#include "qtui/displaytext.h"
#include <QCoreApplication>
#include <QList>
#include <QTextBoundaryFinder>
#include <cwchar>
#include <ncurses.h>

namespace qtui {

int graphemeCount(QStringView text)
{
    QTextBoundaryFinder boundary(QTextBoundaryFinder::Grapheme, text);
    int count = 0;
    while (boundary.toNextBoundary() >= 0) ++count;
    return count;
}

static int characterWidth(char32_t character)
{
    const int width = wcwidth(character);
    return width < 0 && QChar::isPrint(character) ? 1 : width;
}

int displayWidth(QStringView text)
{
    int columns = 0;
    for (char32_t c : text.toUcs4()) columns += qMax(0, characterWidth(c));
    return columns;
}

QString displayLeft(QStringView text, int columns)
{
    QString visible;
    for (char32_t c : text.toUcs4()) {
        const int width = characterWidth(c);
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

QStringList displayWrapped(QStringView text, int columns)
{
    QStringList lines;
    for (QStringView paragraph : text.tokenize(u'\n')) {
        if (columns <= 0) {
            lines.append(QString());
            continue;
        }
        const auto chars = paragraph.toUcs4();
        qsizetype start = 0;
        do {
            QString line;
            qsizetype end = start, nextWord = start, beforeSpace = 0;
            int used = 0;
            for (; end < chars.size(); ++end) {
                const char32_t c = chars[end] == U'\t' ? U' ' : chars[end];
                const int cells = characterWidth(c);
                if (!c || cells < 0) continue;
                if (c == U' ' && used > 0) {
                    nextWord = end + 1;
                    beforeSpace = line.size();
                }
                // A glyph wider than the line gets a line to itself, including its combining marks.
                if (cells > 0 && used > 0 && cells > columns - used) break;
                line.append(QChar::fromUcs4(c));
                used += cells;
            }
            if (end < chars.size() && nextWord > start) {
                line.truncate(beforeSpace);
                start = nextWord;
            } else {
                start = end;
            }
            lines.append(line);
        } while (start < chars.size());
    }
    return lines;
}

void initColors()
{
    if (!has_colors() || start_color() == ERR) return;
    init_pair(1, COLOR_WHITE, COLOR_BLUE);
    init_pair(2, COLOR_BLACK, COLOR_WHITE);
    init_pair(3, COLOR_YELLOW, COLOR_BLUE);
    init_pair(4, COLOR_YELLOW, COLOR_BLUE);
    init_pair(5, COLOR_CYAN, COLOR_BLUE);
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
    const QString hint = QCoreApplication::translate("qtui", "Terminal too small (need 60 x 16)");
    mvaddstr(0, 0, displayLeft(hint, COLS - 1).toUtf8().constData());
}

} // namespace qtui
