# Terminal controls

The installer builds these internal ncurses primitives into `minstall`.
`ui::TuiForm` uses text inputs, checkboxes, radio buttons, push buttons and
combo boxes to render shared wizard fields. `ui::TuiPartitions` uses the
same text inputs and buttons for the partition editor. Terminal dialogs go
through `ui::QMessageBox`, which uses `qtui::TMessageBox`.

For page previews and wizard tests, see the [installer development notes](../README.md#adding-a-wizard-page).
