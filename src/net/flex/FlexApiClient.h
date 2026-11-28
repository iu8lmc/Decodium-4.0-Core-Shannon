// FlexRadio nativo: il canale dei comandi SmartSDR (TCP 4992).
//
// E' tutto il "CAT" di un FlexRadio: frequenza, modo, filtro, PTT e flussi sono
// comandi di testo su una connessione TCP, e a differenza del CAT la radio
// racconta anche i cambiamenti fatti dagli altri client. Viene da DecoRTTY.
//
// Sul filo:
//   -> C<seq>|<comando>            comando del client
//   <- R<seq>|<codice hex>|<corpo>  risposta a quel comando (0 = fatto)
//   <- V<versione>                  versione del protocollo, alla connessione
//   <- H<handle>                    l'handle assegnato a questo client
//   <- S<handle>|<oggetto> <k=v>... stato, quando cambia
//   <- M<codice>|<testo>            messaggio della radio
#pragma once

#include "FlexDiscovery.h"

#include <QByteArray>
#include <QHash>
#include <QMap>
#include <QObject>
#include <QTcpSocket>
#include <QTimer>

#include <functional>

namespace decodium::flex {

enum class LinkState { Disconnected, Connecting, Handshaking, Connected, Failed };

class FlexApiClient : public QObject {
    Q_OBJECT

public:
    using Reply = std::function<void(int code, const QString& body)>;

    explicit FlexApiClient(QObject* parent = nullptr);
    ~FlexApiClient() override;

    LinkState state() const        { return m_state; }
    bool      isConnected() const  { return m_state == LinkState::Connected; }
    quint32   clientHandle() const { return m_handle; }
    QString   radioVersion() const { return m_version; }

    void setStationName(const QString& name) { m_stationName = name; }

    // Come ci si presenta alla radio.
    //
    // Un client GUI ha le sue slice e occupa uno dei posti MultiFlex (due su un
    // FLEX-6000). Decodium di solito non ne ha bisogno: legge la slice su cui
    // l'operatore e' sintonizzato in SmartSDR e comanda frequenza e PTT, come
    // fanno SmartSDR CAT e DAX. Percio' si guarda prima chi c'e': con una
    // stazione GUI gia' collegata ci si lega a quella come client secondario;
    // con la radio libera si prende il ruolo GUI e si lavora da soli.
    enum class Role {
        Auto,     // secondario se c'e' gia' una GUI, altrimenti GUI
        Gui,      // sempre GUI
        Bound,    // sempre secondario
    };
    void setRole(Role role) { m_role = role; }
    Role role() const { return m_role; }
    QString boundTo() const { return m_boundStation; }

    void connectToHost(const QHostAddress& address, quint16 port = 4992);
    void disconnectFromRadio();
    // Chiude quando la radio ha risposto ai comandi in sospeso (o dopo
    // `timeoutMs`). Chiudere subito dopo l'ultimo comando lascia la radio a
    // rispondere a una connessione chiusa: il reset che ne nasce puo' farle
    // buttare via proprio i comandi di chiusura non ancora letti.
    void closeAfterReplies(int timeoutMs = 500);
    // Spinge subito verso il sistema i comandi scritti, aspettando al piu'
    // `timeoutMs`: all'uscita del programma non c'e' piu' un ciclo degli
    // eventi che lo faccia, e un "xmit 0" rimasto nel buffer di Qt lascerebbe
    // la radio in trasmissione.
    void flushBlocking(int timeoutMs = 300);
    // Aspetta, bloccando, le risposte ai comandi in sospeso (al piu'
    // `timeoutMs`). Serve all'uscita: chiudere con dati non letti fa partire un
    // reset, e la radio puo' buttare via i comandi che non ha ancora letto —
    // compreso l'"xmit 0". Una risposta vuol dire che il comando l'ha letto.
    bool waitForReplies(int timeoutMs = 400);

    // Manda un comando. La risposta, se chiesta, arriva con il codice della
    // radio (0 = fatto) e il corpo.
    quint32 send(const QString& command, Reply reply = {});

    // Riga di stato "S<handle>|<oggetto> <k=v>...": l'oggetto ("slice 0",
    // "transmit", "stream 0x...") e i valori. Pubblica per le prove.
    static bool parseStatusLine(const QString& rest, QString* object, QMap<QString, QString>* kvs);

signals:
    void stateChanged();
    void boundToStation(const QString& station);
    void connected();          // stretta di mano finita: si possono creare i flussi
    void disconnected();
    void errorOccurred(const QString& message);
    void statusReceived(const QString& object, const QMap<QString, QString>& kvs);
    void radioMessage(const QString& text, bool isError);

private slots:
    void onConnected();
    void onDisconnected();
    void onReadyRead();
    void onSocketError(QAbstractSocket::SocketError error);
    void onKeepalive();

private:
    void setState(LinkState state);
    void processLine(const QString& line);
    void runHandshake();
    void registerAsGui();
    void bindTo(const QString& clientId, const QString& station);
    void subscribeEverything();
    void noteClientStatus(const QString& object, const QMap<QString, QString>& kvs);

    QTcpSocket m_socket;
    QByteArray m_buffer;
    QTimer     m_keepalive;

    LinkState m_state{LinkState::Disconnected};
    quint32   m_handle{0};
    quint32   m_sequence{0};
    QString   m_version;
    QString   m_stationName{QStringLiteral("Decodium")};
    Role      m_role{Role::Auto};
    QString   m_boundStation;
    bool      m_registered{false};
    QTimer    m_roleTimer;
    QTimer    m_closeTimer;
    bool      m_closing{false};
    QString   m_clientId;

    QHash<quint32, Reply> m_pending;
};

// "chiave=valore chiave=valore": un valore puo' contenere '=', si separa al primo.
QMap<QString, QString> parseKeyValues(const QString& body);

} // namespace decodium::flex
