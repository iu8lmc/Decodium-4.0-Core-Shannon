#!/usr/bin/env python3
"""Exercise the manager's actual QtConcurrent CAT port callbacks without radio I/O.

Run with Python 3, a C++17 compiler and pkg-config for Qt6Core/Qt6Concurrent.
The generated fixture never links Hamlib, QtSerialPort or the real detector.
"""
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
source = (root / "src/radio/DecodiumTransceiverManager.cpp").read_text()
header = (root / "src/radio/DecodiumTransceiverManager.h").read_text()
line_header = (root / "src/net/DecoPortSerialLine.h").read_text()


def block(start, text=source):
    pos = text.index(start)
    return text[pos:text.index("\n}", pos) + 2]


def method(name):
    return block("void DecodiumTransceiverManager::" + name + "(")


# Keep the real cancellation, configuration and dispatch paths. Stop before
# the first hardware operation or any teardown requiring a live transceiver.
connect = method("connectRig")
connect = (connect[:connect.index("    if (catSuppressedByEnvironment())")]
           + connect[connect.index("    QString const lowerPortType"):])
disconnect = method("disconnectRigInternal").split("    auto* xcv ", 1)[0]
continuation = method("continueRigConnection").split("    const auto settings = resolveSerial", 1)[0]
wake = method("requestRadioPowerOn").split("    if (!m_powerControlSupported)", 1)[0]
opening = method("openRigSession").split("    auto* thread =", 1)[0]
redirect = header[header.index("    using CatLineReady"):header.index("    void setCatLineRedirect")]
helpers = "\n".join(block(name) for name in (
    "QString normalizedSerialPortName(", "void appendUniqueSerialPort(", "int serialPortNumber(",
    "void sortSerialPorts(", "bool isDefaultSerialChoice(", "SerialPortCheck checkSerialPort(",
    "bool pttPortSharesCatPort("))
methods = "\n".join(method(name) for name in (
    "setConnecting", "setSerialPort", "noteCatConfigurationChanged", "refreshPorts", "disconnectRig",
    "scheduleTransientReconnect", "restartTransientCatConnectionNonBlocking"))

program = r'''
#include <QtCore/QtCore>
#include <QtConcurrent/QtConcurrentRun>
#include <atomic>
#include <functional>
#define CHECK(e) do { if (!(e)) qFatal("line %d: %s", __LINE__, #e); } while (false)

// Only the delayed endpoint and the first refresh wait for the test to
// release them. A second connection can thus finish before its predecessor.
QSemaphore blocked, resume, listing, resumeList;
std::atomic<int> checks{0}, scans{0}, lists{0};
void worker() { CHECK(QThread::currentThread() != qApp->thread()); }
bool serialPortCurrentlyAvailable(QString const& port) {
    worker();
    ++checks;
    if (port == "COM1") { blocked.release(); CHECK(resume.tryAcquire(1, 5000)); }
    return port != "COM7" && port != "COM9";
}
struct DecodiumRigDetector {
    static QVariantList detect() {
        worker();
        ++scans;
        QVariantList result;
        auto add = [&](QString port, QString key) {
            result << QVariantMap{{"catPort", port}, {"deviceKey", key}};
        };
        add("COM1", "first"); add("COM2", "second"); add("COM8", "moved");
        add("COM11", "ambiguous"); add("COM12", "ambiguous");
        return result;
    }
};
QStringList enumerateSerialPorts(QString const& cat, QString const& ptt) {
    worker();
    CHECK(cat.isEmpty() && ptt.isEmpty());
    if (++lists == 1) { listing.release(); CHECK(resumeList.tryAcquire(1, 5000)); }
    return {"COM2", "COM10"};
}
QString comparablePortName(QString s) { return s.toLower(); }
QString sanitizeHamlibFailure(QString s) { return s; }
bool isHamRadioDeluxeRig(QString const&) { return false; }
struct TransceiverFactory {
    enum { seven_data_bits, eight_data_bits, one_stop_bit, two_stop_bits, handshake_none,
           handshake_XonXoff, handshake_hardware, PTT_method_DTR, PTT_method_RTS };
    struct ParameterPack {
        QString serial_port, rig_name, ptt_port = "CAT";
        int baud = 19200, data_bits = eight_data_bits, stop_bits = two_stop_bits;
        int handshake = handshake_none, ptt_type = PTT_method_RTS;
        bool force_dtr = true, dtr_high = false, force_rts = false, rts_high = false;
        bool auto_power_on = false;
    };
};
''' + block("struct DecoPortLineSettings {", line_header) + ";\n" + block("struct SerialPortCheck {") + ";\n" + helpers + r'''
struct DecodiumTransceiverManager : QObject {
''' + redirect + r'''
    CatLineRedirect m_catLineRedirect;
    std::function<void()> m_catLineRelease;
    struct Probe { void cancel() { qFatal("unexpected baud probe"); } };
    struct {
        Probe *probe = nullptr;
        QFutureWatcher<SerialPortCheck> *portCheck = nullptr;
        std::unique_ptr<TransceiverFactory::ParameterPack> waitingForShare;
        bool refreshingPorts = false, repeatPortRefresh = false;
        int probeRate = 0, *pttGeneration = &probeRate, *morseGeneration = &probeRate;
        bool transceiver = false, xcvThread = false;
    } state, *d = &state;
    struct { void release() {} } m_catPortLease;
    QString m_portType = "serial", m_rigName = "mock", m_serialPort = "COM1", m_serialDeviceKey, m_pttPort;
    QStringList m_portList, opened;
    QList<bool> busy, wakeOnOpen;
    QElapsedTimer m_connectAttemptTimer;
    quint64 m_transientCatReconnectSerial = 0, m_catConfigurationRevision = 0;
    int m_transientCatRetryCount = 0, portsChanged = 0, moved = 0, cancelledWakes = 0;
    bool m_connecting = false, m_connected = false, m_loadingCatSettings = false;
    bool m_transientCatReconnectPending = false, m_catConfigurationReconnectPending = false;
    bool m_disconnectInProgress = false, m_reconnectAfterDisconnect = false;
    bool m_coldStartPowerOnPending = false, m_coldStartPowerOnWakeSent = false;
    bool m_radioPoweredOffByUser = false;
    std::function<void()> changed;
    void connectingChanged() { CHECK(thread() == QThread::currentThread()); busy << m_connecting; }
    void portListChanged() { CHECK(thread() == QThread::currentThread()); ++portsChanged; }
    void serialPortChanged() { ++moved; if (changed) changed(); }
    void scheduleTransientReconnect(const QString&);
    void restartTransientCatConnectionNonBlocking();
    void loadSerialHistory(bool) {}
    void serialDefaultsChanged() {}
    void enforceForceLineAvailability() {}
    void setCatCapabilities(bool, bool) {}
    void statusUpdate(QString) {}
    void errorOccurred(QString) { qFatal("unexpected CAT error"); }
    void radioActionCompleted(QString action, bool ok, QString) {
        CHECK(action == "Power on" && !ok);
        ++cancelledWakes;
    }
    void morseStopRequested() {}
    void setSerialPort(QString const&);
    void noteCatConfigurationChanged(QString const&, bool);
    void connectRig();
    void continueRigConnection(bool);
    void startRigSession();
    void openRigSession(const QString&, const QString&);
    void setConnecting(bool);
    void refreshPorts();
    void disconnectRig();
    void disconnectRigInternal(bool);
    void requestRadioPowerOn();
};
TransceiverFactory::ParameterPack buildParams(DecodiumTransceiverManager *m, bool wake) {
    TransceiverFactory::ParameterPack params{m->m_serialPort, m->m_rigName};
    params.auto_power_on = wake;
    return params;
}
''' + methods + connect + disconnect + r'''
    qFatal("unexpected live rig");
}
''' + wake + r'''
    qFatal("unexpected live power control");
}
''' + continuation + r'''
    CHECK(thread() == QThread::currentThread());
    if (serialTransport) CHECK(m_connecting);
    startRigSession(); // Fixed speed. Do not construct a serial probe.
}
''' + method("startRigSession") + opening + r'''
    CHECK(m_connecting && thread() == QThread::currentThread());
    opened << (shared.isEmpty() ? params.serial_port : shared);
    wakeOnOpen << params.auto_power_on;
}
using Manager = DecodiumTransceiverManager;
void until(std::function<bool()> done) {
    QElapsedTimer timer;
    timer.start();
    while (!done()) {
        CHECK(timer.elapsed() < 5000);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QThread::msleep(1);
    }
}
void drain() {
    CHECK(QThreadPool::globalInstance()->waitForDone(5000));
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    qInfo() << "CAT async port fixture, Qt" << qVersion();
    QThreadPool::globalInstance()->setMaxThreadCount(4);
    {
        Manager m;
        m.connectRig(); m.connectRig();
        CHECK(m.m_connecting && blocked.tryAcquire(1, 5000));
        int ticks = 0;
        QTimer heartbeat;
        QObject::connect(&heartbeat, &QTimer::timeout, [&]{ ++ticks; });
        heartbeat.start(5);
        until([&]{return ticks >= 10;});
        CHECK(m.opened.isEmpty() && checks == 1);
        resume.release();
        until([&]{return !m.m_connecting;});
        CHECK(m.opened == QStringList{"COM1"} && m.m_serialDeviceKey == "first");
        CHECK((m.busy == QList<bool>{true, false}));
        qInfo() << "PASS delayed discovery, UI heartbeat, duplicate click and identity capture";
    }
    {
        Manager m;
        m.requestRadioPowerOn();
        CHECK(m.m_coldStartPowerOnPending && blocked.tryAcquire(1, 5000));
        m.disconnectRig();
        CHECK(!m.m_connecting && !m.d->portCheck && !m.m_coldStartPowerOnPending);
        resume.release();
        drain();
        CHECK(m.opened.isEmpty() && m.m_serialDeviceKey.isEmpty() && !m.m_transientCatReconnectPending);
        qInfo() << "PASS manual cancellation during cold start";
    }
    for (bool wake : {false, true}) {
        Manager m;
        if (wake) m.requestRadioPowerOn(); else m.connectRig();
        CHECK(blocked.tryAcquire(1, 5000));
        m.setSerialPort("COM2");
        until([&]{return !m.opened.isEmpty();});
        resume.release();
        drain();
        CHECK(m.opened == QStringList{"COM2"} && m.m_serialDeviceKey == "second" && !m.m_connecting);
        CHECK(!m.m_coldStartPowerOnPending && m.wakeOnOpen == QList<bool>{false});
        CHECK(m.cancelledWakes == int(wake));
        qInfo() << "PASS late completion after replacement configuration, original wake =" << wake;
    }
    {
        Manager m;
        m.m_serialPort = "COM7"; m.m_serialDeviceKey = "moved";
        m.requestRadioPowerOn();
        until([&]{return !m.m_connecting;});
        CHECK(m.opened == QStringList{"COM8"} && m.wakeOnOpen == QList<bool>{true});
        qInfo() << "PASS explicit wake follows the same uniquely identified device";
    }
    {
        Manager m;
        m.refreshPorts();
        CHECK(listing.tryAcquire(1, 5000));
        for (int i = 0; i < 10; ++i) m.refreshPorts();
        m.setSerialPort("COM5"); m.m_pttPort = "COM3";
        resumeList.release();
        until([&]{return !m.d->refreshingPorts;});
        CHECK(lists == 2 && m.portsChanged == 1);
        CHECK((m.m_portList == QStringList{"COM2", "COM3", "COM5", "COM10"}));
        qInfo() << "PASS coalesced refresh, latest selected ports, sort and change notification";
    }
    {
        Manager m;
        m.m_serialPort = "COM7"; m.m_serialDeviceKey = "moved";
        m.connectRig();
        until([&]{return !m.m_connecting;});
        CHECK(m.m_serialPort == "COM8" && m.opened == QStringList{"COM8"} && m.moved == 1);
        m.opened.clear();
        m.m_serialPort = "COM7"; m.changed = [&]{ m.disconnectRig(); };
        m.connectRig();
        until([&]{return !m.m_connecting;});
        CHECK(m.opened.isEmpty());
        qInfo() << "PASS unique relocation and cancellation during change notification";
    }
    for (QString key : {"ambiguous", "absent", ""}) {
        Manager m;
        m.m_serialPort = "COM9"; m.m_serialDeviceKey = key;
        auto before = scans.load();
        m.connectRig();
        until([&]{return !m.m_connecting && !m.d->refreshingPorts;});
        CHECK(m.opened.isEmpty() && m.m_serialPort == "COM9" && m.m_transientCatReconnectPending);
        CHECK(scans == before + (key.isEmpty() ? 0 : 1));
    }
    qInfo() << "PASS ambiguous, absent or unknown USB identity cannot redirect";
    {
        Manager m;
        m.m_serialPort = "COM9";
        m.requestRadioPowerOn();
        until([&]{return !m.m_connecting && !m.d->refreshingPorts;});
        CHECK(m.opened.isEmpty() && m.m_coldStartPowerOnPending && m.m_transientCatReconnectPending);
        const auto retryTicket = m.m_transientCatReconnectSerial;
        CHECK(m.m_transientCatRetryCount == 1);
        m.setSerialPort("COM2");
        CHECK(!m.m_coldStartPowerOnPending && !m.m_coldStartPowerOnWakeSent);
        CHECK(m.cancelledWakes == 1 && !m.m_transientCatReconnectPending);
        CHECK(m.m_transientCatReconnectSerial != retryTicket && m.m_transientCatRetryCount == 0);
        qInfo() << "PASS changing port while awaiting USB does not transfer the wake request";
    }
    {
        Manager m;
        auto before = checks.load();
        m.m_portType = "usb"; m.m_serialPort = "1234:5678";
        m.connectRig();
        CHECK(m.opened == QStringList{"1234:5678"} && before == checks && !m.d->portCheck);
        qInfo() << "PASS direct USB bypass";
    }
    {
        Manager m;
        m.m_serialPort = "COM2";
        QList<Manager::CatLineReady> callbacks;
        int released = 0;
        m.m_catLineRelease = [&]{ ++released; };
        m.m_catLineRedirect = [&](QString port, QString rig, const DecoPortLineSettings& line,
                                  bool pttOnCat, Manager::CatLineReady ready) {
            CHECK(port == m.m_serialPort && rig == "mock" && pttOnCat);
            CHECK(line.baud == 19200 && line.dataBits == 8 && line.stopBits == 2);
            CHECK(line.handshake == "none" && line.dtr == 0 && line.rts == -1);
            callbacks << ready;
        };
        m.connectRig();
        until([&]{return callbacks.size() == 1;});
        CHECK(m.m_connecting && m.d->waitingForShare && m.opened.isEmpty());
        int const before = checks.load();
        m.connectRig();
        CHECK(!m.d->portCheck && checks == before);
        m.disconnectRig();
        callbacks[0]("stale", {});
        CHECK(!m.m_connecting && !m.d->waitingForShare && released == 1 && m.opened.isEmpty());
        m.connectRig();
        until([&]{return callbacks.size() == 2;});
        m.setSerialPort("COM8");
        until([&]{return callbacks.size() == 3;});
        callbacks[1]("stale", {});
        CHECK(m.m_connecting && m.d->waitingForShare && released == 2 && m.opened.isEmpty());
        callbacks[2]("shared", {});
        callbacks[2]("duplicate", {});
        CHECK(!m.m_connecting && !m.d->waitingForShare && m.opened == QStringList{"shared"});
        qInfo() << "PASS deferred share, cancellation, replacement and duplicate replies";
    }
    {
        Manager::CatLineReady late;
        auto m = new Manager;
        m->m_serialPort = "COM2";
        m->m_catLineRedirect = [](auto, auto, auto, bool, auto ready) { ready({}, "disabled"); };
        m->connectRig();
        until([&]{return !m->m_connecting;});
        CHECK(m->opened == QStringList{"COM2"});
        m->m_catLineRedirect = [&](auto, auto, auto, bool, auto ready) { late = ready; };
        m->connectRig();
        until([&]{return bool(late);});
        delete m;
        late("stale", {});
        qInfo() << "PASS inline share fallback and late share callback after destruction";
    }
    {
        auto m = new Manager;
        m->connectRig();
        CHECK(blocked.tryAcquire(1, 5000));
        delete m;
        resume.release();
        drain();
        qInfo() << "PASS owner destruction during enumeration";
    }
}
'''

flags = shlex.split(subprocess.check_output(
    ["pkg-config", "--cflags", "--libs", "Qt6Concurrent", "Qt6Core"], text=True))
if sys.platform == "darwin":
    qt_lib = subprocess.check_output(["pkg-config", "--variable=libdir", "Qt6Core"], text=True).strip()
    flags.append("-Wl,-rpath," + qt_lib)
with tempfile.TemporaryDirectory(prefix="cat-port-async-") as work:
    cpp = Path(work) / "check.cpp"
    binary = Path(work) / "check"
    cpp.write_text(program)
    subprocess.run([*shlex.split(os.environ.get("CXX", "c++")), "-std=c++17", str(cpp),
                    *flags, "-o", str(binary)], check=True)
    subprocess.run([str(binary)], cwd=work, timeout=30, check=True)
