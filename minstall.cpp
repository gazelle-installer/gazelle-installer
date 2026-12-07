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
#include <QStandardPaths>
#include <QScopeGuard>
#include <QFile>
#include <QFileInfo>
#include "ui/qmessagebox.h"
#include <QDebug>

#include "ui/msettings.h"
#include "ui/wizardshell.h"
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

#include "minstall.h"

#include <QApplication>

// CODEBASE_VERSION should come from compiler flags.
#ifndef CODEBASE_VERSION
    #define CODEBASE_VERSION "0.0"
#endif

using namespace Qt::Literals::StringLiterals;

using Wizard::Step;

MInstall::MInstall(MIni &acfg, const QCommandLineParser &args, const QString &cfgfile, QWidget *parent) noexcept
    : QDialog(parent, Qt::Window), proc(this), core(proc), appConf(acfg), appArgs(args), configFile(cfgfile)
{
    advanced = args.isSet(u"advanced"_s);
    modeOOBE = args.isSet(u"oobe"_s);
    pretend = args.isSet(u"pretend"_s);
    if (!modeOOBE) {
        automatic = args.isSet(u"auto"_s);
        oem = args.isSet(u"oem"_s);
        mountkeep = args.isSet(u"mount-keep"_s);
    } else {
        automatic = oem = false;
    }

    // setup system variables
    PROJECTNAME = appConf.getString(u"Name"_s);
    PROJECTSHORTNAME = appConf.getString(u"ShortName"_s);
    PROJECTVERSION = appConf.getString(u"Version"_s);
    appConf.setSection(u"Links"_s);
    PROJECTURL = appConf.getString(u"Website"_s);
    PROJECTFORUM = appConf.getString(u"Forum"_s);
    appConf.setSection();

    shell = WizardShell::create(*this, proc, appConf);
    connect(shell.get(), &WizardShell::abortRequested, this, [this] { abortUI(true, false); });
    connect(shell.get(), &WizardShell::progressChanged, this, &MInstall::progressUpdate);
    setupInstallerPages();
    forms.insert(Step::SPLASH, {
        .page = &splashPage,
        .traits = {.buttons = WizardPageTraits::Buttons::Hidden, .spaceConfirms = true},
        .allowBack = [] { return false; }
    });
    installForm(Step::SPLASH, forms[Step::SPLASH]);
    switchPage(Step::SPLASH, Navigation::Direct);

    shell->start([this] {
        try {
            if (!pretend) disableAutoMount(u"/run"_s);
            if (closeAccepted) return;
            startup();
            if (!closeAccepted) phase = PH_READY;
        } catch (const char *msg) {
            delete checkmd5;
            checkmd5 = nullptr;
            proc.unhalt();
            const bool closeNow = !msg || !*msg;
            if (closeAccepted || (closeNow && shell->graphical())) {
                if (shell->graphical()) abortEndUI(true);
                return;
            }

            const char *reason = closeNow ? QT_TR_NOOP("The installer could not start.") : msg;
            proc.log("FAILED START - "_L1 + reason, MProcess::LOG_FAIL);
            // Startup diagnostics are catalogued by the component that raised them.
            QString detail = closeNow ? tr(reason) : CheckMD5::tr(reason);
            if (!closeNow && detail == QLatin1StringView(reason)) detail = Base::tr(reason);
            if (shell->graphical()) {
                splashText.setValue(detail);
                abortEndUI(false);
            } else {
                ui::QMessageBox::critical(shell->dialogParent(), tr("Error"), detail);
                shell->exitWizard(EXIT_FAILURE);
            }
        }
    });
}

int MInstall::run()
{
    const int result = shell->run();
    restoreAutoMount();
    // Replacer also uses the installer process during destruction.
    proc.unhalt();
    return result;
}

bool MInstall::canGoBack() const noexcept
{
    return adjacentPage(currentPageIndex, -1) != currentPageIndex;
}

bool MInstall::canGoNext() const noexcept
{
    const auto form = forms.constFind(currentPageIndex);
    return form != forms.cend() && form->traits.buttons != WizardPageTraits::Buttons::Finish && pageAllowsNext(currentPageIndex);
}

bool MInstall::pageAllowsNext(int step) const
{
    const auto form = forms.constFind(step);
    if (form == forms.cend() || !form->traits.manualAdvance) return false;
    if (step == Step::CONFIRM && (!partman || !partman->plan.rowCount())) return false;
    return !form->page->validate(ui::Stage::Live).field;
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
    keyboardAction.visible = shell->graphical();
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
    const auto installing = [this] { return !modeOOBE; };
    const auto customLayout = [this] { return autopart && !autopart->entireDrive() && !autopart->replacing(); };
    const auto configureSystem = [this] { return !oem; };
    const auto configureUser = [this] { return !oem && !oobe->haveSnapshotUserAccounts; };
    const auto noBack = [] { return false; };
    forms.insert(QMap<int, RegisteredForm>{
        {Step::TERMS, {.page = &termsPage, .traits = {.buttons = WizardPageTraits::Buttons::NextOnly, .spaceConfirms = true}}},
        {Step::INSTALLATION, {
            .page = autopart ? &autopart->installationPage() : &unused,
            .isActive = installing,
            .beforeNext = [this] { return !autopart->entireDrive() || autopart->validate(automatic, PROJECTNAME); }
        }},
        {Step::REPLACE, {
            .page = replacer ? &replacer->replacePage() : &unused,
            .isActive = [this] { return autopart && autopart->replacing(); },
            .beforeNext = [this] { return replacer->preparePartMan() && preserveHome(); },
            .onBack = [this] { replacer->clean(); },
            .onShown = [this] { if (replacer) replacer->enterPage(); }
        }},
        {Step::PARTITIONS, {
            .page = partman ? &partman->partitionPage() : &unused,
            .isActive = customLayout,
            .beforeNext = [this] {
                if (partman->validate(automatic) && preserveHome()) return true;
                shell->focusPage(Step::PARTITIONS);
                return false;
            },
            .createQt = [this](QWidget *parent) { return partman->createPartitionEditor(parent); },
            .createTui = [this] {
                auto *editor = new ui::TuiPartitions(*partman, *crypto, this);
                connect(editor, &ui::TuiPartitions::apply, this, [this] { gotoPage(Step::PARTITIONS + 1); });
                return editor;
            }
        }},
        {Step::ENCRYPTION, {
            .page = &crypto->encryptionPage(),
            .isActive = [this] {
                if (!autopart || autopart->replacing()) return false;
                if (autopart->entireDrive()) return autopart->encrypted();
                for (PartMan::Iterator it(*partman); *it; it.next()) {
                    if ((*it)->willEncrypt()) return true;
                }
                return false;
            }
        }},
        {Step::CONFIRM, {
            .page = partman ? &partman->confirmationPage() : &unused,
            .traits = {.nextIsDefault = false, .nextDelayMs = 500},
            .isActive = installing,
            .beforeNext = [this, customLayout] {
                if (!partman->plan.rowCount()) return false;
                if (autopart->entireDrive() && !autopart->buildLayout()) {
                    ui::QMessageBox::critical(this, tr("Error"), tr("Cannot find selected drive."));
                    return false;
                }
                const bool custom = customLayout();
                if (custom) advanced = true;
                bootman->buildBootLists();
                swapman->setupDefaults(custom);
                loadConfig(2);
                if (bootman->bootPage().validate(ui::Stage::Live).field || MSettings::isBadWidget(shell->pageWidget(Step::BOOT))) advanced = true;
                return true;
            }
        }},
        {Step::BOOT, {
            .page = bootman ? &bootman->bootPage() : &unused,
            .isActive = [this] { return !modeOOBE && (advanced || !shell->graphical()); },
            .allowBack = noBack
        }},
        {Step::SWAP, {
            .page = swapman ? &swapman->swapPage() : &unused,
            .isActive = installing,
            .allowBack = [this] { return advanced; }
        }},
        {Step::SERVICES, {
            .page = &oobe->servicesPage(),
            .returnTo = Step::LOCALIZATION,
            .onEnter = [this] { oobe->beginServiceSelection(); },
            .onBack = [this] { oobe->cancelServiceSelection(); }
        }},
        {Step::NETWORK, {.page = &oobe->networkPage(), .isActive = configureSystem}},
        {Step::LOCALIZATION, {.page = &oobe->localizationPage(), .isActive = configureSystem}},
        {Step::USER, {
            .page = &oobe->userPage(),
            .isActive = configureUser,
            .beforeNext = [this] {
                haveOldHome = base && base->homes.contains(oobe->username());
                return true;
            }
        }},
        {Step::OLDHOME, {
            .page = &oobe->oldHomePage(),
            .isActive = [this, configureUser] { return configureUser() && haveOldHome; }
        }},
        {Step::TIPS, {
            .page = &tipsPage,
            .traits = {.installationProgress = true, .acceptsInputDuringAction = true, .manualAdvance = false},
            .allowBack = [this] { return shell->graphical() && phase < PH_CONFIGURING; },
            .beforeNext = [this] { return phase == PH_FINISHED; }
        }},
        {Step::END, {.page = &endPage, .traits = {.buttons = WizardPageTraits::Buttons::Finish}, .allowBack = noBack}}
    });
    for (auto it = forms.begin(); it != forms.end(); ++it) {
        it->traits.showProgressPanel = !modeOOBE && it.key() >= Step::BOOT && it.key() <= Step::TIPS;
        if (it.key() != Step::SPLASH) installForm(it.key(), it.value());
    }
    Q_ASSERT(shell->pageCount() == Step::END + 1);
}

void MInstall::installForm(int step, RegisteredForm &form)
{
    QString name = Wizard::pageNames().at(step);
    name[0] = name[0].toUpper();
    shell->installPage(step, u"page"_s + name, *form.page, modeOOBE ? nullptr : form.createQt, modeOOBE ? nullptr : form.createTui);
}

const ui::FormPage *MInstall::pageDefinition(int step) const
{
    const auto it = forms.constFind(step);
    return it == forms.cend() ? nullptr : it->page;
}

// Called after the installer becomes visible.
void MInstall::startup()
{
    proc.log(__PRETTY_FUNCTION__, MProcess::LOG_MARKER);
    crypto = new Crypto(proc, this);
    if (!modeOOBE) {
        // Check for a bad combination, like 32-bit ISO and 64-bit UEFI.
        const bool firmwareMismatch = core.detectEFI(true)==64 && core.detectArch()=="i686"_L1;
        if (closeAccepted) return;
        if (firmwareMismatch) {
            if (!shell->confirmFirmwareMismatch()) {
                shell->exitWizard(EXIT_FAILURE);
                return;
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

        partman = new PartMan(proc, core, *shell, *crypto, appConf, appArgs, this);
        base = new Base(proc, core, *partman, appConf, appArgs);
        if (closeAccepted) return;
        bootman = new BootMan(proc, core, *partman, *shell, appConf, appArgs, this);
        swapman = new SwapMan(proc, core, *partman, *shell, appConf, this);
        autopart = new AutoPart(proc, core, partman, *shell, appConf, this);
        connect(autopart, &AutoPart::swapRequested, swapman, &SwapMan::selectSwapFile);
        partman->autopart = autopart;
        replacer = new Replacer(proc, partman, *shell, *crypto, appConf);
        connect(replacer, &Replacer::scanningChanged, this, [this](bool busy) {
            if (currentPageIndex != Step::REPLACE) return;
            shell->setScanning(busy);
        });
    }

    if (closeAccepted) return;
    setupkeyboardbutton();

    oobe = new Oobe(proc, core, *shell, appConf, oem, modeOOBE, pretend, this);
    if (closeAccepted) return;
    connect(oobe, &Oobe::servicesRequested, this, [this] { switchPage(Step::SERVICES, Navigation::Direct); });
    registerPages();

    if (modeOOBE) loadConfig(2);
    else {
        // Build disk widgets
        partman->scan();
        if (closeAccepted) return;
        autopart->scan();
        if (closeAccepted) return;
        replacer->scan(false);
        if (closeAccepted) return;
        autopart->selectDefaultMode(replacer->available());
        // Override with whatever is in the config.
        loadConfig(1);
    }

    if (closeAccepted) return;
    // Wait for any outstanding MD5 checks to finish.
    if (checkmd5) {
        checkmd5->wait(); // On error this throws an exception.
        delete checkmd5;
        checkmd5 = nullptr;
    }

    if (closeAccepted) return;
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
    switchPage(firstPage, Navigation::Direct);
}

// Claim only new files, including when an existing override is a dangling symlink.
static bool createAutoMountRule(const QString &path, const QByteArray &contents = {})
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        if (!QFileInfo::exists(path) && !QFileInfo(path).isSymLink())
            qWarning() << "Cannot create automount rule" << path << file.errorString();
        return false;
    }
    if (file.write(contents) == contents.size() && file.flush()) return true;
    qWarning() << "Cannot write automount rule" << path << file.errorString();
    file.remove();
    return false;
}

void MInstall::disableAutoMount(const QString &runDir)
{
    proc.log(__PRETTY_FUNCTION__, MProcess::LOG_MARKER);
    if (!QStandardPaths::findExecutable(u"systemctl"_s).isEmpty()) {
        proc.shell(u"systemctl list-units --full --all -t mount --no-legend --plain 2>/dev/null"
            " | grep -v masked | cut -f1 -d' ' | grep -Ev '^(dev-hugepages|dev-mqueue|proc-sys-fs-binfmt_misc"
                "|run-user-.*-gvfs|sys-fs-fuse-connections|sys-kernel-config|sys-kernel-debug)'"_s, nullptr, true);
        const QString unitDir = runDir + "/systemd/system/"_L1;
        QStringList candidates;
        for (const QString &unit : proc.readOutLines()) {
            const QFileInfo file(unitDir + unit);
            if (!file.exists() && !file.isSymLink()) candidates.append(unit);
        }
        if (!candidates.isEmpty()) {
            const auto recordMasks = qScopeGuard([&] {
                // A failed or interrupted batch can already have installed some masks.
                for (const QString &unit : std::as_const(candidates)) {
                    if (QFileInfo(unitDir + unit).symLinkTarget() == "/dev/null"_L1) maskedMounts.append(unit);
                }
            });
            proc.exec(u"systemctl"_s, QStringList{u"--runtime"_s, u"mask"_s, u"--quiet"_s, u"--"_s} + candidates);
        }
    }

    const bool udisksRunning = proc.shell(u"ps -e | grep 'udisksd'"_s);
    const QString udevDir = runDir + "/udev"_L1;
    QStringList vendorRules;
    if (QFileInfo(udevDir).isDir()) {
        proc.shell(u"grep -El '^[^#].*mdadm (-I|--incremental)' /lib/udev/rules.d/*"_s, nullptr, true);
        vendorRules = proc.readOutLines();
    }
    const QString rulesDir = udevDir + "/rules.d/"_L1;
    if (!core.mkpath(rulesDir)) return;
    for (const QString &rule : std::as_const(vendorRules)) {
        const QString path = rulesDir + QFileInfo(rule).fileName();
        if (createAutoMountRule(path)) createdRuleOverrides.append(path);
    }

    if (udisksRunning) {
        const QString path = rulesDir + "99-mx-automount-inhibit.rules"_L1;
        if (createAutoMountRule(path, R"(# Disable automounting during the installation.
SUBSYSTEM!="block", GOTO="udisks_no_automount_options_end"
ENV{DM_MULTIPATH_DEVICE_PATH}=="1", GOTO="udisks_no_automount_options_end"
ENV{DM_UDEV_DISABLE_OTHER_RULES_FLAG}=="?*", GOTO="udisks_no_automount_options_end"
SUBSYSTEM=="block", ENV{UDISKS_IGNORE}="1"
LABEL="udisks_no_automount_options_end"
)")) {
            createdInhibitRule = path;
            proc.exec(u"udevadm"_s, {u"control"_s, u"--reload"_s});
            proc.exec(u"udevadm"_s, {u"trigger"_s, u"--subsystem-match=block"_s});
        }
    }
}

void MInstall::restoreAutoMount() noexcept
{
    if (maskedMounts.isEmpty() && createdRuleOverrides.isEmpty() && createdInhibitRule.isEmpty()) return;
    // The installer process can be halted or inside an install-specific error handler.
    MProcess restore;
    const auto units = std::exchange(maskedMounts, {});
    const auto overrides = std::exchange(createdRuleOverrides, {});
    const auto inhibit = std::exchange(createdInhibitRule, {});
    if (!units.isEmpty())
        restore.exec(u"systemctl"_s, QStringList{u"--runtime"_s, u"unmask"_s, u"--quiet"_s, u"--"_s} + units);
    for (const QString &file : overrides) {
        restore.exec(u"rm"_s, {u"-f"_s, u"--"_s, file});
    }
    if (!inhibit.isEmpty()) {
        restore.exec(u"rm"_s, {u"-f"_s, u"--"_s, inhibit});
        restore.exec(u"udevadm"_s, {u"control"_s, u"--reload"_s});
        restore.exec(u"udevadm"_s, {u"trigger"_s});
    }
}

// process the next phase of installation if possible
void MInstall::processNextPhase() noexcept
{
    if (closeAccepted) return;
    try {
        shell->beginPhase();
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
            proc.checkHalt();
            if (currentPageIndex != Step::TIPS) {
                const QString status = tr("Paused for required operator input");
                shell->pauseProgress(status);
                proc.log(status, MProcess::LOG_STATUS);
                QApplication::beep();
            }
            phase = PH_WAITING_FOR_INFO;
        }
        if (phase == PH_WAITING_FOR_INFO && currentPageIndex == Step::TIPS) {
            phase = PH_CONFIGURING;
            shell->resumeProgress();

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
            proc.checkHalt();

            phase = PH_FINISHED;
            proc.status(tr("Finished"));
            if (closeAccepted) return;
            if (appArgs.isSet(u"reboot"_s)) {
                runShutdown(u"reboot"_s);
            }
            if (appArgs.isSet(u"poweroff"_s)) {
                runShutdown(u"poweroff"_s);
            }
            if (restart.value().toBool()) {
                if (shell->confirmRebootCountdown()) {
                    runShutdown(u"reboot"_s);
                    shell->exitWizard(EXIT_SUCCESS);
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
            switchPage(Step::SPLASH, Navigation::Direct);
            oobe->process();
            proc.checkHalt();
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

        splashText.setValue(tr(msg));
        abortUI(false, abortion == AB_CLOSING);
        proc.unhalt();
        if (!modeOOBE) {
            saveConfig();
            cleanup();
        }

        const bool closing = abortion == AB_CLOSING;
        abortion = AB_ABORTED;
        abortEndUI(closing);
    }
}

void MInstall::pretendNextPhase()
{
    if (phase == PH_READY) {
        if (modeOOBE) phase = PH_FINISHED;
        else {
            phase = PH_INSTALLING;
            proc.status(tr("Pretending to install %1").arg(PROJECTNAME));
            proc.checkHalt();
            phase = PH_WAITING_FOR_INFO;
        }
    }
    if (phase == PH_WAITING_FOR_INFO && currentPageIndex == Step::TIPS) {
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

    if (!config.good) shell->configError(configFile);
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
int MInstall::adjacentPage(int curr, int direction) const noexcept
{
    Q_ASSERT(direction == -1 || direction == 1);
    const auto form = forms.constFind(curr);
    if (form == forms.cend() || (direction < 0 && form->allowBack && !form->allowBack())) return curr;
    if (form->returnTo) return *form->returnTo;
    for (int step = curr + direction; step >= Step::SPLASH && step <= Step::END; step += direction) {
        const auto candidate = forms.constFind(step);
        if (candidate != forms.cend() && !candidate->returnTo && (!candidate->isActive || candidate->isActive())) return step;
    }
    return curr == Step::END && direction > 0 ? Step::END + 1 : curr;
}

int MInstall::showPage(int curr, int next, Navigation navigation) noexcept
{
    if (next == Step::SPLASH) {
        appConf.setSection(u"GUI"_s);
        shell->showSplash(next, appConf.getBoolean(u"SplashThrobber"_s, true), splashText);
        appConf.setSection();
    } else if (curr == Step::SPLASH) {
        splashText.setValue(QString());
        shell->hideSplash();
    } else if (const auto form = forms.constFind(curr); navigation == Navigation::Linear && form != forms.cend()) {
        if (next > curr) {
            const ui::FormError error = form->page->validate(ui::Stage::Forward, automatic);
            if (error.field) {
                shell->showError(curr, error);
                return curr;
            }
            if (form->beforeNext && !form->beforeNext()) return curr;
        } else if (next < curr && form->onBack) {
            form->onBack();
        }
    }
    // Confirmation can enable Boot, and User can enable Old Home. Resolve the target after those hooks.
    if (navigation == Navigation::Linear && (next == curr + 1 || next == curr - 1))
        return adjacentPage(curr, next - curr);
    return next;
}

void MInstall::gotoPage(int next) noexcept
{
    switchPage(next, Navigation::Linear);
}

void MInstall::switchPage(int next, Navigation navigation) noexcept
{
    if (closeAccepted || (next <= Step::END && !forms.contains(next))) return;
    const int curr = currentPageIndex;
    if ((replacer && replacer->scanning()) || (navigation == Navigation::Linear && next == curr - 1 && !canGoBack())) return;
    shell->beginSwitch();
    next = showPage(curr, next, navigation);

    if (oobe && !configurationLoaded && next >= Step::SERVICES && next <= Step::OLDHOME) {
        loadConfig(2);
    }
    if (curr != next) shell->leave(curr);

    const auto form = forms.constFind(next);
    if (curr != next && form != forms.cend()) {
        if (form->onEnter) form->onEnter();
        shell->initialFocus(next, form->page->initialFocus);
    }

    if (next > Step::END) {
        shell->beginFinish();
        if (!pretend && restart.value().toBool()) {
            if (!shell->confirmRebootCountdown()) {
                shell->cancelFinish();
                return;
            }
            runShutdown(u"reboot"_s);
        }
        shell->exitWizard(EXIT_SUCCESS);
        return;
    }

    Q_ASSERT(form != forms.cend());
    currentPageIndex = next;
    shell->switchPage(next, form->traits, form->page->nextLabel);

    if (shell->graphical()) {
        qApp->processEvents();
        if (!modeOOBE && next != Step::TIPS) ixTipStart = ixTip;
        const QString *help = (!form->page->banner || phase <= PH_READY)
            ? &form->page->help : nullptr;
        shell->prepareNavigation(form->traits, help);
        const bool enableNext = pageAllowsNext(next);
        if (form->traits.nextDelayMs && !automatic) core.sleep(form->traits.nextDelayMs, true);
        shell->enableNavigation(canGoBack(), enableNext);
    }

    if (curr != next && form->onShown) form->onShown();

    if (automatic) {
        if (!MSettings::isBadWidget(shell->pageWidget(next)) && next > curr) {
            if (shell->graphical() || (form->traits.manualAdvance && form->traits.buttons != WizardPageTraits::Buttons::Finish))
                shell->deferAdvance();
        } else if (curr != Step::SPLASH) automatic = false;
    }

    // The terminal gathers all configuration before starting the installation.
    if (next == Step::TIPS || (shell->graphical() && (next == Step::BOOT || (!advanced && next == Step::SWAP))))
        processNextPhase();
}

void MInstall::closeEvent(QCloseEvent *event) noexcept
{
    event->setAccepted(requestClose(true));
}

bool MInstall::requestClose(bool interactive) noexcept
{
    if (phase > PH_READY && phase < PH_FINISHED && abortion != AB_ABORTED) {
        abortUI(interactive, true);
        return false; // The phase will exit after abort cleanup.
    }
    if (closeAccepted) return true;
    if (modeOOBE && interactive) {
        if (!shell->graphical() && ui::QMessageBox::warning(shell->dialogParent(), tr("Warning"),
                tr("Do you want to stop setup and shut down the computer?"),
                ui::QMessageBox::Yes | ui::QMessageBox::No, ui::QMessageBox::No) != ui::QMessageBox::Yes)
            return false;
        splashText.setValue(QString());
        switchPage(Step::SPLASH, Navigation::Direct);
        closeAccepted = !shell->graphical();
        if (closeAccepted) proc.halt(false);
        else proc.unhalt();
        if (!pretend) {
            const QString shutdownCmd = QFileInfo(u"/usr/bin/shutdown"_s).isExecutable()
                ? u"/usr/bin/shutdown"_s : u"/usr/sbin/shutdown"_s;
            // A terminal close can interrupt a startup command's nested event loop.
            MProcess shutdown;
            (closeAccepted ? shutdown : proc).exec(shutdownCmd, {u"-hP"_s, u"now"_s});
        }
        return closeAccepted;
    }
    closeAccepted = true;
    if (phase == PH_STARTUP) proc.halt(shell->graphical());
    if (checkmd5) checkmd5->halt(true);
    return true;
}

// Override QDialog::reject() so Escape won't close the window.
void MInstall::reject() noexcept
{
    if (checkmd5) checkmd5->halt();
}

void MInstall::abortUI(bool manual, bool closing) noexcept
{
    // ask for confirmation when installing (except for some steps that don't need confirmation)
    if (abortion != AB_NO_ABORT) {
        if (closing && abortion == AB_ABORTING) abortion = AB_CLOSING;
        return;
    }
    if (manual && phase > PH_READY && phase < PH_FINISHED) {
        if (!shell->confirmAbort()) return;
        proc.log(u"MANUALLY ABORTED"_s, MProcess::LOG_FAIL);
    }
    // At this point the abortion has not been cancelled.
    abortion = closing ? AB_CLOSING : AB_ABORTING;
    switchPage(Step::SPLASH, Navigation::Direct);
    proc.halt(true);
    // Early phase bump if waiting on input, to trigger abortion cleanup.
    if ((manual || closing) && phase == PH_WAITING_FOR_INFO) processNextPhase();
}
void MInstall::abortEndUI(bool closenow) noexcept
{
    if (closenow) shell->exitWizard(EXIT_FAILURE);
    else shell->showAborted();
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
    restoreAutoMount();
}

void MInstall::progressUpdate(int value) noexcept
{
    int newtip = 0;
    if (ixTipStart < 0) {
        ixTipStart = 0; // First invocation of this function.
    } else {
        if (currentPageIndex != Step::TIPS) {
            iLastProgress = -1;
            return; // No point loading a new tip when will be invisible.
        } else if (iLastProgress < 0) {
            iLastProgress = value; // First invocation since progress page last shown.
        }
        static constexpr int tipcount = 5;
        newtip = tipcount;
        if (ixTipStart < tipcount) {
            int imax = (shell->progressMaximum() - iLastProgress) / (tipcount - ixTipStart);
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
