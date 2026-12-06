#include <QCoreApplication>
#include "qtui/tcheckbox.h"
#include "qtui/tlineedit.h"
#include "qtui/tradiobutton.h"
#include "tuiform.h"
#include "choicebinding.h"
#include "qtui/tcombobox.h"
#include "qtui/tpushbutton.h"
#include <ncurses.h>

namespace ui {

TuiForm::TuiForm(const FormPage &page, QObject *parent)
    : QObject(parent), title(page.title), emptyMessage(page.emptyMessage), introduction(page.introduction)
{
    int line = 0;
    for (FormField *field : page.fields) {
        if (!field->visible) continue;
        if (!field->dropdown && !field->choices.isEmpty()) {
            ++line; // Leave room for the question above the first option.
            for (int i = 0; i < field->choices.size(); ++i) {
                Row row{field, line++, i == 0};
                row.choice = i;
                row.radio = new qtui::TRadioButton();
                row.radio->setParent(this);
                row.radio->setEnabled(field->enabled);
                row.radio->show();
                connect(row.radio, &qtui::TRadioButton::clicked, field, [field, i] {
                    field->setValue(field->choices.at(i).value);
                });
                rows.append(row);
            }
            continue;
        }
        const bool startsGroup = !field->group.isEmpty() && (rows.isEmpty() || field->group != rows.last().field->group);
        if (startsGroup) ++line;
        Row row{field, line, startsGroup};
        line += page.checkListColumns.isEmpty() ? 2 : 1;
        if (field->activate) {
            const QString shortcut = field->functionKey ? QStringLiteral(" (F%1)").arg(field->functionKey) : QString();
            row.button = new qtui::TPushButton(field->label + shortcut);
            row.button->setParent(this);
            row.button->show();
            connect(row.button, &qtui::TPushButton::clicked, field, field->activate);
        } else if (field->dropdown) {
            row.combo = new qtui::TComboBox();
            row.combo->setParent(this);
            bindComboBox(field, row.combo);
            row.combo->show();
        } else if (field->isCheckBox()) {
            auto *check = new qtui::TCheckBox(field->label);
            check->setParent(this);
            check->setChecked(field->value().toBool());
            connect(check, &qtui::TCheckBox::toggled, field, &FormField::setValue);
            connect(field, &FormField::valueChanged, check, [check](const QVariant &value) {
                check->setChecked(value.toBool());
            });
            check->setEnabled(field->enabled);
            check->show();
            row.check = check;
        } else {
            auto *edit = new qtui::TLineEdit(field->value().toString());
            edit->setParent(this);
            if (field->passwordLimit) {
                edit->setEchoMode(qtui::TLineEdit::Password);
                edit->setMaxLength(field->passwordLimit);
            }
            edit->setPlaceholderText(field->placeholder);
            connect(edit, &qtui::TLineEdit::textEdited, field, &FormField::setValue);
            connect(field, &FormField::valueChanged, edit, [edit](const QVariant &value) {
                edit->setText(value.toString());
            });
            edit->setEnabled(field->enabled);
            connect(field, &FormField::enabledChanged, edit, &qtui::TLineEdit::setEnabled);
            edit->show();
            row.edit = edit;
        }
        rows.append(row);
    }
    moveFocus(1);
}

void TuiForm::render()
{
    mvaddstr(2, 2, title.toUtf8().constData());
    if (introduction) mvaddstr(3, 2, introduction().left(qMax(0, COLS - 3)).toUtf8().constData());
    if (focused >= 0 && !rows[focused].field->enabled) moveFocus(1);
    int labelWidth = 0;
    for (const Row &row : rows) {
        if (row.edit || row.combo) labelWidth = qMax(labelWidth, int(row.field->label.size()));
    }
    const int column = qMin(4 + labelWidth, qMax(4, COLS / 2));
    constexpr int firstRow = 4;
    const int lastRow = LINES - 3;
    if (rows.isEmpty()) mvaddstr(firstRow, 2, emptyMessage.toUtf8().constData());
    if (focused >= 0) {
        const int focusLine = rows[focused].line;
        const int visibleLines = qMax(1, lastRow - firstRow + 1);
        if (focusLine < scroll) scroll = focusLine;
        if (focusLine >= scroll + visibleLines) scroll = focusLine - visibleLines + 1;
        if (focused == 0 && focusLine < visibleLines) scroll = 0;
    }
    for (int i = 0; i < rows.size(); ++i) {
        Row &row = rows[i];
        const int y = firstRow + row.line - scroll;
        if (row.startsGroup && y - 1 >= firstRow && y - 1 <= lastRow) {
            attron(A_BOLD);
            const QString &heading = row.radio ? row.field->label : row.field->group;
            mvaddstr(y - 1, 2, heading.left(qMax(0, COLS - 3)).toUtf8().constData());
            attroff(A_BOLD);
        }
        row.visible = y >= firstRow && y <= lastRow;
        if (!row.visible) continue;
        if (!row.field->enabled) attron(A_DIM);
        if (row.edit) {
            mvaddstr(y, 2, row.field->label.left(column - 3).toUtf8().constData());
            row.edit->setPosition(y, column);
            row.edit->setWidth(qBound(1, COLS - column - 3, 30));
            row.edit->setFocus(i == focused);
            row.edit->render();
        } else if (row.combo) {
            mvaddstr(y, 2, row.field->label.left(column - 3).toUtf8().constData());
            row.combo->setPosition(y, column);
            row.combo->setWidth(qBound(6, COLS - column - 3, 32));
            row.combo->setEnabled(row.field->enabled);
            row.combo->setFocus(i == focused);
            row.combo->render();
        } else if (row.button) {
            row.button->setPosition(y, 2);
            row.button->setEnabled(row.field->enabled);
            row.button->setFocus(i == focused);
            row.button->render();
        } else if (row.radio) {
            const FormChoice &choice = row.field->choices.at(row.choice);
            row.radio->setText(choice.label.left(qMax(0, COLS - 7)));
            row.radio->setChecked(row.field->value().toString() == choice.value);
            row.radio->setFocus(i == focused);
            row.radio->setPosition(y, 2);
            row.radio->render();
        } else {
            const int x = row.field->group.isEmpty() ? 2 : 4;
            QString label = row.field->label;
            if (!row.field->description.isEmpty()) label += QStringLiteral(" - ") + row.field->description;
            row.check->setText(label.left(qMax(0, COLS - x - 5)));
            row.check->setPosition(y, x);
            row.check->setFocus(i == focused);
            row.check->render();
        }
        if (!row.field->enabled) attroff(A_DIM);
    }
    if (!message.isEmpty()) {
        const int errorRow = rows.isEmpty() ? firstRow : firstRow + rows.last().line - scroll + 2;
        mvaddstr(qMin(LINES - 2, errorRow), 2, message.toUtf8().constData());
    } else if (focused >= 0 && LINES - 2 >= firstRow && COLS > 3) {
        const QString hint = QCoreApplication::translate("TuiForm", "TAB to switch fields, SPACE to toggle, ENTER to continue");
        mvaddnstr(LINES - 2, 2, hint.toUtf8().constData(), COLS - 3);
    }
    if (popupOpen()) rows[focused].combo->renderPopup();
    if (editingText()) rows[focused].edit->showCursor();
    else curs_set(0);
}

bool TuiForm::editingText() const
{
    return focused >= 0 && rows[focused].edit;
}

void TuiForm::leave()
{
    clearError();
    if (popupOpen()) rows[focused].combo->hidePopup();
}

bool TuiForm::popupOpen() const
{
    return focused >= 0 && rows[focused].combo && rows[focused].combo->isPopupVisible();
}

bool TuiForm::handleControlKey(int key)
{
    if (popupOpen()) {
        rows[focused].combo->handleKey(key);
        return true;
    }
    for (const Row &row : rows) {
        if (row.field->enabled && row.button && row.field->functionKey && key == KEY_F(row.field->functionKey)) {
            row.button->click();
            return true;
        }
    }
    if (focused < 0 || !rows[focused].field->enabled) return false;
    if (auto *combo = rows[focused].combo) return combo->handleKey(key);
    if (auto *button = rows[focused].button) return button->handleKey(key);
    return false;
}

void TuiForm::moveFocus(int direction)
{
    int index = focused;
    const int count = rows.size();
    for (int i = 0; i < count; ++i) {
        index = (index + direction + count) % count;
        if (rows[index].field->enabled) {
            focused = index;
            return;
        }
    }
}

void TuiForm::handleKey(int key)
{
    clearError();
    if (key == '\t' || key == KEY_DOWN || (key == 27 && editingText())) moveFocus(1);
    else if (key == KEY_BTAB || key == KEY_UP) moveFocus(-1);
    else if (editingText()) rows[focused].edit->handleKey(key);
    else if (focused >= 0 && rows[focused].radio) rows[focused].radio->handleKey(key);
    else if (focused >= 0 && rows[focused].check) rows[focused].check->handleKey(key);
}

void TuiForm::handleMouse(int y, int x)
{
    if (popupOpen()) {
        if (!rows[focused].combo->handleMouse(y, x)) rows[focused].combo->hidePopup();
        return;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const Row &row = rows[i];
        if (!row.visible || !row.field->enabled) continue;
        if ((row.edit && row.edit->handleMouse(y, x)) || (row.check && row.check->handleMouse(y, x))
            || (row.radio && row.radio->handleMouse(y, x)) || (row.combo && row.combo->handleMouse(y, x))
            || (row.button && row.button->handleMouse(y, x))) {
            focused = i;
            clearError();
            return;
        }
    }
}

void TuiForm::showError(const FormError &error)
{
    message = error.message;
    for (int i = 0; i < rows.size(); ++i) {
        if (rows[i].field == error.field) {
            focused = i;
            break;
        }
    }
}

} // namespace ui
