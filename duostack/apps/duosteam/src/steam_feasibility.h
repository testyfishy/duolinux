#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QtGlobal>

namespace duosteam {

// ---------------------------------------------------------------------------
// Honest Asymmetric Fuzzy-Logic PC Requirements Screener
//   - ONLY flags untested games as Unlikely Playable when published Steam Store
//     minimum PC specs clearly overwhelm Retroid Pocket Duo Lite
//     (SM6125 / 5.3 GiB RAM / Adreno 610 / ARM64 Wine+FEX).
//   - NEVER guesses Playable or Verified — games with score < 70 stay Untested.
// ---------------------------------------------------------------------------
struct FeasibilityReport {
    bool screened = false;
    int score = 0;
    bool unlikelyPlayable = false;
    int minRamGb = 0;
    int minStorageGb = 0;
    int minVramGb = 0;
    QString detectedGpu;
    bool dx12Only = false;
    bool vrOnly = false;
    bool kernelAntiCheat = false;
    QString reasonSummary;

    QJsonObject toJson() const {
        QJsonObject o;
        o.insert(QStringLiteral("screened"), screened);
        o.insert(QStringLiteral("score"), score);
        o.insert(QStringLiteral("unlikelyPlayable"), unlikelyPlayable);
        o.insert(QStringLiteral("minRamGb"), minRamGb);
        o.insert(QStringLiteral("minStorageGb"), minStorageGb);
        o.insert(QStringLiteral("minVramGb"), minVramGb);
        o.insert(QStringLiteral("detectedGpu"), detectedGpu);
        o.insert(QStringLiteral("dx12Only"), dx12Only);
        o.insert(QStringLiteral("vrOnly"), vrOnly);
        o.insert(QStringLiteral("kernelAntiCheat"), kernelAntiCheat);
        o.insert(QStringLiteral("reasonSummary"), reasonSummary);
        return o;
    }

    static FeasibilityReport fromJson(const QJsonObject &o) {
        FeasibilityReport r;
        r.screened = o.value(QStringLiteral("screened")).toBool(false);
        r.score = o.value(QStringLiteral("score")).toInt(0);
        r.unlikelyPlayable = o.value(QStringLiteral("unlikelyPlayable")).toBool(false);
        r.minRamGb = o.value(QStringLiteral("minRamGb")).toInt(0);
        r.minStorageGb = o.value(QStringLiteral("minStorageGb")).toInt(0);
        r.minVramGb = o.value(QStringLiteral("minVramGb")).toInt(0);
        r.detectedGpu = o.value(QStringLiteral("detectedGpu")).toString();
        r.dx12Only = o.value(QStringLiteral("dx12Only")).toBool(false);
        r.vrOnly = o.value(QStringLiteral("vrOnly")).toBool(false);
        r.kernelAntiCheat = o.value(QStringLiteral("kernelAntiCheat")).toBool(false);
        r.reasonSummary = o.value(QStringLiteral("reasonSummary")).toString();
        return r;
    }
};

constexpr int kUnlikelyPlayableThreshold = 70;

FeasibilityReport evaluatePcRequirementsFeasibility(const QString &minHtml,
                                                    const QStringList &categories = {},
                                                    const QString &title = {});

} // namespace duosteam
