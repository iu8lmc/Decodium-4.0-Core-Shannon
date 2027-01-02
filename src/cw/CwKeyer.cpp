#include "CwKeyer.h"
#include "CwProsign.h"
#include "CwSerialPorts.h"
#include "../net/DecodiumSerialPortRegistry.h"

#include <QElapsedTimer>
#include <QSerialPort>
#include <QThread>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QQueue>

namespace decodium::cw {

namespace {

// La tavola del codice Morse. Quella che manca da qui non si manda: meglio un
// carattere saltato che un carattere sbagliato in aria.
struct Letter {
    char c;
    const char* code;
};

constexpr Letter kTable[] = {
    {'A', ".-"},    {'B', "-..."},  {'C', "-.-."},  {'D', "-.."},   {'E', "."},
    {'F', "..-."},  {'G', "--."},   {'H', "...."},  {'I', ".."},    {'J', ".---"},
    {'K', "-.-"},   {'L', ".-.."},  {'M', "--"},    {'N', "-."},    {'O', "---"},
    {'P', ".--."},  {'Q', "--.-"},  {'R', ".-."},   {'S', "..."},   {'T', "-"},
    {'U', "..-"},   {'V', "...-"},  {'W', ".--"},   {'X', "-..-"},  {'Y', "-.--"},
    {'Z', "--.."},
    {'0', "-----"}, {'1', ".----"}, {'2', "..---"}, {'3', "...--"}, {'4', "....-"},
    {'5', "....."}, {'6', "-...."}, {'7', "--..."}, {'8', "---.."}, {'9', "----."},
    {'/', "-..-."}, {'?', "..--.."},{',', "--..--"},{'.', ".-.-.-"},{'=', "-...-"},
    {'+', ".-.-."}, {'-', "-....-"},{'@', ".--.-."},{':', "---..."},
    {'(', "-.--."}, {')', "-.--.-"}, {'"', ".-..-."}, {'\'', ".----."},
    {'&', ".-..."}, {'!', "-.-.--"}, {';', "-.-.-."}, {'$', "...-..-"}, {'_', "..--.-"},
};

// Aspetta il tempo giusto: si dorme a colpi corti — l'attesa lunga su Windows
// sbaglia di dieci millisecondi e piu' — e gli ultimi due si contano fermi qui,
// che e' l'unico modo di avere una spaziatura che non traballa.
void waitFor(qint64 microseconds, const std::atomic<quint64>& cancelledThrough, quint64 generation)
{
    QElapsedTimer clock;
    clock.start();
    while (cancelledThrough.load() < generation) {
        const qint64 left = microseconds - clock.nsecsElapsed() / 1000;
        if (left <= 0)
            return;
        if (left > 2000)
            QThread::usleep(static_cast<unsigned long>(qMin<qint64>(left - 2000, 5000)));
        else
            QThread::yieldCurrentThread();
    }
}

} // namespace

// ── Il lavoratore: vive nel suo thread e tiene in mano la porta ─────────────

class CwKeyerWorker : public QObject {
    Q_OBJECT

public:
    ~CwKeyerWorker() override { closePort(); }

public slots:
    bool openPort(const QString& name, const QString& line)
    {
        closePort();
        m_line = line.trimmed().toUpper() == QLatin1String("RTS") ? Line::Rts : Line::Dtr;
        QString conflictPort;
        QString conflictOwner;
        m_portLease = decodium::ports::SerialPortRegistry::acquire(
            {name}, QStringLiteral("CW serial keyer"), &conflictPort, &conflictOwner);
        if (!m_portLease.isValid()) {
            emit failed(tr("Cannot open %1: it is already reserved inside Decodium by %2")
                        .arg(name, conflictOwner.isEmpty() ? tr("another component") : conflictOwner));
            return false;
        }
        m_port = new QSerialPort(name);
        // Niente handshake: il piedino lo comandiamo noi, e se lo comanda anche
        // il driver si accavallano.
        m_port->setBaudRate(QSerialPort::Baud9600);
        m_port->setFlowControl(QSerialPort::NoFlowControl);
        if (!m_port->open(QIODevice::ReadWrite)) {
            const QString why = m_port->errorString();
            delete m_port;
            m_port = nullptr;
            m_portLease.release();
            emit failed(tr("Cannot open %1: %2").arg(name, why));
            return false;
        }
        key(false);
        connect(m_port, &QSerialPort::errorOccurred, m_port,
                [this](QSerialPort::SerialPortError error) {
            if (m_manualGeneration && (error == QSerialPort::ResourceError
                || error == QSerialPort::ReadError || error == QSerialPort::WriteError)) {
                const auto generation = m_manualGeneration;
                m_manualGeneration = 0;
                emit manualFault(generation, m_port->errorString());
                key(false);
            }
        });
        return true;
    }

    void closePort()
    {
        if (!m_port)
            return;
        m_manualGeneration = 0;
        key(false);
        m_port->close();
        delete m_port;
        m_port = nullptr;
        m_portLease.release();
    }

    bool setStraightKey(bool down, quint64 generation)
    {
        if (!m_port || (down && cancelled(generation)))
            return false;
        m_activeGeneration.store(down ? generation : 0);
        m_manualGeneration = 0;
        if (!key(down)) {
            const auto why = m_port->errorString();
            closePort(); // retry key-up before relinquishing the port
            emit failed(tr("Cannot switch the CW keying line: %1").arg(why));
            return false;
        }
        m_manualGeneration = down ? generation : 0;
        return true;
    }

    void enqueue(const QString& text, int wpm, quint64 generation)
    {
        {
            QMutexLocker lock(&m_mutex);
            m_queue.enqueue({text, qBound(5, wpm, 60), generation});
        }
        QMetaObject::invokeMethod(this, "drain", Qt::QueuedConnection);
    }

    void cancelThrough(quint64 generation)
    {
        quint64 current = m_cancelledThrough.load();
        while (current < generation
               && !m_cancelledThrough.compare_exchange_weak(current, generation)) {
        }
        {
            QMutexLocker lock(&m_mutex);
            m_queue.clear();
        }
        // Se non sta battendo nulla il worker deve comunque togliere il
        // piedino. Il numero evita che questo evento vecchio abbassi la linea
        // nel mezzo di una macro nuova arrivata subito dopo Ferma.
        QMetaObject::invokeMethod(this, "releaseKey", Qt::QueuedConnection,
                                  Q_ARG(quint64, generation));
    }

    void releaseKey(quint64 generation)
    {
        if (m_activeGeneration.load() <= generation)
            key(false);
    }

    Q_INVOKABLE void drain()
    {
        if (m_busy)
            return;
        m_busy = true;
        quint64 last = 0;
        forever {
            Job next;
            {
                QMutexLocker lock(&m_mutex);
                if (m_queue.isEmpty())
                    break;
                next = m_queue.dequeue();
            }
            if (cancelled(next.generation))
                continue;
            last = next.generation;
            if (sendNow(next.text, next.wpm, next.generation))
                emit textSent(next.text);
        }
        m_busy = false;
        if (last)
            emit finished(last);
    }

signals:
    void charStarted(quint64 generation, int index);
    void charSent(const QString& character);
    void textSent(const QString& text);
    void finished(quint64 generation);
    void manualFault(quint64 generation, const QString& why);
    void failed(const QString& why);

private:
    enum class Line { Dtr, Rts };

    struct Job {
        QString text;
        int wpm{24};
        quint64 generation{0};
    };

    bool cancelled(quint64 generation) const
    {
        return m_cancelledThrough.load() >= generation;
    }

    bool key(bool down)
    {
        if (!m_port)
            return false;
        if (m_line == Line::Rts)
            return m_port->setRequestToSend(down);
        return m_port->setDataTerminalReady(down);
    }

    bool sendNow(const QString& text, int wpm, quint64 generation)
    {
        if (!m_port || cancelled(generation))
            return false;
        m_activeGeneration.store(generation);
        bool complete = true;
        // Il punto: 1200 diviso le parole al minuto, come dice PARIS.
        const qint64 dot = 1200'000 / wpm;     // microsecondi
        const QString upper = text.toUpper();
        for (qsizetype index = 0; index < upper.size(); ++index) {
            const QChar raw = upper.at(index);
            if (cancelled(generation)) {
                complete = false;
                break;
            }
            if (raw == QLatin1Char(' ')) {
                // Fra due parole sette punti; tre sono gia' passati con
                // l'ultima lettera.
                waitFor(dot * 4, m_cancelledThrough, generation);
                if (cancelled(generation)) {
                    complete = false;
                    break;
                }
                emit charSent(QStringLiteral(" "));
                continue;
            }
            const QString code = CwKeyer::morseOf(raw);
            if (code.isEmpty())
                continue;
            for (qsizetype i = 0; i < code.size(); ++i) {
                if (cancelled(generation)) {
                    complete = false;
                    break;
                }
                key(true);
                if (i == 0)
                    emit charStarted(generation, static_cast<int>(index));
                waitFor(code.at(i) == QLatin1Char('-') ? dot * 3 : dot, m_cancelledThrough, generation);
                key(false);
                if (cancelled(generation)) {
                    complete = false;
                    break;
                }
                // Fra un elemento e l'altro un punto di silenzio.
                if (i + 1 < code.size())
                    waitFor(dot, m_cancelledThrough, generation);
            }
            if (!complete)
                break;
            emit charSent(QString(raw));
            // The final key-up has no following element gap: wait all three
            // dots here. A subsequent space adds four more for a seven-dot word gap.
            waitFor(dot * 3, m_cancelledThrough, generation);
            if (cancelled(generation)) {
                complete = false;
                break;
            }
        }
        key(false);
        if (m_activeGeneration.load() == generation)
            m_activeGeneration.store(0);
        return complete && !cancelled(generation);
    }

    QSerialPort* m_port{nullptr};
    decodium::ports::SerialPortLease m_portLease;
    Line m_line{Line::Dtr};
    QQueue<Job> m_queue;
    QMutex m_mutex;
    std::atomic<quint64> m_cancelledThrough{0};
    std::atomic<quint64> m_activeGeneration{0};
    quint64 m_manualGeneration{0};
    bool m_busy{false};
};

// ── La faccia pubblica ──────────────────────────────────────────────────────

CwKeyer::CwKeyer(QObject* parent)
    : QObject(parent)
    , m_thread(new QThread(this))
    , m_worker(new CwKeyerWorker)
{
    m_worker->moveToThread(m_thread);
    connect(m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &CwKeyerWorker::charStarted, this, &CwKeyer::charStarted);
    connect(m_worker, &CwKeyerWorker::charSent, this, &CwKeyer::charSent);
    connect(m_worker, &CwKeyerWorker::textSent, this, &CwKeyer::textSent);
    connect(m_worker, &CwKeyerWorker::failed, this, &CwKeyer::failed);
    connect(m_worker, &CwKeyerWorker::manualFault, this, [this](quint64 generation, const QString& why) {
        if (m_straightDown && generation == m_generation.load()) {
            close();
            emit failed(why);
        }
    });
    connect(m_worker, &CwKeyerWorker::finished, this, [this](quint64 generation) {
        if (generation != m_generation.load())
            return;
        m_sending = false;
        emit finished();
    });
    // La manipolazione vuole precedenza: un ritardo qui si sente in aria.
    m_thread->start(QThread::TimeCriticalPriority);
}

CwKeyer::~CwKeyer()
{
    stop();
    // Non aspettare con una chiamata bloccante il worker: se l'uscita arriva
    // mentre sta manipolando un carattere, quella attesa puo' tenere vivo il
    // processo anche dopo la chiusura della finestra. stop() invalida in modo
    // atomico il messaggio in corso, quindi il worker esce subito dall'attesa
    // Morse e processa queste due richieste nell'ordine.
    if (!m_thread->isRunning())
        return;
    QMetaObject::invokeMethod(m_worker, "closePort", Qt::QueuedConnection);
    m_thread->quit();
    if (!m_thread->wait(1500)) {
        // Ultima rete di sicurezza: un driver seriale difettoso non deve mai
        // rendere impossibile terminare Decodium.
        m_thread->terminate();
        m_thread->wait(500);
    }
}

bool CwKeyer::open(const QString& port, const QString& line)
{
    if (m_open)
        close();
    if (port.trimmed().isEmpty()) {
        emit failed(tr("No serial port chosen for the CW keyer"));
        return false;
    }
    m_port = port.trimmed();
    m_open = false;
    bool opened = false;
    // A queued signal cannot update m_open while the GUI waits for this
    // blocking worker call. Read its return value instead; no stale opened
    // signal can later mark a closed port as open.
    const bool invoked = QMetaObject::invokeMethod(m_worker, "openPort", Qt::BlockingQueuedConnection,
                              Q_RETURN_ARG(bool, opened), Q_ARG(QString, m_port), Q_ARG(QString, line));
    m_open = invoked && opened;
    return m_open;
}

void CwKeyer::close()
{
    stop();
    QMetaObject::invokeMethod(m_worker, "closePort", Qt::BlockingQueuedConnection);
    m_open = false;
    m_port.clear();
}

quint64 CwKeyer::send(const QString& text, int wpm)
{
    if (!m_open || m_straightDown || text.trimmed().isEmpty())
        return 0;
    m_sending = true;
    const quint64 generation = m_generation.fetch_add(1) + 1;
    m_worker->enqueue(text, wpm, generation);
    return generation;
}

bool CwKeyer::setStraightKey(bool down)
{
    if (down == m_straightDown)
        return true;
    if (!m_open || m_sending)
        return false;
    // The port belongs to the worker. Complete each edge before returning so
    // neither a queued press nor an old text completion can outlive key-up.
    const quint64 generation = m_generation.fetch_add(1) + 1;
    bool ok = false;
    const bool invoked = QMetaObject::invokeMethod(m_worker, "setStraightKey",
        Qt::BlockingQueuedConnection, Q_RETURN_ARG(bool, ok),
        Q_ARG(bool, down), Q_ARG(quint64, generation));
    if (!invoked || !ok) {
        m_worker->cancelThrough(generation);
        m_straightDown = false;
        m_open = false;
        return false;
    }
    m_straightDown = down;
    return true;
}

void CwKeyer::stop()
{
    if (m_straightDown)
        setStraightKey(false);
    const quint64 generation = m_generation.fetch_add(1) + 1;
    m_worker->cancelThrough(generation);
    m_sending = false;
}

QStringList CwKeyer::ports()
{
    return availableSerialPorts();
}

int CwKeyer::millisFor(const QString& text, int wpm, QVector<CharacterStart>* starts)
{
    if (starts)
        starts->clear();
    const int speed = qBound(5, wpm, 60);
    qint64 units = 0;
    const auto elapsedMs = [&] { return static_cast<int>((units * 1200 + speed / 2) / speed); };
    bool first = true;
    const QString upper = text.toUpper();
    for (qsizetype index = 0; index < upper.size(); ++index) {
        const QChar c = upper.at(index);
        if (c == QLatin1Char(' ')) {
            units += 7;                // sette punti fra due parole
            first = true;
            continue;
        }
        const QString code = morseOf(c);
        if (code.isEmpty())
            continue;
        if (!first)
            units += 3;                // tre punti fra una lettera e l'altra
        if (starts)
            starts->append(CharacterStart{static_cast<int>(index), elapsedMs()});
        first = false;
        for (qsizetype i = 0; i < code.size(); ++i) {
            units += code.at(i) == QLatin1Char('-') ? 3 : 1;
            if (i + 1 < code.size())
                ++units;               // un punto fra gli elementi
        }
    }
    // Keep fractional dot durations until the end. Integer 1200/WPM shortened
    // every unit (for example 66 ms instead of 66.67 ms at 18 WPM), making
    // character and word gaps progressively too short in duration estimates.
    return elapsedMs();
}

QString CwKeyer::morseOf(QChar c)
{
    if (c == errorProsign)
        return QStringLiteral("........");
    const char upper = c.toUpper().toLatin1();
    for (const Letter& letter : kTable) {
        if (letter.c == upper)
            return QString::fromLatin1(letter.code);
    }
    return {};
}

} // namespace decodium::cw

#include "CwKeyer.moc"
