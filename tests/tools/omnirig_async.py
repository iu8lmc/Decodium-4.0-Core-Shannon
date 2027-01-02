#!/usr/bin/env python3
"""Exercise the OmniRig manager with Qt Core and a stalled mock COM server."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile

radio = Path(__file__).resolve().parents[2] / "src/radio"
fixture = r'''
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QSemaphore>
#include <QSettings>
#include <QThread>
#include <QTimer>
#include <QVariant>
#include <atomic>
#include <cassert>

static std::atomic_int apartments{}, objects{}, polls{}, writes{}, status{4}, checks{};
static QSemaphore statusEntered, statusRelease, pollEntered, pollRelease, readyPosted;
static std::atomic_bool stallStatus{}, stallPoll{}, failRig{}, markReady{};
static thread_local bool apartment{};
constexpr int COINIT_APARTMENTTHREADED = 2;
static bool SUCCEEDED(int value) { return value == 0; }
static int CoInitializeEx(void*, int mode)
{
    assert(!apartment && mode == COINIT_APARTMENTTHREADED);
    assert(QThread::currentThread() != qApp->thread());
    apartment = true;
    ++apartments;
    return 0;
}
static void CoUninitialize() { assert(apartment); apartment = false; --apartments; }

struct QAxObject : QObject {
    QByteArray name;
    QAxObject(const char* type, QObject* parent) : QObject(parent), name(type)
    {
        assert(apartment || QThread::currentThread() == qApp->thread());
        ++objects;
    }
    ~QAxObject() override
    {
        assert(thread() == QThread::currentThread());
        assert(apartment || thread() == qApp->thread());
        --objects;
    }
    bool isNull() const { return false; }
    QAxObject* querySubObject(const char* type)
    {
        assert(thread() == QThread::currentThread());
        if (failRig.exchange(false)) return nullptr;
        return new QAxObject(type, this);
    }
    QVariant property(const char* key)
    {
        assert(apartment && thread() == QThread::currentThread());
        const QByteArray param(key);
        if (param == "WriteableParams" && markReady.exchange(false))
            QTimer::singleShot(0, this, []{ readyPosted.release(); });
        if (param == "Status") {
            if (stallStatus.exchange(false)) {
                statusEntered.release();
                if (!statusRelease.tryAcquire(1, 4000)) qFatal("Blocked startup");
            }
            const int sample = status.load();
            ++checks;
            return sample;
        }
        if (param == "FreqA") {
            ++polls;
            if (stallPoll.exchange(false)) {
                pollEntered.release();
                if (!pollRelease.tryAcquire(1, 4000)) qFatal("Blocked poll");
            }
            return name == "Rig1" ? 14074000 : 7074000;
        }
        if (param == "FreqB") return 14074000 + polls.load();
        return 0;
    }
    void dynamicCall(const char*, QVariant) { ++writes; }
};
'''

checks = r'''
template<typename Predicate> void until(Predicate ready)
{
    QElapsedTimer timer;
    timer.start();
    while (!ready()) {
        QCoreApplication::processEvents();
        if (timer.elapsed() > 2000) qFatal("Timed out waiting for mock");
        QThread::msleep(1);
    }
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, app.applicationDirPath());
    qunsetenv("DECODIUM_OMNIRIG_MOCK");
    int ticks = 0, errors = 0, connected = 0, transitions = 0;
    QTimer beat;
    QObject::connect(&beat, &QTimer::timeout, [&]{ ++ticks; });
    beat.start(2);
    using Manager = DecodiumOmniRigManager;
    {
        Manager m;
        m.setPollInterval(99);
        QObject::connect(&m, &Manager::errorOccurred, [&]{ ++errors; });
        QObject::connect(&m, &Manager::connectedChanged, [&]{ if (m.connected()) ++connected; });
        QObject::connect(&m, &Manager::connectingChanged, [&]{ ++transitions; });

        stallStatus = true;
        m.connectRig();
        assert(m.connecting() && !m.connected());
        m.connectRig();
        until([&]{ return statusEntered.available() && ticks >= 3; });
        statusEntered.acquire();
        m.disconnectRig();
        assert(!m.connecting() && !m.connected());
        m.setRigName("OmniRig Rig 2");
        m.connectRig();
        until([&]{ return m.connected() && m.frequency() == 7074000; });
        statusRelease.release();
        until([]{ return apartments == 1; });
        assert(connected == 1 && errors == 0 && transitions == 4 && polls == 1);

        // A delayed read from Rig 2 must not overwrite Rig 1 or queue a burst.
        stallPoll = true;
        auto request = [&]{ assert(QMetaObject::invokeMethod(&m, "onPollTimer")); };
        request();
        int before = ticks;
        until([&]{ return pollEntered.available() && ticks >= before + 3; });
        for (int i = 0; i < 10; ++i) request();
        m.disconnectRig();
        m.setRigName("OmniRig Rig 1");
        m.connectRig();
        until([&]{ return m.connected() && m.frequency() == 14074000; });
        pollRelease.release();
        until([]{ return apartments == 1; });
        QCoreApplication::processEvents();
        assert(m.frequency() == 14074000 && polls == 3 && errors == 0);

        status = 3;
        for (int i = 0; i < 5; ++i) {
            request();
            until([&]{ return m.txFrequency() == 14074004 + i; });
            assert(m.connected() == (i < 4));
        }
        assert(errors == 1);
        until([]{ return apartments == 0 && objects == 0; });

        failRig = true;
        m.connectRig();
        until([&]{ return !m.connecting(); });
        assert(!m.connected() && errors == 2);
        until([]{ return apartments == 0 && objects == 0; });

        // The worker has already queued the successful result. Cancel before
        // the UI consumes it and start another attempt on a different rig.
        status = 4;
        markReady = true;
        m.connectRig();
        assert(readyPosted.tryAcquire(1, 2000));
        m.disconnectRig();
        m.setRigName("OmniRig Rig 2");
        status = 3;

        // The rig can start offline, then come online at the next retry.
        int previous = checks;
        m.connectRig();
        until([&]{ return checks > previous; });
        assert(m.connecting() && !m.connected());
        status = 4;
        until([&]{ return m.connected(); });
        m.disconnectRig();
        until([]{ return apartments == 0 && objects == 0; });

        // Close the owner while a COM read is still pending.
        stallStatus = true;
        m.connectRig();
        until([]{ return statusEntered.available(); });
    }
    statusRelease.release();
    until([]{ return apartments == 0 && objects == 0; });
    QCoreApplication::processEvents();
    assert(writes == 0 && connected == 3 && errors == 2);
    qInfo("PASS OmniRig: asynchronous startup, cancellation, stale poll, retry, shutdown, no writes");
}
'''

with tempfile.TemporaryDirectory(prefix="decodium-omnirig-") as temp:
    tmp = Path(temp)
    # Select the actual ActiveQt branch in a scratch copy. Never load ActiveQt
    # or launch an external executable, even when running this test on Windows.
    source = (radio / "DecodiumOmniRigManager.cpp").read_text()
    source = source[:source.index("#if defined(Q_OS_WIN)")] + fixture + source[source.index("#include <QFileInfo>"):]
    source = source.replace("#if defined(Q_OS_WIN) && DECODIUM_HAS_QAXOBJECT", "#if 1")
    source = source.replace("#include <objbase.h>", "").replace("QProcess::startDetached(path, {});", "qFatal(\"Unexpected server launch\");")
    assert "QProcess::startDetached" not in source
    (tmp / "probe.cpp").write_text(source + "\n" + checks)
    moc = Path(subprocess.check_output(["pkg-config", "--variable=libexecdir", "Qt6Core"], text=True).strip()) / "moc"
    flags = shlex.split(subprocess.check_output(["pkg-config", "--cflags", "--libs", "Qt6Core"], text=True))
    subprocess.run([moc, radio / "DecodiumOmniRigManager.h", "-o", "moc.cpp"], cwd=tmp, check=True)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC", "-I", radio, "probe.cpp",
                    "moc.cpp", *flags, "-o", "probe"], cwd=tmp, check=True)
    subprocess.run([tmp / "probe"], cwd=tmp, check=True, timeout=15)
