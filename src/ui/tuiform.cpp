#include <QAbstractItemModel>
#include <QCoreApplication>
#include <QTextDocument>
#include <climits>
#include "qtui/displaytext.h"
#include "qtui/tcheckbox.h"
#include "qtui/tlineedit.h"
#include "qtui/tradiobutton.h"
#include "tuiform.h"
#include "choicebinding.h"
#include "qtui/tcombobox.h"
#include "qtui/tpushbutton.h"
#include "qtui/terminalinput.h"

namespace ui {

TuiForm::TuiForm(const FormPage &page, QObject *parent)
    : QObject(parent), title(page.title), emptyMessage(page.emptyMessage), introduction(page.introduction), tree(page.tree), terminalHint(page.terminalHint)
{
    if (page.document) {
        auto display = [this, format = page.documentFormat](const QVariant &value) {
            documentText = value.toString();
            if (format == Qt::RichText) {
                QTextDocument text;
                text.setHtml(documentText);
                documentText = text.toPlainText();
            }
            documentOffset = 0;
        };
        display(page.document->value());
        connect(page.document, &FormField::valueChanged, this, display);
    }
    int line = 0;
    for (FormField *field : page.fields) {
        if (!field->visible) continue;
        const bool startsGroup = !field->group.isEmpty() && (rows.isEmpty() || field->group != rows.last().field->group);
        Row row{field, line + (startsGroup ? 1 : 0), startsGroup};
        switch (field->kind) {
        case FormField::Kind::Radio:
            ++line; // Leave room for the question above the first option.
            for (int i = 0; i < field->choices.size(); ++i) {
                Row option{field, line++, i == 0};
                option.choice = i;
                option.radio = new qtui::TRadioButton();
                option.radio->setParent(this);
                option.radio->setEnabled(field->enabled);
                option.radio->show();
                connect(option.radio, &qtui::TRadioButton::clicked, field, [field, i] {
                    field->setValue(field->choices.at(i).value);
                });
                rows.append(option);
            }
            continue;
        case FormField::Kind::Button: {
            const QString shortcut = field->functionKey ? QStringLiteral(" (F%1)").arg(field->functionKey) : QString();
            row.button = new qtui::TPushButton(field->label + shortcut);
            connect(field, &FormField::labelChanged, row.button, [button = row.button, shortcut](const QString &label) {
                button->setText(label + shortcut);
            });
            row.button->setParent(this);
            row.button->show();
            connect(row.button, &qtui::TPushButton::clicked, field, field->activate);
            break;
        }
        case FormField::Kind::Dropdown:
            row.combo = new qtui::TComboBox();
            row.combo->setParent(this);
            bindComboBox(field, row.combo);
            row.combo->show();
            break;
        case FormField::Kind::CheckBox: {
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
            break;
        }
        case FormField::Kind::Number:
        case FormField::Kind::Password:
        case FormField::Kind::Text: {
            auto *edit = new qtui::TLineEdit(field->value().toString());
            edit->setParent(this);
            if (field->kind == FormField::Kind::Password) {
                edit->setEchoMode(qtui::TLineEdit::Password);
                edit->setMaxLength(field->passwordLimit);
            }
            edit->setPlaceholderText(field->placeholder);
            if (field->kind == FormField::Kind::Number) {
                // Both a programmatic edit and a range change can make pending text valid again.
                connect(edit, &qtui::TLineEdit::textChanged, field, &FormField::updateNumberInput);
                connect(field, &FormField::rangeChanged, edit, [field, edit] {
                    const bool wasInvalid = field->inputInvalid();
                    field->updateNumberInput(edit->text());
                    if (wasInvalid && !field->inputInvalid()) field->setValue(edit->text().toInt());
                });
                connect(edit, &qtui::TLineEdit::textEdited, field, [field](const QString &text) {
                    if (!field->inputInvalid()) field->setValue(text.toInt());
                });
            } else {
                connect(edit, &qtui::TLineEdit::textEdited, field, &FormField::setValue);
            }
            connect(field, &FormField::valueChanged, edit, [edit](const QVariant &value) {
                edit->setText(value.toString());
            });
            edit->setEnabled(field->enabled);
            connect(field, &FormField::enabledChanged, edit, &qtui::TLineEdit::setEnabled);
            edit->show();
            row.edit = edit;
            break;
        }
        }
        line = row.line + (page.checkListColumns.isEmpty() ? 2 : 1);
        rows.append(row);
    }
    moveFocus(1);
}

void TuiForm::render(int lastRow)
{
    if (tree) {
        QStringList actions{introduction ? introduction() : QString(), QString()};
        auto appendChildren = [&](auto &self, const QModelIndex &parent, int depth) -> void {
            for (int i = 0; i < tree->rowCount(parent); ++i) {
                const auto index = tree->index(i, 0, parent);
                actions.append(QString(depth * 2, ' ') + index.data().toString());
                self(self, index, depth + 1);
            }
        };
        appendChildren(appendChildren, {}, 0);
        documentText = actions.join('\n');
    } else if (introduction) mvaddstr(3, 2, qtui::displayLeft(introduction(), qMax(0, COLS - 3)).toUtf8().constData());
    int labelWidth = 0;
    for (const Row &row : rows) {
        if (row.edit || row.combo) labelWidth = qMax(labelWidth, qtui::displayWidth(row.field->label));
    }
    const int column = qMin(4 + labelWidth, qMax(4, COLS / 2));
    constexpr int firstRow = 4;
    if (rows.isEmpty()) mvaddstr(firstRow, 2, qtui::displayLeft(emptyMessage, COLS - 3).toUtf8().constData());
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
            mvaddstr(y - 1, 2, qtui::displayLeft(heading, qMax(0, COLS - 3)).toUtf8().constData());
            attroff(A_BOLD);
        }
        row.visible = y >= firstRow && y <= lastRow;
        if (!row.visible) continue;
        if (row.field->hasConfigError()) mvaddch(y, 0, '!' | A_BOLD);
        if (!row.enabled()) attron(A_DIM);
        if (row.edit) {
            mvaddstr(y, 2, qtui::displayLeft(row.field->label, column - 3).toUtf8().constData());
            row.edit->setPosition(y, column);
            const int available = COLS - column - 3; // Leave room for both brackets and the right margin.
            const auto &suffix = row.field->suffix;
            const int width = qBound(1, available - qtui::displayWidth(suffix), 30);
            row.edit->setWidth(width);
            row.edit->setFocus(i == focused);
            row.edit->render();
            if (!suffix.isEmpty() && available > width)
                mvaddstr(y, column + width + 2, qtui::displayLeft(suffix, available - width).toUtf8().constData());
        } else if (row.combo) {
            mvaddstr(y, 2, qtui::displayLeft(row.field->label, column - 3).toUtf8().constData());
            row.combo->setPosition(y, column);
            row.combo->setWidth(qBound(6, COLS - column - 3, 32));
            row.combo->setEnabled(row.enabled());
            row.combo->setFocus(i == focused);
            row.combo->render();
        } else if (row.button) {
            row.button->setPosition(y, 2);
            row.button->setEnabled(row.enabled());
            row.button->setFocus(i == focused);
            row.button->render();
        } else if (row.radio) {
            const FormChoice &choice = row.field->choices.at(row.choice);
            row.radio->setEnabled(row.enabled());
            row.radio->setText(qtui::displayLeft(choice.label, qMax(0, COLS - 7)));
            row.radio->setChecked(row.field->value().toString() == choice.value);
            row.radio->setFocus(i == focused);
            row.radio->setPosition(y, 2);
            row.radio->render();
        } else {
            const int x = row.field->group.isEmpty() ? 2 : 4;
            QString label = row.field->label;
            if (!row.field->description.isEmpty()) label += QStringLiteral(" - ") + row.field->description;
            row.check->setEnabled(row.enabled());
            row.check->setText(qtui::displayLeft(label, qMax(0, COLS - x - 5)));
            row.check->setPosition(y, x);
            row.check->setFocus(i == focused);
            row.check->render();
        }
        if (!row.enabled()) attroff(A_DIM);
    }
    if (!documentText.isEmpty()) renderDocument(rows.isEmpty() ? firstRow : firstRow + rows.last().line + 2 - scroll, lastRow);
    if (popupOpen()) rows[focused].combo->renderPopup(firstRow, lastRow);
    if (editingText()) rows[focused].edit->showCursor();
    else curs_set(0);
}

QList<TuiForm::HintLine> TuiForm::footer()
{
    if (focused >= 0 && !rows[focused].enabled()) moveFocus(1);
    if (!message.isEmpty()) return {{{message}}};
    if (focused >= 0) {
        const auto *field = rows[focused].field;
        if (field->kind == FormField::Kind::Number && !field->description.isEmpty())
            return {{{field->description.simplified()}}};
        if (terminalHint.isEmpty())
            return {{{QCoreApplication::translate("TuiForm", "TAB to switch fields, SPACE to toggle, ENTER to continue")}}};
    }
    return {{{terminalHint}}};
}

void TuiForm::renderDocument(int top, int bottom)
{
    if (top > bottom || COLS < 5) return;
    const int width = COLS - 4;
    QStringList lines;
    for (QString line : documentText.split('\n')) {
        line = qtui::displayLeft(line, INT_MAX);
        while (qtui::displayWidth(line) > width) {
            const auto fit = qtui::displayLeft(line, width).size();
            auto end = line.lastIndexOf(' ', fit);
            if (end <= 0) end = fit;
            lines.append(line.left(end));
            line = line.mid(end);
            if (line.startsWith(' ')) line.remove(0, 1);
        }
        lines.append(line);
    }
    documentLimit = qMax(0, int(lines.size()) - (bottom - top + 1));
    documentOffset = qBound(0, documentOffset, documentLimit);
    for (int i = documentOffset; i < lines.size() && top <= bottom; ++i, ++top)
        mvaddstr(top, 2, lines.at(i).toUtf8().constData());
}

bool TuiForm::editingText() const
{
    return focused >= 0 && rows[focused].edit && rows[focused].enabled();
}

void TuiForm::leave()
{
    clearError();
    documentOffset = 0;
    if (popupOpen()) rows[focused].combo->hidePopup();
    for (const Row &row : rows) {
        // Resyncing the edit also clears its pending error through textChanged.
        if (row.edit && row.field->kind == FormField::Kind::Number) row.edit->setText(row.field->value().toString());
    }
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
        if (row.enabled() && row.button && ((row.field->functionKey && key == KEY_F(row.field->functionKey))
            || (!editingText() && key >= 32 && key < 127 && QChar(key).toLower() == row.field->shortcut.toLower()))) {
            row.button->click();
            return true;
        }
    }
    if (focused < 0 || !rows[focused].enabled()) return false;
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
        if (rows[index].enabled()) {
            focused = index;
            return;
        }
    }
}

void TuiForm::handleKey(int key)
{
    clearError();
    if (!documentText.isEmpty() && (key == KEY_NPAGE || key == KEY_PPAGE)) {
        documentOffset = qBound(0, documentOffset + (key == KEY_NPAGE ? 1 : -1) * qMax(1, LINES / 2), documentLimit);
        return;
    }
    if (key == '\t' || key == KEY_DOWN || (key == 27 && editingText())) moveFocus(1);
    else if (key == KEY_BTAB || key == KEY_UP) moveFocus(-1);
    else if (editingText()) {
        const Row &row = rows[focused];
        if (row.field->kind == FormField::Kind::Number) {
            const bool textKey = (key >= ' ' && key < 127) || qtui::isTextKey(key);
            const bool digit = key >= '0' && key <= '9';
            if (textKey && !digit && !(key == '-' && row.field->minimum < 0)) return;
        }
        row.edit->handleKey(key);
    }
    else if (focused >= 0 && rows[focused].radio) rows[focused].radio->handleKey(key);
    else if (focused >= 0 && rows[focused].check) rows[focused].check->handleKey(key);
}

void TuiForm::handleMouse(int y, int x, int)
{
    if (popupOpen()) {
        if (!rows[focused].combo->handleMouse(y, x)) rows[focused].combo->hidePopup();
        return;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const Row &row = rows[i];
        if (!row.visible || !row.enabled()) continue;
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
