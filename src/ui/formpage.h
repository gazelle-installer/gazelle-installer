#pragma once

#include <QList>
#include <QObject>
#include <QVariant>
#include <functional>

class MSettings;
class QAbstractItemModel;

namespace ui {

enum class Stage { Live, Forward };

struct FormChoice {
    QString value;
    QString label;
    QString tooltip{};
    QString icon{};
    bool enabled = true;
};

class FormField : public QObject
{
    Q_OBJECT

public:
    enum class Kind { Text, Password, CheckBox, Number, Radio, Dropdown, Button };

    static FormField text(const QString &configKey, const QString &label, const QString &initial = {}, const QString &placeholder = {});
    static FormField password(const QString &label, int limit);
    static FormField checkBox(const QString &configKey, const QString &label, bool checked);
    static FormField number(const QString &configKey, const QString &label, int initial, int minimum, int maximum, const QString &suffix);
    static FormField radio(const QString &configKey, const QString &label, QList<FormChoice> choices);
    static FormField dropdown(const QString &configKey, const QString &label);
    static FormField button(const QString &objectName, const QString &label, std::function<void()> activate);

    const Kind kind;
    const QString configKey;
    QList<FormChoice> choices;
    void setOptions(QList<FormChoice> options, const QString &selected);
    int choiceIndex(const QString &value) const;
    std::function<void()> activate{};
    int functionKey = 0;
    QChar shortcut{};
    int minimum = 0, maximum = 0, singleStep = 1;
    QString suffix;
    bool slider = false;
    void setRange(int low, int high);
    void updateNumberInput(const QString &text);
    bool inputInvalid() const { return invalidInput; }
    QString label;
    void setLabel(const QString &text);
    const QString placeholder;
    QString group;
    QString description;
    void setDescription(const QString &text);
    bool enabled = true;
    bool visible = true;
    QString requiredMessage;
    void setEnabled(bool enable);
    int passwordLimit = 0;
    void manageConfig(MSettings &config);
    const QVariant &value() const { return current; }
    void setValue(const QVariant &value);
    bool hasConfigError() const { return configError; }
    void setConfigError(bool invalid);

signals:
    void valueChanged(const QVariant &value);
    void enabledChanged(bool enabled);
    void optionsChanged();
    void rangeChanged();
    void inputInvalidChanged(bool invalid);
    void descriptionChanged(const QString &description);
    void labelChanged(const QString &label);
    void configErrorChanged(bool invalid);

private:
    struct Options {
        QList<FormChoice> choices{};
        std::function<void()> activate{};
        int minimum = 0, maximum = 0;
        QString suffix{};
        QString placeholder{};
        int passwordLimit = 0;
        QString objectName{};
    };
    FormField(Kind kind, const QString &configKey, const QString &label, QVariant initial, Options options);
    QVariant current;
    bool configError = false;
    bool invalidInput = false;
};

struct FormError {
    const FormField *field = nullptr;
    QString message;
    QString detail;
};

struct PasswordFields {
    PasswordFields(const QString &key, const QString &label, const QString &repeatLabel, int minimum, int limit);
    FormField password;
    FormField repeat;
    const int minimum;
    FormError error() const;
    void load(MSettings &config);

private:
    const QString loadKey;
};

struct FormPage {
    QString title;
    QList<FormField *> fields;
    QString help{};
    QStringList checkListColumns{};
    QString emptyMessage{};
    QString nextLabel{};
    std::function<QString()> introduction{};

    QList<PasswordFields *> passwords{};
    QAbstractItemModel *tree = nullptr;
    FormField *document = nullptr;
    Qt::TextFormat documentFormat = Qt::PlainText;
    bool banner = false;
    QString terminalHint{};
    const FormField *initialFocus = nullptr;
    const FormField *missingChoice() const;
    std::function<FormError()> checkInput{};
    FormError validate(Stage stage, bool automatic = false) const;
    std::function<FormError(bool automatic)> validateForward{};

    void manageConfig(MSettings &config) const;
};

} // namespace ui
