/***************************************************************************
 * Automatic partition layout builder for the installer.
 *
 *   Copyright (C) 2023 by AK-47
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
 *
 * This file is part of the gazelle-installer.
 ***************************************************************************/

#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QScopedValueRollback>
#include <algorithm>
#include <tuple>
#include "autopart.h"
#include "core.h"
#include "mprocess.h"
#include "ui/msettings.h"
#include "swapman.h"
#include "ui/qmessagebox.h"
#include "ui/qtform.h"
#include "wizardsteps.h"

using namespace Qt::Literals::StringLiterals;
using ui::FormField;

AutoPart::AutoPart(MProcess &mproc, Core &mcore, PartMan *pman,
    WizardHost &host, MIni &appConf, QObject *parent) noexcept
    : QObject(parent), proc(mproc), core(mcore), host(host), partman(pman),
      mode(FormField::radio(u"Target"_s, {}, {
          {u"Drives"_s, QCoreApplication::translate("MeInstall", "Regular install using the entire disk")},
          {u"Partitions"_s, QCoreApplication::translate("MeInstall", "Customize the disk layout")},
          {u"Replace"_s, QCoreApplication::translate("MeInstall", "Replace existing installation") + " ("_L1
              + QCoreApplication::translate("MInstall", "Experimental", "As In feature is not polished and may not work properly") + ')'}})),
      dual(FormField::checkBox({}, QCoreApplication::translate("MeInstall", "Dual drive"), false)),
      system(FormField::dropdown(u"System"_s, QCoreApplication::translate("MeInstall", "System drive:"))),
      home(FormField::dropdown(u"Home"_s, QCoreApplication::translate("MeInstall", "Home drive:"))),
      encrypt(FormField::checkBox(u"Encrypt"_s, QCoreApplication::translate("MeInstall", "Encrypt"), false)),
      rootPercent(FormField::number(u"RootPortion"_s, tr("Root"), 100, 0, 100, u"%"_s)),
      homePercent(FormField::number({}, tr("Home"), 0, 0, 100, u"%"_s)),
      page{QCoreApplication::translate("MeInstall", "Select type of installation"),
          {&mode, &dual, &system, &home, &rootPercent, &homePercent, &encrypt}}
{
    rootPercent.slider = true;
    home.requiredMessage = system.requiredMessage = tr("Cannot find selected drive.");
    connect(&rootPercent, &ui::FormField::valueChanged, this, [this] { setPercent(rootPercent.value().toInt()); });
    connect(&homePercent, &ui::FormField::valueChanged, this, [this] { setPercent(100 - homePercent.value().toInt()); });
    connect(&mode, &ui::FormField::valueChanged, this, &AutoPart::updateEnabled);
    connect(&dual, &ui::FormField::valueChanged, this, &AutoPart::scan);
    connect(&system, &ui::FormField::valueChanged, this, &AutoPart::updateDrive);
    connect(&encrypt, &ui::FormField::valueChanged, this, &AutoPart::updateDrive);
    page.help = "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Installation Options") + "</b><br/>"_L1
            + QCoreApplication::translate("MInstall", "If you are running Mac OS or Windows OS (from Vista onwards), you may have to use that system's software to set up partitions and boot manager before installing.") + "</p>"_L1
            "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Dual drive") + "</b><br/>"_L1
            + QCoreApplication::translate("MInstall", "If your system has multiple storage drives, this option allows you to have the system files on one drive (the System drive),"
                " while keeping the data of all users on a separate drive (the Home drive).") + "</p>"_L1
            "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Using the root-home space slider") + "</b><br/>"_L1
            + QCoreApplication::translate("MInstall", "The drive can be divided into separate system (root) and user data (home) partitions using the slider.") + "</p>"_L1
            "<p>"_L1 + QCoreApplication::translate("MInstall", "The <b>root</b> partition will contain the operating system and applications.") + "<br/>"_L1
            + QCoreApplication::translate("MInstall", "The <b>home</b> partition will contain the data of all users, such as their settings, files, documents, pictures, music, videos, etc.") + "</p>"_L1
            "<p>"_L1 + QCoreApplication::translate("MInstall", "Move the slider to the right to increase the space for <b>root</b>. Move it to the left to increase the space for <b>home</b>.") + "<br/>"_L1
            + QCoreApplication::translate("MInstall", "Move the slider all the way to the right if you want both root and home on the same partition.") + "</p>"_L1
            "<p>"_L1 + QCoreApplication::translate("MInstall", "Keeping the home directory in a separate partition improves the reliability of operating system upgrades. It also makes backing up and recovery easier."
                " This can also improve overall performance by constraining the system files to a defined portion of the drive.") + "</p>"_L1
            "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Encryption") + "</b><br/>"_L1
            + QCoreApplication::translate("MInstall", "Encryption is possible via LUKS. A password is required.") + "</p>"_L1
            "<p>"_L1 + QCoreApplication::translate("MInstall", "A separate unencrypted boot partition is required.") + "</p>"_L1
            "<p>"_L1 + QCoreApplication::translate("MInstall", "When encryption is used with autoinstall, the separate boot partition will be automatically created.") + "</p>"_L1
            "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Using a custom disk layout") + "</b><br/>"_L1
            + QCoreApplication::translate("MInstall", "If you need more control over where %1 is installed to, select \"<b>%2</b>\" and click <b>Next</b>."
                " On the next page, you will then be able to select and configure the storage devices and"
                " partitions you need.").arg(appConf.getString(u"Name"_s), mode.choices[1].label) + "</p>"_L1
            "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Replace existing installation") + "</b><br/>"_L1 + QCoreApplication::translate("MInstall", "Replace existing installation option will attempt to replace an existing installation with the same "
                "disk configuration as the existing installation.  Home directories are preserved.");
    appConf.setSection(u"Storage"_s);
    installFromRootDevice = appConf.getBoolean(u"InstallFromRootDevice"_s);
    appConf.setSection(u"Swap"_s);
    checkSwapFileBox = appConf.getBoolean(u"CheckSwapFileBox"_s, true);
    appConf.setSection();
}

void AutoPart::manageConfig(MSettings &config) noexcept
{
    config.setSection(u"Storage"_s, host.pageWidget(Wizard::INSTALLATION));
    if (config.isSave() && replacing()) return;
    mode.manageConfig(config);
    if (config.isSave() && !entireDrive()) return;
    const auto storedHome = config.getString(home.configKey);
    if (!config.isSave()) dual.setValue(!storedHome.isEmpty() && storedHome != config.getString(system.configKey));
    system.manageConfig(config);
    encrypt.manageConfig(config);
    if (dual.value().toBool()) {
        home.manageConfig(config);
    } else {
        if (config.isSave()) config.setString(home.configKey, system.value().toString());
        rootPercent.manageConfig(config);
    }
}

void AutoPart::selectDefaultMode(bool replacementAvailable)
{
    mode.choices[0].enabled = !system.choices.isEmpty();
    mode.choices[2].enabled = replacementAvailable;
    emit mode.optionsChanged();
    bool existing = false;
    for (PartMan::Iterator it(*partman); *it; it.next()) {
        if ((*it)->isVolume()) { existing = true; break; }
    }
    mode.setValue(existing || system.choices.isEmpty() ? u"Partitions"_s : u"Drives"_s);
    updateEnabled();
}

void AutoPart::scan() noexcept
{
    if (scanning) return;
    QScopedValueRollback guard(scanning, true);
    QList<ui::FormChoice> systems, homes;
    QString bestHome;
    long long largestHome = 0;
    const bool dualDrive = dual.value().toBool();
    for (PartMan::Iterator it(*partman); PartMan::Device *device = *it; it.next()) {
        if (device->type == PartMan::Device::DRIVE && (!device->flags.bootRoot || installFromRootDevice)) {
            QStringList excludes;
            const long long sizeHead = layoutHead(device, false, false, &excludes);
            if (dualDrive) {
                excludes.append(u"/home"_s); // Home on a separate drive.
            }
            const long long minSize = partman->volSpecTotal(u"/"_s, excludes).minimum;

            const ui::FormChoice choice{device->name, device->friendlyName(), {}, device->selectionIcon(false)};
            if (device->size - sizeHead >= minSize) systems.append(choice);
            if (device->size >= minHome) homes.append(choice);
        }
    }
    QString selected = system.value().toString();
    if (std::none_of(systems.begin(), systems.end(), [&selected](const auto &c) { return c.value == selected; }))
        selected = systems.isEmpty() ? QString() : systems.first().value;
    system.setOptions(std::move(systems), selected);
    for (const auto &choice : homes) {
        auto *device = partman->findByPath("/dev/"_L1 + choice.value);
        if (device && device->name != selected && device->size > largestHome) {
            largestHome = device->size;
            bestHome = device->name;
        }
    }
    if (bestHome.isEmpty() && !homes.isEmpty()) bestHome = homes.first().value;
    home.setOptions(std::move(homes), bestHome);
    canDual = !system.choices.isEmpty() && !home.choices.isEmpty()
        && (system.choices.size() > 1 || home.choices.size() > 1);
    if (!canDual) dual.setValue(!system.choices.isEmpty() && !home.choices.isEmpty() && bestHome != selected);
    updateDrive();
}

bool AutoPart::encryptionFits(PartMan::Device *drive)
{
    QStringList separateVolumes;
    const auto reserved = layoutHead(drive, true, false, &separateVolumes);
    separateVolumes.append(u"/home"_s);
    return drive->size - reserved >= partman->volSpecTotal(u"/"_s, separateVolumes).minimum;
}

void AutoPart::updateDrive()
{
    auto *drive = selectedDrive(system);
    canEncrypt = drive && encryptionFits(drive);
    if (!canEncrypt) encrypt.setValue(false);
    if (drive) setParams(drive, true, encrypted(), true);
    updateEnabled();
}

void AutoPart::updateEnabled()
{
    const bool active = entireDrive();
    dual.setEnabled(active && canDual);
    system.setEnabled(active);
    home.setEnabled(active && dual.value().toBool());
    rootPercent.setEnabled(active && !dual.value().toBool());
    homePercent.setEnabled(rootPercent.enabled);
    encrypt.setEnabled(active && canEncrypt);
}

bool AutoPart::validate(bool automatic, const QString &project) const noexcept
{
    PartMan::Device *drvsystem = selectedDrive(system);
    PartMan::Device *drvhome = dual.value().toBool() ? selectedDrive(home) : drvsystem;
    if (!drvsystem || !drvhome) return false;
    if (!automatic && !core.detectEFI() && drvsystem->size >= 2*TB) {
        const auto answer = ui::QMessageBox::warning(host.dialogParent(), tr("Warning"),
            tr("The selected drive has a capacity of at least 2TB and must be"
                " formatted using GPT. On some systems, a GPT-formatted disk will not boot.")
            + '\n' + tr("Are you sure you want to continue?"),
            ui::QMessageBox::Yes | ui::QMessageBox::No, ui::QMessageBox::No);
        if (answer != ui::QMessageBox::Yes) return false;
    }
    if (dual.value().toBool()) {
        if (drvhome == drvsystem) {
            ui::QMessageBox::critical(host.dialogParent(), QString(),
                tr("The system and home drives cannot be the same for this type of installation."));
            return false;
        }
        partman->plan.clear();
        auto *root = new QStandardItem(tr("Format and use drives entirely for %1").arg(project));
        partman->plan.appendRow(root);
        root->appendRow(new QStandardItem(tr("System drive: %1").arg(drvsystem->friendlyName())));
        root->appendRow(new QStandardItem(tr("Home drive: %1").arg(drvhome->friendlyName())));
    } else {
        partman->plan.clear();
        partman->plan.appendRow(new QStandardItem(tr("Format and use the entire drive for %1: %2").arg(project, drvsystem->friendlyName())));
    }
    return true;
}

void AutoPart::setParams(PartMan::Device *drive, bool swapfile, bool encrypt, bool snapshot) noexcept
{
    assert(drive != nullptr);
    QStringList volumes;
    const long long freeSpace = drive->size - layoutHead(drive, encrypt, false, &volumes);
    volumes.append(u"/home"_s);
    const PartMan::VolumeSpec &vspecRoot = partman->volSpecTotal(u"/"_s, volumes);
    if (freeSpace <= 0 || freeSpace < vspecRoot.minimum) return;
    available = freeSpace;
    minRoot = vspecRoot.minimum;
    hiberRoot = recRoot = vspecRoot.preferred;
    addSnapshot = 2 * vspecRoot.image;

    const PartMan::VolumeSpec &vspecHome = partman->volSpecTotal(u"/home"_s, volumes);
    minHome = vspecHome.minimum;
    recHome = vspecHome.preferred;
    if (swapfile) {
        recRoot += SwapMan::recommended(false);
        hiberRoot += SwapMan::recommended(true);
    }
    if (snapshot) recHome += addSnapshot; // squashfs + ISO

    const int rootMinPercent = percent(minRoot, available, true);
    rootPercent.setRange(qBound(0, rootMinPercent, 100), 100);
    homePercent.setRange(0, 100 - rootPercent.minimum);
    const QString tip = tr("Recommended: %1\nMinimum: %2");
    rootPercent.setDescription(tip.arg(sizeString(recRoot), sizeString(minRoot))
        + "\n\n"_L1 + tr("Minimum for hibernation support: %1").arg(sizeString(hiberRoot)));
    homePercent.setDescription(tip.arg(sizeString(recHome), sizeString(minHome)));
    int value = rootPercent.value().toInt();
    const int recommendedRoot = qBound(0, percent(recRoot, available, true), 100);
    const int recommendedHome = qBound(0, percent(available - recHome, available, true), 100);
    if (value < recommendedRoot) value = recommendedRoot;
    else if (value < 100 && value > recommendedHome) value = recommendedHome;
    setPercent(value);
}
void AutoPart::setPartSize(Part part, long long nbytes) noexcept
{
    if (part == Root) {
        sizeRoot = (nbytes >= minRoot) ? nbytes : minRoot;
        if (sizeRoot > (available - minHome)) sizeRoot = available;
    } else {
        sizeRoot = available - ((nbytes >= minHome) ? nbytes : minHome);
        if (sizeRoot < minRoot) sizeRoot = available;
    }
    setPercent(percent(sizeRoot, available, part==Root));
}
long long AutoPart::partSize(Part part) const noexcept
{
    return part==Root ? sizeRoot : (available - sizeRoot);
}

PartMan::Device *AutoPart::selectedDrive(const ui::FormField &field) const noexcept
{
    return partman->findByPath("/dev/"_L1 + field.value().toString());
}

// Layout Builder
void AutoPart::builderGUI(PartMan::Device *drive) noexcept
{
    assert(drive != nullptr);

    long long swapRec = SwapMan::recommended(false);
    long long swapHiber = SwapMan::recommended(true);
    struct PercentFieldState {
        FormField &field;
        int minimum = field.minimum, maximum = field.maximum, value = field.value().toInt();
        QString label = field.label, description = field.description;
        bool enabled = field.enabled, configError = field.hasConfigError();

        void restore() const
        {
            field.setRange(minimum, maximum);
            field.setValue(value);
            field.setLabel(label);
            field.setDescription(description);
            field.setEnabled(enabled);
        }
    };
    const PercentFieldState oldRoot{rootPercent}, oldHome{homePercent};
    const auto oldSizes = std::make_tuple(available, minRoot, recRoot, hiberRoot, addSnapshot,
        minHome, recHome, sizeRoot, previousPercent);
    rootPercent.setEnabled(true);
    homePercent.setEnabled(true);
    QDialog dialog(host.dialogParent());
    QFormLayout layout(&dialog);
    dialog.setWindowTitle(tr("Layout Builder"));

    const QLocale &syslocale = QLocale::system();
    QLabel *labelBase = new QLabel(syslocale.formattedDataSize(
        minRoot, 1, QLocale::DataSizeTraditionalFormat), &dialog);
    QCheckBox *checkEncrypt = new QCheckBox(encrypt.label, &dialog);
    QCheckBox *checkSwapFile = new QCheckBox('+' + syslocale.formattedDataSize(
        swapRec, 1, QLocale::DataSizeTraditionalFormat), &dialog);
    QCheckBox *checkHibernation = new QCheckBox('+' + syslocale.formattedDataSize(
        swapHiber-swapRec, 1, QLocale::DataSizeTraditionalFormat), &dialog);
    checkSnapshot = new QCheckBox('+' + syslocale.formattedDataSize(
        2*minRoot, 1, QLocale::DataSizeTraditionalFormat), &dialog);
    const ui::FormPage sizes{tr("Partition sizes"), {&rootPercent, &homePercent}};
    layout.addRow(new ui::QtForm(sizes, &dialog));
    layout.addRow(checkEncrypt);
    layout.addRow(tr("Base install size:"), labelBase);
    layout.addRow(tr("Allow for a swap file of optimal size"), checkSwapFile);
    layout.addRow(tr("Allow for hibernation support"), checkHibernation);
    layout.addRow(tr("Allow for one standard snapshot"), checkSnapshot);

    // Is encryption possible?
    checkEncrypt->setEnabled(encryptionFits(drive));

    auto updateUI = [&](QCheckBox *check) {
        // The builder can edit an undersized drive in brave mode.
        available = drive->size - layoutHead(drive, checkEncrypt->isChecked(), false);
        // Is hibernation possible?
        bool canHibernate = checkSwapFile->isChecked() && (available >= (minRoot + swapHiber));
        checkHibernation->setEnabled(canHibernate);
        if (!canHibernate) checkHibernation->setChecked(false);

        if (available <= 0) {
            assert(check != nullptr);
            check->setChecked(false);
        }
        setParams(drive, checkSwapFile->isChecked(), checkEncrypt->isChecked(), checkSnapshot->isChecked());

        if (checkHibernation->isChecked() && sizeRoot < hiberRoot) {
            setPartSize(Root, hiberRoot); // Snap slider to hibernation-supported root.
        }
    };
    connect(checkSwapFile, &QCheckBox::toggled, &dialog, [&](){ updateUI(checkSwapFile); });
    connect(checkEncrypt, &QCheckBox::toggled, &dialog, [&](){ updateUI(checkEncrypt); });
    connect(checkHibernation, &QCheckBox::toggled, &dialog, [&](){ updateUI(checkHibernation); });
    connect(checkSnapshot, &QCheckBox::toggled, &dialog, [&](){ updateUI(checkSnapshot); });
    checkSwapFile->setChecked(checkSwapFileBox);
    updateUI(checkSwapFile); // Ensure the UI is initialized even if setChecked above was a no-op.

    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel,
        Qt::Horizontal, &dialog);
    layout.addRow(&buttons);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    if (dialog.exec() == QDialog::Accepted) {
        drive->clear();
        long long remain = drive->size;
        const bool crypto = checkEncrypt->isChecked();

        remain -= layoutHead(drive, crypto, true);
        drive->addPart(sizeRoot, u"/"_s, crypto);
        remain -= sizeRoot;
        if (remain > 0) {
            drive->addPart(remain, u"/home"_s, crypto);
        }
        drive->labelParts();
        drive->driveAutoSetActive();

        emit swapRequested(checkSwapFile->isChecked(), checkHibernation->isChecked());
    }
    checkSnapshot = nullptr;
    std::tie(available, minRoot, recRoot, hiberRoot, addSnapshot,
        minHome, recHome, sizeRoot, previousPercent) = oldSizes;
    {
        // Notify the views without recalculating the split from a half-restored pair.
        QScopedValueRollback guard(restoringPercentFields, true);
        oldRoot.restore();
        oldHome.restore();
    }
    if (selectedDrive(system)) {
        updateDrive();
        setPercent(oldRoot.value);
    }
    rootPercent.setConfigError(oldRoot.configError);
    homePercent.setConfigError(oldHome.configError);
}

bool AutoPart::buildLayout() noexcept
{
    partman->scan();
    const bool crypto = encrypted();
    PartMan::Device *drvroot = selectedDrive(system);
    PartMan::Device *drvhome = dual.value().toBool() ? selectedDrive(home) : drvroot;
    if (!drvroot || !drvhome || (dual.value().toBool() && drvroot == drvhome)) return false;

    drvroot->clear();

    long long rootSize = drvroot->size - layoutHead(drvroot, crypto, true);
    long long homeSize = drvhome->size - PARTMAN_SAFETY;
    if (dual.value().toBool()) {
        drvhome->clear();
    } else {
        drvhome = drvroot;
        rootSize = partSize(Root);
        homeSize = partSize(Home);
    }

    drvroot->addPart(rootSize, u"/"_s, crypto);
    if (homeSize > 0) {
        drvhome->addPart(homeSize, u"/home"_s, crypto);
    }

    drvroot->labelParts();
    drvroot->driveAutoSetActive();
    if (drvhome != drvroot) {
        drvhome->labelParts();
        drvhome->driveAutoSetActive();
    }
    return true;
}

long long AutoPart::layoutHead(PartMan::Device *drive, bool crypto,
    bool addToTree, QStringList *volList) noexcept
{
    long long total = PARTMAN_SAFETY;

    if (core.detectEFI()) {
        const long long size = partman->volSpecs[u"ESP"_s].preferred;
        if (addToTree) drive->addPart(size, u"ESP"_s, crypto);
        if (volList) volList->append(u"/boot/efi"_s);
        total += size;
    } else if (drive->format == "GPT"_L1) {
        if (addToTree) drive->addPart(1*MB, u"BIOS-GRUB"_s, crypto);
        if (volList) volList->append(u"BIOS-GRUB"_s);
        total += 1*MB;
    }

    if (crypto) {
        const long long size = partman->volSpecs[u"/boot"_s].preferred;
        if (addToTree) drive->addPart(size, u"/boot"_s, crypto);
        if (volList) volList->append(u"/boot"_s);
        total += size;
    }

    return total;
}

// Helpers

QString AutoPart::sizeString(long long size) noexcept
{
    QString strout(QLocale::system().formattedDataSize(size, 1, QLocale::DataSizeTraditionalFormat));
    if (strout.length() > 6) { // "10.0 GB" or greater -> "10 GB"
        return QLocale::system().formattedDataSize(size, 0, QLocale::DataSizeTraditionalFormat);
    }
    return strout;
}

void AutoPart::setPercent(int value)
{
    if (restoringPercentFields) return;
    value = qBound(rootPercent.minimum, value, 100);
    const int maxSplit = 100 - qBound(0, percent(minHome, available, true), 100);
    if (value > maxSplit && value < 100) {
        value = previousPercent > value && maxSplit >= rootPercent.minimum ? maxSplit : 100;
    }
    previousPercent = value;
    sizeRoot = portion(available, value, MB);
    const long long newHome = available - sizeRoot;
    QString rootLabel = tr("Root") + " ("_L1 + sizeString(sizeRoot) + ')';
    if (sizeRoot < recRoot || (!newHome && sizeRoot < recRoot + recHome)) rootLabel += " — "_L1 + tr("Below recommended size");
    else if (sizeRoot < hiberRoot) rootLabel += " — "_L1 + tr("Below hibernation size");
    rootPercent.setLabel(rootLabel);
    QString homeLabel = tr("Home") + " ("_L1 + sizeString(newHome) + ')';
    if (newHome && newHome < recHome) homeLabel += " — "_L1 + tr("Below recommended size");
    homePercent.setLabel(homeLabel);
    rootPercent.setValue(value);
    homePercent.setValue(100 - value);

    // Unselect features that won't fit with the current configuration.
    const QStringList vols(sizeRoot < available ? "/home" : "/");
    const long long rmin = partman->volSpecTotal(u"/"_s, vols).minimum;
    if (checkSnapshot && checkSnapshot->isChecked()) {
        bool ok = false;
        if (!newHome) ok = (sizeRoot >= (rmin + addSnapshot));
        else ok = (newHome >= (minHome + addSnapshot));
        if (!ok) {
            checkSnapshot->setChecked(false);
            QApplication::beep();
        }
    }
}
