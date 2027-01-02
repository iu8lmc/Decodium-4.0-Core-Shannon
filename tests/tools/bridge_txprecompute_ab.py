#!/usr/bin/env python3
"""A/B the actual TX scheduling methods with a fake backend and no audio I/O."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
bridge = root / 'src/bridge'
baseline = (root / 'tests/bridge_refactor_fixtures/txprecompute_before.inc').read_text()
current = (bridge / 'DecodiumBridgeTxPrecompute.cpp').read_text()
marker = 'void DecodiumBridge::scheduleTxAudioPrecompute('
# Keep the fixture comparison for the device resolver. The scheduler now
# deliberately differs, so compare its behaviour instead of the source text.
resolver = 'QAudioDevice DecodiumBridge::resolveTxOutputDevice('
normalised = current[current.index(resolver):current.index(marker)]
for a, b in [('decodiumBridgeFindTxOutputDevice(', 'findOutputDevice('),
             ('decodiumBridgeAudioDeviceIdSettingForLog(', 'audioDeviceIdSettingForLog('),
             ('decodiumBridgeAudioDeviceIdForSettings(', 'audioDeviceIdForSettings('),
             ('decodiumBridgeTxPrecomputeLog(', 'bridgeLog(')]:
    normalised = normalised.replace(a, b)
assert baseline[:baseline.index(marker)] == normalised, 'TX device resolver differs'

program = r"""
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTimer>
#include <QEventLoop>
#include <QHash>
#include <iostream>
#include "LegacyAudioWindow.h"
bool decodiumBridgeTruthyEnvironmentFlag(const char*) { return false; }
int slotDelay = 0, logCount = 0;
int txAudioPrecomputeRetryDelayMs(const QString&, bool) { return slotDelay; }
void bridgeLog(const QString&) { ++logCount; }
void decodiumBridgeTxPrecomputeLog(const QString& s) { bridgeLog(s); }
void decodiumBridgeTxPrepareTimelineLog(const QString&) {}
struct QAudioDevice { bool isNull() const { return false; } };
struct QAudioFormat { bool isValid() const { return true; } int channelCount() const { return 2; } };
struct Backend { bool busy = false; bool decoderBusy() const { return busy; } };
struct Output {
    int opens = 0;
    bool prepareSilentOutput(QAudioDevice, unsigned channels, int frames) {
        if (channels != 2 || frames != 16384) std::abort();
        ++opens;
        return true;
    }
};
class DecodiumBridge : public QObject {
public:
    bool m_txAudioPrecomputeScheduled = false, m_shuttingDown = false, m_transmitting = false;
    bool m_tuning = false, m_decoding = false, m_asyncDecodePending = false, m_monitoring = true;
    bool m_txEnabled = true, m_autoCqRepeat = false, m_deferredManualSyncTx = false;
    bool m_decoPortUseRemote = false, m_txRequested = false, m_pttPending = false;
    bool m_pttConfirmed = false, m_txAudioRestartPending = false, m_cwTxActive = false;
    bool m_telemetryTxActive = false, m_ft2LinkTxActive = false, m_foxElasticTxNow = false;
    bool m_asyncTxEnabled = false, m_ft2ConservativeTiming = true, m_ftxImmediateClickTx = false;
    bool m_cachedTxOutputDeviceFound = true, tci = false, mam = false;
    QTimer* m_txAudioPrecomputeTimer = nullptr;
    Backend backend;
    Backend* m_legacyBackend = nullptr;
    Output output;
    Output* m_soundOutput = &output;
    QHash<int,int> m_decodeStartMsBySerial;
    QString m_mode = "FT8", message = "CQ TEST", prepared;
    QString m_audioOutputDevice = "fake", m_audioOutputDeviceId;
    int calls = 0;
    bool lastPcm = false, fail = false;
    bool scheduled() { return m_txAudioPrecomputeScheduled ||
        (m_txAudioPrecomputeTimer && m_txAudioPrecomputeTimer->isActive()); }
    QString buildCurrentTxMessage() { return message; }
    bool usingTciAudioInput() { return tci; }
    bool shouldUseBridgeAudioForLegacyDigitalTx() { return !tci; }
    bool multiStreamActive() { return mam; }
    bool legacyBridgeAudioTxInFlight() { return false; }
    qint64 correctedUtcEpochMs() { return 12000; }
    int effectivePeriodMsForMode(const QString&) { return 15000; }
    bool shouldAlignTxAudioToCurrentSyncSlot() { return true; }
    int effectiveTxAudioFrequencyHz() { return 1669; }
    bool ensureTxAudioPrepared(const QString& msg, int hz, bool pcm, QVector<float>* w,
                               QByteArray* p, QAudioFormat*, QAudioDevice*, QString* err) {
        if (hz != 1669) std::abort();
        ++calls;
        prepared = msg;
        lastPcm = pcm;
        w->append(0.5f);
        p->append("xx");
        if (fail) { *err = "failed"; return false; }
        return true;
    }
    void scheduleTxAudioPrecompute(int);
    void precomputeTxAudioForCurrentMessage(const QString&);
};
#include "methods.inc"
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    for (int k = 0; k < 23; ++k) {
        DecodiumBridge b;
        slotDelay = logCount = 0;
        if (k >= 11) b.m_legacyBackend = &b.backend;
        switch (k) {
        case 0: b.m_shuttingDown = true; break;
        case 1: b.m_transmitting = true; break;
        case 2: b.m_tuning = true; break;
        case 3: b.m_decoding = true; break;
        case 4: b.m_asyncDecodePending = true; break;
        case 5: slotDelay = 500; break;
        case 6: b.m_txEnabled = false; break;
        case 7: b.message = "  "; break;
        case 8: b.m_decoPortUseRemote = true; break;
        case 9: b.fail = true; break;
        case 10: break;
        case 11: b.m_decoding = true; break;
        case 12: b.m_decoding = b.backend.busy = true; break;
        case 13: b.m_txEnabled = false; b.m_decoding = true; break;
        case 14: b.m_decoding = true; b.m_decodeStartMsBySerial[3] = 4; break;
        case 15: b.m_pttPending = b.m_txRequested = true; break;
        case 16: b.m_cachedTxOutputDeviceFound = false; break;
        case 17: b.tci = true; break;
        case 18: b.mam = true; break;
        case 19: b.fail = true; break;
        case 20: b.m_decoPortUseRemote = true; break;
        case 21: b.m_monitoring = false; break;
        case 22: b.m_decoding = true; b.m_txAudioRestartPending = true; break;
        }
        b.precomputeTxAudioForCurrentMessage("test");
        std::cout << b.calls << b.lastPcm << b.scheduled() << logCount << b.output.opens << '\n';
    }
    for (int initial : {0, 10000}) {
        DecodiumBridge b;
        b.scheduleTxAudioPrecompute(initial);
        b.message = "NEW";
        b.scheduleTxAudioPrecompute(0);
        b.scheduleTxAudioPrecompute(0);
        QEventLoop loop;
        QTimer::singleShot(40, &loop, &QEventLoop::quit);
        loop.exec();
        std::cout << b.calls << b.scheduled() << (b.prepared == "NEW") << '\n';
    }
}
"""

flags = shlex.split(subprocess.check_output(['pkg-config', '--cflags', '--libs', 'Qt6Core'], text=True))
out = []
with tempfile.TemporaryDirectory(prefix='decodium-precompute-ab-') as work:
    path = Path(work)
    (path / 'main.cpp').write_text(program)
    for body in (baseline, current):
        (path / 'methods.inc').write_text(body[body.index(marker):])
        subprocess.run([*shlex.split(os.environ.get('CXX', 'c++')), '-std=c++17',
                        '-I', bridge, path / 'main.cpp', bridge / 'DecodiumBridgeTxPolicy.cpp',
                        bridge / 'DecodiumBridgeTxTimingMath.cpp', *flags, '-o', path / 'test'], check=True)
        out.append(subprocess.check_output([path / 'test'], text=True).splitlines())
a, b = out
assert len(a) == len(b) == 25
assert a[:11] == b[:11] and b[3] == '00100' and b[8] == '10010', (a, b)
assert a[23:] == ['101', '010'] and b[23:] == ['101', '101'], (a, b)
assert a[13] == '00100' and b[13] == '00000'
if os.uname().sysname == 'Darwin':
    assert a[11] == '00100' and b[11] == '11011', (a, b)
    assert b[12:23] == ['00100', '00000', '00100', '00000', '11010', '10010',
                        '00000', '11010', '10010', '11010', '00000'], b
print('PASS: TX resolver, 23 guard and route cases, timer coalescing and earlier re-arming')
