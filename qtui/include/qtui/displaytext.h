#pragma once

#include <QString>

namespace qtui {

int displayWidth(QStringView text);
int graphemeCount(QStringView text);
QString displayLeft(QStringView text, int columns);
QString displayElided(QStringView text, int columns);
bool terminalTooSmall();
void drawSizeHint();

} // namespace qtui
