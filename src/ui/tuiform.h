#pragma once

#include "formpage.h"

namespace qtui {
class TLineEdit;
class TCheckBox;
class TRadioButton;
}

namespace ui {

class TuiForm : public QObject
{
public:
    TuiForm(const FormPage &page, QObject *parent);
    void render();
    void handleKey(int key);
    void handleMouse(int y, int x);
    bool editingText() const;
    void showError(const FormError &error);
    void clearError() { message.clear(); }

private:
    struct Row {
        FormField *field;
        int line;
        bool startsGroup;
        bool visible = false;
        qtui::TLineEdit *edit = nullptr;
        qtui::TCheckBox *check = nullptr;
        qtui::TRadioButton *radio = nullptr;
        int choice = -1;
    };
    QString title;
    QString emptyMessage;
    std::function<QString()> introduction;
    int scroll = 0;
    QList<Row> rows;
    int focused = -1;
    QString message;
    void moveFocus(int direction);
};

} // namespace ui
