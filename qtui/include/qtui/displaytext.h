#pragma once

#include <QStringList>

namespace qtui {

int displayWidth(QStringView text);
int graphemeCount(QStringView text);
QString displayLeft(QStringView text, int columns);
QString displayElided(QStringView text, int columns);
QStringList displayWrapped(QStringView text, int columns);
void initColors();
bool terminalTooSmall();
void drawSizeHint();

} // namespace qtui
