// FlexRadio nativo: un FlexRadio come radio di Decodium.
//
// Sta dietro la stessa interfaccia di DecoPort e Decolink (RemoteRadioLink): il
// bridge ne prende l'audio al posto della scheda audio e ne comanda frequenza,
// modo e PTT al posto del CAT, senza sapere che sotto c'e' una FLEX-6000 o una
// 8000. Niente SmartSDR CAT, niente DAX per Windows, niente cavi audio
// virtuali: il controllo passa dall'API SmartSDR su TCP 4992, l'audio da flussi
// DAX VITA-49 su UDP.
//
// La sequenza, quella di nDAX e della versione di WSJT-X con il Flex nativo:
//   client program / sub client all  -> ci si lega alla stazione GUI se c'e'
//   client udpport <porta>            -> dove mandare i flussi
//   slice set <s> dax=<ch>            -> se la slice non ha un canale DAX
//   dax audio set <ch> slice=<s> tx=1
//   stream create type=dax_rx dax_channel=<ch>
//   audio stream 0x<id> slice <s> gain <g>
//   stream create type=dax_tx
//   stream set 0x<id> tx=1            -> il nostro e' il flusso DAX che trasmette
//   transmit set dax=1                -> l'audio di trasmissione viene da noi
//   xmit 1 / xmit 0                   -> PTT
//
// Gli identificativi dei flussi sono esadecimali anche quando la risposta non
// ha lo "0x" davanti. Con un altro programma DAX sulla stessa radio (SmartSDR
// DAX) la trasmissione DAX va a un flusso solo: la si prende con "stream set
// tx=1" e la si rende scollegandosi; il canale DAX della slice non si contende
// all'infinito (prima prova su una FLEX-8600, 28/11/2026: 7500 "slice set dax"
// in nove minuti contro SmartSDR DAX).
//
// L'audio della radio sta a 24 kHz, quello di Decodium a 12 kHz: si converte
// qui, in entrambi i sensi (FlexAudio.h).
//
// Viene dal codice FlexRadio di DecoRTTY 0.7.2, con due correzioni: i pacchetti
// di trasmissione DAX sono IF Data (tipo 1) come in FlexLib e nDAX, non
// Extension Data; e partono al ritmo della radio da un thread loro.
#pragma once

#include "FlexApiClient.h"
#include "FlexAudio.h"
#include "FlexDiscovery.h"
#include "FlexVitaStream.h"
#include "FlexRadioControls.h"
#include "TunerGeniusLink.h"
#include "../RemoteRadioLink.h"

#include <QElapsedTimer>
#include <QHash>
#include <QSet>
#include <QTimer>
#include <QVariantList>

#include <atomic>
#include <vector>

namespace decodium::flex {

struct SliceState {
    int     index{-1};
    QString letter;
    double  frequencyMhz{0.0};
    QString mode;
    int     daxChannel{0};
    bool    transmitSlice{false};
    bool    active{false};
};

class FlexRadioLink : public RemoteRadioLink {
    Q_OBJECT

    Q_PROPERTY(QVariantList radios READ radios NOTIFY radiosChanged)
    Q_PROPERTY(bool discovering READ discovering NOTIFY radiosChanged)
    Q_PROPERTY(bool connected READ connected NOTIFY linkedChanged)
    Q_PROPERTY(bool linked READ isLinked NOTIFY linkedChanged)
    Q_PROPERTY(QString rigLabel READ rigLabel NOTIFY stateChanged)
    Q_PROPERTY(double frequencyHz READ frequencyHz NOTIFY stateChanged)
    Q_PROPERTY(QString modeName READ modeName NOTIFY stateChanged)
    Q_PROPERTY(bool ptt READ ptt NOTIFY stateChanged)
    Q_PROPERTY(double sMeterDbm READ sMeterDbm NOTIFY stateChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString warning READ warning NOTIFY statusChanged)
    Q_PROPERTY(QString peerAddress READ peerAddress NOTIFY linkedChanged)
    Q_PROPERTY(QString sliceLetter READ sliceLetter NOTIFY stateChanged)
    Q_PROPERTY(QString boundStation READ boundStation NOTIFY linkedChanged)
    Q_PROPERTY(int daxChannel READ daxChannel WRITE setDaxChannel NOTIFY settingsChanged)
    Q_PROPERTY(QString preferredSlice READ preferredSlice WRITE setPreferredSlice NOTIFY settingsChanged)
    Q_PROPERTY(int daxRxGain READ daxRxGain WRITE setDaxRxGain NOTIFY settingsChanged)
    Q_PROPERTY(int daxTxGain READ daxTxGain WRITE setDaxTxGain NOTIFY settingsChanged)
    // I controlli della radio (potenza, ATU, NB, NR, AGC, filtri, antenne...).
    Q_PROPERTY(QObject* controls READ controlsObject CONSTANT)
    // Il Tuner Genius XL della stazione, se c'e' (protocollo suo, TCP 9010).
    Q_PROPERTY(QObject* tuner READ tunerObject CONSTANT)
    Q_PROPERTY(QString lastAddress READ lastAddress NOTIFY settingsChanged)
    Q_PROPERTY(bool audioFlowing READ audioFlowing NOTIFY statusChanged)
    Q_PROPERTY(bool canTransmit READ canTransmit NOTIFY statusChanged)
    Q_PROPERTY(QString tracePath READ tracePath CONSTANT)

public:
    explicit FlexRadioLink(QObject* parent = nullptr);
    ~FlexRadioLink() override;

    // ── per l'interfaccia ───────────────────────────────────────────────
    Q_INVOKABLE void startDiscovery();
    Q_INVOKABLE void stopDiscovery();
    Q_INVOKABLE void connectToSerial(const QString& serial);
    Q_INVOKABLE void connectToAddress(const QString& host);
    Q_INVOKABLE void disconnectFromRadio();
    Q_INVOKABLE QVariantMap diagnostics() const;
    // All'uscita: PTT giu', flussi chiusi, sorgente di trasmissione rimessa,
    // tutto spinto in rete prima di andarsene.
    void shutdownNow();

    QVariantList radios() const;
    bool discovering() const { return m_discovery.listening(); }
    bool connected() const { return m_api.isConnected(); }
    QString sliceLetter() const { return m_slice.letter; }
    QString boundStation() const { return m_api.boundTo(); }
    int  daxChannel() const { return m_daxChannel; }
    void setDaxChannel(int channel);
    QString preferredSlice() const { return m_preferredSlice; }
    void setPreferredSlice(const QString& letter);
    int  daxRxGain() const { return m_daxRxGain; }
    void setDaxRxGain(int gain);
    // Livello dell'audio di trasmissione mandato alla radio (0-100, 100 = fondo scala).
    int  daxTxGain() const { return m_daxTxGain; }
    void setDaxTxGain(int gain);
    QString lastAddress() const;
    QObject* controlsObject() { return &m_controls; }
    FlexRadioControls& controls() { return m_controls; }
    QObject* tunerObject() { return &m_tuner; }
    TunerGeniusLink& tuner() { return m_tuner; }
    // Per il pannello: modello, versione del firmware, indirizzo.
    Q_INVOKABLE QVariantMap radioInfo() const;
    bool audioFlowing() const { return m_audioSeen; }
    QString tracePath() const;
    // Un problema che l'operatore deve risolvere fuori da Decodium (un altro
    // programma DAX sulla radio); vuoto se non ce ne sono.
    QString warning() const { return m_warning; }
    // Per le prove: dopo quanto la guardia del PTT lo rilascia se l'audio e'
    // finito (o non e' mai arrivato) e Decodium non l'ha ancora chiesto.
    void setPttGuardTimes(int afterAudioMs, int noAudioMs)
    {
        m_guardAfterAudioMs = afterAudioMs;
        m_guardNoAudioMs = noAudioMs;
    }
    // Per le prove: ogni quanto si guarda se la radio e' tornata in ricezione.
    void setReleaseCheckTime(int ms) { m_releaseCheck.setInterval(ms); }

    // ── RadioLink ───────────────────────────────────────────────────────
    bool    isLinked() const override { return m_api.isConnected() && m_slice.index >= 0; }
    QString rigLabel() const override;
    decoport::Context state() const override;
    void setFrequency(qint64 hz) override;
    void setMode(decoport::Mode mode) override;
    void setPtt(bool on, quint64 whenNs = 0) override;
    void sendTxAudio(const QVector<short>& samples, quint64 playAtNs) override;

    // ── RemoteRadioLink ─────────────────────────────────────────────────
    double  frequencyHz() const override { return m_slice.frequencyMhz * 1.0e6; }
    QString modeName() const override { return m_slice.mode; }
    bool    ptt() const override { return m_transmitting; }
    double  sMeterDbm() const override { return m_signalDbm; }
    QString status() const override { return m_statusText; }
    int     txAudioLeadMs() const override { return 100; }
    // Il thread della trasmissione suona tutto al suo ritmo: si prende l'intera
    // forma d'onda subito.
    int     txHorizonMs() const override { return 20000; }
    QString peerAddress() const override { return m_radio.address.toString(); }
    Q_INVOKABLE void tune(double hz) override;
    Q_INVOKABLE void setModeName(const QString& name) override;
    Q_INVOKABLE void key(bool on) override { setPtt(on, 0); }
    bool canTransmit() const override { return m_txStreamId != 0; }

    // Il modo di Decodium con il nome che usa il FlexRadio.
    static QString flexModeName(decoport::Mode mode);

signals:
    void radiosChanged();
    void settingsChanged();

private slots:
    void onApiConnected();
    void onApiDisconnected();
    void onStatus(const QString& object, const QMap<QString, QString>& kvs);
    void onAudio(const std::vector<float>& mono24k);
    void onMeters(const QHash<quint16, qint16>& meters);

private:
    void setStatusText(const QString& text);
    void setWarning(const QString& text);
    void connectTo(const RadioInfo& radio);
    void bringUpStreams();
    void createDaxReceiveStream();
    void createDaxTransmitStream();
    void bindDaxToSlice();
    void assertSliceDax();
    void noteDaxTakenAway(int newChannel);
    void claimDaxTransmit();
    void noteForeignDax(quint32 id);
    void keyUp(bool afterGuard);
    void checkPttGuard();
    void sendXmitOff();
    void checkRelease();
    void noteTransmitting(bool on);
    void noteStreamStatus(const QString& object, const QMap<QString, QString>& kvs);
    void applySliceStatus(int index, const QMap<QString, QString>& kvs);
    void applyMeterStatus(const QString& body);
    bool adoptable(const QMap<QString, QString>& kvs) const;
    void adoptSlice(int index, const QMap<QString, QString>& kvs);
    void tearDownStreams();
    void applyPtt(bool on);
    void sendPttOff();
    void armSliceWatch();
    void createOwnSlice();
    void saveSettings() const;

    FlexRadioControls m_controls{this};
    TunerGeniusLink   m_tuner{this};
    FlexDiscovery  m_discovery;
    FlexApiClient  m_api;
    FlexVitaStream m_vita;

    RadioInfo  m_radio;
    SliceState m_slice;
    // Lo stato di tutte le slice viste, per sceglierne una anche quando
    // nessuna e' attiva o trasmette.
    QMap<int, QMap<QString, QString>> m_knownSlices;
    QString    m_statusText;
    bool       m_wantConnected{false};
    QTimer     m_reconnect;
    QTimer     m_sliceWatch;
    QTimer     m_audioWatch;
    QTimer     m_pttOffGuard;
    int        m_createdSlice{-1};
    bool       m_awaitingOwnSlice{false};

    int     m_daxChannel{1};
    QString m_preferredSlice;
    int     m_daxRxGain{50};
    int     m_daxTxGain{50};
    bool    m_audioSeen{false};
    bool    m_daxRxBound{false};
    bool    m_daxTxBound{false};
    bool    m_txDaxEnabled{false};
    int     m_txDaxBefore{-1};   // la sorgente di trasmissione che c'era prima di noi
    quint32 m_rxStreamId{0};
    quint32 m_txStreamId{0};
    bool    m_transmitting{false};
    bool    m_pttRequested{false};
    std::atomic<bool> m_pttOffPending{false};
    double  m_signalDbm{-140.0};
    QString m_warning;
    QElapsedTimer m_clock;

    // Tutti i flussi DAX della radio, nostri e degli altri programmi.
    struct DaxStream {
        QString type;
        quint32 owner{0};
        int     channel{0};
        bool    tx{false};
    };
    QHash<quint32, DaxStream> m_daxStreams;
    QSet<quint32> m_foreignDaxOwners;     // gia' segnalati
    quint32 m_foreignTxBefore{0};         // il flusso che trasmetteva prima di noi
    bool    m_txClaimed{false};           // il nostro dax_tx e' quello attivo
    bool    m_txClaimUnsupported{false};  // la radio non conosce "stream set tx=1"

    // Il canale DAX della slice: si rimette, ma non a raffica.
    static constexpr int kDaxAssertGapMs = 2000;
    static constexpr int kDaxResetWindowMs = 30000;
    static constexpr int kDaxResetsToGiveUp = 3;
    qint64  m_lastDaxAssertMs{-1};
    bool    m_daxRetryScheduled{false};
    bool    m_daxContested{false};
    QList<qint64> m_daxResets;

    // Il PTT: chi lo chiede per ultimo vince, e non resta su senza audio.
    quint64 m_pttSerial{0};
    qint64  m_lastXmitOnMs{-1};
    quint64 m_pttOnNs{0};
    bool    m_guardReleased{false};
    QTimer  m_pttGuard;
    int     m_guardAfterAudioMs{2000};
    int     m_guardNoAudioMs{6000};
    // Dopo il rilascio: la radio e' davvero uscita dalla trasmissione?
    QTimer  m_releaseCheck;
    int     m_releaseRetries{0};
    quint32 m_txHandle{0};          // chi trasmette, da "interlock"
    quint32 m_releasedHandle{0};    // ...e chi trasmetteva quando abbiamo rilasciato
    bool    m_radioTune{false};
    QString m_stuckWarning;
    QHash<int, quint16> m_levelMeterBySlice;   // indice di slice -> id del meter LEVEL

    Decimator2 m_decimator;
    Interpolator2 m_interpolator;
    std::vector<float> m_rx12k;
    QVector<short> m_rxBatch;
    std::vector<float> m_txScratch;
    std::vector<float> m_tx24k;
    bool  m_txStatsDue{false};   // una trasmissione da raccontare nel registro
    float m_txPeak{0.0f};   // picco dell'audio mandato nella trasmissione in corso
};

} // namespace decodium::flex
