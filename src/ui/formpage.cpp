#include <QCoreApplication>
#include <algorithm>
#include <utility>
#include "formpage.h"
#include "msettings.h"

namespace ui {

FormField::FormField(Kind kind, const QString &configKey, const QString &label, QVariant initial, Options options)
    : kind(kind), configKey(configKey), choices(std::move(options.choices)), activate(std::move(options.activate)),
      minimum(options.minimum), maximum(options.maximum), suffix(std::move(options.suffix)), label(label),
      placeholder(std::move(options.placeholder)), passwordLimit(options.passwordLimit), current(std::move(initial))
{
    if (!options.objectName.isEmpty()) setObjectName(options.objectName);
}

FormField FormField::text(const QString &configKey, const QString &label, const QString &initial, const QString &placeholder)
{
    return {Kind::Text, configKey, label, initial, {.placeholder = placeholder}};
}

FormField FormField::password(const QString &label, int limit)
{
    Q_ASSERT(limit > 0);
    return {Kind::Password, {}, label, QString(), {.passwordLimit = limit}};
}

FormField FormField::checkBox(const QString &configKey, const QString &label, bool checked)
{
    return {Kind::CheckBox, configKey, label, checked, {}};
}

FormField FormField::number(const QString &configKey, const QString &label, int initial, int minimum, int maximum, const QString &suffix)
{
    return {Kind::Number, configKey, label, qBound(minimum, initial, maximum),
        {.minimum = minimum, .maximum = maximum, .suffix = suffix}};
}

FormField FormField::radio(const QString &configKey, const QString &label, QList<FormChoice> choices)
{
    return {Kind::Radio, configKey, label, QString(), {.choices = std::move(choices)}};
}

FormField FormField::dropdown(const QString &configKey, const QString &label)
{
    return {Kind::Dropdown, configKey, label, QString(), {}};
}

FormField FormField::button(const QString &objectName, const QString &label, std::function<void()> activate)
{
    return {Kind::Button, {}, label, QString(), {.activate = std::move(activate), .objectName = objectName}};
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

void FormField::updateNumberInput(const QString &text)
{
    Q_ASSERT(kind == Kind::Number);
    bool ok = false;
    const int number = text.toInt(&ok);
    const bool invalid = !ok || number < minimum || number > maximum;
    if (invalidInput == invalid) return;
    invalidInput = invalid;
    emit inputInvalidChanged(invalid);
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
    Q_ASSERT(kind == Kind::Dropdown);
    choices = std::move(options);
    emit optionsChanged();
    setValue(choiceIndex(selected) >= 0 ? selected : QString());
}

PasswordFields::PasswordFields(const QString &key, const QString &label, const QString &repeatLabel, int minimum, int limit)
    : password(FormField::password(label, limit)), repeat(FormField::password(repeatLabel, limit)), minimum(minimum), loadKey(key)
{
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
    config.addFilter(loadKey);
    if (config.isSave()) return;
    password.setValue(config.getString(loadKey));
    repeat.setValue(password.value());
}

FormError FormPage::validate(Stage stage, bool automatic) const
{
    for (const FormField *field : fields) {
        if (field->enabled && field->inputInvalid()) {
            return {field, QCoreApplication::translate("TuiForm", "Enter a number between %1 and %2.")
                .arg(field->minimum).arg(field->maximum), {}};
        }
    }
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
    if (checkInput) {
        if (auto error = checkInput(); error.field) return error;
    }
    return stage == Stage::Forward && validateForward ? validateForward(automatic) : FormError{};
}

const FormField *FormPage::missingChoice() const
{
    for (const FormField *field : fields) {
        switch (field->kind) {
        case FormField::Kind::Radio:
            if (field->enabled && field->value().toString().isEmpty()) return field;
            break;
        case FormField::Kind::Dropdown:
        case FormField::Kind::CheckBox:
        case FormField::Kind::Number:
        case FormField::Kind::Button:
        case FormField::Kind::Text:
        case FormField::Kind::Password:
            break;
        }
    }
    return nullptr;
}

void FormField::setValue(const QVariant &value)
{
    setConfigError(false);
    QVariant bounded = value;
    switch (kind) {
    case Kind::Number:
        Q_ASSERT(value.metaType().id() == QMetaType::Int);
        bounded = qBound(minimum, value.toInt(), maximum);
        break;
    case Kind::CheckBox:
        Q_ASSERT(value.metaType().id() == QMetaType::Bool);
        break;
    case Kind::Password:
        Q_ASSERT(value.metaType().id() == QMetaType::QString);
        bounded = value.toString().left(passwordLimit);
        break;
    case Kind::Text:
    case Kind::Radio:
    case Kind::Dropdown:
    case Kind::Button:
        Q_ASSERT(value.metaType().id() == QMetaType::QString);
        break;
    }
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
    if (configKey.isEmpty()) return;
    switch (kind) {
    case Kind::Radio:
    case Kind::Dropdown: {
        const QString selected = value().toString();
        if (config.isSave()) {
            if (kind == Kind::Dropdown || !selected.isEmpty()) config.setString(configKey, selected);
        } else if (config.contains(configKey)) {
            const QString stored = config.getString(configKey);
            const auto match = std::find_if(choices.cbegin(), choices.cend(), [&](const FormChoice &choice) {
                return choice.enabled && stored.compare(choice.value, Qt::CaseInsensitive) == 0;
            });
            if (match == choices.cend()) {
                if (kind == Kind::Radio) setValue(QString());
                setConfigError(true);
                config.markBadWidget(nullptr);
            } else {
                setValue(match->value);
            }
        }
        break;
    }
    case Kind::Number:
        if (config.isSave()) config.setInteger(configKey, value().toInt());
        else {
            MIni::ValState status;
            const auto number = config.getInteger(configKey, value().toInt(), &status);
            if (status != MIni::VAL_NOTFOUND) {
                setValue(int(qBound(qint64(minimum), number, qint64(maximum))));
                if (status != MIni::VAL_OK || number != value().toInt()) {
                    setConfigError(true);
                    config.markBadWidget(nullptr);
                }
            }
        }
        break;
    case Kind::CheckBox: {
        const bool checked = this->value().toBool();
        if (config.isSave()) config.setBoolean(configKey, checked);
        else {
            MIni::ValState status;
            const bool value = config.getBoolean(configKey, checked, &status);
            if (status == MIni::VAL_OK) setValue(value);
        }
        break;
    }
    case Kind::Text: {
        const QString text = value().toString();
        if (config.isSave()) config.setString(configKey, text);
        else {
            const QString value = config.getString(configKey);
            if (!value.isNull()) setValue(value);
        }
        break;
    }
    case Kind::Button:
    case Kind::Password:
        Q_UNREACHABLE(); // These factories always leave configKey empty.
    }
}

} // namespace ui
