#include "DecodiumOmniRigManager.h"
#include "DecodiumProfileSettings.h"

#if defined(Q_OS_WIN)
#  if defined(__has_include)
#    if __has_include(<QtAxContainer/qaxobject.h>)
#      include <QtAxContainer/qaxobject.h>
#      define DECODIUM_HAS_QAXOBJECT 1
#    elif __has_include(<ActiveQt/qaxobject.h>)
#      include <ActiveQt/qaxobject.h>
#      define DECODIUM_HAS_QAXOBJECT 1
#    elif __has_include(<QtActiveQt/qaxobject.h>)
#      include <QtActiveQt/qaxobject.h>
#      define DECODIUM_HAS_QAXOBJECT 1
#    elif __has_include(<QAxObject>)
#      include <QAxObject>
#      define DECODIUM_HAS_QAXOBJECT 1
#    else
#      define DECODIUM_HAS_QAXOBJECT 0
#    endif
#  else
#    include <QAxObject>
#    define DECODIUM_HAS_QAXOBJECT 1
#  endif
#else
#  define DECODIUM_HAS_QAXOBJECT 0
#endif
#include <QFileInfo>
#include <QCoreApplication>
#include <QProcess>
#include <QSettings>
#include <QThread>
#include <QTimer>
#include <QPointer>
#include <memory>
#include <QDebug>
#include <QVariant>

namespace {
constexpr int OMNI_ST_NOTCONFIGURED = 0;
constexpr int OMNI_ST_DISABLED = 1;
constexpr int OMNI_ST_PORTBUSY = 2;
constexpr int OMNI_ST_NOTRESPONDING = 3;
constexpr int OMNI_ST_ONLINE = 4;

[[maybe_unused]] constexpr int OMNI_PM_FREQ = 0x00000002;
[[maybe_unused]] constexpr int OMNI_PM_FREQA = 0x00000004;
[[maybe_unused]] constexpr int OMNI_PM_FREQB = 0x00000008;
[[maybe_unused]] constexpr int OMNI_PM_RX = 0x00200000;
[[maybe_unused]] constexpr int OMNI_PM_TX = 0x00400000;
[[maybe_unused]] constexpr int OMNI_PM_CW_U = 0x00800000;
[[maybe_unused]] constexpr int OMNI_PM_CW_L = 0x01000000;
[[maybe_unused]] constexpr int OMNI_PM_SSB_U = 0x02000000;
[[maybe_unused]] constexpr int OMNI_PM_SSB_L = 0x04000000;
[[maybe_unused]] constexpr int OMNI_PM_DIG_U = 0x08000000;
[[maybe_unused]] constexpr int OMNI_PM_DIG_L = 0x10000000;
[[maybe_unused]] constexpr int OMNI_PM_AM = 0x20000000;
[[maybe_unused]] constexpr int OMNI_PM_FM = 0x40000000;

[[maybe_unused]] QString omniRigStatusName(int status)
{
    switch (status) {
    case OMNI_ST_NOTCONFIGURED: return QStringLiteral("Non configurato");
    case OMNI_ST_DISABLED: return QStringLiteral("Disabilitato");
    case OMNI_ST_PORTBUSY: return QStringLiteral("Porta occupata");
    case OMNI_ST_NOTRESPONDING: return QStringLiteral("Non risponde");
    case OMNI_ST_ONLINE: return QStringLiteral("Online");
    default: return QStringLiteral("Sconosciuto (%1)").arg(status);
    }
}

QString normalizePttMethod(QString method, const QString& fallback = QStringLiteral("CAT"))
{
    method = method.trimmed().toUpper();
    if (method == QStringLiteral("VOX") || method == QStringLiteral("CAT")
            || method == QStringLiteral("DTR") || method == QStringLiteral("RTS")) {
        return method;
    }
    return fallback;
}

QString pttMethodFromSettings(const QVariant& raw, const QString& fallback)
{
    if (!raw.isValid())
        return fallback;

    const QString text = raw.toString().trimmed().toUpper();
    const QString normalized = normalizePttMethod(text, QString());
    if (!normalized.isEmpty())
        return normalized;

    bool ok = false;
    const int legacyValue = raw.toInt(&ok);
    if (ok) {
        switch (legacyValue) {
        case 0: return QStringLiteral("VOX");
        case 1: return QStringLiteral("CAT");
        case 2: return QStringLiteral("DTR");
        case 3: return QStringLiteral("RTS");
        default: break;
        }
    }
    return fallback;
}

int boundedPollInterval(int value)
{
    return qBound(1, value, 99);
}

bool isOmniRigRigName(const QString& rigName)
{
    return rigName.trimmed().startsWith(QStringLiteral("OmniRig"), Qt::CaseInsensitive);
}

bool envFlagEnabled(const char* name)
{
    const QString value = qEnvironmentVariable(name).trimmed().toLower();
    return value == QStringLiteral("1")
        || value == QStringLiteral("true")
        || value == QStringLiteral("yes")
        || value == QStringLiteral("on");
}

bool omniRigMockRequested()
{
    const bool settingEnabled =
        decodium::profiledSettingsValue(QStringLiteral("CAT_OmniRig"),
                                        QStringLiteral("mockEnabled"),
                                        false).toBool();
    return settingEnabled || envFlagEnabled("DECODIUM_OMNIRIG_MOCK");
}

double omniRigMockFrequency()
{
    bool ok = false;
    const double envFreq = qEnvironmentVariable("DECODIUM_OMNIRIG_MOCK_FREQ").toDouble(&ok);
    if (ok && envFreq > 0.0) {
        return envFreq;
    }
    return 14074000.0;
}

QString omniRigMockMode()
{
    const QString mode = qEnvironmentVariable("DECODIUM_OMNIRIG_MOCK_MODE").trimmed().toUpper();
    return mode.isEmpty() ? QStringLiteral("DATA-U") : mode;
}

} // namespace

#if defined(Q_OS_WIN) && DECODIUM_HAS_QAXOBJECT
#include <objbase.h>
// OmniRig COM ProgID
static const char* OMNIRIG_PROGID = "OmniRig.OmniRigX";

namespace {
QAxObject* createOmniRigObject(QObject* parent)
{
    auto* object = new QAxObject(OMNIRIG_PROGID, parent);
    if (!object || object->isNull()) {
        delete object;
        return nullptr;
    }
    return object;
}

} // namespace

// Keep the slow server activation, readiness checks and periodic reads on
// one STA. Only values cross threads. The command interface (including PTT)
// stays in its original apartment and is bound once the server is online.
struct DecodiumOmniRigManager::Reader final : QObject
{
    explicit Reader(DecodiumOmniRigManager* manager)
        : owner(manager), session(manager->m_session), name(manager->rigName()) {}

    ~Reader() override
    {
        delete rig;
        delete server;
        if (comInitialized) CoUninitialize();
    }

    template<typename Callback>
    void post(Callback callback)
    {
        if (thread()->isInterruptionRequested()) return;
        // Check the guarded pointer only in the GUI thread. A queued answer
        // can outlive a cancellation, a backend switch or the manager itself.
        QMetaObject::invokeMethod(qApp, [weak = owner, id = session, callback] {
            if (weak && weak->m_session == id) callback(weak.data());
        }, Qt::QueuedConnection);
    }

    void fail(const QString& message)
    {
        post([message](auto* manager) { manager->connectionFailed(message); });
    }

    void start()
    {
        if (thread()->isInterruptionRequested()) return;
        comInitialized = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
        if (!comInitialized) {
            fail(QStringLiteral("OmniRig: impossibile inizializzare COM."));
            return;
        }
        openServer();
    }

    void openServer()
    {
        if (thread()->isInterruptionRequested()) return;
        server = createOmniRigObject(this);
        if (thread()->isInterruptionRequested()) return;
        if (!server) {
            if (retriesLeft < 0) {
                for (const QString& path : {QStringLiteral("C:/Program Files (x86)/Afreet/OmniRig/OmniRig.exe"),
                                            QStringLiteral("C:/Program Files/Afreet/OmniRig/OmniRig.exe")}) {
                    if (!QFileInfo::exists(path)) continue;
                    QProcess::startDetached(path, {});
                    retriesLeft = 10;
                    break;
                }
            }
            if (retriesLeft > 0) {
                --retriesLeft;
                QTimer::singleShot(500, this, &Reader::openServer);
                return;
            }
            fail(QStringLiteral("OmniRig non trovato. Verifica che OmniRig.exe sia installato e configurato."));
            return;
        }
        rig = server->querySubObject(name == "OmniRig Rig 2" ? "Rig2" : "Rig1");
        if (!rig || rig->isNull()) {
            fail(QStringLiteral("OmniRig: impossibile ottenere l'interfaccia del rig."));
            return;
        }
        checkStatus();
    }

    void checkStatus()
    {
        if (thread()->isInterruptionRequested()) return;
        const int status = rig->property("Status").toInt();
        if (thread()->isInterruptionRequested()) return;
        if (status == OMNI_ST_ONLINE) {
            const int readable = rig->property("ReadableParams").toInt();
            const int writable = rig->property("WriteableParams").toInt();
            post([readable, writable](auto* manager) { manager->bindOnlineRig(readable, writable); });
            return;
        }
        if (checks == 3) {
            post([status](auto* manager) {
                emit manager->statusUpdate(QStringLiteral("OmniRig: attesa rig (%1)...")
                                           .arg(omniRigStatusName(status)));
            });
        }
        if (checks++ < 24) {
            QTimer::singleShot(250, this, &Reader::checkStatus);
            return;
        }
        fail("OmniRig: stato rig = " + omniRigStatusName(status)
             + ". Verifica configurazione OmniRig, radio accesa e porta libera.");
    }

    const QPointer<DecodiumOmniRigManager> owner;
    const quint64 session;
    const QString name;
    bool comInitialized = false;
    QAxObject* server = nullptr;
    QAxObject* rig = nullptr;
    int retriesLeft = -1;
    int checks = 0;
};

// Mappa param OmniRig → stringa modo
QString DecodiumOmniRigManager::modeFromParam(int param) const
{
    if (param & OMNI_PM_CW_U)  return "CW-R";
    if (param & OMNI_PM_CW_L)  return "CW";
    if (param & OMNI_PM_DIG_U) return "DATA-U";
    if (param & OMNI_PM_DIG_L) return "DATA-L";
    if (param & OMNI_PM_SSB_U) return "USB";
    if (param & OMNI_PM_SSB_L) return "LSB";
    if (param & OMNI_PM_AM)    return "AM";
    if (param & OMNI_PM_FM)    return "FM";
    return "USB";
}

int DecodiumOmniRigManager::modeToParam(const QString& mode) const
{
    const QString m = mode.trimmed().toUpper();
    if (m == QStringLiteral("CW-R")) return OMNI_PM_CW_U;
    if (m == QStringLiteral("CW")) return OMNI_PM_CW_L;
    if (m == QStringLiteral("USB")) return OMNI_PM_SSB_U;
    if (m == QStringLiteral("LSB")) return OMNI_PM_SSB_L;
    if (m == QStringLiteral("DATA-U") || m == QStringLiteral("DATA-USB")
            || m == QStringLiteral("DIGU") || m == QStringLiteral("PKT")
            || m == QStringLiteral("PKT-U") || m == QStringLiteral("FT8")
            || m == QStringLiteral("FT4") || m == QStringLiteral("FT2")) {
        return OMNI_PM_DIG_U;
    }
    if (m == QStringLiteral("DATA-L") || m == QStringLiteral("DATA-LSB")
            || m == QStringLiteral("DIGL") || m == QStringLiteral("PKT-L")) {
        return OMNI_PM_DIG_L;
    }
    if (m == QStringLiteral("AM")) return OMNI_PM_AM;
    if (m == QStringLiteral("FM") || m == QStringLiteral("DIG-FM")) return OMNI_PM_FM;
    return 0;
}

DecodiumOmniRigManager::DecodiumOmniRigManager(QObject* parent)
    : QObject(parent)
{
    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(m_pollInterval * 1000);
    connect(m_pollTimer, &QTimer::timeout, this, &DecodiumOmniRigManager::onPollTimer);
    loadSettings();
}

DecodiumOmniRigManager::~DecodiumOmniRigManager()
{
    disconnectRig();
}

void DecodiumOmniRigManager::connectRig()
{
    if (m_connected) return;
    if (m_connecting) {
        emit statusUpdate(QStringLiteral("OmniRig: connessione già in corso, retry ignorato."));
        return;
    }
    const auto session = ++m_session;
    m_connecting = true;
    emit connectingChanged();
    if (session != m_session) return;

    m_mockEnabled = omniRigMockRequested();
    if (m_mockEnabled) {
        m_frequency = omniRigMockFrequency();
        m_txFrequency = m_frequency;
        m_mode = omniRigMockMode();
        m_readableParams = OMNI_PM_FREQ | OMNI_PM_FREQA | OMNI_PM_FREQB
                         | OMNI_PM_RX | OMNI_PM_TX
                         | OMNI_PM_CW_U | OMNI_PM_CW_L
                         | OMNI_PM_SSB_U | OMNI_PM_SSB_L
                         | OMNI_PM_DIG_U | OMNI_PM_DIG_L
                         | OMNI_PM_AM | OMNI_PM_FM;
        m_writableParams = m_readableParams;
        m_connected = true;
        m_connecting = false;
        emit connectingChanged();
        if (session != m_session) return;
        emit connectedChanged();
        emit frequencyChanged();
        emit txFrequencyChanged();
        emit modeChanged();
        emit statusUpdate(QStringLiteral("OmniRig mock connesso: %1 Hz, %2")
                          .arg(QString::number(m_frequency, 'f', 0), m_mode));
        m_pollTimer->start();
        return;
    }

    auto* worker = new QThread;
    worker->setObjectName(QStringLiteral("OmniRigReader"));
    m_reader = new Reader(this);
    m_reader->moveToThread(worker);
    connect(worker, &QThread::started, m_reader, &Reader::start, Qt::QueuedConnection);
    connect(worker, &QThread::finished, m_reader, &QObject::deleteLater);
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start();
    emit statusUpdate("Connessione a OmniRig (" + m_rigName + ")…");
}

void DecodiumOmniRigManager::connectionFailed(const QString& message)
{
    const auto nextSession = m_session + 1;
    disconnectRig();
    if (m_session == nextSession) emit errorOccurred(message);
}

void DecodiumOmniRigManager::bindOnlineRig(int readable, int writable)
{
    if (!m_connecting || !m_reader) return;
    if (m_reader->name != m_rigName) {
        disconnectRig();
        return;
    }
    const auto session = m_session;
    std::unique_ptr<QAxObject> server(createOmniRigObject(this));
    if (m_session != session) return;
    if (!server) {
        connectionFailed(QStringLiteral("Impossibile avviare il server COM di OmniRig."));
        return;
    }
    auto* rig = server->querySubObject(m_rigName == "OmniRig Rig 2" ? "Rig2" : "Rig1");
    if (session != m_session) return;
    if (!rig || rig->isNull()) {
        connectionFailed(QStringLiteral("OmniRig: impossibile ottenere l'interfaccia del rig."));
        return;
    }
    QAxObject* portBits = nullptr;
    const QString ptt = normalizePttMethod(m_pttMethod);
    if (ptt == "DTR" || ptt == "RTS") {
        portBits = rig->querySubObject("PortBits");
        if (session != m_session) return;
        if (!portBits || portBits->isNull()) {
            connectionFailed("OmniRig: impossibile accedere a PortBits per PTT " + ptt + ".");
            return;
        }

        // Stato iniziale sicuro: non keyare la radio appena si connette.
        if (ptt == "DTR")
            portBits->dynamicCall("SetDtr(bool)", false);
        else
            portBits->dynamicCall("SetRts(bool)", false);
        if (session != m_session) return;
    }

    m_omniRig = server.release();
    m_rig = rig;
    m_portBits = portBits;
    m_readableParams = readable;
    m_writableParams = writable;
    m_connected = true;
    m_connecting = false;
    emit connectingChanged();
    if (session != m_session) return;
    emit connectedChanged();
    if (session != m_session) return;
    m_pollTimer->start();
    onPollTimer();
    emit statusUpdate("OmniRig connesso: " + m_rigName + " — " + omniRigStatusName(OMNI_ST_ONLINE));
}

void DecodiumOmniRigManager::disconnectRig()
{
    ++m_session;
    const bool wasConnecting = m_connecting;
    m_connecting = false;
    m_pollPending = false;
    if (m_reader) {
        auto* worker = m_reader->thread();
        worker->requestInterruption();
        worker->quit();
        m_reader = nullptr;
    }
    m_pollTimer->stop();
    m_notRespondingPolls = 0;  // 1.0.303: la tolleranza NOTRESPONDING riparte pulita al prossimo connect

    if (m_pttActive)
        setRigPtt(false);

    if (m_mockEnabled) {
        m_readableParams = 0;
        m_writableParams = 0;
        if (m_connected) {
            m_connected = false;
            emit connectedChanged();
            emit statusUpdate(QStringLiteral("OmniRig mock disconnesso."));
        }
        if (wasConnecting) emit connectingChanged();
        return;
    }

    delete m_portBits; m_portBits = nullptr;
    delete m_rig;    m_rig    = nullptr;
    delete m_omniRig; m_omniRig = nullptr;
    m_readableParams = 0;
    m_writableParams = 0;

    if (m_connected) {
        m_connected = false;
        emit connectedChanged();
        emit statusUpdate("OmniRig disconnesso.");
    }
    if (wasConnecting) emit connectingChanged();
}

void DecodiumOmniRigManager::onPollTimer()
{
    if (!m_connected || !m_reader || m_pollPending) return;
    m_pollPending = true;
    // One outstanding poll at most, even if the server is stalled. A QSY
    // or mode change made during the read takes precedence over that sample.
    QMetaObject::invokeMethod(m_reader, [reader = m_reader, oldFreq = m_frequency, oldMode = m_mode] {
        auto* rig = reader->rig;
        double freq = rig->property("FreqA").toDouble();
        if (reader->thread()->isInterruptionRequested()) return;
        if (freq <= 0) freq = rig->property("Freq").toDouble();
        const double txFreq = rig->property("FreqB").toDouble();
        const int modeParam = rig->property("Mode").toInt();
        const int status = rig->property("Status").toInt();
        reader->post([=, id = reader->session](auto* m) {
            m->m_pollPending = false;
            if (freq > 0 && m->m_frequency == oldFreq && oldFreq != freq) {
                m->m_frequency = freq;
                emit m->frequencyChanged();
                if (id != m->m_session) return;
            }
            if (txFreq > 0 && m->m_txFrequency != txFreq) {
                m->m_txFrequency = txFreq;
                emit m->txFrequencyChanged();
                if (id != m->m_session) return;
            }
            const auto mode = m->modeFromParam(modeParam);
            if (m->m_mode == oldMode && oldMode != mode) {
                m->m_mode = mode;
                emit m->modeChanged();
                if (id != m->m_session) return;
            }
            // Tolerate five consecutive NOTRESPONDING polls as before.
            if (status != OMNI_ST_NOTRESPONDING) {
                m->m_notRespondingPolls = 0;
            } else if (++m->m_notRespondingPolls >= 5) {
                emit m->errorOccurred("OmniRig: rig non risponde, disconnesso.");
                if (id == m->m_session) m->disconnectRig();
            }
        });
    }, Qt::QueuedConnection);
}

void DecodiumOmniRigManager::setRigFrequency(double hz)
{
    if (m_mockEnabled) {
        if (!m_connected) {
            emit errorOccurred(QStringLiteral("OmniRig mock: rig non connesso"));
            return;
        }
        if (m_frequency != hz) {
            m_frequency = hz;
            emit frequencyChanged();
        }
        if (m_txFrequency != hz) {
            m_txFrequency = hz;
            emit txFrequencyChanged();
        }
        emit statusUpdate("OmniRig mock: freq -> " + QString::number(hz / 1e6, 'f', 6) + " MHz");
        return;
    }

    if (!m_rig || m_rig->isNull()) {
        emit errorOccurred("OmniRig: impossibile impostare frequenza — rig non connesso");
        return;
    }
    const int freq = static_cast<int>(qRound64(hz));
    if (m_writableParams & OMNI_PM_FREQ)
        m_rig->dynamicCall("SetFreq(int)", freq);
    else if (m_writableParams & OMNI_PM_FREQA)
        m_rig->dynamicCall("SetFreqA(int)", freq);
    else if (m_writableParams & OMNI_PM_FREQB)
        m_rig->dynamicCall("SetFreqB(int)", freq);
    else
        m_rig->setProperty("FreqA", hz);

    if (m_frequency != hz) {
        m_frequency = hz;
        emit frequencyChanged();
    }
    emit statusUpdate("OmniRig: freq → " + QString::number(hz / 1e6, 'f', 6) + " MHz");
}

void DecodiumOmniRigManager::setRigPtt(bool on)
{
    if (m_mockEnabled) {
        if (!m_connected) {
            emit errorOccurred(QStringLiteral("OmniRig mock: rig non connesso"));
            return;
        }
        emit statusUpdate(on ? QStringLiteral("OmniRig mock: PTT ON")
                             : QStringLiteral("OmniRig mock: PTT OFF"));
        if (m_pttActive != on) {
            m_pttActive = on;
            emit pttActiveChanged();
        }
        return;
    }

    if (!m_rig || m_rig->isNull()) {
        emit errorOccurred("OmniRig: impossibile PTT — rig non connesso");
        return;
    }
    const QString ptt = normalizePttMethod(m_pttMethod);
    if (ptt == "VOX") {
        if (m_pttActive) {
            m_pttActive = false;
            emit pttActiveChanged();
        }
        return;
    }

    if (ptt == "DTR" || ptt == "RTS") {
        if (!m_portBits || m_portBits->isNull()) {
            emit errorOccurred("OmniRig: PortBits non disponibile per PTT " + ptt);
            return;
        }
        if (ptt == "DTR")
            m_portBits->dynamicCall("SetDtr(bool)", on);
        else
            m_portBits->dynamicCall("SetRts(bool)", on);
    } else {
        m_rig->dynamicCall("SetTx(int)", on ? OMNI_PM_TX : OMNI_PM_RX);
    }

    emit statusUpdate(on ? "OmniRig: PTT ON" : "OmniRig: PTT OFF");
    if (m_pttActive != on) {
        m_pttActive = on;
        emit pttActiveChanged();
    }
}

void DecodiumOmniRigManager::setRigMode(const QString& mode)
{
    if (m_mockEnabled) {
        if (!m_connected) {
            emit errorOccurred(QStringLiteral("OmniRig mock: rig non connesso"));
            return;
        }
        const QString normalized = mode.trimmed().toUpper();
        if (!normalized.isEmpty() && m_mode != normalized) {
            m_mode = normalized;
            emit modeChanged();
        }
        emit statusUpdate(QStringLiteral("OmniRig mock: mode -> %1").arg(m_mode));
        return;
    }

    if (!m_rig || m_rig->isNull()) {
        emit errorOccurred("OmniRig: impossibile impostare modo — rig non connesso");
        return;
    }

    const int param = modeToParam(mode);
    if (!param)
        return;
    if (m_writableParams && !(m_writableParams & param)) {
        emit errorOccurred("OmniRig: modo non supportato dal file rig (" + mode + ")");
        return;
    }

    m_rig->dynamicCall("SetMode(int)", param);
    const QString modeStr = modeFromParam(param);
    if (m_mode != modeStr) {
        m_mode = modeStr;
        emit modeChanged();
    }
}

void DecodiumOmniRigManager::applyPollInterval()
{
    if (m_pollTimer)
        m_pollTimer->setInterval(m_pollInterval * 1000);
}

void DecodiumOmniRigManager::saveSettings()
{
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "Decodium", "Decodium3");
    decodium::beginActiveSettingsProfile(s);
    m_pttMethod = normalizePttMethod(m_pttMethod);
    m_pollInterval = boundedPollInterval(m_pollInterval);
    s.beginGroup("CAT_OmniRig");
    s.setValue("rigName",        m_rigName);
    s.setValue("pttMethod",      m_pttMethod);
    s.setValue("pollInterval",   m_pollInterval);
    s.setValue("catAutoConnect", m_catAutoConnect);
    s.setValue("audioAutoStart", m_audioAutoStart);
    s.setValue("splitMode",      m_splitMode);
    s.endGroup();
}

void DecodiumOmniRigManager::setSplitMode(const QString& v)
{
    QString normalized = v.trimmed().toLower();
    if (normalized == QStringLiteral("fake") || normalized == QStringLiteral("fake it"))
        normalized = QStringLiteral("emulate");
    if (normalized != QStringLiteral("rig") && normalized != QStringLiteral("emulate"))
        normalized = QStringLiteral("none");
    if (m_splitMode == normalized)
        return;
    m_splitMode = normalized;
    emit splitModeChanged();
}

void DecodiumOmniRigManager::loadSettings()
{
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "Decodium", "Decodium3");
    decodium::beginActiveSettingsProfile(s);
    s.beginGroup("CAT_OmniRig");
    const bool hasRigName = s.contains("rigName");
    const bool hasPttMethod = s.contains("pttMethod");
    const bool hasPollInterval = s.contains("pollInterval");
    m_rigName        = s.value("rigName",        "OmniRig Rig 1").toString();
    m_pttMethod      = normalizePttMethod(s.value("pttMethod", "CAT").toString());
    m_pollInterval   = boundedPollInterval(s.value("pollInterval", 2).toInt());
    m_catAutoConnect = s.value("catAutoConnect",  false).toBool();
    m_audioAutoStart = s.value("audioAutoStart",  false).toBool();
    {
        QString sm = s.value("splitMode", "none").toString().trimmed().toLower();
        if (sm == QStringLiteral("fake") || sm == QStringLiteral("fake it"))
            sm = QStringLiteral("emulate");
        if (sm != QStringLiteral("rig") && sm != QStringLiteral("emulate"))
            sm = QStringLiteral("none");
        m_splitMode = sm;
    }
    s.endGroup();

    if (!hasRigName) {
        const QString legacyRig = s.value("Rig").toString();
        if (isOmniRigRigName(legacyRig))
            m_rigName = legacyRig;
    }
    if (!hasPttMethod && s.contains("PTTMethod"))
        m_pttMethod = pttMethodFromSettings(s.value("PTTMethod"), m_pttMethod);
    if (!hasPollInterval && s.contains("Polling"))
        m_pollInterval = boundedPollInterval(s.value("Polling", m_pollInterval).toInt());

    m_mockEnabled = omniRigMockRequested();
    applyPollInterval();
}
#else
QString DecodiumOmniRigManager::modeFromParam(int) const
{
    return "USB";
}

int DecodiumOmniRigManager::modeToParam(const QString&) const
{
    return 0;
}

DecodiumOmniRigManager::DecodiumOmniRigManager(QObject* parent)
    : QObject(parent)
{
    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(m_pollInterval * 1000);
    loadSettings();
}

DecodiumOmniRigManager::~DecodiumOmniRigManager()
{
    disconnectRig();
}

void DecodiumOmniRigManager::connectRig()
{
    m_mockEnabled = omniRigMockRequested();
    if (m_mockEnabled) {
        m_frequency = omniRigMockFrequency();
        m_txFrequency = m_frequency;
        m_mode = omniRigMockMode();
        m_connected = true;
        emit connectedChanged();
        emit frequencyChanged();
        emit txFrequencyChanged();
        emit modeChanged();
        emit statusUpdate(QStringLiteral("OmniRig mock connesso: %1 Hz, %2")
                          .arg(QString::number(m_frequency, 'f', 0), m_mode));
        if (m_pollTimer) {
            m_pollTimer->start();
        }
        return;
    }

    emit errorOccurred("OmniRig support is not available in this build.");
}

void DecodiumOmniRigManager::disconnectRig()
{
    if (m_pollTimer) m_pollTimer->stop();
    if (m_connected) {
        m_connected = false;
        emit connectedChanged();
    }
}

void DecodiumOmniRigManager::onPollTimer() {}

void DecodiumOmniRigManager::setRigFrequency(double hz)
{
    if (!m_mockEnabled || !m_connected) return;
    if (m_frequency != hz) {
        m_frequency = hz;
        emit frequencyChanged();
    }
    if (m_txFrequency != hz) {
        m_txFrequency = hz;
        emit txFrequencyChanged();
    }
    emit statusUpdate("OmniRig mock: freq -> " + QString::number(hz / 1e6, 'f', 6) + " MHz");
}

void DecodiumOmniRigManager::setRigMode(const QString& mode)
{
    if (!m_mockEnabled || !m_connected) return;
    const QString normalized = mode.trimmed().toUpper();
    if (!normalized.isEmpty() && m_mode != normalized) {
        m_mode = normalized;
        emit modeChanged();
    }
    emit statusUpdate(QStringLiteral("OmniRig mock: mode -> %1").arg(m_mode));
}

void DecodiumOmniRigManager::setRigPtt(bool on)
{
    if (!m_mockEnabled || !m_connected) return;
    if (normalizePttMethod(m_pttMethod) == QStringLiteral("VOX")) {
        if (m_pttActive) {
            m_pttActive = false;
            emit pttActiveChanged();
        }
        return;
    }
    if (m_pttActive != on) {
        m_pttActive = on;
        emit pttActiveChanged();
    }
}

void DecodiumOmniRigManager::applyPollInterval()
{
    if (m_pollTimer)
        m_pollTimer->setInterval(m_pollInterval * 1000);
}

void DecodiumOmniRigManager::saveSettings()
{
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "Decodium", "Decodium3");
    decodium::beginActiveSettingsProfile(s);
    m_pttMethod = normalizePttMethod(m_pttMethod);
    m_pollInterval = boundedPollInterval(m_pollInterval);
    s.beginGroup("CAT_OmniRig");
    s.setValue("rigName",        m_rigName);
    s.setValue("pttMethod",      m_pttMethod);
    s.setValue("pollInterval",   m_pollInterval);
    s.setValue("catAutoConnect", m_catAutoConnect);
    s.setValue("audioAutoStart", m_audioAutoStart);
    s.setValue("splitMode",      m_splitMode);
    s.endGroup();
}

void DecodiumOmniRigManager::setSplitMode(const QString& v)
{
    QString normalized = v.trimmed().toLower();
    if (normalized == QStringLiteral("fake") || normalized == QStringLiteral("fake it"))
        normalized = QStringLiteral("emulate");
    if (normalized != QStringLiteral("rig") && normalized != QStringLiteral("emulate"))
        normalized = QStringLiteral("none");
    if (m_splitMode == normalized)
        return;
    m_splitMode = normalized;
    emit splitModeChanged();
}

void DecodiumOmniRigManager::loadSettings()
{
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "Decodium", "Decodium3");
    decodium::beginActiveSettingsProfile(s);
    s.beginGroup("CAT_OmniRig");
    const bool hasRigName = s.contains("rigName");
    const bool hasPttMethod = s.contains("pttMethod");
    const bool hasPollInterval = s.contains("pollInterval");
    m_rigName        = s.value("rigName",        "OmniRig Rig 1").toString();
    m_pttMethod      = normalizePttMethod(s.value("pttMethod", "CAT").toString());
    m_pollInterval   = boundedPollInterval(s.value("pollInterval", 2).toInt());
    m_catAutoConnect = s.value("catAutoConnect",  false).toBool();
    m_audioAutoStart = s.value("audioAutoStart",  false).toBool();
    {
        QString sm = s.value("splitMode", "none").toString().trimmed().toLower();
        if (sm == QStringLiteral("fake") || sm == QStringLiteral("fake it"))
            sm = QStringLiteral("emulate");
        if (sm != QStringLiteral("rig") && sm != QStringLiteral("emulate"))
            sm = QStringLiteral("none");
        m_splitMode = sm;
    }
    s.endGroup();

    if (!hasRigName) {
        const QString legacyRig = s.value("Rig").toString();
        if (isOmniRigRigName(legacyRig))
            m_rigName = legacyRig;
    }
    if (!hasPttMethod && s.contains("PTTMethod"))
        m_pttMethod = pttMethodFromSettings(s.value("PTTMethod"), m_pttMethod);
    if (!hasPollInterval && s.contains("Polling"))
        m_pollInterval = boundedPollInterval(s.value("Polling", m_pollInterval).toInt());

    m_mockEnabled = omniRigMockRequested();
    applyPollInterval();
}
#endif
