/***************************************************************************
 * Out-of-Box Experience - GUI and related functions of the installer.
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

#include <algorithm>
#include <utility>
#include <sys/stat.h>
#include <unistd.h>
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QMessageBox>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QRegularExpression>
#include <QTimeZone>
#include "mprocess.h"
#include "core.h"
#include "msettings.h"
#include "oobe.h"
#include "ui/qmessagebox.h"
#include "wizardsteps.h"
#include "homeexcludes.h"

using namespace Qt::Literals::StringLiterals;
using ui::FormField;

Oobe::Oobe(MProcess &mproc, Core &mcore, WizardHost &host, MIni &appConf, bool oem, bool modeOOBE, bool pretend, QObject *parent)
    : QObject(parent), proc(mproc), core(mcore), host(host),
    computerName(FormField::text(u"ComputerName"_s, QCoreApplication::translate("MeInstall", "Computer name:"), QString(),
        QCoreApplication::translate("MInstall", "Enter computer name"))),
    domain(FormField::text(u"Domain"_s, QCoreApplication::translate("MeInstall", "Computer domain:"),
        QCoreApplication::translate("MeInstall", "example.dom"), QCoreApplication::translate("MInstall", "Enter domain name"))),
    samba(FormField::checkBox(u"Samba"_s, QCoreApplication::translate("MeInstall", "SaMBa Server for MS Networking"), true)),
    workgroup(FormField::text(u"Workgroup"_s, QCoreApplication::translate("MeInstall", "Workgroup:"),
        QCoreApplication::translate("MeInstall", "Workgroup"), QCoreApplication::translate("MInstall", "Workgroup"))),
    locale(FormField::dropdown(u"Locale"_s, QCoreApplication::translate("MeInstall", "Locale:"))),
    area(FormField::dropdown({}, QCoreApplication::translate("MInstall", "Time Area:"))),
    zone(FormField::dropdown(u"Timezone"_s, QCoreApplication::translate("MeInstall", "Timezone:"))),
    localClock(FormField::checkBox(u"LocalClock"_s, QCoreApplication::translate("MeInstall", "System clock uses local time"), false)),
    clockHours(FormField::radio(u"ClockHours"_s, QCoreApplication::translate("MeInstall", "Format:"),
        {{u"24"_s, QCoreApplication::translate("MeInstall", "13:57")}, {u"12"_s, QCoreApplication::translate("MeInstall", "1:57 PM")}})),
    serviceButton(FormField::button(u"pushServices"_s, QCoreApplication::translate("MeInstall", "View"), [this] { emit servicesRequested(); })),
    oldHomeAction(FormField::radio(u"OldHomeAction"_s, QCoreApplication::translate("MeInstall", "What would you like to do with the old directory?"),
        {{u"Use"_s, QCoreApplication::translate("MeInstall", "Re-use it for this installation")},
         {u"Save"_s, QCoreApplication::translate("MeInstall", "Rename it and create a new directory")},
         {u"Delete"_s, QCoreApplication::translate("MeInstall", "Delete it and create a new directory")}})),
    oem(oem), online(modeOOBE),
    userName(FormField::text(u"Username"_s, QCoreApplication::translate("MeInstall", "Default user login name:"), QString(), QCoreApplication::translate("MeInstall", "username"))),
    passUser(u"UserPass"_s, QCoreApplication::translate("MeInstall", "Default user password:"),
        QCoreApplication::translate("MeInstall", "Confirm user password:"), 0, 32767),
    enableRoot(FormField::checkBox(u"EnableRoot"_s, QCoreApplication::translate("MeInstall", "Root (administrator) Account"), false)),
    passRoot(u"RootPass"_s, QCoreApplication::translate("MeInstall", "Root password:"),
        QCoreApplication::translate("MeInstall", "Confirm root password:"), 0, 32767),
    autoLogin(FormField::checkBox(u"Autologin"_s, QCoreApplication::translate("MeInstall", "Autologin"), false)),
    saveDesktop(FormField::checkBox(u"SaveDesktop"_s, QCoreApplication::translate("MeInstall", "Save live desktop changes"), false)),
    copyLiveUsb(FormField::checkBox(u"CopyLiveUsb"_s, QCoreApplication::translate("MeInstall", "Copy Live-usb-storage to installed system"), false))
{
    setupNetworkPage(appConf);
    setupServicesPage(appConf);
    setupLocalizationPage();
    setupUserPage(appConf, pretend);
    setupOldHomePage();

    // Current user details
    curUser = getlogin();
    // Fall back to "demo" if running directly as root (TUI mode) or if getlogin() returns empty,
    // since using "root" as the template user would corrupt /etc/passwd and other system files
    // in the installed system by replacing all occurrences of "root" with the new username.
    if (curUser.isEmpty() || curUser == "root"_L1) {
        curUser = "demo"_L1;
    }
    // Using $HOME results in the wrong directory when run as root (with su).
    MProcess::Section sect(proc, nullptr);
    proc.shell("echo ~"_L1 + curUser, nullptr, true);
    curHome = proc.readOut(true);
    if (curHome.isEmpty()) {
        curHome = "/home/"_L1 + curUser;
    }
    qDebug() << "Current user:" << curUser << curHome;
}

void Oobe::setupNetworkPage(MIni &appConf)
{
    network.title = QCoreApplication::translate("MeInstall", "Computer Network Names");
    network.fields = {&computerName, &domain, &samba, &workgroup};
    network.validateForward = [this](bool) { return validateNetwork(); };
    network.help = "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Computer Identity") + "</b><br/>"
            + QCoreApplication::translate("MInstall", "The computer name is a common unique name which will identify your computer if it is on a network.")
            + QCoreApplication::translate("MInstall", "The computer domain is unlikely to be used unless your ISP or local network requires it.") + "</p>"_L1
            "<p>"_L1 + QCoreApplication::translate("MInstall", "The computer and domain names can contain only alphanumeric characters, dots, hyphens. "
                "They cannot contain blank spaces, start or end with hyphens.") + "</p>"_L1
            "<p>"_L1 + QCoreApplication::translate("MInstall", "The SaMBa Server needs to be activated if you want to use it to share some of your directories or printer "
                "with a local computer that is running MS-Windows or Mac OSX.") + "</p>"_L1;

    appConf.setSection(u"OOBE"_s);
    computerName.setValue(appConf.getString(u"DefaultHostName"_s));
    appConf.setSection();

    //check for samba
    const bool hasInitSmb = QFileInfo(u"/etc/init.d/smbd"_s).exists();
    const bool hasSystemdSmb = QFileInfo(u"/usr/lib/systemd/system/smb.service"_s).exists()
        || QFileInfo(u"/usr/lib/systemd/system/smbd.service"_s).exists()
        || QFileInfo(u"/lib/systemd/system/smb.service"_s).exists();
    if (!hasInitSmb && !hasSystemdSmb) {
        workgroup.enabled = false;
        workgroup.setValue(QString());
        samba.enabled = false;
        samba.setValue(false);
    }
    // check for the Samba server
    QString val;
    if (QFileInfo::exists(u"/usr/bin/dpkg"_s)) {
        proc.shell(u"dpkg -s samba | grep '^Status.*ok.*' | sed -e 's/.*ok //'"_s, nullptr, true);
        val = proc.readOut();
    } else if (QFileInfo::exists(u"/usr/bin/pacman"_s)) {
        proc.shell(u"pacman -Qi samba >/dev/null 2>&1 && echo installed || echo missing"_s, nullptr, true);
        val = proc.readOut();
    } else if (hasInitSmb || hasSystemdSmb) {
        val = u"installed"_s; // fall back to services present on non-Debian systems
    }
    haveSamba = (val.compare("installed"_L1, Qt::CaseInsensitive) == 0);
}

ui::FormError Oobe::validateNetwork()
{
    static const QRegularExpression invalidName(u"[^0-9a-zA-Z-.]|^[.-]|[.-]$|\\.\\."_s);
    const QString name = computerName.value().toString();
    if (name.isEmpty()) return {&computerName, tr("Please enter a computer name."), {}};
    if (name.contains(invalidName)) {
        return {&computerName, tr("The computer name contains invalid characters."),
            tr("Please choose a different name before proceeding.")};
    }
    const QString domainName = domain.value().toString();
    if (domainName.isEmpty()) return {&domain, tr("Please enter a domain name."), {}};
    if (domainName.contains(invalidName)) {
        return {&domain, tr("The computer domain contains invalid characters."),
            tr("Please choose a different name before proceeding.")};
    }
    if (haveSamba && workgroup.enabled && workgroup.value().toString().isEmpty()) {
        return {&workgroup, tr("Please enter a workgroup."), {}};
    }
    if (!haveSamba) workgroup.setValue(QString());
    return {};
}

void Oobe::setupServicesPage(MIni &appConf) noexcept
{
    MIni services_desc(u"/usr/share/gazelle-installer-data/services.list"_s, MIni::ReadOnly);

    services.title = QCoreApplication::translate("MeInstall", "Common Services to Enable");
    services.checkListColumns = {QCoreApplication::translate("MeInstall", "Service"),
        QCoreApplication::translate("MeInstall", "Description")};
    services.nextLabel = QCoreApplication::translate("MInstall", "OK");
    services.emptyMessage = tr("No configurable services were found.");
    QStringList categories;
    QHash<QString, QList<ui::FormField *>> groups;
    appConf.setSection(u"Services"_s);
    for (const QStringList &keys = appConf.getKeys(); const QString &service : keys) {
        const QString &lang = QLocale::system().bcp47Name().toLower();
        services_desc.setSection(lang);
        if (!services_desc.contains(service)) {
            services_desc.setSection(QString()); // Use English definition
        }
        QStringList list = services_desc.getString(service).split(',');
        if (list.size() != 2) continue;
        const QString &category = list.at(0).trimmed();
        const QString &description = list.at(1).trimmed();

        const bool hasService = QFile::exists("/etc/init.d/"_L1 + service)
            || QFile::exists("/etc/sv/"_L1 + service)
            || QFile::exists("/usr/lib/systemd/system/"_L1 + service + ".service"_L1)
            || QFile::exists("/lib/systemd/system/"_L1 + service + ".service"_L1)
            || QFile::exists("/etc/systemd/system/"_L1 + service + ".service"_L1);
        if (hasService) {
            auto *field = new FormField(FormField::checkBox(service, service, appConf.getBoolean(service)));
            field->setParent(this);
            field->group = category;
            field->description = description;
            if (!groups.contains(category)) categories.append(category);
            groups[category].append(field);
        }
    }
    appConf.setSection();
    for (const QString &category : categories) services.fields.append(groups.value(category));
    services.help = "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Common Services to Enable") + "</b><br/>"
            + QCoreApplication::translate("MInstall", "Select any of these common services that you might need with your system configuration"
                " and the services will be started automatically when you start %1.").arg(appConf.getString(u"Name"_s)) + "</p>"_L1;
}

void Oobe::beginServiceSelection()
{
    serviceSelectionOnEntry.clear();
    for (const ui::FormField *field : services.fields) {
        serviceSelectionOnEntry.insert(field->configKey, field->value().toBool());
    }
}

void Oobe::cancelServiceSelection()
{
    for (ui::FormField *field : services.fields) {
        field->setValue(serviceSelectionOnEntry.value(field->configKey));
    }
}

void Oobe::setupLocalizationPage()
{
    localization.title = QCoreApplication::translate("MeInstall", "Localization Defaults");
    localization.fields = {&locale, &area, &zone, &localClock, &clockHours, &serviceButton};
    localization.help = "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Localization Defaults") + "</b><br/>"_L1
            + QCoreApplication::translate("MInstall", "Set the default locale. This will apply unless they are overridden later by the user.") + "</p>"_L1
            "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Configure Clock") + "</b><br/>"_L1
            + QCoreApplication::translate("MInstall", "If you have an Apple or a pure Unix computer, by default the system clock is set to Greenwich Meridian Time (GMT) or Coordinated Universal Time (UTC)."
                " To change this, check the \"<b>System clock uses local time</b>\" box.") + "</p>"_L1
            "<p>"_L1 + QCoreApplication::translate("MInstall", "The system boots with the timezone preset to GMT/UTC."
                " To change the timezone, after you reboot into the new installation, right click on the clock in the Panel and select Properties.") + "</p>"_L1
            "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Service Settings") + "</b><br/>"_L1
            + QCoreApplication::translate("MInstall", "Most users should not change the defaults."
                " Users with low-resource computers sometimes want to disable unneeded services in order to keep the RAM usage as low as possible."
                " Make sure you know what you are doing!");
    serviceButton.group = QCoreApplication::translate("MeInstall", "Service Settings (advanced)");
    serviceButton.description = QCoreApplication::translate("MeInstall", "Adjust which services should run at startup");
    serviceButton.functionKey = 2;
    clockHours.setValue(u"24"_s);
    connect(&area, &ui::FormField::valueChanged, this, &Oobe::updateZones);
    connect(&locale, &ui::FormField::valueChanged, this, [this] {
        QLocale selected(locale.value().toString());
        clockHours.setValue(selected.timeFormat().startsWith('h') ? u"12"_s : u"24"_s);
    });

    //search top level zoneinfo folder rather than posix subfolder
    //posix subfolder doesn't existing in trixie/sid
    proc.exec(u"find"_s, {u"-L"_s, u"/usr/share/zoneinfo/"_s,
                u"-mindepth"_s, u"2"_s, u"-type"_s, u"f"_s,
                u"-not"_s, u"-path"_s, u"/usr/share/zoneinfo/posix/*"_s,
                u"-not"_s, u"-path"_s, u"/usr/share/zoneinfo/right/*"_s,
                u"-printf"_s, u"%P\\n"_s}, nullptr, true);

    timeZones = proc.readOutLines();

    QList<ui::FormChoice> areas;
    QSet<QString> seen;

    for (const QString &zone : std::as_const(timeZones)) {
        const QString &area = zone.section('/', 0, 0);
        if (!seen.contains(area)) {
            seen.insert(area);
            QString text(area);
            if (area == "Indian"_L1 || area == "Pacific"_L1
                || area == "Atlantic"_L1 || area == "Arctic"_L1) {
                text.append(" Ocean");
            }
            areas.append({area, text});
        }
    }
    auto byLabel = [](const ui::FormChoice &a, const ui::FormChoice &b) { return a.label < b.label; };
    std::sort(areas.begin(), areas.end(), byLabel);
    const QString firstArea = areas.isEmpty() ? QString() : areas.first().value;
    area.setOptions(std::move(areas), firstArea);
    if (firstArea.isEmpty()) updateZones();
    // Guess if hardware clock is UTC or local time
    proc.shell(u"guess-hwclock"_s, nullptr, true);
    if (proc.readOut() == "localtime"_L1) localClock.setValue(true);

    // locale list
    proc.shell(u"locale -a | grep -Ev '^(C|POSIX)\\.?' | grep -E 'utf8|UTF-8'"_s, nullptr, true);
    QStringList loclist = proc.readOutLines();
    QList<ui::FormChoice> locales;
    for (QString &strloc : loclist) {
        strloc.replace("utf8"_L1, "UTF-8"_L1, Qt::CaseInsensitive);
        QLocale loc(strloc);
        locales.append({strloc, loc.nativeTerritoryName() + " - "_L1 + loc.nativeLanguageName()});
    }
    std::sort(locales.begin(), locales.end(), byLabel);
    locale.setOptions(std::move(locales), QLocale::system().name() + ".UTF-8"_L1);
}

void Oobe::updateZones()
{
    const QString prefix = area.value().toString() + '/';
    QList<ui::FormChoice> zones;
    for (const QString &name : std::as_const(timeZones)) {
        if (name.startsWith(prefix)) zones.append({name, name.section('/', 1).replace('_', ' ')});
    }
    std::sort(zones.begin(), zones.end(), [](const auto &a, const auto &b) { return a.label < b.label; });
    const QString selected = zones.isEmpty() ? QString() : zones.first().value;
    zone.setOptions(std::move(zones), selected);
}

void Oobe::setupUserPage(MIni &appConf, bool pretend)
{
    user.title = QCoreApplication::translate("MeInstall", "Default User Account");
    user.fields = {&userName, &passUser.password, &passUser.repeat, &enableRoot,
        &passRoot.password, &passRoot.repeat, &autoLogin, &saveDesktop, &copyLiveUsb};
    user.validateForward = [this](bool automatic) { return validateUserInfo(automatic); };
    user.initialFocus = &userName;
    user.passwords = {&passUser, &passRoot};
    userName.requiredMessage = QCoreApplication::translate("MInstall", "Please fill in all required fields before continuing.");
    auto rootChanged = [this] {
        passRoot.password.setEnabled(enableRoot.value().toBool());
        passRoot.repeat.setEnabled(enableRoot.value().toBool());
    };
    connect(&enableRoot, &ui::FormField::valueChanged, this, rootChanged);
    appConf.setSection(u"OOBE"_s);
    enableRoot.setValue(appConf.getBoolean(u"RootAccountDefault"_s));
    rootChanged();

    //hide save desktop changes checkbox, for pesky desktop environments
    if (!appConf.getBoolean(u"CanSaveDesktopChanges"_s, true)){
        saveDesktop.visible = false;
    }

    appConf.setSection();

    user.help = "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Default User Login") + "</b><br/>"_L1
            + QCoreApplication::translate("MInstall", "Please enter the name for a new (default) user account that you will use on a daily basis."
                " If needed, you can add other user accounts later with %1 User Manager.").arg(appConf.getString(u"Name"_s)) + "</p>"_L1
            "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Root (administrator) account") + "</b><br/>"_L1
            + QCoreApplication::translate("MInstall", "The root user is similar to the Administrator user in some other operating systems."
                " You should not use the root user as your daily user account.") + "<br/>"_L1
            + QCoreApplication::translate("MInstall", "The root account is disabled on MX Linux, as administrative tasks are performed with an elevation prompt for the default user.") + "<br/>"
            "<i>"_L1 + QCoreApplication::translate("MInstall", "Enabling the root account is strongly recommended for antiX Linux.") + "</i></p>"_L1
            "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Passwords") + "</b><br/>"_L1
            + QCoreApplication::translate("MInstall", "Enter a new password for your default user account and for the root account."
                " Each password must be entered twice.") + "</p>"_L1
            "<p><b>"_L1 + QCoreApplication::translate("MInstall", "No passwords") + "</b><br/>"_L1
            + QCoreApplication::translate("MInstall", "If you want the default user account to have no password, leave its password fields empty."
                " This allows you to log in without requiring a password.") + "<br/>"_L1
            + QCoreApplication::translate("MInstall", "Obviously, this should only be done in situations where the user account"
                " does not need to be secure, such as a public terminal.") + "</p>"_L1;
    saveDesktop.description = QCoreApplication::translate("MeInstall", "Desktop modifications made in the live environment will be carried over to the installed OS");
    copyLiveUsb.description = QCoreApplication::translate("MeInstall", "Copy the contents of Live-usb-storage from the live medium to the installed system's home directory");

    if (online) {
        saveDesktop.visible = false;
    } else if (!pretend) {
        // Detect snapshot-backup account(s)
        // test if there's another user other than demo in /home,
        // indicating a possible snapshot or complicated live-usb
        haveSnapshotUserAccounts = proc.shell(u"ls -1 /home"
            " | grep -Ev '^(lost\\+found|demo|snapshot)$' | grep -q '[a-zA-Z0-9]'"_s);
        qDebug() << "check for possible snapshot:" << haveSnapshotUserAccounts;
    }

    // Detect Live-usb-storage symlinks or mountpoints in live user homes
    bool hasLiveUsbStorage = false;
    {
        const QDir homeDir(u"/home"_s);
        const QStringList users = homeDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &user : users) {
            const QString storagePath = u"/home/"_s + user + u"/Live-usb-storage"_s;
            const QFileInfo fi(storagePath);
            if (fi.isSymLink()) {
                hasLiveUsbStorage = true;
                break;
            }
            if (fi.isDir()) {
                struct stat stPath, stParent;
                if (stat(storagePath.toUtf8().constData(), &stPath) == 0
                    && stat((u"/home/"_s + user).toUtf8().constData(), &stParent) == 0
                    && stPath.st_dev != stParent.st_dev) {
                    hasLiveUsbStorage = true;
                    break;
                }
            }
        }
    }
    if (oem || online || !hasLiveUsbStorage) {
        copyLiveUsb.visible = false;
    }
}

ui::FormError Oobe::validateUserInfo(bool automatic) const
{
    const QString name = username();
    const QString detail = tr("Please choose a different name before proceeding.");
    static const QRegularExpression allowed(u"^[a-zA-Z_][a-zA-Z0-9_-]*[$]?$"_s);
    if (!allowed.match(name).hasMatch()) {
        return {&userName, tr("The user name cannot contain special characters or spaces."), detail};
    }
    QFile file(u"/etc/passwd"_s);
    if (file.open(QFile::ReadOnly | QFile::Text)) {
        const QByteArray match = name.toUtf8() + ':';
        while (!file.atEnd()) {
            if (file.readLine().startsWith(match)) return {&userName, tr("The chosen user name is in use."), detail};
        }
    }
    if (!automatic) {
        auto confirmEmpty = [this](const QString &message) {
            return ui::QMessageBox::warning(host.dialogParent(), tr("Warning"),
                message + "\n\n"_L1 + tr("Are you sure you want to continue?"),
                ui::QMessageBox::Yes | ui::QMessageBox::No, ui::QMessageBox::No) == ui::QMessageBox::Yes;
        };
        if (passUser.password.value().toString().isEmpty()
            && !confirmEmpty(tr("You did not provide a passphrase for %1.").arg(name))) return {&passUser.password, {}, {}};
        if (enableRoot.value().toBool() && passRoot.password.value().toString().isEmpty()
            && !confirmEmpty(tr("You did not provide a password for the root account."))) return {&passRoot.password, {}, {}};
    }
    return {};
}

void Oobe::setupOldHomePage()
{
    oldHome.title = QCoreApplication::translate("MeInstall", "Existing Home Directory");
    oldHome.fields = {&oldHomeAction};
    connect(&userName, &ui::FormField::valueChanged, this, [this] {
        // A decision about one home directory must not carry over to another.
        oldHomeAction.setValue(QString());
    });
    oldHome.introduction = [this] {
        const QString user = userName.value().toString();
        if (user.isEmpty()) return QString();
        return QCoreApplication::translate("MInstall", "The home directory for %1 already exists.").arg(user);
    };
    oldHome.help = "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Old Home Directory") + "</b><br/>"_L1
            + QCoreApplication::translate("MInstall", "A home directory already exists for the user name you have chosen."
                " This screen allows you to choose what happens to this directory.") + "</p>"_L1
            "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Re-use it for this installation") + "</b><br/>"_L1
            + QCoreApplication::translate("MInstall", "The old home directory will be used for this user account."
                " This is a good choice when upgrading, and your files and settings will be readily available.") + "</p>"_L1
            "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Rename it and create a new directory") + "</b><br/>"_L1
            + QCoreApplication::translate("MInstall", "A new home directory will be created for the user, but the old home directory will be renamed."
                " Your files and settings will not be immediately visible in the new installation, but can be accessed using the renamed directory.") + "</p>"_L1
            "<p>"_L1 + QCoreApplication::translate("MInstall", "The old directory will have a number at the end of it, depending on how many times the directory has been renamed before.") + "</p>"_L1
            "<p><b>"_L1 + QCoreApplication::translate("MInstall", "Delete it and create a new directory") + "</b><br/>"_L1
            + QCoreApplication::translate("MInstall", "The old home directory will be deleted, and a new one will be created from scratch.") + "<br/>"_L1
            "<b>"_L1 + QCoreApplication::translate("MInstall", "Warning") + "</b>: "_L1
            + QCoreApplication::translate("MInstall", "All files and settings will be deleted permanently if this option is selected."
                " Your chances of recovering them are low.") + "</p>"_L1;
}

void Oobe::manageConfig(MSettings &config) noexcept
{
    const bool save = config.isSave();
    // Services page
    config.setSection(u"Services"_s, nullptr);
    services.manageConfig(config);

    // Network page
    config.setSection(u"Network"_s, nullptr);
    network.manageConfig(config);

    // Localization page
    config.setSection(u"Localization"_s, host.pageWidget(Wizard::LOCALIZATION));
    if (!save) {
        const QString requested = config.getString(u"Timezone"_s, QTimeZone::systemTimeZoneId());
        const QString region = requested.section('/', 0, 0);
        if (area.choiceIndex(region) >= 0) {
            area.setValue(region);
            if (zone.choiceIndex(requested) >= 0) zone.setValue(requested);
            else { zone.setConfigError(true); config.markBadWidget(nullptr); }
        } else {
            area.setConfigError(true);
            config.markBadWidget(nullptr);
        }
    }
    localization.manageConfig(config);

    // User Accounts page
    if (!haveSnapshotUserAccounts) {
        config.setSection(u"User"_s, host.pageWidget(Wizard::USER));
        user.manageConfig(config);
        if (online) saveDesktop.setValue(false);
        config.setGroupWidget(host.pageWidget(Wizard::OLDHOME));
        oldHome.manageConfig(config);
    }
}

void Oobe::enable() const
{
    MProcess::Section sect(proc);
    sect.setRoot("/mnt/antiX");

    //check for systemd service file
    if (QFileInfo::exists(u"/usr/share/gazelle-installer/service/oobe.service"_s)){
        const bool haveSystemCtl = QFileInfo(u"/usr/bin/systemctl"_s).isExecutable();
        if (haveSystemCtl){
            proc.exec(u"cp"_s, {u"/usr/share/gazelle-installer/service/oobe.service"_s, u"/usr/lib/systemd/system/oobe.service"_s});
            proc.exec(u"systemctl"_s, {u"enable"_s, u"oobe.service"_s});
        }
    }
    const bool haveUpdateRc = QFileInfo(u"/usr/bin/update-rc.d"_s).isExecutable()
        || QFileInfo(u"/usr/sbin/update-rc.d"_s).isExecutable()
        || QFileInfo(u"/sbin/update-rc.d"_s).isExecutable();
    if (haveUpdateRc) {
        proc.exec(u"update-rc.d"_s, {u"-f"_s, u"oobe"_s, u"defaults"_s});
    }

}

void Oobe::process() const
{
    if (!oem) {
        MProcess::Section sect(proc);
        if (!online) sect.setRoot("/mnt/antiX");

        for (const ui::FormField *service : services.fields) {
            core.setService(service->configKey, service->value().toBool());
        }
        if (haveSamba) {
            const bool enable = samba.value().toBool();
            core.setService(u"smbd"_s, enable);
            core.setService(u"nmbd"_s, enable);
            core.setService(u"samba-ad-dc"_s, enable);
        }
        sect.setRoot(nullptr);
        setComputerName();
        setLocale();
    }
    if (haveSnapshotUserAccounts) {
        // Copy the whole /home/ directory for snapshot accounts.
        QStringList snapshotArgs{u"-a"_s, u"/home/"_s, u"/mnt/antiX/home/"_s};
        for (const auto &exclude : homeExcludes) {
            snapshotArgs << u"--exclude"_s << QString(exclude);
        }
        snapshotArgs << u"--exclude"_s << u".config/session"_s;
        proc.exec(u"rsync"_s, snapshotArgs);
    } else if (!oem) {
        setUserInfo();
    }
    handleLiveUsbStorage();
    if (online) {
        proc.shell(u"sed -i 's/nosplash\\b/splash/g' /boot/grub/grub.cfg"_s);

        //check for systemd service file
        if (QFileInfo::exists(u"/usr/lib/systemd/system/oobe.service"_s)){
            const bool haveSystemCtl = QFileInfo(u"/usr/bin/systemctl"_s).isExecutable();
            if (haveSystemCtl){
                proc.exec(u"systemctl"_s, {u"disable"_s, u"oobe.service"_s});
            }
            proc.exec(u"rm"_s, {u"-f"_s, u"/usr/lib/systemd/system/oobe.service"_s});
        }

        const bool haveUpdateRc = QFileInfo(u"/usr/bin/update-rc.d"_s).isExecutable()
            || QFileInfo(u"/usr/sbin/update-rc.d"_s).isExecutable()
            || QFileInfo(u"/sbin/update-rc.d"_s).isExecutable();
        if (haveUpdateRc) {
            proc.exec(u"update-rc.d"_s, {u"oobe"_s, u"disable"_s});
        }

    }
}

// set the computer name, can not be rerun
void Oobe::setComputerName() const
{
    QString etcpath = online ? u"/etc"_s : u"/mnt/antiX/etc"_s;
    const auto isArchTarget = [etcpath]() -> bool {
        QFile file(etcpath + "/os-release"_L1);
        if (!file.open(QFile::ReadOnly | QFile::Text)) {
            return false;
        }
        while (!file.atEnd()) {
            QString line = QString::fromUtf8(file.readLine()).trimmed();
            if (!line.startsWith("ID="_L1) && !line.startsWith("ID_LIKE="_L1)) {
                continue;
            }
            QString value = line.section('=', 1).trimmed();
            value.remove('"');
            if (value == "arch"_L1 || value.contains("arch"_L1)) {
                return true;
            }
        }
        return false;
    };
    const bool archTarget = isArchTarget();
    if (haveSamba) {
        replaceStringInFile(u"WORKGROUP"_s, workgroup.value().toString(), etcpath + "/samba/smb.conf"_L1);
    }
    const QString &compname = computerName.value().toString();
    const QString &domainname = domain.value().toString();
    const QString hostsPath = etcpath + "/hosts"_L1;
    const QString hostEntry = domainname.isEmpty()
        ? compname
        : compname + "."_L1 + domainname + " "_L1 + compname;
    if (QFileInfo::exists(hostsPath)) {
        proc.shell("sed -E -i 's/^127\\.0\\.1\\.1\\s+.*/127.0.1.1    "_L1
            + hostEntry + "/' "_L1 + hostsPath);
        proc.shell("grep -qE '^127\\.0\\.1\\.1\\s' "_L1 + hostsPath
            + " || echo \"127.0.1.1    "_L1 + hostEntry + "\" >> "_L1 + hostsPath);
    }
    proc.shell("echo \""_L1 + compname + "\" | cat > "_L1 + etcpath + "/hostname"_L1);
    if (!archTarget) {
        proc.shell("echo \""_L1 + compname + "\" | cat > "_L1 + etcpath + "/mailname"_L1);
    }
    const QString dhclientConf = etcpath + "/dhcp/dhclient.conf"_L1;
    if (QFileInfo::exists(dhclientConf)) {
        proc.shell("sed -i 's/.*send host-name.*/send host-name \""_L1
            + compname + "\";/g' "_L1 + dhclientConf);
    } else {
        qDebug() << "Skip dhclient.conf update (missing):" << dhclientConf;
    }
    if (!archTarget) {
        proc.shell("echo \""_L1 + domainname + "\" | cat > "_L1 + etcpath + "/defaultdomain"_L1);
    }
}

void Oobe::setLocale() const
{
    proc.log(__PRETTY_FUNCTION__, MProcess::LOG_MARKER);

    //locale
    qDebug() << "Update locale";
    const QString langSetting = locale.value().toString();
    if (!langSetting.isEmpty()) {
        QString updateLocale = u"/usr/bin/update-locale"_s;
        if (!QFileInfo(updateLocale).isExecutable()) {
            updateLocale = u"/usr/sbin/update-locale"_s;
        }
        QString cmd;
        if (!online) cmd = "chroot /mnt/antiX "_L1;
        if (QFileInfo(updateLocale).isExecutable()) {
            cmd += QStringLiteral("%1 \"LANG=%2\"").arg(updateLocale, langSetting);
        } else {
            // Arch: fall back to locale.gen update + locale-gen
            const QString localeGen = (online ? QStringLiteral("locale-gen") : QStringLiteral("chroot /mnt/antiX locale-gen"));
            const QString localeGenFile = (online ? QStringLiteral("/etc/locale.gen") : QStringLiteral("/mnt/antiX/etc/locale.gen"));
            proc.shell(QStringLiteral("sed -i 's/^#*\\(%1\\)/\\1/' %2").arg(langSetting, localeGenFile));
            cmd = localeGen;
        }
        proc.shell(cmd);
    }

    //set paper size based on locale
    QString papersize;
    QStringList letterpapersizedefualt = {u"en_US"_s, u"es_BO"_s, u"es_CO"_s,
        u"es_MX"_s, u"es_NI"_s, u"es_PA"_s, u"es_US"_s, u"es_VE"_s, u"fr_CA"_s, u"en_CA"_s };
    if (containsAnySubstring(locale.value().toString(), letterpapersizedefualt)) {
        papersize = "letter"_L1;
    } else {
        papersize = "a4"_L1;
    }

    if (!online) {
        proc.shell("echo "_L1 + papersize + " >/mnt/antiX/etc/papersize"_L1);
    } else {
        proc.shell("echo "_L1 + papersize + " >/etc/papersize"_L1);
    }

    const QString &selTimeZone = zone.value().toString();

    // /etc/localtime is either a file or a symlink to a file in /usr/share/zoneinfo. Use the one selected by the user.
    //replace with link
    if (!online) {
        proc.exec(u"ln"_s, {u"-nfs"_s, "/usr/share/zoneinfo/"_L1 + selTimeZone, u"/mnt/antiX/etc/localtime"_s});
    }
    proc.exec(u"ln"_s, {u"-nfs"_s, "/usr/share/zoneinfo/"_L1 + selTimeZone, u"/etc/localtime"_s});
    // /etc/timezone is text file with the timezone written in it. Write the user-selected timezone in it now.
    if (!online) {
        proc.shell("echo "_L1 + selTimeZone + " > /mnt/antiX/etc/timezone"_L1);
    }
    proc.shell("echo "_L1 + selTimeZone + " > /etc/timezone"_L1);

    // Set clock to use LOCAL
    if (localClock.value().toBool()) {
        proc.shell(u"echo '0.0 0 0.0\n0\nLOCAL' > /etc/adjtime"_s);
    } else {
        proc.shell(u"echo '0.0 0 0.0\n0\nUTC' > /etc/adjtime"_s);
    }
    proc.exec(u"hwclock"_s, {u"--hctosys"_s});
    if (!online) {
        proc.exec(u"cp"_s, {u"-f"_s, u"/etc/adjtime"_s, u"/mnt/antiX/etc/"_s});
        if (QFileInfo::exists(u"/etc/default/rcS"_s)) {
            proc.exec(u"cp"_s, {u"-f"_s, u"/etc/default/rcS"_s, u"/mnt/antiX/etc/default"_s});
        }
    }

    // Set clock format
    setUserClockFormat(online ? u"/etc/skel"_s : u"/mnt/antiX/etc/skel"_s);

    // localize repo
    //qDebug() << "Localize repo";
    //if (online) proc.exec(u"localize-repo"_s, {u"default"_s});
    //else proc.exec(u"chroot"_s, {u"/mnt/antiX"_s, u"localize-repo"_s, u"default"_s});

    //machine id
    if (online){
        // create a /etc/machine-id file and /var/lib/dbus/machine-id file
        proc.exec(u"rm"_s, {u"/var/lib/dbus/machine-id"_s, u"/etc/machine-id"_s});
        proc.exec(u"dbus-uuidgen"_s, {u"--ensure=/etc/machine-id"_s});
        proc.exec(u"dbus-uuidgen"_s, {u"--ensure"_s});
    }
}
void Oobe::setUserClockFormat(const QString &skelpath) const
{
    MProcess::Section sect(proc, nullptr);
    auto sedIfExists = [this](const QString &cmd, const QString &path) {
        if (QFileInfo::exists(path)) proc.shell(cmd + path);
    };

    if (clockHours.value() == "12"_L1) {
        //mx systems
        sedIfExists("sed -i '/data0=/c\\data0=%l:%M' "_L1, skelpath + "/.config/xfce4/panel/xfce4-orageclock-plugin-1.rc"_L1);
        sedIfExists("sed -i '/time_format=/c\\time_format=%l:%M' "_L1, skelpath + "/.config/xfce4/panel/datetime-1.rc"_L1);
        sedIfExists("sed -i 's/%H/%l/' "_L1, skelpath + "/.config/xfce4/xfconf/xfce-perchannel-xml/xfce4-panel.xml"_L1);

        //mx kde
        sedIfExists("sed -i '/use24hFormat=/c\\use24hFormat=0' "_L1, skelpath + "/.config/plasma-org.kde.plasma.desktop-appletsrc"_L1);

        //mx fluxbox
        sedIfExists("sed -i -E '/^[[:space:]]*time1_format[[:space:]]*=/ s/%[Hk]/%l/g' "_L1, skelpath + "/.config/tint2/tint2rc"_L1);

        //antix systems
        sedIfExists("sed -i 's/%H:%M/%l:%M/g' "_L1, skelpath + "/.icewm/preferences"_L1);
        sedIfExists("sed -i 's/%k:%M/%l:%M/g' "_L1, skelpath + "/.fluxbox/init"_L1);
        sedIfExists("sed -i 's/%H:%M/%l:%M/g' "_L1, skelpath + "/.jwm/tray"_L1);
    } else {
        //mx systems
        sedIfExists("sed -i '/data0=/c\\data0=%H:%M' "_L1, skelpath + "/.config/xfce4/panel/xfce4-orageclock-plugin-1.rc"_L1);
        sedIfExists("sed -i '/time_format=/c\\time_format=%H:%M' "_L1, skelpath + "/.config/xfce4/panel/datetime-1.rc"_L1);
        sedIfExists("sed -i 's/%l/%H/' "_L1, skelpath + "/.config/xfce4/xfconf/xfce-perchannel-xml/xfce4-panel.xml"_L1);

        //mx kde
        sedIfExists("sed -i '/use24hFormat=/c\\use24hFormat=2' "_L1, skelpath + "/.config/plasma-org.kde.plasma.desktop-appletsrc"_L1);

        //mx fluxbox
        sedIfExists("sed -i -E '/^[[:space:]]*time1_format[[:space:]]*=/ s/%[lI]/%H/g' "_L1, skelpath + "/.config/tint2/tint2rc"_L1);

        //antix systems
        sedIfExists("sed -i 's/%H:%M/%H:%M/g' "_L1, skelpath + "/.icewm/preferences"_L1);
        sedIfExists("sed -i 's/%k:%M/%k:%M/g' "_L1, skelpath + "/.fluxbox/init"_L1);
        sedIfExists("sed -i 's/%H:%M/%k:%M/g' "_L1, skelpath + "/.jwm/tray"_L1);
    }
}

// setup the user, cannot be rerun
void Oobe::setUserInfo() const
{
    // set the user passwords first
    bool ok = true;
    MProcess::Section sect(proc, QT_TR_NOOP("Failed to set user account passwords."));
    if (!online) sect.setRoot("/mnt/antiX");
    const QString &userPass = passUser.password.value().toString();
    QByteArray userinfo;
    if (!enableRoot.value().toBool()) {
        proc.exec(u"passwd"_s, {u"-l"_s, u"root"_s});
    } else {
        const QString &rootPass = passRoot.password.value().toString();
        if (rootPass.isEmpty()) proc.exec(u"passwd"_s, {u"-d"_s, u"root"_s});
        else userinfo.append(QString("root:"_L1 + rootPass).toUtf8());
    }
    if (userPass.isEmpty()) {
        proc.exec(u"passwd"_s, {u"-d"_s, curUser});
    } else {
        if (!userinfo.isEmpty()) userinfo.append('\n');
        userinfo.append(QString(curUser + ':' + userPass).toUtf8());
    }
    if (!userinfo.isEmpty()) {
        proc.exec(u"chpasswd"_s, {}, &userinfo);
    }
    sect.setRoot(nullptr);

    QString rootpath;
    if (!online) rootpath = "/mnt/antiX"_L1;
    QString skelpath = rootpath + "/etc/skel"_L1;
    const QString &username = userName.value().toString();
    QString dpath = rootpath + "/home/"_L1 + username;
    //ensure home exists
    proc.exec(u"mkdir"_s,{u"-p"_s, rootpath + "/home/"_L1});

    if (QFileInfo::exists(dpath)) {
        if (oldHomeAction.value().toString() == "Save"_L1) {
            sect.setExceptionMode(QT_TR_NOOP("Failed to save old home directory."));
            for (int ixi = 1; ; ++ixi) {
                const QString &dest(dpath + ".00"_L1 + QString::number(ixi));
                if (!QFileInfo::exists(dest)) {
                    proc.exec(u"mv"_s, {u"-f"_s, dpath, dest});
                    break;
                }
            }
        } else if (oldHomeAction.value().toString() == "Delete"_L1) {
            sect.setExceptionMode(QT_TR_NOOP("Failed to delete old home directory."));
            proc.exec(u"rm"_s, {u"-rf"_s, dpath});
        }
        proc.exec(u"sync"_s); // The sync(2) system call will block the GUI.
    }

    // check the linuxfs squashfs for a home/demo folder, which indicates a remaster perserving /home.
    const bool remasteredUserHome = QFileInfo("/live/linux"_L1 + curHome).isDir();
    qDebug() << "check for remastered home folder:" << remasteredUserHome << "name: " << curHome;

    if (QFileInfo::exists(dpath.toUtf8())) { // Still exists.
        sect.setExceptionMode(nullptr);
        proc.exec(u"cp"_s, {u"-n"_s, skelpath + "/.bash_profile"_L1, dpath});
        proc.exec(u"cp"_s, {u"-n"_s, skelpath + "/.bashrc"_L1, dpath});
        proc.exec(u"cp"_s, {u"-n"_s, skelpath + "/.gtkrc"_L1, dpath});
        proc.exec(u"cp"_s, {u"-n"_s, skelpath + "/.gtkrc-2.0"_L1, dpath});
        proc.exec(u"cp"_s, {u"-Rn"_s, skelpath + "/.config"_L1, dpath});
        proc.exec(u"cp"_s, {u"-Rn"_s, skelpath + "/.local"_L1, dpath});
    } else { // dir does not exist, must create it
        // Copy skel to demo, unless demo folder exists in remastered linuxfs.
        if (!remasteredUserHome) {
            sect.setExceptionMode(QT_TR_NOOP("Sorry, failed to create user directory."));
            proc.exec(u"cp"_s, {u"-a"_s, skelpath, dpath});
        } else { // still rename the demo directory even if remastered demo home folder is detected
            // /home/demo needs copied from the running system or  linuxfs, as its not copied over in previous steps otherwise
            QString demoHOME = "/live/linux/"_L1 + curHome;
            if (QFile::exists(curHome)) {
                demoHOME = curHome;
            }
            sect.setExceptionMode(QT_TR_NOOP("Sorry, failed to name user directory."));
            //use the /home/demo that is previousy copied, if it exists
            if (QFileInfo::exists(rootpath.toUtf8() + curHome.toUtf8())){
                proc.exec(u"mv"_s, {u"-f"_s, rootpath + curHome, dpath});
            } else {
                proc.exec(u"cp"_s, {u"-a"_s,demoHOME, dpath});
            }
        }
    }
    setUserClockFormat(dpath);

    sect.setExceptionMode(nullptr);

    // saving Desktop changes
    if (saveDesktop.value().toBool()) {
        resetBlueman();
        // rsync home folder
        QString excludes;
        for (const auto &exclude : homeExcludes) {
            excludes += " --exclude '"_L1 + exclude + '\'';
        }
        QString cmd = ("rsync -a %1/ %2"_L1 + excludes +
               " --exclude '.mozilla' --exclude 'Installer.desktop' --exclude 'minstall.desktop' --exclude 'Desktop/antixsources.desktop' "
               "--exclude '.idesktop/gazelle.lnk' --exclude '.jwm/menu' --exclude '.icewm/menu' --exclude '.fluxbox/menu' "
               "--exclude '.config/rox.sourceforge.net/ROX-Filer/pb_antiX-fluxbox' "
               "--exclude '.config/rox.sourceforge.net/ROX-Filer/pb_antiX-icewm' "
               "--exclude '.config/rox.sourceforge.net/ROX-Filer/pb_antiX-jwm' "
               "&& find %2 -type f -print0 | xargs -0 -I '$' sed -i 's|%1|/home/"_L1 + username + "|g' '$'").arg(curHome, dpath);
        proc.shell(cmd);
    }

    // check if remaster exists and checkSaveDesktop not checked, modify the remastered demo folder
    if (remasteredUserHome && !saveDesktop.value().toBool())
    {
        resetBlueman();
        // Change remaster "demo" to new user.
        QString cmd = ("find "_L1 + dpath + " -maxdepth 1 -type f -name '.*' -print0 | xargs -0 sed -i 's|"_L1 + curHome + "|/home/"_L1 + username + "|g'"_L1).arg(dpath);
        proc.shell(cmd);
        cmd = ("find "_L1 + dpath + "/.config -type f -print0 | xargs -0 sed -i 's|"_L1 + curHome + "|/home/"_L1 + username + "|g'"_L1).arg(dpath);
        proc.shell(cmd);
        cmd = ("find "_L1 + dpath + "/.local -type f  -print0 | xargs -0 sed -i 's|"_L1 + curHome + "|/home/"_L1 + username + "|g'"_L1).arg(dpath);
        proc.shell(cmd);
    }

    // fix the ownership, demo=newuser
    sect.setExceptionMode(QT_TR_NOOP("Failed to set ownership or permissions of user directory."));
    proc.exec(u"chown"_s, {u"-R"_s, curUser + ':' + curUser, dpath});
    // Set permissions according to /etc/adduser.conf
    const MIni addusercfg(u"/etc/adduser.conf"_s, MIni::ReadOnly);
    mode_t mode = addusercfg.getString(u"DIR_MODE"_s, u"0700"_s).toUInt(&ok, 8);
    if (chmod(dpath.toUtf8().constData(), mode) != 0) throw sect.failMessage();

    // change in files
    replaceStringInFile(curUser, username, rootpath + "/etc/group"_L1);
    replaceStringInFile(curUser, username, rootpath + "/etc/gshadow"_L1);
    replaceStringInFile(curUser, username, rootpath + "/etc/passwd"_L1);
    replaceStringInFile(curUser, username, rootpath + "/etc/shadow"_L1);
    replaceStringInFile(curUser, username, rootpath + "/etc/subuid"_L1);
    replaceStringInFile(curUser, username, rootpath + "/etc/subgid"_L1);
    replaceStringInFile(curUser, username, rootpath + "/etc/slim.conf"_L1);
    replaceStringInFile(curUser, username, rootpath + "/etc/slimski.local.conf"_L1);
    replaceStringInFile(curUser, username, rootpath + "/etc/lightdm/lightdm.conf"_L1);
    replaceStringInFile(curUser, username, rootpath + "/etc/plasmalogin.conf.d/autologin.conf"_L1);
    replaceStringInFile(curUser, username, rootpath + "/home/*/.gtkrc-2.0"_L1);
    replaceStringInFile(curUser, username, rootpath + "/root/.gtkrc-2.0"_L1);
    if (autoLogin.value().toBool()) {
        replaceStringInFile(u"#auto_login"_s, u"auto_login"_s, rootpath + "/etc/slim.conf"_L1);
        replaceStringInFile(u"#default_user "_s, u"default_user "_s, rootpath + "/etc/slim.conf"_L1);
        replaceStringInFile(u"#autologin_enabled"_s, u"autologin_enabled"_s, rootpath + "/etc/slimski.local.conf"_L1);
        replaceStringInFile(u"#default_user "_s, u"default_user "_s, rootpath + "/etc/slimski.local.conf"_L1);
        replaceStringInFile(u"User="_s, "User="_L1 + username, rootpath + "/etc/sddm.conf"_L1);
        replaceStringInFile(u"User=.*"_s, "User="_L1 + username, rootpath + "/etc/plasmalogin.conf.d/autologin.conf"_L1);
    }
    else {
        replaceStringInFile(u"auto_login"_s, u"#auto_login"_s, rootpath + "/etc/slim.conf"_L1);
        replaceStringInFile(u"default_user "_s, u"#default_user "_s, rootpath + "/etc/slim.conf"_L1);
        replaceStringInFile(u"autologin_enabled"_s, u"#autologin_enabled"_s, rootpath + "/etc/slimski.local.conf"_L1);
        replaceStringInFile(u"default_user "_s, u"#default_user "_s, rootpath + "/etc/slimski.local.conf"_L1);
        replaceStringInFile(u"autologin-user="_s, u"#autologin-user="_s, rootpath + "/etc/lightdm/lightdm.conf"_L1);
        replaceStringInFile(u"User=.*"_s, u"User="_s, rootpath + "/etc/sddm.conf"_L1);
        replaceStringInFile(u"User=.*"_s, u"User="_s, rootpath + "/etc/plasmalogin.conf.d/autologin.conf"_L1);
    }
    proc.exec(u"touch"_s, {rootpath + "/var/mail/"_L1 + username});

    // Remove the old user home directory if the username changed.
    if (curUser != username) {
        const QString oldHome = rootpath + curHome;
        if (QFileInfo::exists(oldHome)) {
            proc.exec(u"rm"_s, {u"-rf"_s, oldHome});
        }
    }
}

void Oobe::handleLiveUsbStorage() const
{
    if (oem) return;
    if (!copyLiveUsb.visible) return;
    const bool doCopy = copyLiveUsb.value().toBool();
    if (!doCopy) return;
    const QString installHome = online ? u"/home"_s : u"/mnt/antiX/home"_s;
    const QDir homeDir(u"/home"_s);
    const QStringList users = haveSnapshotUserAccounts
        ? homeDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)
        : QStringList{curUser};
    const QString &username = userName.value().toString();
    for (const QString &user : users) {
        const QString sourceStorage = u"/home/"_s + user + u"/Live-usb-storage"_s;
        const QString &targetUser = (!haveSnapshotUserAccounts && user == curUser) ? username : user;
        const QString installedStorage = installHome + u'/' + targetUser + u"/Live-usb-storage"_s;
        const QFileInfo fi(sourceStorage);
        if (fi.isSymLink()) {
            const QString source = fi.symLinkTarget();
            if (!source.isEmpty() && QFileInfo::exists(source)) {
                proc.exec(u"cp"_s, {u"-a"_s, source, installedStorage});
            }
        } else if (fi.isDir()) {
            struct stat stPath, stParent;
            if (stat(sourceStorage.toUtf8().constData(), &stPath) == 0
                && stat((u"/home/"_s + user).toUtf8().constData(), &stParent) == 0
                && stPath.st_dev != stParent.st_dev) {
                proc.exec(u"cp"_s, {u"-a"_s, sourceStorage, installedStorage});
            }
        }
    }
}

void Oobe::resetBlueman() const
{
    proc.exec(u"runuser"_s, {u"-l"_s, curUser, u"-c"_s, u"dconf reset /org/blueman/transfer/shared-path"_s}); //reset blueman path
}

/* Helpers*/

bool Oobe::replaceStringInFile(const QString &oldtext, const QString &newtext, const QString &filepath) const
{
    MProcess::Section sect(proc, nullptr);
    // Skip silently if target file does not exist (common across differing DEs/DMs).
    if (!QFileInfo::exists(filepath)) return true;
    return proc.exec(u"sed"_s, {u"-i"_s, QStringLiteral("s/%1/%2/g").arg(oldtext, newtext), filepath});
}

bool Oobe::containsAnySubstring(const QString& mainString, const QStringList& substrings) const noexcept {
    for (const QString& substring : substrings) {
        if (mainString.contains(substring)) {
            return true;
        }
    }
    return false;
}
