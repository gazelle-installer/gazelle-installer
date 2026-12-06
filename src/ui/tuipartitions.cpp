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

#include "tuipartitions.h"
#include "crypto.h"
#include <cstdlib>
#include <ncurses.h>

using namespace Qt::Literals::StringLiterals;

namespace ui {

TuiPartitions::TuiPartitions(PartMan &model, Crypto &encryption, QObject *parent)
    : TuiForm(model.partitionPage(), parent), parts(model), crypto(encryption),
      table(model, {PartMan::COL_DEVICE, PartMan::COL_SIZE, PartMan::COL_USEFOR, PartMan::COL_LABEL,
                    PartMan::COL_FORMAT, PartMan::COL_ENCRYPT},
            [&model](const QModelIndex &index) { return model.listedInTable(index); }),
      applyButton(QCoreApplication::translate("MInstall", "Apply"))
{
    table.setCurrentColumn(PartMan::COL_SIZE);
    password.setWidth(24);
    password.setEchoMode(qtui::TLineEdit::Password);
    connect(&applyButton, &qtui::TPushButton::clicked, this, &TuiPartitions::apply);
    connect(&table, &TuiTreeTable::repaintRequested, this, &TuiForm::repaintRequested);
    connect(&table, &TuiTreeTable::committed, this, [this](const QModelIndex &index) {
        if (index.column() == PartMan::COL_SIZE) table.select(index.siblingAtColumn(PartMan::COL_USEFOR));
    });
    connect(&table, &TuiTreeTable::activated, this, [this](const QModelIndex &index) {
        if (parts.item(index)->type == PartMan::Device::DRIVE) emit apply();
    });
}

void TuiPartitions::endUnlock()
{
    unlockIndex = QModelIndex();
    password.clear();
    password.hide();
    unlockError.clear();
}

void TuiPartitions::leave()
{
    TuiForm::leave();
    table.cancelEdit();
    endUnlock();
}

bool TuiPartitions::editingText() const
{
    return unlockIndex.isValid() || table.editorKind() != ItemEditor::Kind::None;
}

void TuiPartitions::render(int lastRow)
{
    const int top = 3;
    const QRect body(2, top, qMax(0, COLS - 3), qMax(0, lastRow - top - 1));
    table.render(body);
    if (unlockIndex.isValid()) {
        applyButton.hide();
        mvaddstr(lastRow, 2, "Password:");
        password.setPosition(lastRow, 12);
        password.setFocus(passwordFocus);
        password.render();
        if (!passwordFocus) attron(A_REVERSE);
        mvprintw(lastRow, 38, "[%c] Add to crypttab", addToCrypttab ? 'X' : ' ');
        if (!passwordFocus) attroff(A_REVERSE);
    } else if (table.editorKind() == ItemEditor::Kind::None) {
        if (password.isVisible()) endUnlock();
        applyButton.setPosition(lastRow, 2);
        applyButton.setFocus(focusApply);
        applyButton.show();
        applyButton.render();
    } else {
        applyButton.hide();
    }
}

bool TuiPartitions::commandAvailable(int key, const PartMan::Device *device) const
{
    using Device = PartMan::Device;
    switch (key) {
    case 'c': return device && device->type == Device::DRIVE && !device->isLocked();
    case 'a': return parts.canAdd(device);
    case 'd': return device && device->type != Device::DRIVE && !device->flags.oldLayout;
    case 'n': return device && device->isVolume() && device->finalFormat() == "btrfs"_L1;
    case 's': return commandAvailable('n', device) && !device->willFormat();
    case 'u': return device && device->type == Device::PARTITION && device->flags.oldLayout
                    && device->curFormat == "crypto_LUKS"_L1 && !device->mapCount;
    case 'l': return device && device->type == Device::VIRTUAL && device->flags.volCrypto;
    case 't': return device && (device->encrypt || (device->flags.oldLayout && device->curFormat == "crypto_LUKS"_L1));
    case 'r':
    case 'p': return true;
    default: return false;
    }
}

QList<TuiForm::HintLine> TuiPartitions::footer()
{
    const auto *device = parts.item(table.currentIndex());
    if (!errorMessage().isEmpty()) return {{{errorMessage()}}};
    if (unlockIndex.isValid()) {
        QList<HintLine> lines{{{u"ENTER: unlock | TAB: switch focus | ESC: cancel"_s}}};
        if (!unlockError.isEmpty()) lines.append(HintLine{{unlockError}});
        return lines;
    }
    switch (table.editorKind()) {
    case ItemEditor::Kind::Number:
        if (table.editingSize()) return {{{u"Type number | G/M: switch units | X: MAX | ENTER: apply | ESC: cancel"_s}}};
        [[fallthrough]];
    case ItemEditor::Kind::Text: return {{{u"ENTER: apply | ESC: cancel"_s}}};
    case ItemEditor::Kind::Choice: return {{{u"UP/DOWN: select option | ENTER: apply | ESC: cancel"_s}}};
    case ItemEditor::Kind::None: break;
    }
    HintLine commands{{u"R: reload | P: partition manager | TAB: focus apply"_s}};
    if (commandAvailable('u', device)) commands.append({u" | U: unlock"_s});
    if (commandAvailable('l', device)) commands.append({u" | L: lock"_s});
    if (commandAvailable('t', device)) commands.append({u" | T: crypttab"_s});
    return {
        {{u"C: clear drive"_s, commandAvailable('c', device)}, {u" | A: add partition"_s, commandAvailable('a', device)},
            {u" | D: delete"_s, commandAvailable('d', device)}, {u" | N: new subvol"_s, commandAvailable('n', device)},
            {u" | S: scan subvols"_s, commandAvailable('s', device)}},
        commands,
        {{u"UP/DOWN: select | LEFT/RIGHT: column | ENTER: edit | SPACE: toggle encrypt"_s}}
    };
}

void TuiPartitions::unlockKey(int key)
{
    if (key == 27) endUnlock();
    else if (key == '\t') passwordFocus = !passwordFocus;
    else if ((key == ' ' || key == '\n' || key == KEY_ENTER) && !passwordFocus) addToCrypttab = !addToCrypttab;
    else if (key == '\n' || key == KEY_ENTER) {
        auto *device = parts.item(unlockIndex);
        if (!device || password.text().isEmpty()) { beep(); return; }
        if (crypto.open(device, password.text().toUtf8())) {
            device->usefor.clear();
            device->addToCrypttab = addToCrypttab;
            parts.scanVirtualDevices(true);
            endUnlock();
        } else unlockError = tr("Could not unlock device. Incorrect password?");
    } else if (passwordFocus) password.handleKey(key);
}

void TuiPartitions::runCommand(int key, PartMan::Device *device)
{
    switch (key) {
    case 'c': parts.clearDrive(device); break;
    case 'a': parts.addDevice(device); break;
    case 'd': if (!parts.removeDevice(device)) beep(); break;
    case 'n':
        if (auto *subvolume = parts.newSubvolume(device)) table.select(parts.index(subvolume).siblingAtColumn(PartMan::COL_USEFOR));
        else beep();
        break;
    case 's': if (!parts.scanSubvolumesFor(device)) beep(); break;
    case 'p':
        endwin();
        std::system("cfdisk");
        refresh();
        clearok(stdscr, TRUE);
        [[fallthrough]];
    case 'r':
        parts.scan();
        table.handleKey(KEY_HOME);
        break;
    case 'u':
        unlockIndex = parts.index(device);
        unlockError.clear();
        passwordFocus = addToCrypttab = true;
        password.clear();
        password.show();
        break;
    case 'l':
        if (!crypto.close(device)) beep();
        parts.scanVirtualDevices(true);
        break;
    case 't': device->addToCrypttab = !device->addToCrypttab; break;
    }
}

bool TuiPartitions::handleControlKey(int key)
{
    if (key == KEY_BACKSPACE && !editingText()) return false;
    clearError();
    if (unlockIndex.isValid()) unlockKey(key);
    else if (table.editorKind() != ItemEditor::Kind::None) table.handleKey(key);
    else if (key == '\t' || key == KEY_BTAB) focusApply = !focusApply;
    else if (focusApply) applyButton.handleKey(key);
    else if (!table.handleKey(key)) {
        const auto index = table.currentIndex();
        // Keep the row-wide Space shortcut as well as toggling a focused checkbox.
        if (key == ' ') table.toggle(index.siblingAtColumn(PartMan::COL_ENCRYPT));
        else {
            const int command = key >= 'A' && key <= 'Z' ? key + ('a' - 'A') : key;
            auto *device = parts.item(index);
            if (commandAvailable(command, device)) runCommand(command, device);
            else if (command == 'd' || command == 'n' || command == 's' || command == 'u' || command == 'l' || command == 't') beep();
        }
    }
    return true;
}

void TuiPartitions::handleMouse(int y, int x, int state)
{
    if (unlockIndex.isValid()) return;
    if (!editingText() && applyButton.handleMouse(y, x)) { focusApply = true; return; }
    if (table.handleMouse(y, x, state)) focusApply = false;
}

} // namespace ui
