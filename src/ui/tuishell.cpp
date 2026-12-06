#include "tuishell.h"
#include <QDeadlineTimer>
#include <QScopedValueRollback>
#include <clocale>
#include <csignal>
#include <sys/eventfd.h>
#include <unistd.h>
#include "context.h"
#include "minstall.h"
#include "ui_meinstall.h"
#include "qmessagebox.h"
#include "qtui/displaytext.h"
#include "tuiform.h"
#include "qtui/terminalinput.h"

using namespace Qt::Literals::StringLiterals;
using Wizard::Step;

namespace {
// SIGWINCH wakes a blocking wget_wch, but does not make stdin readable. Preserve
// ncurses' handler (also used by modal dialogs) and wake the Qt dispatcher.
volatile sig_atomic_t resizeFd = -1;
struct sigaction cursesResizeHandler;

void terminalResized(int signal, siginfo_t *info, void *context)
{
    const int savedErrno = errno;
    if (cursesResizeHandler.sa_handler != SIG_DFL && cursesResizeHandler.sa_handler != SIG_IGN) {
        if (cursesResizeHandler.sa_flags & SA_SIGINFO) cursesResizeHandler.sa_sigaction(signal, info, context);
        else cursesResizeHandler.sa_handler(signal);
    }
    const uint64_t one = 1;
    if (resizeFd >= 0) (void)write(resizeFd, &one, sizeof(one));
    errno = savedErrno;
}
}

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
    if (exitRequested) { WizardShell::exitWizard(exitCode); return; }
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
    if (input) input->setEnabled(!active && !exitRequested && !terminating);
    if (active) {
        readTimer.stop();
        paintTimer.stop();
    } else {
        if (input && qtui::terminalClosePending()) { requestClose(false); return; }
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
    const QDeadlineTimer deadline(5000, Qt::PreciseTimer);
    int displayedSeconds = 0;
    bool cancelled = false;

    while (!cancelled) {
        const int timeLeft = deadline.remainingTime();
        if (timeLeft == 0) break;
        const int remaining = (timeLeft + 999) / 1000;
        const int middle = LINES / 2;
        if (remaining != displayedSeconds) {
            if (qtui::terminalTooSmall()) {
                qtui::drawSizeHint();
            } else {
                erase();
                const auto center = [](int row, const QString &text) {
                    const QString line = qtui::displayLeft(text, COLS - 2);
                    mvaddstr(row, (COLS - qtui::displayWidth(line)) / 2, line.toUtf8().constData());
                };
                attron(A_BOLD);
                center(middle - 5, MInstall::tr("Installation successful"));
                attroff(A_BOLD);
                center(middle - 3, MInstall::tr("Restarting"));
                center(middle - 1, MInstall::tr("The system will restart in %n second(s)...", "", remaining));
                attron(A_REVERSE);
                center(middle + 1, MInstall::tr("[ Cancel Restart ]"));
                attroff(A_REVERSE);
                center(middle + 3, MInstall::tr("Press C or Esc to cancel"));
            }
            refresh();
            displayedSeconds = remaining;
        }

        const int nextChangeIn = qMax(0, int(deadline.remainingTime()) - (remaining - 1) * 1000);
        const int ch = qtui::readModalKey(stdscr, nextChangeIn);
        if (ch == KEY_RESIZE) {
            clearok(stdscr, TRUE);
            displayedSeconds = 0;
        } else if (ch == 'c' || ch == 'C' || ch == 3 || ch == 27 /*Esc*/) {
            cancelled = true;
        } else if (ch == KEY_MOUSE) {
            MEVENT event;
            if (getmouse(&event) == OK
                && (event.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED))
                && !qtui::terminalTooSmall() && event.y == middle + 1) {
                cancelled = true;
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
    raw();
    noecho();
    meta(stdscr, TRUE);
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

    qtui::TerminalCloseSignals closeSignals;
    if (closeSignals.fd() < 0) { endwin(); return EXIT_FAILURE; }
    QSocketNotifier terminate(closeSignals.fd(), QSocketNotifier::Read);
    connect(&terminate, &QSocketNotifier::activated, this, [this, &terminate] {
        terminate.setEnabled(false);
        requestClose(false);
    });

    const int wakeup = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (wakeup < 0) { endwin(); return EXIT_FAILURE; }
    if (sigaction(SIGWINCH, nullptr, &cursesResizeHandler) < 0) {
        close(wakeup);
        endwin();
        return EXIT_FAILURE;
    }
    struct sigaction action = cursesResizeHandler;
    action.sa_sigaction = terminalResized;
    action.sa_flags |= SA_SIGINFO;
    resizeFd = wakeup;
    if (sigaction(SIGWINCH, &action, nullptr) < 0) {
        resizeFd = -1;
        close(wakeup);
        endwin();
        return EXIT_FAILURE;
    }
    QSocketNotifier resize(wakeup, QSocketNotifier::Read);
    connect(&resize, &QSocketNotifier::activated, this, [this, wakeup] {
        uint64_t count;
        if (read(wakeup, &count, sizeof(count)) > 0 && !modal && !exitRequested)
            readTimer.start(0); // wget_wch delivers KEY_RESIZE even without keyboard input.
    });

    QSocketNotifier notifier(STDIN_FILENO, QSocketNotifier::Read);
    input = &notifier;
    connect(input, &QSocketNotifier::activated, this, [this] {
        // Dispatch outside the notifier callback so nested process loops can service safe input.
        input->setEnabled(false);
        readTimer.start(0);
    });
    requestRepaint();
    const int result = qApp->exec();
    terminate.setEnabled(false);
    resize.setEnabled(false);
    sigaction(SIGWINCH, &cursesResizeHandler, nullptr);
    resizeFd = -1;
    close(wakeup);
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
    if (!input || modal || exitRequested || terminating) return;
    input->setEnabled(true);
    timeout(0);
    const int key = qtui::readKey(stdscr);
    timeout(-1); // Blocking dialogs own the terminal while dispatch runs.
    if (qtui::terminalClosePending()) { requestClose(false); return; }
    if (key == ERR) return;

    if (key == 3) {
        requestClose(true);
    } else if (key == KEY_RESIZE) {
        previousButton = nextButton = {};
        clearok(stdscr, TRUE);
        requestRepaint();
    } else if (qtui::terminalTooSmall()) {
        if (key == KEY_MOUSE) { MEVENT event; getmouse(&event); }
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
        runAction([this, key] { handleInput(key); });
    }
    // Drain until ERR, yielding between keys for a newly focused editor or popup to paint.
    if (!exitRequested && !terminating && !modal) readTimer.start(0);
}

void TuiShell::requestClose(bool interactive)
{
    if (exitRequested || terminating || (interactive && handlingClose)) return;
    if (!interactive) {
        terminating = true;
        if (input) input->setEnabled(false);
        readTimer.stop();
        advanceTimer.stop();
    }
    const auto close = [this, interactive] {
        QScopedValueRollback closing(handlingClose, true);
        if (wizard.requestClose(interactive)) exitWizard(EXIT_SUCCESS);
    };
    if (inAction) close();
    else runAction(close);
}

void TuiShell::handleInput(int key)
{
    if (key == AltLeft || key == 16) {
        if (wizard.canGoBack()) handlePageKey(AltLeft);
    } else if (key == AltRight || key == 14) {
        if (wizard.canGoNext()) advance();
    } else if (key == KEY_MOUSE) {
        MEVENT event;
        if (getmouse(&event) != OK || !(event.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED))) return;
        if (event.y == LINES - 1) {
            if (previousButton.contains(event.x, event.y) && wizard.canGoBack()) handlePageKey(AltLeft);
            else if (nextButton.contains(event.x, event.y) && wizard.canGoNext()) advance();
        } else handleMouse(event.y, event.x, event.bstate);
    } else {
        handlePageKey(key);
    }
}

void TuiShell::switchPage(int next, const QString &)
{
    previousButton = nextButton = {};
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
    if (exitRequested) return;
    exitRequested = true;
    exitCode = code;
    qtui::interruptTerminalInput();
    if (input) input->setEnabled(false);
    // Let synchronous page work unwind before stopping its nested process loops.
    if (!inAction) WizardShell::exitWizard(code);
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
    mvaddstr(3, 2, qtui::displayLeft(line, COLS - 3).toUtf8().constData());
}

void TuiShell::renderCurrentPage()
{
    previousButton = nextButton = {};
    const int step = wizard.getCurrentPage();
    auto *form = forms.value(step);
    if (!form) return;
    if (qtui::terminalTooSmall()) { qtui::drawSizeHint(); return; }
    erase();
    const QString name = qApp->applicationDisplayName();
    const auto append = [](QStringView text) {
        const int x = getcurx(stdscr);
        const QString visible = qtui::displayLeft(text, COLS - x - 1);
        addstr(visible.toUtf8().constData());
        return visible == text ? QRect(x, getcury(stdscr), qtui::displayWidth(visible), 1) : QRect();
    };
    move(0, 0);
    //: %1 is the application name and %2 is the fixed quit key (Ctrl-C).
    const QString header = tr("%1 (TUI Mode) - Press %2 to quit").arg(name, u"Ctrl-C"_s);
    if (wizard.canGoBack()) {
        append(header);
        //: %1 and %2 are the fixed Back and Next keys (Ctrl-P and Ctrl-N).
        append(u" "_s + tr("(%1 = Back, %2 = Next)").arg(u"Ctrl-P"_s, u"Ctrl-N"_s));
    } else {
        attron(COLOR_PAIR(2));
        append(header);
        attroff(COLOR_PAIR(2));
        attron(A_DIM);
        append(u" "_s + tr("(Back unavailable)"));
        attroff(A_DIM);
    }
    mvhline(1, 0, '=', COLS - 1);
    mvaddstr(2, 2, qtui::displayLeft(form->pageTitle(), COLS - 3).toUtf8().constData());
    if (step == Step::TIPS) renderProgressBar();

    move(LINES - 1, 0);
    if (step == Step::TIPS) {
        append(tr("Installation in progress - please wait"));
    } else if (step != Step::END) {
        const auto button = [&](const QString &label, bool enabled) {
            if (!enabled) attron(A_DIM);
            const QRect rect = append(label);
            if (!enabled) attroff(A_DIM);
            return enabled ? rect : QRect();
        };
        //: %1 is the fixed Previous key (Ctrl-P).
        previousButton = button(tr("[ Previous (%1) ]").arg(u"Ctrl-P"_s), wizard.canGoBack());
        append(u" ");
        //: %1 is the fixed Next key (Ctrl-N).
        nextButton = button(tr("[ Next (%1) ]").arg(u"Ctrl-N"_s), wizard.canGoNext());
        //: %1 and %2 are the fixed toggle and quit keys (SPACE and Ctrl-C).
        append(u" | "_s + tr("%1: Toggle | %2: Quit").arg(u"SPACE"_s, u"Ctrl-C"_s));
    }

    const auto footer = form->footer();
    const int firstHint = LINES - 1 - int(footer.size());
    int row = firstHint;
    for (const auto &line : footer) {
        if (row >= 3 && COLS > 3) {
            move(row, 2);
            for (const auto &hint : line) {
                if (!hint.enabled) attron(A_DIM);
                append(hint.text);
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

void TuiShell::handlePageKey(int key)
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
