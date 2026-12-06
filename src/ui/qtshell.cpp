#include "qtshell.h"
#include <QMessageBox>
#include <QLabel>
#include <QPainter>
#include <QScreen>
#include <QTimer>
#include "minstall.h"
#include "msettings.h"
#include "qtform.h"
#include "throbber.h"
#include "ui_meinstall.h"

using namespace Qt::Literals::StringLiterals;
using Wizard::Step;

QtShell::QtShell(MInstall &window, MProcess &proc, MIni &settings) : WizardShell(window, proc)
{
    settings.setSection(u"GUI"_s);
    window.setWindowIcon(QIcon(settings.getString(u"Logo"_s, u"/usr/share/gazelle-installer-data/logo.png"_s)));
    helpBackdrop = settings.getString(u"HelpBackdrop"_s, u"/usr/share/gazelle-installer-data/backdrop-textbox.png"_s);
    settings.setSection();
    gui->textHelp->installEventFilter(this);
    window.installEventFilter(this);
    connect(gui->pushClose, &QPushButton::clicked, &window, &QDialog::close);
    connect(gui->pushBack, &QPushButton::clicked, this, [this] { wizard.gotoPage(wizard.getCurrentPage() - 1); });
    connect(gui->pushNext, &QPushButton::clicked, this, [this] { wizard.gotoPage(wizard.getCurrentPage() + 1); });
    connect(gui->pushAbort, &QPushButton::clicked, this, &WizardShell::abortRequested);
    if (window.isOobe()) gui->pushClose->setText(MInstall::tr("Shutdown"));
    qApp->postEvent(&window, new QEvent(QEvent::PaletteChange));
}

QtShell::~QtShell() = default;
QWidget *QtShell::dialogParent() const { return gui->boxMain; }

int QtShell::run()
{
    const QRect &geo = qApp->primaryScreen()->availableGeometry();
    int width = 800;
    int height = 600;
    if (geo.width() > 1200) {
        width = geo.width()/1.5;
        if (width > 1280) width = 1280; //  1920 / 1.5
    }
    if (geo.height() > 900){
        height = geo.height()/1.5;
        if (height > 720) height = 720; // 1080 / 1.5
    }
    wizard.setGeometry(0,0,width,height);
    wizard.move((geo.width() - wizard.width()) / 2, (geo.height() - wizard.height()) / 2);
    wizard.show();
    return qApp->exec();
}

void QtShell::start(std::function<void()> startup)
{
    QTimer::singleShot(0, this, std::move(startup));
}

QWidget *QtShell::createPage(int step, const ui::FormPage &page, const QtFactory &qt, const TuiFactory &)
{
    if (qt) return qt(gui->widgetStack);
    auto *form = new ui::QtForm(page, gui->widgetStack);
    forms.insert(step, form);
    auto updateNext = [this, step, &page] {
        if (wizard.getCurrentPage() == step) gui->pushNext->setEnabled(wizard.pageAllowsNext(step, page));
    };
    for (const ui::FormField *field : page.fields) {
        connect(field, &ui::FormField::valueChanged, this, updateNext);
        connect(field, &ui::FormField::enabledChanged, this, updateNext);
        connect(field, &ui::FormField::inputInvalidChanged, this, updateNext);
    }
    return form;
}

void QtShell::setScanning(bool busy)
{
    gui->widgetStack->setEnabled(!busy);
    gui->pushBack->setEnabled(!busy);
    if (busy) gui->widgetStack->setCursor(Qt::WaitCursor);
    else gui->widgetStack->unsetCursor();
}

void QtShell::showSplash(bool animate, const ui::FormField &field)
{
    gui->boxMain->setCursor(Qt::WaitCursor);
    if (animate && !throbber) throbber = std::make_unique<Throbber>(forms[Step::SPLASH]->editorFor(&field));
}

void QtShell::hideSplash()
{
    throbber.reset();
    gui->boxMain->unsetCursor();
}

void QtShell::showError(int step, const ui::FormError &error)
{
    nextFocus = forms[step]->editorFor(error.field);
    if (!error.message.isEmpty()) {
        QMessageBox msgbox(&wizard);
        msgbox.setIcon(QMessageBox::Critical);
        msgbox.setText(error.message);
        msgbox.setInformativeText(error.detail);
        msgbox.exec();
    }
}

void QtShell::configError(const QString &path)
{
    QMessageBox msgbox(&wizard);
    msgbox.setIcon(QMessageBox::Critical);
    msgbox.setText(MInstall::tr("Invalid settings found in configuration file (%1).").arg(path));
    msgbox.setInformativeText(MInstall::tr("Please review marked fields as you encounter them."));
    msgbox.exec();
}

void QtShell::beginSwitch()
{
    gui->pushBack->setEnabled(false);
    gui->pushNext->setEnabled(false);
    gui->widgetStack->setEnabled(false);
}

void QtShell::focusPage(int step) { nextFocus = pageWidget(step)->focusProxy(); }

void QtShell::initialFocus(int step, const ui::FormField *field)
{
    if (field && !nextFocus && forms.contains(step)) nextFocus = forms[step]->editorFor(field);
}

void QtShell::switchPage(int next, const QString &nextLabel)
{
    gui->pushClose->setHidden(next == 0);
    gui->pushBack->setHidden(next <= 1);
    gui->pushNext->setHidden(next == 0);

    QSize isize = gui->pushNext->iconSize();
    isize.setWidth(isize.height());
    if (next >= Step::END) {
        // entering the last page
        gui->pushBack->hide();
        gui->pushNext->setText(MInstall::tr("Finish"));
    } else if (!nextLabel.isEmpty()) {
        isize.setWidth(0);
        gui->pushNext->setText(nextLabel);
    } else {
        gui->pushNext->setText(MInstall::tr("Next"));
    }
    gui->pushNext->setIconSize(isize);
    if (next <= Step::END) gui->widgetStack->setCurrentIndex(next);
}

void QtShell::prepareNavigation(int step, bool showProgress, const QString *help)
{
    gui->boxInstall->setVisible(showProgress);
    gui->pushNext->setDefault(step != Step::CONFIRM);
    if (help) gui->textHelp->setText(*help);
    if (step == Step::END) gui->pushClose->setEnabled(false);
}

void QtShell::enableNavigation(bool back, bool next)
{
    gui->pushBack->setEnabled(back);
    gui->pushNext->setEnabled(next);
    gui->widgetStack->setEnabled(true);
    if (nextFocus) {
        nextFocus->setFocus();
        nextFocus = nullptr;
    }
}

void QtShell::deferAdvance(int) { QTimer::singleShot(0, gui->pushNext, &QPushButton::click); }
void QtShell::beginFinish() { qApp->setOverrideCursor(Qt::WaitCursor); }

void QtShell::cancelFinish()
{
    qApp->restoreOverrideCursor();
    gui->widgetStack->setEnabled(true);
    gui->pushNext->setEnabled(true);
    gui->pushBack->setEnabled(true);
}

bool QtShell::confirmRebootCountdown()
{
    constexpr int countdownSeconds = 5;
    QDialog dlg(&wizard);
    dlg.setWindowTitle(MInstall::tr("Restarting"));
    dlg.setModal(true);

    QVBoxLayout *layout = new QVBoxLayout(&dlg);
    QLabel *header = new QLabel(&dlg);
    header->setAlignment(Qt::AlignCenter);
    header->setText(QStringLiteral("<b>%1</b>").arg(MInstall::tr("Installation successful")));
    QLabel *label = new QLabel(&dlg);
    label->setAlignment(Qt::AlignCenter);
    QPushButton *cancelBtn = new QPushButton(MInstall::tr("Cancel Restart"), &dlg);
    layout->addWidget(header);
    layout->addWidget(label);
    layout->addWidget(cancelBtn);

    int remaining = countdownSeconds;
    auto updateText = [&]() {
        label->setText(MInstall::tr("The system will restart in %n second(s)...", "", remaining));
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

void QtShell::showAborted()
{
    hideSplash();
    gui->pushNext->disconnect();
    connect(gui->pushNext, &QPushButton::clicked, &wizard, &QDialog::close);
    gui->pushNext->setText(gui->pushClose->text());
    gui->pushNext->show();
}

bool QtShell::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == gui->textHelp && event->type() == QEvent::Paint) {
        QPainter painter(gui->textHelp);
        painter.setRenderHints(QPainter::Antialiasing);
        painter.drawPixmap(gui->textHelp->viewport()->rect(), helpBackdrop, helpBackdrop.rect());
    } else if (watched == &wizard && (event->type() == QEvent::ApplicationPaletteChange
            || event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange)) {
        QPalette pal = qApp->palette(gui->textHelp);
        QColor col = pal.color(QPalette::Base);
        col.setAlpha(200);
        pal.setColor(QPalette::Base, col);
        gui->textHelp->setPalette(pal);
    }
    return false;
}
