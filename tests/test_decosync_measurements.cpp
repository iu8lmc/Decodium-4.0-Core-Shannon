#include "Network/DecoSyncTime.hpp"
#include "Network/DecoSyncKalman.hpp"
#include "Network/NtpClient.hpp"

#include <QSignalSpy>
#include <QtTest>

class DecoSyncTimeMeasurementTest final : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void stableNtpLockIsForwardedWhenOffsetChangeIsSuppressed()
    {
        NtpClient client;
        client.m_hasOffsetLock = true;
        client.m_synced = true;
        client.m_offsetMs = -0.3;
        for (int i = 0; i < 8; ++i) {
            NtpClient::OffsetSample sample;
            sample.offsetMs = -0.3;
            sample.rttMs = 8.0 + i;
            client.m_collectedOffsets.append(sample);
        }

        QSignalSpy changedOffset(&client, &NtpClient::offsetUpdated);
        QSignalSpy heldSample(&client, &NtpClient::lockedOffsetSampleAvailable);
        QVERIFY(changedOffset.isValid());
        QVERIFY(heldSample.isValid());

        // A/B: the old change-only path leaves a stale estimate untouched;
        // the new held-reference signal lets the filter recover immediately.
        DecoSyncKalman changeOnly;
        DecoSyncKalman withHeldReference;
        changeOnly.reset(1913.0);
        withHeldReference.reset(1913.0);
        connect(&client, &NtpClient::offsetUpdated,
                &client, [&changeOnly](double offsetMs) {
                    changeOnly.update(offsetMs, 25.0);
                });
        connect(&client, &NtpClient::lockedOffsetSampleAvailable,
                &client, [&withHeldReference](double offsetMs) {
                    withHeldReference.update(offsetMs, 25.0);
                });

        client.onQueryTimeout();

        QCOMPARE(changedOffset.count(), 0);
        QCOMPARE(heldSample.count(), 1);
        QVERIFY(qAbs(heldSample.takeFirst().at(0).toDouble() + 0.3) < 0.01);
        QCOMPARE(changeOnly.offsetMs(), 1913.0);
        QVERIFY(qAbs(withHeldReference.offsetMs() + 0.3) < 0.01);
    }

    void httpDateVarianceIncludesResolutionAtAnyRtt()
    {
        // A 20 ms HTTP RTT used to receive only 100 ms^2 of variance,
        // although the Date header remains quantized to one second.
        double const oldFastHttp = (20.0 / 2.0) * (20.0 / 2.0);
        double const fastHttp = DecoSyncTime::measurementVarianceMs2(20.0, "https");
        double const slowerHttp = DecoSyncTime::measurementVarianceMs2(100.0, "https");
        double const ntp = DecoSyncTime::measurementVarianceMs2(10.0, "ntp");

        QVERIFY(fastHttp >= 250000.0);
        QVERIFY(slowerHttp >= 250000.0);
        QVERIFY(ntp < 250000.0);
        QCOMPARE(fastHttp, 250100.0);
        QCOMPARE(slowerHttp, 252500.0);
        QCOMPARE(ntp, 25.0);
        QCOMPARE(oldFastHttp, 100.0);
        QVERIFY(fastHttp > oldFastHttp * 2500.0);
    }
};

QTEST_GUILESS_MAIN(DecoSyncTimeMeasurementTest)
#include "test_decosync_measurements.moc"
