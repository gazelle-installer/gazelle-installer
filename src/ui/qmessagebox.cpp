#include "qmessagebox.h"
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextList>

namespace ui {

static QString terminalText(const QString &text)
{
    if (!Qt::mightBeRichText(text)) return text;
    QTextDocument document;
    document.setHtml(text);
    // toPlainText keeps list items on separate lines, but omits their markers.
    for (auto block = document.begin(); block.isValid(); block = block.next()) {
        if (const auto *list = block.textList()) {
            const int depth = qMax(1, list->format().indent());
            QTextCursor(block).insertText(QString(2 * (depth - 1), u' ') + QStringLiteral("- "));
        }
    }
    return document.toPlainText();
}

QMessageBox::StandardButton QMessageBox::critical(QWidget* parent, const QString& title, const QString& text,
                                                  StandardButtons buttons, StandardButton defaultButton)
{
    return showMessageBox(parent, Critical, title, text, buttons, defaultButton);
}

QMessageBox::StandardButton QMessageBox::warning(QWidget* parent, const QString& title, const QString& text,
                                                 StandardButtons buttons, StandardButton defaultButton)
{
    return showMessageBox(parent, Warning, title, text, buttons, defaultButton);
}

QMessageBox::StandardButton QMessageBox::information(QWidget* parent, const QString& title, const QString& text,
                                                     StandardButtons buttons, StandardButton defaultButton)
{
    return showMessageBox(parent, Information, title, text, buttons, defaultButton);
}

QMessageBox::StandardButton QMessageBox::question(QWidget* parent, const QString& title, const QString& text,
                                                  StandardButtons buttons, StandardButton defaultButton)
{
    return showMessageBox(parent, Question, title, text, buttons, defaultButton);
}

QMessageBox::StandardButton QMessageBox::showMessageBox(QWidget* parent, Icon icon, const QString& title,
                                                        const QString& text, StandardButtons buttons,
                                                        StandardButton defaultButton)
{
    if (Context::isGUI()) {
        ::QMessageBox::Icon qtIcon = ::QMessageBox::NoIcon;
        switch (icon) {
            case Information: qtIcon = ::QMessageBox::Information; break;
            case Warning: qtIcon = ::QMessageBox::Warning; break;
            case Critical: qtIcon = ::QMessageBox::Critical; break;
            case Question: qtIcon = ::QMessageBox::Question; break;
            default: break;
        }

        ::QMessageBox dialog(qtIcon, title, text, toQtButtons(buttons), parent);
        dialog.setDefaultButton(toQtButton(defaultButton));
        return fromQtButton(static_cast<::QMessageBox::StandardButton>(dialog.exec()));
    } else {
        Context::TerminalModal modal;
        qtui::TMessageBox::Icon tuiIcon = qtui::TMessageBox::NoIcon;
        switch (icon) {
            case Information: tuiIcon = qtui::TMessageBox::Information; break;
            case Warning: tuiIcon = qtui::TMessageBox::Warning; break;
            case Critical: tuiIcon = qtui::TMessageBox::Critical; break;
            case Question: tuiIcon = qtui::TMessageBox::Question; break;
            default: break;
        }

        const QString plain = terminalText(text);
        qtui::TMessageBox::StandardButton result;
        if (tuiIcon == qtui::TMessageBox::Critical) {
            result = qtui::TMessageBox::critical(nullptr, title, plain, toTuiButtons(buttons), toTuiButton(defaultButton));
        } else if (tuiIcon == qtui::TMessageBox::Warning) {
            result = qtui::TMessageBox::warning(nullptr, title, plain, toTuiButtons(buttons), toTuiButton(defaultButton));
        } else {
            // Both Information and Question use information
            result = qtui::TMessageBox::information(nullptr, title, plain, toTuiButtons(buttons), toTuiButton(defaultButton));
        }

        return fromTuiButton(result);
    }
}

::QMessageBox::StandardButton QMessageBox::toQtButton(StandardButton button)
{
    switch (button) {
        case Ok: return ::QMessageBox::Ok;
        case Cancel: return ::QMessageBox::Cancel;
        case Yes: return ::QMessageBox::Yes;
        case No: return ::QMessageBox::No;
        default: return ::QMessageBox::NoButton;
    }
}

::QMessageBox::StandardButtons QMessageBox::toQtButtons(StandardButtons buttons)
{
    ::QMessageBox::StandardButtons result;
    if (buttons & Ok) result |= ::QMessageBox::Ok;
    if (buttons & Cancel) result |= ::QMessageBox::Cancel;
    if (buttons & Yes) result |= ::QMessageBox::Yes;
    if (buttons & No) result |= ::QMessageBox::No;
    return result;
}

QMessageBox::StandardButton QMessageBox::fromQtButton(::QMessageBox::StandardButton button)
{
    switch (button) {
        case ::QMessageBox::Ok: return Ok;
        case ::QMessageBox::Cancel: return Cancel;
        case ::QMessageBox::Yes: return Yes;
        case ::QMessageBox::No: return No;
        default: return NoButton;
    }
}

qtui::TMessageBox::StandardButton QMessageBox::toTuiButton(StandardButton button)
{
    switch (button) {
        case Ok: return qtui::TMessageBox::Ok;
        case Cancel: return qtui::TMessageBox::Cancel;
        case Yes: return qtui::TMessageBox::Yes;
        case No: return qtui::TMessageBox::No;
        default: return qtui::TMessageBox::NoButton;
    }
}

qtui::TMessageBox::StandardButtons QMessageBox::toTuiButtons(StandardButtons buttons)
{
    qtui::TMessageBox::StandardButtons result;
    if (buttons & Ok) result |= qtui::TMessageBox::Ok;
    if (buttons & Cancel) result |= qtui::TMessageBox::Cancel;
    if (buttons & Yes) result |= qtui::TMessageBox::Yes;
    if (buttons & No) result |= qtui::TMessageBox::No;
    return result;
}

QMessageBox::StandardButton QMessageBox::fromTuiButton(qtui::TMessageBox::StandardButton button)
{
    switch (button) {
        case qtui::TMessageBox::Ok: return Ok;
        case qtui::TMessageBox::Cancel: return Cancel;
        case qtui::TMessageBox::Yes: return Yes;
        case qtui::TMessageBox::No: return No;
        default: return NoButton;
    }
}

} // namespace ui
