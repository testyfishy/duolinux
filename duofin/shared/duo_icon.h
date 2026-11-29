#pragma once

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QString>

namespace duoshared {

QPixmap renderDualScreenAppIconPixmap(int size,
                                      const QColor &topGradStart,
                                      const QColor &topGradEnd,
                                      const QString &glyphKind);

QIcon createDualScreenAppIcon(const QColor &topGradStart,
                                const QColor &topGradEnd,
                                const QString &glyphKind);

} // namespace duoshared
