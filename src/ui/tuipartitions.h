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
    void render() override;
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
