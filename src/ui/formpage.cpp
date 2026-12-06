#include <QCoreApplication>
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

int FormField::choiceIndex(const QString &value) const
{
    for (int i = 0; i < choices.size(); ++i) {
        if (choices.at(i).value == value) return i;
    }
    return -1;
}

void FormField::setOptions(QList<FormChoice> options, const QString &selected)
{
    dropdown = true;
    choices = std::move(options);
    emit optionsChanged();
    setValue(choiceIndex(selected) >= 0 ? selected : QString());
}

PasswordFields::PasswordFields(const QString &key, const QString &label, const QString &repeatLabel, int minimum, int limit)
    : password(key, label, QString()), repeat({}, repeatLabel, QString()), minimum(minimum)
{
    password.passwordLimit = repeat.passwordLimit = limit;
    QObject::connect(&password, &FormField::valueChanged, &repeat, [this] { repeat.setValue(QString()); });
}

FormError PasswordFields::error() const
{
    if (!password.enabled) return {};
    if (password.value().toString().size() < minimum || password.value() != repeat.value()) {
        return {password.value().toString().size() < minimum ? &password : &repeat,
            minimum ? QCoreApplication::translate("MInstall", "Passwords must match and not be empty.")
                    : QCoreApplication::translate("MInstall", "Please ensure the passwords match."), {}};
    }
    return {};
}

void PasswordFields::load(MSettings &config)
{
    config.addFilter(password.key);
    if (config.isSave()) return;
    password.setValue(config.getString(password.key));
    repeat.setValue(password.value());
}

FormError FormPage::inputError() const
{
    if (auto *field = missingChoice()) {
        return {field, QCoreApplication::translate("MInstall", "Please select an option to continue."), {}};
    }
    for (const auto *field : fields) {
        if (field->enabled && !field->requiredMessage.isEmpty() && field->value().toString().isEmpty())
            return {field, field->requiredMessage, {}};
    }
    for (const auto *pair : passwords) {
        if (auto error = pair->error(); error.field) return error;
    }
    return {};
}

const FormField *FormPage::missingChoice() const
{
    for (const FormField *field : fields) {
        if (field->enabled && !field->dropdown && !field->choices.isEmpty() && field->value().toString().isEmpty()) return field;
    }
    return nullptr;
}

void FormField::setValue(const QVariant &value)
{
    Q_ASSERT(value.metaType() == current.metaType());
    setConfigError(false);
    const QVariant bounded = passwordLimit ? QVariant(value.toString().left(passwordLimit)) : value;
    if (bounded != current) {
        current = bounded;
        emit valueChanged(current);
    }
}

void FormField::setEnabled(bool enable)
{
    if (enabled == enable) return;
    enabled = enable;
    emit enabledChanged(enable);
}

void FormField::setConfigError(bool invalid)
{
    if (configError == invalid) return;
    configError = invalid;
    emit configErrorChanged(invalid);
}

void FormPage::manageConfig(MSettings &config) const
{
    for (auto *pair : passwords) pair->load(config);
    for (FormField *field : fields) {
        if (field->passwordLimit || field->key.isEmpty() || field->activate) continue;
        if (field->dropdown || !field->choices.isEmpty()) {
            const QString selected = field->value().toString();
            if (config.isSave()) {
                if (field->dropdown || !selected.isEmpty()) config.setString(field->key, selected);
            } else if (config.contains(field->key)) {
                const QString value = config.getString(field->key);
                const auto match = std::find_if(field->choices.cbegin(), field->choices.cend(), [&](const FormChoice &choice) {
                    return value.compare(choice.value, Qt::CaseInsensitive) == 0;
                });
                if (match == field->choices.cend()) {
                    if (!field->dropdown) field->setValue(QString());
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
