#include "DecodiumNativeCatShare.h"

#include "DecoPortCatFraming.h"
#include "DecoPortCatMux.h"
#include "DecoPortRadioLibrary.h"
#include "DecoPortRigDriver.h"
#include "DecoPortVirtualPorts.h"

#include <QPointer>
#include <QThread>
#include <QTimer>
#include <QVariantMap>
#include <QtDebug>

#include <atomic>
#include <utility>

namespace {
constexpr int kSnapshotMs = 1000;
const char* const kDecodiumTap = "Decodium";
const char* const kRawTap = "CAT grezzo";

// Device enumeration and the installer can take seconds. Neither the UI
// nor the multiplexer (which services PTT) may wait for them.
template<typename Work, typename Done>
void runPortTask(QObject* owner, Work work, Done done)
{
    auto result = std::make_shared<decltype(work())>();
    auto* thread = QThread::create([work, result] { *result = work(); });
    QObject::connect(thread, &QThread::finished, owner, [result, done] { done(*result); },
                     Qt::QueuedConnection);
    QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}
} // namespace

// Owned only by the thread of the controller. No callback or reference to
// a caller's stack travels to the serial worker.
struct DecodiumNativeCatShare::Request
{
    QString port;
    QString rig;
    DecoPortLineSettings line;
    bool pttOnCatLines;
    using Ready = std::function<void(const QString&, const QString&)>;
    QList<Ready> callbacks;
    QString address;
    std::shared_ptr<std::atomic_bool> permission;

    bool matches(const QString& physical, const QString& rigName,
                 const DecoPortLineSettings& settings, bool onCatLines) const
    {
        return port == physical && rig == rigName && pttOnCatLines == onCatLines
            && line.baud == settings.baud && line.dataBits == settings.dataBits
            && line.stopBits == settings.stopBits && line.handshake == settings.handshake
            && line.rts == settings.rts && line.dtr == settings.dtr;
    }
};

// All serial operations, including close-before-open and the RX release in
// DecoPortCatMux::close(), run in the same FIFO. Only requested is shared.
struct DecodiumNativeCatShare::Worker final : QObject
{
    std::atomic<quint64> requested {0};
    std::unique_ptr<DecoPortCatMux> mux;

    void close()
    {
        if (mux) {
            mux->close();
            mux.reset();
        }
    }

    void monitor(DecodiumNativeCatShare* owner, quint64 id)
    {
        connect(mux.get(), &DecoPortCatMux::lost, owner, [owner, id](const QString& why) {
            if (owner->m_session != id) return;
            QPointer<DecodiumNativeCatShare> guard(owner);
            owner->release();
            if (guard && owner->m_session == id + 1)
                owner->setStatus(DecodiumNativeCatShare::tr("Radio port lost: %1").arg(why));
        });
        connect(mux.get(), &DecoPortCatMux::pttReleased, owner, [owner, id](const QString& who) {
            if (owner->m_session == id)
                owner->setStatus(DecodiumNativeCatShare::tr("Transmit released: %1 went away while transmitting").arg(who));
        });
        connect(mux.get(), &DecoPortCatMux::pttRefused, owner, [owner, id](const QString& who) {
            if (owner->m_session == id)
                owner->setStatus(DecodiumNativeCatShare::tr("Transmit refused to %1: allow transmit to let other programs key the radio")
                                    .arg(who));
        });

        auto* timer = new QTimer(mux.get());
        timer->setInterval(kSnapshotMs);
        connect(timer, &QTimer::timeout, mux.get(), [owner, id, mux = mux.get()] {
            int programs = 0;
            bool vcomOpen = false;
            for (const QVariant& v : mux->taps()) {
                QVariantMap const t = v.toMap();
                if (t.value(QStringLiteral("name")).toString() == QLatin1String(kDecodiumTap))
                    continue;
                programs += t.value(QStringLiteral("clients")).toInt();
                vcomOpen = vcomOpen || t.value(QStringLiteral("kind")).toString() == QLatin1String("serial");
            }
            QString const traffic = DecodiumNativeCatShare::tr("%1 commands, %2 answers routed, %3 to everyone, %4 transmit refused")
                                        .arg(mux->commandsSent()).arg(mux->repliesRouted())
                                        .arg(mux->broadcasts()).arg(mux->pttRefusedCount());
            QMetaObject::invokeMethod(owner, [owner, id, programs, traffic, vcomOpen] {
                if (owner->m_session == id)
                    owner->onSnapshot(programs, traffic, vcomOpen);
            }, Qt::QueuedConnection);
        });
        timer->start();
    }
};

DecodiumNativeCatShare::DecodiumNativeCatShare(QObject* parent)
    : QObject(parent)
{
    m_thread = new QThread;
    m_thread->setObjectName(QStringLiteral("DecoPortCatMux"));
    m_worker = new Worker;
    m_worker->moveToThread(m_thread);
    connect(m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    m_thread->start();
    m_status = tr("Off");
    refreshAvailability();
}

DecodiumNativeCatShare::~DecodiumNativeCatShare()
{
    // Only final teardown waits. Drain the queue while the callback target
    // still exists, then release the physical lease and destroy its owner.
    m_worker->requested = ++m_session;
    if (m_pending && m_pending->permission) m_pending->permission->store(false);
    QMetaObject::invokeMethod(m_worker, &Worker::close, Qt::BlockingQueuedConnection);
    m_thread->quit();
    m_thread->wait();
    delete m_thread;
}

bool DecodiumNativeCatShare::com0comInstalled() const { return m_installed; }
bool DecodiumNativeCatShare::com0comBundled() const { return m_bundled; }

void DecodiumNativeCatShare::refreshAvailability()
{
    const auto revision = ++m_virtualRevision;
    runPortTask(this, [] {
        return std::make_pair(DecoPortVirtualPorts::available(),
                              !DecoPortVirtualPorts::bundledInstaller().isEmpty());
    }, [this, revision](const auto& result) {
        if (revision != m_virtualRevision) return;
        m_installed = result.first;
        m_bundled = result.second;
        if (m_enabled && !m_busy && m_pair.isEmpty() && !m_active) {
            m_vcomStatus = m_installed
                ? tr("No virtual port yet: press \"Create virtual port\" "
                     "(Windows will ask for administrator rights)")
                : m_bundled
                    ? tr("com0com is not installed: press \"Create virtual port\" to install it "
                         "(Windows will ask for administrator rights)")
                    : tr("com0com is not installed and its installer is missing next to Decodium");
        }
        emit stateChanged();
    });
}

void DecodiumNativeCatShare::setStatus(const QString& s)
{
    if (m_status == s) return;
    m_status = s;
    emit stateChanged();
}

void DecodiumNativeCatShare::configure(bool enabled, bool allowPtt, int rawPort,
                                       const QString& rememberedPair)
{
    if (rawPort != 0 && (rawPort < 1024 || rawPort > 65535))
        rawPort = 0;
    bool const routeChanged = m_enabled != enabled || m_rawPort != rawPort;
    bool const changed = routeChanged || m_allowPtt != allowPtt;
    m_enabled = enabled;
    m_allowPtt = allowPtt;
    m_rawPort = rawPort;
    const bool pairChanged = !rememberedPair.isEmpty() && rememberedPair != m_pair;
    if (pairChanged) m_pair = rememberedPair;

    if (m_pending && m_pending->permission)
        m_pending->permission->store(!routeChanged && enabled && allowPtt);
    if (routeChanged && m_pending) {
        // A reconfiguration is not a cancellation. A pending caller still
        // needs a result, even if the new route is the direct serial port.
        if (m_pending->address.isEmpty())
            startMux();
        else
            release();
    }
    if (!enabled) {
        m_vcomStatus.clear();
        setStatus(tr("Off"));
    } else if (!m_active) {
        if (routeChanged || pairChanged) refreshAvailability();
        setStatus(tr("Waiting for the CAT to open"));
    } else if (pairChanged && !m_vcomOpen) {
        refreshAvailability();
        openVirtualTap();
    }
    if (changed) emit configChanged();
    emit stateChanged();
}

void DecodiumNativeCatShare::redirect(const QString& port, const QString& rigName,
                                      DecoPortLineSettings settings, bool pttOnCatLines,
                                      std::function<void(const QString&, const QString&)> ready)
{
    const QString physical = port.trimmed();
    if (!m_enabled && !m_closePending && !m_pending) {
        if (ready) ready({}, {});
        return;
    }
    if (m_pending && m_pending->matches(physical, rigName, settings, pttOnCatLines)) {
        if (m_active) {
            const QString address = m_pending->address;
            if (ready) ready(address, {});
        } else {
            m_pending->callbacks.append(std::move(ready));
        }
        return;
    }

    // A different request supersedes the old one. Revoke its permission
    // before queuing the close, including when open() is still in progress.
    if (m_pending && m_pending->permission) m_pending->permission->store(false);
    m_pending = std::make_unique<Request>();
    m_pending->port = physical;
    m_pending->rig = rigName;
    m_pending->line = settings;
    m_pending->pttOnCatLines = pttOnCatLines;
    m_pending->callbacks.append(std::move(ready));
    startMux();
}

void DecodiumNativeCatShare::startMux()
{
    auto* worker = m_worker;
    const auto id = ++m_session;
    worker->requested = id;
    m_closePending = true;
    m_active = false;
    m_vcomOpen = false;
    m_programs = 0;
    m_traffic.clear();
    auto permission = std::make_shared<std::atomic_bool>(m_enabled && m_allowPtt);
    m_pending->permission = permission;

    QMetaObject::invokeMethod(worker, [this, worker, id, permission, enabled = m_enabled,
                                       rawPort = m_rawPort, port = m_pending->port,
                                       rigName = m_pending->rig, settings = m_pending->line,
                                       pttOnCatLines = m_pending->pttOnCatLines]() mutable {
        if (worker->requested != id) return;
        worker->close();
        QString address, protocol, why, rawError;
        if (enabled && (port.isEmpty() || port.compare(QLatin1String("None"), Qt::CaseInsensitive) == 0)) {
            why = tr("Radio-protocol sharing not started: no CAT serial port is set");
        } else if (enabled && pttOnCatLines) {
            why = tr("Radio-protocol sharing not started: PTT uses RTS/DTR on the CAT port, "
                     "which cannot travel through the shared socket. Use CAT or VOX PTT, "
                     "or a separate PTT port.");
        } else if (enabled) {
            const auto& lib = DecoPortRadioLibrary::instance();
            int model = lib.resolve(rigName);
            if (!model) model = DecoPortRigDriver::resolveModel(rigName, QString());
            protocol = model ? lib.protocolOf(model) : QString();
            if (protocol.isEmpty()) protocol = QStringLiteral("binary");

            bool known = false;
            const auto caps = model ? DecoPortRigDriver::serialSettings(model, &known)
                                    : DecoPortLineSettings{};
            if (settings.dataBits <= 0) settings.dataBits = known ? caps.dataBits : 8;
            if (settings.stopBits <= 0) settings.stopBits = known ? caps.stopBits : 1;
            if (settings.handshake.isEmpty())
                settings.handshake = known ? caps.handshake : QStringLiteral("none");
            settings.parity = known ? caps.parity : QLatin1Char('N');

            if (worker->requested != id) return;
            worker->mux = std::make_unique<DecoPortCatMux>();
            auto* mux = worker->mux.get();
            mux->setDialect(decoport::cat::dialectFromName(protocol));
            mux->setPttPermission(permission);
            if (!mux->open(port, settings)) {
                why = tr("%1: %2").arg(port, mux->errorString());
            } else if (worker->requested == id) {
                const auto tap = mux->addTcpTap(0, QString::fromLatin1(kDecodiumTap), false, true);
                if (tap) {
                    address = QStringLiteral("127.0.0.1:%1").arg(tap);
                    if (rawPort > 0 && !mux->addTcpTap(quint16(rawPort), QString::fromLatin1(kRawTap), true))
                        rawError = tr("raw TCP port %1 is busy").arg(rawPort);
                    worker->monitor(this, id);
                } else {
                    why = tr("no local socket for Decodium's CAT");
                }
            }
            if (address.isEmpty() || worker->requested != id) worker->close();
            if (!why.isEmpty()) why = tr("Radio-protocol sharing not started: %1").arg(why);
        }
        if (worker->requested != id) return;
        QMetaObject::invokeMethod(this, [this, id, port, address, why, protocol, rawError] {
            if (id != m_session || !m_pending) return;
            m_closePending = false;
            m_active = !address.isEmpty();
            auto callbacks = std::move(m_pending->callbacks);
            if (m_active) {
                m_pending->address = address;
                m_status = tr("Sharing %1 in its own protocol (%2)").arg(port, protocol);
                m_vcomStatus = rawError;
                qInfo().noquote() << "[NATIVESHARE]" << port << "protocol" << protocol
                                  << "baud" << m_pending->line.baud << "Hamlib via" << address;
                openVirtualTap();
            } else {
                m_pending.reset();
                m_status = why.isEmpty() ? tr("Off") : why;
            }
            QPointer<DecodiumNativeCatShare> guard(this);
            for (const auto& callback : std::as_const(callbacks)) {
                if (!guard || id != m_session) return;
                if (callback) callback(address, why);
            }
            if (guard && id == m_session) emit stateChanged();
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void DecodiumNativeCatShare::stopMux()
{
    const auto id = ++m_session;
    auto* worker = m_worker;
    worker->requested = id;
    m_closePending = true;
    QMetaObject::invokeMethod(worker, [this, worker, id] {
        worker->close();
        QMetaObject::invokeMethod(this, [this, id] {
            if (id == m_session) m_closePending = false;
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void DecodiumNativeCatShare::release()
{
    if (!m_pending && !m_active) return;
    if (m_pending && m_pending->permission) m_pending->permission->store(false);
    m_pending.reset();
    stopMux();
    m_vcomOpen = false;
    m_active = false;
    m_programs = 0;
    m_traffic.clear();
    m_status = m_enabled ? tr("Waiting for the CAT to open") : tr("Off");
    emit stateChanged();
}

void DecodiumNativeCatShare::openVirtualTap()
{
    const auto id = m_session;
    const auto revision = m_virtualRevision;
    const auto pair = m_pair.split(QLatin1Char('|'));
    runPortTask(this, [pair]() -> QString {
        if (pair.size() != 2 || pair.at(0).isEmpty() || pair.at(1).isEmpty()) {
            return DecoPortVirtualPorts::available()
                ? tr("No virtual port yet: press \"Create virtual port\" "
                     "(Windows will ask for administrator rights)")
                : tr("com0com is not installed: press \"Create virtual port\" to install it "
                     "(Windows will ask for administrator rights)");
        }
        for (const auto& p : DecoPortVirtualPorts::list()) {
            if (p.visible != pair.at(0) || p.hidden != pair.at(1)) continue;
            return p.problem == 0 ? QString() : DecoPortVirtualPorts::problemText(p.problem);
        }
        return tr("The virtual port %1 no longer exists: press \"Create virtual port\"").arg(pair.at(0));
    }, [this, id, revision, pair](const QString& error) {
        if (id != m_session || !m_active || revision != m_virtualRevision || m_busy) return;
        if (!error.isEmpty()) {
            m_vcomStatus = error;
            emit stateChanged();
            return;
        }
        auto* worker = m_worker;
        QMetaObject::invokeMethod(worker, [this, worker, id, revision, pair] {
            if (worker->requested != id || !worker->mux) return;
            QString why;
            bool const ok = worker->mux->addSerialTap(pair.at(1), pair.at(0), true, &why);
            QMetaObject::invokeMethod(this, [this, id, revision, pair, ok, why] {
                if (id != m_session || revision != m_virtualRevision) return;
                m_vcomOpen = ok;
                m_vcomVisible = pair.at(0);
                m_vcomStatus = ok ? tr("In the other program choose your radio model on %1").arg(m_vcomVisible)
                                  : why;
                emit stateChanged();
            }, Qt::QueuedConnection);
        }, Qt::QueuedConnection);
    });
}

void DecodiumNativeCatShare::onSnapshot(int programs, const QString& traffic, bool open)
{
    if (programs == m_programs && traffic == m_traffic && open == m_vcomOpen)
        return;
    m_programs = programs;
    m_traffic = traffic;
    // La porta virtuale puo' sparire da sola (driver tolto, coppia rimossa).
    m_vcomOpen = open;
    emit stateChanged();
}

void DecodiumNativeCatShare::createVirtualPort()
{
    if (m_busy)
        return;
    m_busy = true;
    m_vcomStatus = tr("Preparing the virtual port: Windows will ask for administrator rights");
    emit stateChanged();

    QString const remembered = m_pair;
    runPortTask(this, [remembered] {
        QString error;
        QString pair;
        if (!DecoPortVirtualPorts::available())
            DecoPortVirtualPorts::install(&error);
        if (error.isEmpty()) {
            QStringList const want = remembered.split(QLatin1Char('|'));
            for (const DecoPortVirtualPorts::Pair& p : DecoPortVirtualPorts::list())
                if (want.size() == 2 && p.visible == want.at(0) && p.hidden == want.at(1))
                    pair = remembered;
            if (pair.isEmpty()) {
                DecoPortVirtualPorts::Pair const p = DecoPortVirtualPorts::create(&error);
                if (!p.hidden.isEmpty()) {
                    pair = p.visible + QLatin1Char('|') + p.hidden;
                    if (error.isEmpty())
                        error = DecoPortVirtualPorts::problemText(p.problem);
                }
            }
        }
        return std::make_pair(pair, error);
    }, [this, remembered](const auto& result) {
        m_busy = false;
        refreshAvailability();
        if (m_pair != remembered) {
            emit stateChanged();
            return;
        }
        const auto& pair = result.first;
        const auto& error = result.second;
        if (!pair.isEmpty() && pair != m_pair) {
            m_pair = pair;
            emit pairRemembered(pair);
        }
        if (!error.isEmpty()) {
            m_vcomStatus = error;
        } else if (m_active && !m_vcomOpen) {
            openVirtualTap();
        } else if (!m_active) {
            m_vcomStatus = tr("Virtual port %1 ready: it opens with the CAT")
                               .arg(pair.section(QLatin1Char('|'), 0, 0));
        }
        emit stateChanged();
    });
}
