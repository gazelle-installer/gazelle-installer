#pragma once

#include <QList>
#include <QObject>
#include <QVariant>
#include <functional>

class MSettings;
class QAbstractItemModel;

namespace ui {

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
    FormField(const QString &key, const QString &label, const QString &text, const QString &placeholder = {});
    FormField(const QString &key, const QString &label, bool checked);
    FormField(const QString &key, const QString &label, QList<FormChoice> choices);
    QList<FormChoice> choices;
    bool dropdown = false;
    void setOptions(QList<FormChoice> options, const QString &selected);
    int choiceIndex(const QString &value) const;
    std::function<void()> activate{};
    int functionKey = 0;
    QChar shortcut{};
    FormField(const QString &key, const QString &label, int initial, int minimum, int maximum, const QString &suffix);
    bool isNumber() const { return current.metaType().id() == QMetaType::Int; }
    int minimum = 0, maximum = 0, singleStep = 1;
    QString suffix;
    bool slider = false;
    void setRange(int low, int high);
    const QString key;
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
    bool isCheckBox() const { return current.metaType().id() == QMetaType::Bool; }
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
    void descriptionChanged(const QString &description);
    void labelChanged(const QString &label);
    void configErrorChanged(bool invalid);

private:
    QVariant current;
    bool configError = false;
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
    FormError inputError() const;
    std::function<FormError(bool automatic)> validateForward{};

    void manageConfig(MSettings &config) const;
};

} // namespace ui
