/****************************************************************************
 *  Copyright (C) 2003-2010 by Warren Woodford
 *  Heavily edited, with permision, by anticapitalista for antiX 2011-2014.
 *  Heavily revised by dolphin oracle, adrian, and anticaptialista 2018.
 *  Major GUI update and user experience improvements by AK-47 2019.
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
 ****************************************************************************/

#pragma once

#include "tuiform.h"
#include "tuitreetable.h"
#include "qtui/tpushbutton.h"
#include "partman.h"

class Crypto;

namespace ui {

class TuiPartitions : public TuiForm
{
    Q_OBJECT
public:
    TuiPartitions(PartMan &model, Crypto &encryption, QObject *parent);
    void render(int lastRow) override;
    QList<HintLine> footer() override;
    bool handleControlKey(int key) override;
    void handleMouse(int y, int x, int state) override;
    bool editingText() const override;
    void leave() override;

signals:
    void apply();

private:
    PartMan &parts;
    Crypto &crypto;
    TuiTreeTable table;
    qtui::TPushButton applyButton;
    bool focusApply = false;
    QPersistentModelIndex unlockIndex;
    qtui::TLineEdit password;
    bool passwordFocus = true, addToCrypttab = true;
    QString unlockError;
    bool commandAvailable(int key, const PartMan::Device *device) const;
    void runCommand(int key, PartMan::Device *device);
    void unlockKey(int key);
    void endUnlock();
};

} // namespace ui
