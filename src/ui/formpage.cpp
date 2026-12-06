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

FormField::FormField(const QString &key, const QString &label, int initial, int minimum, int maximum, const QString &suffix)
    : minimum(minimum), maximum(maximum), suffix(suffix), key(key), label(label), current(qBound(minimum, initial, maximum))
{
}

void FormField::setRange(int low, int high)
{
    high = qMax(low, high);
    if (low == minimum && high == maximum) return;
    minimum = low;
    maximum = high;
    setValue(current);
    emit rangeChanged();
}

void FormField::setLabel(const QString &text)
{
    if (text == label) return;
    label = text;
    emit labelChanged(label);
}

void FormField::setDescription(const QString &text)
{
    if (description == text) return;
    description = text;
    emit descriptionChanged(description);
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
    return checkInput ? checkInput() : FormError{};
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
    QVariant bounded = value;
    if (passwordLimit) bounded = value.toString().left(passwordLimit);
    if (isNumber()) bounded = qBound(minimum, value.toInt(), maximum);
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
    for (FormField *field : fields) field->manageConfig(config);
}

void FormField::manageConfig(MSettings &config)
{
    if (passwordLimit || key.isEmpty() || activate) return;
    if (dropdown || !choices.isEmpty()) {
        const QString selected = value().toString();
        if (config.isSave()) {
            if (dropdown || !selected.isEmpty()) config.setString(key, selected);
        } else if (config.contains(key)) {
            const QString stored = config.getString(key);
            const auto match = std::find_if(choices.cbegin(), choices.cend(), [&](const FormChoice &choice) {
                return choice.enabled && stored.compare(choice.value, Qt::CaseInsensitive) == 0;
            });
            if (match == choices.cend()) {
                if (!dropdown) setValue(QString());
                setConfigError(true);
                config.markBadWidget(nullptr);
            } else {
                setValue(match->value);
            }
        }
    } else if (isNumber()) {
        if (config.isSave()) config.setInteger(key, value().toInt());
        else {
            MIni::ValState status;
            const auto number = config.getInteger(key, value().toInt(), &status);
            if (status != MIni::VAL_NOTFOUND) {
                setValue(int(qBound(qint64(minimum), number, qint64(maximum))));
                if (status != MIni::VAL_OK || number != value().toInt()) {
                    setConfigError(true);
                    config.markBadWidget(nullptr);
                }
            }
        }
    } else if (isCheckBox()) {
        const bool checked = this->value().toBool();
        if (config.isSave()) config.setBoolean(key, checked);
        else {
            MIni::ValState status;
            const bool value = config.getBoolean(key, checked, &status);
            if (status == MIni::VAL_OK) setValue(value);
        }
    } else {
        const QString text = value().toString();
        if (config.isSave()) config.setString(key, text);
        else {
            const QString value = config.getString(key);
            if (!value.isNull()) setValue(value);
        }
    }
}

} // namespace ui
