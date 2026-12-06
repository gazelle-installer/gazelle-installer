#include <QCheckBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QVBoxLayout>
#include "qtform.h"

namespace ui {

QtForm::QtForm(const FormPage &page, QWidget *parent)
    : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *group = new QGroupBox(page.title, this);
    auto *rows = new QFormLayout(group);
    rows->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    layout->addWidget(group);
    layout->addStretch();
    for (FormField *field : page.fields) {
        QWidget *editor;
        if (field->isCheckBox()) {
            auto *check = new ::QCheckBox(field->label, group);
            check->setChecked(field->value().toBool());
            connect(check, &::QCheckBox::toggled, field, &FormField::setValue);
            connect(field, &FormField::valueChanged, check, [check](const QVariant &value) {
                check->setChecked(value.toBool());
            });
            rows->addRow(check);
            editor = check;
        } else {
            auto *edit = new ::QLineEdit(field->value().toString(), group);
            edit->setPlaceholderText(field->placeholder);
            connect(edit, &::QLineEdit::textChanged, field, &FormField::setValue);
            connect(field, &FormField::valueChanged, edit, [edit](const QVariant &value) {
                edit->setText(value.toString());
            });
            rows->addRow(field->label, edit);
            rows->labelForField(edit)->setEnabled(field->enabled);
            editor = edit;
        }
        editor->setEnabled(field->enabled);
        editors.insert(field, editor);
    }
}

} // namespace ui
