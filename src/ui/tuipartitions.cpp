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

#include <cmath>
#include <cstring>
#include "tuipartitions.h"
#include "crypto.h"
#include "qtui/tpushbutton.h"
#include "qtui/tlineedit.h"
#include <ncurses.h>

using namespace Qt::Literals::StringLiterals;

namespace ui {

TuiPartitions::TuiPartitions(PartMan &model, Crypto &encryption, QObject *parent)
    : TuiForm(model.partitionPage(), parent), partman(&model), crypto(&encryption)
{
    tui_buttonPartitionsApply = new qtui::TPushButton(QCoreApplication::translate("MInstall", "Apply"));
    tui_buttonPartitionsApply->setParent(this);
    tui_buttonPartitionsApply->setPosition(19, 2);
    tui_buttonPartitionsApply->show();
    connect(tui_buttonPartitionsApply, &qtui::TPushButton::clicked, this, &TuiPartitions::apply);
    tui_partitionLabelEdit = new qtui::TLineEdit();
    tui_partitionLabelEdit->setParent(this);
    tui_partitionLabelEdit->setWidth(10);
    tui_partitionSizeEdit = new qtui::TLineEdit();
    tui_partitionSizeEdit->setParent(this);
    tui_partitionSizeEdit->setWidth(8);
    tui_unlockPassEdit = new qtui::TLineEdit();
    tui_unlockPassEdit->setParent(this);
    tui_unlockPassEdit->setWidth(24);
    tui_unlockPassEdit->setEchoMode(qtui::TLineEdit::Password);
}

void TuiPartitions::leave()
{
    TuiForm::leave();
    tui_partitionEditing = tui_partitionUnlocking = false;
    tui_unlockDevice = nullptr;
    tui_unlockPassEdit->setText({});
    tui_unlockError.clear();
}

void TuiPartitions::render()
{
    mvaddstr(1, 2, partman->partitionPage().title.toUtf8().constData());
    // Build device list
    auto devices = partman->editableDevices();

    // Ensure selection is within bounds
    if (tui_partitionRow >= static_cast<int>(devices.size())) {
        tui_partitionRow = devices.empty() ? 0 : static_cast<int>(devices.size()) - 1;
    }

    // Column headers
    const int colDevice = 2;
    const int colSize = 18;
    const int colUseFor = 30;
    const int colLabel = 44;
    const int colFormat = 60;
    const int colEncrypt = 76;

    attron(A_BOLD | A_UNDERLINE);
    const QAbstractItemModel &model = *partman;
    auto header = [&](int x, int column) {
        mvaddstr(3, x, model.headerData(column, Qt::Horizontal).toString().toUtf8().constData());
    };
    header(colDevice, PartMan::COL_DEVICE);
    header(colSize, PartMan::COL_SIZE);
    header(colUseFor, PartMan::COL_USEFOR);
    header(colLabel, PartMan::COL_LABEL);
    header(colFormat, PartMan::COL_FORMAT);
    header(colEncrypt, PartMan::COL_ENCRYPT);
    attroff(A_BOLD | A_UNDERLINE);

    // Calculate visible rows
    const int startRow = 4;
    const int maxVisibleRows = 12;

    // Adjust scroll
    if (tui_partitionRow < tui_partitionScroll) {
        tui_partitionScroll = tui_partitionRow;
    } else if (tui_partitionRow >= tui_partitionScroll + maxVisibleRows) {
        tui_partitionScroll = tui_partitionRow - maxVisibleRows + 1;
    }

    // Render device rows
    for (int i = 0; i < maxVisibleRows && (tui_partitionScroll + i) < static_cast<int>(devices.size()); ++i) {
        int idx = tui_partitionScroll + i;
        PartMan::Device *dev = devices[idx];
        int row = startRow + i;
        bool selected = (idx == tui_partitionRow);

        // Clear the row
        move(row, colDevice);
        clrtoeol();

        // Indentation based on device type
        int indent = 0;
        QString prefix;
        if (dev->type == PartMan::Device::PARTITION || dev->type == PartMan::Device::VIRTUAL) {
            indent = 2;
            prefix = "├─";
        } else if (dev->type == PartMan::Device::SUBVOLUME) {
            indent = 4;
            prefix = "└─";
        }

        // Device name
        QString devName = prefix + dev->name;
        mvprintw(row, colDevice + indent, "%-14s", devName.left(14).toUtf8().constData());

        // Size
        if (dev->size > 0) {
            QString sizeStr;
            if (dev->size >= TB) {
                sizeStr = QString::number(dev->size / (double)TB, 'f', 1) + " TB";
            } else if (dev->size >= GB) {
                sizeStr = QString::number(dev->size / (double)GB, 'f', 1) + " GB";
            } else if (dev->size >= MB) {
                sizeStr = QString::number(dev->size / (double)MB, 'f', 1) + " MB";
            } else {
                sizeStr = QString::number(dev->size / (double)KB, 'f', 0) + " KB";
            }
            if (selected && tui_partitionCol == PART_COL_SIZE) {
                attron(A_REVERSE);
            }
            mvprintw(row, colSize, "%-10s", sizeStr.toUtf8().constData());
            if (selected && tui_partitionCol == PART_COL_SIZE) {
                attroff(A_REVERSE);
            }
        }

        // Use For (mount point)
        if (dev->type != PartMan::Device::DRIVE) {
            QString useFor = dev->usefor.isEmpty() ? "-" : dev->usefor;
            if (selected && tui_partitionCol == PART_COL_USEFOR) {
                attron(A_REVERSE);
            }
            mvprintw(row, colUseFor, "%-12s", useFor.left(12).toUtf8().constData());
            if (selected && tui_partitionCol == PART_COL_USEFOR) {
                attroff(A_REVERSE);
            }
        }

        // Label
        if (dev->type != PartMan::Device::DRIVE) {
            QString label;
            bool editableLabel = (dev->format != "PRESERVE"_L1 && dev->format != "DELETE"_L1)
                && (dev->type == PartMan::Device::SUBVOLUME || !dev->usefor.isEmpty());
            if (editableLabel) {
                label = dev->label;
            } else {
                label = dev->curLabel;
            }
            if (label.isEmpty()) label = "-";
            if (selected && tui_partitionCol == PART_COL_LABEL) {
                attron(A_REVERSE);
            }
            mvprintw(row, colLabel, "%-12s", label.left(12).toUtf8().constData());
            if (selected && tui_partitionCol == PART_COL_LABEL) {
                attroff(A_REVERSE);
            }
        }

        // Format
        {
            QString fmt;
            if (dev->format.isEmpty() && dev->curFormat.isEmpty()) {
                fmt = "-";
            } else if (dev->format.isEmpty()) {
                fmt = dev->curFormat;
            } else {
                fmt = dev->shownFormat(dev->format);
            }
            if (!fmt.isEmpty()) {
                // "Preserve /home (ext4)" doesn't fit the 16-char Format column;
                // drop the parenthetical filesystem name only when it would overflow.
                if (fmt.length() > 16) {
                    const int parenIdx = fmt.indexOf(QStringLiteral(" ("));
                    if (parenIdx >= 0) fmt.truncate(parenIdx);
                }
                if (selected && tui_partitionCol == PART_COL_FORMAT) {
                    attron(A_REVERSE);
                }
                mvprintw(row, colFormat, "%-16s", fmt.left(16).toUtf8().constData());
                if (selected && tui_partitionCol == PART_COL_FORMAT) {
                    attroff(A_REVERSE);
                }
            }
        }

        // Encrypt
        if (dev->type == PartMan::Device::PARTITION && dev->canEncrypt()) {
            mvprintw(row, colEncrypt, "[%c]", dev->encrypt ? 'X' : ' ');
        }

    }

    // Scroll indicators
    if (tui_partitionScroll > 0) {
        mvprintw(startRow - 1, 70, "▲ more");
    }
    if (tui_partitionScroll + maxVisibleRows < static_cast<int>(devices.size())) {
        mvprintw(startRow + maxVisibleRows, 70, "▼ more");
    }

    // Show editing dropdown if in edit mode
    tui_partitionPopupVisible = false;
    if (tui_partitionEditing && tui_partitionRow < static_cast<int>(devices.size())
        && !tui_partitionEditIsLabel && !tui_partitionEditIsSize) {
        PartMan::Device *dev = devices[tui_partitionRow];
        QStringList options;
        int popupCol = (tui_partitionCol == PART_COL_USEFOR) ? colUseFor : colFormat;

        if (tui_partitionCol == PART_COL_USEFOR) {
            options = dev->allowedUsesFor();
            options.prepend(u"-"_s);
        } else {
            options = dev->allowedFormats();
        }

        // Draw popup box
        int popupRow = startRow + (tui_partitionRow - tui_partitionScroll) + 1;
        int popupHeight = qMin(static_cast<int>(options.size()), 8);
        int scrollOffset = 0;

        // Ensure popup doesn't go off screen
        if (popupRow + popupHeight > 16) {
            popupRow = 16 - popupHeight;
        }

        if (options.size() > 8) {
            scrollOffset = qMax(0, tui_partitionEditIndex - 4);
            scrollOffset = qMin(scrollOffset, static_cast<int>(options.size()) - 8);
        }

        tui_partitionPopupVisible = true;
        tui_partitionPopupRow = popupRow;
        tui_partitionPopupCol = popupCol;
        tui_partitionPopupHeight = popupHeight;
        tui_partitionPopupScroll = scrollOffset;

        // Draw popup border and options
        attron(A_REVERSE);
        for (int i = 0; i < popupHeight; ++i) {
            int optIdx = scrollOffset + i;

            if (optIdx < options.size()) {
                bool highlighted = (optIdx == tui_partitionEditIndex);
                if (highlighted) {
                    attroff(A_REVERSE);
                    attron(A_BOLD);
                }
                QString displayOpt = (tui_partitionCol == PART_COL_FORMAT)
                    ? dev->shownFormat(options[optIdx]) : options[optIdx];
                if (tui_partitionCol == PART_COL_FORMAT && displayOpt.length() > 16) {
                    const int parenIdx = displayOpt.indexOf(QStringLiteral(" ("));
                    if (parenIdx >= 0) displayOpt.truncate(parenIdx);
                }
                mvprintw(popupRow + i, popupCol, "%-16s", displayOpt.left(16).toUtf8().constData());
                if (highlighted) {
                    attroff(A_BOLD);
                    attron(A_REVERSE);
                }
            }
        }
        attroff(A_REVERSE);
    }

    const int sizeEditWidth = 8;
    if (tui_partitionEditing && tui_partitionEditIsSize && tui_partitionSizeEdit
        && tui_partitionRow < static_cast<int>(devices.size())) {
        const int editRow = startRow + (tui_partitionRow - tui_partitionScroll);
        tui_partitionSizeEdit->setPosition(editRow, colSize);
        tui_partitionSizeEdit->setWidth(sizeEditWidth);
        tui_partitionSizeEdit->show();
        tui_partitionSizeEdit->setFocus(true);
        tui_partitionSizeEdit->render();
        const char *unitText = (tui_partitionSizeUnit == SIZE_UNIT_GB) ? "GB" : "MB";
        mvprintw(editRow, colSize + sizeEditWidth + 3, "%s", unitText);
    } else if (tui_partitionSizeEdit) {
        tui_partitionSizeEdit->setFocus(false);
        tui_partitionSizeEdit->hide();
    }

    if (tui_partitionEditing && tui_partitionEditIsLabel && tui_partitionLabelEdit
        && tui_partitionRow < static_cast<int>(devices.size())) {
        const int editRow = startRow + (tui_partitionRow - tui_partitionScroll);
        tui_partitionLabelEdit->setPosition(editRow, colLabel);
        tui_partitionLabelEdit->show();
        tui_partitionLabelEdit->setFocus(true);
        tui_partitionLabelEdit->render();
    } else if (tui_partitionLabelEdit) {
        tui_partitionLabelEdit->setFocus(false);
        tui_partitionLabelEdit->hide();
    }

    // Instructions and action keys
    if (tui_partitionUnlocking) {
        move(17, 0); clrtoeol();
        move(18, 0); clrtoeol();
        move(19, 0); clrtoeol();

        mvprintw(17, 2, "Password:");
        if (tui_unlockPassEdit) {
            tui_unlockPassEdit->setPosition(17, 12);
            tui_unlockPassEdit->show();
            tui_unlockPassEdit->setFocus(tui_unlockFocusPass);
            tui_unlockPassEdit->render();
        }
        if (!tui_unlockFocusPass) attron(A_REVERSE);
        mvprintw(17, 38, "[%c] Add to crypttab", tui_unlockAddCrypttab ? 'X' : ' ');
        if (!tui_unlockFocusPass) attroff(A_REVERSE);

        mvprintw(18, 2, "ENTER: unlock | TAB: switch focus | ESC: cancel");

        if (!tui_unlockError.isEmpty()) {
            mvprintw(19, 2, "%s", tui_unlockError.left(74).toUtf8().constData());
        }
    } else {
        if (tui_unlockPassEdit) {
            tui_unlockPassEdit->setFocus(false);
            tui_unlockPassEdit->hide();
        }
        move(19, 0); clrtoeol();

        if (tui_partitionEditing) {
            if (tui_partitionEditIsSize) {
                mvprintw(17, 2, "Type number | G/M: switch units | X: MAX | ENTER: apply | ESC: cancel");
            } else {
                mvprintw(17, 2, "UP/DOWN: select option | ENTER: apply | ESC: cancel");
            }
            move(18, 2); clrtoeol();
            move(19, 2); clrtoeol();
        } else {
            mvprintw(17, 2, "UP/DOWN: select | LEFT/RIGHT: column | ENTER: edit | SPACE: toggle encrypt");

            PartMan::Device *selectedDevice = nullptr;
            if (tui_partitionRow < static_cast<int>(devices.size())) {
                selectedDevice = devices[tui_partitionRow];
            }
            const bool canClear = selectedDevice && selectedDevice->type == PartMan::Device::DRIVE && !selectedDevice->isLocked();
            const bool canAdd = partman->canAdd(selectedDevice);
            const bool canDelete = selectedDevice && selectedDevice->type != PartMan::Device::DRIVE
                && !selectedDevice->flags.oldLayout;
            const bool canNewSubvol = selectedDevice && selectedDevice->isVolume()
                && selectedDevice->finalFormat() == "btrfs"_L1;
            const bool canScanSubvols = canNewSubvol && !selectedDevice->willFormat();
            const bool canUnlock = selectedDevice
                && selectedDevice->type == PartMan::Device::PARTITION
                && selectedDevice->flags.oldLayout
                && selectedDevice->curFormat == "crypto_LUKS"_L1
                && !selectedDevice->mapCount;
            const bool canLock = selectedDevice
                && selectedDevice->type == PartMan::Device::VIRTUAL
                && selectedDevice->flags.volCrypto;
            const bool canCrypttab = selectedDevice
                && (selectedDevice->encrypt
                    || (selectedDevice->flags.oldLayout && selectedDevice->curFormat == "crypto_LUKS"_L1));

            int col = 2;
            int row = 18;
            move(18, 2); clrtoeol();
            move(19, 2); clrtoeol();
            auto printAction = [&](const char *text, bool enabled) {
                if (!enabled) attron(A_DIM);
                mvprintw(row, col, "%s", text);
                if (!enabled) attroff(A_DIM);
                col += static_cast<int>(std::strlen(text));
            };

            printAction("C: clear drive", canClear);
            printAction(" | A: add partition", canAdd);
            printAction(" | D: delete", canDelete);
            printAction(" | N: new subvol", canNewSubvol);
            printAction(" | S: scan subvols", canScanSubvols);
            // Row 19 begins with the [Apply] button (rendered below); start text after it.
            row = 19; col = 12;
            printAction("R: reload", true);
            printAction(" | P: partition manager", true);
            printAction(" | TAB: focus apply", true);
            if (canUnlock) printAction(" | U: unlock", true);
            if (canLock) printAction(" | L: lock", true);
            if (canCrypttab) printAction(" | T: crypttab", true);
        }
    }

    // Render the Apply button last so the action-key footer never overwrites it.
    // Hide it while editing a cell or unlocking, when the footer is replaced.
    if (tui_buttonPartitionsApply && !tui_partitionEditing && !tui_partitionUnlocking) {
        tui_buttonPartitionsApply->setFocus(tui_focusPartitions == 1);
        tui_buttonPartitionsApply->render();
    }
}

bool TuiPartitions::handleControlKey(int key)
{
    // Let the wizard handle Back when there is no editor consuming Backspace.
    if (key == KEY_BACKSPACE && !editingText()) return false;
    handlePartitionKey(key);
    return true;
}

bool TuiPartitions::applyChoice(PartMan::Device *device, int option)
{
    const bool use = tui_partitionCol == PART_COL_USEFOR;
    auto options = use ? device->allowedUsesFor() : device->allowedFormats();
    if (use) options.prepend(QString());
    if (option < 0 || option >= options.size()) return false;
    const auto cell = partman->index(device).siblingAtColumn(use ? PartMan::COL_USEFOR : PartMan::COL_FORMAT);
    return partman->setData(cell, options.at(option));
}

void TuiPartitions::handlePartitionKey(int key)
{
    // Build device list for navigation
    auto devices = partman->editableDevices();

    const int deviceCount = static_cast<int>(devices.size());
    PartMan::Device *selectedDevice = (tui_partitionRow < deviceCount) ? devices[tui_partitionRow] : nullptr;

    if (!tui_partitionUnlocking && (key == '\t' || key == KEY_BTAB)) {
        tui_focusPartitions = (tui_focusPartitions + 1) % 2;
        if (tui_buttonPartitionsApply) {
            tui_buttonPartitionsApply->setFocus(tui_focusPartitions == 1);
        }
    } else if (tui_focusPartitions == 1 && tui_buttonPartitionsApply) {
        if (tui_buttonPartitionsApply->handleKey(key)) {
            // apply handled by button click signal
        }
    } else if (tui_partitionUnlocking) {
        if (key == 27) { // ESC
            tui_partitionUnlocking = false;
            tui_unlockDevice = nullptr;
            tui_unlockError.clear();
        } else if (key == '\t') {
            tui_unlockFocusPass = !tui_unlockFocusPass;
        } else if (key == ' ' && !tui_unlockFocusPass) {
            tui_unlockAddCrypttab = !tui_unlockAddCrypttab;
        } else if (key == '\n' || key == KEY_ENTER) {
            if (tui_unlockFocusPass) {
                if (!tui_unlockPassEdit || tui_unlockPassEdit->text().isEmpty()) {
                    beep();
                } else if (tui_unlockDevice && crypto && partman) {
                    const QByteArray password = tui_unlockPassEdit->text().toUtf8();
                    if (crypto->open(tui_unlockDevice, password)) {
                        tui_unlockDevice->usefor.clear();
                        tui_unlockDevice->addToCrypttab = tui_unlockAddCrypttab;
                        partman->scanVirtualDevices(true);
                        tui_partitionUnlocking = false;
                        tui_unlockDevice = nullptr;
                        tui_unlockError.clear();
                    } else {
                        tui_unlockError = tr("Could not unlock device. Incorrect password?");
                    }
                }
            } else {
                tui_unlockAddCrypttab = !tui_unlockAddCrypttab;
            }
        } else if (tui_unlockFocusPass && tui_unlockPassEdit) {
            tui_unlockPassEdit->handleKey(key);
        }
    } else if (tui_partitionEditing && selectedDevice) {
        // Handle editing navigation first so arrows don't move the row
        if (tui_partitionEditIsSize) {
            auto formatSizeValue = [](double value) -> QString {
                double rounded = std::round(value * 10.0) / 10.0;
                if (std::fabs(rounded - std::round(rounded)) < 0.05) {
                    return QString::number(static_cast<long long>(std::llround(rounded)));
                }
                return QString::number(rounded, 'f', 1);
            };

            if (key == KEY_BACKSPACE || key == 127 || key == 8) {
                if (tui_partitionSizeEdit) {
                    tui_partitionSizeEdit->handleKey(key);
                }
            } else if (key == 'x' || key == 'X') {
                if (tui_partitionSizeEdit) {
                    tui_partitionSizeEdit->setText("MAX");
                }
            } else if (key == 'g' || key == 'G' || key == 'm' || key == 'M') {
                const bool toGb = (key == 'g' || key == 'G');
                if (tui_partitionSizeEdit) {
                    QString text = tui_partitionSizeEdit->text().trimmed();
                    if (!text.compare("MAX"_L1, Qt::CaseInsensitive)) {
                        tui_partitionSizeUnit = toGb ? SIZE_UNIT_GB : SIZE_UNIT_MB;
                        return;
                    }
                    text = text.replace("MB"_L1, ""_L1, Qt::CaseInsensitive)
                               .replace("GB"_L1, ""_L1, Qt::CaseInsensitive)
                               .replace(" "_L1, ""_L1)
                               .trimmed();
                    bool ok = false;
                    double value = text.toDouble(&ok);
                    if (ok) {
                        if (toGb && tui_partitionSizeUnit == SIZE_UNIT_MB) {
                            value = value / 1024.0;
                        } else if (!toGb && tui_partitionSizeUnit == SIZE_UNIT_GB) {
                            value = value * 1024.0;
                        }
                        tui_partitionSizeUnit = toGb ? SIZE_UNIT_GB : SIZE_UNIT_MB;
                        tui_partitionSizeEdit->setText(formatSizeValue(value));
                    } else {
                        tui_partitionSizeUnit = toGb ? SIZE_UNIT_GB : SIZE_UNIT_MB;
                    }
                }
            } else if (key == 27) { // ESC
                tui_partitionEditing = false;
                tui_partitionEditIsSize = false;
                if (tui_partitionSizeEdit) {
                    tui_partitionSizeEdit->setText(tui_partitionSizeOriginal);
                }
            } else if (key == '\n' || key == KEY_ENTER) {
                if (!partman || !selectedDevice) {
                    beep();
                    tui_partitionEditing = false;
                    tui_partitionEditIsSize = false;
                    return;
                }
                if (tui_partitionSizeEdit) {
                    QString text = tui_partitionSizeEdit->text().trimmed();
                    double sizeMb = -1.0;
                    if (text.compare("MAX"_L1, Qt::CaseInsensitive) == 0) {
                        sizeMb = 0.0;
                    } else {
                        QString work = text;
                        QChar suffix;
                        work.replace(" "_L1, ""_L1);
                        if (work.endsWith("MB"_L1, Qt::CaseInsensitive)) {
                            suffix = 'M';
                            work.chop(2);
                        } else if (work.endsWith("GB"_L1, Qt::CaseInsensitive)) {
                            suffix = 'G';
                            work.chop(2);
                        } else if (!work.isEmpty()) {
                            suffix = work.at(work.size() - 1);
                            if (suffix.isLetter()) {
                                work.chop(1);
                            }
                        }
                        bool ok = false;
                        double value = work.toDouble(&ok);
                        if (ok) {
                            PartitionSizeUnit unit = tui_partitionSizeUnit;
                            if (suffix == 'g' || suffix == 'G') unit = SIZE_UNIT_GB;
                            else if (suffix == 'm' || suffix == 'M') unit = SIZE_UNIT_MB;
                            sizeMb = (unit == SIZE_UNIT_GB) ? (value * 1024.0) : value;
                        }
                    }
                    if (sizeMb >= 0.0) {
                        const double maxMb = double(qMax(0LL, selectedDevice->driveFreeSpace())) / MB;
                        const long long mb = sizeMb >= maxMb ? 0 : std::llround(sizeMb);
                        const auto cell = partman->index(selectedDevice).siblingAtColumn(PartMan::COL_SIZE);
                        if (!partman->setData(cell, mb)) { beep(); return; }
                        tui_partitionEditing = false;
                        tui_partitionEditIsSize = false;
                        tui_partitionCol = PART_COL_USEFOR;
                    } else {
                        beep();
                    }
                }
            } else if (tui_partitionSizeEdit) {
                if ((key >= '0' && key <= '9') || key == '.' || key == ',') {
                    if (key == ',') {
                        key = '.';
                    }
                    tui_partitionSizeEdit->handleKey(key);
                } else {
                    beep();
                }
            }
        } else if (tui_partitionEditIsLabel) {
            if (key == KEY_BACKSPACE || key == 127 || key == 8) {
                if (tui_partitionLabelEdit) {
                    tui_partitionLabelEdit->handleKey(key);
                }
            } else if (key == 27) { // ESC
                tui_partitionEditing = false;
                tui_partitionEditIsLabel = false;
                if (tui_partitionLabelEdit) {
                    tui_partitionLabelEdit->setText(tui_partitionLabelOriginal);
                }
            } else if (key == '\n' || key == KEY_ENTER) {
                if (tui_partitionLabelEdit) {
                    const auto cell = partman->index(selectedDevice).siblingAtColumn(PartMan::COL_LABEL);
                    partman->setData(cell, tui_partitionLabelEdit->text());
                }
                tui_partitionEditing = false;
                tui_partitionEditIsLabel = false;
            } else if (tui_partitionLabelEdit) {
                tui_partitionLabelEdit->handleKey(key);
            }
        } else {
            if (key == KEY_UP && tui_partitionEditIndex > 0) {
                tui_partitionEditIndex--;
            } else if (key == KEY_DOWN) {
                QStringList options;
                if (tui_partitionCol == PART_COL_USEFOR) {
                    options = selectedDevice->allowedUsesFor();
                    options.prepend(u"-"_s);
                } else {
                    options = selectedDevice->allowedFormats();
                }
                if (tui_partitionEditIndex < options.size() - 1) {
                    tui_partitionEditIndex++;
                }
            } else if (key == KEY_LEFT || key == KEY_RIGHT) {
                if (selectedDevice->type != PartMan::Device::DRIVE) {
                    int nextCol = (key == KEY_LEFT) ? PART_COL_USEFOR : PART_COL_FORMAT;
                    if (nextCol != tui_partitionCol) {
                        tui_partitionCol = nextCol;
                        if (tui_partitionCol == PART_COL_USEFOR) {
                            QStringList uses = selectedDevice->allowedUsesFor();
                            uses.prepend(u"-"_s);
                            if (selectedDevice->usefor.isEmpty()) {
                                tui_partitionEditIndex = 0;
                            } else {
                                tui_partitionEditIndex = uses.indexOf(selectedDevice->usefor);
                                if (tui_partitionEditIndex < 0) tui_partitionEditIndex = 0;
                            }
                        } else if (tui_partitionCol == PART_COL_FORMAT) {
                            QStringList formats = selectedDevice->allowedFormats();
                            QString curFmt = selectedDevice->format.isEmpty() ? selectedDevice->curFormat : selectedDevice->format;
                            tui_partitionEditIndex = formats.indexOf(curFmt);
                            if (tui_partitionEditIndex < 0) tui_partitionEditIndex = 0;
                        }
                    }
                }
            } else if (key == 27) { // ESC
                tui_partitionEditing = false;
                tui_partitionEditIsLabel = false;
                tui_partitionEditIsSize = false;
            } else if (key == '\n' || key == KEY_ENTER) {
                applyChoice(selectedDevice, tui_partitionEditIndex);
                tui_partitionEditing = false;
                tui_partitionEditIsLabel = false;
                tui_partitionEditIsSize = false;
            }
        }
    } else if (key == KEY_UP && tui_partitionRow > 0) {
        tui_partitionRow--;
        tui_partitionEditing = false;
        tui_partitionEditIsLabel = false;
        tui_partitionEditIsSize = false;
        tui_focusPartitions = 0;
        if (tui_partitionRow < deviceCount) selectedDevice = devices[tui_partitionRow];
        if (selectedDevice && selectedDevice->type == PartMan::Device::DRIVE
            && tui_partitionCol > PART_COL_SIZE && tui_partitionCol < PART_COL_FORMAT) {
            tui_partitionCol = PART_COL_FORMAT;
        }
    } else if (key == KEY_DOWN && tui_partitionRow < deviceCount - 1) {
        tui_partitionRow++;
        tui_partitionEditing = false;
        tui_partitionEditIsLabel = false;
        tui_partitionEditIsSize = false;
        tui_focusPartitions = 0;
        if (tui_partitionRow < deviceCount) selectedDevice = devices[tui_partitionRow];
        if (selectedDevice && selectedDevice->type == PartMan::Device::DRIVE
            && tui_partitionCol > PART_COL_SIZE && tui_partitionCol < PART_COL_FORMAT) {
            tui_partitionCol = PART_COL_FORMAT;
        }
    } else if (key == KEY_LEFT) {
        if (selectedDevice && selectedDevice->type == PartMan::Device::DRIVE) {
            if (tui_partitionCol >= PART_COL_FORMAT) tui_partitionCol = PART_COL_SIZE;
        } else if (tui_partitionCol > 0) {
            tui_partitionCol--;
        }
        tui_focusPartitions = 0;
        tui_partitionEditIsLabel = false;
        tui_partitionEditIsSize = false;
    } else if (key == KEY_RIGHT) {
        if (selectedDevice && selectedDevice->type == PartMan::Device::DRIVE) {
            if (tui_partitionCol <= PART_COL_SIZE) tui_partitionCol = PART_COL_FORMAT;
        } else if (tui_partitionCol < PART_COL_FORMAT) {
            tui_partitionCol++;
        }
        tui_focusPartitions = 0;
        tui_partitionEditIsLabel = false;
        tui_partitionEditIsSize = false;
    } else if (key == ' ' && selectedDevice) {
        // Toggle encrypt for partitions
        if (selectedDevice->type == PartMan::Device::PARTITION && selectedDevice->canEncrypt()) {
            const auto cell = partman->index(selectedDevice).siblingAtColumn(PartMan::COL_ENCRYPT);
            partman->setData(cell, selectedDevice->encrypt ? Qt::Unchecked : Qt::Checked, Qt::CheckStateRole);
        }
    } else if ((key == '\n' || key == KEY_ENTER) && selectedDevice) {
        if (selectedDevice->type != PartMan::Device::DRIVE) {
            if (!tui_partitionEditing) {
                // Start editing - get current options
                if (tui_partitionCol == PART_COL_SIZE) {
                    if (selectedDevice->type == PartMan::Device::PARTITION && !selectedDevice->flags.oldLayout
                        && tui_partitionSizeEdit) {
                        tui_partitionEditing = true;
                        tui_partitionEditIsLabel = false;
                        tui_partitionEditIsSize = true;
                        double sizeMb = static_cast<double>(selectedDevice->size) / MB;
                        auto formatSizeValue = [](double value) -> QString {
                            double rounded = std::round(value * 10.0) / 10.0;
                            if (std::fabs(rounded - std::round(rounded)) < 0.05) {
                                return QString::number(static_cast<long long>(std::llround(rounded)));
                            }
                            return QString::number(rounded, 'f', 1);
                        };
                        if (sizeMb >= 1024.0) {
                            tui_partitionSizeUnit = SIZE_UNIT_GB;
                            tui_partitionSizeOriginal = formatSizeValue(sizeMb / 1024.0);
                        } else {
                            tui_partitionSizeUnit = SIZE_UNIT_MB;
                            tui_partitionSizeOriginal = formatSizeValue(sizeMb);
                        }
                        tui_partitionSizeEdit->setText(tui_partitionSizeOriginal);
                    }
                } else if (tui_partitionCol == PART_COL_LABEL) {
                    bool editableLabel = (selectedDevice->format != "PRESERVE"_L1 && selectedDevice->format != "DELETE"_L1)
                        && (selectedDevice->type == PartMan::Device::SUBVOLUME || !selectedDevice->usefor.isEmpty());
                    if (editableLabel && tui_partitionLabelEdit) {
                        tui_partitionEditing = true;
                        tui_partitionEditIsLabel = true;
                        tui_partitionLabelOriginal = selectedDevice->label;
                        tui_partitionLabelEdit->setText(selectedDevice->label);
                    }
                } else {
                    tui_partitionEditing = true;
                    tui_partitionEditIsLabel = false;
                    tui_partitionEditIsSize = false;
                    tui_partitionEditIndex = 0;
                    if (tui_partitionCol == PART_COL_USEFOR) {
                        // Use For column - find current index ("-" at index 0 for empty)
                        QStringList uses = selectedDevice->allowedUsesFor();
                        uses.prepend(u"-"_s);
                        if (selectedDevice->usefor.isEmpty()) {
                            tui_partitionEditIndex = 0;
                        } else {
                            tui_partitionEditIndex = uses.indexOf(selectedDevice->usefor);
                            if (tui_partitionEditIndex < 0) tui_partitionEditIndex = 0;
                        }
                    } else if (tui_partitionCol == PART_COL_FORMAT) {
                        // Format column - find current index
                        QStringList formats = selectedDevice->allowedFormats();
                        QString curFmt = selectedDevice->format.isEmpty() ? selectedDevice->curFormat : selectedDevice->format;
                        tui_partitionEditIndex = formats.indexOf(curFmt);
                        if (tui_partitionEditIndex < 0) tui_partitionEditIndex = 0;
                    }
                }
            }
        } else if (tui_partitionCol == PART_COL_FORMAT
            && selectedDevice->allowedFormats().size() > 1) {
            // Edit partition table type for cleared drives
            tui_partitionEditing = true;
            tui_partitionEditIsLabel = false;
            tui_partitionEditIsSize = false;
            QStringList formats = selectedDevice->allowedFormats();
            tui_partitionEditIndex = formats.indexOf(selectedDevice->format);
            if (tui_partitionEditIndex < 0) tui_partitionEditIndex = 0;
        } else {
            // For drives, try to proceed to next page
            emit apply();
        }
    } else if (key == 'c' || key == 'C') {
        // Clear drive
        if (selectedDevice && selectedDevice->type == PartMan::Device::DRIVE) {
            partman->clearDrive(selectedDevice);
        }
    } else if (key == 'a' || key == 'A') {
        // Add partition
        if (selectedDevice) {
            partman->addDevice(selectedDevice);
        }
    } else if (key == 'd' || key == 'D') {
        // Delete partition
        if (selectedDevice && selectedDevice->type != PartMan::Device::DRIVE) {
            if (!partman || !partman->removeDevice(selectedDevice)) {
                beep();
            }
        } else {
            beep();
        }
    } else if (key == 'n' || key == 'N') {
        // New btrfs subvolume
        if (selectedDevice && partman
            && selectedDevice->isVolume()
            && selectedDevice->finalFormat() == "btrfs"_L1) {
            if (auto *newSel = partman->newSubvolume(selectedDevice)) {
                devices = partman->editableDevices();
                for (int i = 0; i < static_cast<int>(devices.size()); ++i) {
                    if (devices[i] == newSel) {
                        tui_partitionRow = i;
                        break;
                    }
                }
                tui_partitionCol = PART_COL_USEFOR;
                tui_partitionEditing = false;
                tui_partitionEditIsLabel = false;
                tui_focusPartitions = 0;
            } else {
                beep();
            }
        } else {
            beep();
        }
    } else if (key == 's' || key == 'S') {
        // Scan btrfs subvolumes
        if (selectedDevice && partman
            && selectedDevice->isVolume()
            && selectedDevice->finalFormat() == "btrfs"_L1
            && !selectedDevice->willFormat()) {
            if (!partman->scanSubvolumesFor(selectedDevice)) {
                beep();
            }
        } else {
            beep();
        }
    } else if (key == 'r' || key == 'R') {
        // Reload
        partman->scan();
        tui_partitionRow = 0;
    } else if (key == 'p' || key == 'P') {
        // Launch partition manager
        endwin();
        int result = system("cfdisk");
        (void)result;
        refresh();
        clear();
        partman->scan();
        tui_partitionRow = 0;
    } else if (key == 'u' || key == 'U') {
        // Unlock LUKS partition
        if (selectedDevice
            && selectedDevice->type == PartMan::Device::PARTITION
            && selectedDevice->flags.oldLayout
            && selectedDevice->curFormat == "crypto_LUKS"_L1
            && !selectedDevice->mapCount) {
            tui_partitionUnlocking = true;
            tui_partitionEditing = false;
            tui_unlockDevice = selectedDevice;
            tui_unlockAddCrypttab = true;
            tui_unlockFocusPass = true;
            tui_unlockError.clear();
            if (tui_unlockPassEdit) tui_unlockPassEdit->setText(QString());
        } else {
            beep();
        }
    } else if (key == 'l' || key == 'L') {
        // Lock LUKS virtual volume
        if (selectedDevice
            && selectedDevice->type == PartMan::Device::VIRTUAL
            && selectedDevice->flags.volCrypto
            && crypto && partman) {
            if (!crypto->close(selectedDevice)) {
                beep();
            }
            partman->scanVirtualDevices(true);
        } else {
            beep();
        }
    } else if (key == 't' || key == 'T') {
        // Toggle add-to-crypttab for LUKS partition
        if (selectedDevice
            && (selectedDevice->encrypt
                || (selectedDevice->flags.oldLayout
                    && selectedDevice->curFormat == "crypto_LUKS"_L1))) {
            selectedDevice->addToCrypttab = !selectedDevice->addToCrypttab;
        } else {
            beep();
        }
    }

}

void TuiPartitions::handleMouse(int mouseY, int mouseX, int mouseState)
{
    const int startRow = 4;
    const int maxVisibleRows = 12;
    const int colSize = 18;
    const int colUseFor = 30;
    const int colLabel = 44;
    const int colFormat = 60;
    const int colEncrypt = 72;

    auto devices = partman->editableDevices();

    if (tui_partitionEditing && tui_partitionPopupVisible && !tui_partitionEditIsLabel && !tui_partitionEditIsSize) {
        const int popupWidth = 14;
        if (mouseY >= tui_partitionPopupRow && mouseY < tui_partitionPopupRow + tui_partitionPopupHeight
            && mouseX >= tui_partitionPopupCol && mouseX < tui_partitionPopupCol + popupWidth) {
            int optIdx = tui_partitionPopupScroll + (mouseY - tui_partitionPopupRow);
            if (optIdx >= 0) {
                PartMan::Device *selectedDevice = (tui_partitionRow < static_cast<int>(devices.size()))
                    ? devices[tui_partitionRow]
                    : nullptr;
                if (selectedDevice) {
                    if (applyChoice(selectedDevice, optIdx)) {
                        tui_partitionEditing = false;
                        tui_partitionEditIsLabel = false;
                        tui_partitionEditIsSize = false;
                    }
                }
            }
            return;
        }
    }

    if (tui_buttonPartitionsApply && !editingText()) {
        if (tui_buttonPartitionsApply->handleMouse(mouseY, mouseX)) {
            tui_focusPartitions = 1;
            tui_buttonPartitionsApply->setFocus(true);
            return;
        }
    }

    if (mouseY >= startRow && mouseY < startRow + maxVisibleRows) {
        int idx = tui_partitionScroll + (mouseY - startRow);
        if (idx >= 0 && idx < static_cast<int>(devices.size())) {
            tui_partitionRow = idx;
            tui_partitionEditing = false;
            tui_partitionEditIsLabel = false;
            tui_partitionEditIsSize = false;
            tui_focusPartitions = 0;
            if (mouseX >= colSize && mouseX < colUseFor) {
                tui_partitionCol = PART_COL_SIZE;
            } else if (mouseX >= colUseFor && mouseX < colLabel) {
                tui_partitionCol = PART_COL_USEFOR;
            } else if (mouseX >= colLabel && mouseX < colFormat) {
                tui_partitionCol = PART_COL_LABEL;
            } else if (mouseX >= colFormat && mouseX < colEncrypt) {
                tui_partitionCol = PART_COL_FORMAT;
            }

            if (mouseState & BUTTON1_DOUBLE_CLICKED) {
                PartMan::Device *selectedDevice = devices[idx];
                if (selectedDevice->type != PartMan::Device::DRIVE) {
                    if (tui_partitionCol == PART_COL_SIZE) {
                        if (selectedDevice->type == PartMan::Device::PARTITION && !selectedDevice->flags.oldLayout
                            && tui_partitionSizeEdit) {
                            tui_partitionEditing = true;
                            tui_partitionEditIsLabel = false;
                            tui_partitionEditIsSize = true;
                            tui_partitionSizeOriginal = QString::number(selectedDevice->size / MB);
                            tui_partitionSizeEdit->setText(tui_partitionSizeOriginal);
                        }
                    } else if (tui_partitionCol == PART_COL_LABEL) {
                        bool editableLabel = (selectedDevice->format != "PRESERVE"_L1 && selectedDevice->format != "DELETE"_L1)
                            && (selectedDevice->type == PartMan::Device::SUBVOLUME || !selectedDevice->usefor.isEmpty());
                        if (editableLabel && tui_partitionLabelEdit) {
                            tui_partitionEditing = true;
                            tui_partitionEditIsLabel = true;
                            tui_partitionLabelOriginal = selectedDevice->label;
                            tui_partitionLabelEdit->setText(selectedDevice->label);
                        }
                    } else {
                        tui_partitionEditing = true;
                        tui_partitionEditIsLabel = false;
                        tui_partitionEditIsSize = false;
                        tui_partitionEditIndex = 0;
                        if (tui_partitionCol == PART_COL_USEFOR) {
                            QStringList uses = selectedDevice->allowedUsesFor();
                            tui_partitionEditIndex = uses.indexOf(selectedDevice->usefor);
                            if (tui_partitionEditIndex < 0) tui_partitionEditIndex = 0;
                        } else if (tui_partitionCol == PART_COL_FORMAT) {
                            QStringList formats = selectedDevice->allowedFormats();
                            QString curFmt = selectedDevice->format.isEmpty() ? selectedDevice->curFormat : selectedDevice->format;
                            tui_partitionEditIndex = formats.indexOf(curFmt);
                            if (tui_partitionEditIndex < 0) tui_partitionEditIndex = 0;
                        }
                    }
                } else {
                    emit apply();
                }
            }
        }
    }
}

} // namespace ui
