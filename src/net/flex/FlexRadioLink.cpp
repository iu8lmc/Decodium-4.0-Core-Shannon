#include "FlexRadioLink.h"

#include "FlexTrace.h"

#include <QCoreApplication>
#include <QSettings>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace decodium::flex {

namespace {

constexpr int kRxBatchSamples = 240;   // 20 ms a 12 kHz per ogni consegna al bridge

quint64 nowNs()
{
    return static_cast<quint64>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
}

// L'identificativo di un flusso (o di un client) e' sempre esadecimale: con lo
// "0x" nelle righe di stato ("stream 0x84000002"), senza nelle risposte ai
// comandi ("R15|0|84000002"). Letto in base 10 quel 84000002 diventava
// 0x0501BD02 e la radio buttava via tutti i pacchetti di trasmissione (prima
// prova su una FLEX-8600, 28/11/2026).
quint32 parseStreamId(const QString& body)
{
    QString text = body.trimmed().section(QLatin1Char(' '), 0, 0);
    if (text.startsWith(QLatin1String("0x"), Qt::CaseInsensitive))
        text = text.mid(2);
    bool ok = false;
    const quint32 id = text.toUInt(&ok, 16);
    return ok ? id : 0;
}

QString hexId(quint32 id)
{
    return QStringLiteral("0x%1").arg(id, 8, 16, QLatin1Char('0'));
}

} // namespace

QString FlexRadioLink::flexModeName(decoport::Mode mode)
{
    switch (mode) {
    case decoport::Mode::Usb:   return QStringLiteral("USB");
    case decoport::Mode::Lsb:   return QStringLiteral("LSB");
    case decoport::Mode::Cw:
    case decoport::Mode::Cwr:   return QStringLiteral("CW");
    case decoport::Mode::Am:    return QStringLiteral("AM");
    case decoport::Mode::Fm:    return QStringLiteral("FM");
    case decoport::Mode::Digu:  return QStringLiteral("DIGU");
    case decoport::Mode::Digl:  return QStringLiteral("DIGL");
    case decoport::Mode::Rtty:
    case decoport::Mode::Rttyr: return QStringLiteral("RTTY");
    case decoport::Mode::PktFm: return QStringLiteral("DFM");
    case decoport::Mode::Unknown:
        break;
    }
    return QString();
}

FlexRadioLink::FlexRadioLink(QObject* parent)
    : RemoteRadioLink(parent)
{
    connect(&m_discovery, &FlexDiscovery::radiosChanged, this, &FlexRadioLink::radiosChanged);

    // I comandi del pannello escono dalla stessa connessione di tutti gli altri.
    m_controls.setSender([this](const QString& command, FlexRadioControls::Reply reply) {
        if (m_api.isConnected())
            m_api.send(command, std::move(reply));
    });

    connect(&m_api, &FlexApiClient::connected,    this, &FlexRadioLink::onApiConnected);
    connect(&m_api, &FlexApiClient::disconnected, this, &FlexRadioLink::onApiDisconnected);
    connect(&m_api, &FlexApiClient::boundToStation, this, [this](const QString& station) {
        setStatusText(tr("Sharing %1 with %2").arg(m_radio.displayName(), station));
        emit linkedChanged();
    });
    connect(&m_api, &FlexApiClient::statusReceived, this, &FlexRadioLink::onStatus);
    connect(&m_api, &FlexApiClient::errorOccurred, this, [this](const QString& message) {
        setStatusText(tr("FlexRadio: %1").arg(message));
    });
    connect(&m_api, &FlexApiClient::radioMessage, this, [this](const QString& text, bool isError) {
        if (isError)
            setStatusText(tr("FlexRadio: %1").arg(text));
    });

    connect(&m_vita, &FlexVitaStream::audioReceived, this, &FlexRadioLink::onAudio);
    connect(&m_vita, &FlexVitaStream::metersReceived, this, &FlexRadioLink::onMeters);
    connect(&m_vita, &FlexVitaStream::errorOccurred, this, [this](const QString& message) {
        setStatusText(message);
    });

    // La coda di trasmissione si e' svuotata: se il PTT aspettava solo quello,
    // si rilascia. Arriva dal thread della trasmissione.
    m_vita.pacer().setDrainedCallback([this] {
        if (!m_pttOffPending.load())
            return;
        QMetaObject::invokeMethod(this, [this] {
            // Un istante di margine: l'ultimo pacchetto e' appena partito e la
            // radio lo deve ancora suonare.
            QTimer::singleShot(40, this, [this] {
                if (m_pttOffPending.load())
                    sendPttOff();
            });
        }, Qt::QueuedConnection);
    });

    m_clock.start();
    m_pttGuard.setInterval(250);
    connect(&m_pttGuard, &QTimer::timeout, this, &FlexRadioLink::checkPttGuard);

    m_releaseCheck.setSingleShot(true);
    m_releaseCheck.setInterval(1000);
    connect(&m_releaseCheck, &QTimer::timeout, this, &FlexRadioLink::checkRelease);

    m_pttOffGuard.setSingleShot(true);
    m_pttOffGuard.setInterval(1500);
    connect(&m_pttOffGuard, &QTimer::timeout, this, [this] {
        if (m_pttOffPending.load()) {
            traceNote(QStringLiteral("la coda di trasmissione non si e' svuotata: rilascio il PTT"));
            sendPttOff();
        }
    });

    // All'uscita del programma, finche' c'e' ancora il ciclo degli eventi: il
    // distruttore puo' arrivare tardi, o non arrivare affatto.
    if (auto* app = QCoreApplication::instance())
        connect(app, &QCoreApplication::aboutToQuit, this, &FlexRadioLink::shutdownNow);

    m_reconnect.setInterval(5000);
    connect(&m_reconnect, &QTimer::timeout, this, [this] {
        if (!m_wantConnected) {
            m_reconnect.stop();
            return;
        }
        if (m_api.state() == LinkState::Disconnected || m_api.state() == LinkState::Failed) {
            traceNote(QStringLiteral("riprovo il collegamento"));
            m_api.connectToHost(m_radio.address, m_radio.port);
        }
    });

    QSettings settings;
    settings.beginGroup(QStringLiteral("FlexRadio"));
    m_daxChannel     = std::clamp(settings.value(QStringLiteral("daxChannel"), 1).toInt(), 1, 8);
    m_preferredSlice = settings.value(QStringLiteral("slice")).toString().trimmed().toUpper();
    m_daxRxGain      = std::clamp(settings.value(QStringLiteral("daxRxGain"), 50).toInt(), 0, 100);
    m_daxTxGain      = std::clamp(settings.value(QStringLiteral("daxTxGain"), 50).toInt(), 0, 100);
    settings.endGroup();

    m_statusText = tr("Not connected");
}

FlexRadioLink::~FlexRadioLink()
{
    shutdownNow();
}

void FlexRadioLink::shutdownNow()
{
    if (!m_api.isConnected())
        return;
    // Il PTT prima di tutto: un programma che esce in trasmissione lascerebbe
    // la radio a trasmettere finche' non scatta il suo timeout.
    m_vita.pacer().truncate(0);
    const FlexApiClient::Reply ack = [](int, const QString&) {};
    if (m_transmitting || m_pttRequested || m_pttOffPending.load()) {
        traceNote(QStringLiteral("uscita durante la trasmissione: rilascio il PTT"));
        m_api.send(QStringLiteral("xmit 0"), ack);
        m_pttRequested = false;
        m_pttOffPending = false;
        // Prima di tutto il resto: che la radio l'abbia letto.
        m_api.waitForReplies(400);
    }
    m_wantConnected = false;
    tearDownStreams();
    m_api.waitForReplies(400);
    m_api.disconnectFromRadio();
}

void FlexRadioLink::setStatusText(const QString& text)
{
    if (m_statusText == text)
        return;
    m_statusText = text;
    traceNote(QStringLiteral("stato: %1").arg(text));
    emit statusChanged();
}

void FlexRadioLink::setWarning(const QString& text)
{
    if (m_warning == text)
        return;
    m_warning = text;
    if (!text.isEmpty())
        traceNote(QStringLiteral("avviso: %1").arg(text));
    emit statusChanged();
}

QString FlexRadioLink::tracePath() const
{
    return FlexTrace::instance().folder();
}

void FlexRadioLink::saveSettings() const
{
    QSettings settings;
    settings.beginGroup(QStringLiteral("FlexRadio"));
    settings.setValue(QStringLiteral("daxChannel"), m_daxChannel);
    settings.setValue(QStringLiteral("slice"), m_preferredSlice);
    settings.setValue(QStringLiteral("daxRxGain"), m_daxRxGain);
    settings.setValue(QStringLiteral("daxTxGain"), m_daxTxGain);
    if (!m_radio.address.isNull())
        settings.setValue(QStringLiteral("lastAddress"), m_radio.address.toString());
    settings.endGroup();
}

QString FlexRadioLink::lastAddress() const
{
    QSettings settings;
    return settings.value(QStringLiteral("FlexRadio/lastAddress")).toString();
}

// ── scoperta e collegamento ─────────────────────────────────────────────────

void FlexRadioLink::startDiscovery()
{
    if (!m_discovery.start())
        setStatusText(tr("Cannot listen for FlexRadio announcements on UDP 4992"));
    emit radiosChanged();
}

void FlexRadioLink::stopDiscovery()
{
    m_discovery.stop();
    emit radiosChanged();
}

QVariantList FlexRadioLink::radios() const
{
    QVariantList list;
    for (const RadioInfo& r : m_discovery.radios()) {
        list.append(QVariantMap{
            {QStringLiteral("serial"), r.serial},
            {QStringLiteral("model"), r.model},
            {QStringLiteral("nickname"), r.nickname},
            {QStringLiteral("callsign"), r.callsign},
            {QStringLiteral("name"), r.displayName()},
            {QStringLiteral("address"), r.address.toString()},
            {QStringLiteral("version"), r.version},
            {QStringLiteral("inUse"), r.inUse},
            {QStringLiteral("guiClients"), r.guiClients.join(QStringLiteral(", "))},
        });
    }
    return list;
}

void FlexRadioLink::connectToSerial(const QString& serial)
{
    for (const RadioInfo& r : m_discovery.radios()) {
        if (r.serial == serial) {
            connectTo(r);
            return;
        }
    }
    setStatusText(tr("That FlexRadio is no longer announcing itself"));
}

void FlexRadioLink::connectToAddress(const QString& host)
{
    // Per una radio in un'altra sottorete (VPN, rete di stazione instradata),
    // dove gli annunci non arrivano. "indirizzo:porta" per una porta diversa
    // dalla 4992 (una radio simulata, un inoltro).
    QString text = host.trimmed();
    quint16 port = 4992;
    const int colon = text.lastIndexOf(QLatin1Char(':'));
    if (colon > 0) {
        bool ok = false;
        const uint p = text.mid(colon + 1).toUInt(&ok);
        if (ok && p > 0 && p < 65536) {
            port = static_cast<quint16>(p);
            text = text.left(colon);
        }
    }
    const QHostAddress address(text);
    if (address.isNull() || address.protocol() != QAbstractSocket::IPv4Protocol) {
        setStatusText(tr("Not a valid IPv4 address: %1").arg(host));
        return;
    }
    RadioInfo radio;
    radio.address = address;
    radio.port    = port;
    radio.model   = address.toString();
    connectTo(radio);
}

void FlexRadioLink::connectTo(const RadioInfo& radio)
{
    const bool busy = m_api.isConnected() || m_api.state() == LinkState::Connecting
                      || m_api.state() == LinkState::Handshaking;
    // Un secondo clic sulla stessa radio (elenco e pulsante Connetti) non deve
    // chiudere e riaprire il collegamento: lo faceva ogni volta, con il flusso
    // DAX rifatto da capo.
    if (busy && m_wantConnected && radio.address == m_radio.address && radio.port == m_radio.port) {
        traceNote(QStringLiteral("gia' collegato (o in collegamento) a %1: richiesta ignorata")
                      .arg(radio.address.toString()));
        return;
    }
    if (busy)
        disconnectFromRadio();
    m_radio = radio;
    m_wantConnected = true;
    setWarning(QString());
    m_reconnect.start();
    saveSettings();
    setStatusText(tr("Connecting to %1...").arg(radio.displayName()));
    m_api.connectToHost(radio.address, radio.port);
    emit linkedChanged();
}

void FlexRadioLink::disconnectFromRadio()
{
    m_wantConnected = false;
    m_reconnect.stop();
    if (m_api.isConnected()) {
        if (m_transmitting || m_pttRequested) {
            m_vita.pacer().truncate(0);
            sendPttOff();
        }
        tearDownStreams();
        m_api.closeAfterReplies(500);
    } else {
        m_api.disconnectFromRadio();
    }
    m_slice = SliceState{};
    m_knownSlices.clear();
    m_audioSeen = false;
    setStatusText(tr("Not connected"));
    emit linkedChanged();
    emit stateChanged();
}

void FlexRadioLink::onApiConnected()
{
    setStatusText(m_api.boundTo().isEmpty()
                      ? tr("Connected to %1").arg(m_radio.displayName())
                      : tr("Sharing %1 with %2").arg(m_radio.displayName(), m_api.boundTo()));
    bringUpStreams();
    armSliceWatch();
    // Con un FlexRadio in rete si cerca anche il Tuner Genius XL della stazione.
    m_tuner.start();
    emit linkedChanged();
}

void FlexRadioLink::onApiDisconnected()
{
    m_tuner.stop();
    m_rxStreamId = 0;
    m_txStreamId = 0;
    m_slice = SliceState{};
    m_txDaxEnabled = false;
    m_daxRxBound = false;
    m_daxTxBound = false;
    m_audioSeen = false;
    noteTransmitting(false);
    m_radioTune = false;
    m_txHandle = 0;
    m_pttRequested = false;
    m_pttOffPending = false;
    m_guardReleased = false;
    m_pttGuard.stop();
    m_txClaimed = false;
    m_foreignTxBefore = 0;
    m_daxStreams.clear();
    m_foreignDaxOwners.clear();
    m_createdSlice = -1;
    m_awaitingOwnSlice = false;
    m_levelMeterBySlice.clear();
    m_knownSlices.clear();
    m_controls.reset();
    m_audioWatch.stop();
    m_sliceWatch.stop();
    m_pttOffGuard.stop();
    m_vita.stop();
    setStatusText(m_wantConnected ? tr("Connection to %1 lost, retrying...").arg(m_radio.displayName())
                                  : tr("Not connected"));
    emit linkedChanged();
    emit stateChanged();
}

void FlexRadioLink::armSliceWatch()
{
    m_sliceWatch.setSingleShot(true);
    m_sliceWatch.setInterval(4000);
    disconnect(&m_sliceWatch, nullptr, this, nullptr);
    connect(&m_sliceWatch, &QTimer::timeout, this, [this] {
        if (m_slice.index >= 0)
            return;
        // Nessuna slice attiva o in trasmissione: si prende la prima in uso,
        // se c'e' (e se l'operatore non ne ha chiesta una precisa).
        if (m_preferredSlice.isEmpty()) {
            for (auto it = m_knownSlices.constBegin(); it != m_knownSlices.constEnd(); ++it) {
                if (it->value(QStringLiteral("in_use"), QStringLiteral("1")) == QLatin1String("1")) {
                    adoptSlice(it.key(), *it);
                    applySliceStatus(it.key(), *it);
                    return;
                }
            }
        } else if (!m_knownSlices.isEmpty()) {
            setStatusText(tr("Slice %1 is not open on %2").arg(m_preferredSlice, m_radio.displayName()));
            return;
        }
        if (!m_api.boundTo().isEmpty()) {
            setStatusText(tr("%1 has no slice to use - open one in SmartSDR")
                              .arg(m_api.boundTo()));
            return;
        }
        // Radio libera e nessuna slice: chi arriva per primo se la apre.
        createOwnSlice();
    });
    m_sliceWatch.start();
}

void FlexRadioLink::createOwnSlice()
{
    if (m_awaitingOwnSlice || m_createdSlice >= 0)
        return;
    m_awaitingOwnSlice = true;
    traceNote(QStringLiteral("nessuna slice sulla radio: ne apro una"));
    setStatusText(tr("Opening a slice on %1...").arg(m_radio.displayName()));
    m_api.send(QStringLiteral("slice create mode=DIGU"), [this](int code, const QString& body) {
        if (code != 0) {
            m_awaitingOwnSlice = false;
            setStatusText(tr("The radio has no slice and would not open one"));
            return;
        }
        bool ok = false;
        const int index = body.trimmed().section(QLatin1Char(' '), 0, 0).toInt(&ok);
        if (ok)
            m_createdSlice = index;
    });
}

// ── flussi DAX ──────────────────────────────────────────────────────────────

void FlexRadioLink::bringUpStreams()
{
    // I dati vanno alla 4991, non alla porta dei comandi.
    m_vita.setRadioEndpoint(m_radio.address, FlexVitaStream::kVitaDataPort);
    if (!m_vita.start()) {
        setStatusText(tr("Could not open the audio transport"));
        return;
    }
    m_decimator.reset();
    m_interpolator.reset();
    m_rxBatch.clear();
    m_audioSeen  = false;
    m_daxRxBound = false;
    m_daxTxBound = false;
    // I flussi degli altri programmi possono essere gia' arrivati (rispondono
    // alle iscrizioni): si azzerano alla perdita della radio, non qui.
    m_txClaimed = false;
    m_txClaimUnsupported = false;
    m_daxContested = false;
    m_daxResets.clear();
    m_lastDaxAssertMs = -1;

    m_api.send(QStringLiteral("client udpport %1").arg(m_vita.boundPort()),
               [this](int code, const QString&) {
                   if (code != 0) {
                       setStatusText(tr("The radio rejected the UDP port registration"));
                       return;
                   }
                   createDaxReceiveStream();
                   createDaxTransmitStream();
               });

    m_audioWatch.setSingleShot(true);
    m_audioWatch.setInterval(8000);
    disconnect(&m_audioWatch, nullptr, this, nullptr);
    connect(&m_audioWatch, &QTimer::timeout, this, [this] {
        if (m_audioSeen)
            return;
        setStatusText(tr("No audio on DAX channel %1 - check the DAX channel of the slice in SmartSDR")
                          .arg(m_daxChannel));
    });
    m_audioWatch.start();
}

void FlexRadioLink::createDaxReceiveStream()
{
    const int channel = m_daxChannel;
    m_api.send(QStringLiteral("stream create type=dax_rx dax_channel=%1").arg(channel),
               [this, channel](int code, const QString& body) {
                   if (code != 0) {
                       setStatusText(tr("The radio would not open DAX channel %1 (code 0x%2)")
                                         .arg(channel).arg(code, 0, 16));
                       return;
                   }
                   const quint32 id = parseStreamId(body);
                   if (id != 0) {
                       m_rxStreamId = id;
                       m_vita.setAudioStreamId(id);
                   }
                   bindDaxToSlice();
               });
}

void FlexRadioLink::createDaxTransmitStream()
{
    m_api.send(QStringLiteral("stream create type=dax_tx"), [this](int code, const QString& body) {
        if (code != 0) {
            setStatusText(tr("Could not create the DAX transmit stream (code 0x%1)").arg(code, 0, 16));
            return;
        }
        const quint32 id = parseStreamId(body);
        if (id != 0) {
            m_txStreamId = id;
            m_vita.setTransmitStreamId(id);
            traceNote(QStringLiteral("flusso DAX di trasmissione %1").arg(hexId(id)));
            claimDaxTransmit();
        }
        // Da qui l'audio di trasmissione viene da noi e non dal microfono. Si
        // rimette com'era scollegandosi.
        if (!m_txDaxEnabled) {
            m_api.send(QStringLiteral("transmit set dax=1"));
            m_txDaxEnabled = true;
        }
        bindDaxToSlice();
        emit statusChanged();
        emit stateChanged();
    });
}

void FlexRadioLink::bindDaxToSlice()
{
    if (m_slice.index < 0)
        return;

    if (m_slice.daxChannel > 0 && m_slice.daxChannel != m_daxChannel && !m_daxContested) {
        // La slice ha gia' il suo canale: si segue quello invece di imporne un
        // altro alla stazione che sta usando la radio.
        const int wanted = m_slice.daxChannel;
        traceNote(QStringLiteral("la slice %1 e' sul canale DAX %2, non %3: seguo la slice")
                      .arg(m_slice.letter).arg(wanted).arg(m_daxChannel));
        m_daxChannel = wanted;
        emit settingsChanged();
        if (m_rxStreamId) {
            m_api.send(QStringLiteral("stream remove %1").arg(hexId(m_rxStreamId)));
            m_rxStreamId = 0;
            m_vita.setAudioStreamId(0);
        }
        m_daxRxBound = false;
        m_daxTxBound = false;
        m_audioSeen = false;
        createDaxReceiveStream();
        return;
    }
    if (m_slice.daxChannel <= 0) {
        // Nessun canale assegnato: senza, dal rubinetto non esce niente.
        assertSliceDax();
    }

    if (!m_daxTxBound) {
        m_daxTxBound = true;
        m_api.send(QStringLiteral("dax audio set %1 slice=%2 tx=1").arg(m_daxChannel).arg(m_slice.index));
    }
    if (m_rxStreamId != 0 && !m_daxRxBound) {
        m_daxRxBound = true;
        m_api.send(QStringLiteral("audio stream %1 slice %2 gain %3")
                       .arg(hexId(m_rxStreamId)).arg(m_slice.index).arg(m_daxRxGain));
        setStatusText(tr("Receiving %1 slice %2 on DAX %3")
                          .arg(m_radio.displayName(), m_slice.letter).arg(m_daxChannel));
    }
}

// Il canale DAX sulla slice, al piu' una volta ogni due secondi: con un altro
// programma DAX che lo toglie ogni volta, rimetterlo subito diventa una gara
// infinita (13 comandi al secondo, e nessuno dei due riceve niente).
void FlexRadioLink::assertSliceDax()
{
    if (m_slice.index < 0 || m_slice.daxChannel > 0 || m_daxContested || !m_api.isConnected())
        return;
    const qint64 now = m_clock.elapsed();
    if (m_lastDaxAssertMs >= 0 && now - m_lastDaxAssertMs < kDaxAssertGapMs) {
        if (!m_daxRetryScheduled) {
            m_daxRetryScheduled = true;
            const int waitMs = static_cast<int>(kDaxAssertGapMs - (now - m_lastDaxAssertMs));
            QTimer::singleShot(waitMs, this, [this] {
                m_daxRetryScheduled = false;
                assertSliceDax();
            });
        }
        return;
    }
    m_lastDaxAssertMs = now;
    m_api.send(QStringLiteral("slice set %1 dax=%2").arg(m_slice.index).arg(m_daxChannel));
}

// Il canale DAX e' stato tolto alla slice (o cambiato) da qualcun altro mentre
// lo usavamo. Una volta puo' essere l'operatore in SmartSDR; tre volte in
// mezzo minuto e' un altro programma che lo vuole per se'.
void FlexRadioLink::noteDaxTakenAway(int newChannel)
{
    const qint64 now = m_clock.elapsed();
    m_daxResets.append(now);
    while (!m_daxResets.isEmpty() && now - m_daxResets.first() > kDaxResetWindowMs)
        m_daxResets.removeFirst();
    traceNote(QStringLiteral("il canale DAX della slice %1 e' passato da %2 a %3 senza di noi (%4 volte in %5 s)")
                  .arg(m_slice.letter).arg(m_daxChannel).arg(newChannel)
                  .arg(m_daxResets.size()).arg(kDaxResetWindowMs / 1000));
    if (m_daxContested || m_daxResets.size() < kDaxResetsToGiveUp)
        return;
    m_daxContested = true;
    QString who;
    for (quint32 owner : std::as_const(m_foreignDaxOwners))
        who += (who.isEmpty() ? QString() : QStringLiteral(", ")) + hexId(owner);
    setWarning(who.isEmpty()
        ? tr("Another program keeps taking DAX channel %1 away from slice %2. Decodium stops fighting over it: "
             "close SmartSDR DAX (or the other DAX program) and connect again.")
              .arg(m_daxChannel).arg(m_slice.letter)
        : tr("Another DAX program on this radio (client %3, probably SmartSDR DAX) keeps taking DAX channel %1 "
             "away from slice %2. Decodium stops fighting over it: close that program and connect again.")
              .arg(m_daxChannel).arg(m_slice.letter, who));
    setStatusText(tr("DAX channel %1 is taken by another program").arg(m_daxChannel));
}

// Il nostro flusso dax_tx diventa quello da cui la radio trasmette. Con piu'
// programmi DAX sulla stessa stazione lo e' uno solo (tx=1): senza questo il
// PTT chiude e la radio manda l'audio di un altro, o niente.
void FlexRadioLink::claimDaxTransmit()
{
    if (m_txStreamId == 0 || m_txClaimUnsupported || !m_api.isConnected())
        return;
    if (m_foreignTxBefore == 0) {
        for (auto it = m_daxStreams.constBegin(); it != m_daxStreams.constEnd(); ++it) {
            if (it->type == QLatin1String("dax_tx") && it->tx && it.key() != m_txStreamId
                && it->owner != 0 && it->owner != m_api.clientHandle()) {
                m_foreignTxBefore = it.key();
                traceNote(QStringLiteral("la trasmissione DAX era del flusso %1 (client %2): la prendo e la rendo "
                                         "scollegandomi").arg(hexId(it.key()), hexId(it->owner)));
                break;
            }
        }
    }
    m_api.send(QStringLiteral("stream set %1 tx=1").arg(hexId(m_txStreamId)),
               [this](int code, const QString& body) {
                   if (code != 0) {
                       m_txClaimUnsupported = true;
                       traceNote(QStringLiteral("la radio rifiuta \"stream set tx=1\" (0x%1 %2)")
                                     .arg(code, 0, 16).arg(body));
                       return;
                   }
                   m_txClaimed = true;
               });
}

// Un flusso DAX di un altro programma: lo si segnala una volta, se tocca la
// nostra slice (stesso canale) o la trasmissione.
void FlexRadioLink::noteForeignDax(quint32 id)
{
    const DaxStream info = m_daxStreams.value(id);
    const bool sameChannel = info.type == QLatin1String("dax_rx") && info.channel == m_daxChannel;
    const bool transmit = info.type == QLatin1String("dax_tx");
    if (!sameChannel && !transmit)
        return;
    if (transmit && info.tx && m_txClaimed) {
        m_txClaimed = false;
        traceNote(QStringLiteral("il client %1 si e' ripreso la trasmissione DAX (flusso %2): la riprendo al "
                                 "prossimo PTT").arg(hexId(info.owner), hexId(id)));
    }
    if (info.owner == 0 || m_foreignDaxOwners.contains(info.owner))
        return;
    m_foreignDaxOwners.insert(info.owner);
    traceNote(QStringLiteral("un altro programma DAX (client %1) sulla radio: %2")
                  .arg(hexId(info.owner),
                       sameChannel ? QStringLiteral("ascolta il canale DAX %1").arg(m_daxChannel)
                                   : QStringLiteral("ha un flusso di trasmissione DAX%1")
                                         .arg(info.tx ? QStringLiteral(" attivo") : QString())));
    if (m_warning.isEmpty())
        setWarning(tr("Another DAX program (client %1, probably SmartSDR DAX) is connected to this radio. "
                      "Decodium does not need it: if receive or transmit audio misbehaves, close it.")
                       .arg(hexId(info.owner)));
}

void FlexRadioLink::noteStreamStatus(const QString& object, const QMap<QString, QString>& kvs)
{
    // "stream 0x2000000 type=dax_rx dax_channel=1 ...": la risposta al comando
    // dice la stessa cosa ma puo' arrivare dopo i primi pacchetti.
    const quint32 id = parseStreamId(object.mid(7));
    if (id == 0)
        return;
    if (kvs.contains(QStringLiteral("removed"))) {
        m_daxStreams.remove(id);
        if (id == m_foreignTxBefore)
            m_foreignTxBefore = 0;
        if (id == m_rxStreamId) {
            m_rxStreamId = 0;
            m_vita.setAudioStreamId(0);
        }
        if (id == m_txStreamId) {
            m_txStreamId = 0;
            m_vita.setTransmitStreamId(0);
            emit statusChanged();
        }
        return;
    }
    // Lo stato arriva anche a pezzi: si tiene quello intero di ogni flusso.
    const QString type = kvs.value(QStringLiteral("type"));
    if (!type.isEmpty() && type != QLatin1String("dax_rx") && type != QLatin1String("dax_tx"))
        return;
    if (type.isEmpty() && !m_daxStreams.contains(id))
        return;
    DaxStream& info = m_daxStreams[id];
    if (!type.isEmpty())
        info.type = type;
    if (kvs.contains(QStringLiteral("client_handle")))
        info.owner = parseStreamId(kvs.value(QStringLiteral("client_handle")));
    if (kvs.contains(QStringLiteral("dax_channel")))
        info.channel = kvs.value(QStringLiteral("dax_channel")).toInt();
    if (kvs.contains(QStringLiteral("tx")))
        info.tx = kvs.value(QStringLiteral("tx")) == QLatin1String("1");
    // Senza proprietario dichiarato si considera nostro.
    const bool ours = info.owner == 0 || info.owner == m_api.clientHandle();

    if (info.type == QLatin1String("dax_rx")) {
        if (!ours) {
            noteForeignDax(id);
            return;
        }
        if (info.channel != m_daxChannel)
            return;
        if (m_rxStreamId != id) {
            m_rxStreamId = id;
            m_vita.setAudioStreamId(id);
        }
        bindDaxToSlice();
    } else if (info.type == QLatin1String("dax_tx")) {
        if (!ours) {
            noteForeignDax(id);
            return;
        }
        if (m_txStreamId != id) {
            m_txStreamId = id;
            m_vita.setTransmitStreamId(id);
            emit statusChanged();
        }
        if (kvs.contains(QStringLiteral("tx")) && info.tx != m_txClaimed) {
            m_txClaimed = info.tx;
            traceNote(info.tx ? QStringLiteral("il nostro flusso DAX di trasmissione e' quello attivo")
                              : QStringLiteral("il nostro flusso DAX di trasmissione non e' quello attivo"));
        }
    }
}

void FlexRadioLink::tearDownStreams()
{
    traceNote(QStringLiteral("chiudo: %1 pacchetti ricevuti, %2 persi, %3 mandati, %4 giri in ritardo")
                  .arg(m_vita.packetsReceived())
                  .arg(m_vita.packetsLost())
                  .arg(m_vita.packetsSent())
                  .arg(m_vita.pacer().lateTicks()));
    m_audioWatch.stop();
    // Con una risposta attesa: si chiude solo dopo che la radio li ha letti.
    const FlexApiClient::Reply ack = [](int, const QString&) {};
    if (m_createdSlice >= 0) {
        m_api.send(QStringLiteral("slice remove %1").arg(m_createdSlice), ack);
        m_createdSlice = -1;
    }
    m_awaitingOwnSlice = false;
    if (m_txDaxEnabled && m_txDaxBefore != 1) {
        // La radio torna a prendere l'audio di trasmissione dal microfono.
        m_api.send(QStringLiteral("transmit set dax=0"), ack);
    }
    m_txDaxEnabled = false;
    if (m_foreignTxBefore != 0 && m_daxStreams.contains(m_foreignTxBefore)) {
        // La trasmissione DAX torna a chi l'aveva prima di noi.
        traceNote(QStringLiteral("rendo la trasmissione DAX al flusso %1").arg(hexId(m_foreignTxBefore)));
        m_api.send(QStringLiteral("stream set %1 tx=1").arg(hexId(m_foreignTxBefore)), ack);
    }
    m_foreignTxBefore = 0;
    m_txClaimed = false;
    if (m_rxStreamId)
        m_api.send(QStringLiteral("stream remove %1").arg(hexId(m_rxStreamId)), ack);
    if (m_txStreamId)
        m_api.send(QStringLiteral("stream remove %1").arg(hexId(m_txStreamId)), ack);
    m_rxStreamId = 0;
    m_txStreamId = 0;
    m_daxRxBound = false;
    m_daxTxBound = false;
    m_vita.stop();
}

// ── stato dalla radio ───────────────────────────────────────────────────────

void FlexRadioLink::onStatus(const QString& object, const QMap<QString, QString>& kvs)
{
    // Scollegandosi la radio risponde ancora agli ultimi comandi: quello che
    // racconta non deve riportare in uso una slice appena lasciata.
    if (!m_wantConnected)
        return;
    if (object == QLatin1String("transmit") || object == QLatin1String("radio")
        || object == QLatin1String("atu") || object == QLatin1String("profile tx"))
        m_controls.applyStatus(object, kvs);
    if (object.startsWith(QLatin1String("slice "))) {
        applySliceStatus(object.mid(6).toInt(), kvs);
        return;
    }
    if (object.startsWith(QLatin1String("stream "))) {
        noteStreamStatus(object, kvs);
        return;
    }
    if (object == QLatin1String("transmit")) {
        const auto dax = kvs.constFind(QStringLiteral("dax"));
        if (dax != kvs.constEnd() && m_txDaxBefore < 0 && !m_txDaxEnabled)
            m_txDaxBefore = dax->toInt();
        // Il DAX di trasmissione spento da fuori (il tasto DAX di SmartSDR): il
        // PTT successivo aprirebbe il microfono invece di mandare il nostro
        // audio. Lo si rimette con il prossimo PTT (keyUp), non subito: chi l'ha
        // spento non deve trovarselo riacceso mentre non trasmettiamo.
        if (dax != kvs.constEnd() && m_txDaxEnabled && dax->toInt() == 0) {
            m_txDaxEnabled = false;
            traceNote(QStringLiteral("il DAX di trasmissione e' stato spento da fuori: lo rimetto al prossimo PTT"));
        }
        const auto mox = kvs.constFind(QStringLiteral("mox"));
        if (mox != kvs.constEnd()) {
            noteTransmitting(*mox == QLatin1String("1"));
        }
        const auto tune = kvs.constFind(QStringLiteral("tune"));
        if (tune != kvs.constEnd())
            m_radioTune = (*tune == QLatin1String("1"));
        return;
    }
    if (object == QLatin1String("interlock")) {
        const auto handle = kvs.constFind(QStringLiteral("tx_client_handle"));
        if (handle != kvs.constEnd())
            m_txHandle = handle->toUInt(nullptr, 16);
        const auto st = kvs.constFind(QStringLiteral("state"));
        if (st != kvs.constEnd())
            noteTransmitting(*st == QLatin1String("TRANSMITTING") || *st == QLatin1String("PTT_REQUESTED"));
        return;
    }
    if (object == QLatin1String("meter")) {
        m_controls.applyMeterDefinitions(kvs);
        // "7.src=SLC 7.num=0 7.nam=LEVEL": il LEVEL di una slice e' il suo S-meter.
        for (auto it = kvs.constBegin(); it != kvs.constEnd(); ++it) {
            if (!it.key().endsWith(QLatin1String(".nam")) || it.value() != QLatin1String("LEVEL"))
                continue;
            const QString id = it.key().section(QLatin1Char('.'), 0, 0);
            if (kvs.value(id + QStringLiteral(".src")) != QLatin1String("SLC"))
                continue;
            m_levelMeterBySlice.insert(kvs.value(id + QStringLiteral(".num")).toInt(),
                                       static_cast<quint16>(id.toUInt()));
        }
    }
}

bool FlexRadioLink::adoptable(const QMap<QString, QString>& kvs) const
{
    if (kvs.value(QStringLiteral("in_use"), QStringLiteral("1")) != QLatin1String("1"))
        return false;
    const QString letter = kvs.value(QStringLiteral("index_letter")).toUpper();
    if (!m_preferredSlice.isEmpty())
        return letter == m_preferredSlice;
    // Da se': la slice attiva di SmartSDR, o quella che trasmette.
    return kvs.value(QStringLiteral("active")) == QLatin1String("1")
        || kvs.value(QStringLiteral("tx")) == QLatin1String("1");
}

void FlexRadioLink::adoptSlice(int index, const QMap<QString, QString>& kvs)
{
    m_slice = SliceState{};
    m_slice.index = index;
    m_slice.letter = kvs.value(QStringLiteral("index_letter"), QString::number(index)).toUpper();
    m_sliceWatch.stop();
    if (m_awaitingOwnSlice) {
        m_awaitingOwnSlice = false;
        if (m_createdSlice < 0)
            m_createdSlice = index;
    }
    traceNote(QStringLiteral("uso la slice %1 (indice %2)").arg(m_slice.letter).arg(index));
    emit linkedChanged();
}

void FlexRadioLink::applySliceStatus(int index, const QMap<QString, QString>& update)
{
    // Lo stato arriva a pezzi: si tiene quello intero di ogni slice.
    QMap<QString, QString>& known = m_knownSlices[index];
    if (&update != &known) {
        for (auto it = update.constBegin(); it != update.constEnd(); ++it)
            known.insert(it.key(), it.value());
    }
    const QMap<QString, QString> kvs = update;
    if (index != m_slice.index && known.value(QStringLiteral("in_use")) == QLatin1String("0")) {
        m_knownSlices.remove(index);
        return;
    }

    if (m_slice.index < 0) {
        const bool own = m_awaitingOwnSlice
            && known.value(QStringLiteral("in_use"), QStringLiteral("1")) == QLatin1String("1");
        if (!own && !adoptable(known))
            return;
        adoptSlice(index, known);
        if (&update != &known) {
            // Alla prima volta valgono tutti i campi gia' noti, non solo gli ultimi.
            applySliceStatus(index, known);
            return;
        }
    }
    if (index != m_slice.index)
        return;

    if (kvs.value(QStringLiteral("in_use"), QStringLiteral("1")) == QLatin1String("0")) {
        traceNote(QStringLiteral("la slice %1 non c'e' piu'").arg(m_slice.letter));
        m_slice = SliceState{};
        m_knownSlices.remove(index);
        m_controls.setSlice(-1, {});
        m_daxRxBound = false;
        m_daxTxBound = false;
        setStatusText(tr("The slice in use was closed"));
        armSliceWatch();
        emit linkedChanged();
        emit stateChanged();
        return;
    }

    // I controlli del pannello seguono la slice in uso: la prima volta con tutto
    // quello che se ne sa, poi con gli aggiornamenti.
    if (m_controls.sliceIndex() != index)
        m_controls.setSlice(index, known);
    else
        m_controls.applySliceUpdate(kvs);

    bool changed = false;
    const auto freq = kvs.constFind(QStringLiteral("RF_frequency"));
    if (freq != kvs.constEnd()) {
        bool ok = false;
        const double mhz = freq->toDouble(&ok);
        if (ok && mhz != m_slice.frequencyMhz) {
            m_slice.frequencyMhz = mhz;
            changed = true;
        }
    }
    const auto mode = kvs.constFind(QStringLiteral("mode"));
    if (mode != kvs.constEnd() && *mode != m_slice.mode) {
        m_slice.mode = *mode;
        changed = true;
    }
    const auto letter = kvs.constFind(QStringLiteral("index_letter"));
    if (letter != kvs.constEnd() && letter->toUpper() != m_slice.letter) {
        m_slice.letter = letter->toUpper();
        changed = true;
    }
    const auto tx = kvs.constFind(QStringLiteral("tx"));
    if (tx != kvs.constEnd())
        m_slice.transmitSlice = (*tx == QLatin1String("1"));
    const auto active = kvs.constFind(QStringLiteral("active"));
    if (active != kvs.constEnd())
        m_slice.active = (*active == QLatin1String("1"));
    const auto dax = kvs.constFind(QStringLiteral("dax"));
    bool rebind = false;
    if (dax != kvs.constEnd()) {
        const int channel = dax->toInt();
        if (channel != m_slice.daxChannel) {
            // Tolto o cambiato mentre ricevevamo su quel canale.
            if (m_slice.daxChannel == m_daxChannel && m_rxStreamId != 0)
                noteDaxTakenAway(channel);
            m_slice.daxChannel = channel;
            rebind = true;
        }
    }
    if (rebind || !m_daxTxBound || (!m_daxRxBound && m_rxStreamId != 0))
        bindDaxToSlice();
    if (changed)
        emit stateChanged();
}

void FlexRadioLink::onMeters(const QHash<quint16, qint16>& meters)
{
    m_controls.applyMeterValues(meters);
    if (m_slice.index < 0)
        return;
    const quint16 id = m_levelMeterBySlice.value(m_slice.index, 0);
    if (id == 0)
        return;
    const auto it = meters.constFind(id);
    if (it == meters.constEnd())
        return;
    // I meter in dBm arrivano in 1/128 di dB.
    const double dbm = static_cast<double>(*it) / 128.0;
    if (std::abs(dbm - m_signalDbm) >= 0.5) {
        m_signalDbm = dbm;
        emit stateChanged();
    }
}

void FlexRadioLink::onAudio(const std::vector<float>& mono24k)
{
    if (!m_audioSeen) {
        m_audioSeen = true;
        m_audioWatch.stop();
        traceNote(QStringLiteral("primo pacchetto audio DAX: la ricezione funziona"));
        // Il controllo a 8 s puo' aver gia' scritto "nessun audio": l'audio
        // arrivato dopo lo smentisce.
        setStatusText(tr("Receiving %1 slice %2 on DAX %3")
                          .arg(m_radio.displayName(), m_slice.letter).arg(m_daxChannel));
        emit statusChanged();
        emit stateChanged();
    }
    m_rx12k.clear();
    m_decimator.process(mono24k.data(), mono24k.size(), m_rx12k);
    for (float v : m_rx12k) {
        const float scaled = v * 32767.0f;
        m_rxBatch.append(static_cast<short>(std::clamp(scaled, -32768.0f, 32767.0f)));
    }
    if (m_rxBatch.size() >= kRxBatchSamples) {
        const quint64 ts = nowNs();
        emit rxAudioProduced(m_rxBatch, ts, m_rxStreamId);
        emit rxAudio(m_rxBatch, ts);
        m_rxBatch.clear();
    }
}

// ── comandi verso la radio ──────────────────────────────────────────────────

void FlexRadioLink::setFrequency(qint64 hz)
{
    if (m_slice.index < 0 || hz <= 0)
        return;
    const double mhz = static_cast<double>(hz) / 1.0e6;
    // autopan=1: se la frequenza cade fuori dal panadapter la radio lo sposta.
    // Con autopan=0 (primo collaudo su una FLEX-8600, cambio banda da 20 a 80 m)
    // la slice usciva dal panadapter, la radio rispondeva solo "detached=1" e
    // non mandava piu' RF_frequency: Decodium restava con la frequenza vecchia
    // e la riportava sul quadrante dell'applicazione.
    const int slice = m_slice.index;
    const double previous = m_slice.frequencyMhz;
    m_api.send(QStringLiteral("slice tune %1 %2 autopan=1")
                   .arg(slice)
                   .arg(mhz, 0, 'f', 6),
               [this, slice, mhz, previous](int code, const QString&) {
                   // Rifiutata: si torna a quella che la radio ha davvero.
                   if (code != 0 && slice == m_slice.index && m_slice.frequencyMhz == mhz) {
                       traceNote(QStringLiteral("la radio ha rifiutato la sintonia a %1 MHz (codice 0x%2)")
                                     .arg(mhz, 0, 'f', 6).arg(code, 0, 16));
                       m_slice.frequencyMhz = previous;
                       emit stateChanged();
                   }
               });
    // Accettata o no, la radio puo' non riportare la frequenza (slice staccata
    // dal panadapter): quella chiesta vale subito, lo stato della radio la
    // correggera' se serve.
    if (mhz != m_slice.frequencyMhz) {
        m_slice.frequencyMhz = mhz;
        emit stateChanged();
    }
}

void FlexRadioLink::tune(double hz)
{
    if (hz > 0.0)
        setFrequency(static_cast<qint64>(std::llround(hz)));
}

void FlexRadioLink::setMode(decoport::Mode mode)
{
    const QString name = flexModeName(mode);
    if (m_slice.index < 0 || name.isEmpty() || name == m_slice.mode)
        return;
    m_api.send(QStringLiteral("slice set %1 mode=%2").arg(m_slice.index).arg(name));
}

void FlexRadioLink::setModeName(const QString& name)
{
    const decoport::Mode mode = decoport::modeFromString(name);
    if (mode != decoport::Mode::Unknown)
        setMode(mode);
}

void FlexRadioLink::setPtt(bool on, quint64 whenNs)
{
    // Vale l'ultima richiesta: un "su" rimandato che scatta dopo un "giu'"
    // lascerebbe la radio in trasmissione per sempre.
    const quint64 serial = ++m_pttSerial;
    const quint64 now = nowNs();
    if (whenNs > now + 5'000'000ull) {
        const int delayMs = static_cast<int>((whenNs - now) / 1'000'000ull);
        QTimer::singleShot(delayMs, Qt::PreciseTimer, this, [this, on, serial] {
            if (serial == m_pttSerial)
                applyPtt(on);
            else
                traceNote(QStringLiteral("PTT %1 rimandato e superato da una richiesta piu' recente: ignorato")
                              .arg(on ? QStringLiteral("su") : QStringLiteral("giu'")));
        });
        return;
    }
    applyPtt(on);
}

void FlexRadioLink::applyPtt(bool on)
{
    if (!m_api.isConnected())
        return;
    if (on) {
        // Lo stesso "su" due volte nello stesso istante: il secondo non serve.
        if (m_pttRequested && !m_guardReleased && m_lastXmitOnMs >= 0
            && m_clock.elapsed() - m_lastXmitOnMs < 1000)
            return;
        traceNote(QStringLiteral("Decodium chiede il PTT"));
        keyUp(false);
        return;
    }
    traceNote(QStringLiteral("Decodium rilascia il PTT"));
    m_pttRequested = false;
    m_guardReleased = false;
    m_pttGuard.stop();
    // Fine trasmissione o interruzione: esce al piu' quello che sta nei
    // prossimi 60 ms, poi il PTT si rilascia quando la coda e' vuota.
    m_vita.pacer().truncate(60);
    if (m_vita.pacer().idle()) {
        sendPttOff();
        return;
    }
    m_pttOffPending = true;
    m_pttOffGuard.start();
}

void FlexRadioLink::keyUp(bool afterGuard)
{
    m_pttRequested = true;
    m_pttOffPending = false;
    m_pttOffGuard.stop();
    m_guardReleased = false;
    m_pttOnNs = nowNs();
    m_txPeak = 0.0f;
    m_txStatsDue = true;
    m_vita.pacer().resetTxStats();
    // La radio prende l'audio dalla slice che trasmette: se quella che
    // usiamo non lo e', il PTT chiude e la nota resta altrove.
    if (m_slice.index >= 0 && !m_slice.transmitSlice) {
        traceNote(QStringLiteral("la slice %1 non e' quella di trasmissione: gliela do")
                      .arg(m_slice.letter));
        m_api.send(QStringLiteral("slice set %1 tx=1").arg(m_slice.index));
        m_slice.transmitSlice = true;
    }
    if (!m_txDaxEnabled && m_txStreamId != 0) {
        m_api.send(QStringLiteral("transmit set dax=1"));
        m_txDaxEnabled = true;
    }
    // Un altro programma DAX puo' essersi ripreso la trasmissione.
    if (!m_txClaimed)
        claimDaxTransmit();
    if (afterGuard)
        traceNote(QStringLiteral("arriva altro audio con il PTT chiesto: lo rimetto su"));
    m_releaseCheck.stop();
    m_api.send(QStringLiteral("xmit 1"));
    m_lastXmitOnMs = m_clock.elapsed();
    m_pttGuard.start();
}

// La guardia del PTT: Decodium l'ha chiesto, ma da un po' la radio non riceve
// audio. Una trasmissione che finisce senza il suo "giu'" (un percorso del
// sequencer che non lo manda) lascerebbe la radio a trasmettere aria finche'
// qualcuno non se ne accorge: il FlexRadio non ha un tempo massimo di suo.
void FlexRadioLink::checkPttGuard()
{
    if (!m_pttRequested || !m_api.isConnected()) {
        m_pttGuard.stop();
        return;
    }
    if (m_guardReleased || !m_vita.pacer().idle())
        return;
    const quint64 now = nowNs();
    const quint64 last = m_vita.pacer().lastSendNs();
    const bool played = last > m_pttOnNs;
    const quint64 since = played ? last : m_pttOnNs;
    const quint64 limitNs = static_cast<quint64>(played ? m_guardAfterAudioMs : m_guardNoAudioMs) * 1'000'000ull;
    if (now < since + limitNs)
        return;
    const qulonglong quietMs = (now - since) / 1'000'000ull;
    traceNote(played ? QStringLiteral("PTT ancora su %1 ms dopo la fine dell'audio, senza il rilascio di Decodium: "
                                      "lo rilascio io").arg(quietMs)
                     : QStringLiteral("PTT su da %1 ms senza audio: lo rilascio io").arg(quietMs));
    m_guardReleased = true;
    sendXmitOff();
}

void FlexRadioLink::sendXmitOff()
{
    m_releaseRetries = 0;
    m_releasedHandle = m_txHandle;
    m_api.send(QStringLiteral("xmit 0"));
    m_releaseCheck.start();
}

// La radio esce dalla trasmissione in pochi decimi di secondo. Se dopo il nostro
// rilascio non ne e' mai uscita, il comando si ripete; se non basta, c'e' qualcosa
// fuori da Decodium che la tiene su, e l'operatore lo deve sapere. Una trasmissione
// cominciata dopo, o passata a un altro programma, non e' nostra e non si tocca.
void FlexRadioLink::checkRelease()
{
    if (!m_transmitting || !m_api.isConnected() || (m_pttRequested && !m_guardReleased))
        return;
    if (m_releasedHandle != 0 && m_txHandle != 0 && m_txHandle != m_releasedHandle) {
        traceNote(QStringLiteral("dopo il rilascio trasmette un altro client (%1): non lo tocco").arg(hexId(m_txHandle)));
        return;
    }
    if (m_radioTune || m_releaseRetries >= 3) {
        traceNote(QStringLiteral("la radio trasmette ancora dopo il rilascio (TUNE %1, %2 ripetizioni)")
                      .arg(m_radioTune ? 1 : 0).arg(m_releaseRetries));
        m_stuckWarning = m_radioTune
            ? tr("The radio is still transmitting: TUNE is on. Turn it off on the radio or in SmartSDR.")
            : tr("The radio is still transmitting although Decodium has released it. "
                 "Check MOX, VOX and the other programs connected to the radio.");
        setWarning(m_stuckWarning);
        return;
    }
    ++m_releaseRetries;
    traceNote(QStringLiteral("la radio trasmette ancora dopo il rilascio: lo ripeto (%1)").arg(m_releaseRetries));
    m_api.send(QStringLiteral("xmit 0"));
    m_releaseCheck.start();
}

void FlexRadioLink::noteTransmitting(bool on)
{
    if (!on) {
        m_releaseCheck.stop();
        if (!m_stuckWarning.isEmpty() && m_warning == m_stuckWarning)
            setWarning(QString());
        m_stuckWarning.clear();
    }
    if (on == m_transmitting)
        return;
    m_transmitting = on;
    emit stateChanged();
}

void FlexRadioLink::sendPttOff()
{
    m_pttOffPending = false;
    m_pttOffGuard.stop();
    // Com'e' andata: il registro dice se il flusso verso la radio aveva buchi
    // o era in ritardo, e a che livello e' partito l'audio.
    if (m_txStatsDue) {
        traceNote(QStringLiteral("trasmissione: %1 pacchetti, picco %2 del fondo scala, intervallo massimo fra "
                                 "due pacchetti %3 ms (a %6 ms dall'inizio), pause oltre 15 ms %7, giri in ritardo %4, "
                                 "guadagno DAX TX %5")
                      .arg(m_vita.pacer().txStatSent())
                      .arg(static_cast<double>(m_txPeak), 0, 'f', 3)
                      .arg(static_cast<double>(m_vita.pacer().txMaxGapNs()) / 1.0e6, 0, 'f', 1)
                      .arg(m_vita.pacer().txStatLate())
                      .arg(m_daxTxGain)
                      .arg(static_cast<double>(m_vita.pacer().txMaxGapAfterFirstNs()) / 1.0e6, 0, 'f', 0)
                      .arg(m_vita.pacer().txGapsOver15()));
        m_txStatsDue = false;
    }
    if (m_api.isConnected())
        sendXmitOff();
}

void FlexRadioLink::sendTxAudio(const QVector<short>& samples, quint64 playAtNs)
{
    if (m_txStreamId == 0 || samples.isEmpty())
        return;
    if (m_pttRequested && m_guardReleased)
        keyUp(true);
    // Una trasmissione nuova parte da un filtro pulito: la coda di quella prima
    // non deve entrare nella testa di questa.
    if (m_vita.pacer().idle())
        m_interpolator.reset();
    // Un audio a fondo scala manda in compressione l'ALC del FlexRadio e sporca
    // la trasmissione: il livello e' regolabile (finestra FlexRadio) e di
    // partenza e' meta'.
    const float gain = static_cast<float>(m_daxTxGain) / 100.0f;
    m_txScratch.resize(static_cast<size_t>(samples.size()));
    for (int i = 0; i < samples.size(); ++i)
        m_txScratch[static_cast<size_t>(i)] = static_cast<float>(samples[i]) / 32768.0f * gain;
    m_tx24k.clear();
    m_interpolator.process(m_txScratch.data(), m_txScratch.size(), m_tx24k);
    // L'interpolatore puo' superare di poco il fondo scala: un campione oltre
    // 1,0 nel flusso float verrebbe tagliato dalla radio.
    for (float& v : m_tx24k) {
        v = std::clamp(v, -1.0f, 1.0f);
        m_txPeak = std::max(m_txPeak, std::abs(v));
    }
    m_vita.pacer().enqueue(std::move(m_tx24k), playAtNs);
    m_tx24k = std::vector<float>();
}

// ── stato per il bridge ─────────────────────────────────────────────────────

QString FlexRadioLink::rigLabel() const
{
    QString name = m_radio.displayName();
    if (name.isEmpty())
        name = QStringLiteral("FlexRadio");
    if (!m_slice.letter.isEmpty())
        name += tr(" slice %1").arg(m_slice.letter);
    return name;
}

decoport::Context FlexRadioLink::state() const
{
    decoport::Context ctx;
    ctx.setFrequency(static_cast<qint64>(std::llround(frequencyHz())));
    ctx.setMode(decoport::modeFromString(m_slice.mode));
    ctx.setPtt(m_transmitting);
    ctx.setRigLabel(rigLabel());
    quint32 flags = 0;
    if (isLinked())
        flags |= decoport::StateCatOnline;
    if (m_audioSeen)
        flags |= decoport::StateAudioIn;
    if (m_txStreamId != 0)
        flags |= decoport::StateAudioOut | decoport::StateCanTransmit;
    ctx.setStateFlags(flags);
    ctx.setSampleRate(12000);
    ctx.setChannels(1);
    ctx.setTxAudioLeadMs(static_cast<quint16>(txAudioLeadMs()));
    ctx.setSMeterDbm(m_signalDbm);
    return ctx;
}

QVariantMap FlexRadioLink::diagnostics() const
{
    return {
        {QStringLiteral("packetsReceived"), static_cast<qulonglong>(m_vita.packetsReceived())},
        {QStringLiteral("packetsLost"), static_cast<qulonglong>(m_vita.packetsLost())},
        {QStringLiteral("packetsSent"), static_cast<qulonglong>(m_vita.packetsSent())},
        {QStringLiteral("lateTicks"), static_cast<qulonglong>(m_vita.pacer().lateTicks())},
        {QStringLiteral("rxStream"), m_rxStreamId ? hexId(m_rxStreamId) : QString()},
        {QStringLiteral("txStream"), m_txStreamId ? hexId(m_txStreamId) : QString()},
        {QStringLiteral("daxChannel"), m_daxChannel},
        {QStringLiteral("slice"), m_slice.letter},
        {QStringLiteral("radioVersion"), m_api.radioVersion()},
        {QStringLiteral("txClaimed"), m_txClaimed},
        {QStringLiteral("daxContested"), m_daxContested},
    };
}

void FlexRadioLink::setDaxChannel(int channel)
{
    const int bounded = std::clamp(channel, 1, 8);
    if (bounded == m_daxChannel)
        return;
    m_daxChannel = bounded;
    saveSettings();
    emit settingsChanged();
    if (m_api.isConnected() && m_slice.index >= 0) {
        // Cambiato dall'operatore: la slice si sposta sul canale chiesto.
        m_daxContested = false;
        m_daxResets.clear();
        m_lastDaxAssertMs = m_clock.elapsed();
        setWarning(QString());
        m_api.send(QStringLiteral("slice set %1 dax=%2").arg(m_slice.index).arg(m_daxChannel));
        if (m_rxStreamId) {
            m_api.send(QStringLiteral("stream remove %1").arg(hexId(m_rxStreamId)));
            m_rxStreamId = 0;
            m_vita.setAudioStreamId(0);
        }
        m_slice.daxChannel = m_daxChannel;
        m_daxRxBound = false;
        m_daxTxBound = false;
        m_audioSeen = false;
        createDaxReceiveStream();
    }
}

void FlexRadioLink::setPreferredSlice(const QString& letter)
{
    const QString wanted = letter.trimmed().toUpper();
    if (wanted == m_preferredSlice)
        return;
    m_preferredSlice = wanted;
    saveSettings();
    emit settingsChanged();
}

void FlexRadioLink::setDaxTxGain(int gain)
{
    const int bounded = std::clamp(gain, 0, 100);
    if (bounded == m_daxTxGain)
        return;
    m_daxTxGain = bounded;
    saveSettings();
    emit settingsChanged();
}

QVariantMap FlexRadioLink::radioInfo() const
{
    QVariantMap info;
    info.insert(QStringLiteral("name"), m_radio.nickname);
    info.insert(QStringLiteral("model"), m_radio.model);
    info.insert(QStringLiteral("callsign"), m_radio.callsign);
    info.insert(QStringLiteral("firmware"), m_radio.version);
    info.insert(QStringLiteral("serial"), m_radio.serial);
    info.insert(QStringLiteral("address"), m_radio.address.toString());
    return info;
}

void FlexRadioLink::setDaxRxGain(int gain)
{
    const int bounded = std::clamp(gain, 0, 100);
    if (bounded == m_daxRxGain)
        return;
    m_daxRxGain = bounded;
    saveSettings();
    emit settingsChanged();
    if (m_rxStreamId && m_slice.index >= 0)
        m_api.send(QStringLiteral("audio stream %1 slice %2 gain %3")
                       .arg(hexId(m_rxStreamId)).arg(m_slice.index).arg(m_daxRxGain));
}

} // namespace decodium::flex
