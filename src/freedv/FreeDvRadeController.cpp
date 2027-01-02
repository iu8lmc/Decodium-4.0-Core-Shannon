#include "FreeDvRadeController.h"

#include "../ssb/SsbDsp.h"

#include <QAudioSink>
#include <QAudioSource>
#include <QIODevice>
#include <QMediaDevices>
#include <QMutex>
#include <QMutexLocker>
#include <QQueue>
#include <QSettings>
#include <QThread>
#include <QWaitCondition>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

#if DECODIUM_HAS_FREEDV
#include "rade_api.h"
#include "rade_speech.h"
#endif

namespace {

class StreamingResampler {
public:
    StreamingResampler(double inputRate, double outputRate)
        : step_(inputRate / outputRate), cutoff_(0.47 * std::min(1.0, outputRate / inputRate)) {}

    QVector<short> process(const QVector<short>& input)
    {
        for (short sample : input)
            samples_.push_back(static_cast<float>(sample) / 32768.0f);
        QVector<short> output;
        constexpr int halfTaps = 24;
        while (position_ + halfTaps < static_cast<double>(samples_.size())) {
            const int center = static_cast<int>(std::floor(position_));
            double weighted = 0.0;
            double weightSum = 0.0;
            for (int tap = -halfTaps + 1; tap <= halfTaps; ++tap) {
                const int sourceIndex = center + tap;
                if (sourceIndex < 0 || sourceIndex >= static_cast<int>(samples_.size()))
                    continue;
                const double distance = static_cast<double>(sourceIndex) - position_;
                const double normalized = distance / halfTaps;
                if (std::abs(normalized) >= 1.0)
                    continue;
                const double window = 0.42 + 0.5 * std::cos(3.14159265358979323846 * normalized)
                                    + 0.08 * std::cos(6.28318530717958647692 * normalized);
                const double x = 2.0 * cutoff_ * distance;
                const double sinc = std::abs(x) < 1e-12 ? 1.0 : std::sin(3.14159265358979323846 * x)
                                                               / (3.14159265358979323846 * x);
                const double weight = 2.0 * cutoff_ * sinc * window;
                weighted += static_cast<double>(samples_[static_cast<std::size_t>(sourceIndex)]) * weight;
                weightSum += weight;
            }
            const double value = std::abs(weightSum) > 1e-12 ? weighted / weightSum : 0.0;
            output.append(static_cast<short>(std::lround(std::clamp(value * 32768.0,
                                                                      -32768.0, 32767.0))));
            position_ += step_;
        }
        const int discard = std::max(0, static_cast<int>(std::floor(position_)) - halfTaps);
        if (discard > 0) {
            samples_.erase(samples_.begin(), samples_.begin() + discard);
            position_ -= discard;
        }
        return output;
    }

    void reset() { samples_.clear(); position_ = 0.0; }

private:
    double step_;
    double cutoff_;
    double position_{0.0};
    std::vector<float> samples_;
};

} // namespace

class RadeWorker final : public QThread {
    Q_OBJECT
public:
    explicit RadeWorker(bool v2) : v2_(v2) {}
    ~RadeWorker() override { requestStop(); wait(); }

    void enqueueRx(const QVector<short>& samples)
    {
        if (samples.isEmpty()) return;
        QMutexLocker lock(&mutex_);
        // A stale RX backlog is less useful than current radio audio. Never let
        // the modem consume seconds-old samples after a UI/CPU stall.
        int rxJobs = 0;
        for (const Job& job : jobs_)
            if (job.kind == Kind::Rx) ++rxJobs;
        while (rxJobs >= 30) {
            for (auto it = jobs_.begin(); it != jobs_.end(); ++it) {
                if (it->kind == Kind::Rx) { jobs_.erase(it); --rxJobs; break; }
            }
        }
        jobs_.enqueue({Kind::Rx, samples});
        condition_.wakeOne();
    }

    bool enqueueTxSpeech(const QVector<short>& samples)
    {
        if (samples.isEmpty()) return true;
        QMutexLocker lock(&mutex_);
        if (stopping_) return false;
        int queuedTxJobs = 0;
        for (const Job& job : jobs_)
            if (job.kind == Kind::Tx) ++queuedTxJobs;
        if (queuedTxJobs >= 20) return false;
        jobs_.enqueue({Kind::Tx, samples});
        condition_.wakeOne();
        return true;
    }

    void finishTx()
    {
        QMutexLocker lock(&mutex_);
        if (!stopping_) {
            jobs_.enqueue({Kind::FinishTx, {}});
            condition_.wakeOne();
        }
    }

    void requestStop()
    {
        QMutexLocker lock(&mutex_);
        stopping_ = true;
        jobs_.clear();
        condition_.wakeAll();
    }

signals:
    void ready(bool ok, const QString& error);
    void speechReady(const QVector<short>& samples);
    void txAudioReady(const QVector<short>& samples);
    void txFinished();
    void rxStats(bool synced, double snr, double frequencyOffset);

protected:
    void run() override
    {
#if DECODIUM_HAS_FREEDV
        char rxModel[] = "";
        const int flags = RADE_VERBOSE_0 | (v2_ ? RADE_MODE_V2 : 0);
        rade_initialize();
        modem_ = rade_open(rxModel, flags);
        speechDecoder_ = rade_speech_dec_open();
        speechEncoder_ = rade_speech_enc_open();
        if (!modem_ || !speechDecoder_ || !speechEncoder_) {
            emit ready(false, QStringLiteral("RADE could not initialise its modem or vocoder"));
            cleanup();
            return;
        }
        rxMax_ = rade_nin_max(modem_);
        featureCount_ = rade_n_features_in_out(modem_);
        txOutputCount_ = rade_n_tx_out(modem_);
        txEooCount_ = rade_n_tx_eoo_out(modem_);
        eooBits_.resize(static_cast<std::size_t>(std::max(0, rade_n_eoo_bits(modem_))));
        if (rxMax_ <= 0 || featureCount_ <= 0 || txOutputCount_ <= 0 || txEooCount_ <= 0
                || featureCount_ % RADE_SPEECH_NB_FEATURES != 0) {
            emit ready(false, QStringLiteral("RADE returned unsupported modem frame sizes"));
            cleanup();
            return;
        }
        rxInput_.resize(static_cast<std::size_t>(rxMax_));
        features_.resize(static_cast<std::size_t>(featureCount_));
        rxResampler_ = std::make_unique<StreamingResampler>(12000.0, 8000.0);
        txResampler_ = std::make_unique<StreamingResampler>(8000.0, 12000.0);
        emit ready(true, QString());

        for (;;) {
            Job job;
            {
                QMutexLocker lock(&mutex_);
                while (jobs_.isEmpty() && !stopping_)
                    condition_.wait(&mutex_);
                if (stopping_) break;
                job = jobs_.dequeue();
            }
            if (job.kind == Kind::Rx) processRx(job.samples);
            else if (job.kind == Kind::Tx) processTx(job.samples);
            else finishTransmit();
        }
        cleanup();
#else
        emit ready(false, QStringLiteral("FreeDV/RADE support is not built"));
#endif
    }

private:
    enum class Kind { Rx, Tx, FinishTx };
    struct Job { Kind kind; QVector<short> samples; };

#if DECODIUM_HAS_FREEDV
    void processRx(const QVector<short>& input)
    {
        rxPending_ += rxResampler_->process(input);
        QVector<short> decoded;
        int offset = 0;
        while (offset < rxPending_.size()) {
            const int nin = rade_nin(modem_);
            if (nin <= 0 || nin > rxMax_ || rxPending_.size() - offset < nin) break;
            for (int i = 0; i < nin; ++i) {
                rxInput_[static_cast<std::size_t>(i)].real =
                    static_cast<float>(rxPending_.at(offset + i)) * (2.0f / RADE_INT16_SCALE);
                rxInput_[static_cast<std::size_t>(i)].imag = 0.0f;
            }
            int hasEoo = 0;
            const int nOut = rade_rx(modem_, features_.data(), &hasEoo,
                                     eooBits_.empty() ? nullptr : eooBits_.data(), rxInput_.data());
            offset += nin;
            const bool inSync = rade_sync(modem_) != 0;
            emit rxStats(inSync, inSync ? rade_snrdB_3k_est(modem_) : 0.0,
                         inSync ? rade_freq_offset(modem_) : 0.0);
            if (nOut <= 0) continue;
            if (nOut > featureCount_ || nOut % RADE_SPEECH_NB_FEATURES != 0) {
                emit ready(false, QStringLiteral("RADE returned an invalid speech feature count"));
                requestStop();
                return;
            }
            for (int position = 0; position < nOut; position += RADE_SPEECH_NB_FEATURES) {
                float frame[RADE_SPEECH_FRAME_SAMPLES]{};
                rade_speech_dec_frame(speechDecoder_, features_.data() + position, frame);
                for (float sample : frame)
                    decoded.append(static_cast<short>(std::lround(std::clamp(
                        static_cast<double>(sample) * 32768.0, -32767.0, 32767.0))));
            }
        }
        if (offset > 0) rxPending_.remove(0, offset);
        if (!decoded.isEmpty()) emit speechReady(decoded);
    }

    void processTx(const QVector<short>& input)
    {
        txSpeechPending_ += input;
        while (txSpeechPending_.size() >= RADE_SPEECH_FRAME_SAMPLES) {
            float frameFeatures[RADE_SPEECH_NB_FEATURES]{};
            rade_speech_enc_frame(speechEncoder_, txSpeechPending_.constData(), frameFeatures);
            for (float value : frameFeatures) txFeatures_.push_back(value);
            txSpeechPending_.remove(0, RADE_SPEECH_FRAME_SAMPLES);
            if (txFeatures_.size() >= static_cast<std::size_t>(featureCount_))
                modulateFeatures(txFeatures_.data(), featureCount_);
        }
    }

    void modulateFeatures(const float* features, int count)
    {
        if (count != featureCount_) return;
        txOutput_.resize(static_cast<std::size_t>(txOutputCount_));
        const int written = rade_tx(modem_, txOutput_.data(), const_cast<float*>(features));
        if (written > 0) {
            QVector<short> modemAudio;
            modemAudio.reserve(written);
            for (int i = 0; i < written; ++i)
                modemAudio.append(static_cast<short>(std::lround(std::clamp(
                    static_cast<double>(txOutput_[static_cast<std::size_t>(i)].real) * RADE_INT16_SCALE,
                    -32768.0, 32767.0))));
            tx12kPending_ += txResampler_->process(modemAudio);
            emitTxPackets(false);
        }
        txFeatures_.erase(txFeatures_.begin(), txFeatures_.begin() + count);
    }

    void finishTransmit()
    {
        if (!txSpeechPending_.isEmpty()) {
            std::array<short, RADE_SPEECH_FRAME_SAMPLES> frame{};
            std::copy(txSpeechPending_.cbegin(), txSpeechPending_.cend(), frame.begin());
            float frameFeatures[RADE_SPEECH_NB_FEATURES]{};
            rade_speech_enc_frame(speechEncoder_, frame.data(), frameFeatures);
            for (float value : frameFeatures) txFeatures_.push_back(value);
            txSpeechPending_.clear();
        }
        if (!txFeatures_.empty()) {
            txFeatures_.resize(static_cast<std::size_t>(featureCount_), 0.0f);
            modulateFeatures(txFeatures_.data(), featureCount_);
        }
        txOutput_.resize(static_cast<std::size_t>(txEooCount_));
        const int eooWritten = rade_tx_eoo(modem_, txOutput_.data());
        if (eooWritten > 0) {
            QVector<short> modemAudio;
            modemAudio.reserve(eooWritten);
            for (int i = 0; i < eooWritten; ++i)
                modemAudio.append(static_cast<short>(std::lround(std::clamp(
                    static_cast<double>(txOutput_[static_cast<std::size_t>(i)].real) * RADE_INT16_SCALE,
                    -32768.0, 32767.0))));
            tx12kPending_ += txResampler_->process(modemAudio);
        }
        // Drain the resampler tail with silence, preserving the EOO waveform.
        tx12kPending_ += txResampler_->process(QVector<short>(96, 0));
        emitTxPackets(true);
        txSpeechPending_.clear();
        txFeatures_.clear();
        tx12kPending_.clear();
        txResampler_->reset();
        rade_speech_enc_reset(speechEncoder_);
        emit txFinished();
    }

    void emitTxPackets(bool final)
    {
        while (tx12kPending_.size() >= 480) {
            QVector<short> packet = tx12kPending_.mid(0, 480);
            tx12kPending_.remove(0, 480);
            emit txAudioReady(packet);
        }
        if (final && !tx12kPending_.isEmpty()) {
            QVector<short> packet(480, 0);
            std::copy(tx12kPending_.cbegin(), tx12kPending_.cend(), packet.begin());
            tx12kPending_.clear();
            emit txAudioReady(packet);
        }
    }

    void cleanup()
    {
        if (speechEncoder_) { rade_speech_enc_close(speechEncoder_); speechEncoder_ = nullptr; }
        if (speechDecoder_) { rade_speech_dec_close(speechDecoder_); speechDecoder_ = nullptr; }
        if (modem_) { rade_close(modem_); modem_ = nullptr; }
        rade_finalize();
    }

    struct rade* modem_{nullptr};
    rade_speech_dec* speechDecoder_{nullptr};
    rade_speech_enc* speechEncoder_{nullptr};
    std::unique_ptr<StreamingResampler> rxResampler_;
    std::unique_ptr<StreamingResampler> txResampler_;
    std::vector<RADE_COMP> rxInput_ = std::vector<RADE_COMP>(4096);
    std::vector<RADE_COMP> txOutput_;
    std::vector<float> features_ = std::vector<float>(4096);
    std::vector<float> txFeatures_;
    std::vector<float> eooBits_;
    QVector<short> rxPending_;
    QVector<short> txSpeechPending_;
    QVector<short> tx12kPending_;
    int rxMax_{0};
    int featureCount_{0};
    int txOutputCount_{0};
    int txEooCount_{0};
#endif

    bool v2_{false};
    QMutex mutex_;
    QWaitCondition condition_;
    QQueue<Job> jobs_;
    bool stopping_{false};
};

namespace decodium::freedv {

FreeDvRadeController::FreeDvRadeController(QObject* parent) : QObject(parent)
{
#if DECODIUM_HAS_FREEDV
    status_ = tr("FreeDV/RADE built in");
#endif
    micDeviceId_ = QSettings().value(QStringLiteral("SSB/microphone")).toString();
    guard_.setInterval(100);
    connect(&guard_, &QTimer::timeout, this, [this] {
        if (!txActive_) return;
        if (!hooks_.valid || !hooks_.valid()) {
            abortTransmit(tr("Radio unavailable or mode changed; RADE PTT released"));
        } else if (txClock_.elapsed() > 180000) {
            abortTransmit(tr("RADE TX safety limit reached; PTT released"));
        } else if (!txFinishing_ && lastMicAudio_.isValid() && lastMicAudio_.elapsed() > 1500) {
            abortTransmit(tr("Microphone stopped delivering audio; RADE PTT released"));
        }
    });
    txLead_.setSingleShot(true);
    connect(&txLead_, &QTimer::timeout, this, [this] {
        txLeadExpired_ = true;
        emit changed();
    });
}

FreeDvRadeController::~FreeDvRadeController()
{
    if (txActive_ || txRequested_) abortTransmit(QStringLiteral("Application shutting down"));
    stopWorker();
}

bool FreeDvRadeController::available() const
{
#if DECODIUM_HAS_FREEDV
    return true;
#else
    return false;
#endif
}

void FreeDvRadeController::setMode(const QString& mode)
{
    const QString normalized = mode.trimmed().toUpper();
    if ((normalized != QLatin1String("V1") && normalized != QLatin1String("V2"))
            || mode_ == normalized || transmitting() || rxEnabled_)
        return;
    mode_ = normalized;
    stopWorker();
    emit changed();
}

void FreeDvRadeController::setAudioMonitoring(bool enabled)
{
    if (audioMonitoring_ == enabled) return;
    audioMonitoring_ = enabled;
    if (!enabled) stopSpeaker();
    emit changed();
}

bool FreeDvRadeController::ensureWorker()
{
    if (!available()) return false;
    if (worker_ && worker_->isRunning()) return true;
    stopWorker();
    worker_ = new RadeWorker(mode_ == QLatin1String("V2"));
    connect(worker_, &RadeWorker::ready, this, [this](bool ok, const QString& error) {
        workerReady_ = ok;
        if (!ok) {
            rxEnabled_ = false;
            txRequested_ = false;
            setStatus(error);
            return;
        }
        setStatus(txRequested_ ? tr("RADE TX preparing microphone")
                               : rxEnabled_ ? tr("Receiving RADE %1").arg(mode_)
                                            : tr("RADE ready"));
        if (txRequested_) startTransmitNow();
    });
    connect(worker_, &RadeWorker::speechReady, this, &FreeDvRadeController::playDecodedSpeech,
            Qt::QueuedConnection);
    connect(worker_, &RadeWorker::txAudioReady, this, [this](const QVector<short>& samples) {
        if (txActive_ && hooks_.valid && hooks_.valid() && hooks_.send)
            hooks_.send(samples);
    }, Qt::QueuedConnection);
    connect(worker_, &RadeWorker::txFinished, this, &FreeDvRadeController::finishTransmitAfterEoo,
            Qt::QueuedConnection);
    connect(worker_, &RadeWorker::rxStats, this, [this](bool sync, double snr, double offset) {
        synced_ = sync;
        snr_ = snr;
        frequencyOffset_ = offset;
        emit changed();
    }, Qt::QueuedConnection);
    workerReady_ = false;
    worker_->start();
    return true;
}

void FreeDvRadeController::stopWorker()
{
    if (!worker_) return;
    worker_->requestStop();
    worker_->wait();
    delete worker_;
    worker_ = nullptr;
    workerReady_ = false;
    synced_ = false;
}

bool FreeDvRadeController::startReceive()
{
    if (!available()) { setStatus(tr("FreeDV/RADE support is not built")); return false; }
    if (txActive_ || txRequested_) return false;
    if (rxEnabled_) return true;
    rxEnabled_ = true;
    synced_ = false;
    decodedSpeechFrames_ = 0;
    if (!ensureWorker()) { rxEnabled_ = false; return false; }
    setStatus(workerReady_ ? tr("Receiving RADE %1").arg(mode_) : tr("Starting RADE receiver…"));
    emit changed();
    return true;
}

void FreeDvRadeController::stopReceive()
{
    if (!rxEnabled_) return;
    rxEnabled_ = false;
    stopSpeaker();
    if (!txRequested_ && !txActive_) stopWorker();
    synced_ = false;
    setStatus(tr("RADE receiver stopped"));
    emit changed();
}

void FreeDvRadeController::feedReceivedAudio(const QVector<short>& samples)
{
    if (!rxEnabled_ || txActive_ || !worker_ || !workerReady_ || samples.isEmpty()) return;
    worker_->enqueueRx(samples);
}

bool FreeDvRadeController::startTransmit()
{
    if (!available()) { setStatus(tr("FreeDV/RADE support is not built")); return false; }
    if (txActive_ || txRequested_) return false;
    resumeRxAfterTx_ = rxEnabled_;
    rxEnabled_ = false;
    stopSpeaker();
    txRequested_ = true;
    if (!ensureWorker()) {
        txRequested_ = false;
        setStatus(tr("Cannot start the RADE modem"));
        return false;
    }
    if (workerReady_) {
        startTransmitNow();
    } else {
        setStatus(tr("Preparing RADE transmitter…"));
    }
    emit changed();
    return txRequested_ || txActive_;
}

bool FreeDvRadeController::openMicrophone()
{
    micDeviceId_ = QSettings().value(QStringLiteral("SSB/microphone")).toString();
    QAudioDevice device;
    const auto inputs = QMediaDevices::audioInputs();
    if (!micDeviceId_.isEmpty()) {
        for (const QAudioDevice& candidate : inputs)
            if (candidate.id().toBase64() == micDeviceId_.toLatin1()) { device = candidate; break; }
    } else {
        device = QMediaDevices::defaultAudioInput();
    }
    if (device.isNull()) { setStatus(tr("Select a microphone in the SSB window")); return false; }
    micFormat_.setSampleRate(48000);
    bool supported = false;
    for (QAudioFormat::SampleFormat sampleFormat : {QAudioFormat::Int16, QAudioFormat::Float}) {
        for (int channels : {1, 2}) {
            micFormat_.setSampleFormat(sampleFormat);
            micFormat_.setChannelCount(channels);
            if (device.isFormatSupported(micFormat_)) { supported = true; break; }
        }
        if (supported) break;
    }
    if (!supported) { setStatus(tr("Microphone must support 48 kHz PCM")); return false; }
    source_ = new QAudioSource(device, micFormat_, this);
    source_->setBufferSize(micFormat_.bytesForDuration(40000));
    input_ = source_->start();
    if (!input_ || source_->error() != QAudio::NoError) {
        closeMicrophone();
        setStatus(tr("Cannot open the selected microphone"));
        return false;
    }
    connect(input_, &QIODevice::readyRead, this, &FreeDvRadeController::captureMicrophone);
    connect(source_, &QAudioSource::stateChanged, this, [this](QAudio::State state) {
        if (txActive_ && state == QAudio::StoppedState && !txFinishing_)
            abortTransmit(tr("Microphone capture stopped; RADE PTT released"));
    });
    return true;
}

void FreeDvRadeController::startTransmitNow()
{
    if (!txRequested_ || !workerReady_) return;
    if (!openMicrophone()) {
        txRequested_ = false;
        if (resumeRxAfterTx_) {
            resumeRxAfterTx_ = false;
            rxEnabled_ = true;
        }
        emit changed();
        return;
    }
    if (!hooks_.begin || !hooks_.begin()) {
        closeMicrophone();
        txRequested_ = false;
        if (resumeRxAfterTx_) {
            resumeRxAfterTx_ = false;
            rxEnabled_ = true;
        }
        setStatus(tr("PTT refused: check CAT and the radio's USB/LSB data mode"));
        emit changed();
        return;
    }
    txRequested_ = false;
    txActive_ = true;
    txFinishing_ = false;
    txLeadExpired_ = false;
    microphonePhase_ = 0;
    const QSettings settings;
    txDsp_.gainDb = std::clamp(settings.value(QStringLiteral("SSB/gainDb"), 0.0).toDouble(), -20.0, 30.0);
    txDsp_.automatic = settings.value(QStringLiteral("SSB/automatic"), true).toBool();
    txDsp_.lowHz = std::clamp(settings.value(QStringLiteral("SSB/lowCut"), 200).toDouble(), 80.0, 500.0);
    txDsp_.highHz = std::clamp(settings.value(QStringLiteral("SSB/highCut"), 2800).toDouble(), 1800.0, 3500.0);
    txClock_.start();
    lastMicAudio_.start();
    guard_.start();
    txDsp_.reset();
    const int lead = hooks_.leadMs ? std::clamp(hooks_.leadMs(), 0, 1500) : 150;
    txLead_.start(lead);
    setStatus(tr("RADE %1 transmitting; hold to talk").arg(mode_));
    emit changed();
}

void FreeDvRadeController::captureMicrophone()
{
    if (!txActive_ || !input_) return;
    const QByteArray captured = input_->readAll();
    if (captured.isEmpty()) return;
    lastMicAudio_.restart();
    micPending_ += captured;
    const int frameBytes = micFormat_.bytesPerFrame();
    const int sampleBytes = micFormat_.bytesPerSample();
    const int samples = micPending_.size() / frameBytes;
    if (micPending_.size() > micFormat_.bytesForDuration(250000)) {
        const int keep = micFormat_.bytesForDuration(40000);
        const int discard = static_cast<int>(std::max<qsizetype>(
            0, (micPending_.size() / frameBytes) * frameBytes - keep));
        micPending_.remove(0, discard);
    }
    QVector<short> speech16;
    speech16.reserve(samples / 3 + 1);
    for (int i = 0; i < samples; ++i) {
        double sample = 0.0;
        for (int channel = 0; channel < micFormat_.channelCount(); ++channel) {
            const char* p = micPending_.constData() + i * frameBytes + channel * sampleBytes;
            if (micFormat_.sampleFormat() == QAudioFormat::Float) {
                float value = 0.0f;
                std::memcpy(&value, p, sizeof(value));
                if (std::isfinite(value)) sample += value;
            } else {
                qint16 value = 0;
                std::memcpy(&value, p, sizeof(value));
                sample += static_cast<double>(value) / 32768.0;
            }
        }
        const float processed = txDsp_.process(static_cast<float>(sample / micFormat_.channelCount()));
        if (++microphonePhase_ == 3) {
            microphonePhase_ = 0;
            speech16.append(static_cast<short>(std::lround(std::clamp(
                static_cast<double>(processed) * 32767.0, -32768.0, 32767.0))));
        }
    }
    micPending_.remove(0, samples * frameBytes);
    if (txLeadExpired_ && worker_ && !speech16.isEmpty()
            && !worker_->enqueueTxSpeech(speech16))
        abortTransmit(tr("RADE modem fell behind live microphone audio; PTT released"));
}

void FreeDvRadeController::closeMicrophone()
{
    txLead_.stop();
    if (source_) {
        source_->disconnect(this);
        source_->stop();
        source_->deleteLater();
        source_ = nullptr;
    }
    input_ = nullptr;
    micPending_.clear();
}

void FreeDvRadeController::stopTransmit()
{
    if (txActive_ && !txFinishing_ && hooks_.valid && !hooks_.valid()) {
        abortTransmit(tr("Radio no longer accepts RADE TX; PTT released"));
        return;
    }
    if (txRequested_ && !txActive_) {
        txRequested_ = false;
        if (resumeRxAfterTx_) {
            resumeRxAfterTx_ = false;
            rxEnabled_ = true;
        }
        setStatus(rxEnabled_ ? tr("Receiving RADE %1").arg(mode_) : tr("RADE transmitter cancelled"));
        emit changed();
        return;
    }
    if (!txActive_ || txFinishing_) return;
    closeMicrophone();
    txFinishing_ = true;
    guard_.stop();
    setStatus(tr("Sending RADE end-of-over frame…"));
    if (worker_) worker_->finishTx();
    emit changed();
}

void FreeDvRadeController::finishTransmitAfterEoo()
{
    if (!txActive_ || !txFinishing_) return;
    txActive_ = false;
    txFinishing_ = false;
    guard_.stop();
    if (hooks_.end) hooks_.end();
    if (resumeRxAfterTx_) {
        resumeRxAfterTx_ = false;
        rxEnabled_ = true;
        // TX and RX share a RADE modem context. Recreate it after the end-of-
        // over frame so the receive synchroniser starts from a clean state.
        stopWorker();
        if (ensureWorker()) setStatus(tr("Restarting RADE receiver…"));
    } else {
        setStatus(tr("RADE transmission finished"));
        stopWorker();
    }
    emit changed();
}

void FreeDvRadeController::abortTransmit(const QString& reason)
{
    const bool hadTx = txActive_;
    const bool resume = resumeRxAfterTx_;
    txRequested_ = false;
    txActive_ = false;
    txFinishing_ = false;
    resumeRxAfterTx_ = false;
    guard_.stop();
    closeMicrophone();
    if (hadTx && hooks_.end) hooks_.end();
    stopWorker();
    if (resume && available()) {
        rxEnabled_ = true;
        if (ensureWorker()) setStatus(tr("Restarting RADE receiver…"));
    } else {
        rxEnabled_ = false;
        setStatus(reason);
    }
    emit changed();
}

void FreeDvRadeController::playDecodedSpeech(const QVector<short>& samples)
{
    if (samples.isEmpty() || !rxEnabled_) return;
    decodedSpeechFrames_ += static_cast<quint64>(samples.size() / 160);
    emit changed();
    if (!audioMonitoring_) return;
    if (!sink_) {
        const QAudioDevice device = QMediaDevices::defaultAudioOutput();
        if (device.isNull()) { setStatus(tr("Decoded RADE audio available; no speaker output")); return; }
        speakerFormat_.setSampleFormat(QAudioFormat::Int16);
        speakerFormat_.setChannelCount(1);
        speakerFormat_.setSampleRate(16000);
        if (!device.isFormatSupported(speakerFormat_)) speakerFormat_.setSampleRate(48000);
        if (!device.isFormatSupported(speakerFormat_)) {
            setStatus(tr("Speaker does not support 16 or 48 kHz PCM"));
            return;
        }
        sink_ = new QAudioSink(device, speakerFormat_, this);
        sink_->setBufferSize(speakerFormat_.bytesForDuration(250000));
        sinkInput_ = sink_->start();
        if (!sinkInput_) { sink_->deleteLater(); sink_ = nullptr; return; }
    }
    QByteArray bytes;
    if (speakerFormat_.sampleRate() == 16000) {
        bytes.resize(samples.size() * static_cast<int>(sizeof(short)));
        std::memcpy(bytes.data(), samples.constData(), static_cast<std::size_t>(bytes.size()));
    } else {
        bytes.resize(samples.size() * 3 * static_cast<int>(sizeof(short)));
        short* dst = reinterpret_cast<short*>(bytes.data());
        for (qsizetype i = 0; i < samples.size(); ++i) {
            const short current = samples.at(i);
            const short next = i + 1 < samples.size() ? samples.at(i + 1) : current;
            *dst++ = current;
            *dst++ = static_cast<short>((2 * int(current) + int(next)) / 3);
            *dst++ = static_cast<short>((int(current) + 2 * int(next)) / 3);
        }
    }
    sinkInput_->write(bytes);
}

void FreeDvRadeController::stopSpeaker()
{
    if (!sink_) return;
    sink_->disconnect(this);
    sink_->stop();
    sink_->deleteLater();
    sink_ = nullptr;
    sinkInput_ = nullptr;
}

void FreeDvRadeController::setStatus(const QString& text)
{
    status_ = text;
    emit changed();
}

} // namespace decodium::freedv

#include "FreeDvRadeController.moc"
