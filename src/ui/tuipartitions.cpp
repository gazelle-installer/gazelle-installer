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
#include "qtui/displaytext.h"
#include <QStandardPaths>
#include <cstdlib>
#include <ncurses.h>
#include <sys/wait.h>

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
        const QString label = qtui::displayLeft(tr("Password:"), COLS / 3);
        mvaddstr(lastRow, 2, label.toUtf8().constData());
        const int editX = 3 + qtui::displayWidth(label);
        password.setPosition(lastRow, editX);
        password.setFocus(passwordFocus);
        password.render();
        if (!passwordFocus) attron(A_REVERSE);
        const int checkX = editX + 26; // The password field occupies 24 columns plus its brackets.
        const QString check = (addToCrypttab ? u"[X] "_s : u"[ ] "_s) + tr("Add to crypttab");
        mvaddstr(lastRow, checkX, qtui::displayLeft(check, COLS - checkX - 1).toUtf8().constData());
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
    case 'r': return true;
    case 'p': return !QStandardPaths::findExecutable(u"cfdisk"_s).isEmpty();
    default: return false;
    }
}

QList<TuiForm::HintLine> TuiPartitions::footer()
{
    const auto *device = parts.item(table.currentIndex());
    if (!errorMessage().isEmpty()) return {{{errorMessage()}}};
    const auto binding = [](QStringView key, const QString &action) {
        //: %1 is a fixed terminal key or key combination. %2 describes its action.
        return tr("%1: %2").arg(key, action);
    };
    const auto sep = u" | "_s;
    if (unlockIndex.isValid()) {
        QList<HintLine> lines{{{binding(u"ENTER", tr("unlock")) + sep + binding(u"TAB", tr("switch focus"))
                                + sep + binding(u"ESC", tr("cancel"))}}};
        if (!unlockError.isEmpty()) lines.append(HintLine{{unlockError}});
        return lines;
    }
    const QString applyCancel = binding(u"ENTER", tr("apply")) + sep + binding(u"ESC", tr("cancel"));
    switch (table.editorKind()) {
    case ItemEditor::Kind::Number:
        if (table.editingSize()) return {{{tr("Type number") + sep + binding(u"G/M", tr("switch units"))
                                          + sep + binding(u"X", u"MAX"_s) + sep + applyCancel}}};
        [[fallthrough]];
    case ItemEditor::Kind::Text: return {{{applyCancel}}};
    case ItemEditor::Kind::Choice: return {{{binding(u"UP/DOWN", tr("select option")) + sep + applyCancel}}};
    case ItemEditor::Kind::None: break;
    }
    HintLine commands{{binding(u"R", tr("reload"))}};
    if (commandAvailable('p', device)) commands.append({sep + binding(u"P", tr("partition manager"))});
    commands.append({sep + binding(u"TAB", tr("focus apply"))});
    if (commandAvailable('u', device)) commands.append({sep + binding(u"U", tr("unlock"))});
    if (commandAvailable('l', device)) commands.append({sep + binding(u"L", tr("lock"))});
    if (commandAvailable('t', device)) commands.append({sep + binding(u"T", tr("crypttab"))});
    return {
        {{binding(u"C", tr("clear drive")), commandAvailable('c', device)},
            {sep + binding(u"A", tr("add partition")), commandAvailable('a', device)},
            {sep + binding(u"D", tr("delete")), commandAvailable('d', device)},
            {sep + binding(u"N", tr("new subvol")), commandAvailable('n', device)},
            {sep + binding(u"S", tr("scan subvols")), commandAvailable('s', device)}},
        commands,
        {{binding(u"UP/DOWN", tr("select")) + sep + binding(u"LEFT/RIGHT", tr("column"))
          + sep + binding(u"ENTER", tr("edit")) + sep + binding(u"SPACE", tr("toggle encrypt"))}}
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
    case 'p': {
        endwin();
        // Replace the shell so the wait status distinguishes a signal from an ordinary exit.
        const int status = std::system("exec cfdisk");
        refresh();
        clearok(stdscr, TRUE);
        if (status == -1 || !WIFEXITED(status) || WEXITSTATUS(status) == 126 || WEXITSTATUS(status) == 127)
            showError({nullptr, tr("Could not run %1.").arg(u"cfdisk"_s), {}});
        [[fallthrough]];
    }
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
