/***************************************************************************
 * Swap space management and setup for the installer.
 *
 *   Copyright (C) 2023 by AK-47.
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

#include <math.h>
#include <sys/sysinfo.h>
#include <sys/stat.h>
#include <QFileInfo>
#include <QScopedValueRollback>
#include <QDir>
#include "mprocess.h"
#include "core.h"
#include "msettings.h"
#include "partman.h"
#include "swapman.h"
#include "wizardsteps.h"

using namespace Qt::Literals::StringLiterals;
using ui::FormField;

SwapMan::SwapMan(MProcess &mproc, Core &mcore, PartMan &pman, Ui::MeInstall &ui, MIni &appConf, QObject *parent) noexcept
    : QObject(parent), proc(mproc), core(mcore), partman(pman), gui(ui),
      swapFile(FormField::checkBox(u"Install"_s, QCoreApplication::translate("MeInstall", "Create a swap file"), true)),
      path(FormField::text(u"File"_s, QCoreApplication::translate("MeInstall", "Location:"), u"/swap/swap"_s)),
      size(FormField::number(u"Size"_s, QCoreApplication::translate("MeInstall", "Size:"), 1, 1, 99, u" MB"_s)),
      reset(FormField::button({}, tr("Reset size"), [this] { sizeResetClicked(); })),
      hibernate(FormField::checkBox(u"Hibernation"_s, QCoreApplication::translate("MeInstall", "Enable hibernation support"), false)),
      zram(FormField::checkBox({}, QCoreApplication::translate("MeInstall", "Enable zram swap"), false)),
      zramMode(FormField::radio({}, tr("Zram size"), {{u"percent"_s, QCoreApplication::translate("MeInstall", "Allocate based on RAM:")}, {u"size"_s, QCoreApplication::translate("MeInstall", "Allocate fixed size:")}})),
      percent(FormField::number({}, QCoreApplication::translate("MeInstall", "Recommended maximum: 100%"), 100, 1, 1000, u"%"_s)),
      fixedSize(FormField::number({}, tr("Fixed size"), 1, 1, 99, u" MB"_s)),
      page{tr("Swap"), {&swapFile, &path, &size, &reset, &hibernate, &zram, &zramMode, &percent, &fixedSize}}
{
    appConf.setSection(u"Swap"_s);
    checkSwapFileBox = appConf.getBoolean(u"CheckSwapFileBox"_s, true);
    checkZramSwapBox = appConf.getBoolean(u"CheckZramSwapBox"_s, true);
    appConf.setSection();

    page.help = "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Create a swap file") + "</b><br/>"_L1
            + QCoreApplication::translate("MInstall", "A swap file is more flexible than a swap partition; it is considerably easier to resize a swap file to adapt to changes in system usage.") + "</p>"_L1
            "<p>"_L1 + QCoreApplication::translate("MInstall", "By default, this is checked if no swap partitions have been set, and unchecked if swap partitions are set. This option should be left untouched, and is for experts only.") + "</p>"_L1
            "<p>"_L1 + QCoreApplication::translate("MInstall", "Zram swap is a method of putting swap space in RAM.  A compressed swap device is placed in RAM.  It may be used in conjunction with other forms of swap, or on its own.") + "</p>"_L1;
    page.checkInput = [this]() -> ui::FormError {
        if (swapFile.value().toBool() && !validLocation) return {&path, tr("Invalid location"), {}};
        if (swapFile.value().toBool() && !size.maximum) return {&size, tr("No space available for a swap file."), {}};
        return {};
    };
    reset.shortcut = 'r';
    connect(&size, &ui::FormField::valueChanged, this, [this] { spinSizeChanged(size.value().toInt()); });
    connect(&hibernate, &ui::FormField::valueChanged, this, [this] { checkHibernationClicked(hibernate.value().toBool()); });
    connect(&path, &ui::FormField::valueChanged, this, &SwapMan::setupBounds);
    connect(&swapFile, &ui::FormField::valueChanged, this, &SwapMan::setupBounds);
    connect(&zramMode, &ui::FormField::valueChanged, this, &SwapMan::updateZram);
    connect(&zram, &ui::FormField::valueChanged, this, &SwapMan::updateZram);
    swapFile.setValue(checkSwapFileBox);
    percent.singleStep = 10;
    struct sysinfo info;
    const int ram = sysinfo(&info) == 0 ? (qint64(info.totalram) * info.mem_unit) / MB : 0;
    fixedSize.setRange(ram ? 1 : 0, qMin<qint64>(INT_MAX, 10LL * ram));
    fixedSize.setValue(ram);
    fixedSize.setLabel(ram ? tr("Recommended maximum: %1 MB").arg(ram) : tr("Unable to query RAM size."));
    zramMode.choices[1].enabled = ram > 0;
    zram.setEnabled(QFile::exists(u"/etc/default/zramswap"_s));
    zramMode.setValue(u"percent"_s);
    zram.setValue(zram.enabled && checkZramSwapBox);
    updateZram();
    setupBounds();
}

void SwapMan::updateZram()
{
    const bool active = zram.enabled && zram.value().toBool();
    zramMode.setEnabled(active);
    percent.setEnabled(active && zramMode.value() == "percent"_L1);
    fixedSize.setEnabled(active && zramMode.choices[1].enabled && zramMode.value() == "size"_L1);
}

void SwapMan::manageConfig(MSettings &config) noexcept
{
    config.setSection(u"Swap"_s, gui.widgetStack->widget(Wizard::SWAP));
    QScopedValueRollback guard(loading, !config.isSave());
    page.manageConfig(config);
}

void SwapMan::selectSwapFile(bool enabled, bool hibernation)
{
    swapFile.setValue(enabled);
    builderHibernation = enabled && hibernation;
}

void SwapMan::setupDefaults(bool customLayout) noexcept
{
    const bool noSwap = !partman.findByMount(u"swap"_s);
    swapFile.setValue(checkSwapFileBox && noSwap);
    zram.setValue(zram.enabled && checkZramSwapBox && noSwap);
    setupBounds();
    if (customLayout && builderHibernation) {
        hibernate.setValue(hibernate.enabled && *builderHibernation);
    }
    builderHibernation.reset();
    sizeResetClicked();
}

void SwapMan::setupBounds()
{
    const bool active = swapFile.value().toBool();
    const auto name = path.value().toString().trimmed();
    const auto *device = QDir::isAbsolutePath(name) ? partman.findHostDev(QDir::cleanPath(name)) : nullptr;
    const int maximum = device ? qBound(qint64(0), qint64((device->size - partman.volSpecTotal(device->usefor).minimum) / MB), qint64(INT_MAX)) : 0;
    validLocation = device != nullptr;
    path.setEnabled(active);
    size.setEnabled(active);
    reset.setEnabled(active);
    size.setLabel(QCoreApplication::translate("MeInstall", "Size:") + " "_L1 + (device ? tr("Maximum: %1 MB").arg(maximum) : tr("Invalid location")));
    size.setRange(maximum ? 1 : 0, maximum);
    const bool canHibernate = maximum >= recommended(true) / MB;
    hibernate.setEnabled(active && canHibernate);
    if (!canHibernate) hibernate.setValue(false);
}

void SwapMan::install(QStringList &cmdboot_out)
{
    proc.log(__PRETTY_FUNCTION__, MProcess::LOG_MARKER);
    proc.advance(1, 2);
    if (swapFile.value().toBool()) {
        installSwapFile(cmdboot_out);
    }
    if (zram.value().toBool()) {
        MProcess::Section sect(proc, QT_TR_NOOP("Failed to configure zram swap."));
        sect.setRoot("/mnt/antiX");
        core.setService(u"zramswap"_s, true);
        if (!configureZRam()) {
            throw sect.failMessage();
        }
    }
}
void SwapMan::installSwapFile(QStringList &cmdboot_out) const
{
    MProcess::Section sect(proc, QT_TR_NOOP("Failed to create or install swap file."));
    const QString &swapfile = QDir::cleanPath(path.value().toString().trimmed());
    const QString &instpath = "/mnt/antiX"_L1 + swapfile;
    const PartMan::Device *device = partman.findHostDev(swapfile);
    if (!device) throw sect.failMessage();

    proc.status(tr("Creating swap file"));
    // Remove stale swap space.
    QFile::remove(instpath);
    // Create a blank swap file.
    core.mkpath(QFileInfo(instpath).path(), 0700);
    const bool btrfs = (device->type == PartMan::Device::SUBVOLUME || device->finalFormat() == "btrfs"_L1);
    const QString &strsize = QStringLiteral("%1M").arg(size.value().toInt());
    if (btrfs) {
        proc.exec(u"btrfs"_s, {u"filesystem"_s, u"mkswapfile"_s, u"--size"_s, strsize, instpath});
    } else {
        proc.exec(u"mkswap"_s, {u"-q"_s, u"--size"_s, strsize, u"--file"_s, instpath});
    }

    proc.status(tr("Configuring swap file"));
    // Append the fstab with the swap file entry.
    QFile file(u"/mnt/antiX/etc/fstab"_s);
    if (!file.open(QIODevice::Append | QIODevice::WriteOnly)) throw sect.failMessage();
    file.write(swapfile.toUtf8());
    file.write(" swap swap defaults 0 0\n");
    file.close();

    // Hibernation.
    if (hibernate.value().toBool()) {
        proc.shell("blkid -s UUID -o value $(df -P "_L1 + instpath + " | awk 'END{print $1}')"_L1, nullptr, true);
        cmdboot_out.append("resume=UUID=" + proc.readAll().trimmed());
        if (btrfs) {
            proc.exec(u"btrfs"_s, {u"inspect-internal"_s, u"map-swapfile"_s, u"-r"_s, instpath}, nullptr, true);
        } else {
            proc.shell("filefrag -v "_L1 + instpath + " | awk 'NR==4 {print $4}' | tr -d ."_L1, nullptr, true);
        }
        cmdboot_out.append("resume_offset=" + proc.readAll().trimmed());
    }
}
bool SwapMan::configureZRam() const noexcept
{
    const QString zramfile(u"/mnt/antiX/etc/default/zramswap"_s);
    bool ok = false;
    QFile::copy(zramfile, zramfile+".bak"_L1);
    MIni zramcfg(zramfile, MIni::ReadWrite, &ok);
    if (!ok) return false;

    if (zramMode.value() == "percent"_L1) {
        zramcfg.setInteger(u"PERCENT"_s, percent.value().toInt());
    } else {
        zramcfg.setInteger(u"SIZE"_s, fixedSize.value().toInt());
    }
    return zramcfg.save();
}

void SwapMan::setupZRam() const
{
    struct sysinfo sinfo;
    if (sysinfo(&sinfo) != 0) return;
    const long long zrsize = (long long)sinfo.totalram * sinfo.mem_unit;
    // Reported compressed data can be inaccurate if zswap is enabled, especially on Liquorix.
    proc.shell(u"echo 0 > /sys/module/zswap/parameters/enabled"_s);
    proc.exec(u"modprobe"_s, {u"zram"_s});
    if (!proc.exec(u"zramctl"_s, {u"zram0"_s, u"-a"_s,u"zstd"_s, u"-s"_s, QString::number(zrsize)})) return;
    if (!proc.exec(u"mkswap"_s, {u"-q"_s, u"/dev/zram0"_s})) return;
    proc.exec(u"swapon"_s, {u"-p"_s,u"32767"_s, u"/dev/zram0"_s});
}

long long SwapMan::recommended(bool hibernation) noexcept
{
    struct sysinfo sinfo;
    if (sysinfo(&sinfo) != 0) return 0;
    long long physram = (long long)sinfo.totalram * sinfo.mem_unit;
    long long irec = hibernation ? physram : 0;
    if (physram < 1*GB) irec += physram;
    else irec += (long long)roundl(sqrtl((long double)physram / GB)) * GB;
    return irec;
}

/* Slots */

void SwapMan::sizeResetClicked() noexcept
{
    const int irec = (int)(recommended(hibernate.value().toBool()) / MB);
    size.setValue(irec);
    spinSizeChanged(size.value().toInt());
}

void SwapMan::spinSizeChanged(int i) noexcept
{
    if (i < (recommended(true) / MB)) hibernate.setValue(false);
}

void SwapMan::checkHibernationClicked(bool checked) noexcept
{
    if (checked && !loading) {
        const int irec = (int)(recommended(hibernate.value().toBool()) / MB);
        if(size.value().toInt() < irec) size.setValue(irec);
    }
}
