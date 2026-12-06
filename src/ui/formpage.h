#pragma once

#include <QList>
#include <QObject>
#include <QVariant>
#include <functional>

class MSettings;

namespace ui {

struct FormChoice {
    QString value;
    QString label;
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
    const QString key;
    const QString label;
    const QString placeholder;
    QString group;
    QString description;
    bool enabled = true;
    bool visible = true;
    QString requiredMessage;
    void setEnabled(bool enable);
    int passwordLimit = 0;
    bool isCheckBox() const { return current.metaType().id() == QMetaType::Bool; }
    const QVariant &value() const { return current; }
    void setValue(const QVariant &value);
    bool hasConfigError() const { return configError; }
    void setConfigError(bool invalid);

signals:
    void valueChanged(const QVariant &value);
    void enabledChanged(bool enabled);
    void optionsChanged();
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
    FormField *document = nullptr;
    Qt::TextFormat documentFormat = Qt::PlainText;
    bool banner = false;
    QString terminalHint{};
    const FormField *initialFocus = nullptr;
    const FormField *missingChoice() const;
    FormError inputError() const;

    void manageConfig(MSettings &config) const;
};

} // namespace ui
