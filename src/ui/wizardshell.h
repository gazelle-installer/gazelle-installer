#pragma once

#include <QObject>
#include <functional>
#include <memory>
#include "wizardhost.h"

class MInstall;
class MProcess;
class MIni;
namespace Ui { class MeInstall; }
namespace ui { struct FormPage; struct FormField; struct FormError; class TuiForm; }

struct WizardPageTraits
{
    // Finish marks the final page. Qt offers Finish and the terminal waits for Enter.
    enum class Buttons { BackAndNext, NextOnly, Hidden, Finish };
    Buttons buttons = Buttons::BackAndNext;
    bool showProgressPanel = false; // Qt can show install status while other pages are open.
    bool installationProgress = false;
    bool acceptsInputDuringAction = false;
    bool manualAdvance = true;
    bool spaceConfirms = false;
    bool nextIsDefault = true;
    int nextDelayMs = 0;
};

class WizardShell : public QObject, public WizardHost
{
    Q_OBJECT
public:
    using QtFactory = std::function<QWidget *(QWidget *)>;
    using TuiFactory = std::function<ui::TuiForm *()>;
    static std::unique_ptr<WizardShell> create(MInstall &wizard, MProcess &proc, MIni &settings);
    ~WizardShell() override;

    QWidget *pageWidget(int step) const override;
    int pageCount() const;
    void installPage(int step, const QString &objectName, const ui::FormPage &page, const QtFactory &qt, const TuiFactory &tui);
    bool confirmFirmwareMismatch();
    bool confirmAbort();
    void beginPhase();
    void pauseProgress(const QString &status);
    void resumeProgress();
    int progressMaximum() const;
    virtual int run() = 0;
    virtual bool graphical() const = 0;
    virtual void start(std::function<void()> startup) = 0;
    virtual void setScanning(bool busy) = 0;
    virtual void showSplash(int /*step*/, bool /*animate*/, const ui::FormField &) {}
    virtual void hideSplash() {}
    virtual void showError(int step, const ui::FormError &error) = 0;
    virtual void configError(const QString &path) = 0;
    virtual void beginSwitch() {}
    virtual void leave(int) {}
    virtual void focusPage(int) {}
    virtual void initialFocus(int, const ui::FormField *) {}
    virtual void switchPage(int step, const WizardPageTraits &traits, const QString &nextLabel) = 0;
    virtual void prepareNavigation(const WizardPageTraits &, const QString *) {}
    virtual void enableNavigation(bool, bool) {}
    virtual void deferAdvance() = 0;
    virtual void beginFinish() {}
    virtual void cancelFinish() {}
    virtual bool confirmRebootCountdown() = 0;
    virtual void exitWizard(int code);
    virtual void showAborted() {}

signals:
    void abortRequested();
    void progressChanged(int value);

protected:
    WizardShell(MInstall &wizard, MProcess &proc);
    MInstall &wizard;
    // MProcess still publishes progress through the bar in both frontends.
    std::unique_ptr<Ui::MeInstall> gui;
    virtual QWidget *createPage(int step, const ui::FormPage &, const QtFactory &, const TuiFactory &) = 0;

private:
    bool exchangeBusy(bool busy) override;
};
