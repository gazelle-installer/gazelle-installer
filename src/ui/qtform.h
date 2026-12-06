#pragma once

#include <QHash>
#include <QWidget>
#include "formpage.h"

class QGroupBox;
class QLabel;
class QFormLayout;

namespace ui {

class QtForm : public QWidget
{
public:
    QtForm(const FormPage &page, QWidget *parent);
    QWidget *editorFor(const FormField *field) const { return editors.value(field); }

private:
    void showEvent(QShowEvent *event) override;
    void addChoices(FormField *field, QFormLayout *rows);
    std::function<QString()> introduction;
    ::QLabel *introLabel = nullptr;
    void buildCheckList(const FormPage &page, QGroupBox *group);
    QHash<const FormField *, QWidget *> editors;
};

} // namespace ui
