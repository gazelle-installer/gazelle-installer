#include "qtui/terminalinput.h"
#include <QDeadlineTimer>
#include <cerrno>
#include <climits>
#include <cwchar>
#include <iterator>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

namespace qtui {
namespace {
constexpr int textTag = 1 << 30;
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

int readKey(WINDOW *window)
{
    // Decode one byte at a time so an invalid prefix cannot swallow the next key.
    const int delay = wgetdelay(window);
    const QDeadlineTimer deadline(delay, Qt::PreciseTimer);
    int byte = wgetch(window);
    if (byte < 128 || byte > UCHAR_MAX) return byte; // ASCII, ERR or a curses key.
    unsigned char prefix[MB_LEN_MAX];
    int count = 0;
    std::mbstate_t state{};
    while (byte >= 128 && byte <= UCHAR_MAX) {
        const char current = char(byte);
        wchar_t character;
        const auto length = std::mbrtowc(&character, &current, 1, &state);
        if (length <= 1) { // A complete character from this single-byte feed.
            byte = character < 128 ? int(character) : textTag | int(character);
            break;
        }
        if (length == size_t(-2) && count < MB_LEN_MAX) {
            prefix[count++] = byte;
        } else {
            state = {};
            if (count > 0) {
                count = 0;
                continue; // An invalid continuation may itself start the next character.
            }
        }
        wtimeout(window, deadline.remainingTime());
        byte = wgetch(window);
        if (byte == ERR || byte > UCHAR_MAX) {
            // A timeout or curses key interrupted a still-incomplete character.
            while (count > 0) ungetch(prefix[--count]);
        }
    }
    wtimeout(window, delay);
    return byte;
}

bool isTextKey(int key)
{
    return key >= textTag && key <= (textTag | 0x10ffff);
}

QString keyText(int key)
{
    if (!isTextKey(key) && (key < 32 || key >= 127)) return {};
    const char32_t character = key & ~textTag;
    // Join controls participate in ordinary script and emoji sequences.
    if (!QChar::isPrint(character) && character != U'\u200c' && character != U'\u200d') return {};
    return QString::fromUcs4(&character, 1);
}

int readModalKey(WINDOW *window, int timeoutMs)
{
    // Modal readers own stdin and do not run Qt. Check the same close fd even
    // if the signal was delivered to another thread or arrived before the read.
    int key = ERR;
    wtimeout(window, timeoutMs < 0 ? 100 : timeoutMs);
    do {
        if (terminalClosePending()) break;
        key = readKey(window);
    } while (key == ERR && timeoutMs < 0);
    wtimeout(window, -1);
    return terminalClosePending() ? 27 : key;
}

} // namespace qtui
