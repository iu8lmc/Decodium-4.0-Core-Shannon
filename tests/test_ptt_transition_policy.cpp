#include <QtTest>

#include "src/bridge/PttTransitionPolicy.h"
#include "src/bridge/LegacyAudioWindow.h"

bool decodiumBridgeTruthyEnvironmentFlag(const char*) { return false; }

class TestPttTransitionPolicy final : public QObject
{
    Q_OBJECT

private slots:
    void operatorFt8StartsAtElapsedSymbolAndStaysInSlot()
    {
        using decodium::tx::legacyAudioWindow;
        constexpr qint64 slot = 30000;
        auto const automatic = legacyAudioWindow("FT8", slot + 56, 15000, true, true,
                                                  false, true, false, false);
        QCOMPARE(automatic.deadlineMs, 650);
        QVERIFY(!automatic.alignedFt8);
        QVERIFY(!automatic.allows(slot + 3000));
        auto const manual = legacyAudioWindow("FT8", slot + 3000, 15000, true, true,
                                               false, true, false, false, true);
        QVERIFY(manual.alignedFt8);
        QCOMPARE(manual.deadlineMs, 13140);
        QVERIFY(manual.allows(slot + 3000));
        QVERIFY(manual.allows(slot + 7500));
        QVERIFY(manual.allows(slot + 13139));
        QVERIFY(!manual.allows(slot + 13140));
        QVERIFY(!manual.allows(slot + 15000));
        QCOMPARE(manual.alignedSkipMs(slot + 3000, 500, 0), 2500);
        QCOMPARE(manual.alignedSkipMs(slot + 7500, 500, 0), 7000);
        // Audio prepared at +200 with 300 ms silence; CoreAudio starts at +3 s.
        QCOMPARE(manual.alignedSkipMs(slot + 3000, 500, 300), 2800);
        QCOMPARE(manual.alignedSkipMs(slot + 200, 500, 300), 0);
        QCOMPARE(manual.alignedSkipMs(slot + 500, 500, 300), 300);
    }
    void clockOffsetsDoNotChangeTheOrdinaryDeadline()
    {
        using namespace decodium::tx;
        constexpr qint64 slot = 30000;
        QCOMPARE(legacyClockBoundary(slot + 80, slot - 9, 15000), LegacyClockBoundary::Retry);
        QCOMPARE(legacyClockBoundary(slot + 100, slot + 11, 15000), LegacyClockBoundary::SameSlot);
        QCOMPARE(legacyClockBoundary(slot - 9, slot + 80, 15000), LegacyClockBoundary::Skip);
        QCOMPARE(legacyClockBoundary(slot, slot + 89, 15000), LegacyClockBoundary::SameSlot);
        QCOMPARE(legacyClockBoundary(slot + 650, slot - 1, 15000), LegacyClockBoundary::Retry);
        QCOMPARE(legacyClockBoundary(slot + 80, slot - 1001, 15000), LegacyClockBoundary::Retry);
        auto const retry = legacyAudioWindow("FT8", slot + 700, 15000, true, true,
                                             false, true, false, false);
        QCOMPARE(retry.deadlineMs, 650);
        QVERIFY(!retry.allows(slot + 700));
        for (int period : {7500, 3750}) {
            QCOMPARE(legacyClockBoundary(2 * period + 80, 2 * period - 9, period), LegacyClockBoundary::Retry);
            QCOMPARE(legacyClockBoundary(2 * period - 9, 2 * period + 80, period), LegacyClockBoundary::Skip);
        }
    }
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

    void ft8DelayedFirstStart()
    {
        using decodium::tx::legacyAudioWindow;
        // The decision to allow manual late clicks belongs to the original
        // request, even if the UI, CAT or the sound device subsequently stalls.
        constexpr qint64 slot = 30000;
        auto const request = legacyAudioWindow("FT8", slot + 56, 15000, true, true,
                                               false, true, false, true);
        QCOMPARE(request.deadlineMs, 650);
        QVERIFY(request.allows(slot + 56 + 351));
        QVERIFY(request.allows(slot + 603));
        QVERIFY(request.allows(slot + 649));
        QVERIFY(!request.allows(slot + 650));
        QVERIFY(!request.allows(slot + 809));
        QVERIFY(!request.allows(slot + 15056));
        QCOMPARE(request.elapsedSilence(slot + 603, 500, 0), 0);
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
