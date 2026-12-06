#include "tuishell.h"
#include <chrono>
#include <clocale>
#include <thread>
#include "minstall.h"
#include "ui_meinstall.h"
#include "qmessagebox.h"
#include "tuiform.h"
#include <ncurses.h>

using namespace Qt::Literals::StringLiterals;
using Wizard::Step;

TuiShell::TuiShell(MInstall &window, MProcess &proc) : WizardShell(window, proc)
{
    proc.setProgressCallback([this] { pollProgress(); });
}

void TuiShell::pollProgress()
{
    if (wizard.getCurrentPage() != Step::TIPS) return;
    ++spinnerTick;
    renderCurrentPage();
    refresh();

    // Poll for non-blocking input during installation
    // This allows the reboot checkbox to be toggled while installing
    timeout(0);  // Non-blocking getch
    int ch = getch();
    if (ch != ERR) {
        if (ch == KEY_MOUSE) {
            MEVENT event;
            if (getmouse(&event) == OK) {
                handleMouse(event.y, event.x, event.bstate);
            }
        } else {
            handleInput(ch);
        }
        renderCurrentPage();
        refresh();
    }
    timeout(-1);  // Restore blocking mode
}

QWidget *TuiShell::createPage(int step, const ui::FormPage &page, const QtFactory &, const TuiFactory &tui)
{
    auto *form = tui ? tui() : new ui::TuiForm(page, this);
    forms.insert(step, form);
    connect(form, &ui::TuiForm::repaintRequested, this, [this, step] {
        if (wizard.getCurrentPage() == step) {
            renderCurrentPage();
            refresh();
        }
    });
    return new QWidget(gui->widgetStack);
}

void TuiShell::showError(int step, const ui::FormError &error) { forms[step]->showError(error); }
void TuiShell::leave(int step) { if (auto *form = forms.value(step)) form->leave(); }

void TuiShell::configError(const QString &path)
{
    ui::QMessageBox::critical(nullptr, MInstall::tr("Error"),
        MInstall::tr("Invalid settings found in configuration file (%1).\nPlease review marked fields as you encounter them.").arg(path));
}

void TuiShell::setScanning(bool)
{
    renderCurrentPage();
    refresh();
}

bool TuiShell::confirmRebootCountdown()
{
    constexpr int countdownSeconds = 5;
    int maxY = 0, maxX = 0;
    getmaxyx(stdscr, maxY, maxX);
    bool cancelled = false;
    timeout(100); // 100 ms polling

    for (int remaining = countdownSeconds; remaining > 0 && !cancelled; --remaining) {
        for (int tick = 0; tick < 10 && !cancelled; ++tick) {
            clear();
            const QString header = MInstall::tr("Installation successful");
            const QString title = MInstall::tr("Restarting");
            const QString msg = MInstall::tr("The system will restart in %n second(s)...", "", remaining);
            const QString btn = MInstall::tr("[ Cancel Restart ]");
            const QString hint = MInstall::tr("Press C or Esc to cancel");

            attron(A_BOLD);
            mvprintw(maxY / 2 - 5, qMax(0, int(maxX -header.length()) / 2),
                "%s", header.toUtf8().constData());
            attroff(A_BOLD);
            mvprintw(maxY / 2 - 3, qMax(0, int(maxX -title.length()) / 2),
                "%s", title.toUtf8().constData());
            mvprintw(maxY / 2 - 1, qMax(0, int(maxX -msg.length()) / 2),
                "%s", msg.toUtf8().constData());
            attron(A_REVERSE);
            mvprintw(maxY / 2 + 1, qMax(0, int(maxX -btn.length()) / 2),
                "%s", btn.toUtf8().constData());
            attroff(A_REVERSE);
            mvprintw(maxY / 2 + 3, qMax(0, int(maxX -hint.length()) / 2),
                "%s", hint.toUtf8().constData());
            refresh();

            int ch = getch();
            if (ch == 'c' || ch == 'C' || ch == 27 /*Esc*/) {
                cancelled = true;
            } else if (ch == KEY_MOUSE) {
                MEVENT event;
                if (getmouse(&event) == OK
                    && (event.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED))
                    && event.y == maxY / 2 + 1) {
                    cancelled = true;
                }
            }
        }
    }

    timeout(-1);
    clear();
    refresh();
    return !cancelled;
}

void TuiShell::initializeTerminal()
{
    std::setlocale(LC_ALL, "");
    initscr();
    start_color();
    cbreak();
    noecho();
    keypad(stdscr, TRUE);
    set_escdelay(25);
    // Register Alt+Arrow key sequences as custom key codes
    define_key("\033[1;3D", AltLeft);
    define_key("\033[1;3C", AltRight);
    curs_set(0);
}

int TuiShell::run()
{
    mousemask(ALL_MOUSE_EVENTS | REPORT_MOUSE_POSITION, nullptr);
    init_pair(1, COLOR_WHITE, COLOR_BLUE);
    init_pair(2, COLOR_BLACK, COLOR_WHITE);
    init_pair(3, COLOR_YELLOW, COLOR_BLUE);

    while (!exitRequested) {
        renderCurrentPage();
        refresh();

        if (processDeferredActions()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            continue;
        }

        timeout(-1);
        int ch = getch();

        if (ch == 27) {
            // Standalone Esc - let the page handle it (close popups, exit fields, etc.)
            handleInput(27);
        } else if (ch == AltLeft) {
            if (wizard.canGoBack()) {
                handleInput(AltLeft);
            }
        } else if (ch == AltRight) {
            if (wizard.canGoNext()) {
                advance();
            }
        } else if (ch == KEY_MOUSE) {
            MEVENT event;
            if (getmouse(&event) == OK) {
                // Check if click was on Previous or Next buttons in footer
                int maxY, maxX;
                getmaxyx(stdscr, maxY, maxX);
                (void)maxX;

                if (event.y == maxY - 1 && (event.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED))) {
                    // Previous button is at columns 0-20: "[ Previous (Ctrl-P) ]"
                    if (event.x >= 0 && event.x <= 20) {
                        if (wizard.canGoBack()) {
                            handleInput(AltLeft);
                        }
                    }
                    // Next button is at columns 22-38: "[ Next (Ctrl-N) ]"
                    else if (event.x >= 22 && event.x <= 38) {
                        if (wizard.canGoNext()) {
                            advance();
                        }
                    }
                    // If not on buttons, pass to page-specific mouse handler
                    else {
                        handleMouse(event.y, event.x, event.bstate);
                    }
                } else {
                    // Not in footer, pass to page-specific mouse handler
                    handleMouse(event.y, event.x, event.bstate);
                }
            }
        } else if (ch == 16) {
            // Ctrl-P = Previous
            if (wizard.canGoBack()) {
                handleInput(AltLeft);
            }
        } else if (ch == 14) {
            // Ctrl-N = Next
            if (wizard.canGoNext()) {
                advance();
            }
        } else {
            handleInput(ch);
        }
    }

    endwin();
    return exitCode;
}

void TuiShell::switchPage(int next, const QString &)
{
    if (next > Step::END) return;
    gui->widgetStack->setCurrentIndex(next);
    renderCurrentPage();
    refresh();
}

void TuiShell::deferAdvance(int step)
{
    if (step != Step::TIPS && step != Step::END && deferredPage < 0) deferredPage = step + 1;
}

void TuiShell::exitWizard(int code)
{
    exitRequested = true;
    exitCode = code;
    WizardShell::exitWizard(code);
}

bool TuiShell::processDeferredActions()
{
    if (deferredPage >= 0) {
        const int target = deferredPage;
        deferredPage = -1;
        wizard.gotoPage(target);
        return true;
    }
    return false;
}

void TuiShell::renderProgressBar()
{
    // Progress bar + status on same line
    const int barWidth = 40;
    const int maxVal = gui->progInstall->maximum() > 0 ? gui->progInstall->maximum() : 100;
    const int value = qBound(0, gui->progInstall->value(), maxVal);
    const int filled = (value * barWidth) / maxVal;
    const int percent = (value * 100) / maxVal;

    QString status = gui->progInstall->format();
    if (status.contains("%p"_L1)) {
        status.replace("%p"_L1, QString::number(percent));
    }
    if (status.isEmpty()) {
        status = MInstall::tr("Installing...");
    }

    // Add spinner inside the progress bar between filled and empty portions
    const char spinnerChars[] = "|/-\\";
    const char spin = spinnerChars[spinnerTick % 4];

    QString bar = "["_L1 + QString(filled, '#') + spin + QString(barWidth - filled, ' ') + "]"_L1;

    const QString line = QString("%1 %2").arg(bar, status);
    mvaddstr(3, 2, line.left(qMax(0, COLS - 3)).toUtf8().constData());
}

void TuiShell::renderCurrentPage()
{
    const int step = wizard.getCurrentPage();
    auto *form = forms.value(step);
    if (!form) return;
    erase();
    const auto name = qApp->applicationDisplayName().toUtf8();
    if (wizard.canGoBack()) {
        mvprintw(0, 0, "%s (TUI Mode) - Press Ctrl-C to quit (Ctrl-P = Back, Ctrl-N = Next)", name.constData());
    } else {
        attron(COLOR_PAIR(2));
        mvprintw(0, 0, "%s (TUI Mode) - Press Ctrl-C to quit", name.constData());
        attroff(COLOR_PAIR(2));
        attron(A_DIM);
        printw(" (Back unavailable)");
        attroff(A_DIM);
    }
    mvaddstr(1, 0, "========================================================");
    mvaddstr(2, 2, form->pageTitle().toUtf8().constData());
    if (step == Step::TIPS) renderProgressBar();

    if (step == Step::TIPS) {
        mvaddstr(LINES - 1, 0, "Installation in progress - please wait");
    } else if (step != Step::END) {
        move(LINES - 1, 0);
        if (!wizard.canGoBack()) attron(A_DIM);
        addstr("[ Previous (Ctrl-P) ]");
        attroff(A_DIM);
        addch(' ');
        if (!wizard.canGoNext()) attron(A_DIM);
        addstr("[ Next (Ctrl-N) ]");
        attroff(A_DIM);
        addstr(" | SPACE: Toggle | Ctrl-C: Quit");
    }

    const auto footer = form->footer();
    const int firstHint = LINES - 1 - int(footer.size());
    int row = firstHint;
    for (const auto &line : footer) {
        if (row >= 3 && COLS > 3) {
            move(row, 2);
            for (const auto &hint : line) {
                if (!hint.enabled) attron(A_DIM);
                addnstr(hint.text.toUtf8().constData(), qMax(0, COLS - getcurx(stdscr) - 1));
                if (!hint.enabled) attroff(A_DIM);
            }
        }
        ++row;
    }
    form->render(firstHint - 1);
}

void TuiShell::advance()
{
    wizard.gotoPage(wizard.getCurrentPage() + 1);
}

void TuiShell::handleInput(int key)
{
    // Handle input based on current page
    if (auto *form = forms.value(wizard.getCurrentPage())) {
        if ((key != AltLeft || form->popupOpen()) && form->handleControlKey(key)) return;
        if ((key == AltLeft || (key == KEY_BACKSPACE && !form->editingText())) && !wizard.canGoBack()) return;
        if (wizard.getCurrentPage() == Step::TIPS && (key == '\n' || key == KEY_ENTER)) return;
        if ((wizard.getCurrentPage() == Step::SPLASH || wizard.getCurrentPage() == Step::TERMS) && key == ' ') key = '\n';
        if (key == AltLeft || (key == KEY_BACKSPACE && !form->editingText())) {
            wizard.gotoPage(wizard.getCurrentPage() - 1);
        } else if (key == '\n' || key == KEY_ENTER) {
            wizard.gotoPage(wizard.getCurrentPage() + 1);
        } else {
            form->handleKey(key);
        }
        return;
    }
}

void TuiShell::handleMouse(int mouseY, int mouseX, int mouseState)
{
    if (!(mouseState & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED))) {
        return;
    }

    if (auto *form = forms.value(wizard.getCurrentPage())) {
        form->handleMouse(mouseY, mouseX, mouseState);
        return;
    }
}
