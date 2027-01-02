#!/usr/bin/env python3
"""Exercise the real CAT mux using loopback, fake serial lines and no hardware."""
from pathlib import Path
import argparse
import os
import shlex
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--asan", action="store_true", help="enable AddressSanitizer")
parser.add_argument("--repeat", type=int, default=1)
args = parser.parse_args()
root = Path(__file__).resolve().parents[2]
net, radio = root / "src/net", root / "src/radio"
fixture = r'''
#include "DecodiumNativeCatShare.h"
#include "DecoPortRadioLibrary.h"
#include "DecoPortRigDriver.h"
#include "DecoPortVirtualPorts.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QSemaphore>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <atomic>
#include <cassert>

static std::atomic_int live{}, opens{}, queries{}, keys{}, releases{}, virtualOpens{};
static void offUi() { assert(QThread::currentThread() != qApp->thread()); }
static void onUi() { assert(QThread::currentThread() == qApp->thread()); }
struct Stall {
    std::atomic_bool armed{};
    QSemaphore entered, resume;
    void wait() {
        if (!armed.exchange(false)) return;
        entered.release();
        if (!resume.tryAcquire(1, 5000)) qFatal("UI blocked");
    }
};
static Stall opening, closing, listing;

struct Line final : QIODevice {
    using QIODevice::QIODevice;
    qint64 readData(char*, qint64) override { return -1; }
    qint64 writeData(const char* data, qint64 n) override {
        offUi();
        const QByteArray cmd(data, n);
        if (cmd == "FA;") ++queries;
        else if (cmd == "TX;") ++keys;
        else if (cmd == "RX;") ++releases;
        else qFatal("Unexpected command");
        return n;
    }
};
DecoPortSerialLine::DecoPortSerialLine(QObject* parent) : QObject(parent) {}
DecoPortSerialLine::~DecoPortSerialLine() { close(); }
bool DecoPortSerialLine::open(const QString& spec, const DecoPortLineSettings&, int, const QString& owner)
{
    offUi();
    if (spec == "fail") { m_error = "synthetic failure"; return false; }
    m_spec = spec;
    m_serialLease = decodium::ports::SerialPortRegistry::acquire({spec}, owner);
    assert(m_serialLease.isValid());
    if (spec == "Hidden") ++virtualOpens;
    else {
        assert(++live == 1);
        ++opens;
        opening.wait();
    }
    auto* line = new Line(this);
    line->open(QIODevice::ReadWrite);
    return true;
}
void DecoPortSerialLine::close()
{
    offUi();
    if (m_spec.isEmpty()) return;
    if (m_spec != "Hidden") { closing.wait(); assert(--live == 0); }
    m_serialLease.release();
    m_spec.clear();
}
bool DecoPortSerialLine::isOpen() const { return !m_spec.isEmpty(); }
QIODevice* DecoPortSerialLine::device() const { return findChild<QIODevice*>(); }
int DecoPortSerialLine::dsr() const { return 1; }
int DecoPortSerialLine::dcd() const { return 1; }

DecoPortRadioLibrary::DecoPortRadioLibrary() = default;
const DecoPortRadioLibrary& DecoPortRadioLibrary::instance() {
    offUi(); static const DecoPortRadioLibrary lib; return lib;
}
int DecoPortRadioLibrary::resolve(const QString&, QString*) const { return 1; }
QString DecoPortRadioLibrary::protocolOf(int) const { return "kenwood"; }
int DecoPortRigDriver::resolveModel(const QString&, const QString&, QString*) { return 1; }
DecoPortLineSettings DecoPortRigDriver::serialSettings(int, bool* known) { *known = true; return {}; }
namespace DecoPortVirtualPorts {
    bool available() { offUi(); return true; }
    QString bundledInstaller(QString*) { offUi(); return {}; }
    bool install(QString*) { qFatal("Unexpected install"); }
    Pair create(QString*) { qFatal("Unexpected creation"); }
    QString problemText(int) { return {}; }
    QVector<Pair> list(QString*) {
        offUi();
        listing.wait();
        return {{0, "Visible", "Hidden", 0}};
    }
}

template<typename Predicate> void until(Predicate ready)
{
    QElapsedTimer timer;
    timer.start();
    while (!ready()) {
        QCoreApplication::processEvents();
        if (timer.elapsed() > 3500) qFatal("Timed out waiting for fixture");
        QThread::msleep(1);
    }
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    int ticks = 0, direct = 0, shared = 0, errors = 0;
    QTimer beat;
    QObject::connect(&beat, &QTimer::timeout, [&]{ ++ticks; });
    beat.start(3);
    auto blocked = [&](Stall& stall) {
        const int before = ticks;
        until([&]{ return stall.entered.available() && ticks >= before + 3; });
        stall.entered.acquire();
    };
    auto fallback = [&](QString addr, QString why) {
        onUi(); assert(addr.isEmpty() && why.isEmpty() && !live);
        assert(decodium::ports::SerialPortRegistry::ownerForPort("Radio").isEmpty());
        ++direct;
    };
    auto failure = [&](QString addr, QString why) {
        onUi(); assert(addr.isEmpty() && !why.isEmpty() && !live); ++errors;
    };
    auto stale = [](QString, QString) { qFatal("Obsolete callback"); };
    QString address;
    auto ready = [&](QString addr, QString why) {
        onUi(); assert(addr.startsWith("127.0.0.1:") && why.isEmpty() && live == 1);
        ++shared;
        address = addr;
    };

    {
        DecodiumNativeCatShare share;
        share.redirect("Radio", "Rig", {}, false, fallback);
        assert(direct == 1);
        share.configure(true, false, 0, {});
        share.redirect("Radio", "Rig", {}, true, failure);
        until([&]{ return errors == 1; });
        share.redirect("fail", "Rig", {}, false, failure);
        until([&]{ return errors == 2; });
        assert(!opens);

        // Disable during open. No fallback until the simulated lease is free.
        opening.armed = true;
        share.redirect("Radio", "Rig", {}, false, fallback);
        blocked(opening);
        share.configure(false, false, 0, {});
        assert(direct == 1);
        opening.resume.release();
        until([&]{ return direct == 2; });

        QTcpServer reserve;
        assert(reserve.listen(QHostAddress::LocalHost, 0));
        const quint16 raw = reserve.serverPort();
        reserve.close();
        share.configure(true, true, raw, "Visible|Hidden");
        opening.armed = true;
        share.redirect("Old", "Rig", {}, false, stale);
        blocked(opening);
        share.release();
        listing.armed = true;
        share.redirect("Radio", "Rig", {}, false, ready);
        share.redirect("Radio", "Rig", {}, false, ready);
        opening.resume.release();
        blocked(listing);
        assert(shared == 2 && share.active() && opens == 3);

        // Hold the device list open while the mux is servicing commands.
        // Revoke permission after TX has entered the queue behind a query.
        QTcpSocket external, trusted;
        external.connectToHost(QHostAddress::LocalHost, raw);
        trusted.connectToHost(QHostAddress::LocalHost, address.section(':', 1).toUShort());
        until([&]{ return external.state() == QAbstractSocket::ConnectedState
                         && trusted.state() == QAbstractSocket::ConnectedState; });
        external.write("FA;TX;RX;");
        until([]{ return queries == 1; });
        share.configure(true, false, raw, {});
        until([]{ return releases == 1; });
        assert(!keys);
        listing.resume.release();
        until([&]{ return share.virtualPort() == "Visible"; });
        assert(virtualOpens == 1);

        // The trusted application keeps its normal access. A close must
        // put the synthetic radio back into RX before releasing the port.
        trusted.write("TX;");
        until([]{ return keys == 1; });
        closing.armed = true;
        share.configure(false, false, 0, {});
        share.release();
        share.redirect("Radio", "Rig", {}, false, fallback);
        blocked(closing);
        assert(direct == 2 && releases == 2);
        closing.resume.release();
        until([&]{ return direct == 3; });
        assert(!share.active() && share.virtualPort().isEmpty());

        // Reconfigure an in-flight open without losing its callback.
        share.configure(true, false, 0, {});
        opening.armed = true;
        share.redirect("Radio", "Rig", {}, false, ready);
        blocked(opening);
        share.configure(true, false, raw, {});
        opening.resume.release();
        until([&]{ return shared == 3; });
        assert(opens == 5);
        share.release();
        share.redirect("Other", "Rig", {}, false, stale);
    }
    QCoreApplication::processEvents();
    assert(live == 0 && keys == 1 && releases == 2);
    qInfo("PASS native CAT: fallback, lease, cancellation, reconfiguration, virtual port, PTT and teardown");
}
'''

with tempfile.TemporaryDirectory(prefix="decodium-native-share-") as folder:
    tmp = Path(folder)
    (tmp / "probe.cpp").write_text(fixture)
    moc = Path(subprocess.check_output(["pkg-config", "--variable=libexecdir", "Qt6Core"], text=True).strip()) / "moc"
    flags = shlex.split(subprocess.check_output(["pkg-config", "--cflags", "--libs", "Qt6Network", "Qt6Core"], text=True))
    if args.asan:
        flags.extend(["-g", "-fsanitize=address"])
    sources = [radio / "DecodiumNativeCatShare", net / "DecoPortCatMux", net / "DecoPortSerialLine"]
    for path in sources:
        subprocess.run([moc, path.with_suffix(".h"), "-o", "moc_" + path.name + ".cpp"], cwd=tmp, check=True)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC", "-I", radio, "-I", net,
                    *tmp.glob("*.cpp"), *(p.with_suffix(".cpp") for p in sources[:2]),
                    net / "DecoPortCatFraming.cpp", net / "DecodiumSerialPortRegistry.cpp",
                    *flags, "-o", "probe"], cwd=tmp, check=True)
    for _ in range(max(1, args.repeat)):
        subprocess.run([tmp / "probe"], cwd=tmp, check=True, timeout=20)
