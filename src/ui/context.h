#pragma once

#include <QtCore/QObject>
#include <QtCore/QString>

namespace ui {

class Context : public QObject
{
    Q_OBJECT

public:
    enum Mode {
        GUI,
        TUI
    };

    static Context* instance();

    static void setMode(Mode mode);
    static Mode mode();
    static bool isGUI();
    static bool isTUI();
    static bool detectXDisplay();

    // Force TUI mode (for --tui flag)
    static void forceTUI();

    // Give a blocking terminal dialog exclusive ownership of input and drawing.
    class TerminalModal {
    public:
        TerminalModal();
        ~TerminalModal();
        Q_DISABLE_COPY_MOVE(TerminalModal)
    };

signals:
    void terminalModalChanged(bool active);

private:
    Context();
    ~Context() override;

    Mode m_mode;
    int modalDepth = 0;

    static Context* s_instance;
};

} // namespace ui
