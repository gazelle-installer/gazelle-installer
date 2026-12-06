#pragma once

#include <QMap>
#include <QRect>
#include <QSocketNotifier>
#include <QTimer>

#include "wizardshell.h"

class TuiShell final : public WizardShell
{
    Q_OBJECT
public:
    static constexpr int AltLeft = 600;
    static constexpr int AltRight = 601;
    static void initializeTerminal();
    TuiShell(MInstall &wizard, MProcess &proc);
    QWidget *dialogParent() const override { return nullptr; }
    bool graphical() const override { return false; }
    int run() override;
    void start(std::function<void()> startup) override;
    void setScanning(bool busy) override;
    void showError(int step, const ui::FormError &error) override;
    void configError(const QString &path) override;
    void leave(int step) override;
    void switchPage(int step, const WizardPageTraits &traits, const QString &nextLabel) override;
    void deferAdvance() override;
    bool confirmRebootCountdown() override;
    void exitWizard(int code) override;

    void renderCurrentPage();
    void handleInput(int key);
    void advance();

private:
    QWidget *createPage(int step, const ui::FormPage &, const QtFactory &, const TuiFactory &) override;
    void handleMouse(int y, int x, int state);
    void renderProgressBar();
    void requestRepaint();
    void readInput();
    void handlePageKey(int key);
    void runAction(const std::function<void()> &action);
    void setModal(bool active);
    void requestClose(bool interactive);
    QMap<int, ui::TuiForm *> forms;
    WizardPageTraits currentTraits;
    QRect previousButton, nextButton;
    int exitCode = 0;
    int spinnerTick = 0;
    QSocketNotifier *input = nullptr; // Owned by run() for the lifetime of the event loop.
    QTimer readTimer, paintTimer, advanceTimer, spinner;
    bool inAction = false, modal = false, pendingAdvance = false;
    bool exitRequested = false, handlingClose = false, terminating = false;
};
