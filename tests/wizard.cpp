#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QGroupBox>
#include <QStackedWidget>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QScopedValueRollback>
#include <QSlider>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QTimer>
#include <QTranslator>
#include <algorithm>
#include <cstdio>
#include <csignal>
#include <tuple>
#include <unistd.h>

#include "autopart.h"
#include "base.h"
#include "bootman.h"
#include "crypto.h"
#include "minstall.h"
#include "ui/msettings.h"
#include "oobe.h"
#include "ui/context.h"
#include "ui/itemeditor.h"
#include "ui/qmessagebox.h"
#include "ui/qtform.h"
#include "ui/tuiform.h"
#include "ui/tuipartitions.h"
#include "ui/tuishell.h"
#include "qtui/displaytext.h"
#include "qtui/tmessagebox.h"
#include "qtui/terminalinput.h"

using Wizard::Step;

void checkTuiTreeTable();

static void writeFixture(const QString &path, const QByteArray &contents)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(contents) != contents.size())
        qFatal("Could not write fixture %s", qPrintable(path));
}

// Check the visible content as well as the stack slot. The two frontends use the same registry.
static void checkPageTitles(QStackedWidget *stack)
{
    const QMap<Step, QString> titles{
        {Step::TERMS, "Terms of Use"}, {Step::INSTALLATION, "Select type of installation"},
        {Step::REPLACE, "Replace an existing installation"}, {Step::PARTITIONS, "Choose partitions"},
        {Step::ENCRYPTION, "Encryption options"}, {Step::CONFIRM, "Installation Confirmation"},
        {Step::BOOT, "Boot Loader"}, {Step::SWAP, "Swap"}, {Step::SERVICES, "Common Services to Enable"},
        {Step::NETWORK, "Computer Network Names"}, {Step::LOCALIZATION, "Localization Defaults"},
        {Step::USER, "Default User Account"}, {Step::OLDHOME, "Existing Home Directory"},
        {Step::TIPS, "Tips"}, {Step::END, "Installation complete"},
    };
    if (titles.size() + 1 != stack->count()) qFatal("Missing expected page title");
    if (!stack->widget(Step::SPLASH)->findChild<QLabel *>(QString(), Qt::FindDirectChildrenOnly))
        qFatal("Missing Splash banner");
    for (auto it = titles.cbegin(); it != titles.cend(); ++it) {
        auto *page = stack->widget(it.key());
        auto *box = qobject_cast<QGroupBox *>(page); // The custom partition editor is itself a group box.
        if (!box) box = page->findChild<QGroupBox *>(QString(), Qt::FindDirectChildrenOnly);
        if (!box || box->title() != it.value())
            qFatal("%s should display '%s'", qPrintable(page->objectName()), qPrintable(it.value()));
    }
}

static bool matchesKind(const ui::FormField &field, QWidget *editor, bool checkList)
{
    using Kind = ui::FormField::Kind;
    switch (field.kind) {
    case Kind::Text:
    case Kind::Password: {
        const auto *edit = qobject_cast<QLineEdit *>(editor);
        return edit && edit->echoMode() == (field.kind == Kind::Password ? QLineEdit::Password : QLineEdit::Normal);
    }
    case Kind::Number:
        return qobject_cast<QSpinBox *>(editor);
    case Kind::CheckBox:
        if (checkList) return qobject_cast<QTreeWidget *>(editor);
        return qobject_cast<QCheckBox *>(editor);
    case Kind::Radio:
        return qobject_cast<QRadioButton *>(editor);
    case Kind::Dropdown:
        return qobject_cast<QComboBox *>(editor);
    case Kind::Button:
        return qobject_cast<QPushButton *>(editor) && editor->objectName() == field.objectName();
    }
    Q_UNREACHABLE();
}

static void checkPageEditors(const MInstall &window, QStackedWidget *stack)
{
    for (int step = 0; step < stack->count(); ++step) {
        const auto *page = window.pageDefinition(step);
        if (!page) qFatal("Missing page definition at step %d", step);
        if (step == Step::PARTITIONS && page->fields.isEmpty()) continue; // Custom editor.
        auto *form = dynamic_cast<ui::QtForm *>(stack->widget(step));
        if (!form) qFatal("Missing Qt form at step %d", step);
        for (const auto *field : page->fields) {
            QWidget *editor = form->editorFor(field);
            if (field->visible ? !matchesKind(*field, editor, !page->checkListColumns.isEmpty()) : editor != nullptr)
                qFatal("Unexpected editor for '%s' on '%s'", qPrintable(field->label), qPrintable(page->title));
        }
        if (page->document) {
            QWidget *editor = form->editorFor(page->document);
            if (page->banner ? !qobject_cast<QLabel *>(editor) : !qobject_cast<QTextBrowser *>(editor))
                qFatal("Unexpected document widget on '%s'", qPrintable(page->title));
        }
    }
}

static PartMan::Device *scanFixtureDisk(PartMan &parts)
{
    // The test PATH contains only this temporary directory. No real disks are scanned.
    writeFixture("lsblk", R"(#!/bin/sh
case "$*" in
    *PARTFLAGS*) echo '{"blockdevices":[{"type":"disk","name":"fixture","path":"/dev/fixture","size":68719476736,"phy-sec":512,"pttype":"gpt"}]}' ;;
    *) echo '{"blockdevices":[]}' ;;
esac
)");
    if (!QFile::setPermissions("lsblk", QFileDevice::ReadOwner | QFileDevice::ExeOwner)) qFatal("lsblk fixture permissions");
    parts.scan();
    if (!QFile::remove("lsblk")) qFatal("Could not remove disk fixture");
    auto *drive = parts.findByPath("/dev/fixture");
    if (!drive) qFatal("Synthetic drive missing");
    return drive;
}

static void checkPartitionEditors(PartMan &parts)
{
    namespace Editor = ui::ItemEditor;
    auto *part = scanFixtureDisk(parts)->addPart(16 * GB, "/", false);
    part->curFormat = "ext4";
    const auto cell = [&](int column) { return parts.index(part).siblingAtColumn(column); };
    const auto kind = [&](int column) { return cell(column).data(Editor::KindRole).value<Editor::Kind>(); };
    if (kind(PartMan::COL_SIZE) != Editor::Kind::Number || kind(PartMan::COL_LABEL) != Editor::Kind::Text
        || kind(PartMan::COL_USEFOR) != Editor::Kind::Choice || kind(PartMan::COL_DEVICE) != Editor::Kind::None
        || kind(PartMan::COL_ENCRYPT) != Editor::Kind::None || !(cell(PartMan::COL_ENCRYPT).flags() & Qt::ItemIsUserCheckable))
        qFatal("Unexpected partition editor kinds or flags");

    QWidget parent;
    auto *view = parts.createPartitionEditor(&parent)->findChild<QTreeView *>();
    auto *delegate = view->itemDelegate();
    auto editor = [&](const QModelIndex &index) {
        QWidget *widget = delegate->createEditor(&parent, {}, index);
        if (!widget) qFatal("No editor for partition column %d", index.column());
        delegate->setEditorData(widget, index);
        return widget;
    };
    const auto size = cell(PartMan::COL_SIZE);
    auto *spin = qobject_cast<QSpinBox *>(editor(size));
    const auto range = size.data(Editor::NumberRangeRole).value<Editor::NumberRange>();
    if (!spin || !range.sizeInMiB || spin->minimum() != 0 || range.maximum != double(part->driveFreeSpace()) / MB
        || spin->maximum() != int(range.maximum) || spin->specialValueText() != "MAX" || spin->suffix() != "MB"
        || spin->value() != part->size / MB || spin->value() != size.data(Qt::EditRole).toLongLong())
        qFatal("Size editor range, units or initial value changed");
    spin->setValue(0);
    delegate->setModelData(spin, &parts, size);
    if (part->size != part->driveFreeSpace()) qFatal("MAX did not use all available space");

    const auto use = cell(PartMan::COL_USEFOR);
    const auto choices = use.data(Editor::ChoicesRole).value<QList<Editor::Choice>>();
    auto *combo = qobject_cast<QComboBox *>(editor(use));
    if (choices.isEmpty() || !choices.first().value.isEmpty()
        || !std::any_of(choices.begin(), choices.end(), [](const auto &c) { return c.value == "ESP"; })
        || !combo || !combo->isEditable() || !combo->itemText(0).isEmpty() || combo->findText("ESP") >= 0
        || combo->currentText() != "/" || !use.data(Editor::FreeTextRole).toBool())
        qFatal("Full Use For choices and suggested mount points must stay distinct");

    const auto format = cell(PartMan::COL_FORMAT);
    auto *formats = qobject_cast<QComboBox *>(editor(format));
    if (!formats || formats->isEditable() || formats->itemData(0) != "PRESERVE"
        || formats->itemText(0) != "Preserve /home (ext4)" || formats->currentData() != part->format
        || formats->model()->flags(formats->model()->index(1, 0)).testFlag(Qt::ItemIsSelectable))
        qFatal("Format labels, selection or preserve separator changed");

    // A partial config can set UseFor without a valid Format. Preserve is displayed
    // first, but the default for root is still the first allowed format (ext4).
    part->format.clear();
    delegate->setEditorData(formats, format);
    if (formats->currentData() != "ext4") qFatal("Missing root format selected the wrong default");

    combo->setCurrentText("/custom/mount");
    delegate->setModelData(combo, &parts, use);
    if (part->usefor != "/custom/mount") qFatal("Custom mount point did not commit");
    auto *pass = qobject_cast<QSpinBox *>(editor(cell(PartMan::COL_PASS)));
    if (!pass || pass->minimum() != 0 || pass->maximum() != 99 || !pass->specialValueText().isEmpty())
        qFatal("Pass editor range changed");
    part->mapCount = 1;
    if (kind(PartMan::COL_USEFOR) != Editor::Kind::None || kind(PartMan::COL_SIZE) != Editor::Kind::None)
        qFatal("A locked partition offered an editor");
}

// Exercise module configuration without constructing the installer dialog.
static void checkBootHost(MIni &defaults, const QCommandLineParser &parser)
{
    struct Host : WizardHost {
        QWidget *boot;
        explicit Host(QWidget *page) : boot(page) {}
        QWidget *dialogParent() const override { return nullptr; }
        QWidget *pageWidget(int step) const override { return step == Step::BOOT ? boot : nullptr; }
        bool exchangeBusy(bool) override { qFatal("Unexpected busy scope during configuration"); }
    };

    QWidget page;
    Host host(&page);
    MProcess proc;
    Core core(proc);
    Crypto crypto(proc);
    PartMan parts(proc, core, host, crypto, defaults, parser);
    checkPartitionEditors(parts);
    BootMan boot(proc, core, parts, host, defaults, parser);
    ui::QtForm view(boot.bootPage(), &page);
    writeFixture("bad-boot.conf", "[GRUB]\nTargetType=unknown\n");
    MSettings config("bad-boot.conf", false);
    boot.manageConfig(config);
    if (config.good || !MSettings::isBadWidget(&page)) qFatal("Boot page was not marked");
    const auto radios = view.findChildren<QRadioButton *>();
    if (radios.isEmpty()) qFatal("Missing boot target editors");
    for (auto *radio : radios) {
        if (radio->styleSheet() != MSettings::badWidgetStyle()) qFatal("Boot target was not highlighted");
    }
}

static void checkFieldConfig()
{
    using ui::FormField;
    auto text = FormField::text("Text", {}, "literal");
    auto check = FormField::checkBox("Check", {}, true);
    auto number = FormField::number("Number", {}, 4, 1, 8, {});
    auto radio = FormField::radio("Radio", {}, {{"one", "One"}});
    auto dropdown = FormField::dropdown("Dropdown", {});
    auto button = FormField::button("pushAction", {}, [] {});
    ui::PasswordFields pair("UserPass", {}, {}, 0, 16);
    radio.setValue(QStringLiteral("one"));
    dropdown.setOptions({{"two", "Two"}}, "two");
    pair.password.setValue(QStringLiteral("fixture"));
    ui::FormPage page{{}, {&text, &check, &number, &radio, &dropdown, &button, &pair.password, &pair.repeat}};
    page.passwords = {&pair};
    const QString file = QStringLiteral("fields.conf");
    {
        MSettings config(file, true);
        page.manageConfig(config);
        if (config.getKeys().size() != 5 || config.contains("pushAction") || config.contains("UserPass"))
            qFatal("Unexpected saved field keys");
    }
    text.setValue(QString());
    check.setValue(false);
    number.setValue(1);
    radio.setValue(QString());
    dropdown.setValue(QString());
    {
        MSettings config(file, false);
        page.manageConfig(config);
        if (!config.good || text.value().toString() != "literal" || !check.value().toBool() || number.value().toInt() != 4
            || radio.value().toString() != "one" || dropdown.value().toString() != "two" || !pair.password.value().toString().isEmpty())
            qFatal("Field config round trip failed");
    }
    writeFixture(file, "Number=12\nRadio=unknown\nDropdown=unknown\nUserPass=legacy\n");
    MSettings config(file, false);
    page.manageConfig(config);
    if (config.good || !number.hasConfigError() || number.value().toInt() != 8
        || !radio.hasConfigError() || !radio.value().toString().isEmpty()
        || !dropdown.hasConfigError() || dropdown.value().toString() != "two"
        || pair.password.value().toString() != "legacy" || pair.repeat.value() != pair.password.value())
        qFatal("Invalid config handling or load-only password changed");
}

static void checkValidationStages()
{
    using ui::FormField;
    using ui::Stage;
    auto number = FormField::number({}, {}, 2, 1, 5, {});
    auto radio = FormField::radio({}, {}, {{"a", "A"}});
    auto text = FormField::text({}, {});
    text.requiredMessage = "Required";
    ui::PasswordFields pair("Pass", {}, {}, 1, 8);
    ui::FormPage page{{}, {&text, &pair.password, &pair.repeat, &radio, &number}};
    page.passwords = {&pair};
    bool customError = true;
    QList<bool> confirmations;
    page.checkInput = [&] { return customError ? ui::FormError{&text, "Custom", {}} : ui::FormError{}; };
    page.validateForward = [&](bool automatic) {
        confirmations.append(automatic);
        return ui::FormError{&text, "Forward", {}};
    };
    auto expectLiveError = [&](const FormField *field, const QString &message) {
        for (auto stage : {Stage::Live, Stage::Forward}) {
            const auto error = page.validate(stage);
            if (error.field != field || error.message != message || !confirmations.isEmpty())
                qFatal("Unexpected validation result while expecting '%s'", qPrintable(message));
        }
    };
    number.updateNumberInput("20");
    expectLiveError(&number, "Enter a number between 1 and 5.");
    number.setEnabled(false);
    expectLiveError(&radio, "Please select an option to continue.");
    number.setEnabled(true);
    number.updateNumberInput("2");
    radio.setValue(QStringLiteral("a"));
    expectLiveError(&text, "Required");
    text.setValue(QStringLiteral("filled"));
    expectLiveError(&pair.password, "Passwords must match and not be empty.");
    pair.password.setValue(QStringLiteral("test"));
    pair.repeat.setValue(pair.password.value());
    expectLiveError(&text, "Custom");
    customError = false;
    if (page.validate(Stage::Live).field || !confirmations.isEmpty()) qFatal("Live ran forward validation");
    for (bool automatic : {false, true}) {
        const auto error = page.validate(Stage::Forward, automatic);
        if (error.field != &text || error.message != "Forward") qFatal("Forward validation was skipped");
    }
    if (confirmations != QList<bool>{false, true}) qFatal("Incorrect automatic flag");
}

static ui::FormField *findField(const MInstall &window, Step step, const QString &configKey)
{
    const auto *page = window.pageDefinition(step);
    for (auto *field : page->fields) {
        if (field->configKey == configKey) return field;
    }
    qFatal("Missing field '%s' on step %d", qPrintable(configKey), int(step));
}

static void checkLayoutBuilder(AutoPart &layout, PartMan::Device *drive)
{
    auto state = [&] {
        QList<std::tuple<QString, QString, int, int, int, bool, bool>> fields;
        for (auto *field : layout.installationPage().fields) {
            if (field->kind == ui::FormField::Kind::Number)
                fields.emplaceBack(field->label, field->description, field->minimum, field->maximum,
                    field->value().toInt(), field->enabled, field->hasConfigError());
        }
        return std::tuple(fields, layout.partSize(AutoPart::Root), layout.partSize(AutoPart::Home));
    };
    auto cancelBuilder = [&] {
        const auto before = state();
        QTimer::singleShot(0, [] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto *slider = dialog ? dialog->findChild<QSlider *>() : nullptr;
            if (!slider) qFatal("Layout Builder did not open");
            slider->setValue(50);
            dialog->reject();
        });
        layout.builderGUI(drive);
        if (state() != before) qFatal("Cancelling Layout Builder changed the wizard's percentage fields or sizes");
    };
    cancelBuilder(); // No system drive selected.
    layout.scan();   // Select the fixture drive and calculate its sizes.
    cancelBuilder();
    const auto valid = state();
    QScopedValueRollback undersized(drive->size, 1LL);
    layout.setParams(drive, false, false, false);
    if (state() != valid) qFatal("A rejected drive changed the previous sizing calculation");
}

// Exercise the registered route independently of installation I/O. Use actual module state for
// disk encryption and account discovery, including stale settings from the other storage mode.
class WizardRouteTest
{
    struct Storage {
        QString target;
        bool encrypted;
        QList<Step> pages; // Between Installation and Confirmation.
    };

    static void expectTarget(const MInstall &window, Step page, int direction, int expected, const QString &scenario)
    {
        const int actual = window.adjacentPage(page, direction);
        if (actual != expected)
            qFatal("%s: step %d direction %+d expected %d, got %d", qPrintable(scenario), page, direction, expected, actual);
    }

public:
    static void checkOldHomeAuto(const QCommandLineParser &parser)
    {
        MIni defaults({}, MIni::ReadOnly);
        const QString path = QStringLiteral("old-home.conf");
        writeFixture(path, "[Localization]\nTimezone=Etc/UTC\n"
                           "[User]\nUsername=wizard-home-fixture\nOldHomeAction=unknown\n");
        MInstall window(defaults, parser, path);

        // Acknowledge the expected config warning during startup.
        QTimer dismiss;
        if (window.frontend().graphical()) {
            QObject::connect(&dismiss, &QTimer::timeout, &window, [&] {
                if (auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                    dismiss.stop();
                    dialog->accept();
                }
            });
            dismiss.start(1);
        } else if (ungetch('\n') == ERR) qFatal("Could not acknowledge the configuration warning");

        qApp->processEvents();
        auto &shell = window.frontend();
        if (window.getCurrentPage() != Step::USER || MSettings::isBadWidget(shell.pageWidget(Step::USER))
            || !MSettings::isBadWidget(shell.pageWidget(Step::OLDHOME)))
            qFatal("Invalid OldHomeAction must mark only the Old Home page");
        window.base->homes = {QStringLiteral("wizard-home-fixture")};
        qApp->processEvents(); // Deliver the automatic Next scheduled on User.
        qApp->processEvents(); // Paint Old Home and deliver any further queued advance.
        if (window.getCurrentPage() != Step::OLDHOME || window.automatic)
            qFatal("Automatic navigation did not stop on the existing home decision");
    }

    static void prepareAutoMountClose(MInstall &window, bool preexistingInhibit)
    {
        // PATH and the runtime directories are private to this test process.
        auto script = [](const QString &name, const QByteArray &body) {
            writeFixture(name, "#!/bin/sh\n" + body);
            if (!QFile::setPermissions(name, QFileDevice::ReadOwner | QFileDevice::ExeOwner))
                qFatal("Could not make automount fixture executable");
        };
        script("systemctl", R"SH(
case "$1:$2" in
    list-units:*) printf '%s loaded\n' data.mount backup.mount kept.mount failed.mount ;;
    --runtime:mask)
        if [ -f interrupt-mask ]; then
            /bin/ln -s /dev/null systemd/system/failed.mount || exit 1
            echo ready
            exec /bin/sleep 3
        fi
        /bin/ln -s /dev/null systemd/system/data.mount
        /bin/ln -s /dev/null systemd/system/backup.mount
        exit 1 ;; # A batch may have partially succeeded.
    *) printf '%s\n' "$@" >> unmask-args ;;
esac
)SH");
        script("ps", "echo udisksd");
        script("grep", R"SH(
if [ "$1" = -El ]; then printf '%s\n' '/lib/udev/rules.d/new override.rules' /lib/udev/rules.d/kept.rules
else exec /usr/bin/grep "$@"; fi
)SH");
        script("udevadm", "echo \"$*\" >> udev-actions");
        if (!QFile::link("/usr/bin/cut", "cut") || !QFile::link("/bin/rm", "rm")
            || !QDir().mkpath("udev/rules.d") || !QDir().mkpath("systemd/system")
            || !QFile::link("/dev/null", "systemd/system/kept.mount"))
            qFatal("Could not set up automount fixtures");
        writeFixture("udev/rules.d/kept.rules", "existing override");
        if (preexistingInhibit) writeFixture("udev/rules.d/99-mx-automount-inhibit.rules", "existing inhibit");
        window.disableAutoMount(QDir::currentPath());
        if (!QFile::exists("udev/rules.d/new override.rules") || !QFile::exists("udev/rules.d/99-mx-automount-inhibit.rules"))
            qFatal("Missing expected rule before close");
        QFile::remove("ps"); // The daemon state at exit must not affect restoration.
        window.proc.halt(true);
    }

    static void checkAutoMountClose(MInstall &window, bool preexistingInhibit)
    {
        auto contents = [](const QString &path) {
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly)) qFatal("Missing fixture %s", qPrintable(path));
            return file.readAll();
        };
        // run() has already restored the session. A second call must issue no commands.
        if (QFile::exists("udev/rules.d/new override.rules") || !QFile::exists("unmask-args"))
            qFatal("Early close did not restore automount");
        window.restoreAutoMount();
        if (contents("unmask-args") != "--runtime\nunmask\n--quiet\n--\ndata.mount\nbackup.mount\n"
            || contents("udev/rules.d/kept.rules") != "existing override")
            qFatal("Restored more or fewer automount changes than the installer made");
        const QString inhibit = "udev/rules.d/99-mx-automount-inhibit.rules";
        if (preexistingInhibit) {
            if (QFile::exists("udev-actions") || contents(inhibit) != "existing inhibit")
                qFatal("Changed a pre-existing inhibit rule or reloaded udev");
        } else if (QFile::exists(inhibit)
            || contents("udev-actions") != "control --reload\ntrigger --subsystem-match=block\ncontrol --reload\ntrigger\n")
            qFatal("Did not remove and reload the installer's inhibit rule exactly once");
    }

    static void checkInterruptedMask(MInstall &window)
    {
        writeFixture("interrupt-mask", {});
        writeFixture("unmask-args", {});
        QObject lifetime;
        QObject::connect(&window.proc, &QProcess::readyReadStandardOutput, &lifetime, [&] {
            if (window.proc.program() == "systemctl" && window.proc.arguments().contains("mask"))
                window.proc.halt(true); // The fake emits output only after creating the link.
        });
        // Make the interrupted exec itself throw, before disableAutoMount can do further work.
        static constexpr char failure[] = "mask interrupted";
        try {
            MProcess::Section section(window.proc, failure);
            window.disableAutoMount(QDir::currentPath());
            qFatal("Expected an interrupted mask batch");
        } catch (const char *message) {
            if (message != failure || !window.proc.halted()) qFatal("Unexpected mask interruption");
        }
        window.restoreAutoMount();
        window.proc.unhalt();
        QFile args("unmask-args");
        if (!args.open(QIODevice::ReadOnly) || args.readAll() != "--runtime\nunmask\n--quiet\n--\nfailed.mount\n")
            qFatal("Did not restore exactly the mask installed before interruption");
    }

    static void checkSpaceConfirms(MInstall &window, TuiShell &shell)
    {
        QScopedValueRollback restore(window.forms[Step::NETWORK].traits.spaceConfirms, true);
        window.gotoPage(Step::NETWORK);
        if (window.getCurrentPage() != Step::NETWORK) qFatal("Could not enter Network");
        shell.handleInput(' ');
        if (window.getCurrentPage() != Step::LOCALIZATION)
            qFatal("Space did not advance a page registered with spaceConfirms");
        shell.handleInput(TuiShell::AltLeft);
        shell.handleInput(TuiShell::AltLeft);
        if (window.getCurrentPage() != Step::SWAP) qFatal("Could not return to Swap");
    }

    static void run(MInstall &window, const QString &mode, bool tui)
    {
        QList<Storage> storage{
            {"Drives", false, {}}, {"Drives", true, {Step::ENCRYPTION}},
            {"Partitions", false, {Step::PARTITIONS}}, {"Partitions", true, {Step::PARTITIONS, Step::ENCRYPTION}},
            {"Replace", false, {Step::REPLACE}}, {"Replace", true, {Step::REPLACE}}
        };
        PartMan::Device *volume = nullptr;
        if (mode == "oobe") {
            storage = {{QString(), false, {}}};
        } else {
            auto *drive = scanFixtureDisk(*window.partman);
            if (!tui && mode == "regular") {
                if (window.autopart->selectedDrive(*findField(window, Step::INSTALLATION, "System")))
                    qFatal("Expected an unselected system drive before the layout-builder test");
                checkLayoutBuilder(*window.autopart, drive);
            }
            window.autopart->scan();
            volume = drive->addPart(16 * GB, "/", false);
            findField(window, Step::INSTALLATION, "Target")->setValue(QStringLiteral("Partitions"));
            if (!window.partman->validate(true)) qFatal("Invalid custom-layout fixture");
            window.configFile = QStringLiteral("settings.conf"); // The OEM preview already saved its result.
            window.advanced = false;
            if (window.showPage(Step::CONFIRM, Step::CONFIRM + 1) != Step::BOOT || !window.advanced)
                qFatal("Custom confirmation must enable advanced before choosing the next page");
        }
        findField(window, Step::USER, "Username")->setValue(QStringLiteral("wizard-route-fixture"));
        window.automatic = true; // No interactive empty-password prompt in the User forward check.

        for (const Storage &layout : storage) {
            if (volume) {
                findField(window, Step::INSTALLATION, "Target")->setValue(layout.target);
                findField(window, Step::INSTALLATION, "Encrypt")->setValue(
                    layout.target == "Partitions" ? !layout.encrypted : layout.encrypted);
                volume->encrypt = layout.target == "Drives" ? !layout.encrypted : layout.encrypted;
            }
            for (bool advanced : {false, true}) {
                // A custom layout always enables advanced before leaving Confirmation.
                window.advanced = advanced || layout.target == "Partitions";
                for (bool snapshot : {false, true}) {
                    if (mode != "regular" && snapshot) continue;
                    window.oobe->haveSnapshotUserAccounts = snapshot;
                    for (bool oldHome : {false, true}) {
                        if (oldHome && (mode != "regular" || snapshot)) continue;
                        const QString scenario = QString("%1 %2 encrypted=%3 advanced=%4 snapshot=%5 oldHome=%6")
                            .arg(mode, layout.target).arg(layout.encrypted).arg(advanced).arg(snapshot).arg(oldHome);
                        if (window.base) window.base->homes = oldHome ? QStringList{window.oobe->username()} : QStringList{};
                        window.haveOldHome = !oldHome; // User must recompute even after a previous visit.

                        QList<Step> path{Step::SPLASH, Step::TERMS};
                        if (mode != "oobe") {
                            path << Step::INSTALLATION << layout.pages << Step::CONFIRM;
                            if (tui || advanced || layout.target == "Partitions") path << Step::BOOT;
                            path << Step::SWAP;
                        }
                        if (mode != "oem") {
                            path << Step::NETWORK << Step::LOCALIZATION;
                            if (!snapshot) {
                                path << Step::USER;
                                if (oldHome) path << Step::OLDHOME;
                            }
                        }
                        path << Step::TIPS << Step::END;

                        for (int i = 0; i < path.size(); ++i) {
                            const Step page = path[i];
                            const int next = i + 1 < path.size() ? path[i + 1] : Step::END + 1;
                            if (page == Step::USER && window.showPage(page, page + 1) != next)
                                qFatal("%s: User did not route using the current home directory", qPrintable(scenario));
                            expectTarget(window, page, 1, next, scenario);
                            if (page == Step::TIPS) {
                                for (auto phase : {MInstall::PH_INSTALLING, MInstall::PH_WAITING_FOR_INFO}) {
                                    window.phase = phase;
                                    expectTarget(window, page, -1, tui ? page : path[i - 1], scenario);
                                }
                                window.phase = MInstall::PH_CONFIGURING;
                                expectTarget(window, page, -1, page, scenario);
                                continue;
                            }
                            const bool back = i > 0 && page != Step::BOOT && page != Step::END
                                && (page != Step::SWAP || advanced || layout.target == "Partitions");
                            expectTarget(window, page, -1, back ? path[i - 1] : page, scenario);
                        }
                    }
                }
            }
        }
        expectTarget(window, Step::SERVICES, -1, Step::LOCALIZATION, mode);
        expectTarget(window, Step::SERVICES, 1, Step::LOCALIZATION, mode);
        window.phase = MInstall::PH_WAITING_FOR_INFO;
        if (window.showPage(Step::TIPS, Step::END) != Step::TIPS) qFatal("Advanced while installation was running");
        window.phase = MInstall::PH_FINISHED;
        if (window.showPage(Step::TIPS, Step::END) != Step::END) qFatal("Could not finish installation");
    }
};

static void checkCountdownCancel(MInstall &window, bool tui)
{
    if (tui) {
        if (ungetch('c') == ERR) qFatal("Could not queue countdown cancellation");
        // ungetch is LIFO: the cancel key must still work after an input burst
        // that would have exhausted all 50 ticks of the old countdown.
        for (int i = 0; i < 60; ++i) {
            if (ungetch(i % 2 ? 'x' : KEY_RESIZE) == ERR) qFatal("Could not queue countdown input");
        }
    } else {
        QTimer::singleShot(0, &window, [&window] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog || dialog->parentWidget() != &window || dialog->windowTitle() != "Restarting")
                qFatal("Expected modal restart countdown");
            auto *cancel = dialog->findChild<QPushButton *>();
            if (!cancel || cancel->text() != "Cancel Restart") qFatal("Missing countdown cancel button");
            cancel->click();
        });
    }
    if (window.frontend().confirmRebootCountdown()) qFatal("Cancelled restart was accepted");
}

static void checkTerminalConfirmations(WizardShell &shell)
{
    // A native Qt dialog would enter a nested event loop and hang under the offscreen plugin.
    QObject guard;
    QTimer::singleShot(0, &guard, [] { qFatal("Terminal confirmation opened a Qt event loop"); });
    for (auto confirm : {&WizardShell::confirmFirmwareMismatch, &WizardShell::confirmAbort}) {
        for (int key : {'\n', '\x1b'}) {
            if (ungetch(key) == ERR || (shell.*confirm)()) qFatal("Terminal confirmation did not default to No");
        }
        if (ungetch(27) == ERR || ungetch(3) == ERR || ungetch('\t') == ERR || (shell.*confirm)())
            qFatal("Ctrl-C accepted a modal confirmation with Yes highlighted");
        // ungetch is a stack. Tab selects Yes, then Enter confirms it.
        if (ungetch('\n') == ERR || ungetch('\t') == ERR || !(shell.*confirm)())
            qFatal("Terminal confirmation did not accept Yes");
    }
}

static void checkCustomPageError(MInstall &window)
{
    auto field = ui::FormField::text("Label", "Partition label");
    const ui::FormError error{&field, "Invalid label", "Choose another partition label."};
    bool shown = false;
    QObject lifetime;
    QTimer::singleShot(0, &lifetime, [&] {
        auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        if (!box || box->text() != error.message || box->informativeText() != error.detail)
            qFatal("Missing validation feedback on a custom Qt page");
        shown = true;
        box->accept();
    });
    window.frontend().showError(Step::PARTITIONS, error);
    if (!shown) qFatal("The custom Qt page error was suppressed");
}

static void checkTerminalMessages(FILE *terminal)
{
    if (has_colors()) {
        for (short pair = 1; pair <= 5; ++pair) {
            short foreground, background;
            if (pair_content(pair, &foreground, &background) == ERR || foreground == background)
                qFatal("Message-box colour pair %d is unreadable", pair);
        }
    }

    using Box = ui::QMessageBox;
    auto capture = [&](const QString &message, std::initializer_list<int> keys) {
        const long start = std::ftell(terminal);
        for (auto key = std::rbegin(keys); key != std::rend(keys); ++key)
            if (ungetch(*key) == ERR) qFatal("Could not queue message-box input");
        if (Box::warning(nullptr, "Warning", message, Box::Yes | Box::No, Box::No) != Box::No)
            qFatal("Scrolling changed the selected button");
        std::fflush(terminal);
        QByteArray output(std::ftell(terminal) - start, '\0');
        if (pread(fileno(terminal), output.data(), output.size(), start) != output.size())
            qFatal("Could not read the message-box output");
        return output;
    };

    const auto list = capture("Too small:<br/><ul><li>root<ul><li>home</li></ul></li>"
                              "<li>boot &amp; EFI</li></ul><br/>Continue?", {'\n'});
    for (const auto *part : {"Too small:", "- root", "- home", "- boot & EFI", "Continue?", "[ No ]"})
        if (!list.contains(part)) qFatal("Missing text in the volume warning: %s", part);
    if (list.contains("<li>") || list.contains("<ul>") || list.contains("<br/>"))
        qFatal("The terminal displayed HTML markup");

    QString message = QStringLiteral("A long explanation ").repeated(COLS) + "wrapped ending\n";
    for (int i = 0; i < LINES; ++i) message += QStringLiteral("Volume %1\n").arg(i);
    message += "Last question?";
    const auto initial = capture(message, {'\n'});
    if (initial.contains("Last question?") || !initial.contains("[ No ]"))
        qFatal("Expected an overflowing message with visible buttons");
    const auto scrolled = capture(message, {KEY_DOWN, KEY_UP, KEY_NPAGE, KEY_PPAGE,
                                           KEY_NPAGE, KEY_NPAGE, KEY_NPAGE, KEY_NPAGE, '\n'});
    if (!scrolled.contains("wrapped ending") || !scrolled.contains("Last question?"))
        qFatal("Scrolling did not reveal the whole message");

    if (qtui::displayWrapped(u"ab cdef\n\n界界e\u0301𠀀", 4)
        != QStringList{"ab", "cdef", "", QStringLiteral("界界"), QStringLiteral("e\u0301𠀀")})
        qFatal("Word wrapping lost a paragraph or split a wide or combining character");
    if (qtui::displayWrapped(u"a界\u0301b", 1) != QStringList{"a", QStringLiteral("界\u0301"), "b"})
        qFatal("A glyph wider than the line must survive with its combining mark");
    if (qtui::displayWrapped(u"ab\nc", 0) != QStringList{"", ""})
        qFatal("A zero-width layout must retain one empty line per paragraph");
}

static void checkQtLiveNext(MInstall &window)
{
    window.gotoPage(Step::SWAP); // Back from Network.
    window.gotoPage(Step::INSTALLATION);
    if (window.getCurrentPage() != Step::INSTALLATION) qFatal("Expected installation page");
    auto *next = window.findChild<QPushButton *>("pushNext");
    auto *number = findField(window, Step::INSTALLATION, "RootPortion");
    number->setEnabled(true);
    if (!next->isEnabled()) qFatal("Expected an initially valid installation page");
    number->updateNumberInput("bad");
    if (next->isEnabled()) qFatal("Qt Next did not react to a numeric field without other rules");
    number->updateNumberInput(number->value().toString());
    if (!next->isEnabled()) qFatal("Correcting the numeric field did not enable Qt Next");
}

static void checkReplacePassphrase(MInstall &window, int fd)
{
    writeFixture("lsblk", R"(#!/bin/sh
echo '{"blockdevices":[{"type":"disk","name":"fixture","path":"/dev/fixture","size":68719476736,"children":[
{"name":"fixture1","path":"/dev/fixture1","size":34359738368,"fstype":"crypto_LUKS"}]}]}'
)");
    writeFixture("cryptsetup", R"(#!/bin/sh
case "$1" in
    luksUUID) echo fixture ;;
    --readonly) /bin/cat > unlock-input ;;
esac
)");
    for (const auto *script : {"lsblk", "cryptsetup"})
        if (!QFile::setPermissions(script, QFileDevice::ReadOwner | QFileDevice::ExeOwner))
            qFatal("Could not make Replace fixtures executable");

    // At 254 bytes, Backspace frees the entire final grapheme. A two-byte
    // character and a space then fit exactly, leaving no room for Ă.
    const QString prefix = QString(125, u'é') + u'a';
    const QByteArray keys = prefix.toUtf8() + "e\xcc\x81\x7f" + QStringLiteral("é Ă\n").toUtf8();
    if (write(fd, keys.constData(), keys.size()) != keys.size()) qFatal("Could not send passphrase");
    const auto *page = window.pageDefinition(Step::REPLACE);
    for (auto *field : page->fields)
        if (field->kind == ui::FormField::Kind::Button) field->activate();
    QFile captured("unlock-input");
    if (!captured.open(QIODevice::ReadOnly) || captured.readAll() != (prefix + QStringLiteral("é ")).toUtf8())
        qFatal("Replace supplied different UTF-8 bytes to cryptsetup");
    if (!QFile::remove("lsblk") || !QFile::remove("cryptsetup")) qFatal("Could not remove Replace fixtures");
}

static void checkTranslatedTerminal(MInstall &window, TuiShell &shell)
{
    struct Translator : QTranslator {
        QString previous = QString(18, u'界') + QStringLiteral(" (%1)");
        QString next = QStringLiteral("N<%1>");
        bool isEmpty() const override { return false; }
        QString translate(const char *context, const char *source, const char *, int) const override {
            if (QByteArrayView(context) == "TuiShell") {
                if (QByteArrayView(source) == "[ Previous (%1) ]") return previous;
                if (QByteArrayView(source) == "[ Next (%1) ]") return next;
            }
            if (QByteArrayView(context) == "QPlatformTheme" && QByteArrayView(source) == "&Yes")
                return QStringLiteral("A && B(&Y)");
            return {};
        }
    } translator;
    if (!qApp->installTranslator(&translator)) qFatal("Could not install terminal translation fixture");

    qtui::TMessageBox box;
    box.setStandardButtons(qtui::TMessageBox::Yes | qtui::TMessageBox::No);
    box.show();
    box.render();
    QByteArray row(COLS + 1, '\0');
    mvinnstr((LINES - 10) / 2 + 7, 0, row.data(), COLS);
    if (!row.contains("[ A & B ]") || !row.contains("[ No ]"))
        qFatal("Standard button translation, mnemonic removal or English fallback failed");

    mousemask(ALL_MOUSE_EVENTS, nullptr);
    auto click = [&](int x, Step expected) {
        MEVENT event{};
        event.y = LINES - 1;
        event.x = x;
        event.bstate = BUTTON1_CLICKED;
        if (ungetmouse(&event) == ERR) qFatal("Could not queue footer click");
        shell.handleInput(qtui::readKey(stdscr));
        if (window.getCurrentPage() != expected) qFatal("Unexpected footer click target at column %d", x);
    };
    const int nextX = qtui::displayWidth(translator.previous.arg(QStringLiteral("Ctrl-P"))) + 1;
    shell.renderCurrentPage();
    if ((mvinch(LINES - 1, nextX) & A_CHARTEXT) != 'N') qFatal("Translated Next drawn at wrong column");
    click(22, Step::SWAP); // The old Next position now falls on disabled Previous.
    click(nextX + 2, Step::NETWORK);
    shell.renderCurrentPage();
    click(1, Step::SWAP); // Enabled Previous uses its translated rectangle.

    translator.next = QString(COLS, u'N') + QStringLiteral(" %1");
    shell.renderCurrentPage();
    if ((mvinch(LINES - 1, nextX) & A_CHARTEXT) != 'N') qFatal("Expected a partially visible Next");
    click(nextX, Step::SWAP);
    translator.previous = QString(COLS, u'P') + QStringLiteral(" %1");
    shell.renderCurrentPage();
    click(nextX, Step::SWAP); // Next is entirely offscreen.
    qApp->removeTranslator(&translator);
    shell.renderCurrentPage();
}

static void checkTerminalPartitionManager(MInstall &window)
{
    auto *page = window.findChild<ui::TuiPartitions *>();
    if (!page) qFatal("Missing terminal partition page");
    auto footerContains = [&](QStringView text) {
        for (const auto &line : page->footer())
            for (const auto &hint : line)
                if (hint.text.contains(text)) return true;
        return false;
    };
    if (footerContains(u"P: partition manager")) qFatal("Missing partition manager advertised");

    auto check = [&](const QByteArray &action, bool failed) {
        writeFixture("cfdisk", "#!/bin/sh\n: > cfdisk-ran\n" + action + '\n');
        if (!QFile::setPermissions("cfdisk", QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner))
            qFatal("Could not make cfdisk fixture executable");
        page->handleControlKey('P');
        if (!QFile::remove("cfdisk-ran")) qFatal("Partition manager was not invoked");
        if (!footerContains(failed ? u"Could not run cfdisk." : u"P: partition manager"))
            qFatal("Wrong partition-manager footer after %s", action.constData());
    };
    check("exit 126", true);
    check("exit 127", true);
    check("kill -TERM $$", true);
    check("exit 143", false);
    check("exit 1", false);
    check("exit 0", false);
    if (!QFile::remove("cfdisk")) qFatal("Could not remove cfdisk fixture");
}

static void checkDisabledTerminalEdit()
{
    auto name = ui::FormField::text("Name", "Name");
    ui::FormPage page{{}, {&name}};
    ui::TuiForm form(page, nullptr);
    form.render(LINES - 3);
    if (!form.editingText()) qFatal("Expected initial focus on the text field");
    name.setEnabled(false);
    if (form.editingText()) qFatal("Disabled field retained text editing before repaint");
    form.footer();
    if (form.editingText()) qFatal("All-disabled form reported an active text editor");
    name.setEnabled(true);
    form.handleKey('a');
    if (name.value().toString() != "a") qFatal("Re-enabled field did not resume editing");
}

static void checkTerminalNumberLayout()
{
    auto size = ui::FormField::number("Size", "Maximum size of the swap file", 2, -8, 8, " MB");
    auto name = ui::FormField::text("Name", "Name");
    ui::FormPage page{{}, {&size, &name}};
    ui::TuiForm form(page, nullptr);
    writeFixture("bad-size.conf", "Size=99\n");
    MSettings config("bad-size.conf", false);
    page.manageConfig(config);

    const int originalCols = COLS;
    if (resize_term(LINES, 60) == ERR) qFatal("Could not narrow the test terminal");
    auto draw = [&] { erase(); form.render(LINES - 3); };
    draw();
    if ((mvinch(4, 0) & A_CHARTEXT) != '!' || (mvinch(6, 0) & A_CHARTEXT) == '!')
        qFatal("The invalid config field was not marked distinctly");
    char endOfEdit[5]{};
    mvinnstr(4, COLS - 5, endOfEdit, 4);
    if (QByteArray(endOfEdit) != "] MB") qFatal("The narrow number editor lost its suffix");

    form.handleKey('\t');
    draw();
    form.handleMouse(4, COLS - 3); // Clicking the suffix must leave focus on Name.
    form.handleKey('a');
    if (name.value().toString() != "a") qFatal("The suffix captured an editor click");
    form.handleMouse(4, COLS - 6); // Last cell inside the brackets.
    draw();
    form.handleKey(KEY_BACKSPACE);
    form.handleKey('-');
    form.handleKey('5');
    draw();
    if (size.value().toInt() != -5 || (mvinch(4, 0) & A_CHARTEXT) == '!')
        qFatal("Correcting the signed number did not clear its config marker");
    if (resize_term(LINES, originalCols) == ERR) qFatal("Could not restore the test terminal");
}

static void checkPendingSwapSize(MInstall &window)
{
    auto &terminal = dynamic_cast<TuiShell &>(window.frontend());
    auto *size = findField(window, Step::SWAP, "Size");
    // The test has no target disks. Enable just the numeric editor independently of the swap path.
    size->setEnabled(true);
    size->setRange(1, 5);
    size->setValue(2);
    terminal.handleInput('\t');
    terminal.renderCurrentPage();
    if (unget_wch(L'Ă') == ERR) qFatal("Could not queue non-numeric text");
    terminal.handleInput(qtui::readKey(stdscr));
    if (size->inputInvalid()) qFatal("Number field accepted a non-ASCII character");
    for (int key : {'a', '.', '-'}) {
        terminal.handleInput(key);
        if (size->inputInvalid()) qFatal("Positive number field accepted '%c'", key);
    }
    terminal.handleInput(KEY_BACKSPACE);
    terminal.handleInput('9');
    if (window.canGoNext() || !size->inputInvalid() || size->value().toInt() != 2)
        qFatal("Out-of-range Swap input should block Next and keep the committed size");
    terminal.advance();
    if (window.getCurrentPage() != Step::SWAP) qFatal("Advanced with invalid Swap input");
    // A changed range can accept the pending text without another keystroke.
    size->setRange(1, 30);
    if (!window.canGoNext() || size->inputInvalid() || size->value().toInt() != 9)
        qFatal("Widening the range did not commit the displayed Swap size");
    size->setRange(1, 5);
    if (!window.canGoNext() || size->value().toInt() != 5) qFatal("Narrowing the range did not clamp the size");
    terminal.handleInput('9');
    if (window.canGoNext()) qFatal("Expected an invalid edit before leaving Swap");
    size->setEnabled(false);
    terminal.advance();
    if (window.getCurrentPage() != Step::NETWORK || size->inputInvalid()) qFatal("Leaving Swap did not discard pending input");
    terminal.handleInput(TuiShell::AltLeft);
    if (window.getCurrentPage() != Step::SWAP || !window.canGoNext()) qFatal("Could not return to Swap");
}

// Use the same input descriptor for ncurses and the Qt socket notifier.
static void sendTerminalKey(int fd, char key)
{
    if (write(fd, &key, 1) != 1) qFatal("Could not send terminal input");
}

static void checkTerminalDecoding(int fd)
{
    const QByteArray bytes = QStringLiteral("𠀀").toUtf8();
    for (int i = 0; i < bytes.size(); ++i) {
        sendTerminalKey(fd, bytes.at(i));
        const int key = qtui::readModalKey(stdscr, 0);
        if (i + 1 == bytes.size() ? qtui::keyText(key) != u"𠀀" : key != ERR)
            qFatal("Lost a character split across nonblocking reads");
    }

    auto readBytes = [fd](const QByteArray &input, int timeoutMs = 0) {
        if (write(fd, input.constData(), input.size()) != input.size()) qFatal("Could not send terminal bytes");
        return qtui::readModalKey(stdscr, timeoutMs);
    };
    if (readBytes(QByteArray::fromHex("ff41")) != 'A')
        qFatal("An invalid byte swallowed the following ASCII key");
    if (qtui::keyText(readBytes(QByteArray::fromHex("c3c3a9"))) != u"é")
        qFatal("An invalid prefix swallowed the start of the next character");
    if (readBytes(QByteArray::fromHex("c341")) != 'A')
        qFatal("An incomplete prefix swallowed the following ASCII key");
    QElapsedTimer elapsed;
    elapsed.start();
    if (readBytes(QByteArray::fromHex("ff"), 20) != ERR || elapsed.elapsed() > 250)
        qFatal("A lone invalid byte did not time out promptly");
    if (readBytes("A") != 'A') qFatal("An invalid byte survived a timed read");
}

static void checkTerminalNavigation(MInstall &window, TuiShell &shell, int fd)
{
    QObject lifetime;
    bool edited = false;
    auto *name = findField(window, Step::NETWORK, "ComputerName");
    QObject::connect(name, &ui::FormField::valueChanged, &lifetime, [&] {
        edited = true;
        QEventLoop nested;
        sendTerminalKey(fd, 14); // Ctrl-N while an editor's signal is still on the stack.
        QTimer::singleShot(100, &nested, &QEventLoop::quit);
        nested.exec();
        if (window.getCurrentPage() != Step::NETWORK) qFatal("Nested input re-entered navigation");

        QTimer::singleShot(0, &lifetime, [&] {
            if (window.getCurrentPage() != Step::NETWORK) qFatal("Busy input was replayed");
            sendTerminalKey(fd, 14); // The next ordinary input must still work.
        });
    });
    auto *stack = window.findChild<QStackedWidget *>("widgetStack");
    QObject::connect(stack, &QStackedWidget::currentChanged, &lifetime, [&](int page) {
        if (page != Step::LOCALIZATION || !edited) qFatal("Unexpected notifier-driven navigation");
        shell.exitWizard(37);
    });
    QTimer::singleShot(3000, &lifetime, [] { qFatal("Terminal input timed out"); });
    sendTerminalKey(fd, 'z');
    if (shell.run() != 37) qFatal("Terminal event loop lost its exit code");
}

static void checkTerminalProgress(MInstall &window, TuiShell &shell, int fd)
{
    QObject lifetime;
    auto *restart = findField(window, Step::TIPS, "Restart");
    const bool initial = restart->value().toBool();
    auto *stack = window.findChild<QStackedWidget *>("widgetStack");
    int confirmations = 0;
    QObject::connect(ui::Context::instance(), &ui::Context::terminalModalChanged, &lifetime, [&](bool active) {
        if (active) {
            ++confirmations;
            sendTerminalKey(fd, '\n'); // Accept the default No.
        }
    });
    QObject::connect(stack, &QStackedWidget::currentChanged, &lifetime, [&](int page) {
        if (page == Step::END) shell.exitWizard(0);
        else if (page != Step::TIPS) qFatal("Unexpected page during install");
    });
    // The pretend phase has set PH_INSTALLING before it publishes progress.
    QObject::connect(&shell, &WizardShell::progressChanged, &lifetime, [&] {
        QEventLoop nested;
        QSet<char> frames;
        QTimer sample;
        QObject::connect(&sample, &QTimer::timeout, &nested, [&] {
            if ((mvinch(3, 2) & A_CHARTEXT) == '[')
                frames.insert(char(mvinch(3, 3) & A_CHARTEXT));
        });
        sample.start(20);
        QTimer::singleShot(30, &nested, [&] { sendTerminalKey(fd, ' '); });
        QTimer::singleShot(60, &nested, [&] { sendTerminalKey(fd, 3); });
        QTimer::singleShot(350, &nested, &QEventLoop::quit);
        nested.exec();
        if (frames.size() < 2 || restart->value().toBool() == initial)
            qFatal("Spinner or restart checkbox did not respond during install");
    });
    QTimer::singleShot(3000, &lifetime, [] { qFatal("Terminal install timed out"); });
    sendTerminalKey(fd, 14);
    if (shell.run() != 0 || confirmations != 1 || window.getCurrentPage() != Step::END) qFatal("Terminal install did not finish");
}

static void checkTerminalStartup(MIni &defaults, const QCommandLineParser &parser, int fd)
{
    {
        MInstall window(defaults, parser, "settings.conf");
        window.frontend().exitWizard(39);
        QObject guard;
        QTimer::singleShot(0, &guard, [] { qFatal("Entered the event loop after an early exit"); });
        if (window.run() != 39) qFatal("Lost the terminal exit code requested before run");
    }
    // All pages exist when the storage scan starts. Fail that command inside startup's
    // normal exception handler, without depending on which live media is mounted.
    writeFixture("dmsetup", "#!/bin/sh\nif [ -f pause-scan ]; then exec /bin/sleep 10; fi\nexit 1\n");
    if (!QFile::setPermissions("dmsetup", QFileDevice::ReadOwner | QFileDevice::ExeOwner))
        qFatal("Could not make the startup fixture executable");
    writeFixture("bad-startup.conf", "[Storage]\nTarget=invalid\n");

    for (bool closeDuringScan : {false, true}) {
        if (closeDuringScan) writeFixture("pause-scan", {});
        MInstall window(defaults, parser, "bad-startup.conf");
        auto *proc = window.findChild<MProcess *>();
        auto *stack = window.findChild<QStackedWidget *>("widgetStack");
        auto *log = window.findChild<QListWidget *>("listLog");
        std::optional<MProcess::Section> failure;
        QObject lifetime;
        int dialogs = 0;
        bool scanned = false;
        QObject::connect(stack, &QStackedWidget::currentChanged, &lifetime, [](int page) {
            if (page != Step::SPLASH) qFatal("Startup failure or close left Splash");
        });
        QObject::connect(proc, &QProcess::started, &lifetime, [&] {
            if (scanned || proc->program() != "dmsetup") return;
            scanned = true;
            if (closeDuringScan) sendTerminalKey(fd, 3);
            else failure.emplace(*proc, "The installation media is corrupt.");
        });
        QObject::connect(ui::Context::instance(), &ui::Context::terminalModalChanged, &lifetime, [&](bool active) {
            if (!active) return;
            ++dialogs;
            sendTerminalKey(fd, '\n');
        });
        QTimer::singleShot(3000, &lifetime, [] { qFatal("Terminal startup did not exit"); });
        const int result = window.run();
        const int failures = log->findItems("FAILED START - The installation media is corrupt.", Qt::MatchExactly).size();
        if (!scanned || result != (closeDuringScan ? EXIT_SUCCESS : EXIT_FAILURE)
            || dialogs != (closeDuringScan ? 0 : 1) || failures != (closeDuringScan ? 0 : 1)
            || window.getCurrentPage() != Step::SPLASH)
            qFatal("Incorrect terminal startup failure or close handling");
        QFile::remove("pause-scan");
    }
    QFile::remove("dmsetup");
}

static void checkTerminalClose(MIni &defaults, const QCommandLineParser &parser, const QString &config,
                               const QString &mode, int fd)
{
    MInstall window(defaults, parser, config);
    qApp->processEvents(); // Finish startup before testing the ordinary close path.
    auto &shell = window.frontend();
    QObject lifetime;
    int confirmations = 0;
    QObject::connect(ui::Context::instance(), &ui::Context::terminalModalChanged, &lifetime, [&](bool active) {
        if (!active) return;
        ++confirmations;
        if (mode == "oobe") {
            sendTerminalKey(fd, '\n');
            // A non-interactive SIGTERM must exit OOBE without asking to shut down.
            QTimer::singleShot(0, &lifetime, [] { raise(SIGTERM); });
        } else if (mode == "oem") {
            // Interrupt the abort confirmation itself, while ncurses owns stdin.
            raise(SIGTERM);
        } else qFatal("Unexpected confirmation before install");
    });
    if (mode != "oem") WizardRouteTest::prepareAutoMountClose(window, mode == "oobe");
    if (mode == "oem") {
        QObject::connect(&shell, &WizardShell::progressChanged, &lifetime, [&] {
            auto *process = window.findChild<MProcess *>();
            QObject::connect(process, &QProcess::started, &lifetime, [&] { sendTerminalKey(fd, 3); },
                             Qt::SingleShotConnection);
            if (process->exec(QStringLiteral("/bin/sleep"), {QStringLiteral("10")}) || !process->halted())
                qFatal("Installing child survived the close request");
        });
        sendTerminalKey(fd, 14); // Swap -> Tips -> pretend install.
    } else sendTerminalKey(fd, 3);
    QTimer::singleShot(3000, &lifetime, [] { qFatal("Close request did not exit"); });
    const int result = window.run();
    if (mode != "oem") WizardRouteTest::checkAutoMountClose(window, mode == "oobe");
    if (mode == "regular") WizardRouteTest::checkInterruptedMask(window);
    if (result != (mode == "oem" ? EXIT_FAILURE : EXIT_SUCCESS)
        || confirmations != (mode == "regular" ? 0 : 1))
        qFatal("Unexpected terminal close result or confirmation count in %s", qPrintable(mode));
    if (mode == "oobe" && window.getCurrentPage() != Step::TERMS)
        qFatal("Default OOBE confirmation requested shutdown");
    if (mode == "oem" && window.getCurrentPage() != Step::SPLASH)
        qFatal("Interrupted installation bypassed the abort path");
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

    FILE *terminal = nullptr;
    SCREEN *screen = nullptr;
    int keys[2] = {-1, -1};
    if (tui) {
        terminal = std::tmpfile();
        if (pipe(keys) || dup2(keys[0], STDIN_FILENO) < 0) qFatal("Could not connect terminal input");
        close(keys[0]);
        if (!terminal || !(screen = newterm("xterm", terminal, stdin))) qFatal("Could not open test terminal");
        qtui::initColors();
        meta(stdscr, TRUE);
        ui::Context::forceTUI();
        if (mode == "regular") {
            checkTuiTreeTable();
            checkTerminalDecoding(keys[1]);
            checkTerminalNumberLayout();
            checkDisabledTerminalEdit();
            checkTerminalMessages(terminal);
        }
    }

    if (mode == "regular") {
        parser.process({"test-wizard", "--pretend", "--no-media-check", "--auto", "--test-page", "user"});
        WizardRouteTest::checkOldHomeAuto(parser);
    }
    parser.process(args);

    {
        QList<int> visited;
        MIni defaults({}, MIni::ReadOnly);
        if (!tui && mode == "regular") checkBootHost(defaults, parser);
        MInstall window(defaults, parser, temp.filePath("settings.conf"));
        if (!tui) window.show();
        app.processEvents(); // Both shells start the wizard on the event loop.
        if (tui) app.processEvents(); // Paint the initial terminal page.
        auto *stack = window.findChild<QStackedWidget *>("widgetStack");
        const auto names = Wizard::pageNames();
        if (!stack || stack->count() != names.size()) qFatal("Incomplete wizard page registration");
        WizardHost &host = window.frontend();
        auto *terminalShell = dynamic_cast<TuiShell *>(&window.frontend());
        if (bool(terminalShell) != tui) qFatal("Incorrect frontend");
        auto *mainBox = window.findChild<QWidget *>("boxMain");
        if (!mainBox || host.dialogParent() != (tui ? nullptr : mainBox)) qFatal("Incorrect dialog parent");
        {
            WizardHost::BusyScope outer(host);
            { WizardHost::BusyScope inner(host); }
            if (mainBox->isEnabled()) qFatal("Nested busy scope released the outer lock");
        }
        if (!mainBox->isEnabled()) qFatal("Busy scope did not restore the wizard");
        for (int i = 0; i < names.size(); ++i) {
            if (host.pageWidget(i) != stack->widget(i)) qFatal("Incorrect config anchor at step %d", i);
            auto name = names.at(i);
            name[0] = name[0].toUpper();
            if (stack->widget(i)->objectName() != "page" + name)
                qFatal("Expected %s at stack position %d", qPrintable(name), i);
        }

        if (!tui && mode == "regular") {
            checkPageTitles(stack);
            checkPageEditors(window, stack);
            checkCustomPageError(window);
            checkFieldConfig();
            checkValidationStages();
        }

        auto expect = [&](Step step) {
            if (stack->currentIndex() != step || window.getCurrentPage() != step)
                qFatal("Expected %s, reached %s", qPrintable(names.at(step)),
                       qPrintable(stack->currentWidget()->objectName()));
        };
        auto next = [&] {
            if (tui) {
                if (!window.canGoNext()) qFatal("Next disabled on %s", qPrintable(stack->currentWidget()->objectName()));
                terminalShell->advance();
                app.processEvents();
            } else {
                window.findChild<QPushButton *>("pushNext")->click();
            }
        };
        auto back = [&] {
            if (tui) {
                terminalShell->handleInput(TuiShell::AltLeft);
                app.processEvents();
            } else window.findChild<QPushButton *>("pushBack")->click();
        };

        const Step start = mode == "oobe" ? Step::TERMS : Step::SWAP;
        expect(start);
        if (mode == "regular") checkCountdownCancel(window, tui);
        if (tui && mode == "regular") {
            checkTerminalPartitionManager(window);
            checkTranslatedTerminal(window, *terminalShell);
            checkTerminalConfirmations(window.frontend());
            checkReplacePassphrase(window, keys[1]);
            checkPendingSwapSize(window);
            WizardRouteTest::checkSpaceConfirms(window, *terminalShell);
        }
        QObject::connect(stack, &QStackedWidget::currentChanged, &window, [&](int page) { visited << page; });
        if (tui && mode == "oem") checkTerminalProgress(window, *terminalShell, keys[1]);
        else next();
        if (mode == "oem") {
            if (visited.isEmpty() || visited.first() != Step::TIPS)
                qFatal("OEM installation must advance directly from Swap to Tips");
        } else {
            expect(Step::NETWORK);
            back();
            expect(start);
            next();
            expect(Step::NETWORK);
            if (tui && mode == "regular") {
                terminalShell->handleInput('!');
                next();
                expect(Step::NETWORK);
                terminalShell->handleInput(KEY_BACKSPACE);
            }
            next();
            expect(Step::LOCALIZATION);
            auto services = [&] {
                if (tui) terminalShell->handleInput(KEY_F(2));
                else window.findChild<QPushButton *>("pushServices")->click();
                expect(Step::SERVICES);
            };
            services();
            next();
            expect(Step::LOCALIZATION);
            services();
            back();
            expect(Step::LOCALIZATION);
            if (tui && mode == "regular") {
                next();
                expect(Step::USER);
                terminalShell->handleInput('!');
                next();
                expect(Step::USER);
                back();
                expect(Step::LOCALIZATION);
            }
            back();
            expect(Step::NETWORK);
            if (!tui && mode == "regular") checkQtLiveNext(window);
        }
        if (tui && mode == "regular") checkTerminalNavigation(window, *terminalShell, keys[1]);
        WizardRouteTest::run(window, mode, tui);
    }
    if (screen) {
        MIni defaults({}, MIni::ReadOnly);
        if (mode == "regular") checkTerminalStartup(defaults, parser, keys[1]);
        checkTerminalClose(defaults, parser, temp.filePath("settings.conf"), mode, keys[1]);
        endwin();
        delscreen(screen);
        std::fclose(terminal);
        close(keys[1]);
    }
}
