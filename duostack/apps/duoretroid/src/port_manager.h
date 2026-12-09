#pragma once

#include "retroid_models.h"

#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <QVector>

namespace duoretroid {

struct PortBinaryHashRule {
    QString sha256;            // lowercase 64-hex SHA-256 of game executable
    QString edition;           // e.g. "v1.0" or "v1.2"
    QString executableRelPath; // e.g. "nfsu2/nfsu2.aarch64.v10"
    QStringList extraEnv;      // optional "KEY=VAL" pairs for this edition
};

struct PortGptkBinding {
    QString button;
    QString action;
    QString category; // "Driving" | "Menu" | "System"
};

struct PortSpec {
    QString slug;                   // e.g. "nfsu2"
    QString title;                  // e.g. "Need for Speed: Underground 2"
    int rommId = 0;                 // e.g. 990
    QString status;                 // e.g. "Ready for Live QA"
    QString lastTestedDate;
    QString lastTestedResult;
    QString runtimePin;             // e.g. "manuelpllull/nfsu2-recompiled-r36s @ v1.1.0"
    QString runtimeRepo;
    QString runtimeTag;
    QString androidRefPin;          // e.g. "codepdbh/nfsu2-recompiled @ v0.14.19"
    QString r36sLatestQuirk;
    QString runtimeArchiveRelPath;  // e.g. "runtime/NFSU2-R36S-v1.1.0.zip"
    QString runtimeArchiveSha256;
    QString widescreenDatRelPath;   // e.g. "nfsu2/widescreen/NFSUnderground2.WidescreenFix.dat"
    QString gptkRelPath;            // e.g. "nfsu2/nfsu2.gptk"
    QStringList saveRelPaths;       // e.g. {"AppData/Local/NFS Underground 2", "memcard"}
    QString sheetDir;               // directory containing GAME.md / upstream.lock / TESTS.md
    QVector<PortBinaryHashRule> exeRules;

    bool isValid() const { return !slug.isEmpty(); }
};

struct PortExeMatchResult {
    bool ok = false;
    QString exePath;
    QString exeSha256;
    qint64 exeSizeBytes = 0;
    QString edition;
    QString runtimeBinaryPath;
    QString widescreenDatPath;
    QString gptkPath;
    QStringList extraEnv;
    QString errorMessage;
};

struct PortLaunchPlan {
    bool ok = false;
    QString program;
    QStringList args;
    QProcessEnvironment env;
    QString workingDir;
    QString logPath;
    QString resolvedBackendLabel;
    QString statusNote;
    QString errorMessage;
};

struct Nfsu2TelemetrySample {
    bool valid = false;
    bool hasPerf = false;
    bool hasGpu = false;
    bool hasHitch = false;
    double cpuMs = 0.0;
    double wallMs = 0.0;
    double fps = 0.0;
    int draws = 0;
    double glMs = 0.0;
    int gpuLoadPct = -1;
};

class PortManager {
public:
    static QStringList portSheetSearchDirs(const QString &extraDir = {});
    static QVector<PortSpec> loadPortSpecs(const QString &overrideSearchDir = {});
    static PortSpec parsePortSheetDir(const QString &dirPath);
    static PortSpec findPortSpecForRom(const RomEntry &rom, const QString &overrideSearchDir = {});
    static PortSpec builtinNfsu2Spec();

    static QString resolvePortSlug(const RomEntry &rom);
    static QString resolvePortRootDir(const RomEntry &rom);
    static QString resolvePortGameDataDir(const QString &portRootDir);
    static QString resolvePortRuntimeDir(const QString &portRootDir);
    static QString resolvePortRuntimeExtractedDir(const QString &portRootDir);

    // Runtime zip staging (extracts NFSU2-R36S-v1.1.0.zip with stamp cache + path traversal guard + chmod 0755)
    static bool stageRuntimeArchive(const QString &portRootDir,
                                    const QString &archivePath = {},
                                    QString *errOut = nullptr);

    // SHA-256 verification of SPEED2.EXE -> selects nfsu2.aarch64.v10 or nfsu2.aarch64.v12
    static PortExeMatchResult resolvePortExecutable(const QString &portRootDir, const PortSpec &spec);

    // GPTK / controller helpers
    static QVector<PortGptkBinding> parseGptkFile(const QString &gptkPath);
    static QVector<PortGptkBinding> defaultNfsu2Controls();
    static bool stageGamepadConfigs(const QString &portRootDir,
                                    const PortExeMatchResult &match,
                                    const PortSettings &settings);

    // Launch plan construction (Wayland, Adreno 610 GLES 3.2, render scale, cap30/cap60, registry, A73 boost)
    static QString buildNfsu2RegistryString(const PortSettings &settings);
    static PortLaunchPlan buildPortLaunchPlan(const QString &portRootDir,
                                              const PortSpec &spec,
                                              const PortSettings &settings,
                                              bool gamemodeOwned,
                                              const QString &tasksetBin = {},
                                              const QString &uclampsetBin = {},
                                              const QProcessEnvironment &baseEnv = QProcessEnvironment::systemEnvironment());

    // Live [NFSU2 PERF] / [NFSU2 GPU] / [NFSU2 HITCH] stdout/stderr parser
    static Nfsu2TelemetrySample parseNfsu2TelemetryLine(const QString &line);

    // Memcard <-> AppData bridge + deterministic ZIP save bundle for RomM /api/saves
    static QString portSaveZipPath(const RomEntry &rom);
    static bool syncMemcardBridge(const QString &gameDataDir, bool appDataToMemcard = true);
    static bool packPortSaveBundle(const RomEntry &rom,
                                   QString *outZipPath = nullptr,
                                   QString *errOut = nullptr);
    static bool unpackPortSaveBundle(const QString &zipPath,
                                     const RomEntry &rom,
                                     QString *errOut = nullptr);

    // Deterministic ZIP utilities (zlib-backed, fixed timestamps & sorted entries, path traversal guard)
    struct ZipEntryInput {
        QString relPath;
        QByteArray data;
    };
    static bool writeDeterministicZip(const QString &zipPath,
                                      const QVector<ZipEntryInput> &entries,
                                      QString *errOut = nullptr);
    static bool extractZipSafe(const QString &zipPath,
                               const QString &destDir,
                               QStringList *extractedRelPaths = nullptr,
                               QString *errOut = nullptr);
};

} // namespace duoretroid
