#pragma once

#include <QObject>
#include <QAudioFormat>
#include <QElapsedTimer>
#include <QMediaDevices>
#include <QPointer>
#include <QTimer>
#include <QVector>
#include <functional>
#include <utility>

#include "../ssb/SsbDsp.h"

class QAudioSink;
class QAudioSource;
class QIODevice;
class RadeWorker;

namespace decodium::freedv {

class FreeDvRadeController final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(bool receiving READ receiving NOTIFY changed)
    Q_PROPERTY(bool transmitting READ transmitting NOTIFY changed)
    Q_PROPERTY(bool synced READ synced NOTIFY changed)
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(double snr READ snr NOTIFY changed)
    Q_PROPERTY(double frequencyOffset READ frequencyOffset NOTIFY changed)
    Q_PROPERTY(bool audioMonitoring READ audioMonitoring WRITE setAudioMonitoring NOTIFY changed)
    Q_PROPERTY(quint64 decodedSpeechFrames READ decodedSpeechFrames NOTIFY changed)

public:
    struct Hooks {
        std::function<bool()> begin;
        std::function<void()> end;
        std::function<bool()> valid;
        std::function<void(const QVector<short>&)> send;
        std::function<int()> leadMs;
    };

    explicit FreeDvRadeController(QObject* parent = nullptr);
    ~FreeDvRadeController() override;
    void setHooks(Hooks hooks) { hooks_ = std::move(hooks); }

    bool available() const;
    bool receiving() const { return rxEnabled_; }
    bool transmitting() const { return txRequested_ || txActive_; }
    bool synced() const { return synced_; }
    QString mode() const { return mode_; }
    QString status() const { return status_; }
    double snr() const { return snr_; }
    double frequencyOffset() const { return frequencyOffset_; }
    bool audioMonitoring() const { return audioMonitoring_; }
    quint64 decodedSpeechFrames() const { return decodedSpeechFrames_; }
    void setMode(const QString& mode);
    void setAudioMonitoring(bool enabled);

    Q_INVOKABLE bool startReceive();
    Q_INVOKABLE void stopReceive();
    Q_INVOKABLE bool startTransmit();
    Q_INVOKABLE void stopTransmit();
    Q_INVOKABLE void feedReceivedAudio(const QVector<short>& samples);

signals:
    void changed();

private:
    bool ensureWorker();
    void stopWorker();
    void startTransmitNow();
    bool openMicrophone();
    void closeMicrophone();
    void stopSpeaker();
    void captureMicrophone();
    void playDecodedSpeech(const QVector<short>& samples);
    void finishTransmitAfterEoo();
    void abortTransmit(const QString& reason);
    void setStatus(const QString& text);

    Hooks hooks_;
    QPointer<RadeWorker> worker_;
    QPointer<QAudioSource> source_;
    QPointer<QIODevice> input_;
    QPointer<QAudioSink> sink_;
    QPointer<QIODevice> sinkInput_;
    QAudioFormat micFormat_;
    QAudioFormat speakerFormat_;
    QByteArray micPending_;
    QString micDeviceId_;
    QString mode_{QStringLiteral("V2")};
    QString status_{QStringLiteral("FreeDV/RADE support is not built")};
    QTimer guard_;
    QTimer txLead_;
    QElapsedTimer txClock_;
    QElapsedTimer lastMicAudio_;
    decodium::ssb::SpeechDsp txDsp_;
    bool workerReady_{false};
    bool rxEnabled_{false};
    bool resumeRxAfterTx_{false};
    bool txRequested_{false};
    bool txActive_{false};
    bool txFinishing_{false};
    bool txLeadExpired_{false};
    bool synced_{false};
    bool audioMonitoring_{true};
    double snr_{0.0};
    double frequencyOffset_{0.0};
    quint64 decodedSpeechFrames_{0};
    int microphonePhase_{0};
};

} // namespace decodium::freedv
