#pragma once

#include "steam_models.h"

#include <QString>
#include <QVector>

namespace duosteam {

// Pure-C++20 static PE32 / PE32+ / ELF binary inspector and multi-EXE scorer (P7A + P7B).
// Zero external dependencies; inspects headers, sections (.a64xrm, .bind), CLR directory,
// and PE Import Directory DLL names in ~1 ms/file on SM6125.
class PeInspector {
public:
    // Inspect a single executable or DLL file (.exe, .dll, or Linux ELF).
    static PeBinaryProfile inspectFile(const QString &filePath);

    // Scan a game installation directory and return all candidate executables ranked best-first.
    static QVector<PeBinaryProfile> discoverExecutables(const QString &gameDir);

    // Convenience helper returning the highest-scoring executable in gameDir (or invalid profile if none).
    static PeBinaryProfile discoverBestExecutable(const QString &gameDir);

    // Apply binary-derived CPU/GPU/SteamMode recommendations onto a GameLaunchConfig.
    static void applyRecommendations(GameLaunchConfig &cfg, const PeBinaryProfile &profile);

    // Returns true if filename matches a known redistributable / crash-handler / uninstaller.
    static bool isIgnoredExecutableName(const QString &fileName);
};

} // namespace duosteam
