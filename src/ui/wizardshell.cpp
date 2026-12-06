#include "wizardshell.h"
#include <QMessageBox>
#include "qmessagebox.h"
#include "qtshell.h"
#include "tuishell.h"
#include "context.h"
#include "minstall.h"
#include "ui_meinstall.h"
#include "msettings.h"

using namespace Qt::Literals::StringLiterals;

std::unique_ptr<WizardShell> WizardShell::create(MInstall &wizard, MProcess &proc, MIni &settings)
{
    if (ui::Context::isTUI()) return std::make_unique<TuiShell>(wizard, proc);
    return std::make_unique<QtShell>(wizard, proc, settings);
}

WizardShell::WizardShell(MInstall &window, MProcess &proc)
    : wizard(window), gui(std::make_unique<Ui::MeInstall>())
{
    gui->setupUi(&wizard);
    gui->splitter->setSizes({200, 600});
    gui->listLog->addItem(u"Version "_s + qApp->applicationVersion());
    proc.setupUI(gui->listLog, gui->progInstall);
    gui->boxInstall->hide();
    connect(gui->progInstall, &QProgressBar::valueChanged, this, &WizardShell::progressChanged);
}

WizardShell::~WizardShell() = default;

bool WizardShell::exchangeBusy(bool busy)
{
    const bool wasBusy = gui->boxMain->testAttribute(Qt::WA_ForceDisabled);
    gui->boxMain->setEnabled(!busy);
    return wasBusy;
}

QWidget *WizardShell::pageWidget(int step) const { return gui->widgetStack->widget(step); }
int WizardShell::pageCount() const { return gui->widgetStack->count(); }

void WizardShell::installPage(int step, const ui::FormPage &page, const QtFactory &qt, const TuiFactory &tui)
{
    QWidget *widget = createPage(step, page, qt, tui);
    QString name = Wizard::pageNames().at(step);
    name[0] = name[0].toUpper();
    widget->setObjectName(u"page"_s + name);
    gui->widgetStack->insertWidget(step, widget);
}

bool WizardShell::confirmFirmwareMismatch()
{
    const QString text = MInstall::tr("You are running 32-bit OS started in 64-bit UEFI mode.");
    const QString details = MInstall::tr("The system will not be able to boot unless you"
        " restart the system in Legacy Boot (or similar mode) before proceeding.")
        + "\n\n"_L1 + MInstall::tr("Do you want to continue the installation?");
    if (!graphical())
        return ui::QMessageBox::warning(dialogParent(), MInstall::tr("Warning"), text + '\n' + details,
            ui::QMessageBox::Yes | ui::QMessageBox::No, ui::QMessageBox::No) == ui::QMessageBox::Yes;

    QMessageBox msgbox(&wizard);
    msgbox.setText(text);
    msgbox.setInformativeText(details);
    msgbox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    msgbox.setDefaultButton(QMessageBox::No);
    return msgbox.exec() == QMessageBox::Yes;
}

bool WizardShell::confirmAbort()
{
    const QString text = MInstall::tr("The installation and configuration is incomplete.");
    const QString question = MInstall::tr("Do you really want to stop now?");
    if (!graphical())
        return ui::QMessageBox::warning(dialogParent(), MInstall::tr("Warning"), text + "\n\n"_L1 + question,
            ui::QMessageBox::Yes | ui::QMessageBox::No, ui::QMessageBox::No) == ui::QMessageBox::Yes;

    QMessageBox msgbox(&wizard);
    msgbox.setIcon(QMessageBox::Warning);
    msgbox.setText(text);
    msgbox.setInformativeText(question);
    msgbox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    msgbox.setDefaultButton(QMessageBox::No);
    return msgbox.exec() != QMessageBox::No;
}

void WizardShell::beginPhase() { gui->widgetStack->setEnabled(true); }

void WizardShell::pauseProgress(const QString &status)
{
    gui->progInstall->setEnabled(false);
    gui->progInstall->setFormat(status);
}

void WizardShell::resumeProgress()
{
    gui->progInstall->setEnabled(true);
    gui->pushBack->setEnabled(false);
}

int WizardShell::progressMaximum() const { return gui->progInstall->maximum(); }
void WizardShell::exitWizard(int code) { qApp->exit(code); }
