#include <QtTest>

#include "src/bridge/PttTransitionPolicy.h"
#include "src/bridge/LegacyAudioWindow.h"

bool decodiumBridgeTruthyEnvironmentFlag(const char*) { return false; }

class TestPttTransitionPolicy final : public QObject
{
    Q_OBJECT

private slots:
    void classifiesFeedbackAndNonQueryableMethods()
    {
        using decodium::tx::PttConfirmationMode;
        QVERIFY(decodium::tx::pttConfirmationMode(QStringLiteral("CAT"), true)
                == PttConfirmationMode::RigFeedback);
        QVERIFY(decodium::tx::pttConfirmationMode(QStringLiteral("DTR"), true)
                == PttConfirmationMode::CommandDispatch);
        QVERIFY(decodium::tx::pttConfirmationMode(QStringLiteral("RTS"), true)
                == PttConfirmationMode::CommandDispatch);
        QVERIFY(decodium::tx::pttConfirmationMode(QStringLiteral("VOX"), false)
                == PttConfirmationMode::AudioActivity);
        QVERIFY(decodium::tx::pttConfirmationMode(QStringLiteral("CAT"), false)
                == PttConfirmationMode::RigFeedback);
    }

    void bridgeManagedLegacyStateIsNotOnAirProof()
    {
        QVERIFY(decodium::tx::legacyReportedTxIsAuthoritative(false));
        QVERIFY(!decodium::tx::legacyReportedTxIsAuthoritative(true));
        QCOMPARE(decodium::tx::pttFeedbackTimeoutMs(), 1500);
    }

    void fullFrameStaysInTheOriginalPeriod()
    {
        using decodium::tx::LegacyFrameWindow;
        auto const ft8 = LegacyFrameWindow::forRequest(15071, 15000, 650, 12640);
        QVERIFY(ft8.allows(15235));
        QVERIFY(!ft8.allows(16368));
        QVERIFY(!ft8.allows(14999));
        QVERIFY(!ft8.allows(30001));
        QCOMPARE(ft8.elapsedSilence(15255, 500, 265), 20);
        QCOMPARE(ft8.elapsedSilence(15590, 500, 265), 265);
        QCOMPARE(ft8.elapsedSilence(15215, 500, 265), 0);
        auto const manual = LegacyFrameWindow::forRequest(9170, 15000, 11250, 12640);
        QVERIFY(!manual.allows(9170));
        QVERIFY(!manual.allows(11870));
        QVERIFY(manual.allows(1500));
        auto const ft4 = LegacyFrameWindow::forRequest(7501, 7500, 650, 5040);
        QVERIFY(ft4.allows(8149));
        QVERIFY(!ft4.allows(8150));
        auto const ft2 = LegacyFrameWindow::forRequest(3751, 3750, 680, 2520);
        QVERIFY(ft2.allows(3970));
        QVERIFY(!ft2.allows(3750 + 2772));
        QVERIFY(LegacyFrameWindow{}.allows(12000));
    }

    void lateFeedbackDoesNotBecomeAnImmediateClick()
    {
        using decodium::tx::legacyAudioWindow;
        auto const normal = legacyAudioWindow("FT8", 15076, 15000, true, true, false, true, false, true);
        QCOMPARE(normal.deadlineMs, 650);
        QVERIFY(normal.allows(15350));
        QVERIFY(!normal.allows(16463));
        QVERIFY(!normal.allows(30001));
        auto const manual = legacyAudioWindow("FT8", 16500, 15000, true, true, false, true, false, true);
        QVERIFY(manual.allows(16500));
        QVERIFY(!manual.allows(16810));
        auto const ft4 = legacyAudioWindow("FT4", 7510, 7500, true, true, false, true, false, false);
        QVERIFY(!ft4.allows(8320));
        auto const ft2 = legacyAudioWindow("FT2", 3795, 3750, true, false, true, true, false, false);
        QCOMPARE(ft2.deadlineMs, 680);
        QVERIFY(!ft2.allows(3750 + 2772));
        QVERIFY(!legacyAudioWindow("FT8", 0, 15000, true, false, false, true, true, false).periodMs);
        QVERIFY(!legacyAudioWindow("Q65", 0, 60000, true, true, false, true, false, false).periodMs);
    }

    void delayedOffProtectsRxWithoutInterruptingTheNextTransmission()
    {
        using decodium::tx::shouldRetryLegacyPttOff;
        // The OFF that armed the timer has finished and cleared its state.
        QVERIFY(shouldRetryLegacyPttOff(false, false, false));
        // A new request may be waiting for confirmation or for the first PCM.
        QVERIFY(!shouldRetryLegacyPttOff(true, false, false));
        QVERIFY(!shouldRetryLegacyPttOff(true, true, false));
        // Other modes and Tune can own the radio without a legacy request.
        QVERIFY(!shouldRetryLegacyPttOff(false, true, false));
        QVERIFY(!shouldRetryLegacyPttOff(false, false, true));
    }
};

QTEST_APPLESS_MAIN(TestPttTransitionPolicy)
#include "test_ptt_transition_policy.moc"
