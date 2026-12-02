#include "steam_feasibility.h"

#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace duosteam {

namespace {

QString stripHtmlToLines(const QString &html) {
    QString s = html;
    static const QRegularExpression breakRe(
        QStringLiteral(R"(<(?:/?(?:br|li|p|div|tr|ul|ol)\b[^>]*)/?>)"),
        QRegularExpression::CaseInsensitiveOption);
    s.replace(breakRe, QStringLiteral("\n"));

    static const QRegularExpression tagRe(QStringLiteral(R"(<[^>]+>)"));
    s.replace(tagRe, QStringLiteral(" "));

    // Decode common HTML entities cleanly
    s.replace(QStringLiteral("&nbsp;"), QStringLiteral(" "), Qt::CaseInsensitive);
    s.replace(QStringLiteral("&amp;"), QStringLiteral("&"), Qt::CaseInsensitive);
    s.replace(QStringLiteral("&lt;"), QStringLiteral("<"), Qt::CaseInsensitive);
    s.replace(QStringLiteral("&gt;"), QStringLiteral(">"), Qt::CaseInsensitive);
    s.replace(QStringLiteral("&quot;"), QStringLiteral("\""), Qt::CaseInsensitive);
    s.replace(QStringLiteral("&#39;"), QStringLiteral("'"), Qt::CaseInsensitive);
    s.replace(QStringLiteral("&apos;"), QStringLiteral("'"), Qt::CaseInsensitive);
    s.replace(QStringLiteral("&reg;"), QString(), Qt::CaseInsensitive);
    s.replace(QStringLiteral("&#174;"), QString(), Qt::CaseInsensitive);
    s.replace(QStringLiteral("&trade;"), QString(), Qt::CaseInsensitive);
    s.replace(QStringLiteral("&#8482;"), QString(), Qt::CaseInsensitive);
    s.replace(QStringLiteral("&copy;"), QString(), Qt::CaseInsensitive);
    s.replace(QChar(0x00A0), QLatin1Char(' '));
    s.replace(QChar(0x00AE), QLatin1Char(' '));
    s.replace(QChar(0x2122), QLatin1Char(' '));

    QStringList outLines;
    const QStringList rawLines = s.split(QLatin1Char('\n'));
    static const QRegularExpression multiSpaceRe(QStringLiteral(R"([ \t\r]+)"));
    for (QString ln : rawLines) {
        ln.replace(multiSpaceRe, QStringLiteral(" "));
        ln = ln.trimmed();
        if (!ln.isEmpty())
            outLines.append(ln);
    }
    return outLines.join(QLatin1Char('\n'));
}

QString extractFieldValue(const QStringList &lines, const QStringList &prefixes) {
    for (const QString &ln : lines) {
        const QString low = ln.toLower();
        for (const QString &pref : prefixes) {
            if (!low.startsWith(pref))
                continue;
            if (low.size() > pref.size()) {
                const QChar nextCh = low.at(pref.size());
                if (nextCh != QLatin1Char(':') && !nextCh.isSpace())
                    continue;
            }
            QString val = ln.mid(pref.size()).trimmed();
            if (val.startsWith(QLatin1Char(':')))
                val = val.mid(1).trimmed();
            return val;
        }
    }
    return {};
}

int parseSizeGb(const QString &text, bool allowMb) {
    static const QRegularExpression sizeRe(
        QStringLiteral(R"((\d+(?:\.\d+)?)\s*(TB|GB|MB)\b)"),
        QRegularExpression::CaseInsensitiveOption);
    auto it = sizeRe.globalMatch(text);
    int bestGb = 0;
    while (it.hasNext()) {
        const auto m = it.next();
        const double val = m.captured(1).toDouble();
        const QString unit = m.captured(2).toUpper();
        int gb = 0;
        if (unit == QLatin1String("TB")) {
            gb = static_cast<int>(std::lround(val * 1024.0));
        } else if (unit == QLatin1String("GB")) {
            gb = static_cast<int>(std::lround(val));
        } else if (allowMb && unit == QLatin1String("MB")) {
            if (val >= 1024.0)
                gb = static_cast<int>(std::lround(val / 1024.0));
            else if (val >= 512.0)
                gb = 1;
        }
        if (gb > bestGb)
            bestGb = gb;
    }
    return bestGb;
}

int parseMinSizeGbFromAlternatives(const QString &text, bool allowMb) {
    static const QRegularExpression sizeRe(
        QStringLiteral(R"((\d+(?:\.\d+)?)\s*(TB|GB|MB)\b)"),
        QRegularExpression::CaseInsensitiveOption);
    auto it = sizeRe.globalMatch(text);
    int minGb = 0;
    while (it.hasNext()) {
        const auto m = it.next();
        const double val = m.captured(1).toDouble();
        const QString unit = m.captured(2).toUpper();
        int gb = 0;
        if (unit == QLatin1String("TB")) {
            gb = static_cast<int>(std::lround(val * 1024.0));
        } else if (unit == QLatin1String("GB")) {
            gb = static_cast<int>(std::lround(val));
        } else if (allowMb && unit == QLatin1String("MB")) {
            if (val >= 1024.0)
                gb = static_cast<int>(std::lround(val / 1024.0));
            else if (val >= 512.0)
                gb = 1;
        }
        if (gb > 0 && (minGb == 0 || gb < minGb))
            minGb = gb;
    }
    return minGb;
}

struct GpuEvalResult {
    int score = 0;
    int vramGb = 0;
    QString detectedLabel;
};

GpuEvalResult evaluateGpuText(const QString &gpuText, bool isDedicatedGpuLine) {
    GpuEvalResult res;
    if (gpuText.trimmed().isEmpty())
        return res;

    // Extract VRAM figure from Graphics line (e.g., "(2GB)", "4 GB VRAM", "6GB").
    // When falling back to full plain text (no Graphics: line), ONLY match explicit VRAM labels
    // so "4 GB RAM" or "10 GB storage" is NEVER mistaken for VRAM!
    if (isDedicatedGpuLine) {
        res.vramGb = parseMinSizeGbFromAlternatives(gpuText, true);
    } else {
        static const QRegularExpression explicitVramRe(
            QStringLiteral(R"((\d+(?:\.\d+)?)\s*(GB|MB)\s*(?:of\s+)?(?:VRAM|video\s*(?:ram|memory)|dedicated\s*video))"),
            QRegularExpression::CaseInsensitiveOption);
        const auto vm = explicitVramRe.match(gpuText);
        if (vm.hasMatch())
            res.vramGb = parseMinSizeGbFromAlternatives(vm.captured(0), true);
    }

    const QString low = gpuText.toLower();

    // Check if an explicitly light / integrated GPU is listed as an acceptable minimum alternative
    static const QRegularExpression lightIgpuRe(
        QStringLiteral(R"(\b(?:intel\s+(?:hd|uhd|iris|gma|integrated)|integrated\s+graphics|opengl\s*[123]|shader\s*model\s*[234]|gt\s*[4567]\d{2}|gt\s*1030|gtx\s*(?:4[678]0|5[56789]0|6[5]0))\b)"),
        QRegularExpression::CaseInsensitiveOption);
    const bool hasLightAlternative = lightIgpuRe.match(low).hasMatch();

    // Match specific GPU families and track detected label + tier score
    struct GpuMatch {
        int score = 0;
        QString label;
    };
    QVector<GpuMatch> matches;

    // 1. NVIDIA RTX 20xx/30xx/40xx/50xx
    {
        static const QRegularExpression re(QStringLiteral(R"(\b(rtx\s*[2345]\d{3}(?:\s*(?:ti|super))?)\b)"),
                                           QRegularExpression::CaseInsensitiveOption);
        auto it = re.globalMatch(gpuText);
        while (it.hasNext()) {
            const auto m = it.next();
            matches.append({100, m.captured(1).simplified().toUpper()});
        }
    }
    // 2. NVIDIA GTX 1060/1070/1080/1650/1660 + TITAN
    {
        static const QRegularExpression re(
            QStringLiteral(R"(\b(gtx\s*(?:1060|1070|1080|1650|1660)(?:\s*(?:ti|super))?|titan\s*(?:x|xp|v|rtx))\b)"),
            QRegularExpression::CaseInsensitiveOption);
        auto it = re.globalMatch(gpuText);
        while (it.hasNext()) {
            const auto m = it.next();
            const QString lbl = m.captured(1).simplified().toUpper();
            const int sc = (lbl.contains(QLatin1String("1070")) ||
                            lbl.contains(QLatin1String("1080")) ||
                            lbl.contains(QLatin1String("TITAN")))
                               ? 90
                               : 80;
            matches.append({sc, lbl});
        }
    }
    // 3. AMD RX 570/580/590/5500/5600/5700/6xxx/7xxx/9xxx + Vega 56/64 + Radeon VII
    {
        static const QRegularExpression re(
            QStringLiteral(R"(\b(rx\s*(?:5[789]0|5[567]00|[679]\d{3})(?:\s*(?:xt|xtx|gre))?|vega\s*(?:56|64)|radeon\s*vii)\b)"),
            QRegularExpression::CaseInsensitiveOption);
        auto it = re.globalMatch(gpuText);
        while (it.hasNext()) {
            const auto m = it.next();
            const QString lbl = m.captured(1).simplified().toUpper();
            int sc = 80;
            if (lbl.contains(QLatin1String("RX 6")) || lbl.contains(QLatin1String("RX 7")) ||
                lbl.contains(QLatin1String("RX 9")) || lbl.contains(QLatin1String("VEGA")) ||
                lbl.contains(QLatin1String("VII"))) {
                sc = 90;
            }
            matches.append({sc, lbl});
        }
    }
    // 4. Intel Arc A380–A770 / B5xx
    {
        static const QRegularExpression re(
            QStringLiteral(R"(\b(arc\s*(?:a(?:380|580|750|770)|b5\d{2}))\b)"),
            QRegularExpression::CaseInsensitiveOption);
        auto it = re.globalMatch(gpuText);
        while (it.hasNext()) {
            const auto m = it.next();
            matches.append({80, m.captured(1).simplified().toUpper()});
        }
    }
    // 5. Mid-heavy GPUs: GTX 960/970/980/1050, RX 470/480, R9 280/290/380/390/Fury
    {
        static const QRegularExpression re(
            QStringLiteral(R"(\b(gtx\s*(?:9[678]0|1050)(?:\s*ti)?|rx\s*4[78]0|r9\s*(?:2[89]0x?|3[89]0x?|fury))\b)"),
            QRegularExpression::CaseInsensitiveOption);
        auto it = re.globalMatch(gpuText);
        while (it.hasNext()) {
            const auto m = it.next();
            matches.append({55, m.captured(1).simplified().toUpper()});
        }
    }
    // 6. Moderate DX11 GPUs: GTX 660/750/760/770/780/950, HD 7850/7870/7950/7970, R7 260/370, R9 270, RX 460/550/560
    {
        static const QRegularExpression re(
            QStringLiteral(R"(\b(gtx\s*(?:660|670|680|750|760|770|780|950)(?:\s*ti)?|hd\s*(?:78[57]0|79[57]0)|r7\s*(?:260x?|265|370)|r9\s*270x?|rx\s*(?:460|550|560))\b)"),
            QRegularExpression::CaseInsensitiveOption);
        auto it = re.globalMatch(gpuText);
        while (it.hasNext()) {
            const auto m = it.next();
            matches.append({25, m.captured(1).simplified().toUpper()});
        }
    }

    int gpuModelScore = 0;
    if (!matches.isEmpty()) {
        // Pick the first matched GPU for display, and use the lowest matched alternative tier
        // if multiple alternatives are listed (e.g., "GTX 970 / GTX 1060") unless all are heavy.
        res.detectedLabel = matches.first().label;
        int minTier = matches.first().score;
        for (const GpuMatch &gm : matches) {
            if (gm.score < minTier) {
                minTier = gm.score;
                res.detectedLabel = gm.label;
            }
        }
        gpuModelScore = minTier;
    }

    int vramScore = 0;
    if (res.vramGb >= 8)
        vramScore = 95;
    else if (res.vramGb >= 6)
        vramScore = 85;
    else if (res.vramGb >= 4)
        vramScore = 75;
    else if (res.vramGb == 3)
        vramScore = 55;
    else if (res.vramGb == 2)
        vramScore = 25;

    if (hasLightAlternative && gpuModelScore < 75 && vramScore < 75) {
        // Explicit iGPU/light GPU alternative allowed (e.g. "Intel HD 4000 or GTX 660")
        res.score = 0;
        if (res.detectedLabel.isEmpty())
            res.detectedLabel = QStringLiteral("Integrated GPU");
    } else {
        res.score = std::max(gpuModelScore, vramScore);
    }

    if (res.detectedLabel.isEmpty() && res.vramGb >= 2)
        res.detectedLabel = QStringLiteral("%1 GB VRAM").arg(res.vramGb);

    return res;
}

} // namespace

FeasibilityReport evaluatePcRequirementsFeasibility(const QString &minHtml,
                                                    const QStringList &categories,
                                                    const QString &title) {
    Q_UNUSED(title);
    FeasibilityReport rep;
    rep.screened = true;

    const QString plain = stripHtmlToLines(minHtml);
    const QStringList lines = plain.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    const QString lowPlain = plain.toLower();

    // 1. RAM (Memory:)
    const QString memLine = extractFieldValue(lines, {
        QStringLiteral("memory"),
        QStringLiteral("ram"),
        QStringLiteral("system memory"),
    });
    if (!memLine.isEmpty()) {
        rep.minRamGb = parseSizeGb(memLine, true);
    } else {
        static const QRegularExpression ramFallbackRe(
            QStringLiteral(R"((\d+(?:\.\d+)?)\s*(GB|MB)\s*(?:of\s+)?(?:system\s+)?RAM\b)"),
            QRegularExpression::CaseInsensitiveOption);
        const auto m = ramFallbackRe.match(plain);
        if (m.hasMatch())
            rep.minRamGb = parseSizeGb(m.captured(0), true);
    }

    int ramScore = 0;
    if (rep.minRamGb >= 16)
        ramScore = 100;
    else if (rep.minRamGb >= 12)
        ramScore = 85;
    else if (rep.minRamGb >= 10)
        ramScore = 65;
    else if (rep.minRamGb >= 8)
        ramScore = 35;
    else if (rep.minRamGb >= 6)
        ramScore = 15;

    // 2. GPU (Graphics:)
    const QString gpuLine = extractFieldValue(lines, {
        QStringLiteral("graphics"),
        QStringLiteral("video card"),
        QStringLiteral("video"),
        QStringLiteral("gpu"),
    });
    const GpuEvalResult gpuEval = !gpuLine.isEmpty()
                                      ? evaluateGpuText(gpuLine, true)
                                      : evaluateGpuText(plain, false);
    rep.minVramGb = gpuEval.vramGb;
    rep.detectedGpu = gpuEval.detectedLabel;

    // 3. DirectX 12 Mandatory Check
    const QString dxLine = extractFieldValue(lines, {
        QStringLiteral("directx"),
    });
    const QString dxScope = !dxLine.isEmpty() ? dxLine.toLower() : lowPlain;
    static const QRegularExpression dx12Re(
        QStringLiteral(R"(\b(?:directx\s*(?:version\s*)?12|dx\s*12|version\s*12)\b)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression dxOlderRe(
        QStringLiteral(R"(\b(?:directx\s*(?:version\s*)?(?:9|10|11)|dx\s*(?:9|10|11)|version\s*(?:9|10|11))\b)"),
        QRegularExpression::CaseInsensitiveOption);
    if (dx12Re.match(dxScope).hasMatch() && !dxOlderRe.match(dxScope).hasMatch()) {
        rep.dx12Only = true;
    }
    const int dx12Score = rep.dx12Only ? 45 : 0;

    // 4. Ray Tracing / Mesh Shaders / AVX2 Mandatory Check
    static const QRegularExpression hwFeatRe(
        QStringLiteral(R"(\b(?:hardware\s+ray\s*tracing|ray\s*tracing\s*(?:required|capable|gpu|hardware)|requires?\s+(?:a\s+)?ray\s*tracing|mesh\s*shaders?|avx2)\b)"),
        QRegularExpression::CaseInsensitiveOption);
    const bool hasHeavyFeature = hwFeatRe.match(lowPlain).hasMatch() &&
                                 !lowPlain.contains(QLatin1String("ray tracing optional")) &&
                                 !lowPlain.contains(QLatin1String("no ray tracing"));
    const int hwFeatScore = hasHeavyFeature ? 80 : 0;

    // 5. VR Only Check (categories OR text)
    bool catVrOnly = false;
    bool catVrSupported = false;
    for (const QString &cat : categories) {
        const QString c = cat.trimmed().toLower();
        if (c == QLatin1String("vr only") || c == QLatin1String("402") || c == QLatin1String("54"))
            catVrOnly = true;
        else if (c == QLatin1String("vr supported") || c == QLatin1String("401") || c == QLatin1String("53"))
            catVrSupported = true;
    }
    static const QRegularExpression vrTextRe(
        QStringLiteral(R"(\b(?:vr\s+headset\s+required|requires?\s+a\s+(?:vr|virtual\s+reality)\s+headset|vr\s+only|virtual\s+reality\s+headset\s+required)\b)"),
        QRegularExpression::CaseInsensitiveOption);
    if ((catVrOnly && !catVrSupported) || vrTextRe.match(lowPlain).hasMatch()) {
        rep.vrOnly = true;
    }
    const int vrScore = rep.vrOnly ? 100 : 0;

    // 6. Kernel Anti-Cheat Check (strictly in store requirements/notes, never game title)
    static const QRegularExpression antiCheatRe(
        QStringLiteral(R"(\b(?:easy\s*anti[- ]?cheat|easyanticheat|battleye|battle\s*eye|riot\s+vanguard|vanguard\s+anti[- ]?cheat|ricochet\s+anti[- ]?cheat|ea\s*anti[- ]?cheat|javelin\s+anti[- ]?cheat|nprotect\s+gameguard|gameguard|denuvo\s+anti[- ]?cheat|kernel[- ]?(?:level\s+)?anti[- ]?cheat|xigncode)\b)"),
        QRegularExpression::CaseInsensitiveOption);
    if (antiCheatRe.match(lowPlain).hasMatch()) {
        rep.kernelAntiCheat = true;
    }
    const int antiCheatScore = rep.kernelAntiCheat ? 85 : 0;

    // 7. Storage (Storage: / Hard Drive:)
    const QString storageLine = extractFieldValue(lines, {
        QStringLiteral("storage"),
        QStringLiteral("hard drive"),
        QStringLiteral("hard disk space"),
        QStringLiteral("disk space"),
    });
    if (!storageLine.isEmpty()) {
        rep.minStorageGb = parseSizeGb(storageLine, false);
    } else {
        static const QRegularExpression storFallbackRe(
            QStringLiteral(R"((\d+(?:\.\d+)?)\s*(TB|GB)\s*(?:available|free|hd|hard\s*drive|disk|storage|ssd))"),
            QRegularExpression::CaseInsensitiveOption);
        const auto m = storFallbackRe.match(plain);
        if (m.hasMatch())
            rep.minStorageGb = parseSizeGb(m.captured(0), false);
    }
    int storageScore = 0;
    if (rep.minStorageGb >= 60)
        storageScore = 45;
    else if (rep.minStorageGb >= 30)
        storageScore = 25;

    rep.score = ramScore + gpuEval.score + dx12Score + hwFeatScore + vrScore + antiCheatScore + storageScore;
    rep.unlikelyPlayable = (rep.score >= kUnlikelyPlayableThreshold);

    // Build crisp, transparent human-readable reasonSummary
    QStringList parts;
    if (rep.vrOnly)
        parts << QStringLiteral("VR Only");
    if (rep.kernelAntiCheat)
        parts << QStringLiteral("Kernel Anti-Cheat");
    if (rep.minRamGb > 0)
        parts << QStringLiteral("%1 GB RAM").arg(rep.minRamGb);
    if (!rep.detectedGpu.isEmpty()) {
        if (rep.minVramGb > 0 && !rep.detectedGpu.contains(QLatin1String("GB"), Qt::CaseInsensitive) &&
            !rep.detectedGpu.contains(QLatin1String("Integrated"), Qt::CaseInsensitive)) {
            parts << QStringLiteral("%1 (%2 GB)").arg(rep.detectedGpu).arg(rep.minVramGb);
        } else {
            parts << rep.detectedGpu;
        }
    }
    if (rep.dx12Only)
        parts << QStringLiteral("DirectX 12");
    if (hasHeavyFeature)
        parts << QStringLiteral("RT / AVX2");
    if (rep.minStorageGb > 0)
        parts << QStringLiteral("%1 GB").arg(rep.minStorageGb);

    if (rep.unlikelyPlayable) {
        const QString prefix = parts.isEmpty()
                                   ? QStringLiteral("High PC specs")
                                   : (QStringLiteral("Min: ") + parts.join(QStringLiteral(" · ")));
        if (rep.vrOnly) {
            rep.reasonSummary = QStringLiteral("%1 (VR headset required — unsupported on Duo Lite)").arg(prefix);
        } else if (rep.kernelAntiCheat && (ramScore + gpuEval.score + dx12Score + storageScore) < kUnlikelyPlayableThreshold) {
            rep.reasonSummary = QStringLiteral("%1 (incompatible with Duo Lite ARM64 Wine/Linux)").arg(prefix);
        } else {
            rep.reasonSummary = QStringLiteral("%1 (exceeds Duo Lite 5.3 GB RAM / Adreno 610)").arg(prefix);
        }
    } else if (!parts.isEmpty()) {
        rep.reasonSummary = QStringLiteral("Min: ") + parts.join(QStringLiteral(" · "));
    }

    return rep;
}

} // namespace duosteam
