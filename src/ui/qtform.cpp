#include <QCheckBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QTreeWidget>
#include <QVBoxLayout>
#include "qtform.h"

namespace ui {

QtForm::QtForm(const FormPage &page, QWidget *parent)
    : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *group = new QGroupBox(page.title, this);
    layout->addWidget(group);
    if (!page.checkListColumns.isEmpty()) {
        buildCheckList(page, group);
        return;
    }
    auto *rows = new QFormLayout(group);
    rows->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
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
                const QString text = value.toString();
                if (edit->text() != text) edit->setText(text);
            });
            rows->addRow(field->label, edit);
            rows->labelForField(edit)->setEnabled(field->enabled);
            editor = edit;
        }
        editor->setEnabled(field->enabled);
        editors.insert(field, editor);
    }
}

void QtForm::buildCheckList(const FormPage &page, QGroupBox *group)
{
    auto *box = new QVBoxLayout(group);
    if (page.fields.isEmpty()) {
        box->addWidget(new ::QLabel(page.emptyMessage, group));
        box->addStretch();
        return;
    }
    auto *tree = new QTreeWidget(group);
    tree->setAlternatingRowColors(true);
    tree->setHeaderLabels(page.checkListColumns);
    box->addWidget(tree);
    QHash<QString, QTreeWidgetItem *> groups;
    for (FormField *field : page.fields) {
        auto *&category = groups[field->group];
        if (!category) {
            category = new QTreeWidgetItem(tree, {field->group});
            category->setFirstColumnSpanned(true);
        }
        auto *item = new QTreeWidgetItem(category, {field->label, field->description});
        item->setData(0, Qt::UserRole, QVariant::fromValue(field));
        item->setCheckState(0, field->value().toBool() ? Qt::Checked : Qt::Unchecked);
        item->setDisabled(!field->enabled);
        connect(field, &FormField::valueChanged, tree, [item](const QVariant &value) {
            item->setCheckState(0, value.toBool() ? Qt::Checked : Qt::Unchecked);
        });
        editors.insert(field, tree);
    }
    connect(tree, &QTreeWidget::itemChanged, tree, [](QTreeWidgetItem *item, int column) {
        if (FormField *field = item->data(column, Qt::UserRole).value<FormField *>()) {
            field->setValue(item->checkState(column) == Qt::Checked);
        }
    });
    tree->expandAll();
    tree->resizeColumnToContents(0);
}

} // namespace ui
