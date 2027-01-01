// FlexRadio nativo: il piano dati VITA-49.
//
// Una socket UDP porta tutti i flussi che la radio manda a questo client
// (audio DAX, meter); la radio sa dove mandarli dal comando `client udpport`.
// Dalla stessa socket partono i pacchetti di trasmissione, verso la porta 4991
// della radio: la 4992 e' quella dei comandi in TCP e dell'annuncio in UDP, e
// un pacchetto mandato li' parte senza errori e nessuno lo ascolta.
//
// La trasmissione ha un suo thread: l'audio DAX va consegnato al ritmo a cui
// la radio lo suona, 128 campioni ogni 5,33 ms, e il thread dell'interfaccia
// di Decodium puo' fermarsi per centinaia di millisecondi. Un buco nell'audio
// trasmesso e' un messaggio FT8 che il corrispondente non decodifica.
#pragma once

#include "QtWorkerThread.hpp"

#include "FlexVita.h"

#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QSet>
#include <QUdpSocket>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <vector>

namespace decodium::flex {

// Il ritmo della trasmissione DAX.
class FlexTxPacer {
public:
    static constexpr int kRate = 24000;
    static constexpr int kFramesPerPacket = 128;
    // Quanto prima del suo istante parte un pacchetto: la riserva nel buffer
    // della radio contro i ritardi della rete e del sistema.
    static constexpr qint64 kLeadNs = 30'000'000;

    FlexTxPacer();
    ~FlexTxPacer();

    // `socketDescriptor` e' quello della socket VITA-49 gia' aperta: si
    // trasmette dalla stessa porta da cui si riceve, come fanno FlexLib e nDAX.
    void start(qintptr socketDescriptor, const QHostAddress& radio, quint16 port);
    void stop();
    void setStreamId(quint32 id) { m_streamId.store(id); }
    quint32 streamId() const { return m_streamId.load(); }

    // Campioni mono a 24 kHz da suonare a partire da `playAtNs` (Unix, ns).
    // Un blocco che segue il precedente si accoda; uno che arriva dopo una
    // pausa riempie la pausa di silenzio, cosi' l'istante resta quello chiesto.
    void enqueue(std::vector<float> samples, quint64 playAtNs);
    // Tiene solo i prossimi `keepMs` millisecondi: a fine trasmissione (o su
    // un'interruzione) il resto non deve uscire.
    void truncate(int keepMs);
    bool idle() const;

    // Chiamata dal thread della trasmissione quando la coda si svuota.
    void setDrainedCallback(std::function<void()> callback);

    quint64 packetsSent() const { return m_sent.load(); }
    quint64 lateTicks() const { return m_late.load(); }
    // Quando e' partito l'ultimo pacchetto (Unix, ns; 0 = mai): la guardia del
    // PTT lo usa per capire da quanto la radio trasmette senza audio.
    quint64 lastSendNs() const { return m_lastSendNs.load(); }
    // Statistiche di una trasmissione: pacchetti partiti, intervallo piu' lungo
    // fra due pacchetti (un buco nel flusso e' un click per la radio), giri in
    // ritardo. Si azzerano con resetTxStats() all'inizio di ogni trasmissione.
    void resetTxStats() { m_txStatSent.store(0); m_txMaxGapNs.store(0); m_txGapsOver15.store(0); m_txFirstSendNs.store(0); m_txMaxGapAtNs.store(0); m_txStatLate.store(m_late.load()); m_txPrevSendNs.store(0); }
    quint64 txStatSent() const { return m_txStatSent.load(); }
    quint64 txMaxGapNs() const { return m_txMaxGapNs.load(); }
    quint64 txGapsOver15() const { return m_txGapsOver15.load(); }
    // Dopo quanto dal primo pacchetto e' avvenuto l'intervallo piu' lungo.
    quint64 txMaxGapAfterFirstNs() const { return m_txMaxGapAtNs.load() > m_txFirstSendNs.load() ? m_txMaxGapAtNs.load() - m_txFirstSendNs.load() : 0; }
    quint64 txStatLate() const { return m_late.load() - m_txStatLate.load(); }

    // Il pacchetto DAX di trasmissione: 128 campioni mono duplicati sui due
    // canali, float32 big-endian, tipo IF Data con flusso. Pubblico per le prove.
    static QByteArray buildPacket(quint32 streamId, const float* mono, quint8 packetCount,
                                  quint64 sampleCount);

private:
    void run();
    bool sendDatagram(const QByteArray& packet);

    decodium::QtWorkerThread m_thread;
    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_stop {false};

    qintptr m_descriptor {-1};
    QHostAddress m_radio;
    quint16 m_port {4991};
    std::atomic<quint32> m_streamId {0};

    std::deque<float> m_queue;
    bool m_streaming {false};
    quint64 m_queueStartNs {0};   // istante del primo campione in coda
    quint64 m_streamStartNs {0};  // istante del primo campione della trasmissione
    quint64 m_samplesOut {0};     // campioni mandati da m_streamStartNs
    quint8 m_packetCount {0};
    quint64 m_sampleCount {0};    // per il timestamp: non torna mai indietro
    std::function<void()> m_drained;

    std::atomic<quint64> m_sent {0};
    std::atomic<quint64> m_late {0};
    std::atomic<quint64> m_lastSendNs {0};
    std::atomic<quint64> m_txStatSent {0};
    std::atomic<quint64> m_txMaxGapNs {0};
    std::atomic<quint64> m_txStatLate {0};
    std::atomic<quint64> m_txPrevSendNs {0};
    std::atomic<quint64> m_txGapsOver15 {0};
    std::atomic<quint64> m_txFirstSendNs {0};
    std::atomic<quint64> m_txMaxGapAtNs {0};
};

class FlexVitaStream : public QObject {
    Q_OBJECT

public:
    static constexpr quint16 kVitaDataPort = 4991;

    explicit FlexVitaStream(QObject* parent = nullptr);
    ~FlexVitaStream() override;

    // Apre la socket; 0 = porta scelta dal sistema, da registrare con
    // `client udpport`.
    bool start(quint16 preferredPort = 0);
    void stop();

    quint16 boundPort() const { return m_socket.localPort(); }
    bool    isRunning() const { return m_socket.state() == QAbstractSocket::BoundState; }

    void setRadioEndpoint(const QHostAddress& address, quint16 port = kVitaDataPort);

    // Solo i pacchetti di questo flusso sono il nostro audio. Zero accetta
    // tutto, che e' quello che serve nei primi istanti dopo `stream create`:
    // l'audio puo' arrivare prima della risposta con l'identificativo.
    void setAudioStreamId(quint32 id)    { m_audioStreamId = id; }
    void setTransmitStreamId(quint32 id) { m_pacer.setStreamId(id); }
    quint32 audioStreamId() const    { return m_audioStreamId; }
    quint32 transmitStreamId() const { return m_pacer.streamId(); }

    FlexTxPacer& pacer() { return m_pacer; }
    const FlexTxPacer& pacer() const { return m_pacer; }

    quint64 packetsReceived() const { return m_packets; }
    quint64 packetsLost() const     { return m_lost; }
    quint64 packetsSent() const     { return m_pacer.packetsSent(); }

    // Pubblico per le prove: l'audio di un pacchetto, mono a 24 kHz.
    static bool decodeAudio(const VitaPacket& packet, std::vector<float>& mono);

signals:
    // Mono a 24 kHz, gia' girato di byte e scalato a +-1.
    void audioReceived(const std::vector<float>& mono);
    // Meter della radio: valori grezzi per id.
    void metersReceived(const QHash<quint16, qint16>& meters);
    void errorOccurred(const QString& message);

private slots:
    void onDatagrams();

private:
    void handleMeters(const VitaPacket& packet);
    void trackSequence(const VitaPacket& packet);

    QUdpSocket   m_socket;
    QHostAddress m_radioAddress;
    quint16      m_radioPort{kVitaDataPort};
    FlexTxPacer  m_pacer;

    quint32 m_audioStreamId{0};
    QSet<quint16>          m_classesSeen;
    QHash<quint32, quint8> m_lastSeq;
    quint64 m_packets{0};
    quint64 m_lost{0};
    std::vector<float> m_scratch;
};

} // namespace decodium::flex
