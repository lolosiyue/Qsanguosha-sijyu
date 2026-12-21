#pragma once
#include <QString>
#include <functional>
class QWidget;

namespace QSanUpdates {
void startAutomaticUpdate(QWidget *window, const QString &dataRoot, std::function<bool()> atHome);
}
