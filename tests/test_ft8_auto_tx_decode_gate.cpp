#include <QtTest>
#include <QFile>

#include "src/bridge/Ft8AutoTxDecodeGate.h"
#include "src/bridge/Ft8RxDuringTx.h"

using Gate = decodium::Ft8AutoTxDecodeGate;
using Decision = Gate::Decision;

class TestFt8AutoTxDecodeGate : public QObject
{
    Q_OBJECT
private slots:
    void deepFollowsFastEvenAfterLateCapture()
    {
        using Budget = decodium::ft8::LiveBudget;
        using Rx = decodium::ft8::RxDuringTx;
        constexpr int remaining = Rx::maxOverrunMs - Rx::dispatchMarginMs - 650;
        constexpr int deep = 2500;
        // Previously a 4.5 s first pass left only 1.4 s for DEEP.
        QVERIFY(remaining - 4500 < deep);
        QCOMPARE(Budget::fastLimitMs(remaining, deep), 3150);
        QCOMPARE(remaining - Budget::fastLimitMs(remaining, deep) - 250, deep);
        QCOMPARE(Budget::fastLimitMs(remaining, 7000), 0);
        QCOMPARE(Budget::fastLimitMs(5149, deep), 0);
        QCOMPARE(Budget::fastLimitMs(5150, deep), 2400);
    }

    void embeddedBudgetBelongsToTheCapturedSlot()
    {
        using Budget = decodium::ft8::LiveBudget;
        constexpr qint64 slot = 5759;
        constexpr qint64 boundary = (slot + 1) * Gate::periodMs;
        QCOMPARE(Budget::embeddedRemainingMs(slot, boundary - 24), 5774);
        QCOMPARE(Budget::embeddedRemainingMs(slot, boundary), 5750);
        QCOMPARE(Budget::embeddedRemainingMs(slot, boundary + 3350), Budget::embeddedDeepMinimumMs);
        QCOMPARE(Budget::embeddedRemainingMs(slot, boundary + 5750), 0);
        QCOMPARE(Budget::embeddedRemainingMs(slot, boundary + Gate::periodMs), 0);
        QCOMPARE(Budget::embeddedRemainingMs(slot + 1, boundary), 0);
        QCOMPARE(Budget::embeddedRemainingMs(-1, boundary), 0);
    }

    void previousRxSurvivesOnlyTheTxBoundary()
    {
        using Rx = decodium::ft8::RxDuringTx;
        // FT8 06:01:00 RX, then 06:01:15 TX. No new TX audio is usable.
        constexpr int slot = (6 * 3600 + 60) / 15;
        constexpr auto boundary = (slot + 1) * Gate::periodMs;
        QVERIFY(Rx::canSaveWindow(slot, boundary, 180000, 144000));
        QVERIFY(Rx::canSaveWindow(slot, boundary + 650, 144000, 144000));
        QVERIFY(!Rx::canSaveWindow(slot, boundary + 650, 143999, 144000));
        QVERIFY(!Rx::canSaveWindow(slot, boundary - 1, 180000, 144000));
        QVERIFY(!Rx::canSaveWindow(slot, boundary + Gate::audioDeadlineMs + 1, 180000, 144000));
        QVERIFY(!Rx::canSaveWindow(slot - 2, boundary, 180000, 144000));
        QVERIFY(!Rx::canSaveWindow(-1, 100, 180000, 144000));
    }

    void onlyBudgetedListResultsMayKeepDeepDuringTx()
    {
        using Rx = decodium::ft8::RxDuringTx;
        constexpr int slot = 5759; // last period before midnight
        constexpr auto boundary = (slot + 1) * Gate::periodMs;
        constexpr auto now = boundary + 750;
        QVERIFY(Rx::allowDeep(true, false, true, false, 50, 5800, slot, now));
        QVERIFY(!Rx::allowDeep(false, false, true, false, 50, 5800, slot, now));
        QVERIFY(!Rx::allowDeep(true, true, true, false, 50, 5800, slot, now));
        QVERIFY(!Rx::allowDeep(true, false, false, false, 50, 5800, slot, now));
        QVERIFY(!Rx::allowDeep(true, false, true, true, 50, 5800, slot, now));
        QVERIFY(!Rx::allowDeep(true, false, true, false, 41, 5800, slot, now));
        QVERIFY(!Rx::allowDeep(true, false, true, false, 50, 0, slot, now));
        QVERIFY(!Rx::allowDeep(true, false, true, false, 50, 5800, slot + 1, now));
        QVERIFY(!Rx::allowDeep(true, false, true, false, 50, 5800, slot - 1, now));
        QVERIFY(!Rx::allowDeep(true, false, true, false, 50, 1, slot, boundary + 6550));
    }

    void diagnosticReplay_data()
    {
        QTest::addColumn<int>("oldCommitMs");
        QTest::addColumn<int>("responseMs");
        QTest::addColumn<QString>("oldPayload");
        QTest::addColumn<QString>("newPayload");
        // EA5IL's diagnostic (21): actual auto-sequence processing offsets.
        QTest::newRow("SQ7KMT-RR73") << 384 << 637
            << QString("SQ7KMT EA5IL R-04") << QString("SQ7KMT EA5IL 73");
        QTest::newRow("YO2LOG-report") << 393 << 674
            << QString("YO2LOG EA5IL IM99") << QString("YO2LOG EA5IL R-01");
        QTest::newRow("YO2LOG-RR73") << 384 << 560
            << QString("YO2LOG EA5IL R+01") << QString("YO2LOG EA5IL 73");
    }

    void diagnosticReplay()
    {
        QFETCH(int, oldCommitMs);
        QFETCH(int, responseMs);
        QFETCH(QString, oldPayload);
        QFETCH(QString, newPayload);
        Gate gate;
        Gate::Context const context {12345, 2, 7};
        QString selected = oldPayload;
        QStringList transmitted;
        auto dispatch = [&](int elapsed) {
            if (gate.decision(context, elapsed) == Decision::Ready) {
                transmitted.append(selected);
                gate.committed(context);
            }
        };
        QVERIFY(gate.armTimer(context));
        QCOMPARE(gate.decision(context, oldCommitMs), Decision::Wait);
        dispatch(oldCommitMs); // Old unconditional fallback MUST NOT key PTT.
        QVERIFY(transmitted.isEmpty());
        selected = newPayload; // Auto-seq applies the received report/signoff first.
        gate.decoded(context, responseMs);
        dispatch(responseMs);
        QCOMPARE(transmitted, QStringList {newPayload});
        dispatch(1200); // Stale fallback cannot send a second time.
        gate.decoded(context, responseMs + 100);
        dispatch(responseMs + 100); // Late decode cannot replace an active frame.
        QCOMPARE(transmitted.size(), 1);
    }

    void noResultSkipsSlotButCompletedEmptyDecodeAllowsRetry()
    {
        Gate gate;
        Gate::Context const context {12345, 2, 7};
        QVERIFY(gate.armTimer(context));
        QVERIFY(!gate.armTimer(context));
        QCOMPARE(gate.decision(context, 1199), Decision::Wait);
        QCOMPARE(gate.decision(context, 1200), Decision::SkipSlot);
        gate.decoded(context, 1201);
        // the decoder has now been seen to be slow: the slot waits a little longer, and
        // past the extended deadline it sends instead of being skipped
        QCOMPARE(gate.decision(context, 1201), Decision::Wait);
        QCOMPARE(gate.decision(context, 1400), Decision::Ready);
        // A stalled decoder must not hold all future slots.
        Gate::Context const next {12347, 2, 7};
        QVERIFY(gate.armTimer(next));
        gate.decoded(next, 520); // The final pass completed with zero rows.
        QCOMPARE(gate.decision(next, 520), Decision::Ready);
    }

    void deadlinesAreAbsoluteAndBounded()
    {
        Gate gate;
        Gate::Context const context {12345, 2, 7};
        gate.decoded(context, 900);   // in time and not slow: the original 1.2 s / 1.4 s limits
        QCOMPARE(gate.decision(context, 1399), Decision::Ready);
        QCOMPARE(gate.decision(context, 1400), Decision::SkipSlot);
        QCOMPARE(gate.decision(context, 5000), Decision::SkipSlot);
        QCOMPARE(gate.decision(context, -1), Decision::SkipSlot);
        QVERIFY(gate.armTimer(context)); // Scheduling cannot clear a ready result.
        QCOMPARE(gate.decision(context, 1200), Decision::Ready);
    }

    void slotSessionAndHaltGenerationCannotReuseReadyState()
    {
        Gate::Context const context {12345, 2, 7};
        for (auto const other : {Gate::Context {12346, 2, 7},
                                Gate::Context {12344, 2, 7}, // clock moved backwards
                                Gate::Context {12345, 3, 7}, // monitoring/mode restart
                                Gate::Context {12345, 2, 8}}) { // HALT/reset QSO
            Gate gate;
            gate.decoded(context, 600);
            QVERIFY(!gate.matches(other));
            QCOMPARE(gate.decision(other, 610), Decision::Wait);
            QVERIFY(gate.armTimer(other));
            QVERIFY(!gate.matches(context)); // old timer must be discarded
            gate.reset();
            QCOMPARE(gate.decision(other, 610), Decision::Wait);
        }
    }

    void aLateDecoderDoesNotStarveTheSequencer()
    {
        // eldiablo.log, 26/10/2026: the decode took 2.3-2.9 s against a 1.2 s deadline,
        // so TX5 (73 to R6ACD) was skipped slot after slot and the QSO never closed.
        Gate gate;
        Gate::Context const rx {1000, 2, 7};
        Gate::Context const tx {1001, 2, 7};
        gate.decoded(rx, 800);                              // healthy decoder
        QCOMPARE(gate.lateStreak(), 0);
        QVERIFY(gate.armTimer(tx));
        QCOMPARE(gate.decision(tx, 1100, true), Decision::Wait);
        gate.deadlineExpired(tx);                           // first late slot
        QCOMPARE(gate.lateStreak(), 1);
        QCOMPARE(gate.decision(tx, 1200, true), Decision::Ready);   // 73/RR73 goes out
        QCOMPARE(gate.decision(tx, 1200, false), Decision::Wait);     // others wait a little longer
        QCOMPARE(gate.decision(tx, 1400, false), Decision::Ready);    // and then send, not skip
        QCOMPARE(gate.decision(tx, 1800, true), Decision::SkipSlot);  // never past the commit deadline
        gate.decoded(tx, 2450);                             // the late result of the same slot
        QCOMPARE(gate.lateStreak(), 1);                     // one miss per slot
        gate.committed(tx);
        QCOMPARE(gate.decision(tx, 1250, true), Decision::SkipSlot);  // no second frame
        Gate::Context const rx2 {1002, 2, 7};
        gate.decoded(rx2, 2268);                            // second late slot
        QCOMPARE(gate.lateStreak(), 2);
        Gate::Context const tx2 {1003, 2, 7};
        QCOMPARE(gate.decision(tx2, 100, false), Decision::Ready);   // now any message
        gate.decoded(tx2, 800);                             // the decoder recovers
        QCOMPARE(gate.lateStreak(), 0);
        Gate::Context const tx3 {1005, 2, 7};
        QCOMPARE(gate.decision(tx3, 100, false), Decision::Wait);
        QCOMPARE(gate.decision(tx3, 100, true), Decision::Wait);
    }

    void aDecoderHoveringAroundTheDeadlineKeepsTheCycle()
    {
        // mattei.log, 27/10/2026: results at 1.1-1.7 s against a 1.2 s deadline lost
        // every other TX cycle to a few milliseconds ("waits 4 turns to call again").
        Gate gate;
        int const results[] = {1225, 1678, 1155, 1101, 2181, 1357};
        std::int64_t slot = 1000;
        for (int elapsed : results) gate.decoded(Gate::Context {slot++, 2, 7}, elapsed);
        QVERIFY(gate.slowDecoder());
        QCOMPARE(gate.decodeDeadline(), 1400);
        QCOMPARE(gate.commitDeadline(), 1800);
        Gate::Context const tx {slot + 1, 2, 7};
        QVERIFY(gate.armTimer(tx));
        QCOMPARE(gate.decision(tx, 1250, false), Decision::Wait);   // used to be SkipSlot
        gate.decoded(tx, 1300);                                     // result in the extended window
        QVERIFY(gate.resultReady(tx));
        QCOMPARE(gate.decision(tx, 1300, false), Decision::Ready);
        // no result at all: send at the extended deadline rather than lose the cycle
        Gate::Context const tx2 {slot + 3, 2, 7};
        QCOMPARE(gate.decision(tx2, 1399, false), Decision::Wait);
        QCOMPARE(gate.decision(tx2, 1400, false), Decision::Ready);
        QVERIFY(!gate.resultReady(tx2));
        QCOMPARE(gate.decision(tx2, 1800, false), Decision::SkipSlot);  // never past the commit deadline
    }

    void aNewSlotOrQsoDoesNotForgetHowSlowTheDecoderIs()
    {
        // IT9MRM, 721: after every double click, HALT or finished QSO the learned speed was
        // wiped and the next two cycles were skipped again before it was learned anew.
        Gate gate;
        std::int64_t slot = 3000;
        for (int elapsed : {1167, 1228, 1153, 1257, 1202, 1317})
            gate.decoded(Gate::Context {slot++, 2, 7}, elapsed);
        QVERIFY(gate.slowDecoder());
        gate.resetKeepingSpeed();                       // what a new QSO or a HALT now does
        QVERIFY(gate.slowDecoder());
        Gate::Context const tx {slot + 2, 2, 7};
        QCOMPARE(gate.decision(tx, 1250, false), Decision::Wait);   // not SkipSlot
        QCOMPARE(gate.decision(tx, 1400, false), Decision::Ready);  // and it sends, not skips
        gate.reset();                                   // a full reset still forgets everything
        QVERIFY(!gate.slowDecoder());
        QCOMPARE(gate.decision(tx, 1250, false), Decision::SkipSlot);
    }

    void aHealthyDecoderKeepsTheOriginalDeadlines()
    {
        Gate gate;
        std::int64_t slot = 2000;
        for (int elapsed : {430, 620, 510, 980, 480, 590, 700}) // none reaches 1 s
            gate.decoded(Gate::Context {slot++, 2, 7}, elapsed);
        QVERIFY(!gate.slowDecoder());
        QCOMPARE(gate.decodeDeadline(), 1200);
        QCOMPARE(gate.commitDeadline(), 1400);
        Gate::Context const tx {slot + 1, 2, 7};
        QCOMPARE(gate.decision(tx, 1200, false), Decision::SkipSlot);
        QCOMPARE(gate.decision(tx, 1000, false), Decision::Wait);
        // one result of 1 s or more is enough to stop skipping slots
        gate.decoded(Gate::Context {slot, 2, 7}, 1300);
        QVERIFY(gate.slowDecoder());
    }

    void completeWaveformStaysInsideSlot()
    {
        constexpr int payloadMs = 79 * 160; // Complete FT8 frame, including Costas.
        for (int elapsed : {500, 674, 900, 1200, 1400, 1800})
            QVERIFY(Gate::fullFrameFits(elapsed, payloadMs));
        QVERIFY(!Gate::fullFrameFits(1801, payloadMs));
        QVERIFY(!Gate::fullFrameFits(15000, payloadMs));
        QVERIFY(!Gate::fullFrameFits(1800, 13000));
        QVERIFY(!Gate::fullFrameFits(500, 0));
    }

    void bridgeWiring()
    {
        QFile file(QStringLiteral(DECODIUM_SOURCE_DIR "/src/bridge/DecodiumBridge.cpp"));
        QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
        QString cpp = QString::fromUtf8(file.readAll());
        QFile startTxSource(QStringLiteral(DECODIUM_SOURCE_DIR "/src/bridge/DecodiumBridgeStartTx.cpp"));
        QVERIFY(startTxSource.open(QIODevice::ReadOnly));
        int const startPoint = cpp.indexOf(QStringLiteral("// BRIDGE_START_TX_INSERTION_POINT"));
        QVERIFY(startPoint >= 0);
        cpp.insert(startPoint, QString::fromUtf8(startTxSource.readAll()));
        QFile autoSequence(QStringLiteral(DECODIUM_SOURCE_DIR "/src/bridge/DecodiumBridgeAutoSequence.cpp"));
        QVERIFY(autoSequence.open(QIODevice::ReadOnly));
        int const sequencePoint = cpp.indexOf(QStringLiteral("// BRIDGE_LAB_INSERTION_POINT"));
        QVERIFY(sequencePoint >= 0);
        cpp.insert(sequencePoint, QString::fromUtf8(autoSequence.readAll()));

        QFile extracted(QStringLiteral(DECODIUM_SOURCE_DIR "/src/bridge/DecodiumBridgeFt8AutoGate.cpp"));
        QVERIFY(extracted.open(QIODevice::ReadOnly));
        int const insertAt = cpp.indexOf(QStringLiteral("void DecodiumBridge::autoSequenceStep("));
        QVERIFY(insertAt >= 0);
        QFile syncSchedule(QStringLiteral(DECODIUM_SOURCE_DIR "/src/bridge/DecodiumBridgeSyncSchedule.cpp"));
        QVERIFY(syncSchedule.open(QIODevice::ReadOnly));
        QFile rendezvous(QStringLiteral(DECODIUM_SOURCE_DIR "/src/bridge/DecodiumBridgeDecodeTxRendezvous.cpp"));
        QVERIFY(rendezvous.open(QIODevice::ReadOnly));
        QFile dispatchGuard(QStringLiteral(DECODIUM_SOURCE_DIR "/src/bridge/DecodiumBridgeTxDispatchGuard.cpp"));
        QVERIFY(dispatchGuard.open(QIODevice::ReadOnly));
        cpp.insert(insertAt, QString::fromUtf8(syncSchedule.readAll()) + QString::fromUtf8(extracted.readAll()) + QString::fromUtf8(rendezvous.readAll()) + QString::fromUtf8(dispatchGuard.readAll()));
        QFile readySource(QStringLiteral(DECODIUM_SOURCE_DIR "/src/bridge/DecodiumBridgeFt8Ready.cpp"));
        QVERIFY(readySource.open(QIODevice::ReadOnly));
        QFile periodicSource(QStringLiteral(DECODIUM_SOURCE_DIR "/src/bridge/DecodiumBridgePeriodicTx.cpp"));
        QVERIFY(periodicSource.open(QIODevice::ReadOnly | QIODevice::Text));
        const int periodicPosition = cpp.indexOf(QStringLiteral("void DecodiumBridge::autoSequenceStep("));
        QVERIFY(periodicPosition >= 0);
        cpp.insert(periodicPosition, QString::fromUtf8(periodicSource.readAll()));
        QFile stopTxSource(QStringLiteral(DECODIUM_SOURCE_DIR "/src/bridge/DecodiumBridgeStopTx.cpp"));
        QVERIFY(stopTxSource.open(QIODevice::ReadOnly));
        int const stopPoint = cpp.indexOf(QStringLiteral("// BRIDGE_STOP_TX_INSERTION_POINT"));
        QVERIFY(stopPoint >= 0);
        cpp.insert(stopPoint, QString::fromUtf8(stopTxSource.readAll()));
        QFile manualSource(QStringLiteral(DECODIUM_SOURCE_DIR "/src/bridge/DecodiumBridgeSendTx.cpp"));
        QVERIFY(manualSource.open(QIODevice::ReadOnly | QIODevice::Text));
        const int manualPosition = cpp.indexOf(QStringLiteral("void DecodiumBridge::stopTx()"));
        QVERIFY(manualPosition >= 0);
        cpp.insert(manualPosition, QString::fromUtf8(manualSource.readAll()));
        QFile stateSource(QStringLiteral(DECODIUM_SOURCE_DIR "/src/bridge/DecodiumBridgeState.cpp"));
        QVERIFY(stateSource.open(QIODevice::ReadOnly));
        cpp.append(QString::fromUtf8(stateSource.readAll()));
        const int readyPosition = cpp.indexOf(QStringLiteral("void DecodiumBridge::onUtcTimer()"));
        QVERIFY(readyPosition >= 0);
        cpp.insert(readyPosition, QString::fromUtf8(readySource.readAll()));
        auto body = [&](const char* begin, const char* end) {
            int const from = cpp.indexOf(QLatin1String(begin));
            int const to = cpp.indexOf(QLatin1String(end), from + 1);
            return from >= 0 && to > from ? cpp.mid(from, to - from) : QString();
        };
        for (auto const& entry : {
                 body("void DecodiumBridge::startTx()", "void DecodiumBridge::sendTx(int n)"),
                 body("void DecodiumBridge::checkAndStartPeriodicTx()", "void DecodiumBridge::autoSequenceStep(")})
            QVERIFY(entry.contains(QStringLiteral("deferFt8AutoTxForDecode()")));
        QString const ready = body("void DecodiumBridge::onFt8DecodeReady(", "void DecodiumBridge::onUtcTimer()");
        QVERIFY(ready.contains(QStringLiteral("serial == m_ft8AutoTxFinalDecodeSerial")));
        QVERIFY(ready.contains(QStringLiteral("context.slot - 1")));
        QVERIFY(ready.indexOf(QStringLiteral("autoSequenceStep(fields)"))
                < ready.indexOf(QStringLiteral("m_ft8AutoTxDecodeGate.decoded")));
        QVERIFY(ready.contains(QStringLiteral("autoSeqGotResponse || ft8AutoTxDecodeSettled")));
        QString const defer = body("bool DecodiumBridge::deferFt8AutoTxForDecode()",
                                   "bool DecodiumBridge::shouldDeferAutoTxUntilTimeSyncDecode(");
        QVERIFY(defer.contains(QStringLiteral("m_ft8AutoTxDecodeGate.deadlineExpired(context)")));
        QVERIFY(defer.contains(QStringLiteral("decision(context, elapsedMs, finalMessage)")));
        QVERIFY(defer.contains(QStringLiteral("m_ft8AutoTxDecodeGate.decodeDeadline()")));
        QVERIFY(defer.contains(QStringLiteral("resultReady(context)")));
        // the learned decoder speed survives the reset done at every new QSO, HALT or click
        QVERIFY(cpp.contains(QStringLiteral("m_ft8AutoTxDecodeGate.resetKeepingSpeed();")));
        QVERIFY(!cpp.contains(QStringLiteral("m_ft8AutoTxDecodeGate.reset();")));
        QFile timingFile(QStringLiteral(DECODIUM_SOURCE_DIR "/src/bridge/DecodiumBridgeTxTiming.cpp"));
        QVERIFY(timingFile.open(QIODevice::ReadOnly | QIODevice::Text));
        QString const timingCpp = QString::fromUtf8(timingFile.readAll());
        // Check the existing automatic scheduling paths individually. Other
        // entry points may also use this helper without weakening the gate.
        QString const commit = body("int DecodiumBridge::syncTxCommitDeadlineMs(",
                                    "bool DecodiumBridge::validateFt8AutoTxAudioStart(");
        QVERIFY(commit.contains(QStringLiteral("usesFt8AutoTxDecodeGate()")));
        QVERIFY(commit.contains(QStringLiteral("m_ft8AutoTxDecodeGate.commitDeadline()")));
        QString const periodic = body("void DecodiumBridge::checkAndStartPeriodicTx()",
                                      "void DecodiumBridge::autoSequenceStep(");
        QVERIFY(periodic.contains(QStringLiteral("syncTxCommitDeadlineMs(effectiveRelaxLatestCap())")));
        int const timingStart = timingCpp.indexOf(QStringLiteral("bool DecodiumBridge::isSyncTxStartTooLate("));
        int const timingEnd = timingCpp.indexOf(QStringLiteral("bool DecodiumBridge::isFt2AsyncTxStartTooLate("), timingStart + 1);
        QVERIFY(timingStart >= 0 && timingEnd > timingStart);
        QString const timingGuard = timingCpp.mid(timingStart, timingEnd - timingStart);
        QVERIFY(timingGuard.contains(QStringLiteral("syncTxCommitDeadlineMs(m_ftxImmediateClickTx)")));
        QVERIFY(timingGuard.contains(QStringLiteral("elapsedMs >= latestStartMs")));
        QCOMPARE(cpp.count(QStringLiteral("validateFt8AutoTxAudioStart(txPlaybackMs)")), 3); // macOS, Windows, Linux
        QVERIFY(timingCpp.contains(QStringLiteral("m_activeFt8AutoTxFullFrame) return 0")));
        // the gate stays on by default; DECODIUM_FT8_TX_GATE_OFF switches it off
        QString const uses = body("bool DecodiumBridge::usesFt8AutoTxDecodeGate() const", "decodium::Ft8AutoTxDecodeGate::Context DecodiumBridge::ft8AutoTxDecodeContext()");
        QVERIFY(uses.contains(QStringLiteral("decodiumBridgeTruthyEnvironmentFlag(\"DECODIUM_FT8_TX_GATE_OFF\")")));
        QVERIFY(uses.indexOf(QStringLiteral("if (gateDisabled)")) < uses.indexOf(QStringLiteral("m_mode == QStringLiteral(\"FT8\")")));
        QString const deferred = body("bool DecodiumBridge::tryStartDeferredManualSyncTx()",
                                      "void DecodiumBridge::clearDeferredManualSyncTx(");
        QVERIFY(deferred.contains(QStringLiteral("auto-ft8-rx-rendezvous")));
        QVERIFY(deferred.contains(QStringLiteral("checkAndStartPeriodicTx()")));
    }
};

QTEST_GUILESS_MAIN(TestFt8AutoTxDecodeGate)
#include "test_ft8_auto_tx_decode_gate.moc"
