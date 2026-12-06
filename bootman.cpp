/***************************************************************************
 * Boot manager (GRUB) setup for the installer.
 *
 *   Copyright (C) 2022-2023 by AK-47, along with transplanted code:
 *    - Copyright (C) 2003-2010 by Warren Woodford
 *    - Heavily edited, with permision, by anticapitalista for antiX 2011-2014.
 *    - Heavily revised by dolphin oracle, adrian, and anticaptialista 2018.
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

#include <sys/stat.h>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include "mprocess.h"
#include "core.h"
#include "msettings.h"
#include "partman.h"
#include "bootman.h"
#include "wizardsteps.h"

using namespace Qt::Literals::StringLiterals;
using ui::FormField;

BootMan::BootMan(MProcess &mproc, Core &mcore, PartMan &pman, Ui::MeInstall &ui,
    MIni &appConf, const QCommandLineParser &appArgs, QObject *parent) noexcept
    : QObject(parent), proc(mproc), core(mcore), gui(ui),
      installGrub(FormField::checkBox(u"Install"_s, QCoreApplication::translate("MeInstall", "Install GRUB for Linux and Windows"), true)),
      target(FormField::radio(u"TargetType"_s, QCoreApplication::translate("MeInstall", "Location to install on:"),
          {{u"MBR"_s, QCoreApplication::translate("MeInstall", "MBR"), QCoreApplication::translate("MeInstall", "Master Boot Record")},
           {u"PBR"_s, QCoreApplication::translate("MeInstall", "PBR"), QCoreApplication::translate("MeInstall", "Partition Boot Record")},
           {u"ESP"_s, QCoreApplication::translate("MeInstall", "ESP"), QCoreApplication::translate("MeInstall", "EFI System Partition"), {}, false}})),
      location(FormField::dropdown(u"Location"_s, tr("System boot disk:"))),
      hostSpecific(FormField::checkBox(u"HostSpecific"_s, QCoreApplication::translate("MeInstall", "Generate host-specific initramfs image"), false)),
      page{QCoreApplication::translate("MInstall", "Boot Loader"), {&installGrub, &target, &location, &hostSpecific}},
      partman(pman)
{
    appConf.setSection(u"Storage"_s);
    installFromRootDevice = appConf.getBoolean(u"InstallFromRootDevice"_s);
    appConf.setSection(u"OOBE"_s);
    removeNoSplash = appConf.getBoolean(u"RemoveNosplash"_s);
    appConf.setSection();
    loaderID = appConf.getString(u"ShortName"_s);
    loaderLabel = appConf.getString(u"Name"_s);
    brave = appArgs.isSet(u"brave"_s);
    page.help = "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Install GRUB for Linux and Windows") + "</b><br/>"_L1
            + QCoreApplication::translate("MInstall", "%1 uses the GRUB bootloader to boot %1 and Microsoft Windows.").arg(loaderLabel) + "</p>"_L1
            "<p>"_L1 + QCoreApplication::translate("MInstall", "By default GRUB is installed in the Master Boot Record (MBR) or ESP (EFI System Partition for 64-bit UEFI boot systems) of your boot drive and replaces the boot loader you were using before. This is normal.") + "</p>"_L1
            "<p>"_L1 + QCoreApplication::translate("MInstall", "If you choose to install GRUB to Partition Boot Record (PBR) instead, then GRUB will be installed at the beginning of the specified partition. This option is for experts only.") + "</p>"_L1
            "<p>"_L1 + QCoreApplication::translate("MInstall", "If you uncheck the Install GRUB box, GRUB will not be installed at this time. This option is for experts only.") + "</p>"_L1
        "<p>"_L1 + QCoreApplication::translate("MInstall", "Generate host-specific initramfs will try to create an initramfs tailored for the particular device rather than a generic all-purpose initramfs. This option is for experts only.") + "</p>"_L1;
    location.requiredMessage = tr("Select a boot device.");
    connect(&target, &ui::FormField::valueChanged, this, &BootMan::updateTarget);
    connect(&installGrub, &ui::FormField::valueChanged, this, [this] {
        target.setEnabled(installGrub.value().toBool());
        location.setEnabled(target.enabled && target.value() != "ESP"_L1);
        hostSpecific.setEnabled(target.enabled);
    });
}

void BootMan::manageConfig(MSettings &config) noexcept
{
    config.setSection(u"GRUB"_s, gui.widgetStack->widget(Wizard::BOOT));
    installGrub.manageConfig(config);
    target.manageConfig(config);
    if (target.value() != "ESP"_L1) location.manageConfig(config);
    hostSpecific.manageConfig(config);
}

void BootMan::selectBootMain() noexcept
{
    const PartMan::Device *device = partman.findByMount(u"/boot"_s);
    if (!device) {
        device = partman.findByMount(u"/"_s);
    }
    if (!device) return;
    if (device->origin) device = device->origin;
    while (device && device->type != PartMan::Device::PARTITION) {
        device = device->parent();
    }
    if (target.value() != "PBR"_L1 && device) device = device->parent();
    if (!device) return;

    int ixsel = location.choiceIndex(device->name); // Boot drive or partition
    for(int ixi = 0; ixsel < 0 && ixi < location.choices.size(); ++ixi) {
        const PartMan::NameParts &s = PartMan::splitName(location.choices.at(ixi).value);
        if (s.drive == device->name) ixsel = ixi; // Partition on boot drive
    }
    if (ixsel >= 0) location.setValue(location.choices.at(ixsel).value);
}

// build ESP list available to install GRUB
void BootMan::buildBootLists() noexcept
{
    const bool efi = core.detectEFI() && partman.findByMount(u"/boot/efi"_s);
    for (auto &choice : target.choices) {
        choice.enabled = choice.value == "ESP"_L1 ? efi : !bootLocations(choice.value).isEmpty();
    }
    emit target.optionsChanged();
    const QString selected = efi ? u"ESP"_s : target.choices[0].enabled ? u"MBR"_s
        : target.choices[1].enabled ? u"PBR"_s : QString();
    if (target.value() == selected) updateTarget();
    else target.setValue(selected);
}

// build a grub configuration and install grub
void BootMan::install(const QStringList &cmdextra, bool replacementMode)
{
    proc.log(__PRETTY_FUNCTION__, MProcess::LOG_MARKER);
    MProcess::Section sect(proc, QT_TR_NOOP("GRUB installation failed. You can reboot to"
        " the live medium and use the GRUB Rescue menu to repair the installation."));
    proc.advance(4, 4);
    const QString targetRoot(u"/mnt/antiX"_s);
    const QString archMkcfname = targetRoot + "/etc/mkinitcpio.conf"_L1;

    struct LuksEntry {
        QString uuid;
        QString map;
    };
    QList<LuksEntry> luksEntries;
    for (PartMan::Iterator it(partman); PartMan::Device *device = *it; it.next()) {
        if (device->type != PartMan::Device::PARTITION) continue;
        const bool required = device->addToCrypttab || device->encrypt || !device->map.isEmpty();
        if (!required) continue;
        QString mapName = device->map;
        if (mapName.isEmpty()) {
            const QString mappedPath = device->mappedDevice();
            if (mappedPath.startsWith(u"/dev/mapper/"_s)) {
                mapName = mappedPath.mid(12);
            }
        }
        QString luksUuid = device->uuid;
        if (luksUuid.isEmpty() && mapName.startsWith(u"luks-"_s, Qt::CaseInsensitive)) {
            luksUuid = mapName.mid(5);
        }
        if (luksUuid.isEmpty()) continue;
        if (mapName.isEmpty()) mapName = u"luks-"_s + luksUuid;
        luksEntries.append({luksUuid, mapName});
    }
    const bool hasLuks = !luksEntries.isEmpty();
    const bool hasMkinitcpio = QFileInfo::exists(archMkcfname);
    bool useSystemdInitrd = false;
    if (hasMkinitcpio) {
        const MIni mkcfg(archMkcfname, MIni::ReadOnly);
        const QString hooks = mkcfg.getString(u"HOOKS"_s);
        useSystemdInitrd = hooks.contains(u"systemd"_s) || hooks.contains(u"sd-encrypt"_s);
    }

    sect.setExceptionStrict(false);
    // the old initrd is not valid for this hardware
    proc.shell(u"ls /mnt/antiX/boot | grep 'initrd.img-3.6'"_s, nullptr, true);
    const QString &val = proc.readOut();
    if (!val.isEmpty()) {
        proc.exec(u"rm"_s, {u"-f"_s, "/mnt/antiX/boot/"_L1 + val});
    }

    // EFI variables (NVRAM) need efivarfs, and efivarfs needs the firmware's
    // runtime services. Without them (e.g. efi=noruntime, used on 32-bit UEFI
    // where the 64-bit kernel may crash in firmware calls) the boot loader is
    // still installed to the ESP, including the EFI/BOOT fallback path that
    // the firmware boots by itself - only the NVRAM boot entry is skipped.
    bool efivarsAvailable = false;
    const bool espRequested = installGrub.value().toBool() && (target.value() == "ESP"_L1);
    const PartMan::Device *espdev = nullptr;
    if (espRequested) {
        espdev = partman.findByMount(u"/boot/efi"_s);
        if (!espdev) espdev = partman.findByMount(u"/boot"_s);
    }
    const bool haveEsp = espdev && espdev->flags.sysEFI;
    const bool fallbackToMbr = replacementMode && espRequested && !haveEsp;
    const bool useEsp = espRequested && haveEsp;
    if (installGrub.value().toBool() && (page.validate(ui::Stage::Live).field || (espRequested && !haveEsp && !fallbackToMbr))) throw sect.failMessage();
    if (fallbackToMbr) {
        target.setValue(u"MBR"_s);
        if (location.value().toString().isEmpty()) throw sect.failMessage();
        qDebug() << "ESP not found during replacement scan, falling back to MBR install.";
    }
    if (useEsp) {
        const QString &efivars = u"/sys/firmware/efi/efivars"_s;
        if (QFileInfo(efivars).isDir()) {
            efivarsAvailable = proc.exec(u"mountpoint"_s, {u"-q"_s, efivars});
            // Not mounted: try it, unless the firmware's runtime services are
            // switched off (efi=noruntime, noefi) - efivarfs cannot work then,
            // even though the kernel may still list it in /proc/filesystems.
            if (!efivarsAvailable && !proc.shell(u"grep -qwE 'efi=noruntime|noefi' /proc/cmdline"_s)) {
                efivarsAvailable = proc.exec(u"mount"_s, {u"-t"_s, u"efivarfs"_s, u"efivarfs"_s, efivars});
            }
            // Mounted: really usable? efibootmgr only succeeds when it can read
            // the boot variables (catches an empty or broken efivarfs).
            if (efivarsAvailable) {
                efivarsAvailable = proc.exec(u"efibootmgr"_s, {}, nullptr, true);
            }
        }
        if (!efivarsAvailable) {
            qDebug() << "EFI variables not available: installing the EFI boot loader"
                " without an NVRAM boot entry (the firmware uses the EFI/BOOT fallback path).";
        }
    }

    sect.setExceptionStrict(true);

    if (installGrub.value().toBool()) {
        proc.status(tr("Installing GRUB"));

        // install new Grub now
        const int efisize = core.detectEFI(true);
        const QString &bootdev = "/dev/"_L1 + location.value().toString();
        if (!useEsp) {
            // Skip locales to avoid grub-install failing on stray *.gmo directories in /usr/share/locale.
            proc.exec(u"grub-install"_s, {u"--target=i386-pc"_s, u"--recheck"_s,
                u"--no-floppy"_s, u"--force"_s, u"--locales="_s,
                u"--boot-directory=/mnt/antiX/boot"_s, bootdev});
            // Manually install GRUB locale files, skipping any non-file entries.
            proc.shell(u"for f in /usr/share/locale/*/LC_MESSAGES/grub.mo; do "
                u"[ -f \"$f\" ] && install -Dm644 \"$f\" "
                u"\"/mnt/antiX/boot/grub/locale/$(basename $(dirname $(dirname \"$f\"))).mo\"; "
                u"done; true"_s, nullptr, true);
        } else {
            if (efivarsAvailable) {
                //ensure efivarfs mounted as read-write
                //issue with some init systems
                proc.exec(u"mount"_s, {u"-o"_s,u"remount,rw"_s,u"-t"_s,u"efivarfs"_s,u"efivarfs"_s,u"/sys/firmware/efi/efivars"_s});
                // remove any efivars-dump-entries in NVRAM
                sect.setExceptionStrict(false);
                proc.shell(u"ls /sys/firmware/efi/efivars | grep dump"_s, nullptr, true);
                const QString &dump = proc.readOut();
                sect.setExceptionStrict(true);
                if (!dump.isEmpty()) {
                    proc.shell(u"rm /sys/firmware/efi/efivars/dump*"_s, nullptr, true);
                }
            }

            sect.setRoot("/mnt/antiX");

            // Skip locales to avoid grub-install failing on stray *.gmo directories in /usr/share/locale.
            QStringList grubinstargs({u"--no-nvram"_s, u"--force-extra-removable"_s,
                (efisize==32 ? u"--target=i386-efi"_s : u"--target=x86_64-efi"_s),
                "--bootloader-id="_L1 + loaderID, u"--recheck"_s, u"--locales="_s});
            {
                // Drop flags not supported by some grub builds (e.g. Arch) to avoid fatal errors.
                bool supportsForceExtra = true;
                if (proc.exec(u"grub-install"_s, {u"--help"_s}, nullptr, true)) {
                    const QString &helpText = proc.readOut(true);
                    supportsForceExtra = helpText.contains(u"--force-extra-removable"_s);
                }
                if (!supportsForceExtra) grubinstargs.removeAll(u"--force-extra-removable"_s);
            }
            QString efiDir;
            if (espdev) {
                efiDir = espdev->mountPoint();
            }
            if (efiDir.isEmpty()) {
                if (QDir(u"/boot/efi"_s).exists()) efiDir = u"/boot/efi"_s;
                else efiDir = u"/boot"_s;
            }
            grubinstargs << "--efi-directory="_L1 + efiDir;
            proc.exec(u"grub-install"_s, grubinstargs);
            // Manually install GRUB locale files, skipping any non-file entries.
            proc.shell(u"for f in /usr/share/locale/*/LC_MESSAGES/grub.mo; do "
                u"[ -f \"$f\" ] && install -Dm644 \"$f\" "
                u"\"/boot/grub/locale/$(basename $(dirname $(dirname \"$f\"))).mo\"; "
                u"done; true"_s, nullptr, true);

            // Copy fallback files (not copied above because of --no-nvram switch).
            if (espdev != nullptr) {
                QString espdst = espdev->mountPoint() + "/EFI/"_L1;
                QString espsrc = espdst + loaderID;
                QString fbx64efi = espsrc + "/fbx64.efi";
                QString debianGrub = espsrc + "/grub.cfg";
                //file check is on /mnt/antiX as this command does not act in the chroot
                if (QFile("/mnt/antiX" + fbx64efi).exists()) {
                    proc.exec(u"cp"_s, {u"-p"_s, fbx64efi, espdst + "BOOT/"_L1});
                }
                if (QFile("/mnt/antiX" + debianGrub).exists()) {
                    // The Debian path is a compatibility fallback for the loader's own grub.cfg.
                    MProcess::Section fallbackSection(proc);
                    fallbackSection.setExceptionStrict(false);
                    QString debianDir = espdst + "debian"_L1;
                    if (!QFileInfo::exists("/mnt/antiX"_L1 + debianDir)) {
                        // Reuse the stored spelling if lookup by lowercase fails on the ESP.
                        const QDir espDir("/mnt/antiX"_L1 + espdst);
                        const QStringList dirs = espDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
                        for (const QString &dir : dirs) {
                            if (dir.compare(u"debian"_s, Qt::CaseInsensitive) == 0) {
                                debianDir = espdst + dir;
                                break;
                            }
                        }
                    }
                    // Run in the target chroot so failures include mkdir's diagnostic in the log.
                    if (proc.exec(u"mkdir"_s, {u"-p"_s, debianDir})) {
                        proc.exec(u"cp"_s, {u"-p"_s, debianGrub, debianDir + '/'});
                    }
                }
            }

            // Update the boot NVRAM variables. Non-critial step so no need to fail.
            // Skipped without EFI variables (see efivarsAvailable above).
            sect.setExceptionStrict(false);
            // Remove old boot variables of the same label.
            if (efivarsAvailable) {
                proc.exec(u"efibootmgr"_s, {}, nullptr, true);
                const QStringList &existing = proc.readOutLines();
                static const QRegularExpression regex(u"^Boot([0-9A-F]{4})\\*?\\s(.*)\\t.*$"_s);
                for (const QString &entry : existing) {
                    const QRegularExpressionMatch &match = regex.match(entry);
                    if (match.hasMatch() && match.captured(2) == loaderLabel) {
                        proc.exec(u"efibootmgr"_s, {u"-qBb"_s, match.captured(1)});
                    }
                }
            }
            // Add a new NVRAM boot variable.
            if (efivarsAvailable && espdev != nullptr) {
                const PartMan::NameParts &bs = PartMan::splitName(espdev->name);
                //efi size & secureboot
                //if 32, don't bother with secure boot
                //if 64, check for secure boot shimx64.efi
                QString efitype;
                if (efisize==32){
                    efitype="/grubia32.efi";
                } else {
                    efitype="/grubx64.efi";
                    if (QFile("/usr/lib/shim/shimx64.efi").exists()){
                        efitype="/shimx64.efi";
                    }
                }

                proc.exec(u"efibootmgr"_s, {u"-qcL"_s, loaderLabel, u"-d"_s, "/dev/"_L1 + bs.drive,
                    u"-p"_s, bs.partition, u"-l"_s, "/EFI/"_L1 + loaderID + efitype});
            }
            sect.setExceptionStrict(true);
            sect.setRoot(nullptr);
        }

        // Get non-live boot codes (Arch live media lacks this helper, so skip if missing).
        QStringList finalcmdline;
        if (QFileInfo::exists(u"/live/bin/non-live-cmdline"_s)) {
            proc.shell(u"/live/bin/non-live-cmdline"_s, nullptr, true); // Get non-live boot codes
            finalcmdline = proc.readOut().split(' ');
        }

        {
            // Add the codes from /etc/default/grub to non-live boot codes.
            const MIni grubSettings(u"/etc/default/grub"_s, MIni::ReadOnly);
            const QString &grubDefault = grubSettings.getString(u"GRUB_CMDLINE_LINUX_DEFAULT"_s);
            qDebug() << "grubDefault is " << grubDefault;
            finalcmdline.append(grubDefault.split(' '));
        }

        // remove any leftover resume parameter
        static const QRegularExpression re(u"^(resume=|resume_offset=)"_s, QRegularExpression::CaseInsensitiveOption);
        const auto toRemove = finalcmdline.filter(re);
        for(const auto &item : toRemove) {
            finalcmdline.removeAll(item);
        }

        finalcmdline.append(cmdextra);
        qDebug() << "intermediate" << finalcmdline;

        if (hasLuks && hasMkinitcpio) {
            const QString mapperPrefix = u"/dev/mapper/"_s;
            if (useSystemdInitrd) {
                for (const auto &entry : std::as_const(luksEntries)) {
                    finalcmdline.append("rd.luks.name="_L1 + entry.uuid + "="_L1 + entry.map);
                }
            } else {
                QString rootMapName;
                const PartMan::Device *rootDev = partman.findByMount(u"/"_s);
                if (rootDev) {
                    const QString mappedPath = rootDev->mappedDevice();
                    if (mappedPath.startsWith(mapperPrefix)) {
                        rootMapName = mappedPath.mid(mapperPrefix.size());
                    }
                }
                const LuksEntry *rootEntry = nullptr;
                if (!rootMapName.isEmpty()) {
                    for (const auto &entry : std::as_const(luksEntries)) {
                        if (entry.map == rootMapName) {
                            rootEntry = &entry;
                            break;
                        }
                    }
                }
                if (!rootEntry && !luksEntries.isEmpty()) rootEntry = &luksEntries.front();
                if (rootEntry) {
                    finalcmdline.append("cryptdevice=UUID="_L1 + rootEntry->uuid + ":"_L1 + rootEntry->map);
                }
            }
        }

        {
            // Add built-in config_cmdline.
            proc.exec(u"uname"_s, {u"-r"_s});
            const MIni bootconf("/boot/config-"_L1 + proc.readOut(true), MIni::ReadOnly);
            const QStringList confcmdline = bootconf.getString(u"CONFIG_CMDLINE"_s).split(' ');
            for (const QString &confparameter : confcmdline) {
                finalcmdline.removeAll(confparameter);
            }
        }

        //remove any duplicate codes in list (typically splash)
        finalcmdline.removeDuplicates();

        //remove vga=ask
        finalcmdline.removeAll(u"vga=ask"_s);

        //remove toram=min and toram=store - is not yet in non-live-cmdline
        finalcmdline.removeAll(u"toram=min"_s);
        finalcmdline.removeAll(u"toram=store"_s);

        //remove boot_image code
        finalcmdline.removeAll(u"BOOT_IMAGE=/antiX/vmlinuz"_s);

        //remove nosplash boot code if configured in installer.conf
        if (removeNoSplash) {
            finalcmdline.removeAll(u"nosplash"_s);
        }

        //remove in null or empty strings that might have crept in
        finalcmdline.removeAll({});
        qDebug() << "Add cmdline options to Grub" << finalcmdline;

        //convert qstringlist back into normal qstring
        QString finalcmdlinestring = finalcmdline.join(' ');
        qDebug() << "cmdlinestring" << finalcmdlinestring;

        //get qstring boot codes read for sed command
        finalcmdlinestring.replace('\\', "\\\\"_L1);
        finalcmdlinestring.replace('|', "\\|"_L1);

        //do the replacement in /etc/default/grub
        const QString &cmd = u"sed -i -r 's|^(GRUB_CMDLINE_LINUX_DEFAULT=).*|\\1\"%1\"|' /mnt/antiX/etc/default/grub"_s;
        proc.shell(cmd.arg(finalcmdlinestring));

        //copy memtest efi files if needed
        if (efisize) {
            QString mtest = QStringLiteral("/live/to-ram/boot/uefi-mt/mtest-%1.efi").arg(efisize);
            if (!QFileInfo::exists(mtest)) {
                mtest = QStringLiteral("/live/boot-dev/boot/uefi-mt/mtest-%1.efi").arg(efisize);
                if (!QFileInfo::exists(mtest)) mtest.clear();
            }
            if (!mtest.isEmpty()) {
                core.mkpath(u"/mnt/antiX/boot/uefi-mt"_s, 0755);
                proc.exec(u"cp"_s, {mtest, u"/mnt/antiX/boot/uefi-mt"_s});
            }
        }
        proc.status();

        sect.setRoot("/mnt/antiX");
        //update grub with new config
        const bool haveUpdateGrub = QFileInfo(u"/usr/bin/update-grub"_s).isExecutable()
            || QFileInfo(u"/usr/sbin/update-grub"_s).isExecutable()
            || QFileInfo(u"/sbin/update-grub"_s).isExecutable();
        if (haveUpdateGrub) {
            proc.exec(u"update-grub"_s);
        } else {
            // Arch Linux uses grub-mkconfig
            proc.exec(u"grub-mkconfig"_s, {u"-o"_s, u"/boot/grub/grub.cfg"_s});
        }

        if (target.value() != "ESP"_L1) {
            /* Prevent debconf pestering the user when GRUB gets updated. Non-critical. */
            MProcess::Section(proc, nullptr);
            proc.exec(u"udevadm"_s, {u"info"_s, bootdev}, nullptr, true);
            const QStringList &lines = proc.readOutLines();
            /* Obtain the best ID to use for the disk or partition. */
            QByteArray diskpath;
            static const char *types[] = {"S: disk/by-uuid", "S: disk/by-id", "S: disk/by-path", "S: "};
            int stop = sizeof(types)/sizeof(const char *);
            for (const QString &line : lines) {
                for (int i = 0; i < stop; ++i) {
                    if (line.startsWith(types[i])) {
                        diskpath = line.mid(3).toUtf8();
                        stop = i;
                    }
                }
            }
            if (!diskpath.isEmpty() && haveUpdateGrub) {
                /* Setup debconf to achieve the objective of silence. Debian-only. */
                diskpath.prepend("grub-pc grub-pc/install_devices multiselect /dev/");
                proc.exec(u"debconf-set-selections"_s, {}, &diskpath);
            }
        }
    }

    proc.status(tr("Updating initramfs"));
    sect.setExceptionMode(QT_TR_NOOP("Failed to update initramfs."));
    //if useing f2fs, then add modules to /etc/initramfs-tools/modules
    //if (rootTypeCombo->currentText() == "f2fs" || homeTypeCombo->currentText() == "f2fs") {
        //proc.shell("grep -q f2fs /etc/initramfs-tools/modules || echo f2fs >> /etc/initramfs-tools/modules");
        //proc.shell("grep -q crypto-crc32 /etc/initramfs-tools/modules || echo crypto-crc32 >> /etc/initramfs-tools/modules");
    //}

    const QString debianIrcfname = sect.root() + "/etc/initramfs-tools/initramfs.conf"_L1;
    if (hostSpecific.value().toBool()) {
        if (QFileInfo::exists(debianIrcfname)) {
            // Debian/Ubuntu: use MODULES=dep for host-specific initramfs
            QFile::copy(debianIrcfname, debianIrcfname+".bak"_L1);
            MIni ircfg(debianIrcfname, MIni::ReadWrite);
            ircfg.setString(u"MODULES"_s, u"dep"_s);
            ircfg.save();
        }
    }
    if (hasMkinitcpio && hasLuks) {
        MIni mkcfg(archMkcfname, MIni::ReadWrite);
        QString hooks = mkcfg.getString(u"HOOKS"_s);
        const bool systemdInitrd = hooks.contains(u"systemd"_s) || hooks.contains(u"sd-encrypt"_s);
        const QString neededHook = systemdInitrd ? u"sd-encrypt"_s : u"encrypt"_s;
        if (!hooks.contains(neededHook)) {
            QFile::copy(archMkcfname, archMkcfname+".bak"_L1);
            if (hooks.contains(u"filesystems"_s)) {
                hooks.replace(u"filesystems"_s, neededHook + " filesystems"_L1);
            } else {
                hooks += " "_L1 + neededHook;
            }
            mkcfg.setString(u"HOOKS"_s, hooks.trimmed());
            mkcfg.save();
        }
    }

    const bool haveUpdateInitramfs = QFileInfo(u"/usr/bin/update-initramfs"_s).isExecutable()
        || QFileInfo(u"/usr/sbin/update-initramfs"_s).isExecutable()
        || QFileInfo(u"/sbin/update-initramfs"_s).isExecutable();
    if (haveUpdateInitramfs) {
        proc.exec(u"update-initramfs"_s, {u"-u"_s, u"-t"_s, u"-k"_s, u"all"_s});
    } else if (QFileInfo(u"/usr/bin/mkinitcpio"_s).isExecutable()
        || QFileInfo(u"/sbin/mkinitcpio"_s).isExecutable()) {
        // Arch Linux uses mkinitcpio
        proc.exec(u"mkinitcpio"_s, {u"-P"_s});
    }
    proc.status();
}

QList<ui::FormChoice> BootMan::bootLocations(const QString &type) const
{
    QList<ui::FormChoice> result;
    if (type == "ESP"_L1) {
        const auto *dev = partman.findByMount(u"/boot/efi"_s);
        if (!dev) dev = partman.findByMount(u"/boot"_s);
        if (dev) result.append({dev->name, dev->friendlyName(), {}, dev->selectionIcon(false)});
        return result;
    }
    for (PartMan::Iterator it(partman); PartMan::Device *dev = *it; it.next()) {
        if ((dev->flags.bootRoot && !installFromRootDevice) || (dev->flags.nasty && !brave)) continue;
        if (type == "MBR"_L1 && dev->type == PartMan::Device::DRIVE) {
            result.append({dev->name, dev->friendlyName(), {}, dev->selectionIcon(true)});
        } else if (type == "PBR"_L1 && dev->type == PartMan::Device::PARTITION && !dev->flags.sysEFI
            && dev->finalFormat() != "swap"_L1 && dev->finalFormat() != "crypto_LUKS"_L1) {
            result.append({dev->name, dev->friendlyName(), {}, dev->selectionIcon(true)});
        }
    }
    return result;
}

void BootMan::updateTarget()
{
    const QString type = target.value().toString();
    auto devices = bootLocations(type);
    const QString first = devices.isEmpty() ? QString() : devices.first().value;
    location.setOptions(std::move(devices), first);
    location.setLabel(type == "MBR"_L1 ? tr("System boot disk:") : tr("Partition to use:"));
    location.setEnabled(installGrub.value().toBool() && type != "ESP"_L1);
    if (type != "ESP"_L1) selectBootMain();
}
