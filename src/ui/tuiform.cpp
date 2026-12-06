#include "qtui/tcheckbox.h"
#include "qtui/tlineedit.h"
#include "tuiform.h"
#include <ncurses.h>

namespace ui {

TuiForm::TuiForm(const FormPage &page, QObject *parent)
    : QObject(parent), title(page.title)
{
    for (FormField *field : page.fields) {
        Row row{field};
        if (field->isCheckBox()) {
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
            edit->setPlaceholderText(field->placeholder);
            connect(edit, &qtui::TLineEdit::textEdited, field, &FormField::setValue);
            connect(field, &FormField::valueChanged, edit, [edit](const QVariant &value) {
                edit->setText(value.toString());
            });
            edit->setEnabled(field->enabled);
            edit->show();
            row.edit = edit;
        }
        rows.append(row);
    }
    moveFocus(1);
}

void TuiForm::render() const
{
    mvaddstr(2, 2, title.toUtf8().constData());
    int labelWidth = 0;
    for (const Row &row : rows) {
        if (row.edit) labelWidth = qMax(labelWidth, int(row.field->label.size()));
    }
    const int column = qMin(4 + labelWidth, qMax(4, COLS / 2));
    int y = 4;
    for (int i = 0; i < rows.size(); ++i, y += 2) {
        const Row &row = rows[i];
        if (!row.field->enabled) attron(A_DIM);
        if (row.edit) {
            mvaddstr(y, 2, row.field->label.left(column - 3).toUtf8().constData());
            row.edit->setPosition(y, column);
            row.edit->setWidth(qBound(1, COLS - column - 3, 30));
            row.edit->setFocus(i == focused);
            row.edit->render();
        } else {
            row.check->setPosition(y, 2);
            row.check->setFocus(i == focused);
            row.check->render();
        }
        if (!row.field->enabled) attroff(A_DIM);
    }
    if (!message.isEmpty()) mvaddstr(y, 2, message.toUtf8().constData());
    if (editingText()) rows[focused].edit->showCursor();
    else curs_set(0);
}

bool TuiForm::editingText() const
{
    return focused >= 0 && rows[focused].edit;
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
    else if (focused >= 0) rows[focused].check->handleKey(key);
}

void TuiForm::handleMouse(int y, int x)
{
    for (int i = 0; i < rows.size(); ++i) {
        const Row &row = rows[i];
        if (row.edit ? row.edit->handleMouse(y, x) : row.check->handleMouse(y, x)) {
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
        if (rows[i].field == error.field) focused = i;
    }
}

} // namespace ui
