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
#include "partman.h"

class Crypto;

namespace ui {

class TuiPartitions : public TuiForm
{
    Q_OBJECT
public:
    TuiPartitions(PartMan &model, Crypto &encryption, QObject *parent);
    void render(int lastRow) override;
    QList<HintLine> footer() const override;
    bool handleControlKey(int key) override;
    void handleMouse(int y, int x, int state) override;
    bool editingText() const override { return tui_partitionEditing || tui_partitionUnlocking; }
    void leave() override;
signals:
    void apply();
private:
    bool applyChoice(PartMan::Device *device, int option);
    void handlePartitionKey(int key);
    PartMan *partman;
    Crypto *crypto;
    enum PartitionColumn {
        PART_COL_SIZE = 0,
        PART_COL_USEFOR = 1,
        PART_COL_LABEL = 2,
        PART_COL_FORMAT = 3
    };
    enum PartitionSizeUnit {
        SIZE_UNIT_MB = 0,
        SIZE_UNIT_GB = 1
    };
    int visibleRows = 12;
    int tui_partitionRow = 0;        // Currently selected row in partition list
    int tui_partitionCol = 0;        // Currently selected column (for editing)
    int tui_partitionScroll = 0;     // Scroll offset for the partition list
    bool tui_partitionEditing = false; // True when editing a cell
    int tui_partitionEditIndex = 0;  // Index in dropdown when editing
    bool tui_partitionEditIsLabel = false;
    bool tui_partitionEditIsSize = false;
    PartitionSizeUnit tui_partitionSizeUnit = SIZE_UNIT_MB;
    QString tui_partitionSizeOriginal;
    QString tui_partitionLabelOriginal;
    qtui::TLineEdit *tui_partitionLabelEdit = nullptr;
    qtui::TLineEdit *tui_partitionSizeEdit = nullptr;
    bool tui_partitionPopupVisible = false;
    int tui_partitionPopupRow = 0;
    int tui_partitionPopupCol = 0;
    int tui_partitionPopupHeight = 0;
    int tui_partitionPopupScroll = 0;
    qtui::TPushButton *tui_buttonPartitionsApply = nullptr;
    int tui_focusPartitions = 0;     // 0 = table, 1 = apply button
    bool tui_partitionUnlocking = false;
    bool tui_unlockFocusPass = true;
    bool tui_unlockAddCrypttab = true;
    PartMan::Device *tui_unlockDevice = nullptr;
    QString tui_unlockError;
    qtui::TLineEdit *tui_unlockPassEdit = nullptr;
};

} // namespace ui
