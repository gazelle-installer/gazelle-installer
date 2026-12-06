#pragma once

#include "formpage.h"

namespace qtui {
class TLineEdit;
class TCheckBox;
class TRadioButton;
class TComboBox;
class TPushButton;
}

namespace ui {

class TuiForm : public QObject
{
    Q_OBJECT
public:
    TuiForm(const FormPage &page, QObject *parent);
    struct Hint {
        QString text;
        bool enabled = true;
    };
    using HintLine = QList<Hint>;
    const QString &pageTitle() const { return title; }
    virtual QList<HintLine> footer();
    virtual void render(int lastRow);
    void handleKey(int key);
    virtual void handleMouse(int y, int x, int state = 0);
    virtual bool editingText() const;
    bool popupOpen() const;
    virtual bool handleControlKey(int key);
    void showError(const FormError &error);
    virtual void leave();
    void clearError() { message.clear(); }

signals:
    void repaintRequested();

protected:
    const QString &errorMessage() const { return message; }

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
        bool enabled() const { return field->enabled && (choice < 0 || field->choices.at(choice).enabled); }
        qtui::TComboBox *combo = nullptr;
        qtui::TPushButton *button = nullptr;
    };
    QString title;
    QString emptyMessage;
    std::function<QString()> introduction;
    int scroll = 0;
    QList<Row> rows;
    int focused = -1;
    QString message;
    const QAbstractItemModel *tree;
    QString documentText;
    QString terminalHint;
    int documentOffset = 0;
    int documentLimit = 0;
    void renderDocument(int top, int bottom);
    void moveFocus(int direction);
};

} // namespace ui
