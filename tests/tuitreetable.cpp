#include <QCoreApplication>
#include <QStandardItemModel>
#include <clocale>
#include "qtui/displaytext.h"
#include "qtui/tcombobox.h"
#include "ui/tuitreetable.h"
#include "qtui/terminalinput.h"

static void checkTerminalText()
{
    std::setlocale(LC_CTYPE, "C");
    if (qtui::displayWidth(u"├▲") != 2 || qtui::displayLeft(u"├▲", 1) != u"├")
        qFatal("Printable glyphs disappeared in the C locale");
    if (!std::setlocale(LC_CTYPE, "C.UTF-8")) qFatal("UTF-8 locale unavailable");
    using qtui::displayWidth;
    using qtui::displayLeft;
    if (displayWidth(u"abc") != 3 || displayWidth(u"日本") != 4 || displayWidth(u"e\u0301") != 1
        || displayWidth(u"├─▲▼") != 4 || displayWidth(u"a\tb") != 2 || displayWidth(u"𠀀") != 2)
        qFatal("Incorrect terminal column width");
    if (displayLeft(u"日本", 3) != u"日" || displayLeft(u"e\u0301界", 1) != u"e\u0301"
        || displayLeft(u"a\tb", 2) != u"ab" || displayLeft(u"𠀀", 1) != u"" || displayLeft(u"𠀀", 2) != u"𠀀")
        qFatal("Column truncation broke a character");

    qtui::TLineEdit edit(QStringLiteral("a界e\u0301𠀀"));
    edit.setPosition(1, 2);
    edit.setWidth(8);
    edit.setFocus(true);
    edit.show();
    edit.render();
    if (getcurx(stdscr) != 9) qFatal("Cursor measured code units instead of columns");
    wchar_t cells[16]{};
    if (mvinnwstr(1, 3, cells, 12) == ERR || !QString::fromWCharArray(cells).startsWith(edit.text()))
        qFatal("Terminal editor lost wide or combining characters while drawing");
    edit.setWidth(4);
    edit.render();
    if (getcurx(stdscr) != 6) qFatal("Resized editor did not scroll by columns");
    edit.setWidth(8);
    edit.render();
    if (getcurx(stdscr) != 9) qFatal("Growing the editor left text scrolled out of view");
    edit.setWidth(4);
    edit.render();
    edit.handleKey(KEY_LEFT);
    edit.render();
    if (getcurx(stdscr) != 4) qFatal("Left arrow split a supplementary character");
    edit.handleKey(KEY_BACKSPACE);
    if (edit.text() != u"a界𠀀") qFatal("Backspace split a combining sequence");
    edit.handleKey(KEY_HOME);
    edit.handleMouse(1, 5); // Second display cell of 界.
    edit.handleKey(KEY_DC);
    if (edit.text() != u"a𠀀") qFatal("Click on a wide character picked the wrong position");

    auto wideKey = [](wchar_t character) {
        if (unget_wch(character) == ERR) qFatal("Could not queue wide character");
        return qtui::readKey(stdscr);
    };
    edit.clear();
    edit.setEchoMode(qtui::TLineEdit::Password);
    edit.setWidth(8);
    edit.setMaxLength(5); // UTF-16 units: one BMP, one supplementary, one combining sequence.
    const int breve = wideKey(L'Ă');
    if (breve == KEY_DOWN || !qtui::isTextKey(breve)) qFatal("Unicode collided with KEY_DOWN");
    edit.handleKey(breve);
    edit.handleKey(wideKey(L'𠀀'));
    edit.handleKey('e');
    edit.handleKey(wideKey(L'\u0301'));
    if (edit.text() != u"Ă𠀀e\u0301") qFatal("Wide input did not round-trip");
    edit.render();
    if (getcurx(stdscr) != 6 || (mvinch(1, 5) & A_CHARTEXT) != '*' || (mvinch(1, 6) & A_CHARTEXT) != ' ')
        qFatal("Password cursor or masking disagreed with its three graphemes");
    edit.handleKey(KEY_BACKSPACE);
    edit.setMaxLength(4);
    edit.handleKey(wideKey(L'𠀀'));
    if (edit.text() != u"Ă𠀀") qFatal("Backspace or the length limit split a grapheme");
    edit.handleKey(wideKey(L'\u0378')); // Unassigned.
    if (edit.text() != u"Ă𠀀") qFatal("Accepted an unassigned code point");
    edit.clear();
    edit.setMaxLength(5);
    for (wchar_t character : {L'👩', L'\u200d', L'🔬'}) edit.handleKey(wideKey(character));
    edit.render();
    if (edit.text() != u"👩\u200d🔬" || getcurx(stdscr) != 4) qFatal("Joined emoji should occupy one password cell");
    edit.handleKey(KEY_BACKSPACE);
    edit.handleKey(wideKey(L'\u200c'));
    edit.handleKey(wideKey(L'\u202e')); // Bidi override.
    if (edit.text() != u"\u200c") qFatal("Incorrect handling of Unicode join or bidi controls");
    for (int key : {int('\t'), KEY_MOUSE, KEY_RESIZE, KEY_DOWN, 600, 601}) {
        if (ungetch(key) == ERR || qtui::readKey(stdscr) != key) qFatal("Plain or function key was remapped");
    }

    qtui::TComboBox combo;
    for (int i = 0; i < 14; ++i) combo.addItem(QString::number(i));
    combo.setCurrentIndex(10);
    combo.setPosition(6, 3);
    combo.show();
    combo.showPopup();
    combo.renderPopup(4, 20); // Below the editor.
    combo.setPosition(14, 3);
    combo.renderPopup(4, 15); // Now above the editor, showing options 6..13.
    if (!combo.handleMouse(5, 5) || combo.currentIndex() != 6)
        qFatal("Resized popup mouse geometry did not match the displayed options");
}

void checkTuiTreeTable()
{
    checkTerminalText();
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
    if (unget_wch(L'Ă') == ERR) qFatal("Could not queue non-numeric text");
    table.handleKey(qtui::readKey(stdscr));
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
