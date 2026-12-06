/****************************************************************************
 *  Copyright (C) 2003-2010 by Warren Woodford
 *  Heavily edited, with permision, by anticapitalista for antiX 2011-2014.
 *  Heavily revised by dolphin oracle, adrian, and anticaptialista 2018.
 *  Major GUI update and user experience improvements by AK-47 2019.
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
 ****************************************************************************/

#include <cstdlib>
#include <algorithm>
#include <utility>
#include <functional>
#include <cstring>
#include <cmath>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/sysinfo.h>

#include <QCloseEvent>
#include <QCommandLineParser>
#include <QProcess>
#include <QProcessEnvironment>
#include <QFile>
#include <QFileInfo>
#include <QTimer>
#include <QToolTip>
#include <QPainter>
#include <QMessageBox>
#include <QVBoxLayout>
#include <QPushButton>
#include <QLabel>
#include <QDialog>
#include "ui/qmessagebox.h"
#include <QDebug>

#include "msettings.h"
#include "ui/context.h"
#include "ui/qtform.h"
#include "ui/tuiform.h"
#include "ui/tuipartitions.h"
#include "checkmd5.h"
#include "partman.h"
#include "autopart.h"
#include "replacer.h"
#include "crypto.h"
#include "base.h"
#include "oobe.h"
#include "bootman.h"
#include "swapman.h"
#include "throbber.h"

#include "minstall.h"

// Include ncurses AFTER all Qt headers to avoid macro conflicts
#include <ncurses.h>

// CODEBASE_VERSION should come from compiler flags.
#ifndef CODEBASE_VERSION
    #define CODEBASE_VERSION "0.0"
#endif

using namespace Qt::Literals::StringLiterals;

using Wizard::Step;

MInstall::MInstall(MIni &acfg, const QCommandLineParser &args, const QString &cfgfile, QWidget *parent) noexcept
    : QDialog(parent, Qt::Window), proc(this), core(proc), appConf(acfg), appArgs(args), configFile(cfgfile)
{
    appConf.setSection(u"GUI"_s);
    setWindowIcon(QIcon(appConf.getString(u"Logo"_s, u"/usr/share/gazelle-installer-data/logo.png"_s)));
    helpBackdrop = appConf.getString(u"HelpBackdrop"_s, u"/usr/share/gazelle-installer-data/backdrop-textbox.png"_s);
    appConf.setSection();
    gui.setupUi(this);
    gui.splitter->setSizes({200, 600});
    gui.listLog->addItem(u"Version "_s + qApp->applicationVersion());
    proc.setupUI(gui.listLog, gui.progInstall);
    if (ui::Context::isTUI()) {
        proc.setProgressCallback([this]() {
            if (currentPageIndex == Step::TIPS) {
                ++tui_spinnerTick;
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
        });
    }
    gui.textHelp->installEventFilter(this);
    gui.boxInstall->hide();

    advanced = args.isSet(u"advanced"_s);
    modeOOBE = args.isSet(u"oobe"_s);
    pretend = args.isSet(u"pretend"_s);
    if (!modeOOBE) {
        automatic = args.isSet(u"auto"_s);
        oem = args.isSet(u"oem"_s);
        mountkeep = args.isSet(u"mount-keep"_s);
    } else {
        automatic = oem = false;
        gui.pushClose->setText(tr("Shutdown"));
    }

    // setup system variables
    PROJECTNAME = appConf.getString(u"Name"_s);
    PROJECTSHORTNAME = appConf.getString(u"ShortName"_s);
    PROJECTVERSION = appConf.getString(u"Version"_s);
    appConf.setSection(u"Links"_s);
    PROJECTURL = appConf.getString(u"Website"_s);
    PROJECTFORUM = appConf.getString(u"Forum"_s);
    appConf.setSection();

    setupInstallerPages();
    forms.insert(Step::SPLASH, {.page = &splashPage});
    installForm(Step::SPLASH, forms[Step::SPLASH]);
    gotoPage(Step::SPLASH);

    // ensure the help widgets are displayed correctly when started
    // Qt will delete the heap-allocated event object when posted
    qApp->postEvent(this, new QEvent(QEvent::PaletteChange));

    //automount disalbe
    autoMountEnabled = true; // disable auto mount by force
    if (!pretend) setupAutoMount(false);


    // Auto-start in both GUI and TUI mode
    if (ui::Context::isGUI()) {
        QTimer::singleShot(0, this, [this]() noexcept {
            try {
                startup();
                phase = PH_READY;
            } catch (const char *msg) {
                if (checkmd5) {
                    delete checkmd5;
                    checkmd5 = nullptr;
                }
                proc.unhalt();
                const bool closenow = (!msg || !*msg);
                if(!closenow) {
                    proc.log("FAILED START - "_L1 + msg, MProcess::LOG_FAIL);
                    splashText.setValue(tr(msg));
                }
                abortEndUI(closenow);
            }
        });
    } else {
        // TUI mode: Call startup directly (blocking, silently)
        try {
            startup();
            phase = PH_READY;
        } catch (const char *msg) {
            if (checkmd5) {
                delete checkmd5;
                checkmd5 = nullptr;
            }
            proc.unhalt();
            // Error will be visible when TUI starts
        }
    }
}

bool MInstall::tuiWantsEsc() const noexcept
{
    if (!ui::Context::isTUI()) {
        return false;
    }
    // Treat focused text fields as ESC targets so the app doesn't quit.
    if (auto *form = terminalForm(currentPageIndex)) return form->editingText() || form->popupOpen();
    return false;
}

bool MInstall::canGoBack() const noexcept
{
    if (!ui::Context::isTUI()) {
        return false;
    }

    // Can't go back from SPLASH page
    if (currentPageIndex == Step::SPLASH || currentPageIndex == Step::END || currentPageIndex == Step::TIPS) {
        return false;
    }

    // Can't go back once installation starts
    if (currentPageIndex == Step::BOOT) {
        return false;
    }

    // Can't go back from SWAP unless in advanced mode
    if (currentPageIndex == Step::SWAP && !advanced) {
        return false;
    }

    return true;
}

bool MInstall::canGoNext() const noexcept
{
    if (!ui::Context::isTUI()) {
        return false;
    }

    if (currentPageIndex == Step::END) return false;
    const auto form = forms.constFind(currentPageIndex);
    return form != forms.cend() && pageAllowsNext(currentPageIndex, *form->page);
}

bool MInstall::pageAllowsNext(int step, const ui::FormPage &page) const
{
    if (step == Step::TIPS) return false;
    if (step == Step::CONFIRM && (!partman || !partman->plan.rowCount())) return false;
    return !page.validate(ui::Stage::Live).field;
}

void MInstall::runShutdown(const QString &action) noexcept
{
    if (QFile::exists(u"/usr/local/bin/persist-config"_s)) {
        proc.shell(QStringLiteral("/usr/local/bin/persist-config --shutdown --command %1 &").arg(action));
        return;
    }
    if (QFile::exists(u"/usr/bin/persist-config"_s)) {
        proc.shell(QStringLiteral("/usr/bin/persist-config --shutdown --command %1 &").arg(action));
        return;
    }
    if (QFileInfo(u"/usr/bin/systemctl"_s).isExecutable()) {
        proc.exec(u"systemctl"_s, {action});
        return;
    }

    const QString binPath = "/usr/bin/"_L1 + action;
    const QString sbinPath = "/usr/sbin/"_L1 + action;
    const QString &fallback = QFileInfo(binPath).isExecutable() ? binPath : sbinPath;
    proc.exec(fallback);
}

bool MInstall::confirmRebootCountdown() noexcept
{
    constexpr int countdownSeconds = 5;

    if (ui::Context::isGUI()) {
        QDialog dlg(this);
        dlg.setWindowTitle(tr("Restarting"));
        dlg.setModal(true);

        QVBoxLayout *layout = new QVBoxLayout(&dlg);
        QLabel *header = new QLabel(&dlg);
        header->setAlignment(Qt::AlignCenter);
        header->setText(QStringLiteral("<b>%1</b>").arg(tr("Installation successful")));
        QLabel *label = new QLabel(&dlg);
        label->setAlignment(Qt::AlignCenter);
        QPushButton *cancelBtn = new QPushButton(tr("Cancel Restart"), &dlg);
        layout->addWidget(header);
        layout->addWidget(label);
        layout->addWidget(cancelBtn);

        int remaining = countdownSeconds;
        auto updateText = [&]() {
            label->setText(tr("The system will restart in %n second(s)...", "", remaining));
        };
        updateText();

        bool cancelled = false;
        QTimer timer;
        timer.setInterval(1000);
        QObject::connect(&timer, &QTimer::timeout, &dlg, [&]() {
            --remaining;
            if (remaining <= 0) {
                dlg.accept();
            } else {
                updateText();
            }
        });
        QObject::connect(cancelBtn, &QPushButton::clicked, &dlg, [&]() {
            cancelled = true;
            dlg.reject();
        });

        const bool hadOverride = (qApp->overrideCursor() != nullptr);
        if (hadOverride) qApp->restoreOverrideCursor();
        timer.start();
        dlg.exec();
        if (hadOverride) qApp->setOverrideCursor(Qt::WaitCursor);

        return !cancelled;
    }

    // TUI path: take over the screen and poll for cancel keypress.
    int maxY = 0, maxX = 0;
    getmaxyx(stdscr, maxY, maxX);
    bool cancelled = false;
    timeout(100); // 100 ms polling

    for (int remaining = countdownSeconds; remaining > 0 && !cancelled; --remaining) {
        for (int tick = 0; tick < 10 && !cancelled; ++tick) {
            clear();
            const QString header = tr("Installation successful");
            const QString title = tr("Restarting");
            const QString msg = tr("The system will restart in %n second(s)...", "", remaining);
            const QString btn = tr("[ Cancel Restart ]");
            const QString hint = tr("Press C or Esc to cancel");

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

MInstall::~MInstall() {
    if (oobe) delete oobe;
    if (base) delete base;
    if (replacer) delete replacer;
    if (checkmd5) delete checkmd5;
    if (bootman) delete bootman;
    if (swapman) delete swapman;
    if (partman) delete partman;
    if (crypto) delete crypto;
    if (autopart) delete autopart;
    if (throbber) delete throbber;
}

void MInstall::setupInstallerPages()
{
    splashText.setValue(QCoreApplication::translate("MeInstall", "Gathering Information, please stand by."));
    splashPage.document = &splashText;
    splashPage.documentFormat = Qt::RichText;
    splashPage.banner = true;
    splashPage.terminalHint = tr("Press ENTER or SPACE to continue");
    termsPage.title = QCoreApplication::translate("MeInstall", "Terms of Use");
    termsPage.fields = {&keyboardAction};
    termsPage.document = &termsText;
    termsPage.help = "<p><b>"_L1 + tr("General Instructions") + "</b><br/>"_L1
            + (modeOOBE ? QString() : (tr("BEFORE PROCEEDING, CLOSE ALL OTHER APPLICATIONS.") + "</p><p>"_L1))
            + tr("On each page, please read the instructions, make your selections, and then click on Next when you are ready to proceed."
                " You will be prompted for confirmation before any destructive actions are performed.") + "</p>"_L1
            + "<p><b>"_L1 + tr("Limitations") + "</b><br/>"_L1
            + tr("Remember, this software is provided AS-IS with no warranty what-so-ever."
                " It is solely your responsibility to backup your data before proceeding.") + "</p>"_L1;
    splashPage.help = termsPage.help;
    keyboardAction.visible = ui::Context::isGUI();
    termsPage.terminalHint = tr("Press ENTER or SPACE to continue");
    tipsPage.title = QCoreApplication::translate("MeInstall", "Tips");
    tipsPage.fields = {&restart};
    tipsPage.document = &tipText;
    tipsPage.documentFormat = Qt::RichText;
    tipsPage.terminalHint = tr("SPACE: toggle restart | PgUp/PgDn: scroll");
    tipsPage.help = "<p><b>"_L1 + tr("Installation in Progress") + "</b><br/>"_L1
            + tr("%1 is installing. For a fresh install, this will probably take 3-20 minutes, depending on the speed of your system and the size of any partitions you are reformatting.").arg(PROJECTNAME)
            + "</p><p>"_L1
            + tr("If you click the Abort button, the installation will be stopped as soon as possible.")
            + "</p><p>"_L1
            + "<b>"_L1 + tr("Change settings while you wait") + "</b><br/>"_L1
            + tr("While %1 is being installed, you can click on the <b>Next</b> or <b>Back</b> buttons to enter other information required for the installation.").arg(PROJECTNAME)
            + "</p><p>"_L1
            + tr("Complete these steps at your own pace. The installer will wait for your input if necessary.")
            + "</p>"_L1;
    endPage.title = QCoreApplication::translate("MeInstall", "Installation complete");
    endPage.document = &reminders;
    endPage.terminalHint = tr("ENTER: exit | PgUp/PgDn: scroll");
    endPage.help = "<p><b>"_L1 + tr("Congratulations!") + "</b><br/>"_L1
            + tr("You have completed the installation of %1.").arg(PROJECTNAME) + "</p>"_L1
            "<p><b>"_L1 + tr("Finding Applications") + "</b><br/>"_L1
            + tr("There are hundreds of excellent applications installed with %1."
                " The best way to learn about them is to browse through the Menu and try them."
                " Many of the apps were developed specifically for the %1 project."
                " These are shown in the main menus.").arg(PROJECTNAME)
            + "<p>"_L1 + tr("In addition %1 includes many standard Linux applications"
                " that are run only from the command line and therefore do not show up in the Menu.").arg(PROJECTNAME)
            + "</p><p><b>"_L1 + tr("Enjoy using %1").arg(PROJECTNAME) + "</b></p>"_L1;

    appConf.setSection(u"Links"_s);
    QStringList links;
    for (const QString &key : appConf.getKeys()) links << tr(key.toUtf8().constData()) + ": "_L1 + appConf.getString(key);
    appConf.setSection();
    reminders.setValue(tr("Support %1").arg(PROJECTNAME) + "\n\n"_L1
        + tr("%1 is supported by people like you. Some help others at the support forum,"
            " or translate help files into different languages, or make suggestions,"
            " write documentation, or help test new software.").arg(PROJECTNAME)
        + "\n\n"_L1 + links.join("\n\n"_L1));
}

bool MInstall::preserveHome()
{
    if (pretend || (base && base->saveHomeBasic())) return true;
    ui::QMessageBox::critical(this, tr("Error"),
        tr("The data in /home cannot be preserved because the required information could not be obtained."));
    return false;
}

void MInstall::registerPages()
{
    // Storage modules do not run in OOBE. Reserve their positions for wizard navigation.
    static const ui::FormPage unused{};
    forms.insert(QMap<int, RegisteredForm>{
        {Step::SWAP, {
            .page = swapman ? &swapman->swapPage() : &unused,
            .onLeave = [this](int next) -> int { return next > Step::SWAP ? (oem ? Step::TIPS : Step::NETWORK) : next; }
        }},
        {Step::INSTALLATION, {
            .page = autopart ? &autopart->installationPage() : &unused,
            .onLeave = [this](int next) -> int {
                if (next < Step::INSTALLATION) return next;
                if (autopart->replacing()) return Step::REPLACE;
                if (!autopart->entireDrive()) return Step::PARTITIONS;
                if (!autopart->validate(automatic, PROJECTNAME)) return Step::INSTALLATION;
                return autopart->encrypted() ? Step::ENCRYPTION : Step::CONFIRM;
            }
        }},
        {Step::PARTITIONS, {
            .page = partman ? &partman->partitionPage() : &unused,
            .onLeave = [this](int next) -> int {
                if (next < Step::PARTITIONS) return Step::INSTALLATION;
                if (!partman->validate(automatic) || !preserveHome()) {
                    if (ui::Context::isGUI()) nextFocus = gui.widgetStack->widget(Step::PARTITIONS)->focusProxy();
                    return Step::PARTITIONS;
                }
                for (PartMan::Iterator it(*partman); *it; it.next()) {
                    if ((*it)->willEncrypt()) return Step::ENCRYPTION;
                }
                return Step::CONFIRM;
            },
            .createQt = [this](QWidget *parent) { return partman->createPartitionEditor(parent); },
            .createTui = [this] {
                auto *editor = new ui::TuiPartitions(*partman, *crypto, this);
                connect(editor, &ui::TuiPartitions::apply, this, [this] { gotoPage(Step::PARTITIONS + 1); });
                return editor;
            }
        }},
        {Step::REPLACE, {
            .page = replacer ? &replacer->replacePage() : &unused,
            .onLeave = [this](int next) -> int {
                if (next < Step::REPLACE) {
                    replacer->clean();
                    return Step::INSTALLATION;
                }
                if (!replacer->preparePartMan() || !preserveHome()) return Step::REPLACE;
                return Step::CONFIRM;
            },
            .onShown = [this] { if (replacer) replacer->enterPage(); }
        }},
        {Step::CONFIRM, {
            .page = partman ? &partman->confirmationPage() : &unused,
            .onLeave = [this](int next) -> int {
                if (next < Step::CONFIRM) {
                    if (autopart->entireDrive()) return Step::INSTALLATION;
                    return autopart->replacing() ? Step::REPLACE : Step::PARTITIONS;
                }
                if (!partman || partman->plan.rowCount() == 0) return Step::CONFIRM;
                if (autopart->entireDrive() && !autopart->buildLayout()) {
                    ui::QMessageBox::critical(this, tr("Error"), tr("Cannot find selected drive."));
                    return Step::CONFIRM;
                }
                const bool customLayout = !autopart->entireDrive() && !autopart->replacing();
                if (customLayout) advanced = true;
                bootman->buildBootLists();
                swapman->setupDefaults(customLayout);
                loadConfig(2);
                if (bootman->bootPage().validate(ui::Stage::Live).field || MSettings::isBadWidget(gui.widgetStack->widget(Step::BOOT))) advanced = true;
                return advanced || ui::Context::isTUI() ? Step::BOOT : Step::SWAP;
            }
        }},
        {Step::BOOT, {.page = bootman ? &bootman->bootPage() : &unused}},
        {Step::TERMS, {.page = &termsPage, .onLeave = [this](int next) -> int {
            return modeOOBE && next > Step::TERMS ? Step::NETWORK : next;
        }}},
        {Step::TIPS, {.page = &tipsPage, .onLeave = [this](int next) -> int {
            if (next > Step::TIPS && phase != PH_FINISHED) return Step::TIPS;
            if (next < Step::TIPS) {
                if (oem) return Step::SWAP;
                if (!haveOldHome) return oobe->haveSnapshotUserAccounts ? Step::LOCALIZATION : Step::USER;
            }
            return next;
        }}},
        {Step::END, {.page = &endPage}},
        {Step::ENCRYPTION, {
            .page = &crypto->encryptionPage(),
            .onLeave = [this](int next) -> int {
                if (next < Step::ENCRYPTION) return autopart && autopart->entireDrive() ? Step::INSTALLATION : Step::PARTITIONS;
                return next;
            }
        }},
        {Step::SERVICES, {
            .page = &oobe->servicesPage(),
            .onEnter = [this] { oobe->beginServiceSelection(); },
            .onLeave = [this](int next) {
                if (next < Step::SERVICES) oobe->cancelServiceSelection();
                return Step::LOCALIZATION;
            }
        }},
        {Step::NETWORK, {
            .page = &oobe->networkPage(),
            .onLeave = [this](int next) -> int {
                if (next < Step::NETWORK) return modeOOBE ? Step::TERMS : Step::SWAP;
                return next;
            }
        }},
        {Step::LOCALIZATION, {
            .page = &oobe->localizationPage(),
            .onLeave = [this](int next) -> int {
                if (next > Step::LOCALIZATION && oobe->haveSnapshotUserAccounts) return Step::TIPS;
                return next;
            }
        }},
        {Step::USER, {
            .page = &oobe->userPage(),
            .onLeave = [this](int next) -> int {
                if (next > Step::USER) {
                    haveOldHome = base && base->homes.contains(oobe->username());
                    if (!haveOldHome) return Step::TIPS;
                }
                return next;
            }
        }},
        {Step::OLDHOME, {
            .page = &oobe->oldHomePage(),
            .onLeave = [this](int next) -> int {
                if (next < Step::OLDHOME && oobe->haveSnapshotUserAccounts) return Step::LOCALIZATION;
                return next;
            }
        }}
    });
    for (auto it = forms.begin(); it != forms.end(); ++it) {
        if (it.key() != Step::SPLASH) installForm(it.key(), it.value());
    }
    Q_ASSERT(gui.widgetStack->count() == Step::END + 1);
}

void MInstall::installForm(int step, RegisteredForm &form)
{
    QWidget *widget;
    if (ui::Context::isTUI()) {
        form.tui = form.createTui && !modeOOBE ? form.createTui() : new ui::TuiForm(*form.page, this);
        widget = new QWidget(gui.widgetStack);
    } else if (form.createQt && !modeOOBE) {
        widget = form.createQt(gui.widgetStack);
    } else {
        form.gui = new ui::QtForm(*form.page, gui.widgetStack);
        widget = form.gui;
        auto updateNext = [this, step, page = form.page] {
            if (currentPageIndex == step) gui.pushNext->setEnabled(pageAllowsNext(step, *page));
        };
        for (const ui::FormField *field : form.page->fields) {
            connect(field, &ui::FormField::valueChanged, this, updateNext);
            connect(field, &ui::FormField::enabledChanged, this, updateNext);
            connect(field, &ui::FormField::inputInvalidChanged, this, updateNext);
        }
    }
    QString name = Wizard::pageNames().at(step);
    name[0] = name[0].toUpper();
    widget->setObjectName(u"page"_s + name);
    gui.widgetStack->insertWidget(step, widget);
}

QWidget *MInstall::dialogParent() const
{
    return ui::Context::isGUI() ? gui.boxMain : nullptr;
}

QWidget *MInstall::pageWidget(int step) const
{
    return gui.widgetStack->widget(step);
}

bool MInstall::exchangeBusy(bool busy)
{
    const bool wasBusy = gui.boxMain->testAttribute(Qt::WA_ForceDisabled);
    gui.boxMain->setEnabled(!busy);
    return wasBusy;
}

const ui::FormPage *MInstall::pageDefinition(int step) const
{
    const auto it = forms.constFind(step);
    return it == forms.cend() ? nullptr : it->page;
}

ui::TuiForm *MInstall::terminalForm(int step) const
{
    const auto it = forms.constFind(step);
    return it == forms.cend() ? nullptr : it->tui;
}

// Called after the installer becomes visible.
void MInstall::startup()
{
    proc.log(__PRETTY_FUNCTION__, MProcess::LOG_MARKER);
    connect(gui.pushClose, &QPushButton::clicked, this, &MInstall::close);
    connect(gui.progInstall, &QProgressBar::valueChanged, this, &MInstall::progressUpdate);
    // Lambda slots
    connect(gui.pushBack, &QPushButton::clicked, this, [this]() noexcept {
        gotoPage(gui.widgetStack->currentIndex() - 1);
    });
    connect(gui.pushNext, &QPushButton::clicked, this, [this]() noexcept {
        gotoPage(gui.widgetStack->currentIndex() + 1);
    });
    connect(gui.pushAbort, &QPushButton::clicked, this, [this]() noexcept {
        abortUI(true, false);
    });
    crypto = new Crypto(proc, this);
    if (!modeOOBE) {
        // Check for a bad combination, like 32-bit ISO and 64-bit UEFI.
        if (core.detectEFI(true)==64 && core.detectArch()=="i686"_L1) {
            QMessageBox msgbox(this);
            msgbox.setText(tr("You are running 32-bit OS started in 64-bit UEFI mode."));
            msgbox.setInformativeText(tr("The system will not be able to boot unless you"
                " restart the system in Legacy Boot (or similar mode) before proceeding.")
                + "\n\n"_L1 + tr("Do you want to continue the installation?"));
            msgbox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
            msgbox.setDefaultButton(QMessageBox::No);
            if (msgbox.exec() != QMessageBox::Yes) {
                exit(EXIT_FAILURE);
            }
        }

        // Log live boot command line, looking for the "checkmd5" option.
        bool nocheck = pretend;
        QFile fileCLine(u"/live/config/proc-cmdline"_s);
        if (fileCLine.open(QFile::ReadOnly | QFile::Text)) {
            QByteArray data = fileCLine.readAll();
            nocheck = data.contains("checkmd5\n");
            proc.log("Live boot: " + data.simplified());
            fileCLine.close();
        }
        // Skip media check when Arch ISO is started with copytoram
        if (QFile::exists(u"/run/archiso/copytoram"_s)) {
            nocheck = true;
            proc.log(u"Arch ISO copytoram detected, skipping media check"_s);
        }
        // Check the installation media for errors (skip if not required).
        if (appArgs.isSet(u"media-check"_s)) nocheck = false;
        else if (appArgs.isSet(u"no-media-check"_s)) nocheck = true;
        if(nocheck) {
            proc.log(u"No media check"_s);
        } else {
            checkmd5 = new CheckMD5(proc, splashText, this);
        }

        partman = new PartMan(proc, core, *this, *crypto, appConf, appArgs, this);
        base = new Base(proc, core, *partman, appConf, appArgs);
        bootman = new BootMan(proc, core, *partman, *this, appConf, appArgs, this);
        swapman = new SwapMan(proc, core, *partman, *this, appConf, this);
        autopart = new AutoPart(proc, core, partman, *this, appConf, this);
        connect(autopart, &AutoPart::swapRequested, swapman, &SwapMan::selectSwapFile);
        partman->autopart = autopart;
        replacer = new Replacer(proc, partman, *this, *crypto, appConf);
        connect(replacer, &Replacer::scanningChanged, this, [this](bool busy) {
            if (currentPageIndex != Step::REPLACE) return;
            if (ui::Context::isGUI()) {
                gui.widgetStack->setEnabled(!busy);
                gui.pushBack->setEnabled(!busy);
                if (busy) gui.widgetStack->setCursor(Qt::WaitCursor);
                else gui.widgetStack->unsetCursor();
            } else {
                clear();
                renderCurrentPage();
                refresh();
            }
        });
    }

    setupkeyboardbutton();

    oobe = new Oobe(proc, core, *this, appConf, oem, modeOOBE, pretend, this);
    connect(oobe, &Oobe::servicesRequested, this, [this] { gotoPage(Step::SERVICES); });
    registerPages();

    if (modeOOBE) loadConfig(2);
    else {
        // Build disk widgets
        partman->scan();
        autopart->scan();
        replacer->scan(false);
        autopart->selectDefaultMode(replacer->available());
        // Override with whatever is in the config.
        loadConfig(1);
    }

    // Wait for any outstanding MD5 checks to finish.
    if (checkmd5) {
        checkmd5->wait(); // On error this throws an exception.
        delete checkmd5;
        checkmd5 = nullptr;
    }

    int firstPage = Step::TERMS;
    if (pretend && appArgs.isSet(u"test-page"_s)) {
        const int requested = Wizard::pageNames().indexOf(appArgs.value(u"test-page"_s).toLower());
        if (requested >= 0 && !(modeOOBE && requested > Step::TERMS && requested < Step::SERVICES)) {
            firstPage = requested;
        }
    }
    if (!modeOOBE && pretend && firstPage >= Step::BOOT && firstPage <= Step::OLDHOME) {
        bootman->buildBootLists();
        swapman->setupDefaults();
        loadConfig(2);
    }
    gotoPage(firstPage);
}

// turn auto-mount off and on
void MInstall::setupAutoMount(bool enabled)
{
    proc.log(__PRETTY_FUNCTION__, MProcess::LOG_MARKER);

    if (autoMountEnabled == enabled) return;
    // check if the systemctl program is present
    bool have_sysctl = false;
    const QStringList &envpath = QProcessEnvironment::systemEnvironment().value(u"PATH"_s).split(':');
    for (const QString &path : envpath) {
        if (QFileInfo(path + "/systemctl"_L1).isExecutable()) {
            have_sysctl = true;
            break;
        }
    }
    // check if udisksd is running.
    bool udisksd_running = false;
    if (proc.shell(u"ps -e | grep 'udisksd'"_s)) udisksd_running = true;
    // create a list of rules files that are being temporarily overridden
    QStringList udev_temp_mdadm_rules;
    if (QFileInfo(u"/run/udev"_s).isDir()) {
        proc.shell(u"grep -El '^[^#].*mdadm (-I|--incremental)' /lib/udev/rules.d/*"_s, nullptr, true);
        udev_temp_mdadm_rules = proc.readOutLines();
        for (QString &rule : udev_temp_mdadm_rules) {
            rule.replace("/lib/udev"_L1, "/run/udev"_L1);
        }
    }

    // auto-mount setup
    if (!enabled) {
        // disable auto-mount
        if (have_sysctl) {
            // Use systemctl to prevent automount by masking currently unmasked mount points
            proc.shell(u"systemctl list-units --full --all -t mount --no-legend --plain 2>/dev/null"
                " | grep -v masked | cut -f1 -d' ' | grep -Ev '^(dev-hugepages|dev-mqueue|proc-sys-fs-binfmt_misc"
                    "|run-user-.*-gvfs|sys-fs-fuse-connections|sys-kernel-config|sys-kernel-debug)'"_s, nullptr, true);
            const QStringList &maskedMounts = proc.readOutLines();
            if (!maskedMounts.isEmpty()) {
                proc.exec(u"systemctl"_s, QStringList({u"--runtime"_s, u"mask"_s, u"--quiet"_s, u"--"_s}) + maskedMounts);
            }
        }
        // create temporary blank overrides for all udev rules which
        // automatically start Linux Software RAID array members
        core.mkpath(u"/run/udev/rules.d"_s);
        for (const QString &rule : std::as_const(udev_temp_mdadm_rules)) {
            proc.exec(u"touch"_s, {rule});
        }

        if (udisksd_running) {
            proc.shell(
                u"echo -e '#\n"
                u"# This file contains custom mount options for udisks 2.x\n"
                u"#\n"
                u"# Skip if not a block device or if requested by other rules\n"
                u"#\n"
                u"SUBSYSTEM!=\"block\", GOTO=\"udisks_no_automount_options_end\"\n"
                u"ENV{DM_MULTIPATH_DEVICE_PATH}==\"1\", "
                u"GOTO=\"udisks_no_automount_options_end\"\n"
                u"ENV{DM_UDEV_DISABLE_OTHER_RULES_FLAG}==\"?*\", "
                u"GOTO=\"udisks_no_automount_options_end\"\n"
                u"\n"
                u"# disable automounting during minstall-launcher run\n"
                u"# activate with\n"
                u"# sudo udevadm control --reload\n"
                u"# sudo udevadm trigger\n"
                u"\n"
                u"SUBSYSTEM==\"block\", ENV{UDISKS_IGNORE}=\"1\"\n"
                u"\n"
                u"LABEL=\"udisks_no_automount_options_end\"'"
                u" > /run/udev/rules.d/99-mx-automount-inhibit.rules"_s
                );
            proc.exec(u"udevadm"_s, {u"control"_s, u"--reload"_s});
            proc.exec(u"udevadm"_s, {u"trigger"_s, u"--subsystem-match=block"_s});
        }
    } else {
        // enable auto-mount
        if (udisksd_running) {
            proc.exec(u"rm"_s, {u"-f"_s, u"/run/udev/rules.d/99-mx-automount-inhibit.rules"_s});
            proc.exec(u"udevadm"_s, {u"control"_s, u"--reload"_s});
            // For partitions to appear in the file manager.
            proc.exec(u"udevadm"_s, {u"trigger"_s});
        }
        // clear the rules that were temporarily overridden
        for (const QString &rule : std::as_const(udev_temp_mdadm_rules)) {
            proc.shell("rm -f "_L1 + rule); // TODO: check if each rule is a single file name.
        }

        // Use systemctl to restore that status of any mount points changed above
        if (have_sysctl && !listMaskedMounts.isEmpty()) {
            proc.shell(u"systemctl --runtime unmask --quiet -- $MOUNTLIST"_s);
        }
    }
    autoMountEnabled = enabled;
}

// process the next phase of installation if possible
void MInstall::processNextPhase() noexcept
{
    try {
        gui.widgetStack->setEnabled(true);
        if (proc.halted()) throw ""; // Abortion
        if (pretend) {
            pretendNextPhase();
            return;
        }
        if (!modeOOBE && phase == PH_READY) { // no install started yet
            phase = PH_PREPARING;
            proc.advance(-1, -1);
            proc.status(tr("Preparing to install %1").arg(PROJECTNAME));

            // Start zram swap. In particular, the Argon2id KDF for LUKS uses a lot of memory.
            swapman->setupZRam();

            if (!partman->checkTargetDrivesOK()) throw "";

            // the core of the installation
            phase = PH_INSTALLING;
            proc.advance(11, partman->countPrepSteps());
            partman->prepStorage();
            base->install();
            if (gui.widgetStack->currentIndex() != Step::TIPS) {
                gui.progInstall->setEnabled(false);
                // Using proc.status() prepends the percentage to the text.
                gui.progInstall->setFormat(tr("Paused for required operator input"));
                proc.log(gui.progInstall->format(), MProcess::LOG_STATUS);
                QApplication::beep();
            }
            phase = PH_WAITING_FOR_INFO;
        }
        if (phase == PH_WAITING_FOR_INFO && gui.widgetStack->currentIndex() == Step::TIPS) {
            phase = PH_CONFIGURING;
            gui.progInstall->setEnabled(true);
            gui.pushBack->setEnabled(false);

            proc.advance(1, 1);
            proc.status(tr("Setting system configuration"));
            if (oem) oobe->enable();
            oobe->process();
            if (!modeOOBE) {
                saveConfig();
            }
            proc.exec(u"sync"_s); // the sync(2) system call will block the GUI
            QStringList grubextra;
            swapman->install(grubextra);
            bootman->install(grubextra, autopart->replacing());

            proc.advance(1, 1);
            proc.status(tr("Cleaning up"));
            cleanup();

            phase = PH_FINISHED;
            proc.status(tr("Finished"));
            if (appArgs.isSet(u"reboot"_s)) {
                runShutdown(u"reboot"_s);
            }
            if (appArgs.isSet(u"poweroff"_s)) {
                runShutdown(u"poweroff"_s);
            }
            if (restart.value().toBool()) {
                if (confirmRebootCountdown()) {
                    runShutdown(u"reboot"_s);
                    tui_exitRequested = true;
                    qApp->exit(EXIT_SUCCESS);
                    return;
                }
                restart.setValue(false);
            }
            gotoPage(Step::END);
        }
        // This OOBE phase is only run under --oobe mode.
        if (modeOOBE && phase == PH_READY) {
            phase = PH_OUT_OF_BOX;
            splashText.setValue(tr("Configuring system. Please wait."));
            gotoPage(Step::SPLASH);
            oobe->process();
            phase = PH_FINISHED;
            splashText.setValue(tr("Configuration complete. Restarting system."));
            const QString rebootCmd = QFileInfo(u"/usr/bin/reboot"_s).isExecutable()
                ? u"/usr/bin/reboot"_s : u"/usr/sbin/reboot"_s;
            proc.exec(rebootCmd);
        }
    } catch (const char *msg) {
        if (!msg || !msg[0] || abortion) {
            msg = QT_TR_NOOP("The installation was aborted.");
        }
        proc.log("FAILED Phase "_L1 + QString::number(phase) + " - "_L1 + msg, MProcess::LOG_FAIL);

        const bool closing = (abortion == AB_CLOSING);
        splashText.setValue(tr(msg));
        abortUI(false, closing);
        proc.unhalt();
        if (!modeOOBE) {
            saveConfig();
            cleanup();
        }

        abortion = AB_ABORTED;
        abortEndUI(closing);
    }
}

void MInstall::pretendNextPhase() noexcept
{
    if (phase == PH_READY) {
        if (modeOOBE) phase = PH_FINISHED;
        else {
            phase = PH_INSTALLING;
            proc.status(tr("Pretending to install %1").arg(PROJECTNAME));
            phase = PH_WAITING_FOR_INFO;
        }
    }
    if (phase == PH_WAITING_FOR_INFO && gui.widgetStack->currentIndex() == Step::TIPS) {
        saveConfig();
        phase = PH_FINISHED;
        gotoPage(Step::END);
    }
}

void MInstall::loadConfig(int stage) noexcept
{
    MSettings config(configFile, false);

    if (stage == 1) {
        // Storage and partition management
        autopart->manageConfig(config);
        partman->loadConfig(config);
        crypto->manageConfig(config);
    } else if (stage == 2) {
        configurationLoaded = true;
        if (!modeOOBE) {
            bootman->manageConfig(config);
            swapman->manageConfig(config);
        }
        if (!oem) {
            oobe->manageConfig(config);
        }
    }

    if (!config.good) {
        if (ui::Context::isGUI()) {
            QMessageBox msgbox(this);
            msgbox.setIcon(QMessageBox::Critical);
            msgbox.setText(tr("Invalid settings found in configuration file (%1).").arg(configFile));
            msgbox.setInformativeText(tr("Please review marked fields as you encounter them."));
            msgbox.exec();
        } else {
            ui::QMessageBox::critical(nullptr,
                tr("Error"),
                tr("Invalid settings found in configuration file (%1).\nPlease review marked fields as you encounter them.").arg(configFile));
        }
    }
}
void MInstall::saveConfig() noexcept
{
    configFile = pretend ? "./minstall.conf"_L1 : "/mnt/antiX/etc/minstall.conf"_L1;
    QFile::rename(configFile, configFile+".bak"_L1);
    MSettings config(configFile, true);

    config.setString(u"Version"_s, u"" CODEBASE_VERSION ""_s);
    config.setString(u"Product"_s, PROJECTNAME + ' ' + PROJECTVERSION);

    autopart->manageConfig(config);
    if (!autopart->entireDrive()) partman->saveConfig(config);
    crypto->manageConfig(config);

    bootman->manageConfig(config);
    swapman->manageConfig(config);
    if (!oem) {
        oobe->manageConfig(config);
    }

    config.dumpDebug();
    if (!pretend) {
        config.closeAndCopyTo(u"/etc/minstalled.conf"_s);
        chmod(configFile.toUtf8().constData(), 0600);
    }
}

// logic displaying pages
int MInstall::showPage(int curr, int next) noexcept
{
    if (next == Step::SPLASH) { // Enter splash screen
        gui.boxMain->setCursor(Qt::WaitCursor);
        appConf.setSection(u"GUI"_s);
        if (ui::Context::isGUI() && !throbber && appConf.getBoolean(u"SplashThrobber"_s, true)) {
            throbber = new Throbber(forms[Step::SPLASH].gui->editorFor(&splashText));
        }
        appConf.setSection();
    } else if (curr == Step::SPLASH) { // Leave splash screen
        splashText.setValue(QString());
        if (throbber) {
            delete throbber;
            throbber = nullptr;
        }
        gui.boxMain->unsetCursor();
    } else if (const auto form = forms.constFind(curr); form != forms.cend()) {
        if (next > curr) {
            const ui::FormError error = form->page->validate(ui::Stage::Forward, automatic);
            if (error.field) {
                if (form->tui) {
                    form->tui->showError(error);
                } else {
                    nextFocus = form->gui->editorFor(error.field);
                    if (!error.message.isEmpty()) {
                        QMessageBox msgbox(this);
                        msgbox.setIcon(QMessageBox::Critical);
                        msgbox.setText(error.message);
                        msgbox.setInformativeText(error.detail);
                        msgbox.exec();
                    }
                }
                return curr;
            }
        }
        return form->onLeave ? form->onLeave(next) : next;
    }
    return next;
}

void MInstall::pageDisplayed(int next) noexcept
{
    if (!ui::Context::isGUI()) return;
    bool enableBack = true, enableNext = true;
    if (!modeOOBE) {
        gui.boxInstall->setVisible(next >= Step::BOOT && next <= Step::TIPS);
        if (next != Step::TIPS) ixTipStart = ixTip;
    }
    gui.pushNext->setDefault(next != Step::CONFIRM);
    const auto form = forms.constFind(next);
    if (form != forms.cend()) {
        if (next != Step::SPLASH || phase <= PH_READY) gui.textHelp->setText(form->page->help);
        enableNext = pageAllowsNext(next, *form->page);
    }
    switch (next) {
    case Step::CONFIRM: // Confirmation and review.
        if (!automatic) {
            core.sleep(500, true); // Prevent accidentally skipping the confirmation.
        }
        break;

    case Step::BOOT: // Start of installation.
        enableBack = false;
        break;

    case Step::SWAP:
        enableBack = advanced;
        break;

    case Step::END:
        gui.pushClose->setEnabled(false);
        break;
    }

    gui.pushBack->setEnabled(enableBack);
    gui.pushNext->setEnabled(enableNext);
}

void MInstall::gotoPage(int next) noexcept
{
    if (replacer && replacer->scanning()) return;
    if (ui::Context::isGUI()) {
        gui.pushBack->setEnabled(false);
        gui.pushNext->setEnabled(false);
        gui.widgetStack->setEnabled(false);
    }

    int curr = ui::Context::isGUI() ? gui.widgetStack->currentIndex() : currentPageIndex;
    next = showPage(curr, next);

    if (oobe && !configurationLoaded && next >= Step::SERVICES && next <= Step::OLDHOME) {
        loadConfig(2);
    }
    if (auto *form = terminalForm(curr); form && curr != next) form->leave();

    const auto form = forms.constFind(next);
    if (curr != next && form != forms.cend()) {
        if (form->onEnter) form->onEnter();
        if (form->gui && !nextFocus && form->page->initialFocus)
            nextFocus = form->gui->editorFor(form->page->initialFocus);
    }

    // Track current page for TUI rendering
    if (next <= Step::END) currentPageIndex = next;

    if (ui::Context::isTUI() && next <= Step::END) {
        gui.widgetStack->setCurrentIndex(next);
        clear();  // Clear screen before rendering new page
        mvprintw(0, 0, "%s (TUI Mode) - Press ESC to quit (Ctrl-P = Back, Ctrl-N = Next)", QApplication::applicationDisplayName().toUtf8().constData());
        mvprintw(1, 0, "========================================================");
        renderCurrentPage();

        // Show different footer based on page
        int maxY, maxX;
        getmaxyx(stdscr, maxY, maxX);
        (void)maxX;
        if (next == Step::TIPS) {
            mvprintw(maxY - 1, 0, "Installation in progress - please wait");
        } else {
            mvprintw(maxY - 1, 0, "SPACE: Toggle | ESC: Quit | Ctrl-P: Back | Ctrl-N: Next");
        }

        refresh();
    }

    if (ui::Context::isGUI()) {
        // modify ui for standard cases
        gui.pushClose->setHidden(next == 0);
        gui.pushBack->setHidden(next <= 1);
        gui.pushNext->setHidden(next == 0);

        QSize isize = gui.pushNext->iconSize();
        isize.setWidth(isize.height());
        if (next >= Step::END) {
            // entering the last page
            gui.pushBack->hide();
            gui.pushNext->setText(tr("Finish"));
        } else if (form != forms.cend() && !form->page->nextLabel.isEmpty()) {
            isize.setWidth(0);
            gui.pushNext->setText(form->page->nextLabel);
        } else {
            gui.pushNext->setText(tr("Next"));
        }
        gui.pushNext->setIconSize(isize);
    }

    if (next > Step::END) {
        // finished
        if (ui::Context::isGUI()) {
            qApp->setOverrideCursor(Qt::WaitCursor);
        }

        if (!pretend && restart.value().toBool()) {
            if (!confirmRebootCountdown()) {
                // User cancelled the restart — abort the finish and stay in place.
                if (ui::Context::isGUI()) {
                    qApp->restoreOverrideCursor();
                    gui.widgetStack->setEnabled(true);
                    gui.pushNext->setEnabled(true);
                    gui.pushBack->setEnabled(true);
                }
                currentPageIndex = curr;
                return;
            }
            runShutdown(u"reboot"_s);
        }
        tui_exitRequested = true;
        qApp->exit(EXIT_SUCCESS);
        return;
    }

    // display the next page
    if (ui::Context::isGUI()) {
        gui.widgetStack->setCurrentIndex(next);
    }
    // TUI mode: page switching happens in event loop via renderCurrentPage()
    qApp->processEvents();

    // anything to do after displaying the page
    if (ui::Context::isGUI()) {
        pageDisplayed(next);
        gui.widgetStack->setEnabled(true);
        if (nextFocus) {
            nextFocus->setFocus();
            nextFocus = nullptr;
        }
    }

    if (curr != next && form != forms.cend() && form->onShown) form->onShown();

    // automatic installation (GUI only)
    if (ui::Context::isGUI() && automatic) {
        if (!MSettings::isBadWidget(gui.widgetStack->currentWidget()) && next > curr) {
            QTimer::singleShot(0, gui.pushNext, &QPushButton::click);
        } else if (curr!=0) { // failed validation
            automatic = false;
        }
    }
    // automatic installation (TUI)
    if (ui::Context::isTUI() && automatic) {
        if (!MSettings::isBadWidget(gui.widgetStack->currentWidget()) && next > curr) {
            if (next != Step::TIPS && next != Step::END && tui_deferredPage < 0) {
                tui_deferredPage = next + 1;
            }
        } else if (curr != 0) { // failed validation
            automatic = false;
        }
    }

    // process next installation phase (skip in TUI pretend mode)
    if (ui::Context::isGUI()) {
        if (next == Step::BOOT || next == Step::TIPS || (!advanced && next == Step::SWAP)) {
            processNextPhase();
        }
    } else {
        // In TUI mode, only start installation on TIPS page (after all config is gathered)
        if (next == Step::TIPS) {
            processNextPhase();
        }
    }
}

/////////////////////////////////////////////////////////////////////////
// event handlers

bool MInstall::eventFilter(QObject *watched, QEvent *event) noexcept
{
    if (watched == gui.textHelp && event->type() == QEvent::Paint) {
        // Draw the help pane backdrop image, which goes through the alpha-channel background.
        QPainter painter(gui.textHelp);
        painter.setRenderHints(QPainter::Antialiasing);
        painter.drawPixmap(gui.textHelp->viewport()->rect(), helpBackdrop, helpBackdrop.rect());
    }
    return QDialog::eventFilter(watched, event);
}

void MInstall::changeEvent(QEvent *event) noexcept
{
    const QEvent::Type etype = event->type();
    if (etype == QEvent::ApplicationPaletteChange || etype == QEvent::PaletteChange || etype == QEvent::StyleChange) {
        QPalette pal = qApp->palette(gui.textHelp);
        QColor col = pal.color(QPalette::Base);
        col.setAlpha(200);
        pal.setColor(QPalette::Base, col);
        gui.textHelp->setPalette(pal);
    }
}

void MInstall::closeEvent(QCloseEvent *event) noexcept
{
    if (phase > PH_READY && phase < PH_FINISHED && abortion != AB_ABORTED) {
        // Currently installing, could be pending abortion (but not finished aborting).
        event->ignore();
        abortUI(true, true);
    } else if (modeOOBE) {
        // Shutdown for pending or fully aborted OOBE
        event->ignore();
        splashText.setValue(QString());
        gotoPage(Step::SPLASH);
        proc.unhalt();
        if (!pretend) {
            const QString shutdownCmd = QFileInfo(u"/usr/bin/shutdown"_s).isExecutable()
                ? u"/usr/bin/shutdown"_s : u"/usr/sbin/shutdown"_s;
            proc.exec(shutdownCmd, {u"-hP"_s, u"now"_s});
        }
    } else {
        // Fully aborted installation (but not OOBE).
        event->accept();
        if (phase == PH_STARTUP) proc.halt(true);
        if (checkmd5) checkmd5->halt(true);
    }
}

// Override QDialog::reject() so Escape won't close the window.
void MInstall::reject() noexcept
{
    if (checkmd5) checkmd5->halt();
}

void MInstall::abortUI(bool manual, bool closing) noexcept
{
    // ask for confirmation when installing (except for some steps that don't need confirmation)
    if (abortion != AB_NO_ABORT) return; // Don't abort an abortion.
    else if (phase > PH_READY && phase < PH_FINISHED) {
        if (manual) {
            QMessageBox msgbox(this);
            msgbox.setIcon(QMessageBox::Warning);
            msgbox.setText(tr("The installation and configuration is incomplete."));
            msgbox.setInformativeText(tr("Do you really want to stop now?"));
            msgbox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
            msgbox.setDefaultButton(QMessageBox::No);
            if (msgbox.exec() == QMessageBox::No) return;
            proc.log(u"MANUALLY ABORTED"_s, MProcess::LOG_FAIL);
        }
    }
    // At this point the abortion has not been cancelled.
    abortion = closing ? AB_CLOSING : AB_ABORTING;
    gotoPage(Step::SPLASH);
    proc.halt(true);
    // Early phase bump if waiting on input, to trigger abortion cleanup.
    if (manual && phase == PH_WAITING_FOR_INFO) processNextPhase();
}
void MInstall::abortEndUI(bool closenow) noexcept
{
    if (closenow) qApp->exit(EXIT_FAILURE); // this->close() doesn't work.
    else {
        if (throbber) {
            delete throbber;
            throbber = nullptr;
        }
        gui.boxMain->unsetCursor();
        // Close should be the right button at this stage.
        disconnect(gui.pushNext);
        connect(gui.pushNext, &QPushButton::clicked, this, &MInstall::close);
        gui.pushNext->setText(gui.pushClose->text());
        gui.pushNext->show();
    }
}

// run before closing the app, do some cleanup
void MInstall::cleanup()
{
    proc.log(__PRETTY_FUNCTION__, MProcess::LOG_MARKER);
    if (pretend) return;

    const char *destlog = "/mnt/antiX/var/log/minstall.log";
    QFile::remove(destlog);
    bool ok = QFile::copy(u"/var/log/minstall.log"_s, destlog);
    if (ok) ok = (chmod(destlog, 0400) == 0);
    if (!ok) proc.log(u"Failed to copy the installation log to the target."_s, MProcess::LOG_FAIL);

    proc.exec(u"rm"_s, {u"-rf"_s, u"/mnt/antiX/mnt/antiX"_s});
    if (!mountkeep) partman->clearWorkArea();
    setupAutoMount(true);
}

void MInstall::progressUpdate(int value) noexcept
{
    int newtip = 0;
    if (ixTipStart < 0) {
        ixTipStart = 0; // First invocation of this function.
    } else {
        if (gui.widgetStack->currentIndex() != Step::TIPS) {
            iLastProgress = -1;
            return; // No point loading a new tip when will be invisible.
        } else if (iLastProgress < 0) {
            iLastProgress = value; // First invocation since progress page last shown.
        }
        static constexpr int tipcount = 5;
        newtip = tipcount;
        if (ixTipStart < tipcount) {
            int imax = (gui.progInstall->maximum() - iLastProgress) / (tipcount - ixTipStart);
            if (imax != 0) {
                newtip = ixTipStart + (value - iLastProgress) / imax;
            }
        }
        if (newtip == ixTip) {
            return; // No point loading a tip that is already visible.
        }
    }
    ixTip = newtip;

    switch(newtip)
    {
    case 0:
        tipText.setValue(tr("<p><b>Getting Help</b><br/>"
                             "Basic information about %1 is at %2.</p><p>"
                             "There are volunteers to help you at the %3 forum, %4</p>"
                             "<p>If you ask for help, please remember to describe your problem and your computer "
                             "in some detail. Usually statements like 'it didn't work' are not helpful.</p>").arg(PROJECTNAME, PROJECTURL, PROJECTSHORTNAME, PROJECTFORUM));
        break;

    case 1:
        tipText.setValue(tr("<p><b>Repairing Your Installation</b><br/>"
                             "If %1 stops working from the hard drive, sometimes it's possible to fix the problem by booting from LiveDVD or LiveUSB and running one of the included utilities in %1 or by using one of the regular Linux tools to repair the system.</p>"
                             "<p>You can also use your %1 LiveDVD or LiveUSB to recover data from MS-Windows systems!</p>").arg(PROJECTNAME));
        break;

    case 3:
        tipText.setValue(tr("<p><b>Adjusting Your Sound Mixer</b><br/>"
                             " %1 attempts to configure the sound mixer for you but sometimes it will be "
                             "necessary for you to turn up volumes and unmute channels in the mixer "
                             "in order to hear sound.</p> "
                             "<p>The mixer shortcut is located in the menu. Click on it to open the mixer. </p>").arg(PROJECTNAME));
        break;

    case 4:
        tipText.setValue(tr("<p><b>Keep Your Copy of %1 up-to-date</b><br/>"
                             "For more information and updates please visit</p><p> %2</p>").arg(PROJECTNAME, PROJECTFORUM));
        break;

    default:
        tipText.setValue(tr("<p><b>Special Thanks</b><br/>Thanks to everyone who has chosen to support %1 with their time, money, suggestions, work, praise, ideas, promotion, and/or encouragement.</p>"
                             "<p>Without you there would be no %1.</p>"
                             "<p>%2 Dev Team</p>").arg(PROJECTNAME, PROJECTSHORTNAME));
        break;
    }
}

void MInstall::setupkeyboardbutton() noexcept
{
    const MIni ini(u"/etc/default/keyboard"_s, MIni::ReadOnly);
    termsText.setValue(tr("%1 is an independent Linux distribution based on Debian Stable.\n\n"
        "%1 uses some components from MEPIS Linux which are released under an Apache free license."
        " Some MEPIS components have been modified for %1.\n\nEnjoy using %1").arg(PROJECTNAME) + "\n\n"_L1 + QCoreApplication::translate("MeInstall", "Keyboard Settings")
        + "\n"_L1 + QCoreApplication::translate("MeInstall", "Model:") + ' ' + ini.getString(u"XKBMODEL"_s)
        + "\n"_L1 + QCoreApplication::translate("MeInstall", "Layout:") + ' ' + ini.getString(u"XKBLAYOUT"_s)
        + "\n"_L1 + QCoreApplication::translate("MeInstall", "Variant:") + ' ' + ini.getString(u"XKBVARIANT"_s));

}

void MInstall::runKeyboardSetup() noexcept
{
    this->setEnabled(false);
    if (proc.shell(u"command -v  system-keyboard-qt >/dev/null 2>&1"_s)) {
        proc.exec(u"system-keyboard-qt"_s);
    } else {
        proc.shell(u"env GTK_THEME='Adwaita' fskbsetting"_s);
    }
    setupkeyboardbutton();
    this->setEnabled(true);
}

// TUI Functions

bool MInstall::processDeferredActions() noexcept
{
    if (!ui::Context::isTUI()) {
        return false;
    }

    if (tui_deferredPage >= 0) {
        const int target = tui_deferredPage;
        tui_deferredPage = -1;
        gotoPage(target);
        return true;
    }
    return false;
}

void MInstall::renderProgressBar() noexcept
{
    // Progress bar + status on same line
    const int barWidth = 40;
    const int maxVal = gui.progInstall->maximum() > 0 ? gui.progInstall->maximum() : 100;
    const int value = qBound(0, gui.progInstall->value(), maxVal);
    const int filled = (value * barWidth) / maxVal;
    const int percent = (value * 100) / maxVal;

    QString status = gui.progInstall->format();
    if (status.contains("%p"_L1)) {
        status.replace("%p"_L1, QString::number(percent));
    }
    if (status.isEmpty()) {
        status = tr("Installing...");
    }

    // Add spinner inside the progress bar between filled and empty portions
    const char spinnerChars[] = "|/-\\";
    const char spin = spinnerChars[tui_spinnerTick % 4];

    QString bar = "["_L1 + QString(filled, '#') + spin + QString(barWidth - filled, ' ') + "]"_L1;

    const QString line = QString("%1 %2").arg(bar, status);
    mvaddstr(3, 2, line.left(qMax(0, COLS - 3)).toUtf8().constData());
}

void MInstall::renderCurrentPage() noexcept
{
    if (!ui::Context::isTUI()) {
        return;  // Only for TUI mode
    }

    // Render based on current page
    if (auto *form = terminalForm(currentPageIndex)) {
        form->render();
        if (currentPageIndex == Step::TIPS) renderProgressBar();
        return;
    }

}

void MInstall::advanceTui() noexcept
{
    gotoPage(currentPageIndex + 1);
}

void MInstall::handleInput(int key) noexcept
{
    if (!ui::Context::isTUI()) {
        return;
    }

    // Handle input based on current page
    if (auto *form = terminalForm(currentPageIndex)) {
        if ((key != TUI_KEY_ALT_LEFT || form->popupOpen()) && form->handleControlKey(key)) return;
        if ((key == TUI_KEY_ALT_LEFT || (key == KEY_BACKSPACE && !form->editingText())) && !canGoBack()) return;
        if (currentPageIndex == Step::TIPS && (key == '\n' || key == KEY_ENTER)) return;
        if ((currentPageIndex == Step::SPLASH || currentPageIndex == Step::TERMS) && key == ' ') key = '\n';
        if (key == TUI_KEY_ALT_LEFT || (key == KEY_BACKSPACE && !form->editingText())) {
            gotoPage(currentPageIndex - 1);
        } else if (key == '\n' || key == KEY_ENTER) {
            gotoPage(currentPageIndex + 1);
        } else {
            form->handleKey(key);
        }
        return;
    }
}

void MInstall::handleMouse(int mouseY, int mouseX, int mouseState) noexcept
{
    if (!ui::Context::isTUI()) {
        return;
    }

    if (!(mouseState & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED))) {
        return;
    }

    if (auto *form = terminalForm(currentPageIndex)) {
        form->handleMouse(mouseY, mouseX, mouseState);
        return;
    }
}
