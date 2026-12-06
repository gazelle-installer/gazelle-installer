/***************************************************************************
 * Operating system replacement (or reinstall or upgrade)
 *
 *   Copyright (C) 2025 by AK-47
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
 ****************************************************************************/
#include <algorithm>
#include <set>
#include <mntent.h>
#include <QFormLayout>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QDialog>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QLineEdit>
#include <QTextBoundaryFinder>
#include <QMessageBox>
#include "ui/qmessagebox.h"
#include "ui/context.h"
#include "qtui/displaytext.h"
#include <QRegularExpression>
#include "mprocess.h"
#include "partman.h"
#include "msettings.h"
#include "crypto.h"
#include "replacer.h"

// Include ncurses LAST to avoid macro conflicts with Qt, then undefine problematic macros
#include "qtui/terminalinput.h"
#undef border
#undef timeout

using namespace Qt::Literals::StringLiterals;
using ui::FormField;

Replacer::Replacer(class MProcess &mproc, class PartMan *pman, WizardHost &host, Crypto &cman, class MIni &appConf)
    : installation(FormField::dropdown({}, QCoreApplication::translate("MeInstall", "Installation"))),
      scanAction(FormField::button({}, QCoreApplication::translate("MeInstall", "Scan for existing installations"), [this] { scan(true, true); })),
      page{QCoreApplication::translate("MeInstall", "Replace an existing installation"), {&installation, &scanAction}},
      proc(mproc), partman(pman), host(host), crypto(cman)
{
    appConf.setSection(u"Storage"_s);
    installFromRootDevice = appConf.getBoolean(u"InstallFromRootDevice"_s);
    appConf.setSection();
    installation.requiredMessage = tr("No existing installation selected.");
    page.terminalHint = tr("TAB: switch fields | R: rescan | Ctrl-N: continue");
    scanAction.shortcut = 'r';
    page.help = "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Replace existing installation") + "</b><br/>"_L1
            + QCoreApplication::translate("MInstall", "If you have an existing installation, you can use this function to replace it with a fresh installation.") + "</p>"_L1
            "<p>"_L1 + QCoreApplication::translate("MInstall", "This is particularly useful if you are upgrading from a previous version and want to preserve your data.") + "</p>"_L1
            "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Warning") + "</b><br/>"_L1
            + QCoreApplication::translate("MInstall", "There is no guarantee of this working successfully. Ensure you have a good working backup of all important data before continuing.") + "</p>"_L1
            "<p>"_L1 + QCoreApplication::translate("MInstall", "This feature is designed to replace an installation performed using the regular install method,"
                " and may fail to replace an installation with a complex layout or storage scheme. Corruption or data loss may occur.") + "<br/>"_L1
            + QCoreApplication::translate("MInstall", "To replace an installation with a complex layout or storage scheme, it is recommended to use the custom layout option instead.") + "</p>"_L1;
}
Replacer::~Replacer() {
    clean();
}

void Replacer::scan(bool full, bool allowUnlock) noexcept
{
    if (inScan) return;
    inScan = true;
    const auto normalLabel = scanAction.label;
    scanAction.setEnabled(false);
    if (full) scanAction.setLabel(tr("Scanning for existing installations…"));
    emit scanningChanged(true);
    canReplace = false;
    installation.setOptions({}, {});
    long long minSpace = partman->volSpecTotal(u"/"_s, false).minimum;
    clean();
    bases.clear();
    cryptoPass.clear();
    bool cryptoAny = false;
    // Attempt to unlock encrypted containers (read-only) for scanning.
    std::vector<PartMan::Device *> unlocked;
    for (PartMan::Iterator it(*partman); PartMan::Device *device = *it; it.next()) {
        if (device->type == PartMan::Device::PARTITION && device->size >= minSpace
            && (!device->flags.bootRoot || installFromRootDevice)
            && (device->curFormat == "crypto_LUKS"_L1 && device->mapCount == 0)) {
            if (!full || !allowUnlock) {
                canReplace = true;
                break; // Not a full scan, so only need to check if there is any possible replacement.
            }

            if (cryptoPass.isEmpty()) {
                if (!promptPass()) break; // User wants to skip encrypted volumes.
            }
            cryptoAny = true;
            if (crypto.open(device, cryptoPass, true)) {
                unlocked.push_back(device); // Add to list for re-locking later.
            }
        }
    }
    partman->scanVirtualDevices(true);

    for (PartMan::Iterator it(*partman); PartMan::Device *device = *it; it.next()) {
        if (device->type == PartMan::Device::PARTITION && device->size >= minSpace
            && (!device->flags.bootRoot || installFromRootDevice)) {
            if (!full) {
                canReplace = true;
                break; // Not a full scan, so only need to check if there is any possible replacement.
            }

            QString mappath = device->mappedDevice();
            PartMan::Device *mapdev = partman->findByPath(mappath);
            if (!mapdev) {
                continue; // Unable to find the mapping so don't bother.
            }
            // Mount this partition for checking and extracting information.
            const QString &scratchpath = u"/mnt/scratch"_s;
            QString opts = u"ro"_s;
            if (mapdev->curFormat == "ext3"_L1 || mapdev->curFormat == "ext4"_L1
                || mapdev->curFormat == "xfs"_L1) {
                // Trying to replay a "dirty" journal fails on a read-only file system.
                opts += ",norecovery"_L1;
            } else if (mapdev->curFormat == "btrfs"_L1) {
                // Always mount the top subvolume on btrfs, not the deault subvolume.
                opts += ",subvolid=5"_L1;
            }
            if (!proc.exec(u"mount"_s, {u"--mkdir"_s, u"-o"_s, opts, mappath, scratchpath})) {
                continue; // Unable to mount the volume. Move on, no need to unmount.
            }

            // Gather the installation whose root resides in the top of the file system.
            saveInstallInfo(scratchpath, device);
            // If btrfs, also gather all installations whose root resides in subvolumes.
            if (mapdev->curFormat == "btrfs"_L1) {
                partman->scanSubvolumes(mapdev, scratchpath);
                PartMan::Iterator it(mapdev);
                for (it.next(); PartMan::Device *subvol = *it; it.next()) {
                    saveInstallInfo(scratchpath + '/' + subvol->curLabel, device);
                }
            }

            proc.exec(u"umount"_s, {scratchpath});
        }
    }

    QList<ui::FormChoice> choices;
    for (const auto &base : bases) {
        QString label = base.deviceLabel + " — "_L1 + base.release;
        if (base.encrypted) label += " ("_L1 + tr("Encrypted") + ')';
        choices.append({QString::number(choices.size()), label, base.driveHint, base.encrypted ? u"lock"_s : QString()});
    }
    installation.setOptions(std::move(choices), {});

    if (!unlocked.empty()) {
        // Lock encrypted volumes that were unlocked in this routine.
        for(PartMan::Device *device : unlocked) {
            crypto.close(device);
        }
    } else if (cryptoAny) {
        ui::QMessageBox::information(host.dialogParent(),
            tr("Information"),
            tr("Could not open any of the locked encrypted containers.\n"
               "Possible incorrect password. Press the 'Scan' button to try again with a different password."));
    }
    inScan = false;
    scanAction.setLabel(normalLabel);
    scanAction.setEnabled(true);
    emit scanningChanged(false);
}

bool Replacer::saveInstallInfo(const QString &scratchpath, PartMan::Device *device) noexcept
{
    auto &base = bases.emplace_back(scratchpath);
    if (!base.ok) {
        bases.pop_back();
        return false;
    }
    base.deviceLabel = device->friendlyName(true);
    base.encrypted = device->curFormat == "crypto_LUKS"_L1 && device->mapCount > 0;
    if (device->parent()) base.driveHint = tr("Volume %1 on drive %2").arg(device->name, device->parent()->friendlyName());
    return true;
}

void Replacer::clean() noexcept
{
    cryptoPass.fill('#'); // Wipe the secret.
    // Close every encrypted container opened by the replacer.
    for (RootBase &rbase : bases) {
        closeEncrypted(rbase);
    }
    // Completely refresh the partition tree.
    partman->scan();
}

void Replacer::enterPage()
{
    if (bases.empty()) scan(true, true);
}

bool Replacer::preparePartMan() noexcept
{
    const int currow = installation.choiceIndex(installation.value().toString());
    if (currow < 0 || size_t(currow) >= bases.size()) return false;
    RootBase &rbase = bases[currow];

    partman->scan();
    if (!openEncrypted(rbase)) {
        closeEncrypted(rbase); // Clean up any that were successfully opened.
        return false;
    }
    partman->scanVirtualDevices(true);

    // Populate layout usage information based on the selected existing installation.

    std::set<PartMan::Device *> btrfsParts;
    for (const auto &mount : rbase.mounts) {
        PartMan::Device *dev = resolveDevSource(mount.fsname);
        if (dev && dev->curFormat == "btrfs") {
            if (btrfsParts.insert(dev).second) {
                // Partition freshly inserted, scan for subvolumes here.
                partman->scanSubvolumes(dev);
            }
            // Redirect to the associated subvolume (if specified).
            if (!mount.subvol.isEmpty()) {
                PartMan::Iterator it(dev);
                dev = nullptr; // Invalid if no associated subvolume.
                for (; PartMan::Device *candidate = *it; it.next()) {
                    if (candidate->curLabel.compare(mount.subvol, Qt::CaseInsensitive) == 0) {
                        dev = candidate;
                        break;
                    }
                }
            }
        }
        if (!dev) {
            continue; // Non-existent device or (if btrfs) subvolume not found.
        }

        partman->changeBegin(dev);

        // Preserve flag (or overwrite if need be).
        if (dev->type == PartMan::Device::SUBVOLUME) {
            dev->format = u"CREATE"_s; // Change to Overwrite by default.
        }
        if (mount.dir == "/"_L1) {
            if (!rbase.homeSeparate) dev->format = u"PRESERVE"_s;
        } else if (mount.dir.startsWith(u"/"_s)) {
            dev->format = u"PRESERVE"_s;
        } else if (mount.type.compare(u"swap"_s, Qt::CaseInsensitive) == 0) {
            dev->format = u"PRESERVE"_s;
        }

        // What to use the device for.
        if (mount.type.compare(u"swap"_s, Qt::CaseInsensitive) == 0) {
            dev->usefor = u"SWAP"_s;
        } else if (mount.type.compare(u"none"_s, Qt::CaseInsensitive) == 0
            && mount.fsname.compare(u"swap"_s, Qt::CaseInsensitive) == 0) {
            dev->usefor = u"SWAP"_s;
        } else {
            dev->usefor = mount.dir;
        }

        partman->changeEnd(true, false);
    }

    // Confirmation and validation
    return partman->validate(true, tr("Replace the installation in %1: %2").arg(rbase.deviceLabel, rbase.release));
}

bool Replacer::promptPass() noexcept
{
    cryptoPass.fill('#'); // Wipe existing secret.
    cryptoPass.clear();

    if (ui::Context::isTUI()) {
        ui::Context::TerminalModal modal;
        constexpr int height = 8, width = 50;
        constexpr int maxBytes = 254;
        QString password;
        password.reserve(maxBytes);
        int byteCount = 0;
        const auto utf8Size = [](QStringView text) {
            QByteArray bytes = text.toUtf8();
            const int size = bytes.size();
            bytes.fill('#');
            return size;
        };
        int key = ERR;
        while (key != 27) {
            if (qtui::terminalTooSmall()) {
                qtui::drawSizeHint();
                refresh();
                key = qtui::readModalKey(stdscr);
                continue;
            }
            WINDOW *win = newwin(height, width, (LINES - height) / 2, (COLS - width) / 2);
            if (!win) break;
            keypad(win, TRUE);
            box(win, 0, 0);
            const QString title = qtui::displayLeft(" "_L1 + tr("Unlock encrypted volumes") + ' ', width - 2);
            mvwaddstr(win, 0, (width - qtui::displayWidth(title)) / 2, title.toUtf8().constData());
            mvwaddstr(win, 2, 2, qtui::displayLeft(tr("Password:"), width - 4).toUtf8().constData());
            mvwaddch(win, 3, 2, '[');
            mvwaddch(win, 3, width - 3, ']');
            //: %1 and %2 are the fixed accept and ignore keys (ENTER and ESC).
            const QString hint = tr("%1=OK  %2=Ignore").arg(u"ENTER"_s, u"ESC"_s);
            mvwaddstr(win, 5, 2, qtui::displayLeft(hint, width - 4).toUtf8().constData());
            curs_set(1);
            do {
                const int stars = qMin(qtui::graphemeCount(password), width - 7);
                mvwhline(win, 3, 3, ' ', width - 6);
                mvwhline(win, 3, 3, '*', stars);
                wmove(win, 3, 3 + stars);
                key = qtui::readModalKey(win);
                if (key == KEY_BACKSPACE || key == 127 || key == 8) {
                    QTextBoundaryFinder boundary(QTextBoundaryFinder::Grapheme, QStringView{password});
                    boundary.toEnd();
                    const auto start = boundary.toPreviousBoundary();
                    if (start >= 0) {
                        byteCount -= utf8Size(QStringView(password).sliced(start));
                        std::fill(password.begin() + start, password.end(), u'#');
                        password.truncate(start);
                    }
                } else if (QString text = qtui::keyText(key); !text.isEmpty()) {
                    const int bytes = utf8Size(text);
                    if (byteCount + bytes <= maxBytes) {
                        password.append(QStringView{text});
                        byteCount += bytes;
                    }
                    text.fill(u'#');
                }
            } while (key != KEY_RESIZE && key != '\n' && key != KEY_ENTER && key != 27);
            delwin(win);
            if (key != KEY_RESIZE) break;
            clearok(stdscr, TRUE);
            erase();
            refresh();
        }
        curs_set(0);
        touchwin(stdscr);
        refresh();
        if (key == '\n' || key == KEY_ENTER) cryptoPass = password.toUtf8();
        password.fill(u'#');
        return !cryptoPass.isEmpty();
    }

    // GUI mode: use QDialog
    QDialog dialog(host.dialogParent());
    QFormLayout layout(&dialog);
    dialog.setWindowTitle(tr("Unlock encrypted volumes"));

    QLineEdit *editPass = new QLineEdit(&dialog);
    editPass->setEchoMode(QLineEdit::Password);
    layout.addRow(tr("Password:"), editPass);
    QDialogButtonBox buttons(QDialogButtonBox::Ok, Qt::Horizontal, &dialog);
    buttons.addButton(tr("Ignore encrypted volumes"), QDialogButtonBox::RejectRole);
    layout.addRow(&buttons);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    // Do not allow empty text to be accepted.
    QPushButton *pushOK = buttons.button(QDialogButtonBox::Ok);
    assert(pushOK != nullptr);
    pushOK->setDisabled(true);
    connect(editPass, &QLineEdit::textChanged, this, [pushOK](const QString &text) {
        assert(pushOK != nullptr);
        pushOK->setDisabled(text.isEmpty());
    });

    if (dialog.exec() == QDialog::Accepted) {
        cryptoPass = editPass->text().toUtf8();
        return true;
    }
    return false;
}

PartMan::Device *Replacer::resolveDevSource(const QString &source) const noexcept
{
    if (source.isEmpty()) {
        return nullptr;
    } else if (source.startsWith(u"UUID="_s)) {
        const QString &uuid = source.mid(5);
        for (PartMan::Iterator it(*partman); PartMan::Device *dev = *it; it.next()) {
            if (dev->uuid.compare(uuid, Qt::CaseInsensitive) == 0) return dev;
        }
    } else if (source.startsWith(u"PARTUUID="_s)) {
        const QString &partuuid = source.mid(9);
        for (PartMan::Iterator it(*partman); PartMan::Device *dev = *it; it.next()) {
            if (dev->partuuid.compare(partuuid, Qt::CaseInsensitive) == 0) return dev;
        }
    } else if (source.startsWith(u"LABEL="_s)) {
        const QString &label = source.mid(6);
        for (PartMan::Iterator it(*partman); PartMan::Device *dev = *it; it.next()) {
            if (dev->finalLabel().compare(label, Qt::CaseInsensitive) == 0) return dev;
        }
    } else if (source.startsWith(u"PARTLABEL="_s)) {
        const QString partlabel = source.mid(10);
        for (PartMan::Iterator it(*partman); PartMan::Device *dev = *it; it.next()) {
            if (dev->partlabel.compare(partlabel, Qt::CaseInsensitive) == 0) return dev;
        }
    } else {
        QFileInfo info(source);
        if (!source.startsWith(u"/dev/"_s) && info.exists()) {
            const QString canon = info.canonicalFilePath();
            if (!canon.isEmpty()) {
                return partman->findByPath(canon);
            }
        }
    }
    return partman->findByPath(source);
}

bool Replacer::openEncrypted(RootBase &base) noexcept
{
    for (auto &crypt : base.crypts) {
        PartMan::Device *dev = resolveDevSource(crypt.encdev);
        if (dev) {
            if (dev->mapCount == 0 && !crypto.open(dev, cryptoPass)) {
                ui::QMessageBox::critical(host.dialogParent(),
                    tr("Error"),
                    tr("Cannot unlock encrypted partition: %1").arg(crypt.encdev));
                return false;
            }
            dev->addToCrypttab = true;
            crypt.device = dev;
        } else {
            ui::QMessageBox::critical(host.dialogParent(),
                tr("Error"),
                tr("Cannot find partition listed in crypttab: %1").arg(crypt.encdev));
            return false;
        }
    }
    return true;
}
void Replacer::closeEncrypted(RootBase &base) noexcept
{
    QStringList failed;
    for (auto &crypt : base.crypts) {
        if (crypt.device) {
            if (crypto.close(crypt.device)) {
                crypt.device = nullptr;
            } else {
                failed.append(crypt.volume);
            }
        }
    }
    if (!failed.isEmpty()) {
        ui::QMessageBox::warning(host.dialogParent(),
            tr("Warning"),
            tr("Could not re-lock encrypted device(s): %1").arg(failed.join(u", "_s)));
    }
}

Replacer::RootBase::RootBase(const QString &scratchpath) noexcept
{
    // Extract the release from lsb-release.
    MIni lsbrel(scratchpath + "/etc/lsb-release"_L1, MIni::OpenMode::ReadOnly);
    release = lsbrel.getString(u"PRETTY_NAME"_s);

    // Parse fstab
    bool hasFstabEntry = false;
    const QString fstname(scratchpath + "/etc/fstab"_L1);
    FILE *fstab = setmntent(fstname.toUtf8().constData(), "r");
    if (fstab) {
        for (struct mntent *mntent = getmntent(fstab); mntent != nullptr; mntent = getmntent(fstab)) {
            mounts.emplace_back(mntent);
            if(strcmp(mntent->mnt_dir, "/home") == 0) {
                homeSeparate = true;
            }
            hasFstabEntry = true;
        }
        endmntent(fstab);
    }
    if (hasFstabEntry && release.isEmpty()) {
        release = tr("Unknown release");
    }
    ok = hasFstabEntry;

    if (ok) {
        // Parse crypttab
        QFile crypttab(scratchpath + "/etc/crypttab"_L1);
        if (crypttab.open(QFile::ReadOnly | QFile::Text)) {
            while (!crypttab.atEnd()) {
                const QByteArray &line = crypttab.readLine().simplified();
                if (line.isEmpty() || line.startsWith('#')) continue;
                const auto &cryptent = crypts.emplace_back(line);
                if (cryptent.volume.isEmpty()) {
                    ok = false;
                    break;
                }
            }
        }
    }
}

// struct mntent converted into Qt-friendly form.
Replacer::RootBase::MountEntry::MountEntry(struct mntent *mntent)
    : fsname(mntent->mnt_fsname), dir(mntent->mnt_dir), type(mntent->mnt_type),
    opts(mntent->mnt_opts), freq(mntent->mnt_freq), passno(mntent->mnt_passno)
{
    optionList = opts.split(','_L1, Qt::SkipEmptyParts);
    for (QString &opt : optionList) {
        opt = opt.trimmed();
    }
    if (type.compare(u"btrfs"_s, Qt::CaseInsensitive) == 0) {
        isBtrfs = true;
        auto stripQuotes = [](QString value) {
            if (value.size() >= 2) {
                const QChar first = value.front();
                const QChar last = value.back();
                if ((first == '"' && last == '"') || (first == '\'' && last == '\'')) {
                    value.chop(1);
                    value.remove(0, 1);
                }
            }
            return value;
        };
        for (QString &opt : optionList) {
            if (opt.startsWith(u"subvol="_s, Qt::CaseInsensitive)) {
                subvol = stripQuotes(opt.mid(7).trimmed());
                opt.clear();
            } else if (opt.startsWith(u"subvolid="_s, Qt::CaseInsensitive)) {
                subvolId = stripQuotes(opt.mid(9).trimmed());
                opt.clear();
            }
        }
        optionList.removeAll(QString());
        if (subvol.startsWith('/')) subvol.remove(0, 1);
    }
}
// crypttab entry structure
Replacer::RootBase::CryptEntry::CryptEntry(const QByteArray &line)
{
    const QList<QByteArray> &fields = line.split(' ');
    if(fields.count() < 2) return;
    volume = fields.at(0);
    encdev = fields.at(1);
    keyfile = fields.value(2);
    options = fields.value(3);
}
