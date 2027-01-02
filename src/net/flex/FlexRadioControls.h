// FlexRadio nativo: i controlli della radio (potenza, ATU, NB, NR, AGC, filtri,
// antenne, audio, profili, meter di trasmissione) per il pannello dedicato.
//
// Tiene lo stato che la radio racconta (slice in uso, "transmit", "radio",
// "atu", profili, meter) e manda i comandi dell'API SmartSDR. Non conosce la
// rete: i comandi escono da un "sender" che gli da' FlexRadioLink, quindi la
// stessa classe si prova senza una radio.
//
// Regole che valgono per ogni comando:
//  - solo quelli in lista, con valori nei limiti (un cursore che esce dai limiti
//    si ferma al limite, un nome che non e' in lista si scarta);
//  - un parametro per comando (la radio, se uno fallisce, non applica i
//    successivi e puo' rispondere "ok" lo stesso);
//  - il valore nuovo vale subito sul pannello; se la radio rifiuta il comando si
//    torna a quello di prima e l'operatore legge perche';
//  - un cursore trascinato manda un comando ogni 40 ms al piu', l'ultimo valore.
#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QMap>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>

#include <functional>

namespace decodium::flex {

class FlexRadioControls : public QObject {
    Q_OBJECT

    // Ci sono controlli da mostrare: una slice in uso e la radio che risponde.
    Q_PROPERTY(bool available READ available NOTIFY changed)
    // Le tre fotografie della radio, con i valori nel tipo giusto (numeri come
    // numeri); le liste (ant_list, mode_list, step_list) restano testo separato
    // da virgole.
    Q_PROPERTY(QVariantMap slice READ slice NOTIFY changed)
    Q_PROPERTY(QVariantMap transmit READ transmit NOTIFY changed)
    Q_PROPERTY(QVariantMap radio READ radio NOTIFY changed)
    Q_PROPERTY(QVariantMap atu READ atu NOTIFY changed)
    // Gli amplificatori che la radio conosce (Power Genius XL...): handle, model,
    // serial, ip, ant, state, operate, fault, transmitting.
    Q_PROPERTY(QVariantList amplifiers READ amplifiers NOTIFY changed)
    Q_PROPERTY(QStringList txProfiles READ txProfiles NOTIFY changed)
    Q_PROPERTY(QString txProfile READ txProfile NOTIFY changed)
    // Meter di trasmissione e alimentazione: fwdW, refW, swr, alc, paTemp,
    // supplyV, e "tx" (vero se la radio li ha dichiarati).
    Q_PROPERTY(QVariantMap meters READ meters NOTIFY metersChanged)
    // Chi mostra i meter lo dice: senza nessuno che guarda non si emette nulla.
    Q_PROPERTY(bool metersWanted READ metersWanted WRITE setMetersWanted NOTIFY metersWantedChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY errorChanged)

public:
    using Reply = std::function<void(int code, const QString& body)>;
    using Sender = std::function<void(const QString& command, Reply reply)>;

    explicit FlexRadioControls(QObject* parent = nullptr);

    void setSender(Sender sender) { m_sender = std::move(sender); }
    // Comandi accorpati non ancora partiti.
    bool hasPendingCommands() const { return !m_pendingOrder.isEmpty(); }

    // ── dal collegamento ────────────────────────────────────────────────
    void reset();
    int  sliceIndex() const { return m_sliceIndex; }
    // La slice in uso cambia (o nasce): lo stato completo che si conosce.
    void setSlice(int index, const QMap<QString, QString>& fields);
    // Un aggiornamento a pezzi della slice in uso.
    void applySliceUpdate(const QMap<QString, QString>& update);
    // "transmit", "radio", "atu" e i profili ("profile tx", "profile mic").
    void applyStatus(const QString& object, const QMap<QString, QString>& kvs);
    // "meter 7.src=TX-#7.num=1#7.nam=FWDPWR#7.unit=dBm#...".
    void applyMeterDefinitions(const QMap<QString, QString>& kvs);
    void applyMeterValues(const QHash<quint16, qint16>& raw);

    // ── per il pannello ─────────────────────────────────────────────────
    bool available() const { return m_sliceIndex >= 0; }
    QVariantMap slice() const { return toVariantMap(m_slice); }
    QVariantMap transmit() const { return toVariantMap(m_transmit); }
    QVariantMap radio() const { return toVariantMap(m_radio); }
    QVariantMap atu() const { return toVariantMap(m_atu); }
    QVariantList amplifiers() const;
    QStringList txProfiles() const { return m_txProfiles; }
    QString txProfile() const { return m_txProfile; }
    QVariantMap meters() const { return m_meters; }
    bool metersWanted() const { return !m_meterUsers.isEmpty(); }
    void setMetersWanted(bool on);
    // Piu' finestre possono volere i meter (pannello, Decometer): ognuna si
    // dichiara col suo nome e i meter restano accesi finche' ne resta una.
    Q_INVOKABLE void setMetersUser(const QString& who, bool on);
    QString lastError() const { return m_lastError; }

    // Un'opzione della slice ("nb", "nb_level", "agc_mode", "rit_freq"...).
    // Restituisce falso se il nome non e' in lista o il valore non e' ammesso.
    Q_INVOKABLE bool setSliceOption(const QString& key, const QVariant& value);
    // Il filtro di ricezione, in Hz sul portante (es. 100 e 2800).
    Q_INVOKABLE bool setSliceFilter(int lowHz, int highHz);
    // "rfpower", "tunepower", "compander", "compander_level",
    // "speech_processor_enable", "speech_processor_level".
    Q_INVOKABLE bool setTransmitOption(const QString& key, const QVariant& value);
    // "lineout" o "headphone"; "gain" (0-100) o "mute" (0/1).
    Q_INVOKABLE bool setMixer(const QString& output, const QString& what, int value);
    // Operate (vero) o standby di un amplificatore, dall'handle che la radio ha
    // dato ("amplifier set <handle> operate=1|0"). Falso se l'amplificatore non e' noto.
    Q_INVOKABLE bool setAmplifierOperate(const QString& handle, bool operate);
    Q_INVOKABLE void atuStart();
    Q_INVOKABLE void atuBypass();
    Q_INVOKABLE bool loadTxProfile(const QString& name);
    Q_INVOKABLE void clearError();

    // Per le prove e per il registro: come si decodifica un valore di meter.
    static double scaleMeter(qint16 raw, const QString& unit, double low, double high);

signals:
    void changed();
    void metersChanged();
    void metersWantedChanged();
    void errorChanged();

private:
    enum class Kind { Bool, Int, Enum };
    struct Rule {
        Kind    kind{Kind::Int};
        int     lo{0};
        int     hi{100};
        QStringList choices;
    };
    struct MeterDef {
        QString name;
        QString source;
        QString unit;
        double  low{0.0};
        double  high{0.0};
    };

    static QVariantMap toVariantMap(const QMap<QString, QString>& fields);
    static QVariant toVariant(const QString& text);
    static QString normalise(const Rule& rule, const QVariant& value, bool* ok);

    bool sendSet(QMap<QString, QString>& store, const QString& storeKey, const QString& value,
                 const QString& commandKey, const QString& command);
    void sendNow(const QString& command, const QString& what, std::function<void()> undo);
    void setError(const QString& text);
    void merge(QMap<QString, QString>& store, const QMap<QString, QString>& update);
    void emitChanged();
    void flushPending();

    Sender m_sender;
    int    m_sliceIndex{-1};
    QMap<QString, QString> m_slice;
    QMap<QString, QString> m_transmit;
    QMap<QString, QString> m_radio;
    QMap<QString, QString> m_atu;
    QMap<QString, QMap<QString, QString>> m_amplifiers;   // per handle
    QHash<QString, bool> m_amplifierWanted;               // operate chiesto, per handle
    QStringList m_txProfiles;
    QString     m_txProfile;
    QHash<quint16, MeterDef> m_meterDefs;
    QVariantMap m_meters;
    QSet<QString> m_meterUsers;
    QElapsedTimer m_metersClock;
    QString     m_lastError;

    // Cursori trascinati: l'ultimo valore per comando, mandato a scaglioni.
    QStringList m_pendingOrder;
    QHash<QString, QString> m_pendingCommand;
    QHash<QString, std::function<void()>> m_pendingUndo;
    QHash<QString, QString> m_pendingWhat;
    QTimer m_pendingTimer;
    // Quando e' stato toccato l'ultima volta ogni valore: per qualche istante lo
    // stato che torna dalla radio non lo riporta indietro.
    QHash<QString, qint64> m_touchedMs;
    QElapsedTimer m_clock;
    QTimer m_changedTimer;
    bool   m_changedDue{false};

    static const QHash<QString, Rule>& sliceRules();
    static const QHash<QString, Rule>& transmitRules();
};

} // namespace decodium::flex
