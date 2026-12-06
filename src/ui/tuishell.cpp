#include "tuishell.h"
#include <QScopedValueRollback>
#include <clocale>
#include <poll.h>
#include <unistd.h>
#include "context.h"
#include "minstall.h"
#include "ui_meinstall.h"
#include "qmessagebox.h"
#include "tuiform.h"
#include <ncurses.h>

using namespace Qt::Literals::StringLiterals;
using Wizard::Step;

TuiShell::TuiShell(MInstall &window, MProcess &proc) : WizardShell(window, proc)
{
    readTimer.setSingleShot(true);
    paintTimer.setSingleShot(true);
    advanceTimer.setSingleShot(true);
    connect(&readTimer, &QTimer::timeout, this, &TuiShell::readInput);
    connect(&paintTimer, &QTimer::timeout, this, [this] {
        renderCurrentPage();
        refresh();
    });
    connect(&advanceTimer, &QTimer::timeout, this, [this] {
        if (pendingAdvance && !inAction && !modal && !exitRequested) {
            pendingAdvance = false;
            runAction([this] { advance(); });
        }
    });
    spinner.setInterval(100);
    connect(&spinner, &QTimer::timeout, this, [this] {
        spinnerTick = (spinnerTick + 1) % 4;
        requestRepaint();
    });
    connect(this, &WizardShell::progressChanged, this, &TuiShell::requestRepaint);
    connect(ui::Context::instance(), &ui::Context::terminalModalChanged, this, &TuiShell::setModal);
}

void TuiShell::start(std::function<void()> startup)
{
    QTimer::singleShot(0, this, [this, startup = std::move(startup)] { runAction(startup); });
}

void TuiShell::runAction(const std::function<void()> &action)
{
    Q_ASSERT(!inAction);
    {
        QScopedValueRollback guard(inAction, true);
        action();
    }
    spinner.stop();
    if (pendingAdvance && !modal && !exitRequested) advanceTimer.start(0);
    requestRepaint();
}

void TuiShell::requestRepaint()
{
    if (!modal && !exitRequested && !paintTimer.isActive()) paintTimer.start(0);
}

void TuiShell::setModal(bool active)
{
    modal = active;
    if (input) input->setEnabled(!active && !exitRequested);
    if (active) {
        readTimer.stop();
        paintTimer.stop();
    } else {
        requestRepaint();
        if (input && !exitRequested) readTimer.start(0); // Drain any bytes already buffered by ncurses.
        if (pendingAdvance && !inAction && !exitRequested) advanceTimer.start(0);
    }
}

QWidget *TuiShell::createPage(int step, const ui::FormPage &page, const QtFactory &, const TuiFactory &tui)
{
    auto *form = tui ? tui() : new ui::TuiForm(page, this);
    forms.insert(step, form);
    const auto changed = [this, step] {
        if (wizard.getCurrentPage() == step) requestRepaint();
    };
    connect(form, &ui::TuiForm::repaintRequested, this, changed);
    if (page.document) connect(page.document, &ui::FormField::valueChanged, this, changed);
    for (auto *field : page.fields) {
        connect(field, &ui::FormField::valueChanged, this, changed);
        connect(field, &ui::FormField::enabledChanged, this, changed);
        connect(field, &ui::FormField::optionsChanged, this, changed);
        connect(field, &ui::FormField::rangeChanged, this, changed);
        connect(field, &ui::FormField::descriptionChanged, this, changed);
        connect(field, &ui::FormField::inputInvalidChanged, this, changed);
        connect(field, &ui::FormField::configErrorChanged, this, changed);
        connect(field, &ui::FormField::labelChanged, this, changed);
    }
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
    requestRepaint();
}

bool TuiShell::confirmRebootCountdown()
{
    ui::Context::TerminalModal dialog;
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

    QSocketNotifier notifier(STDIN_FILENO, QSocketNotifier::Read);
    input = &notifier;
    connect(input, &QSocketNotifier::activated, this, [this] {
        // Dispatch outside the notifier callback so nested process loops can service safe input.
        input->setEnabled(false);
        readTimer.start(0);
    });
    requestRepaint();
    const int result = qApp->exec();
    notifier.setEnabled(false);
    input = nullptr;
    readTimer.stop();
    paintTimer.stop();
    advanceTimer.stop();
    spinner.stop();
    endwin();
    return result;
}

void TuiShell::readInput()
{
    if (!input || modal || exitRequested) return;
    input->setEnabled(true);
    timeout(0);
    const int key = getch();
    timeout(-1); // Blocking dialogs own the terminal while dispatch runs.
    if (key == ERR) {
        pollfd terminal{STDIN_FILENO, POLLIN, 0};
        if (poll(&terminal, 1, 0) > 0 && (terminal.revents & (POLLHUP | POLLERR | POLLNVAL)))
            exitWizard(EXIT_FAILURE);
        return;
    }

    if (key == KEY_RESIZE) {
        clearok(stdscr, TRUE);
        requestRepaint();
    } else if (inAction) {
        // During installation the only interactive control is the restart checkbox.
        // Consume mouse events even on other pages to keep the ncurses queue in sync.
        if (key == KEY_MOUSE) {
            MEVENT event;
            if (getmouse(&event) == OK && wizard.getCurrentPage() == Step::TIPS)
                handleMouse(event.y, event.x, event.bstate);
        } else if (key == ' ' && wizard.getCurrentPage() == Step::TIPS) {
            forms.value(Step::TIPS)->handleKey(key);
        }
    } else {
        runAction([this, key] { dispatchKey(key); });
    }
    // Drain until ERR, yielding between keys for a newly focused editor or popup to paint.
    if (!exitRequested && !modal) readTimer.start(0);
}

void TuiShell::dispatchKey(int key)
{
    if (key == AltLeft || key == 16) {
        if (wizard.canGoBack()) handleInput(AltLeft);
    } else if (key == AltRight || key == 14) {
        if (wizard.canGoNext()) advance();
    } else if (key == KEY_MOUSE) {
        MEVENT event;
        if (getmouse(&event) != OK || !(event.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED))) return;
        if (event.y == LINES - 1 && event.x >= 0 && event.x <= 20) {
            if (wizard.canGoBack()) handleInput(AltLeft);
        } else if (event.y == LINES - 1 && event.x >= 22 && event.x <= 38) {
            if (wizard.canGoNext()) advance();
        } else {
            handleMouse(event.y, event.x, event.bstate);
        }
    } else {
        handleInput(key);
    }
}

void TuiShell::switchPage(int next, const QString &)
{
    pendingAdvance = false;
    advanceTimer.stop();
    if (next > Step::END) return;
    if (next == Step::TIPS) spinner.start();
    else spinner.stop();
    requestRepaint();
    gui->widgetStack->setCurrentIndex(next);
}

void TuiShell::deferAdvance(int step)
{
    pendingAdvance = step != Step::TIPS && step != Step::END;
    if (pendingAdvance && !inAction && !modal) advanceTimer.start(0);
}

void TuiShell::exitWizard(int code)
{
    exitRequested = true;
    if (input) input->setEnabled(false);
    WizardShell::exitWizard(code);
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
