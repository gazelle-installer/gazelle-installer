#pragma once

#include <QAbstractItemModel>
#include <QPointer>
#include <QRect>
#include <functional>
#include "itemeditor.h"
#include "qtui/tlineedit.h"

namespace ui {

class TuiTreeTable : public QObject
{
    Q_OBJECT
public:
    using RowFilter = std::function<bool(const QModelIndex &)>;
    TuiTreeTable(QAbstractItemModel &model, QList<int> columns, RowFilter include = {}, QObject *parent = nullptr);

    QModelIndex currentIndex();
    void setCurrentColumn(int modelColumn);
    void select(const QModelIndex &index);
    void render(const QRect &body);
    bool handleKey(int key);
    bool handleMouse(int y, int x, int state);
    void cancelEdit();
    ItemEditor::Kind editorKind() const { return kind; }
    bool editingSize() const;
    bool toggle(const QModelIndex &index);

signals:
    void repaintRequested();
    void committed(const QModelIndex &index);
    void activated(const QModelIndex &index);

private:
    struct Row { QModelIndex index; int depth; };
    QPointer<QAbstractItemModel> model;
    QList<int> columns;
    RowFilter include;
    QList<Row> rows;
    QPersistentModelIndex current, edited;
    int row = 0, column = 0, scroll = 0;
    bool dirty = true, repaintQueued = false;
    QRect body;
    ItemEditor::Kind kind = ItemEditor::Kind::None;
    qtui::TLineEdit input;
    bool gibibytes = false;
    int choice = 0, firstChoice = 0;
    QRect popup;
    void invalidate();
    void syncRows();
    void selectCell(int r, int c);
    int capacity() const { return qMax(0, body.height() - 2); }
    QRect cellRect(int r, int c) const;
    bool beginEdit();
    void editKey(int key);
    void commit(const QVariant &value);
    void renderEditor();
    QList<ItemEditor::Choice> choices() const;
};

} // namespace ui
