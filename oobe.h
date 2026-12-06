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
#ifndef OOBE_H
#define OOBE_H

#include <QObject>
#include <QStringList>
#include "ui_meinstall.h"
#include "src/ui/formpage.h"

class Oobe : public QObject
{
    Q_OBJECT
public:
    bool haveSnapshotUserAccounts = false;
    Oobe(class MProcess &mproc, class Core &mcore, Ui::MeInstall &ui,
        class MIni &appConf, bool oem, bool modeOOBE, bool pretend, QObject *parent = nullptr);
    void manageConfig(class MSettings &config) noexcept;
    void enable() const;
    void process() const;
    const ui::FormPage &servicesPage() const { return services; }
    void beginServiceSelection();
    void cancelServiceSelection();
    void setService(const QString &service, bool enabled) const;
    const ui::FormPage &oldHomePage() const { return oldHome; }
    const ui::FormPage &localizationPage() const { return localization; }
    const ui::FormPage &networkPage() const { return network; }
    const ui::FormPage &userPage() const { return user; }
    QString username() const { return userName.value().toString(); }

signals:
    void servicesRequested();

private:
    class MProcess &proc;
    class Core &core;
    Ui::MeInstall &gui;
    ui::FormField computerName;
    ui::FormField domain;
    ui::FormField samba;
    ui::FormField workgroup;
    ui::FormPage network;
    ui::FormPage services;
    ui::FormField locale, area, zone, localClock, clockHours, serviceButton;
    ui::FormPage localization;
    ui::FormField oldHomeAction;
    ui::FormPage oldHome;
    QHash<QString, bool> serviceSelectionOnEntry;
    bool haveSamba = false;
    bool oem = false;
    bool online = false;
    QStringList timeZones; // cached time zone list
    ui::FormField userName;
    ui::PasswordFields passUser;
    ui::FormField enableRoot;
    ui::PasswordFields passRoot;
    ui::FormField autoLogin, saveDesktop, copyLiveUsb;
    ui::FormPage user;
    QString curUser, curHome;

    void setupNetworkPage(MIni &appConf);
    ui::FormError validateNetwork();
    void setupServicesPage(MIni &appConf) noexcept;
    void setupLocalizationPage();
    void updateZones();
    void setupUserPage(MIni &appConf, bool pretend);
    ui::FormError validateUserInfo(bool automatic) const;
    void setupOldHomePage();

    void resetBlueman() const;
    void setComputerName() const;
    void setLocale() const;
    void handleLiveUsbStorage() const;
    void setUserClockFormat(const QString &skelpath) const noexcept;
    void setUserInfo() const;
    bool replaceStringInFile(const QString &oldtext, const QString &newtext, const QString &filepath) const noexcept;
    bool containsAnySubstring(const QString& mainString, const QStringList& substrings) const noexcept;
};

#endif // OOBE_H
