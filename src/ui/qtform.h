#pragma once

#include <QHash>
#include <QWidget>
#include "formpage.h"

class QGroupBox;

namespace ui {

class QtForm : public QWidget
{
public:
    QtForm(const FormPage &page, QWidget *parent);
    QWidget *editorFor(const FormField *field) const { return editors.value(field); }

private:
    void buildCheckList(const FormPage &page, QGroupBox *group);
    QHash<const FormField *, QWidget *> editors;
};

} // namespace ui
