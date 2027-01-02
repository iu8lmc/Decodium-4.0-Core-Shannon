// Tuner Genius XL (4O3A): l'accordatore d'antenna di molte stazioni FlexRadio.
//
// Non passa dalla radio: ha un suo protocollo di testo su TCP 9010 e si annuncia
// con un datagramma UDP broadcast sulla stessa porta (TG.XL.API.Commands.pdf del
// costruttore). Comandi "C<n>|<comando> <dati>", risposte "R<n>|<codice>|<testo>",
// stato "S..|status chiave=valore ...", avvisi "M|<testo>". Si ascolta
// l'annuncio, ci si collega e si chiede lo stato due volte al secondo.
//
// Comandi esposti: operate/standby, bypass, autotune. Il resto (impostazioni di
// rete, CAT, canali SO2R) si fa con l'utility del costruttore.
//
// La connessione dall'esterno della rete locale chiede un codice ("AUTH" dopo la
// versione): non e' gestita, si segnala e basta.
#pragma once

#include <QDateTime>
#include <QHash>
#include <QMap>
#include <QObject>
#include <QTcpSocket>
#include <QTimer>
#include <QUdpSocket>
#include <QVariantList>

namespace decodium::flex {

struct TunerDevice {
    QString   address;
    QString   nickname;
    QString   version;
    QString   serial;
    QDateTime lastSeen;
    bool isValid() const { return !address.isEmpty(); }
};

class TunerGeniusLink : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool connected READ connected NOTIFY changed)
    Q_PROPERTY(bool searching READ searching NOTIFY changed)
    Q_PROPERTY(QString address READ address NOTIFY changed)
    Q_PROPERTY(QString lastAddress READ lastAddress NOTIFY changed)
    Q_PROPERTY(QString nickname READ nickname NOTIFY changed)
    Q_PROPERTY(QString version READ version NOTIFY changed)
    Q_PROPERTY(QString serial READ serial NOTIFY changed)
    Q_PROPERTY(bool operate READ operate NOTIFY changed)
    Q_PROPERTY(bool bypass READ bypass NOTIFY changed)
    Q_PROPERTY(bool tuning READ tuning NOTIFY changed)
    Q_PROPERTY(bool ptt READ ptt NOTIFY changed)
    Q_PROPERTY(double forwardWatts READ forwardWatts NOTIFY changed)
    Q_PROPERTY(double peakWatts READ peakWatts NOTIFY changed)
    Q_PROPERTY(double swr READ swr NOTIFY changed)
    Q_PROPERTY(bool swrValid READ swrValid NOTIFY changed)
    Q_PROPERTY(int relayC1 READ relayC1 NOTIFY changed)
    Q_PROPERTY(int relayL READ relayL NOTIFY changed)
    Q_PROPERTY(int relayC2 READ relayC2 NOTIFY changed)
    Q_PROPERTY(int activeChannel READ activeChannel NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QVariantList devices READ devices NOTIFY changed)

public:
    static constexpr quint16 kPort = 9010;
    static constexpr int kPollMs = 500;
    static constexpr int kSilenceMs = 6000;
    static constexpr int kRetryMs = 4000;
    // Dopo un comando lo stato che torna per quella voce non la riporta indietro.
    static constexpr int kEchoShieldMs = 900;

    explicit TunerGeniusLink(QObject* parent = nullptr);
    ~TunerGeniusLink() override;

    // Si mette in ascolto degli annunci e si collega all'accordatore (l'ultimo
    // indirizzo, o il primo annunciato). Da chiamare quando c'e' un FlexRadio.
    void start();
    // Chiude tutto e smette di cercare.
    void stop();
    // Per le prove e per il laboratorio: porte diverse da 9010.
    void setPorts(quint16 udpPort, quint16 tcpPort);

    Q_INVOKABLE void connectToAddress(const QString& hostAndPort);
    Q_INVOKABLE void disconnectFromTuner();
    Q_INVOKABLE void setOperate(bool on);
    Q_INVOKABLE void setBypass(bool on);
    Q_INVOKABLE void autotune();
    Q_INVOKABLE void clearError();

    bool connected() const { return m_ready; }
    bool searching() const { return m_wanted && !m_ready; }
    QString address() const { return m_ready ? m_host : QString(); }
    QString lastAddress() const;
    QString nickname() const { return m_nickname; }
    QString version() const { return m_version; }
    QString serial() const { return m_serial; }
    bool operate() const { return m_operate; }
    bool bypass() const { return m_bypass; }
    bool tuning() const { return m_tuning; }
    bool ptt() const { return m_ptt; }
    double forwardWatts() const { return m_forwardW; }
    double peakWatts() const { return m_peakW; }
    double swr() const { return m_swr; }
    bool swrValid() const { return m_swrValid; }
    int relayC1() const { return m_relayC1; }
    int relayL() const { return m_relayL; }
    int relayC2() const { return m_relayC2; }
    int activeChannel() const { return m_activeChannel; }
    QString message() const { return m_message; }
    QString error() const { return m_error; }
    QVariantList devices() const;

    // Per le prove ----------------------------------------------------------
    // "TunerGenius ip=... v=... serial=... nickname=..." (il '_' del nome e' uno spazio).
    static TunerDevice parseAnnouncement(const QByteArray& payload);
    // "status fwd=23.63 peak=23.84 ... state=1 ..." -> chiave/valore.
    static QMap<QString, QString> parseKeyValues(const QString& body);
    // dBm -> watt.
    static double wattsFromDbm(double dbm);
    // Il costruttore dice "SWR [db]": e' la perdita di ritorno, negativa (-60 =
    // niente segnale). Si converte in rapporto d'onda stazionaria; 0 se non vale.
    static double swrFromReturnLoss(double db);

signals:
    void changed();

private slots:
    void onDatagrams();
    void onTcpConnected();
    void onTcpReadyRead();
    void onTcpDisconnected();
    void onTcpError();
    void onPoll();
    void onRetry();

private:
    struct Pending {
        QString name;     // "operate", "bypass", "autotune"
        bool    previous{false};
    };

    void connectNow(const QString& host, quint16 port);
    void closeSocket();
    void handleLine(const QString& line);
    void applyStatus(const QMap<QString, QString>& kv);
    void applyInfo(const QMap<QString, QString>& kv);
    void sendCommand(const QString& command);
    void sendCommand(const QString& command, const Pending& pending);
    void setError(const QString& text);
    void rememberAddress(const QString& host) const;
    bool shielded(qint64 untilMs) const;
    void pickTargetAndConnect();

    QUdpSocket   m_udp;
    QTcpSocket   m_tcp;
    QTimer       m_pollTimer;
    QTimer       m_retryTimer;
    QByteArray   m_buffer;
    QMap<QString, TunerDevice> m_devices;   // per indirizzo
    QHash<int, Pending> m_pending;
    quint16 m_udpPort{kPort};
    quint16 m_tcpPort{kPort};
    bool    m_wanted{false};
    bool    m_ready{false};          // ricevuta la versione, collegato
    bool    m_authBlocked{false};    // chiede un codice: non si riprova da soli
    bool    m_awaitStatus{false};
    qint64  m_lastRxMs{0};
    qint64  m_statusSentMs{0};
    int     m_seq{0};
    QString m_host;
    QString m_manualTarget;          // scelto dall'operatore: ha la precedenza

    QString m_nickname;
    QString m_version;
    QString m_serial;
    bool    m_operate{false};
    bool    m_bypass{false};
    bool    m_tuning{false};
    bool    m_ptt{false};
    double  m_forwardW{0.0};
    double  m_peakW{0.0};
    double  m_swr{0.0};
    bool    m_swrValid{false};
    int     m_relayC1{0};
    int     m_relayL{0};
    int     m_relayC2{0};
    int     m_activeChannel{1};
    QString m_message;
    QString m_error;
    qint64  m_operateShieldUntil{0};
    qint64  m_bypassShieldUntil{0};
};

} // namespace decodium::flex
