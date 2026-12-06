#pragma once

#include <QMetaType>
#include <QString>
#include <Qt>

namespace ui::ItemEditor {

enum Role {
    KindRole = Qt::UserRole + 1,
    ChoicesRole,       // All choices, in display order.
    SuggestionsRole,   // Suggested choices for a free-text combo.
    DefaultChoiceRole, // Fallback when a stored choice is missing from the list.
    FreeTextRole,
    NumberRangeRole
};

enum class Kind { None, Text, Number, Choice };

struct Choice {
    QString value;
    QString label;
    bool separatorAfter = false;
};

struct NumberRange {
    qint64 minimum;
    qint64 maximum;
    bool sizeInMiB; // Zero requests all available space.
};

} // namespace ui::ItemEditor

Q_DECLARE_METATYPE(ui::ItemEditor::Kind)
Q_DECLARE_METATYPE(ui::ItemEditor::Choice)
Q_DECLARE_METATYPE(ui::ItemEditor::NumberRange)
