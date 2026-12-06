#include "qtui/terminalinput.h"
#include <cerrno>
#include <iterator>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

namespace qtui {
namespace {
constexpr int signalsToCatch[]{SIGINT, SIGTERM, SIGHUP};
volatile sig_atomic_t closeFd = -1;

void signalClose(int)
{
    const int saved = errno;
    interruptTerminalInput();
    errno = saved;
}
}

TerminalCloseSignals::TerminalCloseSignals()
{
    wakeup = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (wakeup < 0) return;
    closeFd = wakeup;
    struct sigaction action{};
    action.sa_handler = signalClose;
    sigemptyset(&action.sa_mask);
    for (int signo : signalsToCatch) {
        if (sigaction(signo, &action, &previous[installed]) < 0) break;
        ++installed;
    }
}

int TerminalCloseSignals::fd() const
{
    return installed == std::ssize(signalsToCatch) ? wakeup : -1;
}

TerminalCloseSignals::~TerminalCloseSignals()
{
    while (installed > 0) {
        --installed;
        sigaction(signalsToCatch[installed], &previous[installed], nullptr);
    }
    closeFd = -1;
    if (wakeup >= 0) close(wakeup);
}

// Leave the eventfd readable until teardown. Blocking dialogs opened while the
// current action unwinds must cancel without waiting for another keystroke.
void interruptTerminalInput()
{
    const uint64_t one = 1;
    if (closeFd >= 0) (void)write(closeFd, &one, sizeof(one));
}

bool terminalClosePending()
{
    pollfd fds[]{{closeFd, POLLIN, 0}, {STDIN_FILENO, 0, 0}};
    return poll(fds, 2, 0) > 0 && (fds[0].revents || fds[1].revents);
}

int readModalKey(WINDOW *window, int timeoutMs)
{
    // Modal readers own stdin and do not run Qt. Check the same close fd even
    // if the signal was delivered to another thread or arrived before wgetch.
    int key = ERR;
    wtimeout(window, timeoutMs < 0 ? 100 : timeoutMs);
    do {
        if (terminalClosePending()) break;
        key = wgetch(window);
    } while (key == ERR && timeoutMs < 0);
    wtimeout(window, -1);
    return terminalClosePending() ? 27 : key;
}

} // namespace qtui
