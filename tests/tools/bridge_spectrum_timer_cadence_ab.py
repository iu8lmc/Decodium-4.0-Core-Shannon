#!/usr/bin/env python3
"""A/B the FT2-Link direct-visual interval using a synthetic PCM ring."""

import json
import os
import secrets
import shutil
import socket
import subprocess
import tempfile
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
SSTV = ROOT / "src/bridge/DecodiumBridgeSstv.cpp"
MODULE = ROOT / "src/bridge/DecodiumBridgeSpectrumTimer.cpp"
QML = ROOT / "build/qml/decodium/Main.qml"

sstv_source = SSTV.read_text()
module_source = MODULE.read_text()
qml_source = QML.read_text()
new_cadence = """? decodium::decode::directVisualPanadapterIntervalMs(
                      static_cast<int>(cappedIntervalMs))"""
old_cadence = """? (m_legacyPcmSpectrumFeed
                       ? qMax<qint64>(cappedIntervalMs, 66)
                       : cappedIntervalMs)"""
assert module_source.count(new_cadence) == 1

anchor = "QVariantMap DecodiumBridge::logSstvQso(const QVariantMap& values)\n{"
assert sstv_source.count(anchor) == 1
probe_method = r'''
#if DECODIUM_HAS_SSTV
{
    Q_UNUSED(values);
    m_sstvWorkspaceActive = false;
    m_mode = QStringLiteral("FT2-Link");
    if (m_legacyStateTimer)
        m_legacyStateTimer->stop();
    m_monitoring = true;
    m_transmitting = false;
    m_tuning = false;
    m_spectrumVisible = true;
    m_legacyPcmSpectrumFeed = true;
    m_spectrumFpsCap = 30;
    m_forceGpuPanadapterFft.store(true);
    m_gpuPanadapterFftAvailable.store(true);
    m_gpuPanadapterFftStallGuard.store(false);
    m_lowCpuModeEnabled = false;
    m_panadapterItems.clear();
    if (m_spectrumTimer)
        m_spectrumTimer->stop();
    m_nfa = 200;
    m_nfb = 3000;
    m_wfRingPos = 4096;
    m_legacyWaterfallPcmSerial = 1;
    m_lastPublishedLegacyWaterfallPcmSerial = 0;
    for (int i = 0; i < 4096; ++i) {
        m_wfRing[i] = static_cast<short>(
            2000.0 * std::sin(2.0 * 3.141592653589793 * 1000.0 * i / 12000.0));
    }
    m_lastPanadapterFrameMs = QDateTime::currentMSecsSinceEpoch() - 40;

    int delivered = 0;
    int samples = 0;
    int nonzeroSamples = 0;
    auto connection = connect(
        this, &DecodiumBridge::panadapterPcmFrameReady, this,
        [&](QVector<float> pcm, int count, int, int, float, float, quint64) {
            ++delivered;
            samples = count;
            for (float sample : pcm) {
                if (sample != 0.0f)
                    ++nonzeroSamples;
            }
        });
    onSpectrumTimer();
    disconnect(connection);
    return {{"delivered", delivered}, {"samples", samples},
            {"nonzero_samples", nonzeroSamples},
            {"direct_visual", useModernSpectrumFeedWithLegacy()},
            {"cat", m_catConnected}, {"tx", m_transmitting}};
}
#endif
'''
qml_probe = r'''
Timer {
    interval: 10000
    running: true
    repeat: false
    onTriggered: {
        var result = bridge.logSstvQso({})
        console.log("[CADENCE-AB] " + JSON.stringify(result))
        Qt.quit()
    }
}
'''

rigs = []
results = []


def build_app():
    for attempt in range(2):
        build = subprocess.run(
            ["cmake", "--build", "build", "--target", "decodium_qml", "--parallel", "1"],
            cwd=ROOT,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
        )
        if build.returncode == 0:
            return
        if attempt == 0 and "build/decodium: No such file or directory" in build.stdout:
            continue
        raise RuntimeError(build.stdout[-6000:])


try:
    injected = sstv_source.replace(
        '#include "DecodiumBridge.h"',
        '#include "DecodiumBridge.h"\n#include <cmath>\n#include <QDateTime>',
        1,
    ).replace(anchor, anchor + probe_method, 1)
    SSTV.write_text(injected)

    for label in ("before", "after"):
        if label == "before":
            MODULE.write_text(module_source.replace(new_cadence, old_cadence, 1))
        else:
            MODULE.write_text(module_source)

        build_app()
        QML.write_text(qml_source.replace("GlassApplicationWindow {", "GlassApplicationWindow {" + qml_probe, 1))
        rig = "SpectrumCadence" + secrets.token_hex(5)
        rigs.append(rig)

        with tempfile.TemporaryDirectory(prefix="decodium-spectrum-cadence-") as temp_dir:
            env = os.environ.copy()
            env.update(
                DECODIUM_LAB_SETTINGS_DIR=temp_dir,
                DECODIUM_DISABLE_QML_CACHE="1",
                QT_QPA_PLATFORM="offscreen",
                QT_QPA_PLATFORM_PLUGIN_PATH="/opt/homebrew/share/qt/plugins/platforms",
                QT_QUICK_BACKEND="software",
            )
            sockets = []
            for port in (2237, 2239):
                sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                sock.bind(("127.0.0.1", port))
                sockets.append(sock)
            policy = (
                '(version 1)(allow default)(deny network*)'
                '(allow network-inbound (local ip "localhost:*"))'
                '(allow network-outbound (remote ip "localhost:2237"))'
                '(allow network-outbound (remote ip "localhost:2239"))'
            )
            command = [
                "sandbox-exec", "-p", policy, str(ROOT / "build/decodium"),
                "--test-mode", "--rig-name", rig, "--lab-no-cat", "--lab-no-monitor",
                "--lab-quit-ms", "25000",
            ]
            run = subprocess.run(
                command,
                cwd=ROOT,
                env=env,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                timeout=45,
            )
            for sock in sockets:
                sock.close()

        rows = [
            line.split("[CADENCE-AB] ", 1)[1]
            for line in run.stdout.splitlines()
            if "[CADENCE-AB] " in line
        ]
        if run.returncode or len(rows) != 1:
            raise RuntimeError(run.stdout[-6000:])
        value = json.loads(rows[0])
        assert not value["cat"] and not value["tx"], value
        results.append(value)
        print(label, json.dumps(value, sort_keys=True), flush=True)

    assert results[0]["delivered"] == 0, results
    assert (
        results[1]["delivered"] == 1
        and results[1]["samples"] == 4096
        and results[1]["nonzero_samples"] > 0
    ), results
finally:
    SSTV.write_text(sstv_source)
    MODULE.write_text(module_source)
    QML.write_text(qml_source)
    for rig in rigs:
        for parent in (
            Path.home() / ".qttest/Library/Application Support/IU8LMC",
            Path.home() / ".qttest/Library/Caches/IU8LMC",
        ):
            path = parent / ("Decodium - " + rig + " - test")
            if path.is_dir():
                shutil.rmtree(path)
    build_app()
