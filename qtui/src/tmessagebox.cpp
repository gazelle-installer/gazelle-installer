#include "qtui/displaytext.h"
#include "qtui/tmessagebox.h"
#include <QCoreApplication>
#include <QList>
#include <QRegularExpression>
#include "qtui/terminalinput.h"

namespace qtui {

TMessageBox::TMessageBox(Widget *parent) noexcept
    : Widget(parent)
{
}

TMessageBox::~TMessageBox() = default;

void TMessageBox::drawBox(int y, int x, int height, int width) noexcept
{
    mvaddch(y, x, ACS_ULCORNER);
    mvaddch(y, x + width - 1, ACS_URCORNER);
    mvaddch(y + height - 1, x, ACS_LLCORNER);
    mvaddch(y + height - 1, x + width - 1, ACS_LRCORNER);

    for (int i = 1; i < width - 1; ++i) {
        mvaddch(y, x + i, ACS_HLINE);
        mvaddch(y + height - 1, x + i, ACS_HLINE);
    }

    for (int i = 1; i < height - 1; ++i) {
        mvaddch(y + i, x, ACS_VLINE);
        mvaddch(y + i, x + width - 1, ACS_VLINE);
    }
}

QString TMessageBox::getIconText() const noexcept
{
    switch (iconType) {
        case Critical: return "[!]";
        case Warning:  return "[*]";
        case Information: return "[i]";
        case Question: return "[?]";
        default: return "";
    }
}

QList<TMessageBox::StandardButton> TMessageBox::getButtonList() const noexcept
{
    QList<StandardButton> result;

    if (buttons & Ok) result.append(Ok);
    if (buttons & Yes) result.append(Yes);
    if (buttons & No) result.append(No);
    if (buttons & Cancel) result.append(Cancel);
    if (buttons & Save) result.append(Save);
    if (buttons & Discard) result.append(Discard);
    if (buttons & Close) result.append(Close);
    if (buttons & Abort) result.append(Abort);
    if (buttons & Retry) result.append(Retry);
    if (buttons & Ignore) result.append(Ignore);
    if (result.isEmpty()) result.append(Ok);

    return result;
}

QString TMessageBox::getButtonText(StandardButton button) const noexcept
{
    const char *source;
    switch (button) {
        case Ok: source = "OK"; break;
        case Yes: source = "&Yes"; break;
        case No: source = "&No"; break;
        case Cancel: source = "Cancel"; break;
        case Save: source = "Save"; break;
        case Discard: source = "Discard"; break;
        case Close: source = "Close"; break;
        case Abort: source = "Abort"; break;
        case Retry: source = "Retry"; break;
        case Ignore: source = "Ignore"; break;
        default: return {};
    }
    QString label = QCoreApplication::translate("QPlatformTheme", source);
    // Qt catalogs use both "&Yes" and suffixes such as "はい(&Y)". Keep escaped &&.
    static const QRegularExpression suffix(QStringLiteral(R"(\s*\(&[A-Za-z0-9]\)$)"));
    label.remove(suffix);
    for (qsizetype i = 0; (i = label.indexOf(u'&', i)) >= 0; ++i) label.remove(i, 1);
    return label;
}

void TMessageBox::render() noexcept
{
    if (!visible) return;
    buttonRects.clear();
    if (terminalTooSmall()) { drawSizeHint(); refresh(); return; }

    int maxY, maxX;
    getmaxyx(stdscr, maxY, maxX);

    QList<StandardButton> btnList = getButtonList();

    int width = 50;
    for (QStringView line : QStringView(messageText).tokenize(u'\n'))
        width = qMax(width, displayWidth(line) + 10);
    if (!titleText.isEmpty()) {
        width = qMax(width, displayWidth(titleText) + 6);
    }

    int buttonAreaWidth = 0;
    for (auto btn : btnList) {
        buttonAreaWidth += displayWidth(getButtonText(btn)) + 4;
    }
    buttonAreaWidth += (btnList.size() - 1) * 2;
    width = qMin(maxX - 4, qMax(width, buttonAreaWidth + 4));

    const QString iconText = getIconText();
    const int textInset = iconText.isEmpty() ? 2 : 7;
    const auto lines = displayWrapped(messageText, width - textInset - 2);
    const int height = qBound(10, int(lines.size()) + 6, maxY - 2);
    visibleLines = height - 6;
    const int lastStart = qMax(0, int(lines.size()) - visibleLines);
    firstLine = qBound(0, firstLine, lastStart);
    int startY = (maxY - height) / 2;
    int startX = (maxX - width) / 2;

    erase();

    drawBox(startY, startX, height, width);

    if (!titleText.isEmpty()) {
        attron(COLOR_PAIR(1) | A_BOLD);
        QString title = displayLeft(" " + titleText + " ", width - 2);
        mvprintw(startY, startX + (width - displayWidth(title)) / 2, "%s", title.toUtf8().constData());
        attroff(COLOR_PAIR(1) | A_BOLD);
    }

    int contentY = startY + 2;

    if (!iconText.isEmpty()) {
        int iconColor = 0;
        switch (iconType) {
            case Critical: iconColor = 3; break;
            case Warning: iconColor = 4; break;
            case Information: iconColor = 5; break;
            default: break;
        }

        if (iconColor > 0) {
            attron(COLOR_PAIR(iconColor) | A_BOLD);
        }
        mvprintw(contentY, startX + 2, "%s", iconText.toUtf8().constData());
        if (iconColor > 0) {
            attroff(COLOR_PAIR(iconColor) | A_BOLD);
        }
    }

    const int textStartX = startX + textInset;
    if (firstLine > 0) mvaddch(contentY - 1, textStartX, ACS_UARROW);
    for (int i = 0; i < visibleLines && firstLine + i < lines.size(); ++i)
        mvaddstr(contentY + i, textStartX, lines[firstLine + i].toUtf8().constData());
    if (firstLine < lastStart) mvaddch(contentY + visibleLines, textStartX, ACS_DARROW);

    int buttonY = startY + height - 3;
    const bool showAll = buttonAreaWidth <= width - 2;
    const int totalBtnWidth = showAll ? buttonAreaWidth : qMin(width - 2, displayWidth(getButtonText(btnList[selectedButton])) + 4);
    int btnStartX = startX + (width - totalBtnWidth) / 2;

    int currentX = btnStartX;
    buttonRects.resize(btnList.size());
    for (int i = 0; i < btnList.size(); ++i) {
        if (!showAll && i != selectedButton) continue;
        const QString btnText = "[ " + displayLeft(getButtonText(btnList[i]), width - 6) + " ]";

        if (i == selectedButton) {
            attron(COLOR_PAIR(2) | A_BOLD);
        }

        mvprintw(buttonY, currentX, "%s", btnText.toUtf8().constData());

        if (i == selectedButton) {
            attroff(COLOR_PAIR(2) | A_BOLD);
        }

        const int buttonWidth = displayWidth(btnText);
        buttonRects[i] = {currentX, buttonY, buttonWidth, 1};
        currentX += buttonWidth + 2;
    }

    refresh();
}

TMessageBox::StandardButton TMessageBox::exec() noexcept
{
    // Check if ncurses is already initialized
    bool needsInit = (stdscr == nullptr);

    if (needsInit) {
        // Initialize ncurses for standalone message box
        initscr();
        initColors();
        cbreak();
        noecho();
        meta(stdscr, TRUE);
        keypad(stdscr, TRUE);
        mousemask(ALL_MOUSE_EVENTS, nullptr);
        curs_set(0);
    }

    firstLine = 0;
    show();

    QList<StandardButton> btnList = getButtonList();

    if (defaultBtn != NoButton) {
        for (int i = 0; i < btnList.size(); ++i) {
            if (btnList[i] == defaultBtn) {
                selectedButton = i;
                break;
            }
        }
    }

    bool done = false;
    result = NoButton;

    while (!done) {
        render();

        const int ch = readModalKey(stdscr);

        if (ch == KEY_RESIZE) { clearok(stdscr, TRUE); continue; }
        if (terminalTooSmall() && ch != 27) continue;
        if (ch == 27) {
            if (escapeBtn != NoButton) {
                result = escapeBtn;
            } else {
                result = btnList.isEmpty() ? NoButton : btnList.last();
            }
            done = true;
        } else if (ch == '\n' || ch == KEY_ENTER || ch == ' ') {
            result = btnList[selectedButton];
            done = true;
        } else if (ch == KEY_UP || ch == KEY_DOWN) {
            firstLine += ch == KEY_UP ? -1 : 1;
        } else if (ch == KEY_PPAGE || ch == KEY_NPAGE) {
            firstLine += ch == KEY_PPAGE ? -visibleLines : visibleLines;
        } else if (ch == KEY_LEFT) {
            selectedButton = (selectedButton - 1 + btnList.size()) % btnList.size();
        } else if (ch == KEY_RIGHT || ch == '\t') {
            selectedButton = (selectedButton + 1) % btnList.size();
        } else if (ch == KEY_MOUSE) {
            MEVENT event;
            if (getmouse(&event) == OK) {
                if (event.bstate & BUTTON4_PRESSED) {
                    --firstLine;
#ifdef BUTTON5_PRESSED
                } else if (event.bstate & BUTTON5_PRESSED) {
                    ++firstLine;
#endif
                } else if (event.bstate & BUTTON1_CLICKED) {
                    for (int i = 0; i < buttonRects.size(); ++i) {
                        if (buttonRects[i].contains(event.x, event.y)) {
                            result = btnList[i];
                            done = true;
                            break;
                        }
                    }
                }
            }
        }
    }

    hide();
    clear();
    refresh();

    // Clean up ncurses if we initialized it
    if (needsInit) {
        endwin();
    }

    return result;
}

TMessageBox::StandardButton TMessageBox::critical(Widget *parent, const QString &title,
                                                 const QString &text,
                                                 StandardButtons buttons,
                                                 StandardButton defaultButton) noexcept
{
    TMessageBox box(parent);
    box.setIcon(Critical);
    box.setWindowTitle(title);
    box.setText(text);
    box.setStandardButtons(buttons);
    if (defaultButton != NoButton) {
        box.setDefaultButton(defaultButton);
    }
    return box.exec();
}

TMessageBox::StandardButton TMessageBox::warning(Widget *parent, const QString &title,
                                               const QString &text,
                                               StandardButtons buttons,
                                               StandardButton defaultButton) noexcept
{
    TMessageBox box(parent);
    box.setIcon(Warning);
    box.setWindowTitle(title);
    box.setText(text);
    box.setStandardButtons(buttons);
    if (defaultButton != NoButton) {
        box.setDefaultButton(defaultButton);
    }
    return box.exec();
}

TMessageBox::StandardButton TMessageBox::information(Widget *parent, const QString &title,
                                                   const QString &text,
                                                   StandardButtons buttons,
                                                   StandardButton defaultButton) noexcept
{
    TMessageBox box(parent);
    box.setIcon(Information);
    box.setWindowTitle(title);
    box.setText(text);
    box.setStandardButtons(buttons);
    if (defaultButton != NoButton) {
        box.setDefaultButton(defaultButton);
    }
    return box.exec();
}

} // namespace qtui
