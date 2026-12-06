#pragma once

#include <QMap>
#include <QPixmap>
#include "wizardshell.h"

class Throbber;
namespace ui { class QtForm; }

class QtShell final : public WizardShell
{
public:
    QtShell(MInstall &wizard, MProcess &proc, MIni &settings);
    ~QtShell() override;
    QWidget *dialogParent() const override;
    bool graphical() const override { return true; }
    int run() override;
    void start(std::function<void()> startup) override;
    void setScanning(bool busy) override;
    void showSplash(int step, bool animate, const ui::FormField &field) override;
    void hideSplash() override;
    void showError(int step, const ui::FormError &error) override;
    void configError(const QString &path) override;
    void beginSwitch() override;
    void focusPage(int step) override;
    void initialFocus(int step, const ui::FormField *field) override;
    void switchPage(int step, const WizardPageTraits &traits, const QString &nextLabel) override;
    void prepareNavigation(const WizardPageTraits &traits, const QString *help) override;
    void enableNavigation(bool back, bool next) override;
    void deferAdvance() override;
    void beginFinish() override;
    void cancelFinish() override;
    bool confirmRebootCountdown() override;
    void showAborted() override;

private:
    QWidget *createPage(int step, const ui::FormPage &, const QtFactory &, const TuiFactory &) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    QMap<int, ui::QtForm *> forms;
    QPixmap helpBackdrop;
    std::unique_ptr<Throbber> throbber;
    QWidget *nextFocus = nullptr;
};
