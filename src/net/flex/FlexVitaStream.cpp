#include "FlexVitaStream.h"

#include "FlexTrace.h"

#include <QNetworkDatagram>
#include <QVariant>
#include <QtEndian>

#include <chrono>
#include <cstring>

#ifdef _WIN32
// timeBeginPeriod senza tirarsi dietro windows.h qui: e' in winmm.
extern "C" __declspec(dllimport) unsigned int __stdcall timeBeginPeriod(unsigned int);
extern "C" __declspec(dllimport) unsigned int __stdcall timeEndPeriod(unsigned int);
#endif

namespace decodium::flex {

bool nativeSendTo(std::intptr_t descriptor, std::uint32_t ipv4, std::uint16_t port,
                  const char* data, int length);
void* nativeCreatePrecisionTimer();
void nativePrecisionSleepUs(void* timer, int microseconds);
void nativeDestroyPrecisionTimer(void* timer);
void nativeRaiseThreadPriority();

namespace {

quint64 nowNs()
{
    return static_cast<quint64>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
}

} // namespace

// ── FlexTxPacer ─────────────────────────────────────────────────────────────

FlexTxPacer::FlexTxPacer() = default;

FlexTxPacer::~FlexTxPacer()
{
    stop();
}

void FlexTxPacer::start(qintptr socketDescriptor, const QHostAddress& radio, quint16 port)
{
    stop();
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_descriptor = socketDescriptor;
        m_radio = radio;
        m_port = port;
        m_stop = false;
        m_queue.clear();
        m_streaming = false;
    }
    m_thread = decodium::QtWorkerThread([this] { run(); });
}

void FlexTxPacer::stop()
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = true;
        m_queue.clear();
        m_streaming = false;
    }
    m_wake.notify_all();
    if (m_thread.joinable())
        m_thread.join();
    m_descriptor = -1;
}

void FlexTxPacer::setDrainedCallback(std::function<void()> callback)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_drained = std::move(callback);
}

void FlexTxPacer::enqueue(std::vector<float> samples, quint64 playAtNs)
{
    if (samples.empty())
        return;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (playAtNs == 0)
            playAtNs = nowNs() + static_cast<quint64>(kLeadNs);
        if (!m_streaming && m_queue.empty()) {
            m_queueStartNs = playAtNs;
        } else {
            // Dove finira' quello che c'e' gia'.
            const quint64 base = m_streaming ? m_streamStartNs : m_queueStartNs;
            const quint64 queuedEnd = base
                + (m_samplesOut * (m_streaming ? 1u : 0u) + m_queue.size()) * 1'000'000'000ull / kRate;
            // Una pausa di piu' di 20 ms si riempie di silenzio; uno scarto
            // minore e' arrotondamento.
            if (playAtNs > queuedEnd + 20'000'000ull) {
                const quint64 gap = (playAtNs - queuedEnd) * kRate / 1'000'000'000ull;
                m_queue.insert(m_queue.end(), static_cast<size_t>(gap), 0.0f);
            }
        }
        m_queue.insert(m_queue.end(), samples.begin(), samples.end());
    }
    m_wake.notify_all();
}

void FlexTxPacer::truncate(int keepMs)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const size_t keep = static_cast<size_t>(qMax(0, keepMs)) * kRate / 1000;
    if (m_queue.size() > keep)
        m_queue.resize(keep);
}

bool FlexTxPacer::idle() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return !m_streaming && m_queue.empty();
}

QByteArray FlexTxPacer::buildPacket(quint32 streamId, const float* mono, quint8 packetCount,
                                    quint64 sampleCount)
{
    QByteArray payload(kFramesPerPacket * 2 * static_cast<int>(sizeof(float)), '\0');
    auto* out = reinterpret_cast<uchar*>(payload.data());
    for (int i = 0; i < kFramesPerPacket; ++i) {
        // Big-endian, come tutto in un VITA-49: si passa per l'intero perche'
        // i byte di un float non si scambiano altrimenti. Due canali uguali.
        quint32 bits;
        std::memcpy(&bits, &mono[i], sizeof bits);
        qToBigEndian<quint32>(bits, out + i * 8);
        qToBigEndian<quint32>(bits, out + i * 8 + 4);
    }
    return buildFlexDataPacket(VitaPacketType::IfDataWithStream, streamId, FlexClass::DaxAudio,
                               payload.constData(), payload.size(), packetCount, sampleCount);
}

bool FlexTxPacer::sendDatagram(const QByteArray& packet)
{
    return nativeSendTo(static_cast<std::intptr_t>(m_descriptor), m_radio.toIPv4Address(), m_port,
                        packet.constData(), packet.size());
}

void FlexTxPacer::run()
{
#ifdef _WIN32
    timeBeginPeriod(1);
#endif
    nativeRaiseThreadPriority();
    void* const precisionTimer = nativeCreatePrecisionTimer();
    // Attesa fuori dal blocco del mutex: chi accoda audio non deve aspettarla.
    const auto pause = [&](std::unique_lock<std::mutex>& lk, int microseconds) {
        lk.unlock();
        nativePrecisionSleepUs(precisionTimer, microseconds);
        lk.lock();
    };
    std::vector<QByteArray> outgoing;
    std::function<void()> drained;
    std::unique_lock<std::mutex> lock(m_mutex);
    bool firstPacketNoted = false;
    while (!m_stop) {
        if (!m_streaming && m_queue.empty()) {
            m_wake.wait(lock, [this] { return m_stop || !m_queue.empty(); });
            continue;
        }

        const quint64 now = nowNs();
        if (!m_streaming) {
            if (now + static_cast<quint64>(kLeadNs) < m_queueStartNs) {
                const auto waitNs = m_queueStartNs - now - static_cast<quint64>(kLeadNs);
                pause(lock, static_cast<int>(qMin<quint64>(waitNs, 1'000'000ull) / 1000ull));
                continue;
            }
            m_streaming = true;
            m_streamStartNs = m_queueStartNs;
            m_samplesOut = 0;
        }

        // Quanti campioni devono essere partiti adesso, compreso l'anticipo.
        const qint64 elapsed = static_cast<qint64>(now) + kLeadNs - static_cast<qint64>(m_streamStartNs);
        const quint64 due = elapsed > 0 ? static_cast<quint64>(elapsed) * kRate / 1'000'000'000ull : 0;
        // In ritardo solo se c'e' un pacchetto intero da mandare: l'attesa della
        // coda corta di una trasmissione non e' un ritardo.
        if (due > m_samplesOut + 4 * kFramesPerPacket && m_queue.size() >= static_cast<size_t>(kFramesPerPacket))
            m_late.fetch_add(1);

        const quint32 sid = m_streamId.load();
        std::vector<float> block(kFramesPerPacket);
        while (m_samplesOut < due && !m_queue.empty()) {
            const size_t take = qMin<size_t>(kFramesPerPacket, m_queue.size());
            // Un pezzo piu' corto di un pacchetto si manda solo se e' la coda
            // della trasmissione: in ritardo di oltre 100 ms vuol dire che dopo
            // non arriva piu' niente. Altrimenti si aspetta il resto.
            if (take < kFramesPerPacket && due < m_samplesOut + kFramesPerPacket + kRate / 10)
                break;
            std::fill(block.begin(), block.end(), 0.0f);
            for (size_t i = 0; i < take; ++i) {
                block[i] = m_queue.front();
                m_queue.pop_front();
            }
            if (sid != 0)
                outgoing.push_back(buildPacket(sid, block.data(), m_packetCount, m_sampleCount));
            m_packetCount = static_cast<quint8>((m_packetCount + 1) & 0x0F);
            m_sampleCount += kFramesPerPacket;
            m_samplesOut += kFramesPerPacket;
        }

        bool justDrained = false;
        if (m_queue.empty()) {
            m_streaming = false;
            justDrained = true;
            drained = m_drained;
        }

        if (!outgoing.empty()) {
            lock.unlock();
            for (const QByteArray& packet : outgoing) {
                if (sendDatagram(packet)) {
                    m_sent.fetch_add(1);
                    const quint64 sentAt = nowNs();
                    m_lastSendNs.store(sentAt);
                    m_txStatSent.fetch_add(1);
                    const quint64 prev = m_txPrevSendNs.exchange(sentAt);
                    if (prev == 0) {
                        m_txFirstSendNs.store(sentAt);
                    } else {
                        const quint64 gap = sentAt - prev;
                        if (gap > 15'000'000ull)
                            m_txGapsOver15.fetch_add(1);
                        if (gap > m_txMaxGapNs.load()) {
                            m_txMaxGapNs.store(gap);
                            m_txMaxGapAtNs.store(sentAt);
                        }
                    }
                    if (!firstPacketNoted) {
                        firstPacketNoted = true;
                        traceNote(QStringLiteral("primo pacchetto di trasmissione verso %1:%2, "
                                                 "flusso 0x%3, %4 byte")
                                      .arg(m_radio.toString())
                                      .arg(m_port)
                                      .arg(sid, 8, 16, QLatin1Char('0'))
                                      .arg(packet.size()));
                    }
                }
            }
            outgoing.clear();
            lock.lock();
        }
        if (justDrained && drained) {
            lock.unlock();
            drained();
            lock.lock();
            drained = nullptr;
            continue;
        }
        if (m_streaming)
            pause(lock, 1000);
    }
    nativeDestroyPrecisionTimer(precisionTimer);
#ifdef _WIN32
    timeEndPeriod(1);
#endif
}

// ── FlexVitaStream ──────────────────────────────────────────────────────────

FlexVitaStream::FlexVitaStream(QObject* parent)
    : QObject(parent)
{
    connect(&m_socket, &QUdpSocket::readyRead, this, &FlexVitaStream::onDatagrams);
}

FlexVitaStream::~FlexVitaStream()
{
    stop();
}

bool FlexVitaStream::start(quint16 preferredPort)
{
    stop();
    if (!m_socket.bind(QHostAddress::AnyIPv4, preferredPort)) {
        emit errorOccurred(tr("Cannot open the VITA-49 UDP socket: %1").arg(m_socket.errorString()));
        return false;
    }
    // Un secondo di audio a 24 kHz stereo: un ciclo degli eventi fermo non
    // perde niente di recuperabile.
    m_socket.setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, QVariant(1 << 20));
    m_lastSeq.clear();
    m_classesSeen.clear();
    if (!m_radioAddress.isNull())
        m_pacer.start(m_socket.socketDescriptor(), m_radioAddress, m_radioPort);
    return true;
}

void FlexVitaStream::stop()
{
    m_pacer.stop();
    m_socket.close();
    m_audioStreamId = 0;
    m_pacer.setStreamId(0);
    m_lastSeq.clear();
    m_classesSeen.clear();
}

void FlexVitaStream::setRadioEndpoint(const QHostAddress& address, quint16 port)
{
    m_radioAddress = address;
    m_radioPort    = port;
    if (isRunning())
        m_pacer.start(m_socket.socketDescriptor(), m_radioAddress, m_radioPort);
}

bool FlexVitaStream::decodeAudio(const VitaPacket& packet, std::vector<float>& mono)
{
    mono.clear();
    if (packet.payloadBytes <= 0)
        return false;
    if (packet.classId.flexClass() == FlexClass::DaxAudioReducedBw) {
        const int frames = packet.payloadBytes / 2;
        mono.resize(static_cast<size_t>(frames));
        for (int i = 0; i < frames; ++i)
            mono[static_cast<size_t>(i)] = static_cast<float>(qFromBigEndian<qint16>(packet.payload + i * 2)) / 32768.0f;
        return frames > 0;
    }
    if (packet.classId.flexClass() != FlexClass::DaxAudio)
        return false;
    // float32 stereo big-endian; i due canali si mediano.
    const int frames = packet.payloadBytes / 8;
    mono.resize(static_cast<size_t>(frames));
    for (int i = 0; i < frames; ++i) {
        float left, right;
        const quint32 lb = qFromBigEndian<quint32>(packet.payload + i * 8);
        const quint32 rb = qFromBigEndian<quint32>(packet.payload + i * 8 + 4);
        std::memcpy(&left, &lb, sizeof left);
        std::memcpy(&right, &rb, sizeof right);
        mono[static_cast<size_t>(i)] = 0.5f * (left + right);
    }
    return frames > 0;
}

void FlexVitaStream::onDatagrams()
{
    while (m_socket.hasPendingDatagrams()) {
        const QNetworkDatagram dgram = m_socket.receiveDatagram();
        const QByteArray data = dgram.data();

        VitaPacket packet;
        if (!parseVitaPacket(data, packet))
            continue;

        ++m_packets;
        trackSequence(packet);

        const quint16 klass = packet.classId.packetClass;
        if (!m_classesSeen.contains(klass)) {
            m_classesSeen.insert(klass);
            traceNote(QStringLiteral("primo pacchetto di classe 0x%1 sul flusso 0x%2, %3 byte utili")
                          .arg(klass, 4, 16, QLatin1Char('0'))
                          .arg(packet.streamId, 8, 16, QLatin1Char('0'))
                          .arg(packet.payloadBytes));
        }

        switch (packet.classId.flexClass()) {
        case FlexClass::DaxAudio:
        case FlexClass::DaxAudioReducedBw:
            if (m_audioStreamId != 0 && packet.streamId != m_audioStreamId)
                break;
            if (decodeAudio(packet, m_scratch))
                emit audioReceived(m_scratch);
            break;
        case FlexClass::Meter:
            handleMeters(packet);
            break;
        default:
            break;
        }
    }
}

void FlexVitaStream::trackSequence(const VitaPacket& packet)
{
    // Il contatore da 4 bit gira ogni 16 pacchetti: un salto e' un pacchetto
    // perso dalla rete, che nell'audio e' un buco.
    const auto it = m_lastSeq.constFind(packet.streamId);
    if (it != m_lastSeq.constEnd()) {
        const quint8 expected = static_cast<quint8>((*it + 1) & 0x0F);
        if (packet.packetCount != expected)
            m_lost += static_cast<quint64>((static_cast<int>(packet.packetCount) - static_cast<int>(expected) + 16) % 16);
    }
    m_lastSeq.insert(packet.streamId, packet.packetCount);
}

void FlexVitaStream::handleMeters(const VitaPacket& packet)
{
    QHash<quint16, qint16> meters;
    const int count = packet.payloadBytes / 4;
    meters.reserve(count);
    for (int i = 0; i < count; ++i) {
        const quint16 id    = qFromBigEndian<quint16>(packet.payload + i * 4);
        const qint16  value = qFromBigEndian<qint16>(packet.payload + i * 4 + 2);
        meters.insert(id, value);
    }
    if (!meters.isEmpty())
        emit metersReceived(meters);
}

} // namespace decodium::flex
