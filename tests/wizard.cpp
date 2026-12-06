#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

#include "minstall.h"
#include "msettings.h"
#include "ui/context.h"
#include <ncurses.h>

using Wizard::Step;

static void writeFixture(const QString &path, const QByteArray &contents)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(contents) != contents.size())
        qFatal("Could not write fixture %s", qPrintable(path));
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    if (argc != 3) qFatal("Expected frontend and installer mode");
    const bool tui = QString::fromLatin1(argv[1]) == "tui";
    const QString mode = QString::fromLatin1(argv[2]);
    QTemporaryDir temp;
    if (!temp.isValid() || !QDir::setCurrent(temp.path())) qFatal("Could not create working directory");

    // No host storage tools on PATH. Supply a predictable zone for the localization page.
    writeFixture("find", "#!/bin/sh\necho Etc/UTC\n");
    if (!QFile::setPermissions("find", QFileDevice::ReadOwner | QFileDevice::ExeOwner))
        qFatal("Could not make the zone fixture executable");
    qputenv("PATH", QFile::encodeName(temp.path()));
    writeFixture("settings.conf", "[Swap]\nInstall=false\n[Network]\nComputerName=wizard-test\n"
                 "[Localization]\nTimezone=Etc/UTC\n");
    QCommandLineParser parser;
    for (const char *flag : {"pretend", "oobe", "oem", "auto", "advanced", "mount-keep", "brave",
                             "media-check", "no-media-check", "sync"})
        parser.addOption(QCommandLineOption(flag));
    parser.addOption(QCommandLineOption("test-page", "Initial page", "page"));
    QStringList args{"test-wizard", "--pretend", "--no-media-check", "--test-page",
                     mode == "oobe" ? "terms" : "swap"};
    if (mode != "regular") args << "--" + mode;
    parser.process(args);

    FILE *terminal = nullptr;
    SCREEN *screen = nullptr;
    if (tui) {
        terminal = std::tmpfile();
        if (!terminal || !(screen = newterm("xterm", terminal, terminal))) qFatal("Could not open test terminal");
        ui::Context::forceTUI();
    }

    {
        QList<int> visited;
        MIni defaults({}, MIni::ReadOnly);
        MInstall window(defaults, parser, temp.filePath("settings.conf"));
        if (!tui) {
            window.show();
            app.processEvents();
        }
        auto *stack = window.findChild<QStackedWidget *>("widgetStack");
        const auto names = Wizard::pageNames();
        if (!stack || stack->count() != names.size()) qFatal("Incomplete wizard page registration");
        for (int i = 0; i < names.size(); ++i) {
            auto name = names.at(i);
            name[0] = name[0].toUpper();
            if (stack->widget(i)->objectName() != "page" + name)
                qFatal("Expected %s at stack position %d", qPrintable(name), i);
        }

        auto expect = [&](Step step) {
            if (stack->currentIndex() != step || window.getCurrentPage() != step)
                qFatal("Expected %s, reached %s", qPrintable(names.at(step)),
                       qPrintable(stack->currentWidget()->objectName()));
        };
        auto next = [&] {
            if (tui) {
                if (!window.canGoNext()) qFatal("Next disabled on %s", qPrintable(stack->currentWidget()->objectName()));
                window.advanceTui();
            } else {
                window.findChild<QPushButton *>("pushNext")->click();
            }
        };
        auto back = [&] {
            if (tui) window.handleInput(MInstall::TUI_KEY_ALT_LEFT);
            else window.findChild<QPushButton *>("pushBack")->click();
        };

        const Step start = mode == "oobe" ? Step::TERMS : Step::SWAP;
        expect(start);
        QObject::connect(stack, &QStackedWidget::currentChanged, &window, [&](int page) { visited << page; });
        next();
        if (mode == "oem") {
            if (visited.isEmpty() || visited.first() != Step::TIPS)
                qFatal("OEM installation must advance directly from Swap to Tips");
        } else {
            expect(Step::NETWORK);
            back();
            expect(start);
            next();
            expect(Step::NETWORK);
            next();
            expect(Step::LOCALIZATION);
            auto services = [&] {
                if (tui) window.handleInput(KEY_F(2));
                else window.findChild<QPushButton *>("pushServices")->click();
                expect(Step::SERVICES);
            };
            services();
            next();
            expect(Step::LOCALIZATION);
            services();
            back();
            expect(Step::LOCALIZATION);
            back();
            expect(Step::NETWORK);
        }
    }
    if (screen) {
        endwin();
        delscreen(screen);
        std::fclose(terminal);
    }
}
