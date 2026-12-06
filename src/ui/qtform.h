#pragma once

#include <QHash>
#include <QWidget>
#include "formpage.h"

namespace ui {

class QtForm : public QWidget
{
public:
    QtForm(const FormPage &page, QWidget *parent);
    QWidget *editorFor(const FormField *field) const { return editors.value(field); }

private:
    QHash<const FormField *, QWidget *> editors;
};

} // namespace ui
