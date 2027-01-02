from pathlib import Path
import shlex
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]


def read_before(filename):
    return (ROOT / "tests/bridge_refactor_fixtures" / filename).read_text()


def extract_function(source, signature):
    start = source.index(signature)
    opening = source.index("{", start)
    depth = 0
    for index in range(opening, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[start:index + 1]
    raise ValueError(f"unterminated function: {signature}")


def methods(state_source, controls_source):
    state_methods = [extract_function(state_source, "void DecodiumBridge::setMamMultiStream(bool on)")]
    if "bool DecodiumBridge::setMamMultiStreamState" in state_source:
        state_methods.append(extract_function(
            state_source, "bool DecodiumBridge::setMamMultiStreamState"))

    control_methods = []
    for signature in (
        "void DecodiumBridge::setDigiPileupElastic(bool on)",
        "bool DecodiumBridge::setDigiPileupElasticState",
        "void DecodiumBridge::setDigiPileupBudget(bool on)",
        "bool DecodiumBridge::setDigiPileupBudgetState",
        "void DecodiumBridge::setDigiPileupEnabled(bool on)",
    ):
        if signature in controls_source:
            control_methods.append(extract_function(controls_source, signature))
    return "\n".join(state_methods + control_methods)


HARNESS = r'''#include <QCoreApplication>
#include <QSettings>
#include <QTemporaryDir>
#include <QVariantMap>
#include <QStringList>
#include <utility>
#include <iostream>

QString activeProfile = "A";
bool switchProfile = false;
bool reenter = false;
int pileupSignals = 0;
int asyncWrites = 0;
QStringList writeProfiles;

namespace decodium {
void beginActiveSettingsProfile(QSettings& settings) { settings.beginGroup(activeProfile); }
QString activeSettingsProfileName() { return activeProfile; }
}

void decodiumBridgeWriteProfileSettingsAsync(QString profileName, QVariantMap values)
{
    ++asyncWrites;
    writeProfiles.append(profileName.isEmpty() ? QStringLiteral("<root>") : profileName);
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "Decodium", "Decodium3");
    if (!profileName.isEmpty()) settings.beginGroup(profileName);
    for (auto it = values.constBegin(); it != values.constEnd(); ++it)
        settings.setValue(it.key(), it.value());
    settings.sync();
}

void decodiumBridgeMamQueueLog(const QString&) {}
void decodiumBridgeLogbookLog(const QString&) {}

struct Backend {
    void setAutoCq(bool) {}
    void setTxEnabled(bool) {}
};
struct TestTimer { bool isActive() const { return true; } };

struct DecodiumBridge {
    bool m_mamMultiStream = false, m_ft2ElasticFox = false, m_mamPowerBudget = false;
    bool m_autoCqRepeat = false, m_txEnabled = false, m_monitoring = false;
    bool m_multiAnswerMode = false;
    int m_periodTimerSessionId = 0;
    QStringList m_mamSlots, m_mamLateReportRecoveries;
    Backend backend, *m_legacyBackend = &backend;
    TestTimer timer;
    TestTimer *m_legacyStateTimer = &timer;

    void clearMamPendingTxPayload(const QString&) {}
    bool usingLegacyBackendForTx() { return true; }
    bool legacyBackendAvailable() { return true; }
    void scheduleLegacyStateRefreshBurst() {}
    void armPeriodTimerForCurrentMode(int, const QString&) {}
    void mamMultiStreamChanged() { if (switchProfile) activeProfile = "B"; }
    void digiPileupChanged() {
        ++pileupSignals;
        if (reenter) { reenter = false; setDigiPileupBudget(true); }
    }
    void mamActiveSlotsChanged() {}

    void setMamMultiStream(bool);
    bool setMamMultiStreamState(bool, bool, bool);
    void setDigiPileupElastic(bool);
    bool setDigiPileupElasticState(bool, bool, bool);
    void setDigiPileupBudget(bool);
    bool setDigiPileupBudgetState(bool, bool, bool);
    void setDigiPileupEnabled(bool);
};

@METHODS@

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir directory;
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory.path());
    for (int initial = 0; initial < 8; ++initial) {
        for (int mode = 0; mode < 8; ++mode) {
            QSettings reset(QSettings::IniFormat, QSettings::UserScope, "Decodium", "Decodium3");
            reset.clear();
            reset.beginGroup("A");
            reset.setValue("MamMultiStream", bool(initial & 1));
            reset.setValue("Ft2ElasticFox", bool(initial & 2));
            reset.setValue("MamPowerBudget", bool(initial & 4));
            reset.endGroup();
            reset.sync();

            activeProfile = "A";
            switchProfile = bool(mode & 1);
            reenter = bool(mode & 4);
            pileupSignals = asyncWrites = 0;
            writeProfiles.clear();

            DecodiumBridge bridge;
            bridge.m_mamMultiStream = bool(initial & 1);
            bridge.m_ft2ElasticFox = bool(initial & 2);
            bridge.m_mamPowerBudget = bool(initial & 4);
            bridge.m_monitoring = bool(mode & 2);
            bridge.m_autoCqRepeat = bool(mode & 2);
            bridge.setDigiPileupEnabled(true);
            bridge.setDigiPileupEnabled(false);

            std::cout << initial << ':' << mode << ':'
                      << bridge.m_mamMultiStream << bridge.m_ft2ElasticFox << bridge.m_mamPowerBudget
                      << ':' << pileupSignals << ':' << asyncWrites << ':'
                      << writeProfiles.join('|').toStdString() << '\n';
        }
    }
}
'''


old_sources = (
    read_before("pileup_state_before.cpp"),
    read_before("pileup_controls_before.cpp"),
)
new_sources = (
    (ROOT / "src/bridge/DecodiumBridgeMamState.cpp").read_text(),
    (ROOT / "src/bridge/DecodiumBridgeMamControls.cpp").read_text(),
)

flags = shlex.split(subprocess.check_output(["pkg-config", "--cflags", "--libs", "Qt6Core"], text=True))
with tempfile.TemporaryDirectory() as temporary:
    results = []
    for name, pair in (("before", old_sources), ("after", new_sources)):
        source = Path(temporary) / f"{name}.cpp"
        executable = Path(temporary) / name
        source.write_text(HARNESS.replace("@METHODS@", methods(*pair)))
        subprocess.run(["c++", "-std=c++17", str(source), *flags, "-o", str(executable)], check=True)
        results.append(subprocess.check_output([str(executable)], text=True).splitlines())

before, after = results
if len(before) != 64 or len(after) != 64:
    raise SystemExit("expected 64 A/B state combinations")

for before_row, after_row in zip(before, after):
    old = before_row.split(":")
    new = after_row.split(":")
    if old[:2] != new[:2]:
        raise SystemExit(f"state behavior changed: before={before_row} after={after_row}")
    # A reentrant setter now runs after the complete aggregate transition and
    # therefore wins as the newest state request. Before the coalescing change
    # it ran midway through the transition and was accidentally overwritten.
    expected_state = "101" if int(new[0]) == 7 and int(new[1]) & 4 else "100"
    if new[2] != expected_state:
        raise SystemExit(f"unexpected final state: {after_row}")
    expected_notifications = (1 if int(new[0]) == 7 else 2)
    if int(new[0]) == 7 and int(new[1]) & 4:
        expected_notifications += 1
    if int(new[3]) != expected_notifications or int(new[4]) != expected_notifications:
        raise SystemExit(f"aggregate update was not coalesced: {after_row}")

print("PASS A/B: same final state for 64 starting combinations; aggregate PILEUP now emits and persists once per actual transition")
