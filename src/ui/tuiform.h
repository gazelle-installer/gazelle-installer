#pragma once

#include "formpage.h"

namespace qtui {
class TLineEdit;
class TCheckBox;
}

namespace ui {

class TuiForm : public QObject
{
public:
    TuiForm(const FormPage &page, QObject *parent);
    void render() const;
    void handleKey(int key);
    void handleMouse(int y, int x);
    bool editingText() const;
    void showError(const FormError &error);
    void clearError() { message.clear(); }

private:
    struct Row {
        FormField *field;
        qtui::TLineEdit *edit = nullptr;
        qtui::TCheckBox *check = nullptr;
    };
    QString title;
    QList<Row> rows;
    int focused = -1;
    QString message;
    void moveFocus(int direction);
};

} // namespace ui
