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
#pragma once

#include <QDialog>
#include <QCoreApplication>
#include <memory>
#include <optional>
#include "mprocess.h"
#include "core.h"
#include "partman.h"
#include <QMap>
#include <functional>
#include "ui/formpage.h"
#include "ui/wizardshell.h"
#include "wizardsteps.h"

namespace ui { class TuiForm; }

class MInstall : public QDialog {
    Q_OBJECT
protected:
    void closeEvent(QCloseEvent * event) noexcept;
    void reject() noexcept;

public:
    MInstall(class MIni &acfg, const class QCommandLineParser &args, const QString &cfgfile, QWidget *parent = nullptr) noexcept;
    ~MInstall();

    int run();
    WizardShell &frontend() const { return *shell; }
    bool isOobe() const { return modeOOBE; }

    QString PROJECTFORUM;
    QString PROJECTNAME;
    QString PROJECTSHORTNAME;
    QString PROJECTURL;
    QString PROJECTVERSION;

    const ui::FormPage *pageDefinition(int step) const;
    void gotoPage(int next) noexcept;
    int getCurrentPage() const noexcept { return currentPageIndex; }
    bool requestClose(bool interactive) noexcept;
    bool canGoBack() const noexcept;
    bool canGoNext() const noexcept;
    bool pageAllowsNext(int step) const;

private:
    std::unique_ptr<WizardShell> shell;
    MProcess proc;
    Core core;
    class MIni &appConf;
    const class QCommandLineParser &appArgs;
    int currentPageIndex = 0;
    enum Phase {
        PH_STARTUP = -1, // Must be less than Ready. -1 for log cosmetics.
        PH_READY, // Must be less than all install phases. 0 for log cosmetics.
        PH_PREPARING,
        PH_INSTALLING,
        PH_WAITING_FOR_INFO,
        PH_CONFIGURING,
        PH_OUT_OF_BOX,
        PH_FINISHED = 99 // Must be the largest. 99 for log cosmetics.
    } phase = PH_STARTUP;
    enum Abortion {
        AB_NO_ABORT,
        AB_ABORTING,
        AB_CLOSING,
        AB_ABORTED
    } abortion = AB_NO_ABORT;

    // command line options
    bool pretend, automatic;
    bool oem, modeOOBE, mountkeep;
    bool advanced = false; // Always enabled with custom partitions.
    // configuration management
    QString configFile;

    // auto-mount setup
    QStringList maskedMounts;
    QStringList createdRuleOverrides;
    QString createdInhibitRule;

    class CheckMD5 *checkmd5 = nullptr;
    class PartMan *partman = nullptr;
    class AutoPart *autopart = nullptr;
    class Replacer *replacer = nullptr;
    class Crypto *crypto = nullptr;
    class Base *base = nullptr;
    class Oobe *oobe = nullptr;
    class BootMan *bootman = nullptr;
    class SwapMan *swapman = nullptr;

    friend class WizardRouteTest;
    struct RegisteredForm {
        const ui::FormPage *page;
        WizardPageTraits traits{};
        std::function<bool()> isActive{};
        std::function<bool()> allowBack{};
        std::optional<Wizard::Step> returnTo{}; // Explicit detour, outside the linear sequence.
        std::function<void()> onEnter{};
        std::function<bool()> beforeNext{};
        std::function<void()> onBack{};
        std::function<void()> onShown{};
        std::function<QWidget *(QWidget *)> createQt{};
        std::function<ui::TuiForm *()> createTui{};
    };
    QMap<int, RegisteredForm> forms;
    ui::FormField splashText = ui::FormField::text({}, {});
    ui::FormField termsText = ui::FormField::text({}, {});
    ui::FormField keyboardAction = ui::FormField::button({}, QCoreApplication::translate("MeInstall", "Change Keyboard Settings"), [this] { runKeyboardSetup(); });
    ui::FormField tipText = ui::FormField::text({}, {});
    ui::FormField restart = ui::FormField::checkBox(QStringLiteral("Restart"), tr("Automatically restart when the installation is done"), false);
    ui::FormField reminders = ui::FormField::text({}, {});
    ui::FormPage splashPage{}, termsPage{}, tipsPage{}, endPage{};
    enum class Navigation { Linear, Direct };
    int adjacentPage(int curr, int direction) const noexcept;
    int showPage(int curr, int next, Navigation navigation = Navigation::Linear) noexcept;
    void switchPage(int next, Navigation navigation) noexcept;
    void setupInstallerPages();
    void installForm(int step, RegisteredForm &form);
    bool preserveHome();
    void registerPages();
    bool configurationLoaded = false;
    bool closeAccepted = false;

    // for the tips display
    int ixTip = -1, ixTipStart = -1;
    int iLastProgress = -1;

    // info needed for Phase 2 of the process
    bool haveOldHome = false;

    void startup();
    void progressUpdate(int value) noexcept;
    void setupkeyboardbutton() noexcept;
    void runKeyboardSetup() noexcept;
    void abortUI(bool manual, bool closing) noexcept;
    void abortEndUI(bool closenow) noexcept;
    void cleanup();
    // private functions
    void disableAutoMount(const QString &runDir);
    void restoreAutoMount() noexcept;
    void processNextPhase() noexcept;
    void pretendNextPhase();
    void loadConfig(int stage) noexcept;
    void saveConfig() noexcept;
    void runShutdown(const QString &action) noexcept;
};
