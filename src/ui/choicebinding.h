#pragma once

#include <QSignalBlocker>
#include "formpage.h"

namespace ui {

// Both combo boxes expose the same item and selection API.
template<typename Combo>
void bindComboBox(FormField *field, Combo *combo)
{
    auto populate = [field, combo] {
        const QSignalBlocker block(combo);
        combo->clear();
        for (const auto &choice : field->choices) combo->addItem(choice.label, choice.value);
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
