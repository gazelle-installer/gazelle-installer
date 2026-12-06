#pragma once

#include <QString>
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

// ASCII (including controls), ERR and ncurses key codes retain their original
// values. Non-ASCII characters carry a tag so e.g. U+0102 cannot mean KEY_DOWN.
int readKey(WINDOW *window);
bool isTextKey(int key);
QString keyText(int key); // Printable text (including ASCII) and Unicode join controls.
int readModalKey(WINDOW *window, int timeoutMs = -1);

} // namespace qtui
