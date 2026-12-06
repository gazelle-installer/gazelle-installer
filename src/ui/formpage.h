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
    const QList<FormChoice> choices;
    const QString key;
    const QString label;
    const QString placeholder;
    QString group;
    QString description;
    bool enabled = true;
    bool isCheckBox() const { return current.metaType().id() == QMetaType::Bool; }
    const QVariant &value() const { return current; }
    void setValue(const QVariant &value);
    bool hasConfigError() const { return configError; }
    void setConfigError(bool invalid);

signals:
    void valueChanged(const QVariant &value);
    void configErrorChanged(bool invalid);

private:
    QVariant current;
    bool configError = false;
};

struct FormPage {
    QString title;
    QList<FormField *> fields;
    QString help{};
    QStringList checkListColumns{};
    QString emptyMessage{};
    QString nextLabel{};
    std::function<QString()> introduction{};

    const FormField *missingChoice() const;

    void manageConfig(MSettings &config) const;
};

struct FormError {
    const FormField *field = nullptr;
    QString message;
    QString detail;
};

} // namespace ui
