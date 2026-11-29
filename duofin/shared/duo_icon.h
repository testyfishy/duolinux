#pragma once

#include "duo_theme.h"

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QString>

namespace duoshared {

QPixmap renderDualScreenAppIconPixmap(int size,
                                      const QColor &topGradStart,
                                      const QColor &topGradEnd,
                                      const QString &glyphKind);

QPixmap renderDualScreenAppIconPixmap(int size, AppId id);

QIcon createDualScreenAppIcon(const QColor &topGradStart,
                                const QColor &topGradEnd,
                                const QString &glyphKind);

QIcon createDualScreenAppIcon(AppId id);

} // namespace duoshared
