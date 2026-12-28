/***************************************************************************\
 * Reverts the temporary auto-mount inhibition, even if the installer is killed.
 *
 *   Copyright (C) 2026 by the gazelle-installer authors
 *   Licensed under the Apache License, Version 2.0 (the "License");
 *   you may not use this file except in compliance with the License.
 *   You may obtain a copy of the License at
 *
 *       http://www.apache.org/licenses/LICENSE-2.0
 *
 *   Unless required by applicable law or agreed to in writing, software
 *   distributed under the License is distributed on an "AS IS" BASIS,
 *   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *   See the License for the specific language governing permissions and
 *   limitations under the License.
 *
 * This file is part of the gazelle-installer.
\***************************************************************************/

#include <array>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <vector>
#include <sys/wait.h>
#include <unistd.h>

#include <QByteArray>
#include <QFile>
#include <QStandardPaths>

#include "automountguard.h"

using namespace Qt::Literals::StringLiterals;

namespace {

// Everything is prepared in advance, as a signal handler cannot allocate memory.
struct Command {
    std::vector<QByteArray> args;
    std::vector<char *> argv;
    Command(const QString &program, const QStringList &arguments)
    {
        const QString &path = QStandardPaths::findExecutable(program);
        if (path.isEmpty()) return;
        args.push_back(QFile::encodeName(path));
        for (const QString &arg : arguments) args.push_back(arg.toUtf8());
        for (QByteArray &arg : args) argv.push_back(arg.data());
        argv.push_back(nullptr);
    }
};
struct Plan {
    std::vector<QByteArray> files;
    std::vector<Command> commands;
};

constexpr std::array handledSignals {
    SIGHUP, SIGINT, SIGQUIT, SIGTERM, // Termination
    SIGABRT, SIGBUS, SIGFPE, SIGILL, SIGSEGV // Crash
};
std::array<struct sigaction, handledSignals.size()> oldActions;

std::atomic<Plan *> activePlan = nullptr;
std::atomic_flag handling = ATOMIC_FLAG_INIT;
pid_t ownerPid = 0;
static_assert(std::atomic<Plan *>::is_always_lock_free);

// Only async-signal-safe functions may be used here.
bool execute(char *const *argv) noexcept
{
    // Unlike fork(), _Fork() cannot deadlock if the signal interrupted malloc().
    const pid_t pid = _Fork();
    if (pid < 0) return false;
    if (pid == 0) {
        // Leave the terminal's foreground process group, so pressing Ctrl-C repeatedly
        // won't interrupt the command.
        setpgid(0, 0);
        // Signals blocked by the handler would otherwise be inherited.
        sigset_t mask;
        sigemptyset(&mask);
        sigprocmask(SIG_SETMASK, &mask, nullptr);
        execve(argv[0], argv, environ);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return false;
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

// Only async-signal-safe functions may be used here. Repeating this is harmless.
bool revert(const Plan &plan) noexcept
{
    bool ok = true;
    for (const QByteArray &file : plan.files) {
        if (unlink(file.constData()) != 0 && errno != ENOENT) ok = false;
    }
    for (const Command &command : plan.commands) {
        if (!execute(command.argv.data())) ok = false;
    }
    return ok;
}

void signalHandler(int sig) noexcept
{
    // A child process which has not reached exec() yet has nothing to revert.
    if (getpid() == ownerPid) {
        // Another thread is already reverting, and will end the program when done.
        if (handling.test_and_set()) return;
        const Plan *plan = activePlan.exchange(nullptr); // Never freed, the program is ending.
        if (plan) revert(*plan);
    }
    // Hand over to the previous handler (ncurses restores the terminal) or default action.
    // The signal is blocked in this handler, so it will be delivered upon return.
    for (size_t ix = 0; ix < handledSignals.size(); ++ix) {
        if (handledSignals[ix] == sig) sigaction(sig, &oldActions[ix], nullptr);
    }
    raise(sig);
}

void installHandlers() noexcept
{
    if (ownerPid != 0) return;
    ownerPid = getpid();
    struct sigaction action = {};
    action.sa_handler = signalHandler;
    sigemptyset(&action.sa_mask);
    for (int sig : handledSignals) sigaddset(&action.sa_mask, sig);
    for (size_t ix = 0; ix < handledSignals.size(); ++ix) {
        sigaction(handledSignals[ix], nullptr, &oldActions[ix]);
        // Respect signals ignored by the parent, such as with nohup.
        if (oldActions[ix].sa_handler == SIG_IGN) continue;
        sigaction(handledSignals[ix], &action, nullptr);
    }
}

} // namespace

void AutoMountGuard::arm(const QStringList &udevRules, const QStringList &mountUnits)
{
    Plan *plan = new Plan;
    for (const QString &rule : udevRules) plan->files.push_back(QFile::encodeName(rule));
    const auto add = [plan](const QString &program, const QStringList &arguments) {
        Command command(program, arguments);
        if (!command.argv.empty()) plan->commands.push_back(std::move(command));
    };
    if (!udevRules.isEmpty()) {
        add(u"udevadm"_s, {u"control"_s, u"--reload"_s});
        // For partitions to appear in the file manager.
        add(u"udevadm"_s, {u"trigger"_s});
    }
    if (!mountUnits.isEmpty()) {
        add(u"systemctl"_s, QStringList({u"--runtime"_s, u"unmask"_s, u"--quiet"_s, u"--"_s}) + mountUnits);
    }
    delete activePlan.exchange(plan);
    installHandlers();
}

bool AutoMountGuard::release() noexcept
{
    const Plan *plan = activePlan.load();
    if (!plan) return true;
    // Stay armed until finished, so an interruption here will still revert everything.
    const bool ok = revert(*plan);
    // If a signal handler has taken the plan in the meantime, it is not ours to free.
    delete activePlan.exchange(nullptr);
    return ok;
}
