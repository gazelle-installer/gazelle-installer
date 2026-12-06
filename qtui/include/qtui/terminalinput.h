#pragma once

#include <signal.h>
#include <ncurses.h>

namespace qtui {

// Bridge process-directed termination signals to the wizard's event loop.
class TerminalCloseSignals
{
public:
    TerminalCloseSignals();
    ~TerminalCloseSignals();
    TerminalCloseSignals(const TerminalCloseSignals &) = delete;
    TerminalCloseSignals &operator=(const TerminalCloseSignals &) = delete;
    int fd() const;

private:
    int wakeup = -1;
    int installed = 0;
    struct sigaction previous[3]{};
};

void interruptTerminalInput();
bool terminalClosePending();
int readModalKey(WINDOW *window, int timeoutMs = -1);

} // namespace qtui
