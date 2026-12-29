// DecodiumTransceiverManager.cpp
// Wrapper QML-friendly attorno a TransceiverFactory (Hamlib, OmniRig, HRD, DXLab, TCI).

#include "DecodiumTransceiverManager.h"

#include "DecodiumLogging.hpp"
#include "DecodiumProfileSettings.h"
#include "DecodiumRigDetector.h"
#include "CatSerialOpenSafety.h"
#include "CatBaudProbe.h"
#include "CatPttWatchdog.hpp"
#include "Transceiver/TransceiverFactory.hpp"
#include "Transceiver/Transceiver.hpp"
#include "Transceiver/TransceiverBase.hpp"

#include <QByteArray>
#include <QDir>
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QScopeGuard>
#include <QThread>
#include <QSerialPortInfo>
#include <QSettings>
#include <QMetaObject>
#include <QMetaType>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <QDebug>
#include <QRegularExpression>
#include <QTimer>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <stdexcept>
#include <hamlib/rig.h>

namespace
{
constexpr int kHrdStartupWatchdogMs = 75000;

// Estrae il nome di una porta COM (es. "COM5") dal blob di errore hamlib
// che può contenere path tipo "\\.\COM5" o "/dev/ttyUSB0".
QString extractPortNameFromReason(QString const& reason)
{
    static QRegularExpression const rxWin(QStringLiteral(R"((COM\d+))"),
                                          QRegularExpression::CaseInsensitiveOption);
    auto m = rxWin.match(reason);
    if (m.hasMatch())
        return m.captured(1).toUpper();
    static QRegularExpression const rxUnix(QStringLiteral(R"((/dev/[^\s:;,)]+))"));
    m = rxUnix.match(reason);
    if (m.hasMatch())
        return m.captured(1);
    return QString();
}

// Hamlib 4.x pollute rigerror() con l'ultimo messaggio rig_debug() invece
// dello strerror del codice di errore. Quando un'operazione fallisce, il
// motivo mostrato all'utente può essere una stringa di debug interna tipo
// "read_string_generic called, rxmax=129 direct=1, expected_len=1" — che
// non è un errore vero ma solo trace di I/O seriale. Questa funzione la
// rileva e la sostituisce con un testo piu' comprensibile.
QString sanitizeHamlibFailure(QString const& reason)
{
    QString const lower = reason.toLower();
    bool const hrdProtocolSilent =
        reason.contains(QStringLiteral("protocol silent"), Qt::CaseInsensitive);
    bool const hrdProtocolTimeout =
        (hrdProtocolSilent
         || reason.contains(QStringLiteral("get id"), Qt::CaseInsensitive)
         || reason.contains(QStringLiteral("get context"), Qt::CaseInsensitive))
        && (reason.contains(QStringLiteral("retries exhausted"), Qt::CaseInsensitive)
            || reason.contains(QStringLiteral("ritenta esaurito"), Qt::CaseInsensitive)
            || reason.contains(QStringLiteral("failed to reply"), Qt::CaseInsensitive)
            || reason.contains(QStringLiteral("non risponde"), Qt::CaseInsensitive)
            || reason.contains(QStringLiteral("timed out"), Qt::CaseInsensitive)
            || hrdProtocolSilent);
    if (hrdProtocolTimeout) {
        return QObject::tr(
            "Ham Radio Deluxe accetta la connessione TCP, ma non risponde al protocollo HRD. "
            "Verifica che HRD Rig Control sia avviato, che la radio sia gia' connessa in HRD "
            "e che il server TCP/Remote sia abilitato sulla porta 7809.");
    }

    // Prima cerchiamo pattern di porta seriale occupata (il dump hamlib
    // tipicamente contiene tutto il trace di debug seguito dall'errore
    // reale "serial port \\.\COMx is already open" / "Access denied").
    static QStringList const busyMarkers = {
        QStringLiteral("is already open"),
        QStringLiteral("Access denied"),
        QStringLiteral("Permission denied"),
        QStringLiteral("returning2(-22)"),
        QStringLiteral("EACCES"),
        QStringLiteral("EBUSY"),
    };
    for (auto const& marker : busyMarkers) {
        if (reason.contains(marker, Qt::CaseInsensitive)) {
            QString port = extractPortNameFromReason(reason);
            if (port.isEmpty()) {
                return QObject::tr(
                    "Porta seriale occupata da un altro software "
                    "(probabilmente OmniRig, WSJT-X, FLDigi o un terminale seriale). "
                    "Chiudi il programma che sta usando la porta e riprova.");
            }
            return QObject::tr(
                "Porta %1 occupata da un altro software "
                "(probabilmente OmniRig, WSJT-X, FLDigi o un terminale seriale). "
                "Chiudi il programma che sta usando la porta e riprova.").arg(port);
        }
    }

    static QStringList const missingPortMarkers = {
        QStringLiteral("does not exist"),
        QStringLiteral("No such file"),
        QStringLiteral("The system cannot find"),
        QStringLiteral("cannot find the file"),
        QStringLiteral("ENODEV"),
        QStringLiteral("ENOENT"),
    };
    for (auto const& marker : missingPortMarkers) {
        if (reason.contains(marker, Qt::CaseInsensitive)) {
            QString port = extractPortNameFromReason(reason);
            if (port.isEmpty()) {
                return QObject::tr("CAT serial port unavailable. Wait for Windows to enumerate the radio and try again.");
            }
            return QObject::tr("Port %1 unavailable. Wait for Windows to enumerate the radio and try again.").arg(port);
        }
    }

    if (lower.contains("cannot change rts") || lower.contains("cannot change dtr")
        || lower.contains("cannot set rts") || lower.contains("cannot set dtr")
        || lower.contains("inappropriate ioctl for device") || lower.contains("enotty")) {
        return QObject::tr("The serial adapter refused DTR/RTS control. Check the handshake and PTT wiring. "
                           "Use the driver defaults if the interface has no modem lines.");
    }

    bool const hamlibTimeout =
        lower.contains(QStringLiteral("timed out"))
        || lower.contains(QStringLiteral("timeout"))
        || lower.contains(QStringLiteral("returning(-5)"));
    bool const yaesuNewCatTrace =
        lower.contains(QStringLiteral("newcat_"))
        || lower.contains(QStringLiteral("cmd_str = fa"))
        || lower.contains(QStringLiteral("cmd_str=fa"))
        || lower.contains(QStringLiteral("newcat_get_freq"));
    if (hamlibTimeout && yaesuNewCatTrace) {
        return QObject::tr(
            "Hamlib Yaesu/NewCAT: il rig non risponde alla query CAT. "
            "Verifica porta COM, baud rate CAT della radio, handshake RTS/DTR, "
            "CAT TOT e che nessun altro software stia usando la porta.");
    }

    if (hamlibTimeout) {
        return QObject::tr(
            "Comunicazione CAT in timeout. Verifica cavo USB, porta COM, baud rate, "
            "handshake RTS/DTR e che il rig sia acceso e non usato da altri software.");
    }

    static QStringList const debugMarkers = {
        QStringLiteral("read_string_generic"),
        QStringLiteral("write_block"),
        QStringLiteral("tn_"),
        QStringLiteral("rig_flush"),
        QStringLiteral("serial_flush"),
        QStringLiteral("ser_set_"),
        QStringLiteral("ser_get_"),
    };
    for (auto const& marker : debugMarkers) {
        if (reason.contains(marker, Qt::CaseInsensitive)) {
            return QObject::tr("Comunicazione CAT interrotta con il rig. "
                               "Verifica cavo USB, porta COM, baud rate e che "
                               "il rig sia acceso. Dettagli tecnici nel diagnostic log.");
        }
    }
    return reason;
}

// voice_controls() returns the text supplied by rigerror(). With some
// Hamlib 4.x builds that text can include the complete rig_debug() trace,
// including frame.c/read_string_generic lines. Keep that trace in the
// diagnostic log, but never render it as a multi-page error in QML.
QVariantMap sanitizeVoiceControlResult(QVariantMap result, QString const& key)
{
    QString const raw = result.value(QStringLiteral("error")).toString().trimmed();
    if (raw.isEmpty())
        return result;

    bool const containsHamlibTrace = raw.contains(QLatin1Char('\n'))
        || raw.contains(QStringLiteral("frame.c("), Qt::CaseInsensitive)
        || raw.contains(QStringLiteral("read_string_generic"), Qt::CaseInsensitive)
        || raw.contains(QStringLiteral("icom_transaction"), Qt::CaseInsensitive);
    if (containsHamlibTrace) {
        result.insert(QStringLiteral("errorDetail"), raw);
        qWarning().noquote()
            << "[CATDBG] Voice control rejected"
            << "key=" << key
            << "detail=" << raw;
    }

    QString shown = raw;
    if (raw.contains(QStringLiteral("Command rejected by the rig"), Qt::CaseInsensitive)
        || raw.contains(QStringLiteral("returning(-9)"), Qt::CaseInsensitive)) {
        shown = QObject::tr("The radio rejected the %1 CAT command; the CAT connection is still active.")
            .arg(key);
    } else if (containsHamlibTrace) {
        // This is an operation-level result returned while the manager is
        // still connected. The generic CAT failure sanitizer deliberately
        // maps read_string_generic traces to a transport error, which would
        // falsely tell the operator that CAT had been disconnected here.
        shown = QObject::tr("The radio did not accept the %1 CAT command; the CAT connection is still active.")
            .arg(key);
    }
    result.insert(QStringLiteral("error"), shown);
    return result;
}

QString normalizeDevicePath(QString value)
{
    value = value.trimmed();
    if (value.isEmpty())
        return value;
    if (0 == value.compare(QStringLiteral("CAT"), Qt::CaseInsensitive))
        return QStringLiteral("CAT");
    if (0 == value.compare(QStringLiteral("None"), Qt::CaseInsensitive))
        return QStringLiteral("None");

#if defined(Q_OS_WIN)
    return value;
#else
    if (value.startsWith('/'))
        return value;
    if (value.contains(':'))
        return value;
    return QStringLiteral("/dev/") + value;
#endif
}

bool truthyEnvironmentFlag(char const* name)
{
    QString const value = qEnvironmentVariable(name).trimmed().toLower();
    return value == QStringLiteral("1")
        || value == QStringLiteral("true")
        || value == QStringLiteral("yes")
        || value == QStringLiteral("on");
}

bool catSuppressedByEnvironment()
{
    return truthyEnvironmentFlag("DECODIUM_DISABLE_CAT")
        || truthyEnvironmentFlag("DECODIUM_RX_RECORD_DISABLE_CAT");
}

QString catSuppressionReason()
{
    if (truthyEnvironmentFlag("DECODIUM_RX_RECORD_DISABLE_CAT")) {
        return QObject::tr("CAT disabled for receive/recording tests: the serial port stays available for JTDX.");
    }
    return QObject::tr("CAT disabilitato da variabile d'ambiente DECODIUM_DISABLE_CAT.");
}

QString comparablePortName(QString value)
{
    value = normalizeDevicePath(value);
    if (value.isEmpty() || value == "CAT" || value == "None")
        return value;
    if (value.startsWith(QStringLiteral("\\\\.\\")))
        value.remove(0, 4);
#if defined(Q_OS_LINUX)
    if (value.startsWith(QLatin1Char('/'))) {
        QFileInfo const info(value);
        QString const canonical = info.canonicalFilePath();
        if (!canonical.isEmpty())
            value = canonical;
    }
#endif
    if (value.startsWith(QStringLiteral("/dev/")))
        value.remove(0, 5);
    return value.toLower();
}

bool pttPortSharesCatPort(QString const& serialPort, QString const& pttPort)
{
    QString const trimmedPttPort = pttPort.trimmed();
    if (trimmedPttPort.isEmpty()
        || 0 == trimmedPttPort.compare(QStringLiteral("CAT"), Qt::CaseInsensitive)) {
        return true;
    }

    return comparablePortName(trimmedPttPort) == comparablePortName(serialPort);
}

bool sameCatFrequency(double lhs, double rhs, double toleranceHz = 1.0)
{
    return std::abs(lhs - rhs) <= toleranceHz;
}

QString defaultNetworkEndpointForRig(QString const& rigName)
{
    if (0 == rigName.compare(QStringLiteral("Ham Radio Deluxe"), Qt::CaseInsensitive))
        return QStringLiteral("127.0.0.1:7809");
    if (0 == rigName.compare(QStringLiteral("DX Lab Suite Commander"), Qt::CaseInsensitive))
        return QStringLiteral("127.0.0.1:52002");
    return QString();
}

bool isHamRadioDeluxeRig(QString const& rigName)
{
    return 0 == rigName.compare(QStringLiteral("Ham Radio Deluxe"), Qt::CaseInsensitive);
}

QString activeCatTransport(QString const& rigName, QString const& portType,
                           QString const& serialPort, QString const& networkPort,
                           QString const& tciPort)
{
    QString const lowerPortType = portType.trimmed().toLower();
    if (isHamRadioDeluxeRig(rigName)
        || 0 == rigName.compare(QStringLiteral("DX Lab Suite Commander"), Qt::CaseInsensitive)) {
        return QStringLiteral("network(%1)").arg(networkPort);
    }
    if (lowerPortType == QStringLiteral("serial")) {
        return QStringLiteral("serial(%1)").arg(serialPort);
    }
    if (lowerPortType == QStringLiteral("usb")) {
        return QStringLiteral("usb(%1)").arg(serialPort);
    }
    if (lowerPortType == QStringLiteral("tci")) {
        return QStringLiteral("tci(%1)").arg(tciPort);
    }
    if (lowerPortType == QStringLiteral("network")) {
        return QStringLiteral("network(%1)").arg(networkPort);
    }
    return lowerPortType.isEmpty() ? QStringLiteral("none") : lowerPortType;
}

double sanitizedCatTxFrequencyHz(double requestedHz, double rxHz,
                                 QString const& splitMode, QString const& context)
{
    if (requestedHz <= 0.0 || rxHz <= 0.0) {
        return requestedHz;
    }

    // In emulate/fake-it split the TX dial should only move by a few kHz.
    // A stale UI value can briefly look like a VHF dial and make the rig
    // jump bands; recover to the expected Decodium offset instead.
    if (std::abs(requestedHz - rxHz) <= 1000000.0) {
        return requestedHz;
    }

    double const fallbackHz = rxHz + 4000.0;
    qWarning().noquote()
        << "[CATDBG] TX frequency sanitized"
        << "context=" << context
        << "splitMode=" << splitMode
        << "rxHz=" << QString::number(rxHz, 'f', 0)
        << "requestedTxHz=" << QString::number(requestedHz, 'f', 0)
        << "fallbackTxHz=" << QString::number(fallbackHz, 'f', 0);
    return fallbackHz;
}

bool parseNetworkPortText(QString const& text, quint16* out = nullptr)
{
    bool ok = false;
    uint const value = text.trimmed().toUInt(&ok);
    if (!ok || value == 0 || value > 65535) {
        return false;
    }
    if (out) {
        *out = static_cast<quint16>(value);
    }
    return true;
}

QString endpointHostPart(QString const& endpoint)
{
    QString const value = endpoint.trimmed();
    int const colon = value.lastIndexOf(QLatin1Char(':'));
    if (colon <= 0) {
        return QString();
    }
    return value.left(colon).trimmed();
}

quint16 endpointPortPart(QString const& endpoint)
{
    QString const value = endpoint.trimmed();
    int const colon = value.lastIndexOf(QLatin1Char(':'));
    if (colon < 0) {
        return 0;
    }
    quint16 port = 0;
    return parseNetworkPortText(value.mid(colon + 1), &port) ? port : 0;
}

QString normalizeNetworkHost(QString host)
{
    host = host.trimmed();
    QString const compact = host;
    if (compact == QStringLiteral("127.0.01")
        || compact == QStringLiteral("127.0.1")
        || compact == QStringLiteral("0.0.0.0")) {
        return QStringLiteral("127.0.0.1");
    }
    static QRegularExpression const embeddedIpv4(
        QStringLiteral("(\\d{1,3}(?:\\.\\d{1,3}){3})"));
    QRegularExpressionMatch const ipv4Match = embeddedIpv4.match(compact);
    if (ipv4Match.hasMatch() && ipv4Match.captured(1) != compact) {
        return normalizeNetworkHost(ipv4Match.captured(1));
    }
    return host;
}

QString normalizeNetworkEndpoint(QString endpoint, QString const& rigName,
                                 bool* changed = nullptr)
{
    QString const original = endpoint.trimmed();
    QString value = original;
    if (changed) {
        *changed = false;
    }

    if (value.startsWith(QStringLiteral("tcp://"), Qt::CaseInsensitive)) {
        value.remove(0, 6);
    }

    QString const defaultEndpoint = defaultNetworkEndpointForRig(rigName);
    QString defaultHost = endpointHostPart(defaultEndpoint);
    quint16 const defaultPort = endpointPortPart(defaultEndpoint);
    auto finish = [&](QString normalized) {
        normalized = normalized.trimmed();
        if (changed) {
            *changed = normalized != original;
        }
        return normalized;
    };
    auto join = [](QString host, quint16 port) {
        host = normalizeNetworkHost(host);
        return host.isEmpty()
            ? QStringLiteral(":%1").arg(port)
            : QStringLiteral("%1:%2").arg(host).arg(port);
    };

    if (value.isEmpty()) {
        return finish(defaultEndpoint);
    }

    // Keep bracketed IPv6 untouched; NetworkServerLookup already understands it.
    if (value.startsWith(QLatin1Char('['))) {
        return finish(value);
    }

    quint16 portOnly = 0;
    if (parseNetworkPortText(value, &portOnly) && !defaultHost.isEmpty()) {
        return finish(join(defaultHost, portOnly));
    }

    QStringList parts = value.split(QLatin1Char(':'), Qt::KeepEmptyParts);
    if (parts.size() == 1 && defaultPort > 0) {
        QString const host = normalizeNetworkHost(value);
        if (!host.isEmpty() && !parseNetworkPortText(host)) {
            return finish(join(host, defaultPort));
        }
    }

    if (parts.size() == 2) {
        QString const host = parts.at(0).trimmed();
        QString const rhs = parts.at(1).trimmed();
        quint16 port = 0;
        if (parseNetworkPortText(rhs, &port)) {
            return finish(join(host, port));
        }
        // Common broken state from pasted/merged fields: "localhost:127.0.0.1".
        if (defaultPort > 0 && !rhs.isEmpty()) {
            return finish(join(rhs, defaultPort));
        }
        return finish(value);
    }

    if (parts.size() >= 3) {
        QString const last = parts.last().trimmed();
        quint16 port = 0;
        if (parseNetworkPortText(last, &port)) {
            QString host = parts.at(parts.size() - 2).trimmed();
            if (host.isEmpty()) {
                host = defaultHost;
            }
            return finish(join(host, port));
        }
        // Common broken state while editing: "localhost:127.0.0.1".
        if (defaultPort > 0 && !last.isEmpty()) {
            return finish(join(last, defaultPort));
        }
    }

    return finish(value);
}

bool isLegacyNetworkEndpoint(QString const& endpoint)
{
    QString const value = endpoint.trimmed().toLower();
    return value.isEmpty()
        || value == QStringLiteral("localhost:4532")
        || value == QStringLiteral("127.0.0.1:4532")
        || value == QStringLiteral("[::1]:4532");
}

QString normalizedRigIdentity(QString value)
{
    value = value.toUpper();
    value.remove(QRegularExpression(QStringLiteral("[\\s_-]+")));
    return value;
}

int parseCivAddressText(QByteArray const& raw)
{
    QString text = QString::fromLatin1(raw.constData()).trimmed();
    if (text.isEmpty()) {
        return 0;
    }

    bool ok = false;
    int value = text.toInt(&ok, 0);
    if (!ok && text.endsWith(QLatin1Char('H'), Qt::CaseInsensitive)) {
        text.chop(1);
        value = text.toInt(&ok, 16);
    }
    if (!ok) {
        return 0;
    }
    return qBound(0, value, 0xff);
}

int queryHamlibDefaultCivAddress(unsigned modelNumber)
{
    // Non-Hamlib pseudo models live above this range in TransceiverFactory.cpp.
    if (modelNumber == 0 || modelNumber >= 90000) {
        return 0;
    }

    RIG* rig = rig_init(static_cast<rig_model_t>(modelNumber));
    if (!rig) {
        return 0;
    }

    int result = 0;
    token_t const token = rig_token_lookup(rig, "civaddr");
    if (token != RIG_CONF_END) {
        QByteArray value(128, '\0');
#if HAVE_HAMLIB_GET_CONF2
        int const rc = rig_get_conf2(rig, token, value.data(), value.size());
#else
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
        int const rc = rig_get_conf(rig, token, value.data());
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif
#endif
        if (rc == RIG_OK) {
            result = parseCivAddressText(value);
        }
    }

    rig_cleanup(rig);
    return result;
}

int fallbackIcomCivAddress(QString const& rigName)
{
    QString const normalized = normalizedRigIdentity(rigName);
    struct Entry { const char* match; int value; };
    static Entry const table[] = {
        {"IC7300MK2", 0xB6},
        {"IC7300",    0x94},
        {"IC7600",    0x7A},
        {"IC7610",    0x98},
        {"IC9700",    0xA2},
        {"IC705",     0xA4},
    };

    for (auto const& entry : table) {
        if (normalized.contains(QLatin1String(entry.match))) {
            return entry.value;
        }
    }
    return 0;
}

int defaultCivAddressForRig(QString const& rigName, TransceiverFactory const& factory)
{
    auto const it = factory.supported_transceivers().constFind(rigName);
    if (it != factory.supported_transceivers().cend()) {
        int const hamlibDefault = queryHamlibDefaultCivAddress(it.value().model_number_);
        if (hamlibDefault > 0) {
            return hamlibDefault;
        }
    }
    return fallbackIcomCivAddress(rigName);
}

bool isTransientCatIoFailure(QString const& reason)
{
    QString const lower = reason.toLower();
    static QStringList const markers = {
        QStringLiteral("io error"),
        QStringLiteral("input/output error"),
        QStringLiteral("device not configured"),
        QStringLiteral("no such device"),
        QStringLiteral("device unavailable"),
        QStringLiteral("resource temporarily unavailable"),
        QStringLiteral("temporarily unavailable"),
        QStringLiteral("timed out"),
        QStringLiteral("timeout"),
        QStringLiteral("rig_get_ptt"),
        QStringLiteral("write_block"),
        QStringLiteral("read_block"),
        QStringLiteral("returning(-6)"),
        QStringLiteral("returning (-6)"),
    };
    for (QString const& marker : markers) {
        if (lower.contains(marker)) {
            return true;
        }
    }
    return false;
}

bool d3ForceDtrAvailable(QString const& portType, QString const& handshake,
                         QString const& pttMethod,
                         QString const& serialPort, QString const& pttPort)
{
    bool const serialCat = 0 == portType.compare(QStringLiteral("serial"), Qt::CaseInsensitive);
    // Hamlib's Default handshake is resolved by the backend/driver.  On
    // Windows that may become hardware flow control, where changing the
    // serial control lines while opening the port is not safe.  Require an
    // explicit handshake before exposing or applying DTR forcing.
    bool const defaultHandshake = 0 == handshake.compare(QStringLiteral("default"), Qt::CaseInsensitive);
    return serialCat && !defaultHandshake
        && !(0 == pttMethod.compare(QStringLiteral("DTR"), Qt::CaseInsensitive)
             && pttPortSharesCatPort(serialPort, pttPort));
}

bool d3ForceRtsAvailable(QString const& portType, QString const& handshake,
                         QString const& pttMethod, QString const& serialPort,
                         QString const& pttPort)
{
    bool const serialCat = 0 == portType.compare(QStringLiteral("serial"), Qt::CaseInsensitive);
    bool const defaultHandshake = 0 == handshake.compare(QStringLiteral("default"), Qt::CaseInsensitive);
    bool const hardwareHandshake = 0 == handshake.compare(QStringLiteral("hardware"), Qt::CaseInsensitive);
    // Do not combine an unspecified handshake with forced RTS.  Hamlib may
    // resolve Default to hardware flow control and then reject rig_open()
    // with "cannot set RTS with hardware handshake" (notably on Windows).
    return serialCat && !defaultHandshake && !hardwareHandshake
        && !(0 == pttMethod.compare(QStringLiteral("RTS"), Qt::CaseInsensitive)
             && pttPortSharesCatPort(serialPort, pttPort));
}

QString normalizedSerialPortName(QString value)
{
    value = value.trimmed();
    if (value.isEmpty()
        || 0 == value.compare(QStringLiteral("CAT"), Qt::CaseInsensitive)
        || 0 == value.compare(QStringLiteral("None"), Qt::CaseInsensitive)) {
        return {};
    }
    if (value.startsWith(QStringLiteral("\\\\.\\"))) {
        value.remove(0, 4);
    }
#if defined(Q_OS_WIN)
    static QRegularExpression const rx(QStringLiteral(R"(^COM(\d+)$)"),
                                       QRegularExpression::CaseInsensitiveOption);
    auto const match = rx.match(value);
    if (match.hasMatch()) {
        return QStringLiteral("COM") + match.captured(1);
    }
#endif
    return value;
}

void appendUniqueSerialPort(QStringList& ports, QString const& rawPort)
{
    QString const port = normalizedSerialPortName(rawPort);
    if (port.isEmpty())
        return;
#if defined(Q_OS_LINUX)
    // 1.0.352 fix: dedup CANONICO. /dev/ttyUSB0 e
    // /dev/serial/by-id/usb-... -> stesso device fisico = una sola voce.
    QString const key = comparablePortName(port);
    for (QString const& existing : ports) {
        if (comparablePortName(existing) == key)
            return;
    }
    ports << port;
#else
    if (!ports.contains(port, Qt::CaseInsensitive)) {
        ports << port;
    }
#endif
}

#if defined(Q_OS_LINUX)
QStringList enumerateLinuxSerialByIdPaths()
{
    QStringList paths;
    QDir const byIdDir(QStringLiteral("/dev/serial/by-id"));
    QFileInfoList const entries = byIdDir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot,
                                                        QDir::Name);
    for (QFileInfo const& entry : entries) {
        // 1.0.352 fix: solo exists() (risolve il symlink), esclude i symlink rotti.
        if (entry.exists())
            paths << entry.absoluteFilePath();
    }
    return paths;
}

bool linuxSerialByIdPathAvailable(QString const& port)
{
    QString const value = normalizeDevicePath(port);
    if (!value.startsWith(QStringLiteral("/dev/serial/by-id/")))
        return false;
    QFileInfo const info(value);
    return info.exists();
}
#endif

#if defined(Q_OS_MACOS)
QStringList enumerateMacSerialDevicePaths()
{
    // QSerialPortInfo is normally backed by IOKit, but it can lag behind the
    // /dev nodes immediately after a cold boot or a USB bus reset.  The
    // callout device is what Hamlib opens on macOS, so expose those real nodes
    // as a conservative fallback both in the UI and in the reconnect logic.
    QDir const devDir(QStringLiteral("/dev"));
    static QStringList const nameFilters = {
        QStringLiteral("cu.usbserial*"),
        QStringLiteral("cu.usbmodem*"),
        QStringLiteral("cu.SLAB_USBtoUART*"),
        QStringLiteral("cu.wchusbserial*"),
    };
    QFileInfoList const entries = devDir.entryInfoList(
        nameFilters, QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot,
        QDir::Name);

    QStringList paths;
    for (QFileInfo const& entry : entries) {
        if (entry.exists())
            paths << entry.absoluteFilePath();
    }
    return paths;
}
#endif

int serialPortNumber(QString const& port)
{
    static QRegularExpression const rx(QStringLiteral(R"(^COM(\d+)$)"),
                                       QRegularExpression::CaseInsensitiveOption);
    auto const match = rx.match(port.trimmed());
    return match.hasMatch() ? match.captured(1).toInt() : -1;
}

void sortSerialPorts(QStringList& ports)
{
    std::sort(ports.begin(), ports.end(), [](QString const& a, QString const& b) {
        int const an = serialPortNumber(a);
        int const bn = serialPortNumber(b);
        if (an >= 0 && bn >= 0) {
            return an < bn;
        }
        if (an >= 0 || bn >= 0) {
            return an >= 0;
        }
        return QString::localeAwareCompare(a, b) < 0;
    });
}

QStringList enumerateSerialPorts(QString const& savedSerialPort, QString const& savedPttPort)
{
    QStringList ports;
    for (QSerialPortInfo const& info : QSerialPortInfo::availablePorts()) {
        appendUniqueSerialPort(ports, info.portName());
        appendUniqueSerialPort(ports, info.systemLocation());
    }

#if defined(Q_OS_LINUX)
    for (QString const& path : enumerateLinuxSerialByIdPaths())
        appendUniqueSerialPort(ports, path);
#endif

#if defined(Q_OS_MACOS)
    for (QString const& path : enumerateMacSerialDevicePaths())
        appendUniqueSerialPort(ports, path);
#endif

#if defined(Q_OS_WIN)
    // Qt occasionally misses virtual/driver-created ports on Windows. The
    // canonical Windows COM mapping is also exposed in this registry key.
    QSettings serialMap(QStringLiteral("HKEY_LOCAL_MACHINE\\HARDWARE\\DEVICEMAP\\SERIALCOMM"),
                        QSettings::NativeFormat);
    for (QString const& key : serialMap.allKeys()) {
        appendUniqueSerialPort(ports, serialMap.value(key).toString());
    }
#endif

    appendUniqueSerialPort(ports, savedSerialPort);
    appendUniqueSerialPort(ports, savedPttPort);
    sortSerialPorts(ports);
    return ports;
}

bool serialPortCurrentlyAvailable(QString const& port)
{
    QString const wanted = comparablePortName(port);
    if (wanted.isEmpty()
        || wanted == QStringLiteral("cat")
        || wanted == QStringLiteral("none")) {
        return true;
    }

    for (QSerialPortInfo const& info : QSerialPortInfo::availablePorts()) {
        if (comparablePortName(info.portName()) == wanted
            || comparablePortName(info.systemLocation()) == wanted) {
            return true;
        }
    }

#if !defined(Q_OS_WIN)
    // Qt's serial-port inventory can lag behind IOKit/udev after a cold boot
    // or a USB bus resume.  Do not reject a real /dev node merely because it
    // has not made it into QSerialPortInfo yet: Hamlib is the authority that
    // opens the path and can report a genuine permission or I/O error.
    QString const devicePath = normalizeDevicePath(port);
    if (devicePath.startsWith(QStringLiteral("/dev/"))
        && QFileInfo::exists(devicePath)) {
        return true;
    }
#endif

#if defined(Q_OS_LINUX)
    if (linuxSerialByIdPathAvailable(port))
        return true;
    for (QString const& path : enumerateLinuxSerialByIdPaths()) {
        if (comparablePortName(path) == wanted)
            return true;
    }
#endif

#if defined(Q_OS_WIN)
    QSettings serialMap(QStringLiteral("HKEY_LOCAL_MACHINE\\HARDWARE\\DEVICEMAP\\SERIALCOMM"),
                        QSettings::NativeFormat);
    for (QString const& key : serialMap.allKeys()) {
        if (comparablePortName(serialMap.value(key).toString()) == wanted) {
            return true;
        }
    }
#endif

    return false;
}

// Everything in this check is passive. Never touch the live controller or
// hold a serial lease while waiting for the OS to enumerate USB devices.
struct SerialPortCheck {
    QString port;
    QString deviceKey;
    bool available;
};

SerialPortCheck checkSerialPort(QString const& port, QString const& deviceKey)
{
    SerialPortCheck result{port, deviceKey, serialPortCurrentlyAvailable(port)};
    if ((result.available && !deviceKey.isEmpty()) || (!result.available && deviceKey.isEmpty()))
        return result; // already identified, or no known radio to follow

    QStringList matches;
    for (auto const& item : DecodiumRigDetector::detect()) {
        auto const candidate = item.toMap();
        auto const path = candidate.value(QStringLiteral("catPort")).toString().trimmed();
        auto const key = candidate.value(QStringLiteral("deviceKey")).toString();
        if (result.available) {
            if (path.compare(port.trimmed(), Qt::CaseInsensitive) == 0) {
                result.deviceKey = key;
                break;
            }
        } else if (key == deviceKey && !path.isEmpty() && serialPortCurrentlyAvailable(path)) {
            matches << path;
        }
    }
    // Never guess if several interfaces belong to the same USB device.
    if (matches.size() == 1) {
        result.port = matches.first();
        result.available = true;
    }
    return result;
}

bool isSerialPortMissingFailure(QString const& reason)
{
    static QStringList const markers = {
        QStringLiteral("does not exist"),
        QStringLiteral("No such file"),
        QStringLiteral("The system cannot find"),
        QStringLiteral("cannot find the file"),
        QStringLiteral("ENODEV"),
        QStringLiteral("ENOENT"),
    };
    for (auto const& marker : markers) {
        if (reason.contains(marker, Qt::CaseInsensitive)) {
            return true;
        }
    }
    return false;
}

bool isDefaultSerialChoice(QString const& value)
{
    QString const text = value.trimmed().toLower();
    return text.isEmpty()
        || text == QStringLiteral("default")
        || text == QStringLiteral("predefinito")
        || text == QStringLiteral("auto");
}

QString normalizeDataBitsChoice(QString const& value)
{
    QString const text = value.trimmed();
    QString const lower = text.toLower();
    if (lower == QStringLiteral("7") || lower.contains(QStringLiteral("seven")))
        return QStringLiteral("7");
    if (lower == QStringLiteral("8") || lower.contains(QStringLiteral("eight")))
        return QStringLiteral("8");
    if (isDefaultSerialChoice(text))
        return QStringLiteral("Default");
    return QStringLiteral("Default");
}

QString normalizeStopBitsChoice(QString const& value)
{
    QString const text = value.trimmed();
    QString const lower = text.toLower();
    if (lower == QStringLiteral("2") || lower == QStringLiteral("2.0") || lower.contains(QStringLiteral("two")))
        return QStringLiteral("2");
    if (lower == QStringLiteral("1") || lower == QStringLiteral("1.0") || lower.contains(QStringLiteral("one")))
        return QStringLiteral("1");
    if (isDefaultSerialChoice(text))
        return QStringLiteral("Default");
    return QStringLiteral("Default");
}

QString normalizeHandshakeChoice(QString const& value)
{
    QString const text = value.trimmed();
    QString const lower = text.toLower();
    if (isDefaultSerialChoice(text))
        return QStringLiteral("Default");
    if (lower == QStringLiteral("none") || lower == QStringLiteral("no") || lower == QStringLiteral("off"))
        return QStringLiteral("none");
    if (lower == QStringLiteral("xonxoff") || lower == QStringLiteral("xon/xoff")
        || lower == QStringLiteral("xoff") || lower.contains(QStringLiteral("software")))
        return QStringLiteral("xonxoff");
    if (lower == QStringLiteral("hardware") || lower == QStringLiteral("hw"))
        return QStringLiteral("hardware");
    return QStringLiteral("Default");
}
}

// ── PIMPL privato ──────────────────────────────────────────────────────────
// Il transceiver gira su xcvThread ed entrambi vengono eliminati tramite il
// ciclo eventi Qt.  I puntatori devono quindi auto-invalidarsi: il segnale
// QThread::finished può completare i deleteLater prima che la callback nel
// thread GUI azzeri lo stato del manager (in particolare durante l'uscita
// dall'applicazione).
struct DecodiumTransceiverManagerPrivate
{
    TransceiverFactory  factory;
    decodium::cat::SerialDefaults serial;
    QPointer<decodium::cat::BaudProbe> probe;
    QFutureWatcher<SerialPortCheck>* portCheck = nullptr;
    std::unique_ptr<TransceiverFactory::ParameterPack> waitingForShare;
    bool refreshingPorts = false;
    bool repeatPortRefresh = false;
    int lastGoodRate = 0;
    int probeRate = 0;
    QVariantMap serialOverrides;
    QPointer<Transceiver> transceiver;            // owned via deleteLater
    QPointer<QThread>     xcvThread;               // owned via deleteLater / manager shutdown
    std::atomic<unsigned> seqNum    {0};
    unsigned pendingPttOnSequence {0};
    bool netRigPtt {false};
    bool awaitingNetRx {false};
    bool cwModeActive {false};
    // A worker blocked in an earlier CAT read can outlive a whole PTT
    // attempt. Invalidate queued ON states on release, never the OFF itself.
    std::shared_ptr<std::atomic<quint64>> pttGeneration
        {std::make_shared<std::atomic<quint64>>(0)};
    std::shared_ptr<CatPttWatchdogState> watchdogState {std::make_shared<CatPttWatchdogState>()};
    // Shared with queued worker closures; survives manager teardown until
    // those closures are discarded. Stop invalidates not-yet-executed sends.
    std::shared_ptr<std::atomic<quint64>> morseGeneration
        {std::make_shared<std::atomic<quint64>>(0)};
    Transceiver::TransceiverState desired;
};

// ── Costruttore / distruttore ──────────────────────────────────────────────
DecodiumTransceiverManager::DecodiumTransceiverManager(QObject* parent)
    : QObject(parent)
    , d(std::make_unique<DecodiumTransceiverManagerPrivate>())
{
    qRegisterMetaType<QVector<short>>("QVector<short>");
    connect(this, &DecodiumTransceiverManager::connectedChanged, this, [this]() {
        if (!m_connected) ++*d->morseGeneration;
    });
    // Resolve the port type even on a brand new profile selecting "None".
    m_rigName.clear();
    loadSettings();

    // Auto-save debounced: ogni cambio di parametro CAT salva entro 500ms.
    // Risolve "CAT non ricorda le impostazioni" quando l'utente chiude il
    // dialog senza premere Connetti.
    auto* saveTimer = new QTimer(this);
    saveTimer->setSingleShot(true);
    saveTimer->setInterval(500);
    connect(saveTimer, &QTimer::timeout, this, [this]() {
        qInfo().noquote() << "[CATSAVE] auto-save firing: rig=" << m_rigName
                          << "port=" << m_serialPort
                          << "baud=" << m_baudRate
                          << "autoConn=" << m_catAutoConnect;
        saveSettings();
    });
    auto scheduleSave = [saveTimer]() {
        qInfo().noquote() << "[CATSAVE] scheduleSave triggered (debounce 500ms)";
        saveTimer->start();
    };
    connect(this, &DecodiumTransceiverManager::rigNameChanged,        this, scheduleSave);
    connect(this, &DecodiumTransceiverManager::serialPortChanged,     this, scheduleSave);
    connect(this, &DecodiumTransceiverManager::baudRateChanged,       this, scheduleSave);
    connect(this, &DecodiumTransceiverManager::dataBitsChanged,       this, scheduleSave);
    connect(this, &DecodiumTransceiverManager::stopBitsChanged,       this, scheduleSave);
    connect(this, &DecodiumTransceiverManager::handshakeChanged,      this, scheduleSave);
    connect(this, &DecodiumTransceiverManager::pttMethodChanged,      this, scheduleSave);
    connect(this, &DecodiumTransceiverManager::pttPortChanged,        this, scheduleSave);
    connect(this, &DecodiumTransceiverManager::civAddressChanged,     this, scheduleSave);
    connect(this, &DecodiumTransceiverManager::forceDtrChanged,       this, scheduleSave);
    connect(this, &DecodiumTransceiverManager::dtrHighChanged,        this, scheduleSave);
    connect(this, &DecodiumTransceiverManager::forceRtsChanged,       this, scheduleSave);
    connect(this, &DecodiumTransceiverManager::rtsHighChanged,        this, scheduleSave);
    connect(this, &DecodiumTransceiverManager::networkPortChanged,    this, scheduleSave);
    connect(this, &DecodiumTransceiverManager::tciPortChanged,        this, scheduleSave);
    connect(this, &DecodiumTransceiverManager::catKeepAliveChanged,   this, scheduleSave);
    connect(this, &DecodiumTransceiverManager::pollIntervalChanged,   this, scheduleSave);
    connect(this, &DecodiumTransceiverManager::catAutoConnectChanged, this, scheduleSave);
    connect(this, &DecodiumTransceiverManager::audioAutoStartChanged, this, scheduleSave);
    connect(this, &DecodiumTransceiverManager::splitModeChanged,      this, scheduleSave);
    connect(this, &DecodiumTransceiverManager::hrdStrictRadioMatchChanged, this, scheduleSave);
}

DecodiumTransceiverManager::~DecodiumTransceiverManager()
{
    if (d->probe)
        d->probe->cancel();
    // QPointer is essential here.  A finished transceiver may already have
    // been destroyed by deleteLater while the queued GUI cleanup callback has
    // not run yet.  Raw pointers made the virtual xcv->stop() below call into
    // freed memory during application shutdown.
    QPointer<Transceiver> xcv = d->transceiver;
    QPointer<QThread> thread = d->xcvThread;
    d->transceiver.clear();
    d->xcvThread.clear();

    // No state/reconnect callback may re-enter this manager while its derived
    // destructor is running.  Keep the worker-local finished->deleteLater and
    // finished->quit connections intact so Qt can still dispose it on the
    // correct thread.
    if (xcv) {
        QObject::disconnect(xcv.data(), nullptr, this, nullptr);
    }
    if (thread) {
        QObject::disconnect(thread.data(), nullptr, this, nullptr);
    }

    // Chiudi il rig prima di distruggere il QThread per evitare il fatal
    // "QThread: Destroyed while thread is still running".
    if (xcv && thread && thread->isRunning()) {
        QMetaObject::invokeMethod(xcv.data(), [xcv]() {
            if (xcv) {
                xcv->stop();
            }
        }, Qt::BlockingQueuedConnection);
    }

    if (thread && thread->isRunning()) {
        thread->quit();
        if (!thread->wait(4000)) {
            thread->terminate();
            thread->wait(1000);
        }
    }

    if (thread) {
        delete thread.data();
    }
}

void DecodiumTransceiverManager::setConnecting(bool v)
{
    if (m_connecting == v) {
        return;
    }
    m_connecting = v;
    if (v) {
        m_connectAttemptTimer.restart();
    } else {
        m_connectAttemptTimer.invalidate();
    }
    emit connectingChanged();
}

void DecodiumTransceiverManager::abortConnectingRigAfterTimeout(Transceiver* xcv, QThread* thread,
                                                                const QString& shownReason)
{
    if (!m_connecting || m_connected || d->transceiver != xcv) {
        return;
    }

    qWarning().noquote()
        << "[CATDBG] Connect watchdog abort"
        << "rig=" << m_rigName
        << "portType=" << m_portType
        << "network=" << m_networkPort
        << "elapsedMs=" << (m_connectAttemptTimer.isValid() ? m_connectAttemptTimer.elapsed() : -1)
        << "shownReason=" << shownReason;

    emit errorOccurred(QStringLiteral("CAT failure: ") + shownReason);

    // Keep the rig and thread owned by the manager until their normal
    // finished() path has run.  This prevents startup retries from reopening
    // a serial port while the watchdog shutdown is still executing.
    Q_UNUSED(thread);
    Q_UNUSED(xcv);
    disconnectRigInternal(false);
}

bool DecodiumTransceiverManager::pttSharesCatPort() const
{
    return pttPortSharesCatPort(m_serialPort, m_pttPort);
}

namespace {
using decodium::cat::SerialDefaults;
using decodium::cat::FrequencyQuery;

// HamlibTransceiver applies this file last. Keep serial overrides out of
// the normal preferences and never probe a potentially redirected endpoint.
QVariantMap serialOverrides()
{
    const QString path = QStandardPaths::locate(QStandardPaths::AppConfigLocation, "hamlib_settings.json");
    if (path.isEmpty())
        return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {{"invalid", true}};
    const auto doc = QJsonDocument::fromJson(file.readAll());
    const auto config = doc.object().value("config");
    if (!doc.isObject() || (!config.isUndefined() && !config.isObject()))
        return {{"invalid", true}};
    const auto values = config.toObject();
    QVariantMap result;
    for (auto key : {"rig_pathname", "serial_speed", "serial_handshake", "serial_parity",
                     "data_bits", "stop_bits", "ptt_type", "ptt_pathname", "dtr_state",
                     "rts_state", "civaddr", "auto_power_on"}) {
        if (values.contains(key))
            result.insert(key, values.value(key).toVariant());
    }
    return result;
}

SerialDefaults modelDefaults(TransceiverFactory const& factory, QString const& name)
{
    SerialDefaults s;
    const auto it = factory.supported_transceivers().constFind(name);
    if (it == factory.supported_transceivers().cend()
        || !it->model_number_ || it->model_number_ >= 90000)
        return s;
    auto const* caps = rig_get_caps(static_cast<rig_model_t>(it->model_number_));
    if (!caps || caps->port_type != RIG_PORT_SERIAL)
        return s;

    s.minimum = caps->serial_rate_min;
    s.maximum = caps->serial_rate_max;
    s.dataBits = caps->serial_data_bits;
    s.stopBits = caps->serial_stop_bits;
    switch (caps->serial_parity) {
    case RIG_PARITY_EVEN: s.parity = QLatin1Char('E'); break;
    case RIG_PARITY_ODD: s.parity = QLatin1Char('O'); break;
    case RIG_PARITY_MARK: s.parity = QLatin1Char('M'); break;
    case RIG_PARITY_SPACE: s.parity = QLatin1Char('S'); break;
    default: break;
    }
    s.handshake = caps->serial_handshake == RIG_HANDSHAKE_HARDWARE ? QStringLiteral("hardware")
                : caps->serial_handshake == RIG_HANDSHAKE_XONXOFF ? QStringLiteral("xonxoff")
                                                                 : QStringLiteral("none");
    // Restrict active reads to radios with a known frequency query. Older
    // binary Yaesu CAT and other drivers still get their own Hamlib defaults.
    const QString make = QString::fromLatin1(caps->mfg_name);
    const QString model = QString::fromLatin1(caps->model_name);
    if (RIG_BACKEND_NUM(it->model_number_) == RIG_ICOM && make == "Icom" && model.startsWith("IC-"))
        s.query = FrequencyQuery::Icom;
    else if (make == "Kenwood" && model.startsWith("TS-"))
        s.query = FrequencyQuery::Kenwood;
    else if (make == "Yaesu") {
        static QStringList const newCat = {"FT-450", "FT-450D", "FT-950", "FT-2000",
            "FTDX-9000", "FTDX-5000", "FTDX-1200", "FT-991", "FT-891", "FTDX-3000",
            "FTDX-101D", "FTDX-10", "FTDX-101MP", "FT-710"};
        if (newCat.contains(model))
            s.query = FrequencyQuery::Yaesu;
    }
    return s;
}

SerialDefaults resolveSerial(SerialDefaults s, DecodiumTransceiverManager const* m)
{
    if (m->dataBits() != "Default")
        s.dataBits = m->dataBits().toInt();
    if (m->stopBits() != "Default")
        s.stopBits = m->stopBits().toInt();
    if (m->handshake() != "Default")
        s.handshake = m->handshake();
    return s;
}

QString historyKey(QString const& rig, QString const& port)
{
    const auto key = rig.toUtf8() + '\0' + comparablePortName(port).toUtf8();
    return QStringLiteral("CATSerialHistory/") + QString::fromLatin1(key.toHex());
}

bool rtsConflict(DecodiumTransceiverManager const* m, SerialDefaults const& s,
                 QVariantMap const& overrides)
{
    return m->portType() == "serial"
        && overrides.value("serial_handshake", s.handshake).toString().compare("hardware", Qt::CaseInsensitive) == 0
        && overrides.value("ptt_type", m->pttMethod()).toString().compare("RTS", Qt::CaseInsensitive) == 0
        && pttPortSharesCatPort(overrides.value("rig_pathname", m->serialPort()).toString(),
                                overrides.value("ptt_pathname", m->pttPort()).toString());
}

bool probeAllowed(DecodiumTransceiverManager const* m, SerialDefaults const& s)
{
    return m->portType() == "serial" && !m->baudRate()
        && !m->forceDtr() && !m->forceRts()
        && (m->pttMethod() == "CAT" || m->pttMethod() == "VOX")
        && s.parity == QLatin1Char('N') && s.dataBits == 8
        && (s.stopBits == 1 || s.stopBits == 2)
        && s.minimum > 0 && s.maximum > s.minimum
        && !decodium::cat::frequencyRequest(s.query, m->civAddress()).isEmpty();
}
} // namespace

int DecodiumTransceiverManager::effectiveBaudRate() const
{
    const int overrideRate = d->serialOverrides.value("serial_speed").toInt();
    if (overrideRate > 0)
        return overrideRate;
    if (m_baudRate > 0)
        return m_baudRate;
    return d->probeRate > 0 ? d->probeRate : d->serial.preferredBaud(d->lastGoodRate);
}

QString DecodiumTransceiverManager::baudRateWarning() const
{
    const auto s = resolveSerial(d->serial, this);
    if (rtsConflict(this, s, d->serialOverrides))
        return tr("RTS/CTS and PTT cannot share RTS. Select CAT PTT, a separate PTT port or a compatible handshake.");
    if (!d->serialOverrides.isEmpty())
        return tr("hamlib_settings.json overrides the serial settings. Automatic speed checks are disabled.");
    if (m_portType == "serial" && m_baudRate && !s.accepts(m_baudRate))
        return tr("%1 baud is outside the Hamlib range for %2 (%3–%4). Check the radio or select Auto.")
                .arg(m_baudRate).arg(m_rigName).arg(s.minimum).arg(s.maximum);
    return {};
}

QString DecodiumTransceiverManager::serialDefaultsSummary() const
{
    const auto s = resolveSerial(d->serial, this);
    if (m_portType != "serial" || s.handshake.isEmpty())
        return {};
    if (!d->serialOverrides.isEmpty())
        return tr("%1 baud · Custom Hamlib configuration").arg(effectiveBaudRate());
    const auto line = [this](QString const& name, bool canForce, bool force, bool high) {
        if (m_pttMethod == name && pttPortSharesCatPort(m_serialPort, m_pttPort))
            return QStringLiteral("PTT");
        if (!canForce)
            return tr("driver");
        if (!force)
            return tr("low (safety)");
        return high ? tr("high") : tr("low");
    };
    const QString flow = s.handshake == "hardware" ? QStringLiteral("RTS/CTS")
                       : s.handshake == "xonxoff" ? QStringLiteral("XON/XOFF") : tr("no flow control");
    QString text = tr("%1 baud · %2%3%4 · %5 · DTR %6 · RTS %7")
        .arg(effectiveBaudRate()).arg(s.dataBits).arg(s.parity).arg(s.stopBits)
        .arg(flow, line("DTR", forceDtrAvailable(), m_forceDtr, m_dtrHigh),
             s.handshake == "hardware" ? tr("flow control")
                                       : line("RTS", forceRtsAvailable(), m_forceRts, m_rtsHigh));
    if (!m_baudRate && s.maximum > s.minimum && !probeAllowed(this, s))
        text += tr(" · Single rate, no scan");
    return text;
}

// Only an online session reporting a frequency can update history. The
// active profile keeps the user's requested rate, including Auto (zero).
void DecodiumTransceiverManager::rememberSerialSettings(int verifiedBaud)
{
    if (m_portType != "serial" || m_serialPort.isEmpty() || verifiedBaud <= 0 || !d->serialOverrides.isEmpty())
        return;
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "Decodium", "Decodium3");
    decodium::beginActiveSettingsProfile(s);
    s.beginGroup(historyKey(m_rigName, m_serialPort));
    s.setValue("verifiedBaud", verifiedBaud);
    s.setValue("baudRate", m_baudRate);
    s.setValue("dataBits", m_dataBits);
    s.setValue("stopBits", m_stopBits);
    s.setValue("handshake", m_handshake);
    d->lastGoodRate = verifiedBaud;
}

void DecodiumTransceiverManager::loadSerialHistory(bool restoreChoices)
{
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "Decodium", "Decodium3");
    decodium::beginActiveSettingsProfile(s);
    s.beginGroup(historyKey(m_rigName, m_serialPort));
    d->probeRate = 0;
    d->lastGoodRate = s.value("verifiedBaud", 0).toInt();
    if (!restoreChoices)
        return;
    // Never replay forced modem lines or a PTT assignment from history.
    // Apply the serial choices as one transaction, exactly like a profile.
    const bool saved = d->lastGoodRate > 0;
    m_baudRate = saved ? qMax(0, s.value("baudRate", 0).toInt()) : 0;
    m_dataBits = normalizeDataBitsChoice(saved ? s.value("dataBits").toString() : QString());
    m_stopBits = normalizeStopBitsChoice(saved ? s.value("stopBits").toString() : QString());
    m_handshake = normalizeHandshakeChoice(saved ? s.value("handshake").toString() : QString());
    m_forceDtr = m_forceRts = m_dtrHigh = m_rtsHigh = false;
    emit baudRateChanged();
    emit dataBitsChanged();
    emit stopBitsChanged();
    emit handshakeChanged();
    emit forceDtrChanged();
    emit forceRtsChanged();
    emit dtrHighChanged();
    emit rtsHighChanged();
}

void DecodiumTransceiverManager::resetSerialDefaults()
{
    if (m_portType != "serial")
        return;
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "Decodium", "Decodium3");
    decodium::beginActiveSettingsProfile(s);
    s.remove(historyKey(m_rigName, m_serialPort));
    loadSerialHistory(true);
    noteCatConfigurationChanged(tr("Serial defaults"));
}

bool DecodiumTransceiverManager::forceDtrAvailable() const
{
    return d3ForceDtrAvailable(m_portType, m_handshake, m_pttMethod, m_serialPort, m_pttPort);
}

bool DecodiumTransceiverManager::forceRtsAvailable() const
{
    return d3ForceRtsAvailable(m_portType, m_handshake, m_pttMethod, m_serialPort, m_pttPort);
}

decodium::cat::ConfigurationSnapshot DecodiumTransceiverManager::catConfigurationSnapshot() const
{
    return {
        m_rigName,
        m_serialPort,
        m_networkPort,
        m_tciPort,
        m_portType,
        m_baudRate,
        m_dataBits,
        m_stopBits,
        m_handshake,
        m_forceDtr,
        m_dtrHigh,
        m_forceRts,
        m_rtsHigh,
        m_pttMethod,
        m_pttPort,
        m_splitMode,
        m_civAddress,
        m_catKeepAlive,
        m_pollInterval,
        m_tciAudioEnabled
    };
}

void DecodiumTransceiverManager::noteCatConfigurationChanged(const QString& reason,
                                                              bool resetRadioIdentity)
{
    if (resetRadioIdentity)
        m_serialDeviceKey.clear();

    ++m_catConfigurationRevision;
    // A one-shot wake belongs only to the radio for which it was requested.
    // Following the same USB device on a new port does not edit the profile.
    if (m_coldStartPowerOnPending) {
        m_coldStartPowerOnPending = false;
        m_coldStartPowerOnWakeSent = false;
        emit radioActionCompleted(QStringLiteral("Power on"), false,
                                  tr("CAT settings changed. Power on cancelled."));
    }
    if (m_transientCatReconnectPending) {
        ++m_transientCatReconnectSerial;
        m_transientCatReconnectPending = false;
        m_transientCatRetryCount = 0;
    }
    d->probeRate = 0;
    emit serialDefaultsChanged();
    m_catConfigurationReconnectPending = true;
    qInfo().noquote()
        << "[CATDBG] Configuration revision changed"
        << "revision=" << m_catConfigurationRevision
        << "reason=" << reason
        << "connecting=" << m_connecting
        << "connected=" << m_connected;

    // Profile loading updates several fields as one transaction.  The caller
    // commits a single reopen after the complete snapshot is in place.
    if (m_loadingCatSettings)
        return;

    if (!d->transceiver && !d->xcvThread && !m_connecting && !m_connected) {
        m_catConfigurationReconnectPending = false;
        return;
    }

    // The old worker is deliberately allowed to close before the replacement
    // starts, but it must not remain actionable in the UI in that interval.
    setCatCapabilities(false, false);
    emit statusUpdate(reason + QStringLiteral(": reconnecting CAT with the updated configuration…"));
    disconnectRigInternal(true);
}

void DecodiumTransceiverManager::enforceForceLineAvailability()
{
    if (!forceDtrAvailable() && m_forceDtr) {
        m_forceDtr = false;
        emit forceDtrChanged();
    }
    if ((!forceDtrAvailable() || !m_forceDtr) && m_dtrHigh) {
        m_dtrHigh = false;
        emit dtrHighChanged();
    }
    if (!forceRtsAvailable() && m_forceRts) {
        m_forceRts = false;
        emit forceRtsChanged();
    }
    if ((!forceRtsAvailable() || !m_forceRts) && m_rtsHigh) {
        m_rtsHigh = false;
        emit rtsHighChanged();
    }
}

void DecodiumTransceiverManager::setSerialPort(const QString& v)
{
    bool const changed = m_serialPort != v;
    if (changed) {
        m_serialPort = v;
        loadSerialHistory(false);
        m_serialDeviceKey.clear();
        emit serialPortChanged();
    }
    enforceForceLineAvailability();
    if (changed)
        noteCatConfigurationChanged(QStringLiteral("CAT port"), true);
}

void DecodiumTransceiverManager::setBaudRate(int v)
{
    if (v < 0 || m_baudRate == v)
        return;
    m_baudRate = v;
    emit baudRateChanged();
    noteCatConfigurationChanged(QStringLiteral("CAT baud rate"));
}

void DecodiumTransceiverManager::setDataBits(const QString& v)
{
    QString const normalized = normalizeDataBitsChoice(v);
    if (m_dataBits != normalized) {
        m_dataBits = normalized;
        emit dataBitsChanged();
        noteCatConfigurationChanged(QStringLiteral("CAT data bits"));
    }
}

void DecodiumTransceiverManager::setStopBits(const QString& v)
{
    QString const normalized = normalizeStopBitsChoice(v);
    if (m_stopBits != normalized) {
        m_stopBits = normalized;
        emit stopBitsChanged();
        noteCatConfigurationChanged(QStringLiteral("CAT stop bits"));
    }
}

void DecodiumTransceiverManager::setHandshake(const QString& v)
{
    QString const normalized = normalizeHandshakeChoice(v);
    bool const changed = m_handshake != normalized;
    if (changed) {
        m_handshake = normalized;
        emit handshakeChanged();
    }
    enforceForceLineAvailability();
    if (changed)
        noteCatConfigurationChanged(QStringLiteral("CAT handshake"));
}

void DecodiumTransceiverManager::setForceDtr(bool v)
{
    bool const effective = forceDtrAvailable() ? v : false;
    bool changed = false;
    if (m_forceDtr != effective) {
        m_forceDtr = effective;
        emit forceDtrChanged();
        changed = true;
    }
    if (!m_forceDtr && m_dtrHigh) {
        m_dtrHigh = false;
        emit dtrHighChanged();
        changed = true;
    }
    if (changed)
        noteCatConfigurationChanged(QStringLiteral("CAT DTR state"));
}

void DecodiumTransceiverManager::setDtrHigh(bool v)
{
    bool const effective = (forceDtrAvailable() && m_forceDtr) ? v : false;
    if (m_dtrHigh != effective) {
        m_dtrHigh = effective;
        emit dtrHighChanged();
        noteCatConfigurationChanged(QStringLiteral("CAT DTR polarity"));
    }
}

void DecodiumTransceiverManager::setForceRts(bool v)
{
    bool const effective = forceRtsAvailable() ? v : false;
    bool changed = false;
    if (m_forceRts != effective) {
        m_forceRts = effective;
        emit forceRtsChanged();
        changed = true;
    }
    if (!m_forceRts && m_rtsHigh) {
        m_rtsHigh = false;
        emit rtsHighChanged();
        changed = true;
    }
    if (changed)
        noteCatConfigurationChanged(QStringLiteral("CAT RTS state"));
}

void DecodiumTransceiverManager::setRtsHigh(bool v)
{
    bool const effective = (forceRtsAvailable() && m_forceRts) ? v : false;
    if (m_rtsHigh != effective) {
        m_rtsHigh = effective;
        emit rtsHighChanged();
        noteCatConfigurationChanged(QStringLiteral("CAT RTS polarity"));
    }
}

void DecodiumTransceiverManager::setNetworkPort(const QString& v)
{
    QString value = v.trimmed();
    if (0 == m_portType.compare(QStringLiteral("network"), Qt::CaseInsensitive)) {
        value = normalizeNetworkEndpoint(value, m_rigName);
    }
    if (m_networkPort != value) {
        m_networkPort = value;
        emit networkPortChanged();
        noteCatConfigurationChanged(QStringLiteral("Network CAT endpoint"), true);
    }
}

void DecodiumTransceiverManager::setTciPort(const QString& v)
{
    if (m_tciPort == v)
        return;
    m_tciPort = v;
    emit tciPortChanged();
    noteCatConfigurationChanged(QStringLiteral("TCI endpoint"), true);
}

void DecodiumTransceiverManager::setCatKeepAlive(bool v)
{
    if (m_catKeepAlive == v)
        return;
    m_catKeepAlive = v;
    emit catKeepAliveChanged();
    noteCatConfigurationChanged(QStringLiteral("CAT keep-alive"));
}

void DecodiumTransceiverManager::setPollInterval(int v)
{
    int const effective = qBound(1, v, 99);
    if (m_pollInterval == effective)
        return;
    m_pollInterval = effective;
    emit pollIntervalChanged();
    noteCatConfigurationChanged(QStringLiteral("CAT poll interval"));
}

void DecodiumTransceiverManager::setPttMethod(const QString& v)
{
    QString const normalized = v.trimmed().toUpper();
    QString const effective =
        0 == m_portType.compare(QStringLiteral("tci"), Qt::CaseInsensitive)
            ? QStringLiteral("CAT")
            : (normalized.isEmpty() ? QStringLiteral("CAT") : normalized);
    bool const changed = m_pttMethod != effective;
    if (changed) {
        m_pttMethod = effective;
        emit pttMethodChanged();
    }
    enforceForceLineAvailability();
    if (changed)
        noteCatConfigurationChanged(QStringLiteral("PTT method"));
}

void DecodiumTransceiverManager::setPttPort(const QString& v)
{
    QString const effective = v.trimmed().isEmpty() ? QStringLiteral("CAT") : v.trimmed();
    bool const changed = m_pttPort != effective;
    if (changed) {
        m_pttPort = effective;
        emit pttPortChanged();
    }
    enforceForceLineAvailability();
    if (changed)
        noteCatConfigurationChanged(QStringLiteral("PTT port"));
}

void DecodiumTransceiverManager::setCivAddress(int v)
{
    int const effective = qBound(0, v, 0xff);
    if (m_civAddress == effective) {
        return;
    }

    m_civAddress = effective;
    emit civAddressChanged();
    noteCatConfigurationChanged(QStringLiteral("CI-V address"));
}

void DecodiumTransceiverManager::setTciAudioEnabled(bool v)
{
    if (m_tciAudioEnabled == v) {
        return;
    }

    m_tciAudioEnabled = v;
    emit tciAudioEnabledChanged();
    noteCatConfigurationChanged(QStringLiteral("TCI audio"));
}

// ── rigList ────────────────────────────────────────────────────────────────
void DecodiumTransceiverManager::setSplitMode(const QString& v)
{
    QString normalized = v.trimmed().toLower();
    if (normalized != QStringLiteral("rig") && normalized != QStringLiteral("emulate")) {
        normalized = QStringLiteral("none");
    }
    if (m_splitMode == normalized) {
        return;
    }

    m_splitMode = normalized;
    emit splitModeChanged();
    noteCatConfigurationChanged(QStringLiteral("CAT split mode"));
}

void DecodiumTransceiverManager::setCwModeActive(bool active)
{
    if (d->cwModeActive == active) return;
    d->cwModeActive = active;
    // Keep the digital preference and the live CAT session. Never replay a
    // previous digital offset or a manually selected VFO B as a TX request.
    d->desired.tx_frequency(0);
    d->desired.split(false);
    if (auto* rig = d->transceiver.data()) {
        QMetaObject::invokeMethod(rig, [rig, active] {
            rig->set_cw_mode_active(active);
        }, Qt::QueuedConnection);
    }
}

QStringList DecodiumTransceiverManager::rigList() const
{
    QStringList list;
    for (auto it = d->factory.supported_transceivers().cbegin();
         it != d->factory.supported_transceivers().cend(); ++it)
        list << it.key();
    list.sort(Qt::CaseInsensitive);
    return list;
}

// ── setRigName: aggiorna portType dalle Capabilities ──────────────────────
void DecodiumTransceiverManager::setRigName(const QString& v)
{
    if (m_rigName == v) return;
    m_rigName = v;
    m_serialDeviceKey.clear();

    using PT = TransceiverFactory::Capabilities::PortType;
    switch (d->factory.CAT_port_type(v)) {
    case PT::serial:  m_portType = "serial";  break;
    case PT::network: m_portType = "network"; break;
    case PT::usb:     m_portType = "usb";     break;
    case PT::tci:     m_portType = "tci";     break;
    default:          m_portType = "none";    break;
    }
    d->serial = m_portType == "serial" ? modelDefaults(d->factory, v) : SerialDefaults{};
    d->serialOverrides = m_portType == "serial" ? serialOverrides() : QVariantMap{};
    if (!m_loadingCatSettings && m_portType == "serial")
        loadSerialHistory(true);
    emit rigNameChanged();
    emit portTypeChanged();
    if (0 == m_portType.compare(QStringLiteral("network"), Qt::CaseInsensitive)) {
        QString const endpoint = defaultNetworkEndpointForRig(v);
        if (!endpoint.isEmpty() && isLegacyNetworkEndpoint(m_networkPort)) {
            m_networkPort = endpoint;
            emit networkPortChanged();
        }
        bool normalized = false;
        QString const cleanEndpoint = normalizeNetworkEndpoint(m_networkPort, m_rigName, &normalized);
        if (normalized) {
            qInfo().noquote()
                << "[CATDBG] Network endpoint normalized"
                << "rig=" << m_rigName
                << "raw=" << m_networkPort
                << "normalized=" << cleanEndpoint;
            m_networkPort = cleanEndpoint;
            emit networkPortChanged();
        }
    }
    int const civAddress = defaultCivAddressForRig(v, d->factory);
    if (m_civAddress != civAddress) {
        m_civAddress = civAddress;
        emit civAddressChanged();
    }
    if (0 == m_portType.compare(QStringLiteral("tci"), Qt::CaseInsensitive)
        && m_pttMethod != QStringLiteral("CAT")) {
        m_pttMethod = QStringLiteral("CAT");
        emit pttMethodChanged();
    }
    enforceForceLineAvailability();
    if (!m_loadingCatSettings)
        noteCatConfigurationChanged(QStringLiteral("Radio profile"), true);
}

// ── Helpers enum ──────────────────────────────────────────────────────────
static TransceiverFactory::PTTMethod parsePtt(const QString& s)
{
    if (s == "CAT") return TransceiverFactory::PTT_method_CAT;
    if (s == "DTR") return TransceiverFactory::PTT_method_DTR;
    if (s == "RTS") return TransceiverFactory::PTT_method_RTS;
    return TransceiverFactory::PTT_method_VOX;
}

static QString pttMethodName(TransceiverFactory::PTTMethod method)
{
    switch (method) {
    case TransceiverFactory::PTT_method_CAT: return QStringLiteral("CAT");
    case TransceiverFactory::PTT_method_DTR: return QStringLiteral("DTR");
    case TransceiverFactory::PTT_method_RTS: return QStringLiteral("RTS");
    case TransceiverFactory::PTT_method_VOX:
    default: return QStringLiteral("VOX");
    }
}

static QString resolvedPttPort(const DecodiumTransceiverManager* m)
{
    QString const method = m->pttMethod().trimmed().toUpper();
    if (method != QStringLiteral("DTR") && method != QStringLiteral("RTS")) {
        return QStringLiteral("None");
    }

    QString const raw = m->pttPort().trimmed();
    if (raw.isEmpty() || 0 == raw.compare(QStringLiteral("CAT"), Qt::CaseInsensitive)) {
        if (0 == m->portType().compare(QStringLiteral("serial"), Qt::CaseInsensitive)) {
            return normalizeDevicePath(m->serialPort());
        }
        return QStringLiteral("None");
    }

    return normalizeDevicePath(raw);
}

static TransceiverFactory::SplitMode parseSplit(const QString& s)
{
    if (s == "rig")     return TransceiverFactory::split_mode_rig;
    if (s == "fake" || s == "fake it") return TransceiverFactory::split_mode_emulate;
    if (s == "emulate") return TransceiverFactory::split_mode_emulate;
    return TransceiverFactory::split_mode_none;
}

static QString splitModeName(TransceiverFactory::SplitMode mode)
{
    switch (mode) {
    case TransceiverFactory::split_mode_rig:
        return QStringLiteral("rig");
    case TransceiverFactory::split_mode_emulate:
        return QStringLiteral("emulate");
    case TransceiverFactory::split_mode_none:
    default:
        return QStringLiteral("none");
    }
}

static QString splitModeNameFromLegacyValue(const QVariant& value, const QString& fallback)
{
    if (!value.isValid()) {
        return fallback;
    }

    QString const text = value.toString().trimmed().toLower();
    if (text == QStringLiteral("rig") || text == QStringLiteral("split_mode_rig")) {
        return QStringLiteral("rig");
    }
    if (text == QStringLiteral("emulate")
        || text == QStringLiteral("fake")
        || text == QStringLiteral("fake it")
        || text == QStringLiteral("split_mode_emulate")) {
        return QStringLiteral("emulate");
    }
    if (text == QStringLiteral("none") || text == QStringLiteral("split_mode_none")) {
        return QStringLiteral("none");
    }

    bool ok = false;
    int const raw = value.toInt(&ok);
    if (ok) {
        return splitModeName(static_cast<TransceiverFactory::SplitMode>(raw));
    }
    return fallback;
}

static TransceiverFactory::DataBits parseData(const QString& s)
{
    QString const value = normalizeDataBitsChoice(s);
    if (value == QStringLiteral("7"))
        return TransceiverFactory::seven_data_bits;
    if (value == QStringLiteral("8"))
        return TransceiverFactory::eight_data_bits;
    return TransceiverFactory::default_data_bits;
}

static TransceiverFactory::StopBits parseStop(const QString& s)
{
    QString const value = normalizeStopBitsChoice(s);
    if (value == QStringLiteral("2"))
        return TransceiverFactory::two_stop_bits;
    if (value == QStringLiteral("1"))
        return TransceiverFactory::one_stop_bit;
    return TransceiverFactory::default_stop_bits;
}

static QString dataBitsName(TransceiverFactory::DataBits dataBits)
{
    switch (dataBits) {
    case TransceiverFactory::seven_data_bits: return QStringLiteral("7");
    case TransceiverFactory::eight_data_bits: return QStringLiteral("8");
    default:                                  return QStringLiteral("Default");
    }
}

static QString stopBitsName(TransceiverFactory::StopBits stopBits)
{
    switch (stopBits) {
    case TransceiverFactory::one_stop_bit:  return QStringLiteral("1");
    case TransceiverFactory::two_stop_bits: return QStringLiteral("2");
    default:                                return QStringLiteral("Default");
    }
}

static TransceiverFactory::TXAudioSource configuredTxAudioSource()
{
    QVariant const raw = decodium::profiledSettingsValue(QString {}, QStringLiteral("TXAudioSource"), 0);
    QString const text = raw.toString().trimmed();
    if (text.compare(QStringLiteral("Front/Mic"), Qt::CaseInsensitive) == 0
        || text.compare(QStringLiteral("front"), Qt::CaseInsensitive) == 0
        || text.compare(QStringLiteral("mic"), Qt::CaseInsensitive) == 0) {
        return TransceiverFactory::TX_audio_source_front;
    }
    if (text.compare(QStringLiteral("Rear/Data"), Qt::CaseInsensitive) == 0
        || text.compare(QStringLiteral("rear"), Qt::CaseInsensitive) == 0
        || text.compare(QStringLiteral("data"), Qt::CaseInsensitive) == 0) {
        return TransceiverFactory::TX_audio_source_rear;
    }

    bool ok = false;
    int const index = raw.toInt(&ok);
    if (ok && index == 1) {
        return TransceiverFactory::TX_audio_source_front;
    }
    return TransceiverFactory::TX_audio_source_rear;
}

static bool configuredPwrAndSwrEnabled()
{
    return decodium::profiledSettingsValue(QString {}, QStringLiteral("PWRandSWR"), false).toBool()
        || decodium::profiledSettingsValue(QString {}, QStringLiteral("CheckSWR"), false).toBool();
}

static TransceiverFactory::Handshake parseHandshake(const QString& s)
{
    QString const value = normalizeHandshakeChoice(s);
    if (value == QStringLiteral("Default")) return TransceiverFactory::handshake_default;
    if (value == QStringLiteral("xonxoff")) return TransceiverFactory::handshake_XonXoff;
    if (value == QStringLiteral("hardware")) return TransceiverFactory::handshake_hardware;
    return TransceiverFactory::handshake_none;
}

static QString handshakeName(TransceiverFactory::Handshake handshake)
{
    switch (handshake) {
    case TransceiverFactory::handshake_default:  return QStringLiteral("Default");
    case TransceiverFactory::handshake_XonXoff:  return QStringLiteral("xonxoff");
    case TransceiverFactory::handshake_hardware: return QStringLiteral("hardware");
    default:                                     return QStringLiteral("none");
    }
}

static QString modeStr(Transceiver::MODE m)
{
    switch (m) {
    case Transceiver::CW:     return "CW";
    case Transceiver::CW_R:   return "CW-R";
    case Transceiver::USB:    return "USB";
    case Transceiver::LSB:    return "LSB";
    case Transceiver::FSK:    return "FSK";
    case Transceiver::FSK_R:  return "FSK-R";
    case Transceiver::DIG_U:  return "DATA-U";
    case Transceiver::DIG_L:  return "DATA-L";
    case Transceiver::AM:     return "AM";
    case Transceiver::FM:     return "FM";
    case Transceiver::DIG_FM: return "DIG-FM";
    default:                  return "UNK";
    }
}

static Transceiver::MODE parseMode(const QString& s)
{
    QString const mode = s.trimmed().toUpper();
    if (mode == "CW")     return Transceiver::CW;
    if (mode == "CW-R")   return Transceiver::CW_R;
    if (mode == "USB")    return Transceiver::USB;
    if (mode == "LSB")    return Transceiver::LSB;
    if (mode == "FSK")    return Transceiver::FSK;
    if (mode == "FSK-R")  return Transceiver::FSK_R;
    if (mode == "DATA-U" || mode == "DIGU") return Transceiver::DIG_U;
    if (mode == "DATA-L" || mode == "DIGL") return Transceiver::DIG_L;
    if (mode == "AM")     return Transceiver::AM;
    if (mode == "FM")     return Transceiver::FM;
    if (mode == "DIG-FM") return Transceiver::DIG_FM;
    if (mode == "FT8" || mode == "FT4" || mode == "FT2" || mode == "Q65"
        || mode == "MSK144" || mode == "JT65" || mode == "JT9" || mode == "JT4"
        || mode == "FST4" || mode == "FST4W" || mode == "WSPR" || mode == "JTTY"
        || mode.startsWith("Q65-")
        || mode.startsWith("FST4-") || mode.startsWith("FST4W-"))
        return Transceiver::DIG_U;
    return Transceiver::UNK;
}

// ── buildParams ───────────────────────────────────────────────────────────
static TransceiverFactory::ParameterPack buildParams(const DecodiumTransceiverManager* m,
                                                     bool autoPowerOn = false)
{
    TransceiverFactory::ParameterPack p;
    bool const canForceDtr = d3ForceDtrAvailable(m->portType(), m->handshake(), m->pttMethod(), m->serialPort(), m->pttPort());
    bool const canForceRts = d3ForceRtsAvailable(m->portType(), m->handshake(), m->pttMethod(), m->serialPort(), m->pttPort());
    bool const serialCat = 0 == m->portType().compare(QStringLiteral("serial"), Qt::CaseInsensitive);
    TransceiverFactory::PTTMethod pttType =
        0 == m->portType().compare(QStringLiteral("tci"), Qt::CaseInsensitive)
            ? TransceiverFactory::PTT_method_CAT
            : parsePtt(m->pttMethod());
    TransceiverFactory::Handshake const requestedHandshake = parseHandshake(m->handshake());
    bool const hardwareHandshake = requestedHandshake == TransceiverFactory::handshake_hardware;
    // macOS, Windows and Linux serial stacks can retain or briefly assert
    // DTR/RTS while a USB/serial adapter is opened.  Do not leave unused CAT
    // control lines unspecified: an interface can wire either line to PTT.
    // The policy deliberately leaves an intentional line-PTT setup and
    // hardware RTS/CTS handshake alone.
    decodium::cat::SerialOpenLineSafetyInput lineSafetyInput;
    lineSafetyInput.serialCat = serialCat;
    lineSafetyInput.canForceDtr = canForceDtr;
    lineSafetyInput.canForceRts = canForceRts;
    lineSafetyInput.userForceDtr = m->forceDtr();
    lineSafetyInput.userDtrHigh = m->dtrHigh();
    lineSafetyInput.userForceRts = m->forceRts();
    lineSafetyInput.userRtsHigh = m->rtsHigh();
    lineSafetyInput.hardwareHandshake = hardwareHandshake;
    lineSafetyInput.dtrIsPttOnCatPort =
        pttType == TransceiverFactory::PTT_method_DTR
        && pttPortSharesCatPort(m->serialPort(), m->pttPort());
    lineSafetyInput.rtsIsPttOnCatPort =
        pttType == TransceiverFactory::PTT_method_RTS
        && pttPortSharesCatPort(m->serialPort(), m->pttPort());
    decodium::cat::SerialOpenLineSafety const lineSafety =
        decodium::cat::serialOpenLineSafety(lineSafetyInput);
    bool const pwrAndSwrEnabled = configuredPwrAndSwrEnabled();
    int const requestedPollInterval = qBound(1, m->pollInterval(), 99);
    int const basePollInterval = qMax(serialCat ? 2 : 1, requestedPollInterval);
    p.rig_name      = m->rigName();
    p.serial_port   = normalizeDevicePath(m->serialPort());
    bool networkEndpointNormalized = false;
    p.network_port  = normalizeNetworkEndpoint(m->networkPort(), m->rigName(),
                                                &networkEndpointNormalized);
    if (networkEndpointNormalized) {
        qInfo().noquote()
            << "[CATDBG] Network endpoint normalized"
            << "rig=" << m->rigName()
            << "raw=" << m->networkPort()
            << "normalized=" << p.network_port;
    }
    p.usb_port      = normalizeDevicePath(m->serialPort());
    p.tci_port      = m->tciPort();
    p.baud          = m->effectiveBaudRate();
    p.data_bits     = parseData(m->dataBits());
    p.stop_bits     = parseStop(m->stopBits());
    p.handshake     = requestedHandshake;
    p.force_dtr     = lineSafety.forceDtr;
    p.dtr_high      = lineSafety.dtrHigh;
    p.force_rts     = lineSafety.forceRts;
    p.rts_high      = lineSafety.rtsHigh;
    p.audio_source  = configuredTxAudioSource();
    p.split_mode    = parseSplit(m->splitMode());
    // "CAT" in PTT Port means "use the same serial port as CAT", as in WSJT-X.
    p.ptt_port      = resolvedPttPort(m);
    bool const separateLinePtt = pttType == TransceiverFactory::PTT_method_DTR
        || pttType == TransceiverFactory::PTT_method_RTS;
    if (separateLinePtt && p.ptt_port.compare(QStringLiteral("None"), Qt::CaseInsensitive) == 0) {
        qWarning().noquote()
            << "[CATDBG] Disabling line PTT: no physical PTT port is configured"
            << "rig=" << p.rig_name
            << "transport=" << m->portType()
            << "method=" << pttMethodName(pttType);
        pttType = TransceiverFactory::PTT_method_VOX;
    }
    p.ptt_type      = pttType;
    p.civ_address   = m->civAddress();
    p.cat_keep_alive = m->catKeepAlive();
    p.auto_power_on = autoPowerOn;
    p.poll_interval = basePollInterval;
    if (pwrAndSwrEnabled)
        p.poll_interval |= do__pwr;
    if (m->tciAudioEnabled()
        && 0 == m->portType().compare(QStringLiteral("tci"), Qt::CaseInsensitive)) {
        p.poll_interval |= tci__audio;
    }
    qDebug().noquote()
        << "[CATDBG] Transceiver params"
        << "rig=" << p.rig_name
        << "portType=" << m->portType()
        << "activeTransport=" << activeCatTransport(p.rig_name, m->portType(), p.serial_port,
                                                    p.network_port, p.tci_port)
        << "serial=" << p.serial_port
        << "network=" << p.network_port
        << "tci=" << p.tci_port
        << "baud=" << p.baud
        << "dataBits=" << dataBitsName(p.data_bits)
        << "dataBitsRequested=" << m->dataBits()
        << "stopBits=" << stopBitsName(p.stop_bits)
        << "stopBitsRequested=" << m->stopBits()
        << "handshake=" << handshakeName(p.handshake)
        << "handshakeRequested=" << m->handshake()
        << "ptt=" << pttMethodName(p.ptt_type)
        << "pttPort=" << p.ptt_port
        << "forceDtr=" << p.force_dtr
        << "dtrHigh=" << p.dtr_high
        << "forceRts=" << p.force_rts
        << "rtsHigh=" << p.rts_high
        << "autoDtrLow=" << lineSafety.automaticDtrLow
        << "autoRtsLow=" << lineSafety.automaticRtsLow
        << "split=" << splitModeName(p.split_mode)
        << "catKeepAlive=" << p.cat_keep_alive
        << "autoPowerOn=" << p.auto_power_on
        << "poll=" << (p.poll_interval & 0xffff);
    return p;
}

// ── connectRig ────────────────────────────────────────────────────────────
void DecodiumTransceiverManager::connectRig()
{
    if (d->probe || d->portCheck || d->waitingForShare)
        return;
    if (catSuppressedByEnvironment()) {
        if (m_coldStartPowerOnPending) {
            m_coldStartPowerOnPending = false;
            m_coldStartPowerOnWakeSent = false;
            emit radioActionCompleted(QStringLiteral("Power on"), false, catSuppressionReason());
        }
        ++m_transientCatReconnectSerial;
        m_transientCatReconnectPending = false;
        m_transientCatRetryCount = 0;
        setConnecting(false);
        if (m_connected) {
            m_connected = false;
            setAtuState(false, false);
            emit connectedChanged();
            emit catCapabilitiesChanged();
        }
        updateTelemetry(0.0, 0.0);
        qInfo().noquote()
            << "[CATDBG] Connect suppressed by environment"
            << "rig=" << m_rigName
            << "portType=" << m_portType
            << "serial=" << m_serialPort
            << "network=" << m_networkPort
            << "tci=" << m_tciPort
            << "DECODIUM_DISABLE_CAT="
            << qEnvironmentVariable("DECODIUM_DISABLE_CAT")
            << "DECODIUM_RX_RECORD_DISABLE_CAT="
            << qEnvironmentVariable("DECODIUM_RX_RECORD_DISABLE_CAT");
        emit statusUpdate(catSuppressionReason());
        return;
    }

    // A rig/thread still present owns the serial handle until its worker has
    // emitted finished() and its QThread has emitted finished().  Never open
    // the same port from this call while that shutdown is still in progress;
    // queue the new connection for the thread-finished callback instead.
    if (m_disconnectInProgress) {
        m_reconnectAfterDisconnect = true;
        qInfo().noquote()
            << "[CATDBG] Connect queued: waiting for rig thread to finish"
            << "rig=" << m_rigName
            << "serial=" << m_serialPort;
        return;
    }

    if (d->transceiver || d->xcvThread) {
        if (m_connecting && !m_connected && d->transceiver) {
            qint64 const elapsedMs = m_connectAttemptTimer.isValid()
                ? m_connectAttemptTimer.elapsed()
                : -1;
            int const staleConnectThresholdMs = isHamRadioDeluxeRig(m_rigName)
                ? kHrdStartupWatchdogMs
                : 20000;
            if (elapsedMs < staleConnectThresholdMs && elapsedMs >= 0) {
                emit statusUpdate(QStringLiteral("Connessione a %1 gia' in corso...").arg(m_rigName));
                return;
            }
            qWarning().noquote()
                << "[CATDBG] Stale connect attempt reset"
                << "rig=" << m_rigName
                << "portType=" << m_portType
                << "network=" << m_networkPort
                << "elapsedMs=" << elapsedMs
                << "thresholdMs=" << staleConnectThresholdMs;
            emit statusUpdate(QStringLiteral("Connessione a %1 scaduta, riavvio tentativo...")
                              .arg(m_rigName));
        }
        disconnectRigInternal(true);
        return;
    }

    // Valida che il rig sia effettivamente nel registry (evita rig_init(0) → crash Hamlib 4.7)
    if (!d->factory.supported_transceivers().contains(m_rigName)) {
        if (m_coldStartPowerOnPending) {
            m_coldStartPowerOnPending = false;
            m_coldStartPowerOnWakeSent = false;
            emit radioActionCompleted(QStringLiteral("Power on"), false,
                                      tr("The selected transceiver is not available in Hamlib"));
        }
        emit errorOccurred("Transceiver non trovato nel registry: \"" + m_rigName
                           + "\". Seleziona un rig dalla lista.");
        return;
    }

    QString const lowerPortType = m_portType.trimmed().toLower();
    // RIG_PORT_USB is a Hamlib USB endpoint (vid:pid or backend-defined
    // pathname), not necessarily a QSerialPort.  Only RIG_PORT_SERIAL may be
    // deferred, followed or leased as a serial device here.
    bool const serialTransport = lowerPortType == QStringLiteral("serial");
    if (serialTransport && (isDefaultSerialChoice(m_serialPort)
                            || normalizedSerialPortName(m_serialPort).isEmpty())) {
        emit errorOccurred(tr("Select the radio's CAT serial port first."));
        return;
    }
    if (!serialTransport || isHamRadioDeluxeRig(m_rigName)) {
        continueRigConnection(true);
        return;
    }

    auto* watcher = new QFutureWatcher<SerialPortCheck>(this);
    d->portCheck = watcher;
    auto const serial = m_transientCatReconnectSerial;
    auto const revision = m_catConfigurationRevision;
    connect(watcher, &QFutureWatcher<SerialPortCheck>::finished, this, [this, watcher, serial, revision] {
        watcher->deleteLater();
        if (d->portCheck != watcher) return; // cancelled or superseded
        d->portCheck = nullptr;
        if (serial != m_transientCatReconnectSerial || revision != m_catConfigurationRevision) {
            setConnecting(false);
            return;
        }
        auto const result = watcher->result();
        m_serialDeviceKey = result.deviceKey;
        if (result.port != m_serialPort) {
            qInfo().noquote() << "[CATDBG] CAT port followed the radio:" << m_serialPort << "->" << result.port;
            m_serialPort = result.port;
            loadSerialHistory(false);
            emit serialDefaultsChanged();
            emit serialPortChanged();
        }
        if (serial == m_transientCatReconnectSerial && revision == m_catConfigurationRevision)
            continueRigConnection(result.available);
    });
    watcher->setFuture(QtConcurrent::run(checkSerialPort, m_serialPort, m_serialDeviceKey));
    setConnecting(true);
}

void DecodiumTransceiverManager::continueRigConnection(bool portAvailable)
{
    // Do not drop the busy indication between enumeration, baud probe and open.
    auto const resetOnFailure = qScopeGuard([this] {
        if (!d->portCheck && !d->probe && !d->waitingForShare && !d->transceiver)
            setConnecting(false);
    });
    bool const serialTransport = m_portType.trimmed().compare(QStringLiteral("serial"), Qt::CaseInsensitive) == 0;
    if (!portAvailable) {
        refreshPorts();
        qInfo().noquote()
            << "[CATDBG] Connect deferred: serial port unavailable"
            << "rig=" << m_rigName
            << "portType=" << m_portType
            << "serial=" << m_serialPort;
        if (m_coldStartPowerOnPending) {
            // USB CAT bridges may need a few seconds to enumerate after the
            // radio supply is restored.  Keep the user's explicit Power On
            // intent, but never guess a different serial port.
            emit statusUpdate(tr("Waiting for configured CAT port %1 after radio power restore (%2/5)…")
                              .arg(m_serialPort.trimmed())
                              .arg(m_transientCatRetryCount + 1));
            scheduleTransientReconnect(QStringLiteral("configured CAT port unavailable"));
            return;
        }
        emit statusUpdate(QStringLiteral("Porta %1 non ancora disponibile, ritento CAT a breve...")
                          .arg(m_serialPort.trimmed().isEmpty()
                               ? QStringLiteral("<non impostata>")
                               : m_serialPort.trimmed()));
        // The former code promised a retry but returned without scheduling
        // one.  This is especially visible just after Windows/macOS starts,
        // while a USB CAT device is still being enumerated.  Reuse the bounded
        // reconnect scheduler so a manual disconnect still cancels the retry.
        scheduleTransientReconnect(QStringLiteral("serial port unavailable"));
        return;
    }

    const auto settings = resolveSerial(d->serial, this);
    if (serialTransport) {
        const auto current = serialOverrides();
        if (d->serialOverrides != current) {
            d->serialOverrides = current;
            emit serialDefaultsChanged();
        }
    }
    if (rtsConflict(this, settings, d->serialOverrides)) {
        const QString why = baudRateWarning();
        if (m_coldStartPowerOnPending) {
            m_coldStartPowerOnPending = m_coldStartPowerOnWakeSent = false;
            emit radioActionCompleted(QStringLiteral("Power on"), false, why);
        }
        emit errorOccurred(why);
        return;
    }
    // Custom Hamlib configuration can redirect the serial endpoint or
    // control modem lines. Leave that endpoint exclusively to Hamlib.
    if (serialTransport && !m_baudRate && !m_coldStartPowerOnPending && d->serialOverrides.isEmpty()
        && probeAllowed(this, settings)) {
        const QString port = normalizeDevicePath(m_serialPort);
        auto const rates = settings.rates(effectiveBaudRate());
        // An existing DecoPort multiplexer can retain its lease across CAT
        // restarts. Let the normal sharing/reservation path handle that case.
        if (rates.size() > 1 && decodium::ports::SerialPortRegistry::ownerForPort(port).isEmpty()) {
            m_catPortLease = decodium::ports::SerialPortRegistry::acquire(
                {port}, tr("CAT speed check (%1)").arg(m_rigName));
            if (!m_catPortLease.isValid()) {
                scheduleTransientReconnect(tr("CAT port is busy"));
                return;
            }
            const auto revision = m_catConfigurationRevision;
            const auto serial = m_transientCatReconnectSerial;
            d->probe = new decodium::cat::BaudProbe(this, settings, m_civAddress, rates,
                [this, revision, serial](int rate, QString const& error) {
                    d->probe = nullptr;
                    m_catPortLease.release();
                    if (revision != m_catConfigurationRevision || serial != m_transientCatReconnectSerial)
                        return;
                    if (rate <= 0) {
                        setConnecting(false);
                        if (revision != m_catConfigurationRevision || serial != m_transientCatReconnectSerial)
                            return;
                        if (m_transientCatRetryCount > 0)
                            scheduleTransientReconnect(error);
                        else
                            emit errorOccurred(error);
                        return;
                    }
                    d->probeRate = rate;
                    emit serialDefaultsChanged();
                    if (revision == m_catConfigurationRevision && serial == m_transientCatReconnectSerial)
                        startRigSession();
                });
            setConnecting(true);
            emit statusUpdate(tr("Checking CAT speed on %1 for %2…").arg(port, m_rigName));
            if (d->probe && revision == m_catConfigurationRevision)
                d->probe->start(port, forceDtrAvailable(), forceRtsAvailable());
            return;
        }
    }
    startRigSession();
}

void DecodiumTransceiverManager::startRigSession()
{
    auto const serial = m_transientCatReconnectSerial;
    auto const revision = m_catConfigurationRevision;
    auto const params = buildParams(this, m_coldStartPowerOnPending && !m_coldStartPowerOnWakeSent);
    d->waitingForShare = std::make_unique<TransceiverFactory::ParameterPack>(params);
    setConnecting(true);
    emit statusUpdate("Connessione a " + m_rigName + "…");
    if (serial != m_transientCatReconnectSerial || revision != m_catConfigurationRevision) return;
    if (!m_catLineRedirect || m_portType.trimmed().toLower() != QStringLiteral("serial")
        || isHamRadioDeluxeRig(m_rigName)) {
        openRigSession({}, {});
        return;
    }

    DecoPortLineSettings line;
    line.baud = params.baud;
    line.dataBits = params.data_bits == TransceiverFactory::seven_data_bits ? 7
                  : params.data_bits == TransceiverFactory::eight_data_bits ? 8 : 0;
    line.stopBits = params.stop_bits == TransceiverFactory::one_stop_bit ? 1
                  : params.stop_bits == TransceiverFactory::two_stop_bits ? 2 : 0;
    line.handshake = params.handshake == TransceiverFactory::handshake_none ? QStringLiteral("none")
                   : params.handshake == TransceiverFactory::handshake_XonXoff ? QStringLiteral("xonxoff")
                   : params.handshake == TransceiverFactory::handshake_hardware ? QStringLiteral("hardware")
                   : QString();
    line.dtr = params.force_dtr ? (params.dtr_high ? 1 : 0) : -1;
    line.rts = params.force_rts ? (params.rts_high ? 1 : 0) : -1;
    bool const pttOnCatLines =
        (params.ptt_type == TransceiverFactory::PTT_method_DTR
         || params.ptt_type == TransceiverFactory::PTT_method_RTS)
        && pttPortSharesCatPort(params.serial_port, params.ptt_port);
    // A redirect may complete inline when sharing is off. While it is
    // pending Cancel must not wait for a driver or start a second worker.
    m_catLineRedirect(params.serial_port, params.rig_name, line, pttOnCatLines,
        [self = QPointer<DecodiumTransceiverManager>(this), serial, revision]
        (const QString& address, const QString& why) {
            if (!self || !self->d->waitingForShare || serial != self->m_transientCatReconnectSerial
                || revision != self->m_catConfigurationRevision) return;
            self->openRigSession(address, why);
        });
}

void DecodiumTransceiverManager::openRigSession(const QString& shared, const QString& why)
{
    auto pending = std::move(d->waitingForShare);
    auto& params = *pending;
    const QString lowerPortType = m_portType.trimmed().toLower();
    auto const resetOnFailure = qScopeGuard([this] {
        if (!d->transceiver && !d->probe && !d->portCheck && !d->waitingForShare)
            setConnecting(false);
    });

    auto* thread = new QThread();
    d->xcvThread = thread;
    Transceiver* xcv = nullptr;
    bool const catLineShared = !shared.isEmpty();
    quint64 const attemptConfigurationRevision = m_catConfigurationRevision;
    m_catConfigurationReconnectPending = false;
    try {
        if (catLineShared) {
            qInfo().noquote() << "[CATDBG] CAT shared in the radio's own protocol:"
                              << params.serial_port << "held by DecoPort, Hamlib via" << shared;
            params.serial_port = shared;
        } else if (!why.isEmpty()) {
            qInfo().noquote() << "[CATDBG]" << why;
            emit statusUpdate(why);
        }

        // Hamlib opens the CAT endpoint on its own worker thread.  Reserve the
        // physical endpoints before creating that worker, otherwise CW and
        // CAT can both pass their independent preflight checks and race in
        // rig_open()/QSerialPort::open().  Native DecoPort sharing already
        // owns the physical CAT line through DecoPortSerialLine; only reserve
        // the remaining separate PTT line in that case.
        const bool serialTransport = lowerPortType == QStringLiteral("serial");
        QStringList portsToReserve;
        if (serialTransport && !catLineShared)
            portsToReserve << params.serial_port;
        const bool separatePtt =
            (params.ptt_type == TransceiverFactory::PTT_method_DTR
             || params.ptt_type == TransceiverFactory::PTT_method_RTS)
            && !pttPortSharesCatPort(params.serial_port, params.ptt_port);
        // A network/TCI CAT backend may still key a local physical serial
        // PTT line.  Its lease is independent from the CAT transport and
        // must be acquired before the worker opens it.
        if (separatePtt
            && !params.ptt_port.trimmed().isEmpty()
            && params.ptt_port.compare(QStringLiteral("None"), Qt::CaseInsensitive) != 0)
            portsToReserve << params.ptt_port;
        if (!portsToReserve.isEmpty()) {
            QString conflictPort;
            QString conflictOwner;
            m_catPortLease = decodium::ports::SerialPortRegistry::acquire(
                portsToReserve, QStringLiteral("Hamlib CAT (%1)").arg(params.rig_name),
                &conflictPort, &conflictOwner);
            if (!m_catPortLease.isValid()) {
                const QString reason = tr("Serial port %1 is already reserved inside Decodium by %2.")
                    .arg(conflictPort.isEmpty() ? portsToReserve.first() : conflictPort,
                         conflictOwner.isEmpty() ? tr("another component") : conflictOwner);
                qWarning().noquote() << "[CATDBG] CAT serial reservation denied"
                                     << "ports=" << portsToReserve << "reason=" << reason;
                if (m_catLineRelease)
                    m_catLineRelease();
                // A Decodium-owned conflict is transient: CAT/DecoPort/CW
                // may be finishing its close path.  Keep the CAT request
                // queued so the first owner can release the lease cleanly;
                // only the bounded scheduler emits a terminal error.
                emit statusUpdate(tr("CAT attende la porta %1, attualmente posseduta da %2.")
                                  .arg(conflictPort, conflictOwner));
                if (!conflictOwner.isEmpty()) {
                    scheduleTransientReconnect(reason);
                } else {
                    emit errorOccurred(QStringLiteral("CAT failure: ") + reason);
                    if (params.auto_power_on) {
                        m_coldStartPowerOnPending = false;
                        m_coldStartPowerOnWakeSent = false;
                        emit radioActionCompleted(QStringLiteral("Power on"), false, reason);
                    }
                }
                delete thread;
                d->xcvThread = nullptr;
                return;
            }
        }
        if (params.auto_power_on) {
            // Mark it before handing the object to the worker: if the command
            // resets the USB bridge, the recovery connection must wait for
            // the original endpoint rather than repeat the power command.
            m_coldStartPowerOnWakeSent = true;
        }
        qInfo().noquote()
            << "[CATDBG] Connect attempt"
            << "rig=" << params.rig_name
            << "portType=" << m_portType
            << "activeTransport=" << activeCatTransport(params.rig_name, m_portType,
                                                        params.serial_port, params.network_port,
                                                        params.tci_port)
            << "serial=" << params.serial_port
            << "network=" << params.network_port
            << "tci=" << params.tci_port
            << "baud=" << params.baud
            << "dataBits=" << dataBitsName(params.data_bits)
            << "stopBits=" << stopBitsName(params.stop_bits)
            << "handshake=" << handshakeName(params.handshake)
            << "ptt=" << pttMethodName(params.ptt_type)
            << "pttPort=" << params.ptt_port
            << "split=" << splitModeName(params.split_mode)
            << "catKeepAlive=" << params.cat_keep_alive
            << "autoPowerOn=" << params.auto_power_on
            << "configRevision=" << attemptConfigurationRevision
            << "poll=" << (params.poll_interval & 0xffff);
        auto uptr = d->factory.create(params, thread);
        xcv = uptr.release();          // trasferisce ownership al thread (via deleteLater)
    } catch (std::exception const& e) {
        qWarning().noquote()
            << "[CATDBG] Connect create failed"
            << "rig=" << m_rigName
            << "portType=" << m_portType
            << "serial=" << m_serialPort
            << "network=" << m_networkPort
            << "tci=" << m_tciPort
            << "reason=" << e.what();
        if (params.auto_power_on) {
            m_coldStartPowerOnPending = false;
            m_coldStartPowerOnWakeSent = false;
            emit radioActionCompleted(QStringLiteral("Power on"), false,
                                      tr("Could not prepare the CAT power-on request: %1")
                                      .arg(QString::fromLocal8Bit(e.what())));
        }
        emit errorOccurred(QString("Errore creazione transceiver: %1").arg(e.what()));
        m_catPortLease.release();
        if (catLineShared && m_catLineRelease)
            m_catLineRelease();
        delete thread;
        d->xcvThread = nullptr;
        return;
    } catch (...) {
        qWarning().noquote()
            << "[CATDBG] Connect create failed"
            << "rig=" << m_rigName
            << "portType=" << m_portType
            << "serial=" << m_serialPort
            << "network=" << m_networkPort
            << "tci=" << m_tciPort
            << "reason=unknown";
        if (params.auto_power_on) {
            m_coldStartPowerOnPending = false;
            m_coldStartPowerOnWakeSent = false;
            emit radioActionCompleted(QStringLiteral("Power on"), false,
                                      tr("Could not prepare the CAT power-on request"));
        }
        emit errorOccurred("Errore sconosciuto durante la creazione del transceiver");
        m_catPortLease.release();
        if (catLineShared && m_catLineRelease)
            m_catLineRelease();
        delete thread;
        d->xcvThread = nullptr;
        return;
    }

    d->transceiver = xcv;
    // Query static Hamlib model capabilities before the worker starts. The
    // QML-facing values become visible only after the session is online, so a
    // failed connection can never advertise an unavailable control.
    setCatCapabilities(xcv->supports_atu_control(), xcv->supports_power_control());
    d->desired = Transceiver::TransceiverState {};
    d->desired.online(true);
    setConnecting(true);
    d->pendingPttOnSequence = 0;
    d->awaitingNetRx = false;
    d->netRigPtt = params.ptt_type == TransceiverFactory::PTT_method_CAT
        && params.rig_name.contains(QStringLiteral("rigctl"), Qt::CaseInsensitive)
        && lowerPortType == QStringLiteral("network");
    m_startupPttBlocked = true;
    // A slow rig may still be starting at five seconds. Never miss the
    // release permanently, and never let an old timer unlock a new rig.
    QTimer::singleShot(5000, this, [this, worker = QPointer<Transceiver>(xcv)]() {
        if (worker && d->transceiver == worker) {
            m_startupPttBlocked = false;
            qInfo().noquote() << "[CATDBG] CAT startup PTT guard released";
        }
    });

    if (isHamRadioDeluxeRig(params.rig_name)) {
        QString const shownReason = sanitizeHamlibFailure(
            QStringLiteral("Ham Radio Deluxe retries exhausted sending command \"get id\""));
        qInfo().noquote()
            << "[CATDBG] HRD startup watchdog armed"
            << "timeoutMs=" << kHrdStartupWatchdogMs
            << "network=" << m_networkPort
            << "initialProbe=get id";
        QTimer::singleShot(kHrdStartupWatchdogMs, this, [this, xcv, thread, shownReason]() {
            abortConnectingRigAfterTimeout(xcv, thread, shownReason);
        });
    }

    // Il transceiver è "ripe for destruction" quando emette finished().
    connect(xcv, &Transceiver::finished,
            xcv, &QObject::deleteLater,
            Qt::QueuedConnection);

    // Quando il transceiver ha terminato il suo shutdown, fai terminare
    // anche il relativo event loop; il QThread verrà poi ripulito solo
    // dopo il vero QThread::finished.
    connect(xcv, &Transceiver::finished,
            thread, &QThread::quit,
            Qt::QueuedConnection);

    // Cleanup automatico: il QThread viene eliminato solo quando è davvero
    // terminato, evitando di distruggerlo mentre il worker è ancora attivo.
    connect(thread, &QThread::finished, xcv, &QObject::deleteLater);
    connect(thread, &QThread::finished, this,
            [this, thread, xcv, attemptConfigurationRevision]() {
                bool const staleConfiguration = m_catConfigurationReconnectPending
                    && attemptConfigurationRevision != m_catConfigurationRevision;
                bool const reconnect = m_reconnectAfterDisconnect || staleConfiguration;
                m_reconnectAfterDisconnect = false;
                if (d->xcvThread == thread)
                    d->xcvThread = nullptr;
                if (d->transceiver == xcv)
                    d->transceiver = nullptr;
                d->desired = Transceiver::TransceiverState {};
                m_disconnectInProgress = false;
                setConnecting(false);
                thread->deleteLater();
                if (m_connected) {
                    m_connected = false;
                    setAtuState(false, false);
                    emit connectedChanged();
                    emit catCapabilitiesChanged();
                }
                updateTelemetry(0.0, 0.0);
                // Release the process-local lease only after the worker's
                // finished signal has guaranteed that rig_close() completed.
                m_catPortLease.release();
                if (reconnect) {
                    QTimer::singleShot(0, this, [this, serial = m_transientCatReconnectSerial]() {
                        if (serial == m_transientCatReconnectSerial && !d->transceiver && !d->xcvThread) {
                            connectRig();
                        }
                    });
                } else if (m_catLineRelease) {
                    // Il CAT e' chiuso davvero: la seriale tenuta dal
                    // multiplexer della condivisione torna libera.
                    m_catLineRelease();
                }
            },
            Qt::QueuedConnection);

    // Aggiornamenti di stato dal rig → main thread
    connect(xcv, &Transceiver::update,
            this,
            [this, xcv, attemptConfigurationRevision, baud = params.baud, recorded = false]
            (Transceiver::TransceiverState const& state, unsigned sequence) mutable {
                if (d->transceiver != xcv || m_disconnectInProgress) {
                    return;
                }
                if (attemptConfigurationRevision != m_catConfigurationRevision) {
                    qInfo().noquote()
                        << "[CATDBG] Ignoring stale CAT session update"
                        << "attemptRevision=" << attemptConfigurationRevision
                        << "currentRevision=" << m_catConfigurationRevision;
                    if (!m_disconnectInProgress)
                        disconnectRigInternal(true);
                    return;
                }
                // Transceiver::update carries the sequence of the most recent
                // state transaction processed by the CAT worker.  A queued
                // report can cross a newer GUI request in transit (typically
                // the initial CW snapshot crossing the first DATA-U request).
                // Keep the telemetry, but never copy the crossed report
                // over newer commands or use it to acknowledge PTT.
                unsigned const latestRequestedSequence =
                    d->seqNum.load(std::memory_order_acquire);
                bool const crossedInTransit = sequence < latestRequestedSequence;
                if (!crossedInTransit) {
                    auto const requestedAudio = d->desired.audio();
                    auto const requestedPeriod = d->desired.period();
                    auto const requestedBlocksize = d->desired.blocksize();
                    auto const requestedTxAudio = d->desired.tx_audio();
                    auto const requestedTune = d->desired.tune();
                    auto const requestedQuick = d->desired.quick();
                    auto const requestedJtMode = d->desired.jtmode();
                    auto const requestedSymbolsLength = d->desired.symbolslength();
                    auto const requestedFramesPerSymbol = d->desired.framespersymbol();
                    auto const requestedTrFrequency = d->desired.trfrequency();
                    auto const requestedToneSpacing = d->desired.tonespacing();
                    auto const requestedSynchronize = d->desired.synchronize();
                    auto const requestedFastMode = d->desired.fastmode();
                    auto const requestedDbSnr = d->desired.dbsnr();
                    auto const requestedTrPeriod = d->desired.trperiod();
                    d->desired = state;
                    if (d->cwModeActive) {
                        d->desired.tx_frequency(0);
                        d->desired.split(false);
                    }
                    // Telemetry from a radio which has not released yet
                    // must not turn a later unrelated write into an ON.
                    if (d->awaitingNetRx) d->desired.ptt(false);
                    d->desired.audio(requestedAudio);
                    d->desired.period(requestedPeriod);
                    d->desired.blocksize(requestedBlocksize);
                    d->desired.tx_audio(requestedTxAudio);
                    d->desired.tune(requestedTune);
                    d->desired.quick(requestedQuick);
                    d->desired.jtmode(requestedJtMode);
                    d->desired.symbolslength(requestedSymbolsLength);
                    d->desired.framespersymbol(requestedFramesPerSymbol);
                    d->desired.trfrequency(requestedTrFrequency);
                    d->desired.tonespacing(requestedToneSpacing);
                    d->desired.synchronize(requestedSynchronize);
                    d->desired.fastmode(requestedFastMode);
                    d->desired.dbsnr(requestedDbSnr);
                    d->desired.trperiod(requestedTrPeriod);
                } else {
                    qInfo().noquote()
                        << "[CATDBG] Crossed CAT update kept for telemetry; desired state preserved"
                        << "reportedSeq=" << sequence
                        << "latestRequestedSeq=" << latestRequestedSequence
                        << "reportedMode=" << modeStr(state.mode())
                        << "desiredMode=" << modeStr(d->desired.mode());
                }
                double  freq = static_cast<double>(state.frequency());
                double  txf  = static_cast<double>(state.tx_frequency());
                QString mode = modeStr(state.mode());
                bool    ptt  = state.ptt();
                bool    spl  = state.split();
                bool    onl  = state.online();

                if (onl && !recorded && freq > 0 && std::isfinite(freq)) {
                    rememberSerialSettings(baud);
                    recorded = true;
                }
                bool const connectionStateChanged = m_connected != onl;
                bool const becameOnline = connectionStateChanged && onl;
                if (connectionStateChanged) {
                    setConnecting(false);
                    m_connected = onl;
                    setAtuState(false, false);
                    emit connectedChanged();
                    emit catCapabilitiesChanged();
                    emit statusUpdate(onl ? ("Connesso: " + m_rigName) : "Disconnesso");
                    if (onl) {
                        m_transientCatRetryCount = 0;
                        m_transientCatReconnectPending = false;
                    }
                    if (onl && m_audioAutoStart)
                        emit audioAutoStartChanged();
                }
                if (becameOnline) {
                    // NET rigctl discovers its effective capabilities while
                    // rig_open() reads the peer's dump_state.  The earlier
                    // construction-time snapshot is therefore too soon for
                    // functions such as TUNER, even when DecoDXLog exposes
                    // them. Re-read on the CAT worker after the first online
                    // state; direct Hamlib backends simply return the same
                    // static values.
                    QPointer<DecodiumTransceiverManager> owner(this);
                    QPointer<Transceiver> capabilityXcv(xcv);
                    QMetaObject::invokeMethod(xcv, [owner, capabilityXcv]() {
                        bool const atu = capabilityXcv && capabilityXcv->supports_atu_control();
                        bool const power = capabilityXcv && capabilityXcv->supports_power_control();
                        if (owner) QMetaObject::invokeMethod(owner, [owner, capabilityXcv, atu, power]() {
                            if (owner && owner->m_connected
                                && owner->d->transceiver == capabilityXcv) {
                                owner->setCatCapabilities(atu, power);
                            }
                        }, Qt::QueuedConnection);
                    }, Qt::QueuedConnection);
                }
                if (onl && m_coldStartPowerOnPending) {
                    m_coldStartPowerOnPending = false;
                    m_coldStartPowerOnWakeSent = false;
                    qInfo().noquote()
                        << "[CATDBG] Explicit cold-start Power On completed"
                        << "rig=" << m_rigName;
                    emit radioActionCompleted(QStringLiteral("Power on"), true, {});
                }
                // A crossed Fake It dial echo can trigger a split write, which
                // would release the PTT requested by the newer transaction.
                bool const staleSplit = !d->cwModeActive && crossedInTransit && onl && !becameOnline
                    && m_splitMode.compare(QStringLiteral("emulate"), Qt::CaseInsensitive) == 0;
                if (!staleSplit && freq > 0 && m_frequency != freq) {
                    double const previousFrequency = m_frequency;
                    m_frequency = freq;
                    qInfo().noquote()
                        << "[CATDBG] Rig frequency update"
                        << "oldHz=" << QString::number(previousFrequency, 'f', 0)
                        << "newHz=" << QString::number(freq, 'f', 0)
                        << "mode=" << mode
                        << "split=" << spl
                        << "ptt=" << ptt;
                    emit frequencyChanged();
                }
                if (d->cwModeActive && !spl) txf = 0;
                if (!staleSplit && (txf > 0 || d->cwModeActive) && m_txFrequency != txf) {
                    m_txFrequency = txf;
                    emit txFrequencyChanged();
                }
                if (!staleSplit && m_mode != mode) { m_mode = mode; emit modeChanged(); }
                // The worker forces an update after set(). Only the latest
                // transaction can acknowledge an ON, even if an old ON was
                // cached while a previous OFF was still in flight.
                if (sequence == d->seqNum.load(std::memory_order_acquire) || !onl) {
                    if (onl && d->awaitingNetRx) {
                        if (!ptt) d->awaitingNetRx = false;
                        else if (m_pttActive)
                            emit statusUpdate(tr("CAT release unconfirmed. Check whether the radio is still transmitting."));
                    }
                    bool const pending = d->pendingPttOnSequence && d->pendingPttOnSequence == sequence;
                    bool const acknowledgement = pending && ptt && onl;
                    bool const rejected = pending && !ptt && onl && d->netRigPtt;
                    d->pendingPttOnSequence = 0;
                    if (m_pttActive != ptt || acknowledgement) {
                        m_pttActive = ptt;
                        emit pttActiveChanged();
                    }
                    if (rejected) {
                        qWarning().noquote() << "[TX-TL] cat_ptt_unconfirmed seq=" << sequence;
                        emit pttOnRejected();
                        // The bridge normally releases synchronously. A
                        // standalone client must also undo the Fake It QSY.
                        if (d->transceiver == xcv && d->seqNum.load() == sequence
                            && m_splitMode.compare(QStringLiteral("emulate"), Qt::CaseInsensitive) == 0)
                            setRigPtt(false);
                    }
                }
                if (!staleSplit && m_split != spl) { m_split = spl; emit splitChanged(); }
                updateTelemetry(static_cast<double>(state.power()) / 1000.0,
                                static_cast<double>(state.swr()) / 100.0,
                                static_cast<double>(state.alc()),
                                state.alc_valid());
                // S-meter: arriva dallo stesso stato, ma non passa da
                // updateTelemetry perche' non e' telemetria di trasmissione —
                // vive nell'altra meta' del ciclo, quella in cui si ascolta.
                if (state.level_valid() != m_strengthValid
                    || (state.level_valid() && state.level() != m_strengthDb)) {
                    m_strengthValid = state.level_valid();
                    m_strengthDb = state.level();
                    emit strengthChanged();
                }
                // 1.0.581 — strumenti del finale. Un solo segnale per tutti e
                // quattro: cambiano insieme, arrivano insieme, e quattro
                // segnali separati vorrebbero dire quattro giri di binding in
                // QML per un dato che e' uno solo.
                {
                    double const vd = state.vd() / 100.0;
                    double const id = state.id() / 100.0;
                    double const tp = state.pa_temp() / 10.0;
                    double const cp = state.comp() / 10.0;
                    double const pk = state.rfpower() / 10.0;   // millesimi -> percento
                    bool const cambiato =
                        m_drainVoltageValid  != state.vd_valid()
                        || m_drainCurrentValid  != state.id_valid()
                        || m_paTemperatureValid != state.pa_temp_valid()
                        || m_compressionValid   != state.comp_valid()
                        || (state.vd_valid()      && m_drainVoltage  != vd)
                        || (state.id_valid()      && m_drainCurrent  != id)
                        || (state.pa_temp_valid() && m_paTemperature != tp)
                        || (state.comp_valid()    && m_compressionDb != cp)
                        || m_powerSettingValid  != state.rfpower_valid()
                        || (state.rfpower_valid() && m_powerSettingPct != pk);
                    if (cambiato) {
                        m_drainVoltageValid  = state.vd_valid();
                        m_drainCurrentValid  = state.id_valid();
                        m_paTemperatureValid = state.pa_temp_valid();
                        m_compressionValid   = state.comp_valid();
                        m_drainVoltage  = vd;
                        m_drainCurrent  = id;
                        m_paTemperature = tp;
                        m_compressionDb = cp;
                        m_powerSettingValid = state.rfpower_valid();
                        m_powerSettingPct = pk;
                        emit paMetersChanged();
                    }
                }
            },
            Qt::QueuedConnection);

    // Errori dal rig
    QString const attemptRig = params.rig_name;
    QString const attemptPortType = m_portType;
    QString const attemptSerial = params.serial_port;
    QString const attemptNetwork = params.network_port;
    QString const attemptTci = params.tci_port;
    int const attemptBaud = params.baud;
    QString const attemptHandshake = handshakeName(params.handshake);
    QString const attemptPtt = pttMethodName(params.ptt_type);
    QString const attemptPttPort = params.ptt_port;
    bool const attemptAutoPowerOn = params.auto_power_on;
    connect(xcv, &Transceiver::failure,
            this,
            [this, attemptRig, attemptPortType, attemptSerial, attemptNetwork, attemptTci,
             session = m_transientCatReconnectSerial,
             attemptBaud, attemptHandshake, attemptPtt, attemptPttPort,
             attemptAutoPowerOn, attemptConfigurationRevision](QString const& reason) {
                if (m_disconnectInProgress || session != m_transientCatReconnectSerial)
                    return;
                if (attemptConfigurationRevision != m_catConfigurationRevision) {
                    qInfo().noquote()
                        << "[CATDBG] Ignoring stale CAT session failure"
                        << "attemptRevision=" << attemptConfigurationRevision
                        << "currentRevision=" << m_catConfigurationRevision;
                    if (!m_disconnectInProgress)
                        disconnectRigInternal(true);
                    return;
                }
                bool const wasConnected = m_connected;
                bool const startupAttempt = m_connecting && !wasConnected;
                setConnecting(false);
                d->desired.online(false);
                bool const recovering = m_transientCatRetryCount > 0;
                QString const shownReason = sanitizeHamlibFailure(reason);
                QString const lowerReason = reason.toLower();
                bool const pttCommandFailure = lowerReason.contains(QStringLiteral("set_ptt"))
                    || lowerReason.contains(QStringLiteral("rig_set_ptt"))
                    || lowerReason.contains(QStringLiteral("icom_set_ptt"));
                qWarning().noquote()
                    << (startupAttempt ? "[CATDBG] Connect failed" : "[CATDBG] CAT failure")
                    << "rig=" << attemptRig
                    << "portType=" << attemptPortType
                    << "serial=" << attemptSerial
                    << "network=" << attemptNetwork
                    << "tci=" << attemptTci
                    << "baud=" << attemptBaud
                    << "handshake=" << attemptHandshake
                    << "ptt=" << attemptPtt
                    << "pttPort=" << attemptPttPort
                    << "autoPowerOn=" << attemptAutoPowerOn
                    << "raw=" << reason
                    << "shown=" << shownReason;
                bool const wakeUpReconnect = startupAttempt
                    && m_coldStartPowerOnPending
                    && m_coldStartPowerOnWakeSent
                    && (attemptAutoPowerOn
                        || isSerialPortMissingFailure(reason)
                        || isTransientCatIoFailure(reason));
                if (wakeUpReconnect) {
                    emit statusUpdate(tr("CAT wake-up sent; waiting for %1 to return (%2/5)…")
                                      .arg(attemptSerial,
                                           QString::number(m_transientCatRetryCount + 1)));
                    scheduleTransientReconnect(reason);
                } else if (attemptAutoPowerOn && startupAttempt) {
                    m_coldStartPowerOnPending = false;
                    m_coldStartPowerOnWakeSent = false;
                    QString const powerOnReason = tr(
                        "No reply arrived from the selected CAT port while sending the explicit "
                        "power-on wake-up. Check the selected CAT port and its serial settings. "
                        "If the radio's USB/serial interface disappears while it is off, it cannot "
                        "be switched on through that interface.");
                    emit radioActionCompleted(QStringLiteral("Power on"), false, powerOnReason);
                    emit errorOccurred(QStringLiteral("CAT failure: ") + powerOnReason);
                } else if (startupAttempt && isSerialPortMissingFailure(reason)) {
                    emit statusUpdate(shownReason);
                    scheduleTransientReconnect(reason);
                } else if (startupAttempt && isTransientCatIoFailure(reason)) {
                    emit statusUpdate(QStringLiteral("CAT non connesso: ") + shownReason);
                } else if ((wasConnected || recovering) && isTransientCatIoFailure(reason)
                           && !pttCommandFailure) {
                    scheduleTransientReconnect(reason);
                } else {
                    emit errorOccurred("CAT failure: " + shownReason);
                }
                if (m_connected) {
                    m_connected = false;
                    setAtuState(false, false);
                    emit connectedChanged();
                    emit catCapabilitiesChanged();
                }
                updateTelemetry(0.0, 0.0);
            },
            Qt::QueuedConnection);
    connect(xcv, &Transceiver::tciPcmSamplesReady,
            this, &DecodiumTransceiverManager::tciPcmSamplesProduced,
            Qt::DirectConnection);
    connect(xcv, &Transceiver::tciPcmSamplesReady,
            this, &DecodiumTransceiverManager::tciPcmSamplesReady,
            Qt::QueuedConnection);
    connect(xcv, &Transceiver::tci_mod_active,
            this, &DecodiumTransceiverManager::tciModActiveChanged,
            Qt::QueuedConnection);

    thread->start();

    // Avvia il transceiver sul suo thread tramite lambda (no Q_ARG / metatype)
    unsigned seq = ++(d->seqNum);
    QMetaObject::invokeMethod(xcv, [xcv, seq, cw = d->cwModeActive]() {
        xcv->set_cw_mode_active(cw);
        xcv->start(seq);
    }, Qt::QueuedConnection);
}

// ── disconnectRig ─────────────────────────────────────────────────────────
void DecodiumTransceiverManager::disconnectRig()
{
    // A manual disconnect cancels a requested cold-start wake-up. An internal
    // reconnect keeps it intact so the queued replacement connection can use
    // the user's explicit Power On intent.
    m_coldStartPowerOnPending = false;
    m_coldStartPowerOnWakeSent = false;
    m_catConfigurationReconnectPending = false;
    disconnectRigInternal(false);
}

void DecodiumTransceiverManager::disconnectRigInternal(bool reconnectAfterDisconnect)
{
    ++*d->pttGeneration;
    ++*d->morseGeneration;
    emit morseStopRequested();
    // La sessione si chiude: lo stato "spenta via CAT" non vale per la prossima.
    m_radioPoweredOffByUser = false;
    ++m_transientCatReconnectSerial;
    d->portCheck = nullptr; // a pending passive check can finish without opening the rig
    if (d->waitingForShare) {
        d->waitingForShare.reset();
        if (m_catLineRelease) m_catLineRelease();
    }
    m_transientCatReconnectPending = false;
    m_reconnectAfterDisconnect = reconnectAfterDisconnect;

    if (!reconnectAfterDisconnect)
        m_transientCatRetryCount = 0;

    // A public disconnect cancels a queued reconnect.  An internal reconnect
    // request leaves it armed so the thread-finished callback can start the
    // next session only after the old serial handle has really been closed.
    if (m_disconnectInProgress) {
        return;
    }

    if (d->probe) {
        d->probe->cancel();
        d->probe = nullptr;
        m_catPortLease.release();
    }
    setConnecting(false);
    if (!d->transceiver && !d->xcvThread) {
        m_disconnectInProgress = false;
        if (m_reconnectAfterDisconnect) {
            m_reconnectAfterDisconnect = false;
            QTimer::singleShot(0, this, [this, serial = m_transientCatReconnectSerial]() {
                if (serial == m_transientCatReconnectSerial && !m_connected && !m_connecting)
                    connectRig();
            });
        }
        return;
    }

    auto* xcv    = d->transceiver.data();
    auto* thread = d->xcvThread.data();
    m_disconnectInProgress = true;

    // Keep both pointers valid until QThread::finished().  They are the
    // ownership/serialisation guard: clearing them here used to let a second
    // connectRig() call Hamlib rig_open while the old rig_close was still
    // running on the worker thread.
    d->desired = Transceiver::TransceiverState {};

    // Richiedi lo stop sul thread del rig: xcv->stop() deve completare il
    // cleanup Hamlib (PTT off, split reset, rig_close) prima che il thread
    // termini e che la riconnessione venga accodata.
    if (!thread || !thread->isRunning()) {
        if (xcv) {
            xcv->stop();
            xcv->deleteLater();
        }
        d->transceiver = nullptr;
        d->xcvThread = nullptr;
        if (thread) {
            thread->deleteLater();
        }
        m_disconnectInProgress = false;
        bool const reconnect = m_reconnectAfterDisconnect;
        m_reconnectAfterDisconnect = false;
        m_catPortLease.release();
        if (reconnect) {
            QTimer::singleShot(0, this, [this, serial = m_transientCatReconnectSerial]() {
                if (serial == m_transientCatReconnectSerial && !m_connected && !m_connecting)
                    connectRig();
            });
        } else if (m_catLineRelease) {
            m_catLineRelease();
        }
    } else {
        if (xcv) {
            QMetaObject::invokeMethod(xcv, [xcv, thread]() {
                xcv->stop();
                thread->quit();
            }, Qt::QueuedConnection);
        } else {
            thread->quit();
        }

        // Do not block the GUI thread waiting for Hamlib.  If a backend is
        // stuck in I/O, terminate only after the graceful close window; the
        // QThread::finished callback still gates the subsequent connect.
        QPointer<QThread> watchedThread(thread);
        QTimer::singleShot(2500, this, [this, watchedThread]() {
            if (!watchedThread || !watchedThread->isRunning()
                || d->xcvThread != watchedThread) {
                return;
            }
            qWarning().noquote()
                << "[CATDBG] Rig disconnect: graceful stop timed out, terminating thread";
            watchedThread->requestInterruption();
            watchedThread->quit();
            // Non si termina il thread: terminato a meta' lavoro, rig_close() non
            // gira mai e la COM resta aperta, cosi' il Power on successivo la trova
            // occupata. Il thread finisce da solo quando scade il timeout della
            // seriale; la riconnessione aspetta comunque il segnale finished().
        });
    }

    if (m_connected) {
        m_connected = false;
        setAtuState(false, false);
        emit connectedChanged();
        emit catCapabilitiesChanged();
    }
    updateTelemetry(0.0, 0.0);
    emit statusUpdate("Disconnesso dal transceiver");
}

void DecodiumTransceiverManager::restartTransientCatConnectionNonBlocking()
{
    if (!m_transientCatReconnectPending) {
        return;
    }

    m_transientCatReconnectPending = false;
    disconnectRigInternal(true);
}

void DecodiumTransceiverManager::scheduleTransientReconnect(const QString& reason)
{
    if (m_transientCatReconnectPending) {
        return;
    }

    static constexpr int maxRetries = 5;
    if (m_transientCatRetryCount >= maxRetries) {
        m_transientCatRetryCount = 0;
        if (m_coldStartPowerOnPending) {
            m_coldStartPowerOnPending = false;
            m_coldStartPowerOnWakeSent = false;
            QString const message = tr(
                "The configured CAT port did not return after the radio power was restored. "
                "Check that the radio supply is on and select its actual CAT port.");
            emit radioActionCompleted(QStringLiteral("Power on"), false, message);
            emit errorOccurred(QStringLiteral("CAT failure: ") + message);
            return;
        }
        emit errorOccurred(QStringLiteral("CAT failure: ") + sanitizeHamlibFailure(reason));
        return;
    }

    ++m_transientCatRetryCount;
    m_transientCatReconnectPending = true;
    // Polling now absorbs short USB/serial timeout bursts. If the backend still
    // reaches this path, give the rig/driver time to settle before reopening the
    // serial session; immediate reconnects can rewrite fake-split state and make
    // the operator hear CAT activity on the radio.
    int const delayMs = qMin(30000, 5000 * m_transientCatRetryCount);
    emit statusUpdate(tr("CAT interrotto, riconnessione automatica (%1/%2)...")
                          .arg(m_transientCatRetryCount)
                          .arg(maxRetries));

    QTimer::singleShot(delayMs, this, [this, serial = m_transientCatReconnectSerial]() {
        if (serial == m_transientCatReconnectSerial)
            restartTransientCatConnectionNonBlocking();
    });
}

void DecodiumTransceiverManager::updateTelemetry(double powerWatts, double swr, double alc, bool alcValid)
{
    if (m_powerWatts != powerWatts) {
        m_powerWatts = powerWatts;
        emit powerWattsChanged();
    }
    if (m_swr != swr) {
        m_swr = swr;
        emit swrChanged();
    }
    if (m_alc != alc || m_alcValid != alcValid) {  // 1.0.323 — ALC meter
        m_alc = alc;
        m_alcValid = alcValid;
        emit alcChanged();
    }
}

// ── sendState: invia TransceiverState al rig sul suo thread ───────────────
// Chiamato solo dal main thread → nessuna race condition su desired
static void sendState(DecodiumTransceiverManagerPrivate* d, char const* context = nullptr,
                      bool pttCommand = false, int onValidMs = -1, int offAfterMs = -1,
                      DecodiumTransceiverManager* owner = nullptr)
{
    if (!d->transceiver) return;
    auto* xcv = d->transceiver.data();
    auto st = d->desired;
    unsigned const seq = ++d->seqNum;
    auto const generation = d->pttGeneration;
    auto const watchdogState = d->watchdogState;
    if (!st.ptt()) {
        ++*generation;
        if (d->netRigPtt && pttCommand) d->awaitingNetRx = true;
        d->pendingPttOnSequence = 0;
    } else if (pttCommand || d->pendingPttOnSequence) {
        // Every new key-up invalidates a watchdog from the previous TX.
        if (pttCommand) watchdogState->beginPtt(*generation);
        d->pendingPttOnSequence = seq;
    }
    auto const ticket = generation->load();
    watchdogState->update(st);
    if (context) {
        qInfo().noquote() << "[CAT-QUEUE] Hamlib state queued"
                          << "context=" << context << "seq=" << seq;
    }
    QElapsedTimer timer;
    timer.start();
    if (st.ptt()) {
        bool const bounded = d->netRigPtt && d->pendingPttOnSequence;
        st.guard_ptt_on([generation, ticket, timer, bounded, onValidMs, watchdogState]() {
            // Reserve time for the relay to confirm ON and start the audio.
            // Never send a stale key-up after a long NET rigctl call.
            return generation->load() == ticket && !watchdogState->forcedOff()
                && (onValidMs >= 0 ? timer.elapsed() < onValidMs
                                   : (!bounded || timer.elapsed() < 300));
        });
    }
    qint64 const enqueuedUtcMs = QDateTime::currentMSecsSinceEpoch();
    QPointer<DecodiumTransceiverManager> const ownerGuard(owner);
    QMetaObject::invokeMethod(xcv, [xcv, st, seq, pttCommand, timer, generation, ticket, context, enqueuedUtcMs, onValidMs, offAfterMs, ownerGuard, watchdogState]() {
        auto const queuedMs = timer.elapsed();
        if (st.ptt() && (generation->load() != ticket || (onValidMs >= 0 && queuedMs >= onValidMs))) {
            qInfo().noquote() << "[TX-TL] cancelled_queued_ptt_on seq=" << seq << "queue_ms=" << queuedMs
                              << "enqueued_utc_ms=" << enqueuedUtcMs;
            return;
        }
        xcv->set(st, seq);
        if (st.ptt() && pttCommand && offAfterMs >= 0 && generation->load() == ticket) {
            // Same worker as CAT ON. This remains effective during a GUI
            // stall, subject to the worker and radio themselves responding.
            int const wait = static_cast<int>(qMax<qint64>(0, offAfterMs - timer.elapsed()));
            QPointer<Transceiver> const rig(xcv);
            scheduleCatPttWatchdog(xcv, wait, watchdogState, generation, ticket,
                                   [rig, seq, generation, ticket, ownerGuard](Transceiver::TransceiverState offState) {
                if (!rig) return;
                rig->set(offState, seq);
                qWarning().noquote() << "[TX-TL] cat_ptt_slot_watchdog_off seq=" << seq;
                if (ownerGuard) {
                    QMetaObject::invokeMethod(ownerGuard, [ownerGuard, generation, ticket] {
                        if (ownerGuard && generation->load() == ticket + 1)
                            ownerGuard->setRigPtt(false);
                    }, Qt::QueuedConnection);
                }
            });
        }
        qint64 const workerMs = timer.elapsed() - queuedMs;
        if (!pttCommand && (queuedMs >= 250 || workerMs >= 250)) {
            qInfo().noquote() << "[CAT-WORKER] slow_state"
                              << "seq=" << seq
                              << "context=" << (context ? context : "state")
                              << "enqueued_utc_ms=" << enqueuedUtcMs
                              << "queue_ms=" << queuedMs
                              << "worker_ms=" << workerMs;
        }
        if (pttCommand) {
            qInfo().noquote() << "[TX-TL] cat_ptt_worker seq=" << seq << "on=" << st.ptt()
                              << "queue_ms=" << queuedMs << "worker_ms=" << workerMs
                              << "enqueued_utc_ms=" << enqueuedUtcMs;
        }
    }, Qt::QueuedConnection);
}

void DecodiumTransceiverManager::setRigFrequency(double hz)
{
    if (hz <= 0.0) {
        return;
    }

    double const desiredHz = static_cast<double>(d->desired.frequency());
    bool const desiredMatches = desiredHz > 0.0 && sameCatFrequency(desiredHz, hz);
    bool const reportedMatches = m_frequency > 0.0 && sameCatFrequency(m_frequency, hz);
    if (desiredMatches && reportedMatches) {
        return;
    }

    // m_frequency is the frequency confirmed by the rig.  Do not publish an
    // optimistic value here: a deferred CI-V write would otherwise look as if
    // the QSY had completed, suppressing both a later retry and the bridge's
    // stale-poll guard.
    d->desired.frequency(static_cast<Transceiver::Frequency>(hz));
    // Frequency synchronisation is never a transmit request. Do not carry a
    // transient PTT=true read during CAT startup into the complete state
    // sent for the QSY.
    d->desired.ptt(false);

    // A frequency change must reach the Hamlib worker even when a following
    // mode, split or polling update is queued immediately afterwards. The
    // worker serialises states and rejects genuinely older sequence numbers;
    // sendLatestState(), on the other hand, can discard this QSY before the
    // worker has had a chance to send it to a slow CI-V rig.
    sendState(d.get());
}

void DecodiumTransceiverManager::setRigTxFrequency(double hz)
{
    if (d->cwModeActive) return;
    double const rxHz = d->desired.frequency() > 0
        ? static_cast<double>(d->desired.frequency())
        : m_frequency;
    hz = sanitizedCatTxFrequencyHz(hz, rxHz, m_splitMode, QStringLiteral("setRigTxFrequency"));
    QString const splitModeText = m_splitMode.trimmed().toLower();
    bool const splitDisabledByConfig =
        splitModeText.isEmpty() || splitModeText == QStringLiteral("none");
    if (splitDisabledByConfig) {
        if (!sameCatFrequency(m_txFrequency, 0.0)) {
            m_txFrequency = 0.0;
            emit txFrequencyChanged();
        } else {
            m_txFrequency = 0.0;
        }
        d->desired.split(false);
        d->desired.tx_frequency(0);
        return;
    }
    bool const targetSplit = hz > 0.0;
    double const desiredTxHz = static_cast<double>(d->desired.tx_frequency());
    bool const desiredMatches = sameCatFrequency(desiredTxHz, hz)
        && d->desired.split() == targetSplit;
    bool const reportedTxMatches = sameCatFrequency(m_txFrequency, hz)
        && m_split == targetSplit;
    if (desiredMatches && reportedTxMatches) {
        return;
    }

    if (!sameCatFrequency(m_txFrequency, hz)) {
        m_txFrequency = hz;
        emit txFrequencyChanged();
    } else {
        m_txFrequency = hz;
    }
    if (hz > 0.0 && d->desired.frequency() == 0 && m_frequency > 0.0) {
        d->desired.frequency(static_cast<Transceiver::Frequency>(m_frequency));
    }
    if (hz > 0.0 || d->desired.tx_frequency() > 0) {
        qDebug().noquote()
            << "[CATDBG] Hamlib set TX frequency"
            << "splitMode=" << m_splitMode
            << "rxHz=" << QString::number(static_cast<double>(d->desired.frequency()), 'f', 0)
            << "txHz=" << QString::number(hz, 'f', 0);
    }
    // Updating the TX/RX frequency or split must not key the rig. The only
    // path allowed to combine a frequency write with PTT ON is the explicit
    // setRigTxFrequencyAndPtt() transmit helper below.
    d->desired.ptt(false);
    d->desired.split(hz > 0.0);
    d->desired.tx_frequency(static_cast<Transceiver::Frequency>(hz));
    sendState(d.get());
}

bool DecodiumTransceiverManager::prepareSatelliteHalfDuplex(double rxHz, double txHz)
{
    if (d->cwModeActive || !m_connected || rxHz <= 0.0 || txHz <= 0.0 || qFuzzyCompare(rxHz + 1.0, txHz + 1.0)) {
        return false;
    }
    if (m_splitMode.trimmed().compare(QStringLiteral("rig"), Qt::CaseInsensitive) != 0) {
        return false;
    }

    bool const rxChanged = !sameCatFrequency(m_frequency, rxHz);
    bool const txChanged = !sameCatFrequency(m_txFrequency, txHz);
    bool const splitStateChanged = !m_split;
    m_frequency = rxHz;
    m_txFrequency = txHz;
    m_split = true;
    if (rxChanged) emit frequencyChanged();
    if (txChanged) emit txFrequencyChanged();
    if (splitStateChanged) emit splitChanged();

    d->desired.frequency(static_cast<Transceiver::Frequency>(rxHz));
    d->desired.split(true);
    d->desired.tx_frequency(static_cast<Transceiver::Frequency>(txHz));
    qInfo().noquote()
        << "[FT2SAT] CAT prepare half-duplex"
        << "rxHz=" << QString::number(rxHz, 'f', 0)
        << "txHz=" << QString::number(txHz, 'f', 0)
        << "settle=queued";
    sendState(d.get());
    return true;
}

bool DecodiumTransceiverManager::restoreSatelliteHalfDuplexRx(double rxHz)
{
    if (!m_connected || rxHz <= 0.0) {
        return false;
    }

    bool const rxChanged = !sameCatFrequency(m_frequency, rxHz);
    bool const txChanged = !sameCatFrequency(m_txFrequency, 0.0);
    bool const splitStateChanged = m_split;
    m_frequency = rxHz;
    m_txFrequency = 0.0;
    m_split = false;
    if (rxChanged) emit frequencyChanged();
    if (txChanged) emit txFrequencyChanged();
    if (splitStateChanged) emit splitChanged();

    d->desired.frequency(static_cast<Transceiver::Frequency>(rxHz));
    d->desired.split(false);
    d->desired.tx_frequency(0);
    qInfo().noquote()
        << "[FT2SAT] CAT restore RX"
        << "rxHz=" << QString::number(rxHz, 'f', 0);
    sendState(d.get());
    return true;
}

void DecodiumTransceiverManager::setRigTxFrequencyAndPtt(double hz, bool on)
{
    if (d->cwModeActive) {
        setRigPtt(on);
        return;
    }
    if (on && d->awaitingNetRx) {
        qWarning().noquote() << "[TX-TL] cat_ptt_blocked_waiting_for_rx";
        emit pttOnRejected();
        return;
    }
    if (on && m_startupPttBlocked) {
        qWarning().noquote() << "[CATDBG] Blocking startup PTT ON with TX frequency request";
        on = false;
    }
    QElapsedTimer totalTimer;
    totalTimer.start();
    double const rxHz = d->desired.frequency() > 0
        ? static_cast<double>(d->desired.frequency())
        : m_frequency;
    hz = sanitizedCatTxFrequencyHz(hz, rxHz, m_splitMode, QStringLiteral("setRigTxFrequencyAndPtt"));
    QString const splitModeText = m_splitMode.trimmed().toLower();
    bool const splitDisabledByConfig =
        splitModeText.isEmpty() || splitModeText == QStringLiteral("none");
    if (splitDisabledByConfig) {
        hz = 0.0;
    }
    if (hz > 0.0 && d->desired.frequency() == 0 && m_frequency > 0.0) {
        d->desired.frequency(static_cast<Transceiver::Frequency>(m_frequency));
    }
    if (hz > 0.0) {
        if (!qFuzzyCompare(m_txFrequency + 1.0, hz + 1.0)) {
            m_txFrequency = hz;
            emit txFrequencyChanged();
        }
        d->desired.split(true);
        d->desired.tx_frequency(static_cast<Transceiver::Frequency>(hz));
    } else {
        d->desired.split(false);
        d->desired.tx_frequency(0);
    }
    qDebug().noquote()
        << "[CATDBG] Hamlib set TX frequency + PTT"
        << "splitMode=" << m_splitMode
        << "on=" << on
        << "rxHz=" << QString::number(static_cast<double>(d->desired.frequency()), 'f', 0)
        << "txHz=" << QString::number(hz, 'f', 0);
    d->desired.ptt(on);
    sendState(d.get(), "setRigTxFrequencyAndPtt", true);
    DIAG_INFO(QStringLiteral("[TX-TL] hamlib_set_tx_frequency_ptt queued_ms=%1 splitMode=%2 on=%3 rxHz=%4 txHz=%5")
                  .arg(totalTimer.elapsed())
                  .arg(m_splitMode)
                  .arg(on ? 1 : 0)
                  .arg(QString::number(static_cast<double>(d->desired.frequency()), 'f', 0),
                       QString::number(hz, 'f', 0)));
}

void DecodiumTransceiverManager::setRigTxFrequencyAndPttAsync(double hz, bool on, int onValidMs, int offAfterMs)
{
    if (d->cwModeActive) {
        setRigPttWithDeadline(on, onValidMs, offAfterMs);
        return;
    }
    if (on && d->awaitingNetRx) {
        qWarning().noquote() << "[TX-TL] cat_ptt_blocked_waiting_for_rx";
        emit pttOnRejected();
        return;
    }
    if (on && m_startupPttBlocked) {
        qWarning().noquote() << "[CATDBG] Blocking startup PTT ON with async TX frequency request";
        on = false;
    }
    QElapsedTimer totalTimer;
    totalTimer.start();
    double const rxHz = d->desired.frequency() > 0
        ? static_cast<double>(d->desired.frequency())
        : m_frequency;
    hz = sanitizedCatTxFrequencyHz(hz, rxHz, m_splitMode, QStringLiteral("setRigTxFrequencyAndPttAsync"));
    QString const splitModeText = m_splitMode.trimmed().toLower();
    bool const splitDisabledByConfig =
        splitModeText.isEmpty() || splitModeText == QStringLiteral("none");
    if (splitDisabledByConfig) {
        hz = 0.0;
    }
    if (hz > 0.0 && d->desired.frequency() == 0 && m_frequency > 0.0) {
        d->desired.frequency(static_cast<Transceiver::Frequency>(m_frequency));
    }
    if (hz > 0.0) {
        if (!qFuzzyCompare(m_txFrequency + 1.0, hz + 1.0)) {
            m_txFrequency = hz;
            emit txFrequencyChanged();
        }
        d->desired.split(true);
        d->desired.tx_frequency(static_cast<Transceiver::Frequency>(hz));
    } else {
        d->desired.split(false);
        d->desired.tx_frequency(0);
    }
    qDebug().noquote()
        << "[CATDBG] Hamlib async set TX frequency + PTT"
        << "splitMode=" << m_splitMode
        << "on=" << on
        << "rxHz=" << QString::number(static_cast<double>(d->desired.frequency()), 'f', 0)
        << "txHz=" << QString::number(hz, 'f', 0);
    d->desired.ptt(on);
    sendState(d.get(), "setRigTxFrequencyAndPtt", true, onValidMs, offAfterMs, this);
    DIAG_INFO(QStringLiteral("[TX-TL] hamlib_set_tx_frequency_ptt_async schedule_ms=%1 splitMode=%2 on=%3 rxHz=%4 txHz=%5")
                  .arg(totalTimer.elapsed())
                  .arg(m_splitMode)
                  .arg(on ? 1 : 0)
                  .arg(QString::number(static_cast<double>(d->desired.frequency()), 'f', 0),
                       QString::number(hz, 'f', 0)));
}

void DecodiumTransceiverManager::setRigPtt(bool on)
{
    setRigPttWithDeadline(on, -1, -1);
}

void DecodiumTransceiverManager::setRigPttWithDeadline(bool on, int onValidMs, int offAfterMs)
{
    if (on && d->awaitingNetRx) {
        qWarning().noquote() << "[TX-TL] cat_ptt_blocked_waiting_for_rx";
        emit pttOnRejected();
        return;
    }
    if (on && m_startupPttBlocked) {
        qWarning().noquote() << "[CATDBG] Blocking startup PTT ON request";
        return;
    }
    if (m_pttMethod == QStringLiteral("VOX")) {
        qDebug() << "[CATDBG] VOX PTT request ignored: TX must be triggered by audio only"
                 << "on=" << on;
        if (m_pttActive) {
            m_pttActive = false;
            emit pttActiveChanged();
        }
        return;
    }
    d->desired.ptt(on);
    // PTT ON/OFF resta nella stessa coda serializzata. Il bridge aggiorna
    // il proprio stato TX localmente e il worker completa il comando Hamlib.
    sendState(d.get(), on ? "setRigPtt:on" : "setRigPtt:off", true, onValidMs, offAfterMs, this);
}

void DecodiumTransceiverManager::setRigMode(const QString& mode)
{
    Transceiver::MODE const targetMode = parseMode(mode);
    if (targetMode == Transceiver::UNK) {
        return;
    }

    QString const targetModeText = modeStr(targetMode);
    bool const desiredMatches = d->desired.mode() == targetMode;
    bool const reportedMatches = !m_mode.isEmpty()
        && m_mode.compare(targetModeText, Qt::CaseInsensitive) == 0;
    if (desiredMatches && (reportedMatches || m_mode.isEmpty())) {
        return;
    }

    d->desired.mode(targetMode);
    // Changing the CAT mode must never inherit a stale PTT=true from the
    // previous rig snapshot. TX is asserted only by the explicit transmit
    // paths; otherwise restoring CW during startup can key the radio.
    d->desired.ptt(false);
    sendState(d.get());
}

bool DecodiumTransceiverManager::rigMorseAvailable() const
{
    if (!m_connected || !d->transceiver) return false;
    return d->transceiver->supports_morse();
}

int DecodiumTransceiverManager::rigMorseTextLimit() const
{
    return d->transceiver ? d->transceiver->morse_text_limit() : 0;
}

bool DecodiumTransceiverManager::usesIcomMorseJoins() const
{
    return d->transceiver && d->transceiver->uses_icom_morse_joins();
}

bool DecodiumTransceiverManager::sendRigMorse(const QString& text, int wpm,
                                            std::function<void(const QString&)> completion)
{
    if (text.trimmed().isEmpty() || !rigMorseAvailable() || !d->transceiver)
        return false;

    // send_morse_checked() verifies the physical rig mode on the CAT worker,
    // but the manager also owns the desired state used by later PTT-OFF and
    // polling updates. Keep that state in CW as well: otherwise a bridge
    // which was still reporting DATA/SSB could accept the CW correction and
    // then immediately be driven back to the stale mode before its queued
    // Morse command reached the radio.
    d->desired.mode(Transceiver::CW);
    d->desired.ptt(false);
    QPointer<Transceiver> xcv = d->transceiver;
    QPointer<DecodiumTransceiverManager> manager(this);
    const auto cancellation = d->morseGeneration;
    const quint64 generation = cancellation->load();
    return QMetaObject::invokeMethod(xcv, [xcv, manager, text, wpm, cancellation, generation,
                                          completion = std::move(completion)]() {
        QString error;
        try {
            if (cancellation->load() != generation)
                error = QStringLiteral("CAT CW send cancelled before dispatch");
            else
                error = xcv ? xcv->send_morse_checked(text, wpm)
                            : QStringLiteral("CAT CW keyer disconnected before sending");
        } catch (std::exception const& e) {
            error = QString::fromUtf8(e.what());
        } catch (...) {
            error = QStringLiteral("Unknown CAT CW send failure");
        }
        if (manager) QMetaObject::invokeMethod(manager, [manager, completion, error]() {
            if (!manager) return;
            if (!error.isEmpty()) qWarning().noquote() << "[CW-CAT]" << error;
            if (completion) completion(error);
            else if (!error.isEmpty()) emit manager->errorOccurred(error);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void DecodiumTransceiverManager::requestRigMorseSpeed(bool write, int wpm,
                                                     std::function<void(int, int)> completion)
{
    if (!m_connected || !d->transceiver) { completion(-RIG_EIO, 0); return; }
    QPointer<Transceiver> xcv = d->transceiver;
    QPointer<DecodiumTransceiverManager> manager(this);
    QMetaObject::invokeMethod(xcv, [xcv, manager, write, wpm, completion]() mutable {
        int rc = -RIG_EIO;
        try { if (xcv) rc = xcv->morse_speed(write, wpm); } catch (...) {}
        if (manager) QMetaObject::invokeMethod(manager, [manager, xcv, rc, wpm, completion]() {
            if (!manager) return;
            completion(manager->m_connected && manager->d->transceiver == xcv ? rc : -RIG_EIO, wpm);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void DecodiumTransceiverManager::stopRigMorse(std::function<void(int)> completion)
{
    ++*d->morseGeneration;
    emit morseStopRequested();
    if (!m_connected || !d->transceiver) {
        if (completion) completion(-RIG_EIO);
        return;
    }
    // Prevent a stale desired-state transaction from reasserting TX after the
    // emergency operation below.  HamlibTransceiver::stop_morse() bypasses
    // the cached state and always performs a physical PTT OFF as well.
    d->desired.ptt(false);
    QPointer<Transceiver> xcv = d->transceiver;
    QPointer<DecodiumTransceiverManager> manager(this);
    QMetaObject::invokeMethod(xcv, [xcv, manager, completion]() {
        const int rc = xcv ? xcv->stop_morse_checked() : -RIG_EIO;
        if (manager && completion) QMetaObject::invokeMethod(manager, [manager, completion, rc]() {
            if (manager) completion(rc);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void DecodiumTransceiverManager::setTciRxGainDb(double db)
{
    double const bounded = qBound(-60.0, db, 20.0);
    if (qFuzzyCompare(m_tciRxGainDb, bounded)) {
        return;
    }
    m_tciRxGainDb = bounded;
    emit tciRxGainDbChanged();
    // do_volume() viene invocato a ogni set(): basta aggiornare lo stato
    // desiderato perche' il nuovo guadagno valga dal frame successivo.
    d->desired.volume(m_tciRxGainDb);
    if (m_connected && d->transceiver) {
        sendState(d.get());
    }
}

void DecodiumTransceiverManager::setRigAudio(bool on, double periodSeconds, int blockSize)
{
    d->desired.online(true);
    d->desired.period(qBound(0.1, periodSeconds, 1800.0));
    d->desired.blocksize(qBound(256, blockSize, 48000));
    d->desired.volume(m_tciRxGainDb);
    d->desired.audio(on);
    // 1.0.204 — Audio off non richiede attesa sincrona; il main puo'
    // proseguire senza bloccarsi sul worker thread CAT.
    sendState(d.get());
}

void DecodiumTransceiverManager::setRigTune(bool on)
{
    d->desired.online(true);
    d->desired.tune(on);
    sendState(d.get(), on ? "setRigTune:on" : "setRigTune:off");
}

void DecodiumTransceiverManager::requestAtuTune()
{
    const QString action = QStringLiteral("ATU Tune");
    if (!m_connected || !d->transceiver) {
        emit radioActionCompleted(action, false, tr("CAT disconnected"));
        return;
    }
    if (!m_atuControlSupported) {
        emit radioActionCompleted(action, false,
                                  tr("This radio does not expose ATU control through Hamlib"));
        return;
    }
    QPointer<DecodiumTransceiverManager> owner(this);
    QPointer<Transceiver> xcv = d->transceiver;
    QMetaObject::invokeMethod(xcv, [owner, xcv, action]() {
        QString error;
        bool const ok = xcv && xcv->request_atu_tune(&error);
        if (!xcv) error = QStringLiteral("CAT disconnected before ATU control could run");
        bool stateValid = false;
        bool enabled = false;
        QString stateError;
        if (ok && xcv)
            stateValid = xcv->read_atu_state(&enabled, &stateError);
        if (owner) QMetaObject::invokeMethod(owner, [owner, xcv, action, ok, error,
                                                      stateValid, enabled]() {
            if (owner && owner->m_connected && owner->d->transceiver == xcv) {
                owner->setAtuState(stateValid, enabled);
                emit owner->radioActionCompleted(action, ok, error);
            }
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void DecodiumTransceiverManager::requestAtuOff()
{
    const QString action = QStringLiteral("ATU Off");
    if (!m_connected || !d->transceiver) {
        setAtuState(false, false);
        emit radioActionCompleted(action, false, tr("CAT disconnected"));
        return;
    }
    if (!m_atuControlSupported) {
        setAtuState(false, false);
        emit radioActionCompleted(action, false,
                                  tr("This radio does not expose ATU control through Hamlib"));
        return;
    }
    QPointer<DecodiumTransceiverManager> owner(this);
    QPointer<Transceiver> xcv = d->transceiver;
    QMetaObject::invokeMethod(xcv, [owner, xcv, action]() {
        QString error;
        bool const commandOk = xcv && xcv->request_atu_off(&error);
        if (!xcv) error = QStringLiteral("CAT disconnected before ATU control could run");
        bool stateValid = false;
        bool enabled = false;
        QString stateError;
        if (commandOk && xcv)
            stateValid = xcv->read_atu_state(&enabled, &stateError);
        bool const ok = commandOk && stateValid && !enabled;
        if (commandOk && !stateValid)
            error = QStringLiteral("ATU OFF command sent, but the radio state could not be read back: ") + stateError;
        else if (commandOk && enabled)
            error = QStringLiteral("The radio did not confirm ATU OFF");
        if (owner) QMetaObject::invokeMethod(owner, [owner, xcv, action, ok, error,
                                                      stateValid, enabled]() {
            if (owner && owner->m_connected && owner->d->transceiver == xcv) {
                owner->setAtuState(stateValid, enabled);
                emit owner->radioActionCompleted(action, ok, error);
            }
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void DecodiumTransceiverManager::requestAtuState()
{
    if (!m_connected || !d->transceiver) {
        setAtuState(false, false);
        return;
    }
    if (!m_atuControlSupported) {
        setAtuState(false, false);
        return;
    }
    QPointer<DecodiumTransceiverManager> owner(this);
    QPointer<Transceiver> xcv = d->transceiver;
    QMetaObject::invokeMethod(xcv, [owner, xcv]() {
        bool enabled = false;
        QString error;
        bool const ok = xcv && xcv->read_atu_state(&enabled, &error);
        if (owner) QMetaObject::invokeMethod(owner, [owner, xcv, ok, enabled]() {
            if (owner && owner->m_connected && owner->d->transceiver == xcv)
                owner->setAtuState(ok, enabled);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void DecodiumTransceiverManager::setAtuState(bool valid, bool enabled)
{
    if (m_atuStateValid == valid && m_atuEnabled == enabled)
        return;
    m_atuStateValid = valid;
    m_atuEnabled = enabled;
    emit atuStateChanged();
}

void DecodiumTransceiverManager::setCatCapabilities(bool atuControlSupported,
                                                     bool powerControlSupported)
{
    if (m_atuControlSupported == atuControlSupported
        && m_powerControlSupported == powerControlSupported) {
        return;
    }
    m_atuControlSupported = atuControlSupported;
    m_powerControlSupported = powerControlSupported;
    qInfo().noquote()
        << "[CATDBG] Hamlib optional capabilities"
        << "rig=" << m_rigName
        << "atu=" << m_atuControlSupported
        << "power=" << m_powerControlSupported;
    emit catCapabilitiesChanged();
}

void DecodiumTransceiverManager::requestRadioPowerOn()
{
    const QString action = QStringLiteral("Power on");
    QString const transport = m_portType.trimmed().toLower();
    bool const directCat = transport == QStringLiteral("serial")
        || transport == QStringLiteral("usb");
    if (m_connected && d->transceiver && m_radioPoweredOffByUser && directCat) {
        // Radio spenta via CAT con la sessione ancora aperta: il comando di
        // accensione sulla sessione seriale/USB viva non la sveglia. Si chiude
        // la porta e si riapre con il risveglio del modello (stesso percorso
        // del cold start). Una sessione NET rigctl, invece, deve restare aperta:
        // il server inoltra direttamente set_powerstat e la riapertura del
        // client causerebbe un primo clic a vuoto e un inutile replay CAT.
        m_radioPoweredOffByUser = false;
        m_coldStartPowerOnPending = true;
        m_coldStartPowerOnWakeSent = false;
        qInfo().noquote()
            << "[CATDBG] Power On after power off: reopening CAT for the wake-up"
            << "rig=" << m_rigName << "serial=" << m_serialPort;
        emit statusUpdate(tr("Waking %1 through a new CAT session…").arg(m_rigName));
        disconnectRigInternal(true);
        return;
    }
    if (!m_connected || !d->transceiver) {
        if (!directCat) {
            emit radioActionCompleted(action, false, tr(
                "Power On while disconnected requires a direct serial or USB Hamlib CAT connection."));
            return;
        }
        if (m_connecting) {
            emit radioActionCompleted(action, false,
                                      tr("A CAT connection attempt is already in progress"));
            return;
        }
        if (isDefaultSerialChoice(m_serialPort)) {
            refreshPorts();
            emit radioActionCompleted(action, false, tr(
                "Select the radio's CAT port before using Power On."));
            return;
        }
        // connectRig checks serial availability asynchronously and honours
        // this explicit wake request across bounded USB re-enumeration retries.
        // Hamlib must be told before rig_open(), not after it has sent its
        // normal probe. This uses the model-specific wake-up implementation
        // only for the user's explicit Power On request.
        ++m_transientCatReconnectSerial;
        m_transientCatReconnectPending = false;
        m_transientCatRetryCount = 0;
        m_coldStartPowerOnPending = true;
        m_coldStartPowerOnWakeSent = false;
        qInfo().noquote()
            << "[CATDBG] Explicit cold-start Power On requested"
            << "rig=" << m_rigName
            << "portType=" << m_portType
            << "serial=" << m_serialPort;
        emit statusUpdate(tr("Sending CAT power-on wake-up to %1…").arg(m_rigName));
        connectRig();
        return;
    }
    if (!m_powerControlSupported) {
        emit radioActionCompleted(action, false,
                                  tr("This radio does not expose power control through Hamlib"));
        return;
    }
    if (m_radioPoweredOffByUser && !directCat) {
        qInfo().noquote()
            << "[CATDBG] Power On after power off: using the live CAT session"
            << "rig=" << m_rigName
            << "portType=" << m_portType
            << "network=" << m_networkPort;
    }
    QPointer<DecodiumTransceiverManager> owner(this);
    QPointer<Transceiver> xcv = d->transceiver;
    QMetaObject::invokeMethod(xcv, [owner, xcv, action, directCat]() {
        QString error;
        bool const ok = xcv && xcv->request_power_on(&error);
        if (!xcv) error = QStringLiteral("CAT disconnected before power control could run");
        if (owner) QMetaObject::invokeMethod(owner, [owner, xcv, action, directCat, ok, error]() {
            if (owner && owner->m_connected && owner->d->transceiver == xcv) {
                emit owner->radioActionCompleted(action, ok, error);
                if (ok) {
                    owner->m_radioPoweredOffByUser = false;
                    if (!directCat) {
                        // A live NET rigctl server remains authoritative for
                        // VFO, mode and split while the radio is asleep. Its
                        // Power On command is enough: replaying Decodium's
                        // cached TransceiverState can briefly rewrite the VFO
                        // and operate the radio's band-filter relays.
                        qInfo().noquote()
                            << "[CATDBG] Power On over live network CAT: deferred state replay skipped"
                            << "rig=" << owner->m_rigName
                            << "network=" << owner->m_networkPort;
                        return;
                    }
                    // Hamlib/NewCAT can acknowledge power-on before the rig
                    // accepts VFO writes. Re-submit the latest desired state
                    // only after the worker's bounded settle window on direct
                    // CAT, so a mode or frequency request deferred in standby
                    // is not lost.
                    QTimer::singleShot(5500, owner.data(), [owner, xcv]() {
                        if (!owner || !owner->m_connected || owner->d->transceiver != xcv)
                            return;
                        qInfo().noquote()
                            << "[CATDBG] Replaying deferred CAT state after Power On"
                            << "rig=" << owner->m_rigName;
                        sendState(owner->d.get());
                    });
                }
            }
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void DecodiumTransceiverManager::requestRadioPowerOff()
{
    const QString action = QStringLiteral("Power off");
    if (!m_connected || !d->transceiver) {
        emit radioActionCompleted(action, false, tr("CAT disconnected"));
        return;
    }
    if (!m_powerControlSupported) {
        emit radioActionCompleted(action, false,
                                  tr("This radio does not expose power control through Hamlib"));
        return;
    }
    QPointer<DecodiumTransceiverManager> owner(this);
    QPointer<Transceiver> xcv = d->transceiver;
    QMetaObject::invokeMethod(xcv, [owner, xcv, action]() {
        QString error;
        bool const ok = xcv && xcv->request_power_off(&error);
        if (!xcv) error = QStringLiteral("CAT disconnected before power control could run");
        if (owner) QMetaObject::invokeMethod(owner, [owner, xcv, action, ok, error]() {
            if (owner && owner->m_connected && owner->d->transceiver == xcv) {
                if (ok) owner->m_radioPoweredOffByUser = true;
                emit owner->radioActionCompleted(action, ok, error);
            }
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void DecodiumTransceiverManager::startRigTxAudio(const QString& mode, unsigned symbolsLength,
                                                 double framesPerSymbol, double frequency,
                                                 double toneSpacing, bool synchronize,
                                                 bool fastMode, double dbsnr, double trPeriod)
{
    d->desired.online(true);
    d->desired.jtmode(mode);
    d->desired.symbolslength(symbolsLength);
    d->desired.framespersymbol(framesPerSymbol);
    d->desired.trfrequency(frequency);
    d->desired.tonespacing(toneSpacing);
    d->desired.synchronize(synchronize);
    d->desired.fastmode(fastMode);
    d->desired.dbsnr(dbsnr);
    d->desired.trperiod(trPeriod);
    d->desired.tx_audio(true);
    sendState(d.get(), "startRigTxAudio");
}

void DecodiumTransceiverManager::stopRigTxAudio(bool quick)
{
    d->desired.online(true);
    d->desired.quick(quick);
    d->desired.tx_audio(false);
    // 1.0.204 — Stop TX audio non e' time-critical (il modulatore si ferma
    // localmente prima di questo invio). Async per non bloccare il main.
    sendState(d.get());
}

// ── refreshPorts ──────────────────────────────────────────────────────────
void DecodiumTransceiverManager::refreshPorts()
{
    if (d->refreshingPorts) {
        d->repeatPortRefresh = true;
        return;
    }
    d->refreshingPorts = true;
    auto* watcher = new QFutureWatcher<QStringList>(this);
    connect(watcher, &QFutureWatcher<QStringList>::finished, this, [this, watcher] {
        watcher->deleteLater();
        auto ports = watcher->result();
        // Keep any selection made while the operating system was enumerating.
        appendUniqueSerialPort(ports, m_serialPort);
        appendUniqueSerialPort(ports, m_pttPort);
        sortSerialPorts(ports);
        if (ports != m_portList) {
            m_portList = ports;
            emit portListChanged();
        }
        d->refreshingPorts = false;
        if (d->repeatPortRefresh) {
            d->repeatPortRefresh = false;
            refreshPorts();
        }
    });
    watcher->setFuture(QtConcurrent::run([] { return enumerateSerialPorts({}, {}); }));
}

// ── Persistenza ───────────────────────────────────────────────────────────
void DecodiumTransceiverManager::saveSettings()
{
    const QString serialPort = normalizeDevicePath(m_serialPort);
    const QString pttPort = m_pttPort.isEmpty() ? QStringLiteral("CAT") : normalizeDevicePath(m_pttPort);
    const QString networkPort = normalizeNetworkEndpoint(m_networkPort, m_rigName);
    bool const canForceDtr = forceDtrAvailable();
    bool const canForceRts = forceRtsAvailable();

    QSettings s(QSettings::IniFormat, QSettings::UserScope, "Decodium", "Decodium3");
    decodium::beginActiveSettingsProfile(s);
    s.beginGroup("Transceiver");
    s.setValue("rigName",      m_rigName);
    s.setValue("serialPort",   serialPort);
    s.setValue("baudRate",     m_baudRate);
    s.setValue("dataBits",     m_dataBits);
    s.setValue("stopBits",     m_stopBits);
    s.setValue("handshake",    m_handshake);
    s.setValue("forceDtr",     canForceDtr && m_forceDtr);
    s.setValue("dtrHigh",      canForceDtr && m_dtrHigh);
    s.setValue("forceRts",     canForceRts && m_forceRts);
    s.setValue("rtsHigh",      canForceRts && m_rtsHigh);
    s.setValue("networkPort",  networkPort);
    s.setValue("tciPort",      m_tciPort);
    s.setValue("pttMethod",    m_pttMethod);
    s.setValue("pttPort",      pttPort);
    s.setValue("splitMode",    m_splitMode);
    s.setValue("civAddress",   m_civAddress);
    s.setValue("catKeepAlive", m_catKeepAlive);
    s.setValue("pollInterval", m_pollInterval);
    s.setValue("catAutoConnect", m_catAutoConnect);
    s.setValue("audioAutoStart", m_audioAutoStart);
    s.setValue("tciAudioEnabled", m_tciAudioEnabled);
    s.setValue("tciRxGainDb", m_tciRxGainDb);
    s.setValue("hrdStrictRadioMatch", m_hrdStrictRadioMatch);
    s.endGroup();
}

void DecodiumTransceiverManager::loadSettings()
{
    decodium::cat::ConfigurationSnapshot const previousConfiguration =
        catConfigurationSnapshot();

    const bool autoConnect = m_catAutoConnect;
    const bool audioStart = m_audioAutoStart;
    const bool strictMatch = m_hrdStrictRadioMatch;
    const double tciGain = m_tciRxGainDb;

    // A profile is a single CAT configuration transaction.  Do not let
    // setRigName() reopen the old session halfway through loading the new
    // endpoint, line settings and PTT configuration.
    m_loadingCatSettings = true;
    QSettings s(QSettings::IniFormat, QSettings::UserScope, "Decodium", "Decodium3");
    decodium::beginActiveSettingsProfile(s);
    s.beginGroup("Transceiver");
    auto get = [&](const QString& k, const QVariant& def) { return s.value(k, def); };
    bool const hasSavedCivAddress = s.contains(QStringLiteral("civAddress"));
    int const savedCivAddress = qBound(0, get(QStringLiteral("civAddress"), 0).toInt(), 0xff);
    m_serialPort   = normalizeDevicePath(get("serialPort", QString()).toString());
    m_baudRate     = qMax(0, get("baudRate", 0).toInt());
    m_dataBits     = normalizeDataBitsChoice(get("dataBits", "Default").toString());
    m_stopBits     = normalizeStopBitsChoice(get("stopBits", "Default").toString());
    m_handshake    = normalizeHandshakeChoice(get("handshake", "Default").toString());
    m_forceDtr     = get("forceDtr", false).toBool();
    m_dtrHigh      = get("dtrHigh", false).toBool();
    m_forceRts     = get("forceRts", false).toBool();
    m_rtsHigh      = get("rtsHigh", false).toBool();
    m_networkPort  = get("networkPort", "localhost:4532").toString();
    m_tciPort      = get("tciPort", "localhost:50001").toString();
    m_pttMethod    = get("pttMethod", "CAT").toString().trimmed().toUpper();
    if (m_pttMethod.isEmpty())
        m_pttMethod = QStringLiteral("CAT");
    m_pttPort      = normalizeDevicePath(get("pttPort", "CAT").toString());
    bool const hasModernSplitMode = s.contains(QStringLiteral("splitMode"));
    m_splitMode    = get("splitMode", "none").toString();
    m_catKeepAlive = get("catKeepAlive", false).toBool();
    int const rawPollInterval = get("pollInterval", 1).toInt();
    int const secondsPart = rawPollInterval & 0xffff;
    m_pollInterval = qBound(1, secondsPart > 0 ? secondsPart : rawPollInterval, 99);
    m_catAutoConnect = get("catAutoConnect", false).toBool();
    m_audioAutoStart = get("audioAutoStart", false).toBool();
    m_hrdStrictRadioMatch = get("hrdStrictRadioMatch", true).toBool();
    m_tciAudioEnabled = get("tciAudioEnabled", true).toBool();
    m_tciRxGainDb = qBound(-60.0, get("tciRxGainDb", -20.0).toDouble(), 20.0);
    // setRigName DOPO gli altri per aggiornare portType correttamente
    QString rig = get("rigName", "None").toString();
    s.endGroup();
    if (!hasModernSplitMode || m_splitMode.trimmed().isEmpty()) {
        m_splitMode = splitModeNameFromLegacyValue(s.value(QStringLiteral("SplitMode")), m_splitMode);
    }
    m_splitMode = splitModeName(parseSplit(m_splitMode.trimmed().toLower()));
    setRigName(rig);
    // setRigName supplies a Hamlib/model default for a newly selected radio.
    // Do not let that default overwrite a CI-V address the operator saved for
    // this CAT configuration/profile.
    const int address = hasSavedCivAddress ? savedCivAddress
        : previousConfiguration.rigName == rig ? defaultCivAddressForRig(rig, d->factory)
                                                : m_civAddress;
    if (m_civAddress != address) {
        m_civAddress = address;
        emit civAddressChanged();
    }
    bool networkEndpointNormalized = false;
    QString const cleanEndpoint = normalizeNetworkEndpoint(m_networkPort, m_rigName,
                                                           &networkEndpointNormalized);
    if (networkEndpointNormalized) {
        qInfo().noquote()
            << "[CATDBG] Network endpoint normalized"
            << "rig=" << m_rigName
            << "raw=" << m_networkPort
            << "normalized=" << cleanEndpoint;
        m_networkPort = cleanEndpoint;
        emit networkPortChanged();
    }
    enforceForceLineAvailability();
    loadSerialHistory(false);
    m_loadingCatSettings = false;

    decodium::cat::ConfigurationSnapshot const currentConfiguration =
        catConfigurationSnapshot();
    // Reloading the same model can still change every serial control.
    // Notify bindings after all choices have been resolved together.
    if (previousConfiguration.serialPort != m_serialPort) emit serialPortChanged();
    if (previousConfiguration.baudRate != m_baudRate) emit baudRateChanged();
    if (previousConfiguration.dataBits != m_dataBits) emit dataBitsChanged();
    if (previousConfiguration.stopBits != m_stopBits) emit stopBitsChanged();
    if (previousConfiguration.handshake != m_handshake) emit handshakeChanged();
    if (previousConfiguration.forceDtr != m_forceDtr) emit forceDtrChanged();
    if (previousConfiguration.forceRts != m_forceRts) emit forceRtsChanged();
    if (previousConfiguration.dtrHigh != m_dtrHigh) emit dtrHighChanged();
    if (previousConfiguration.rtsHigh != m_rtsHigh) emit rtsHighChanged();
    if (previousConfiguration.pttPort != m_pttPort) emit pttPortChanged();
    if (previousConfiguration.pttMethod != m_pttMethod) emit pttMethodChanged();
    if (previousConfiguration.splitMode != m_splitMode) emit splitModeChanged();
    if (previousConfiguration.networkPort != m_networkPort) emit networkPortChanged();
    if (previousConfiguration.tciPort != m_tciPort) emit tciPortChanged();
    if (previousConfiguration.pollInterval != m_pollInterval) emit pollIntervalChanged();
    if (previousConfiguration.catKeepAlive != m_catKeepAlive) emit catKeepAliveChanged();
    if (previousConfiguration.tciAudioEnabled != m_tciAudioEnabled) emit tciAudioEnabledChanged();
    if (autoConnect != m_catAutoConnect) emit catAutoConnectChanged();
    if (audioStart != m_audioAutoStart) emit audioAutoStartChanged();
    if (strictMatch != m_hrdStrictRadioMatch) emit hrdStrictRadioMatchChanged();
    if (tciGain != m_tciRxGainDb) emit tciRxGainDbChanged();
    if (currentConfiguration.endpointDiffers(previousConfiguration))
        m_serialDeviceKey.clear();
    if (currentConfiguration != previousConfiguration)
        noteCatConfigurationChanged(QStringLiteral("CAT profile"));
    else
        emit serialDefaultsChanged();
}

void DecodiumTransceiverManager::requestVoiceControl(const QString& key, double value, bool write)
{
    if(!m_connected || !d->transceiver){emit voiceControlsReady({{"error",tr("CAT disconnected")}});return;}
    qInfo().noquote()
        << "[CATDBG] Voice control request"
        << "key=" << key
        << "value=" << value
        << "write=" << write;
    QPointer<DecodiumTransceiverManager> owner(this);
    auto* xcv=d->transceiver.data();
    QMetaObject::invokeMethod(xcv,[owner,xcv,key,value,write]{
        QVariantMap result;
        try {result=xcv->voice_controls(key,value,write);}
        catch(...) {result={{"error",QStringLiteral("Voice CAT request failed")}};}
        result=sanitizeVoiceControlResult(result,key);
        if(owner)QMetaObject::invokeMethod(owner,[owner,xcv,result]{
            if(owner && owner->m_connected && owner->d->transceiver==xcv)emit owner->voiceControlsReady(result);
        },Qt::QueuedConnection);
    },Qt::QueuedConnection);
}
