#include <algorithm>
#include <utility>
#include "formpage.h"
#include "msettings.h"

namespace ui {

FormField::FormField(const QString &key, const QString &label, const QString &text, const QString &placeholder)
    : key(key), label(label), placeholder(placeholder), current(text)
{
}

FormField::FormField(const QString &key, const QString &label, bool checked)
    : key(key), label(label), current(checked)
{
}

FormField::FormField(const QString &key, const QString &label, QList<FormChoice> options)
    : choices(std::move(options)), key(key), label(label), current(QString())
{
}

const FormField *FormPage::missingChoice() const
{
    for (const FormField *field : fields) {
        if (field->enabled && !field->choices.isEmpty() && field->value().toString().isEmpty()) return field;
    }
    return nullptr;
}

void FormField::setValue(const QVariant &value)
{
    Q_ASSERT(value.metaType() == current.metaType());
    setConfigError(false);
    if (value != current) {
        current = value;
        emit valueChanged(current);
    }
}

void FormField::setConfigError(bool invalid)
{
    if (configError == invalid) return;
    configError = invalid;
    emit configErrorChanged(invalid);
}

void FormPage::manageConfig(MSettings &config) const
{
    for (FormField *field : fields) {
        if (!field->choices.isEmpty()) {
            const QString selected = field->value().toString();
            if (config.isSave()) {
                if (!selected.isEmpty()) config.setString(field->key, selected);
            } else if (config.contains(field->key)) {
                const QString value = config.getString(field->key);
                const auto match = std::find_if(field->choices.cbegin(), field->choices.cend(), [&](const FormChoice &choice) {
                    return value.compare(choice.value, Qt::CaseInsensitive) == 0;
                });
                if (match == field->choices.cend()) {
                    field->setValue(QString());
                    field->setConfigError(true);
                    config.markBadWidget(nullptr);
                } else {
                    field->setValue(match->value);
                }
            }
        } else if (field->isCheckBox()) {
            const bool checked = field->value().toBool();
            if (config.isSave()) config.setBoolean(field->key, checked);
            else {
                MIni::ValState status;
                const bool value = config.getBoolean(field->key, checked, &status);
                if (status == MIni::VAL_OK) field->setValue(value);
            }
        } else {
            const QString text = field->value().toString();
            if (config.isSave()) config.setString(field->key, text);
            else {
                const QString value = config.getString(field->key);
                if (!value.isNull()) field->setValue(value);
            }
        }
    }
}

} // namespace ui
