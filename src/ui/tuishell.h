#pragma once

#include <QMap>

#include "wizardshell.h"

class TuiShell final : public WizardShell
{
public:
    static constexpr int AltLeft = 600;
    static constexpr int AltRight = 601;
    static void initializeTerminal();
    TuiShell(MInstall &wizard, MProcess &proc);
    QWidget *dialogParent() const override { return nullptr; }
    bool graphical() const override { return false; }
    int run() override;
    void start(std::function<void()> startup) override { startup(); }
    void setScanning(bool busy) override;
    void showError(int step, const ui::FormError &error) override;
    void configError(const QString &path) override;
    void leave(int step) override;
    void switchPage(int step, const QString &nextLabel) override;
    void deferAdvance(int step) override;
    bool confirmRebootCountdown() override;
    void exitWizard(int code) override;

    void renderCurrentPage();
    void handleInput(int key);
    void advance();

private:
    QWidget *createPage(int step, const ui::FormPage &, const QtFactory &, const TuiFactory &) override;
    void handleMouse(int y, int x, int state);
    void renderProgressBar();
    void pollProgress();
    bool processDeferredActions();
    QMap<int, ui::TuiForm *> forms;
    int spinnerTick = 0;
    int deferredPage = -1;
    bool exitRequested = false;
    int exitCode = 0;
};
