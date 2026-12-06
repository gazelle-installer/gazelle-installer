#include <QButtonGroup>
#include <QComboBox>
#include <QPushButton>
#include <QCheckBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSlider>
#include <QTreeWidget>
#include <QTextBrowser>
#include <QVBoxLayout>
#include "qtform.h"
#include "choicebinding.h"
#include "msettings.h"
#include "passedit.h"

namespace ui {

QtForm::QtForm(const FormPage &page, QWidget *parent)
    : QWidget(parent), introduction(page.introduction)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    if (page.banner && page.document) {
        auto *label = new ::QLabel(this);
        auto font = label->font();
        font.setPointSize(36);
        label->setFont(font);
        label->setTextFormat(page.documentFormat);
        label->setAlignment(Qt::AlignCenter);
        label->setWordWrap(true);
        label->setText(page.document->value().toString());
        connect(page.document, &FormField::valueChanged, label, [label](const QVariant &value) { label->setText(value.toString()); });
        layout->addWidget(label);
        editors.insert(page.document, label);
        return;
    }
    auto *group = new QGroupBox(page.title, this);
    layout->addWidget(group);
    if (!page.checkListColumns.isEmpty()) {
        buildCheckList(page, group);
        return;
    }
    auto *rows = new QFormLayout(group);
    rows->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    if (page.document) {
        auto *text = new QTextBrowser(group);
        auto display = [text, format = page.documentFormat](const QVariant &value) {
            if (format == Qt::RichText) text->setHtml(value.toString());
            else text->setPlainText(value.toString());
        };
        display(page.document->value());
        connect(page.document, &FormField::valueChanged, text, display);
        rows->addRow(text);
        editors.insert(page.document, text);
    } else if (!page.tree) {
        layout->addStretch();
    }
    if (introduction) {
        introLabel = new ::QLabel(group);
        introLabel->setTextFormat(Qt::PlainText);
        introLabel->setWordWrap(true);
        rows->addRow(introLabel);
    }
    if (page.tree) {
        auto *view = new QTreeView(group);
        view->setModel(page.tree);
        view->setHeaderHidden(true);
        view->setEditTriggers(QAbstractItemView::NoEditTriggers);
        connect(page.tree, &QAbstractItemModel::rowsInserted, view, [view] { view->expandAll(); });
        rows->addRow(view);
    }
    for (FormField *field : page.fields) {
        if (!field->visible) continue;
        QWidget *editor = nullptr;
        switch (field->kind) {
        case FormField::Kind::Radio:
            addChoices(field, rows);
            continue;
        case FormField::Kind::Button: {
            auto *button = new ::QPushButton(field->label, group);
            button->setObjectName(field->objectName());
            connect(field, &FormField::labelChanged, button, &QPushButton::setText);
            connect(button, &::QPushButton::clicked, field, field->activate);
            rows->addRow(field->group, button);
            editor = button;
            break;
        }
        case FormField::Kind::Dropdown: {
            auto *combo = new ::QComboBox(group);
            bindComboBox(field, combo);
            auto *label = new ::QLabel(field->label, group);
            label->setBuddy(combo);
            rows->addRow(label, combo);
            auto highlight = [combo](bool invalid) { combo->setStyleSheet(invalid ? MSettings::badWidgetStyle() : QString()); };
            highlight(field->hasConfigError());
            connect(field, &FormField::configErrorChanged, combo, highlight);
            editor = combo;
            break;
        }
        case FormField::Kind::Number: {
            auto *spin = new QSpinBox(group);
            auto sync = [spin, field] {
                const QSignalBlocker block(spin);
                spin->setRange(field->minimum, field->maximum);
                spin->setValue(field->value().toInt());
            };
            sync();
            spin->setSuffix(field->suffix);
            spin->setSingleStep(field->singleStep);
            connect(field, &FormField::rangeChanged, spin, sync);
            connect(field, &FormField::valueChanged, spin, sync);
            connect(spin, &QSpinBox::valueChanged, field, &FormField::setValue);
            if (field->slider) {
                auto *slider = new ::QSlider(Qt::Horizontal, group);
                auto syncSlider = [slider, field] {
                    const QSignalBlocker block(slider);
                    slider->setRange(field->minimum, field->maximum);
                    slider->setValue(field->value().toInt());
                };
                syncSlider();
                connect(field, &FormField::rangeChanged, slider, syncSlider);
                connect(field, &FormField::valueChanged, slider, syncSlider);
                connect(slider, &::QSlider::valueChanged, field, &FormField::setValue);
                slider->setEnabled(field->enabled);
                connect(field, &FormField::enabledChanged, slider, &QWidget::setEnabled);
                rows->addRow(slider);
            }
            rows->addRow(field->label, spin);
            editor = spin;
            break;
        }
        case FormField::Kind::CheckBox: {
            auto *check = new ::QCheckBox(field->label, group);
            check->setChecked(field->value().toBool());
            connect(check, &::QCheckBox::toggled, field, &FormField::setValue);
            connect(field, &FormField::valueChanged, check, [check](const QVariant &value) {
                check->setChecked(value.toBool());
            });
            rows->addRow(check);
            editor = check;
            break;
        }
        case FormField::Kind::Text:
        case FormField::Kind::Password: {
            auto *edit = new ::QLineEdit(field->value().toString(), group);
            if (field->kind == FormField::Kind::Password) {
                edit->setMaxLength(field->passwordLimit);
                edit->setEchoMode(::QLineEdit::Password);
            }
            edit->setPlaceholderText(field->placeholder);
            connect(edit, &::QLineEdit::textChanged, field, &FormField::setValue);
            connect(field, &FormField::valueChanged, edit, [edit](const QVariant &value) {
                const QString text = value.toString();
                if (edit->text() != text) edit->setText(text);
            });
            rows->addRow(field->label, edit);
            editor = edit;
            break;
        }
        }
        editor->setEnabled(field->enabled);
        editor->setToolTip(field->description);
        connect(field, &FormField::descriptionChanged, editor, &QWidget::setToolTip);
        if (auto *label = qobject_cast<::QLabel *>(rows->labelForField(editor))) {
            if (field->kind != FormField::Kind::Button) connect(field, &FormField::labelChanged, label, &::QLabel::setText);
            label->setToolTip(field->description);
            connect(field, &FormField::descriptionChanged, label, &QWidget::setToolTip);
            label->setEnabled(field->enabled);
            connect(field, &FormField::enabledChanged, label, &QWidget::setEnabled);
        }
        if (field->kind == FormField::Kind::Number) {
            auto highlight = [editor](bool invalid) { editor->setStyleSheet(invalid ? MSettings::badWidgetStyle() : QString()); };
            highlight(field->hasConfigError());
            connect(field, &FormField::configErrorChanged, editor, highlight);
        }
        connect(field, &FormField::enabledChanged, editor, &QWidget::setEnabled);
        editors.insert(field, editor);
    }
    for (const auto *pair : page.passwords) {
        new PassEdit(qobject_cast<::QLineEdit *>(editorFor(&pair->password)),
            qobject_cast<::QLineEdit *>(editorFor(&pair->repeat)), pair->minimum, this, false);
    }
}

void QtForm::showEvent(QShowEvent *event)
{
    if (introLabel) introLabel->setText(introduction());
    QWidget::showEvent(event);
}

void QtForm::addChoices(FormField *field, QFormLayout *rows)
{
    auto *buttons = new QButtonGroup(this);
    auto *label = new ::QLabel(field->label, this);
    label->setWordWrap(true);
    rows->addRow(label);
    for (int i = 0; i < field->choices.size(); ++i) {
        const auto &choice = field->choices.at(i);
        auto *radio = new ::QRadioButton(choice.label, this);
        buttons->addButton(radio, i);
        radio->setChecked(field->value().toString() == choice.value);
        auto updateEnabled = [field, radio, i] { radio->setEnabled(field->enabled && field->choices.at(i).enabled); };
        updateEnabled();
        radio->setToolTip(choice.tooltip);
        connect(field, &FormField::optionsChanged, radio, updateEnabled);
        connect(field, &FormField::enabledChanged, radio, updateEnabled);
        auto highlight = [radio](bool invalid) {
            radio->setStyleSheet(invalid ? MSettings::badWidgetStyle() : QString());
        };
        highlight(field->hasConfigError());
        connect(field, &FormField::configErrorChanged, radio, highlight);
        rows->addRow(radio);
        if (i == 0) editors.insert(field, radio);
    }
    connect(buttons, &QButtonGroup::idToggled, field, [field](int i, bool checked) {
        if (checked) field->setValue(field->choices.at(i).value);
    });
    connect(field, &FormField::valueChanged, buttons, [field, buttons](const QVariant &value) {
        const QSignalBlocker block(buttons);
        // An invalid or unset configuration can clear the entire group.
        buttons->setExclusive(false);
        for (auto *radio : buttons->buttons()) {
            radio->setChecked(field->choices.at(buttons->id(radio)).value == value.toString());
        }
        buttons->setExclusive(true);
    });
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
