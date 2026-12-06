#pragma once

#include <QSignalBlocker>
#include <QIcon>
#include "formpage.h"

namespace ui {

// Both combo boxes expose the same item and selection API.
template<typename Combo>
void bindComboBox(FormField *field, Combo *combo)
{
    auto populate = [field, combo] {
        const QSignalBlocker block(combo);
        combo->clear();
        for (const auto &choice : field->choices) {
            if constexpr (requires { combo->addItem(QIcon(), choice.label, choice.value); }) {
                const auto icon = choice.icon.startsWith(':') ? QIcon(choice.icon) : QIcon::fromTheme(choice.icon);
                combo->addItem(icon, choice.label, choice.value);
                if (!choice.tooltip.isEmpty()) combo->setItemData(combo->count() - 1, choice.tooltip, Qt::ToolTipRole);
            } else {
                combo->addItem(choice.label, choice.value);
            }
        }
        combo->setCurrentIndex(field->choiceIndex(field->value().toString()));
    };
    populate();
    QObject::connect(field, &FormField::optionsChanged, combo, populate);
    QObject::connect(field, &FormField::valueChanged, combo, [field, combo](const QVariant &value) {
        const QSignalBlocker block(combo);
        combo->setCurrentIndex(field->choiceIndex(value.toString()));
    });
    QObject::connect(combo, &Combo::currentIndexChanged, field, [field, combo](int index) {
        if (index >= 0) field->setValue(combo->itemData(index).toString());
    });
}

}
