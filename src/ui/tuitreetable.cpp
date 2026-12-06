#include "qtui/displaytext.h"
#include "tuitreetable.h"
#include <QTimer>
#include <algorithm>
#include <cmath>
#include "qtui/terminalinput.h"

namespace ui {
using namespace Qt::Literals::StringLiterals;
using ItemEditor::Kind;

TuiTreeTable::TuiTreeTable(QAbstractItemModel &model, QList<int> columns, RowFilter include, QObject *parent)
    : QObject(parent), model(&model), columns(std::move(columns)), include(std::move(include))
{
    connect(&model, &QAbstractItemModel::dataChanged, this, &TuiTreeTable::invalidate);
    connect(&model, &QAbstractItemModel::headerDataChanged, this, &TuiTreeTable::invalidate);
    connect(&model, &QAbstractItemModel::columnsInserted, this, &TuiTreeTable::invalidate);
    connect(&model, &QAbstractItemModel::columnsRemoved, this, &TuiTreeTable::invalidate);
    connect(&model, &QAbstractItemModel::columnsMoved, this, &TuiTreeTable::invalidate);
    connect(&model, &QAbstractItemModel::layoutChanged, this, &TuiTreeTable::invalidate);
    connect(&model, &QAbstractItemModel::rowsInserted, this, &TuiTreeTable::invalidate);
    connect(&model, &QAbstractItemModel::rowsRemoved, this, &TuiTreeTable::invalidate);
    connect(&model, &QAbstractItemModel::rowsMoved, this, &TuiTreeTable::invalidate);
    connect(&model, &QAbstractItemModel::modelReset, this, &TuiTreeTable::invalidate);
    connect(&model, &QObject::destroyed, this, &TuiTreeTable::invalidate);
}

void TuiTreeTable::invalidate()
{
    dirty = true;
    if (repaintQueued) return;
    repaintQueued = true;
    // Coalesce model notifications until control returns to a Qt event loop.
    QTimer::singleShot(0, this, [this] {
        repaintQueued = false;
        emit repaintRequested();
    });
}

void TuiTreeTable::syncRows()
{
    if (!dirty) return;
    dirty = false;
    rows.clear();
    auto visit = [&](auto &self, const QModelIndex &parent, int depth) -> void {
        for (int i = 0; i < model->rowCount(parent); ++i) {
            const auto idx = model->index(i, 0, parent);
            if (!include || include(idx)) rows.append({idx, depth});
            self(self, idx, depth + 1);
        }
    };
    if (model) visit(visit, {}, 0);
    if (current.isValid()) {
        const auto first = QModelIndex(current).siblingAtColumn(0);
        for (int i = 0; i < rows.size(); ++i) {
            if (rows[i].index == first) {
                row = i;
                break;
            }
        }
    }
    selectCell(row, column);
    if (kind != Kind::None && (!edited.isValid() || edited != current
            || !edited.flags().testFlags(Qt::ItemIsEnabled | Qt::ItemIsEditable) || edited.data(ItemEditor::KindRole).value<Kind>() != kind))
        cancelEdit();
}

void TuiTreeTable::selectCell(int r, int c)
{
    if (rows.isEmpty() || columns.isEmpty()) {
        current = QModelIndex();
        row = scroll = 0;
        return;
    }
    row = qBound(0, r, int(rows.size()) - 1);
    column = qBound(0, c, int(columns.size()) - 1);
    current = rows[row].index.siblingAtColumn(columns[column]);
    const int count = qMax(1, capacity());
    scroll = qBound(qMax(0, row - count + 1), scroll, qMin(row, qMax(0, int(rows.size()) - count)));
}

QModelIndex TuiTreeTable::currentIndex()
{
    syncRows();
    return current;
}

void TuiTreeTable::setCurrentColumn(int modelColumn)
{
    const int c = columns.indexOf(modelColumn);
    if (c < 0) return;
    column = c;
    syncRows();
    selectCell(row, c);
}

void TuiTreeTable::select(const QModelIndex &index)
{
    syncRows();
    if (!index.isValid() || index.model() != model) return;
    const int c = columns.indexOf(index.column());
    if (c < 0) return;
    const auto first = index.siblingAtColumn(0);
    for (int i = 0; i < rows.size(); ++i) {
        if (rows[i].index == first) {
            cancelEdit();
            selectCell(i, c);
            return;
        }
    }
}

QRect TuiTreeTable::cellRect(int r, int c) const
{
    const int left = body.left() + c * body.width() / columns.size();
    const int right = body.left() + (c + 1) * body.width() / columns.size();
    return {left, body.top() + 1 + r - scroll, right - left, 1};
}

static void drawText(const QRect &cell, const QString &text)
{
    if (cell.width() > 0) mvaddstr(cell.y(), cell.x(), qtui::displayLeft(text, cell.width()).toUtf8().constData());
}

void TuiTreeTable::render(const QRect &rect)
{
    body = rect;
    syncRows();
    selectCell(row, column); // Recompute the visible range on resize.
    if (body.isEmpty()) return;
    for (int y = body.top(); y <= body.bottom(); ++y) mvhline(y, body.x(), ' ', body.width());
    if (!model || columns.isEmpty()) return;
    for (int c = 0; c < columns.size(); ++c) {
        const auto heading = cellRect(scroll - 1, c).adjusted(0, 0, -1, 0);
        attron(A_BOLD | A_UNDERLINE);
        drawText(heading, model->headerData(columns[c], Qt::Horizontal).toString());
        attroff(A_BOLD | A_UNDERLINE);
    }
    for (int r = scroll; r < rows.size() && r < scroll + capacity(); ++r) {
        for (int c = 0; c < columns.size(); ++c) {
            const auto idx = rows[r].index.siblingAtColumn(columns[c]);
            const auto cell = cellRect(r, c).adjusted(0, 0, -1, 0);
            if (cell.isEmpty()) continue;
            const QVariant checked = idx.data(Qt::CheckStateRole);
            QString text = idx.data().toString();
            if (checked.isValid()) text = checked.toInt() == Qt::Checked ? u"[X]"_s : u"[ ]"_s;
            if (text.isEmpty() && (idx.flags() & Qt::ItemIsEditable)) text = u"-"_s;
            if (c == 0 && rows[r].depth) text.prepend(QString(rows[r].depth * 2, ' ') + u"├─"_s);
            if (idx == current) attron(A_REVERSE);
            mvhline(cell.y(), cell.x(), ' ', cell.width());
            drawText(cell, text);
            if (idx == current) attroff(A_REVERSE);
        }
    }
    const bool above = scroll > 0;
    const bool below = scroll + capacity() < rows.size();
    const int markerWidth = above && below ? body.width() / 2 : body.width();
    //: %1 is the up or down arrow indicating more rows in that direction.
    const QString more = tr("%1 more");
    if (above) drawText(QRect(body.left(), body.bottom(), markerWidth, 1), more.arg(u"▲"_s));
    if (below) {
        const QString down = qtui::displayLeft(more.arg(u"▼"_s), markerWidth);
        const int width = qtui::displayWidth(down);
        drawText(QRect(body.right() - width + 1, body.bottom(), width, 1), down);
    }
    renderEditor();
}

QList<ItemEditor::Choice> TuiTreeTable::choices() const
{
    return edited.data(ItemEditor::ChoicesRole).value<QList<ItemEditor::Choice>>();
}

bool TuiTreeTable::editingSize() const
{
    return kind == Kind::Number && edited.data(ItemEditor::NumberRangeRole).value<ItemEditor::NumberRange>().sizeInMiB;
}

static QString sizeText(double value)
{
    QString text = QString::number(value, 'f', 1);
    if (text.endsWith(".0"_L1)) text.chop(2);
    return text;
}

bool TuiTreeTable::beginEdit()
{
    if (!current.isValid() || !current.flags().testFlags(Qt::ItemIsEnabled | Qt::ItemIsEditable)) return false;
    kind = current.data(ItemEditor::KindRole).value<Kind>();
    if (kind == Kind::None) return false;
    edited = current;
    const QVariant value = edited.data(Qt::EditRole);
    if (kind == Kind::Choice) {
        const auto options = choices();
        if (options.isEmpty()) { cancelEdit(); return false; }
        auto selected = std::ranges::find(options, value.toString(), &ItemEditor::Choice::value);
        if (selected == options.end()) {
            const auto fallback = edited.data(ItemEditor::DefaultChoiceRole);
            if (fallback.isValid())
                selected = std::ranges::find(options, fallback.toString(), &ItemEditor::Choice::value);
        }
        choice = selected == options.end() ? 0 : int(selected - options.begin());
    } else {
        QString text = value.toString();
        if (kind == Kind::Number) {
            const auto range = edited.data(ItemEditor::NumberRangeRole).value<ItemEditor::NumberRange>();
            gibibytes = range.sizeInMiB && value.toDouble() >= 1024;
            if (range.zeroMeansMax && value.isValid() && value.toDouble() == 0) text = u"MAX"_s;
            else if (gibibytes) text = sizeText(value.toDouble() / 1024);
        }
        input.setText(text);
        input.setFocus(true);
        input.show();
    }
    return true;
}

void TuiTreeTable::cancelEdit()
{
    edited = QModelIndex();
    kind = Kind::None;
    popup = {};
    input.hide();
}

void TuiTreeTable::renderEditor()
{
    popup = {};
    if (kind == Kind::None || !edited.isValid() || capacity() == 0) return;
    const auto cell = cellRect(row, column);
    if (kind == Kind::Choice) {
        const auto options = choices();
        if (options.isEmpty()) { cancelEdit(); return; }
        choice = qBound(0, choice, int(options.size()) - 1);
        const int height = std::min({8, capacity(), int(options.size())});
        firstChoice = qBound(0, choice - height / 2, int(options.size()) - height);
        popup = QRect(cell.x(), qMin(cell.y() + 1, body.bottom() - height), cell.width(), height);
        for (int i = 0; i < height; ++i) {
            const int attrs = (firstChoice + i == choice) ? A_BOLD : A_REVERSE;
            attron(attrs);
            auto text = options[firstChoice + i].label;
            if (text.isEmpty()) text = u"-"_s;
            mvhline(popup.y() + i, popup.x(), ' ', popup.width());
            drawText({popup.x(), popup.y() + i, popup.width(), 1}, text);
            attroff(attrs);
        }
    } else {
        const int suffixWidth = editingSize() ? 3 : 0;
        if (cell.width() < 4 + suffixWidth) return;
        input.setPosition(cell.y(), cell.x());
        input.setWidth(cell.width() - 3 - suffixWidth);
        input.render();
        if (suffixWidth) mvaddstr(cell.y(), cell.right() - 2, gibibytes ? "GB" : "MB");
        input.showCursor();
    }
}

void TuiTreeTable::commit(const QVariant &value)
{
    const QPersistentModelIndex target = edited;
    if (!model || !target.isValid() || !target.flags().testFlags(Qt::ItemIsEnabled | Qt::ItemIsEditable)) {
        cancelEdit();
        return;
    }
    if (!model->setData(target, value, Qt::EditRole)) { beep(); return; }
    cancelEdit();
    if (target.isValid()) emit committed(target);
}

void TuiTreeTable::editKey(int key)
{
    if (key == 27) { cancelEdit(); return; }
    const bool enter = key == '\n' || key == KEY_ENTER;
    if (kind == Kind::Choice) {
        const auto options = choices();
        if (options.isEmpty()) { cancelEdit(); return; }
        choice = qBound(0, choice, int(options.size()) - 1);
        if (enter) commit(options[choice].value);
        else if (key == KEY_DOWN || key == KEY_UP) choice = qBound(0, choice + (key == KEY_UP ? -1 : 1), int(options.size()) - 1);
        else if (key == KEY_HOME) choice = 0;
        else if (key == KEY_END) choice = options.size() - 1;
        else if (key == KEY_LEFT || key == KEY_RIGHT) {
            const int dir = key == KEY_LEFT ? -1 : 1;
            for (int c = column + dir; c >= 0 && c < columns.size(); c += dir) {
                if (rows[row].index.siblingAtColumn(columns[c]).data(ItemEditor::KindRole).value<Kind>() == Kind::Choice) {
                    cancelEdit();
                    selectCell(row, c);
                    beginEdit();
                    break;
                }
            }
        }
        return;
    }
    if (kind == Kind::Text) {
        if (enter) commit(input.text());
        else input.handleKey(key);
        return;
    }

    const auto range = edited.data(ItemEditor::NumberRangeRole).value<ItemEditor::NumberRange>();
    const bool max = range.zeroMeansMax && input.text() == "MAX"_L1;
    if (enter) {
        if (max) { commit(0); return; }
        bool ok;
        if (!range.sizeInMiB) {
            const auto value = input.text().toLongLong(&ok);
            if (ok && value >= range.minimum && value <= range.maximum) commit(value);
            else beep();
            return;
        }
        const double value = input.text().toDouble(&ok) * (gibibytes ? 1024 : 1);
        if (!ok || !std::isfinite(value) || value < range.minimum) beep();
        else if (value >= range.maximum && range.zeroMeansMax) commit(0);
        else if (value <= range.maximum) commit(std::llround(value));
        else beep();
    } else if (range.zeroMeansMax && (key == 'x' || key == 'X')) {
        input.setText(u"MAX"_s);
    } else if (range.sizeInMiB && (key == 'g' || key == 'G' || key == 'm' || key == 'M')) {
        const bool toGiB = key == 'g' || key == 'G';
        bool ok;
        const double value = input.text().toDouble(&ok);
        if (ok && !max && toGiB != gibibytes) input.setText(sizeText(toGiB ? value / 1024 : value * 1024));
        gibibytes = toGiB;
    } else if (key < ' ' || (key >= 127 && !qtui::isTextKey(key)) || (key >= '0' && key <= '9') || (range.minimum < 0 && key == '-')
               || (range.sizeInMiB && (key == '.' || key == ','))) {
        input.handleKey(key == ',' ? '.' : key);
    } else beep();
}

bool TuiTreeTable::toggle(const QModelIndex &index)
{
    if (!model || !index.isValid() || index.model() != model
        || !index.flags().testFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable)) return false;
    const auto state = index.data(Qt::CheckStateRole);
    return state.isValid() && model->setData(index, state.toInt() == Qt::Checked ? Qt::Unchecked : Qt::Checked, Qt::CheckStateRole);
}

bool TuiTreeTable::handleKey(int key)
{
    syncRows();
    if (kind != Kind::None) { editKey(key); return true; }
    if (!current.isValid()) return false;
    switch (key) {
    case KEY_UP: selectCell(row - 1, column); break;
    case KEY_DOWN: selectCell(row + 1, column); break;
    case KEY_LEFT: selectCell(row, column - 1); break;
    case KEY_RIGHT: selectCell(row, column + 1); break;
    case KEY_HOME: selectCell(0, column); break;
    case KEY_END: selectCell(rows.size() - 1, column); break;
    case KEY_PPAGE: selectCell(row - qMax(1, capacity()), column); break;
    case KEY_NPAGE: selectCell(row + qMax(1, capacity()), column); break;
    case ' ': return toggle(current);
    case KEY_ENTER:
    case '\n':
        if (!beginEdit()) emit activated(current);
        break;
    default: return false;
    }
    return true;
}

bool TuiTreeTable::handleMouse(int y, int x, int state)
{
    syncRows();
    if (kind == Kind::Choice && popup.contains(x, y)) {
        const auto options = choices();
        const int i = firstChoice + y - popup.y();
        if (i < options.size()) commit(options[i].value);
        return true;
    }
    if (kind != Kind::None && kind != Kind::Choice && input.handleMouse(y, x)) return true;
    if (!body.contains(x, y) || columns.isEmpty()) return false;
    const int r = scroll + y - body.top() - 1;
    if (y <= body.top() || y >= body.bottom() || r >= rows.size()) return false;
    for (int c = 0; c < columns.size(); ++c) {
        if (!cellRect(r, c).contains(x, y)) continue;
        cancelEdit();
        selectCell(r, c);
        if (state & BUTTON1_DOUBLE_CLICKED) handleKey('\n');
        return true;
    }
    return false;
}

} // namespace ui
