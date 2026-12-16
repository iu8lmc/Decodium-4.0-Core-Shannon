#include <QtTest>
#include <utility>

#include "src/bridge/DecodiumAudioSink.h"
#include "src/bridge/StreamingAudioHistory.h"

class TestAudioSinkTxGate final : public QObject
{
    Q_OBJECT

private slots:
    void discardsTxSamplesWithoutClosingInput();
    void silentInputStillReportsPcm();
    void sourceTimeFollowsPcmWithoutDuplicateDelivery();
    void streamingHistoryKeepsProducerSamples();
    void streamingHistoryKeepsFilteredSamples();
    void streamingHistoryKeepsOneHourOfSamples();
    void streamingHistoryTransitionsPreserveSignals();
    void directStreamingHistoryPreservesRecentSamples();
};

void TestAudioSinkTxGate::discardsTxSamplesWithoutClosingInput()
{
    QVector<short> decoderBuffer;
    QMutex bufferMutex;
    DecodiumAudioSink sink(decoderBuffer, 1, nullptr, &bufferMutex);
    QVERIFY(sink.initialize(QIODevice::WriteOnly, AudioDevice::Mono, 1));

    int callbackCount = 0;
    int healthSignalCount = 0;
    sink.setSampleCallback([&callbackCount](short) { ++callbackCount; });
    connect(&sink, &DecodiumAudioSink::audioHealthChanged,
            this, [&healthSignalCount](double, double, int, int, int) {
                ++healthSignalCount;
            });

    QVector<qint16> const beforeTx {100, -200, 300, -400};
    QCOMPARE(sink.write(reinterpret_cast<char const *>(beforeTx.constData()),
                        static_cast<qint64>(beforeTx.size() * sizeof(qint16))),
             static_cast<qint64>(beforeTx.size() * sizeof(qint16)));
    QCOMPARE(decoderBuffer, QVector<short>({100, -200, 300, -400}));
    QCOMPARE(callbackCount, beforeTx.size());
    QCOMPARE(healthSignalCount, 1);

    sink.setDiscardSamples(true);
    QVERIFY(sink.discardingSamples());
    QVector<qint16> const duringTx {1000, 2000, 3000, 4000};
    QCOMPARE(sink.write(reinterpret_cast<char const *>(duringTx.constData()),
                        static_cast<qint64>(duringTx.size() * sizeof(qint16))),
             static_cast<qint64>(duringTx.size() * sizeof(qint16)));
    QCOMPARE(decoderBuffer, QVector<short>({100, -200, 300, -400}));
    QCOMPARE(callbackCount, beforeTx.size());
    QCOMPARE(healthSignalCount, 1);
    QVERIFY(sink.isOpen());

    sink.setDiscardSamples(false);
    QVERIFY(!sink.discardingSamples());
    QVector<qint16> const afterTx {500, -600};
    QCOMPARE(sink.write(reinterpret_cast<char const *>(afterTx.constData()),
                        static_cast<qint64>(afterTx.size() * sizeof(qint16))),
             static_cast<qint64>(afterTx.size() * sizeof(qint16)));
    QCOMPARE(decoderBuffer,
             QVector<short>({100, -200, 300, -400, 500, -600}));
    QCOMPARE(callbackCount, beforeTx.size() + afterTx.size());
    QCOMPARE(healthSignalCount, 2);
}

void TestAudioSinkTxGate::sourceTimeFollowsPcmWithoutDuplicateDelivery()
{
    QVector<short> buffer;
    QMutex mutex;
    DecodiumAudioSink sink(buffer, 1, nullptr, &mutex);
    QVERIFY(sink.initialize(QIODevice::WriteOnly, AudioDevice::Mono, 1));
    QSignalSpy timed(&sink, &DecodiumAudioSink::audioSamplesProducedWithSourceTime);
    QSignalSpy legacy(&sink, &DecodiumAudioSink::audioSamplesProduced);
    const QVector<qint16> samples {12, -34, 56, -78};
    const auto* data = reinterpret_cast<const char*>(samples.constData());
    const qint64 bytes = samples.size() * sizeof(qint16);
    QCOMPARE(sink.writeWithSourceTime(data, bytes, 123'000'000), bytes);
    QCOMPARE(sink.write(data, bytes), bytes);
    QCOMPARE(timed.size(), 2);
    QCOMPARE(legacy.size(), 2);
    QCOMPARE(timed[0][0].value<QVector<short>>(), samples);
    QCOMPARE(timed[0][1].toLongLong(), qint64 {123'000'000});
    QCOMPARE(timed[1][1].toLongLong(), qint64 {-1});
    sink.setDiscardSamples(true);
    QCOMPARE(sink.writeWithSourceTime(data, bytes, 124'000'000), bytes);
    QCOMPARE(timed.size(), 2);
}

void TestAudioSinkTxGate::silentInputStillReportsPcm()
{
    // The RTTY-exit recovery uses health callbacks to distinguish a missing
    // capture stream from a running stream carrying silence. Zero amplitude
    // must not be mistaken for absence of PCM and trigger endless restarts.
    QVector<short> buffer;
    QMutex mutex;
    DecodiumAudioSink sink(buffer, 1, nullptr, &mutex);
    QVERIFY(sink.initialize(QIODevice::WriteOnly, AudioDevice::Mono, 1));
    QSignalSpy health(&sink, &DecodiumAudioSink::audioHealthChanged);
    QVector<qint16> silence(1200, 0);
    sink.setDiscardSamples(true);
    sink.setDiscardSamples(false);
    sink.resetDecimationPhase();
    const qint64 bytes = silence.size() * sizeof(qint16);
    QCOMPARE(sink.write(reinterpret_cast<const char *>(silence.constData()), bytes), bytes);
    QVERIFY(!health.isEmpty());
    QCOMPARE(health.last().at(0).toDouble(), 0.0);
    QCOMPARE(health.last().at(1).toDouble(), 0.0);
    QCOMPARE(buffer.size(), silence.size());
}

void TestAudioSinkTxGate::streamingHistoryKeepsFilteredSamples()
{
    QVector<short> originalBuffer, limitedBuffer;
    QMutex originalMutex, limitedMutex;
    DecodiumAudioSink original(originalBuffer, 4, nullptr, &originalMutex);
    DecodiumAudioSink limited(limitedBuffer, 4, nullptr, &limitedMutex);
    QVERIFY(original.initialize(QIODevice::WriteOnly, AudioDevice::Mono, 1));
    QVERIFY(limited.initialize(QIODevice::WriteOnly, AudioDevice::Mono, 1));
    limited.setStreamingHistoryLimit(1000);
    QVector<short> deliveredA, deliveredB;
    connect(&original, &DecodiumAudioSink::audioSamplesProduced, this,
            [&deliveredA](QVector<short> block) { deliveredA += block; });
    connect(&limited, &DecodiumAudioSink::audioSamplesProduced, this,
            [&deliveredB](QVector<short> block) { deliveredB += block; });
    for (int block = 0; block < 160; ++block) {
        QVector<short> samples;
        for (int i = 0; i < 137; ++i)
            samples.append(static_cast<short>((block * 137 + i) % 31000));
        auto const bytes = static_cast<qint64>(samples.size() * sizeof(short));
        QCOMPARE(original.write(reinterpret_cast<char const*>(samples.constData()), bytes), bytes);
        QCOMPARE(limited.write(reinterpret_cast<char const*>(samples.constData()), bytes), bytes);
        QVERIFY(limitedBuffer.size() <= 2000);
    }
    QVERIFY(deliveredA.size() > 2000);
    QCOMPARE(deliveredA, deliveredB);
    QCOMPARE(originalBuffer, deliveredA);
    QCOMPARE(limitedBuffer, deliveredA.last(limitedBuffer.size()));
    QCOMPARE(limited.trimmedStreamingSamples(), qint64(deliveredA.size() - limitedBuffer.size()));
}

void TestAudioSinkTxGate::streamingHistoryKeepsProducerSamples()
{
    QVector<short> baselineBuffer, boundedBuffer;
    QMutex baselineMutex, boundedMutex;
    DecodiumAudioSink baseline(baselineBuffer, 1, nullptr, &baselineMutex);
    DecodiumAudioSink bounded(boundedBuffer, 1, nullptr, &boundedMutex);
    QVERIFY(baseline.initialize(QIODevice::WriteOnly, AudioDevice::Mono, 1));
    QVERIFY(bounded.initialize(QIODevice::WriteOnly, AudioDevice::Mono, 1));
    bounded.setStreamingHistoryLimit(1000);
    QVector<short> original, receivedA, receivedB;
    connect(&baseline, &DecodiumAudioSink::audioSamplesProduced, this,
            [&receivedA](QVector<short> block) { receivedA += block; });
    connect(&bounded, &DecodiumAudioSink::audioSamplesProduced, this,
            [&receivedB](QVector<short> block) { receivedB += block; });
    for (int block = 0; block < 100; ++block) {
        QVector<short> samples;
        for (int i = 0; i < 137; ++i)
            samples.append(static_cast<short>((block * 137 + i) % 32000));
        original += samples;
        auto const bytes = static_cast<qint64>(samples.size() * sizeof(short));
        QCOMPARE(baseline.write(reinterpret_cast<char const*>(samples.constData()), bytes), bytes);
        QCOMPARE(bounded.write(reinterpret_cast<char const*>(samples.constData()), bytes), bytes);
        QVERIFY(boundedBuffer.size() <= 2000);
    }
    QCOMPARE(receivedA, original);
    QCOMPARE(receivedB, original);
    QCOMPARE(baselineBuffer, original);
    QCOMPARE(boundedBuffer, original.last(boundedBuffer.size()));
    QCOMPARE(bounded.trimmedStreamingSamples(), qint64(original.size() - boundedBuffer.size()));
    bounded.setStreamingHistoryLimit(0);
    int const retained = boundedBuffer.size();
    bounded.injectExternalSamples(original);
    QCOMPARE(boundedBuffer.size(), int(original.size() + retained));
    // A profile can switch from a streaming mode back to a time-slotted
    // decoder while the same sink remains alive. Its complete slot must fit.
    QVector<short> const slot(180000, 4321);
    bounded.injectExternalSamples(slot);
    QCOMPARE(boundedBuffer.size(), int(original.size() + retained + slot.size()));
    QCOMPARE(boundedBuffer.last(slot.size()), slot);
}

void TestAudioSinkTxGate::streamingHistoryKeepsOneHourOfSamples()
{
    QVector<short> baselineBuffer, boundedBuffer;
    QMutex baselineMutex, boundedMutex;
    DecodiumAudioSink baseline(baselineBuffer, 1, nullptr, &baselineMutex);
    DecodiumAudioSink bounded(boundedBuffer, 1, nullptr, &boundedMutex);
    QVERIFY(baseline.initialize(QIODevice::WriteOnly, AudioDevice::Mono, 1));
    QVERIFY(bounded.initialize(QIODevice::WriteOnly, AudioDevice::Mono, 1));
    bounded.setStreamingHistoryLimit(48000);
    QVector<short> baselineBlock, boundedBlock;
    connect(&baseline, &DecodiumAudioSink::audioSamplesProduced, this,
            [&baselineBlock](QVector<short> block) { baselineBlock = std::move(block); });
    connect(&bounded, &DecodiumAudioSink::audioSamplesProduced, this,
            [&boundedBlock](QVector<short> block) { boundedBlock = std::move(block); });

    // 3,600 seconds at the 12 kHz producer rate, fed faster than real time.
    constexpr int blockSize = 1200;
    constexpr int blocks = 36000;
    QVector<short> input(blockSize);
    for (int block = 0; block < blocks; ++block) {
        for (int i = 0; i < blockSize; ++i)
            input[i] = static_cast<short>((block * 149 + i * 31) % 60001 - 30000);
        qint64 const bytes = input.size() * sizeof(short);
        auto const *data = reinterpret_cast<char const *>(input.constData());
        QCOMPARE(baseline.write(data, bytes), bytes);
        QCOMPARE(bounded.write(data, bytes), bytes);
        QCOMPARE(baselineBlock, input);
        QCOMPARE(boundedBlock, baselineBlock);
        QVERIFY(boundedBuffer.size() <= 96000);
    }
    QCOMPARE(baselineBuffer.size(), qsizetype(blockSize) * blocks);
    QCOMPARE(boundedBuffer, baselineBuffer.last(boundedBuffer.size()));
    QCOMPARE(bounded.trimmedStreamingSamples(), qint64(baselineBuffer.size() - boundedBuffer.size()));
}

void TestAudioSinkTxGate::streamingHistoryTransitionsPreserveSignals()
{
    // Compare every producer signal and meter across irregular capture blocks,
    // time-slotted/continuous transitions and TX discard on the same sinks.
    for (int factor : {1, 4}) {
        QVector<short> aBuffer, bBuffer;
        QMutex aMutex, bMutex;
        DecodiumAudioSink a(aBuffer, factor, nullptr, &aMutex);
        DecodiumAudioSink b(bBuffer, factor, nullptr, &bMutex);
        QVERIFY(a.initialize(QIODevice::WriteOnly, AudioDevice::Mono, 1));
        QVERIFY(b.initialize(QIODevice::WriteOnly, AudioDevice::Mono, 1));
        QSignalSpy aPcm(&a, &DecodiumAudioSink::audioSamplesProducedWithSourceTime);
        QSignalSpy bPcm(&b, &DecodiumAudioSink::audioSamplesProducedWithSourceTime);
        QSignalSpy aHealth(&a, &DecodiumAudioSink::audioHealthChanged);
        QSignalSpy bHealth(&b, &DecodiumAudioSink::audioHealthChanged);
        quint64 aHash = 0, bHash = 0;
        a.setSampleCallback([&](short x) { aHash = aHash * 1099511628211ULL + quint16(x); });
        b.setSampleCallback([&](short x) { bHash = bHash * 1099511628211ULL + quint16(x); });
        quint32 random = 0x1234abcdu;
        for (int step = 0; step < 3000; ++step) {
            if (step % 500 == 0)
                b.setStreamingHistoryLimit((step / 500) % 2 == 0 ? 1000 : 0);
            bool const discard = step % 401 >= 390;
            a.setDiscardSamples(discard);
            b.setDiscardSamples(discard);
            random = random * 1664525u + 1013904223u;
            QVector<short> input(1 + int(random % 2048));
            for (int i = 0; i < input.size(); ++i)
                input[i] = short((quint32(step * 2048 + i) * 40503u + 19u) & 0xffffu);
            auto const* data = reinterpret_cast<char const*>(input.constData());
            qint64 const bytes = input.size() * sizeof(short);
            qint64 const sourceTime = qint64(step) * 1000000;
            QCOMPARE(a.writeWithSourceTime(data, bytes, sourceTime), bytes);
            QCOMPARE(b.writeWithSourceTime(data, bytes, sourceTime), bytes);
            QCOMPARE(aPcm, bPcm);
            QCOMPARE(aHealth, bHealth);
            QCOMPARE(aHash, bHash);
            QVERIFY(bBuffer.size() <= aBuffer.size());
            QCOMPARE(bBuffer, aBuffer.last(bBuffer.size()));
            QCOMPARE(b.trimmedStreamingSamples(), qint64(aBuffer.size() - bBuffer.size()));
            aPcm.clear(); bPcm.clear(); aHealth.clear(); bHealth.clear();
        }
    }
}

void TestAudioSinkTxGate::directStreamingHistoryPreservesRecentSamples()
{
    QVector<short> original, limited;
    int position = 0;
    for (int block = 0; block < 200; ++block) {
        QVector<short> samples(1200);
        for (int i = 0; i < samples.size(); ++i)
            samples[i] = static_cast<short>((block * 149 + i * 31) % 60001 - 30000);
        original += samples;
        limited += samples;
        int const previousPosition = position;
        int const previousSize = static_cast<int>(limited.size());
        trimDirectStreamingHistory(limited, position, true);
        int const removed = previousSize - static_cast<int>(limited.size());
        QCOMPARE(position, qMax(0, previousPosition - removed));
        QCOMPARE(limited, original.last(limited.size()));
        QVERIFY(limited.size() <= 96000);
        position = static_cast<int>(limited.size()); // waterfall consumed this block
    }
    QVector<short> const slot(180000, 4321);
    limited = slot;
    position = 100;
    trimDirectStreamingHistory(limited, position, false);
    QCOMPARE(limited, slot);
    QCOMPARE(position, 100);
}

QTEST_GUILESS_MAIN(TestAudioSinkTxGate)

#include "test_audio_sink_tx_gate.moc"
