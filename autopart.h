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
#ifndef AUTOPART_H
#define AUTOPART_H

#include <QObject>
#include <QStringList>
#include "ui_meinstall.h"
#include "partman.h"

class AutoPart : public QObject
{
    Q_OBJECT
    class MProcess &proc;
    class Core &core;
    class Ui::MeInstall &gui;
    class PartMan *partman;
    QString strRoot, strHome, strNone;
    long long available = 0;
    long long minRoot = 0, recRoot = 0, hiberRoot = 0, sizeRoot = 0;
    long long minHome = 0, recHome = 0, sizeHome = 0;
    long long addSnapshot = 0;
    bool installFromRootDevice = false;
    bool checkSwapFileBox = true;
    bool snapToRec = false;
    // Layout Builder
    class QCheckBox *checkSnapshot = nullptr;
    bool inBuilder = false;
signals:
    void swapRequested(bool enabled, bool hibernate);
public:
    AutoPart(class MProcess &mproc, class Core &mcore, class PartMan *pman,
        Ui::MeInstall &ui, MIni &appConf, QObject *parent = nullptr) noexcept;
    void manageConfig(class MSettings &config) noexcept;
    void scan() noexcept;
    void refresh() noexcept;

    void setupDualDriveCheckbox(bool enabled) const noexcept;

    bool validate(bool automatic, const QString &project) const noexcept;

    void setParams(class PartMan::Device *drive, bool swapfile, bool encrypt, bool snapshot) noexcept;
    enum Part { Root, Home };
    void setPartSize(Part part, long long nbytes) noexcept;
    long long partSize(Part part = Root) const noexcept;
    class PartMan::Device *selectedDrive(const class QComboBox *combo) const noexcept;
    // Layout Builder
    void builderGUI(class PartMan::Device *drive) noexcept;
    bool buildLayout() noexcept;
    long long layoutHead(PartMan::Device *drive, bool crypto,
        bool addToTree, QStringList *volList = nullptr) noexcept;
    // Helpers
    static QString sizeString(long long size) noexcept;

private:
    bool canChangeDualDrive = false;
    bool eventFilter(QObject *watched, QEvent *event) noexcept;
    // Slots
    void checkDualDrive_toggled(bool checked) noexcept;
    void comboDriveSystem_currentIndexChanged() noexcept;
    void checkEncryptAuto_toggled(bool checked) noexcept;
    void sliderPart_sliderPressed() noexcept;
    void sliderPart_actionTriggered(int action) noexcept;
    void sliderPart_valueChanged(int value) noexcept;
};

// Calculate a percentage without compromising the range of long long.
static inline long long portion(long long range, int percent, long round = -1) noexcept
{
    const bool roundUp = (round > 0);
    if (roundUp) percent = 100 - percent;
    else round = -round;
    long long r = ((range / 100) * percent) + (((range % 100) * percent) / 100);
    if (roundUp) {
        r = ((range-r) + (round-1LL)) / round;
        r *= round;
        if (r < 0 || r > range) return range;
    } else {
        r /= round;
        r *= round;
    }
    return r;
}
static inline int percent(long long portion, long long range, bool roundUp = false) noexcept
{
    if (roundUp) portion = range - portion;
    const int percent = portion / (double)(range / 100.0L);
    return roundUp ? 100-percent : percent;
}
#endif // AUTOPART_H
