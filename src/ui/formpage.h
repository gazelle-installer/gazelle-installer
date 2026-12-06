#pragma once

#include <QList>
#include <QObject>
#include <QVariant>

class MSettings;

namespace ui {

class FormField : public QObject
{
    Q_OBJECT

public:
    FormField(const QString &key, const QString &label, const QString &text, const QString &placeholder = {});
    FormField(const QString &key, const QString &label, bool checked);
    const QString key;
    const QString label;
    const QString placeholder;
    QString group;
    QString description;
    bool enabled = true;
    bool isCheckBox() const { return current.metaType().id() == QMetaType::Bool; }
    const QVariant &value() const { return current; }
    void setValue(const QVariant &value);

signals:
    void valueChanged(const QVariant &value);

private:
    QVariant current;
};

struct FormPage {
    QString title;
    QList<FormField *> fields;
    QString help{};
    QStringList checkListColumns{};
    QString emptyMessage{};
    QString nextLabel{};

    void manageConfig(MSettings &config) const;
};

struct FormError {
    const FormField *field = nullptr;
    QString message;
    QString detail;
};

} // namespace ui
