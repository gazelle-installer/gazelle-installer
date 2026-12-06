#include <QCoreApplication>
#include <QStandardItemModel>
#include <ncurses.h>

#include "ui/tuitreetable.h"

void checkTuiTreeTable()
{
    namespace Editor = ui::ItemEditor;
    QStandardItemModel model(10, 4);
    model.setHorizontalHeaderLabels({"Name", "Size", "Choice", "Flag"});
    for (int i = 0; i < model.rowCount(); ++i)
        model.setData(model.index(i, 0), QString("parent %1").arg(i));
    auto *child = new QStandardItem("child");
    model.item(0)->appendRow({child, new QStandardItem, new QStandardItem, new QStandardItem});
    const auto text = child->index();
    const auto size = text.siblingAtColumn(1);
    const auto choice = text.siblingAtColumn(2);
    auto *flag = model.itemFromIndex(text.siblingAtColumn(3));
    model.setData(text, QVariant::fromValue(Editor::Kind::Text), Editor::KindRole);
    model.setData(size, QVariant::fromValue(Editor::Kind::Number), Editor::KindRole);
    model.setData(size, QVariant::fromValue(Editor::NumberRange{0, 4096.25, true, true}), Editor::NumberRangeRole);
    model.setData(size, 2048);
    QList<Editor::Choice> choices;
    for (int i = 0; i < 12; ++i) choices.append({QString::number(i), QString("Label %1").arg(i)});
    model.setData(choice, QVariant::fromValue(choices), Editor::ChoicesRole);
    model.setData(choice, QVariant::fromValue(Editor::Kind::Choice), Editor::KindRole);
    model.setData(choice, "1");
    flag->setCheckable(true);

    ui::TuiTreeTable table(model, {0, 1, 2, 3});
    int repaints = 0;
    QObject::connect(&table, &ui::TuiTreeTable::repaintRequested, [&] { ++repaints; });
    auto expectRepaint = [&] {
        QCoreApplication::processEvents();
        if (repaints == 0) qFatal("Missing model repaint");
        repaints = 0;
    };
    const QRect body(2, 2, 64, 6); // header, four data rows, overflow marker
    auto contains = [](int y, const char *needle) {
        char line[81]{};
        mvinnstr(y, 0, line, 80);
        return QByteArray(line).contains(needle);
    };
    table.render(body);
    if (!contains(body.y(), "Choice") || !contains(body.bottom(), "more")) qFatal("Missing headers or more marker");
    table.handleKey(KEY_DOWN);
    if (table.currentIndex() != text) qFatal("Child missing from depth-first sequence");
    table.handleKey(KEY_RIGHT);
    table.handleKey(KEY_LEFT);
    table.handleKey(KEY_NPAGE);
    if (table.currentIndex() != model.index(4, 0)) qFatal("Page Down scroll distance");
    table.handleKey(KEY_END);
    table.render(body);
    if (!contains(body.bottom(), "more") || !contains(body.bottom() - 1, "parent 9")) qFatal("End scroll");
    table.handleKey(KEY_PPAGE);
    table.handleKey(KEY_UP);
    if (table.currentIndex() != model.index(4, 0)) qFatal("Page Up scroll distance");
    table.handleKey(KEY_HOME);
    if (table.currentIndex() != model.index(0, 0)) qFatal("Home selection");

    // A resize changes the hit regions. Column 3 now starts at x=32, previously x=50.
    const QRect narrow(2, 2, 40, 6);
    table.render(narrow);
    if (!table.handleMouse(4, 32, BUTTON1_CLICKED) || table.currentIndex() != flag->index())
        qFatal("Mouse selected wrong cell after resize");
    table.handleKey(' ');
    if (flag->checkState() != Qt::Checked) qFatal("Checkbox failed to commit");
    flag->setCheckable(false);
    table.handleKey(' ');
    if (flag->checkState() != Qt::Checked) qFatal("Readonly checkbox changed");

    model.setData(choice, "7", Editor::DefaultChoiceRole);
    table.select(choice);
    table.handleKey('\n');
    table.handleKey(KEY_END);
    table.render(narrow);
    if (!contains(3, "Label 8") || !contains(6, "Label 11")) qFatal("Popup did not scroll");
    table.handleMouse(4, 25, BUTTON1_CLICKED);
    if (choice.data(Qt::EditRole) != "9") qFatal("Scrolled popup click saved wrong choice");
    table.handleKey('\n');
    table.handleKey(KEY_UP);
    table.handleKey('\n');
    if (choice.data(Qt::EditRole) != "8") qFatal("Keyboard choice commit");

    model.setData(choice, "missing");
    table.handleKey('\n');
    table.handleKey('\n');
    if (choice.data(Qt::EditRole) != "7") qFatal("Unknown choice ignored the model default");

    table.select(size);
    table.handleKey('\n'); // 2 GB
    table.handleKey('m');  // 2048 MB
    table.handleKey(KEY_BACKSPACE);
    table.handleKey('7');
    table.handleKey('\n');
    if (size.data(Qt::EditRole).toLongLong() != 2047) qFatal("Conversion to MB");
    model.setData(size, 512);
    table.handleKey('\n');
    table.handleKey('g');
    table.handleKey(KEY_BACKSPACE); // change 0.5 GB to 0.6 GB
    table.handleKey('6');
    table.handleKey('\n');
    if (size.data(Qt::EditRole).toLongLong() != 614) qFatal("Fractional GB commit");
    table.handleKey('\n');
    table.handleKey('x');
    table.handleKey('\n');
    if (size.data(Qt::EditRole).toLongLong() != 0) qFatal("MAX did not commit zero");

    table.handleKey('\n');
    table.render(body);
    if (!contains(4, "MAX")) qFatal("Stored zero did not display as MAX");
    table.handleKey(27);

    model.setData(size, QVariant::fromValue(Editor::NumberRange{0, 9}), Editor::NumberRangeRole);
    table.handleKey('\n');
    table.handleKey('9');
    table.handleKey('9');
    table.handleKey('\n');
    if (table.editorKind() != Editor::Kind::Number || size.data().toInt() != 0) qFatal("Invalid number committed");
    table.handleKey(KEY_BACKSPACE);
    table.handleKey('\n');
    if (size.data().toInt() != 9) qFatal("Corrected number was not committed");
    expectRepaint();

    table.select(text);
    table.handleKey('\n');
    table.handleKey('!');
    model.insertRow(0, new QStandardItem("insert"));
    expectRepaint();
    table.render(body);
    table.handleKey('\n');
    if (child->text() != "child!") qFatal("Insertion redirected an edit");
    table.handleKey('\n');
    model.sort(0, Qt::DescendingOrder);
    expectRepaint();
    if (table.currentIndex() != child->index()) qFatal("Layout change lost the current cell");
    child->parent()->removeRow(child->row());
    expectRepaint();
    table.render(body);
    if (table.editorKind() != Editor::Kind::None || !table.currentIndex().isValid()) qFatal("Removal left a stale editor");
    model.clear();
    expectRepaint();
    table.render(body);
    if (table.currentIndex().isValid()) qFatal("Reset left a stale index");
}
