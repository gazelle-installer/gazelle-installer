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

void FormField::setValue(const QVariant &value)
{
    Q_ASSERT(value.metaType() == current.metaType());
    if (value != current) {
        current = value;
        emit valueChanged(current);
    }
}

void FormPage::manageConfig(MSettings &config) const
{
    for (FormField *field : fields) {
        if (field->isCheckBox()) {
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
