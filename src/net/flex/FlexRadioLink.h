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
//   transmit set dax=1                -> l'audio di trasmissione viene da noi
//   xmit 1 / xmit 0                   -> PTT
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
#include "../RemoteRadioLink.h"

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
    Q_PROPERTY(QString peerAddress READ peerAddress NOTIFY linkedChanged)
    Q_PROPERTY(QString sliceLetter READ sliceLetter NOTIFY stateChanged)
    Q_PROPERTY(QString boundStation READ boundStation NOTIFY linkedChanged)
    Q_PROPERTY(int daxChannel READ daxChannel WRITE setDaxChannel NOTIFY settingsChanged)
    Q_PROPERTY(QString preferredSlice READ preferredSlice WRITE setPreferredSlice NOTIFY settingsChanged)
    Q_PROPERTY(int daxRxGain READ daxRxGain WRITE setDaxRxGain NOTIFY settingsChanged)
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
    QString lastAddress() const;
    bool audioFlowing() const { return m_audioSeen; }
    QString tracePath() const;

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
    void connectTo(const RadioInfo& radio);
    void bringUpStreams();
    void createDaxReceiveStream();
    void createDaxTransmitStream();
    void bindDaxToSlice();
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
    QHash<int, quint16> m_levelMeterBySlice;   // indice di slice -> id del meter LEVEL

    Decimator2 m_decimator;
    Interpolator2 m_interpolator;
    std::vector<float> m_rx12k;
    QVector<short> m_rxBatch;
    std::vector<float> m_txScratch;
    std::vector<float> m_tx24k;
};

} // namespace decodium::flex
