// Fase 1 port mobile — test unitari delle regole pure del sequencer estratte
// in Sequencer/QsoSequencerRules.cpp (step A strangler). Le attese fotografano
// il comportamento storico (1.0.311/315, 1.0.437 weak boost, 1.0.289 quick
// give-up, 1.0.174 QSB fallback): se un refactor le cambia, il test deve
// fallire PRIMA che la regressione arrivi in release.
#include <QtTest>
#include "Sequencer/Ft2TimerRules.hpp"
#include "Sequencer/HoundExchange.hpp"
#include "Radio.hpp"

#include "Sequencer/QsoSequencerRules.hpp"
#include "Sequencer/MessageTokenRules.hpp"
#include "Sequencer/QsoSequencerState.hpp"
#include "Sequencer/ISequencerSink.hpp"
#include "Sequencer/QsoSequencer.hpp"

// Sink finto per i test: registra le chiamate senza dipendenze desktop.
// È l'harness che lo step D userà per validare la logica estratta.
class FakeSink final : public decodium::seq::ISequencerSink
{
public:
    int txCount {0}, haltCount {0}, logCount {0}, stateCount {0}, diagCount {0}, scheduleCount {0};
    int lastTxNum {-1}, lastAudioFreq {-1}, lastProgress {-1}, lastScheduleMs {-1};
    QString lastTxMessage, lastHaltReason, lastDxCall, lastDiag;

    void requestTransmit(int txNum, const QString& message, int audioFreqHz) override
    { ++txCount; lastTxNum = txNum; lastTxMessage = message; lastAudioFreq = audioFreqHz; }
    void requestHaltTx(const QString& reason) override
    { ++haltCount; lastHaltReason = reason; }
    void requestLogQso(decodium::seq::LogQsoReason, bool) override { ++logCount; }
    void stateChanged(int, int qsoProgress, const QString& dxCall) override
    { ++stateCount; lastProgress = qsoProgress; lastDxCall = dxCall; }
    void diag(const QString& line) override { ++diagCount; lastDiag = line; }
    void scheduleCallback(int delayMs, int) override { ++scheduleCount; lastScheduleMs = delayMs; }
};

using decodium::seq::deferredSignoffRetryCapForMode;
using decodium::seq::remapRequestedTxStep;
using decodium::seq::qsoProgressForTxStep;
using decodium::seq::isTxStepDisabledInMask;
using decodium::seq::specialOperationTransitionRequiresDeferral;
using decodium::seq::TxStepRemapReason;

class TestQsoSequencerRules final : public QObject
{
  Q_OBJECT

private slots:
  void multistreamFoxIsTheSenderForBothRecipientsAndObservers ()
  {
    using namespace decodium::seq;
    QString const dx = QStringLiteral("LZ2PL");
    QString const first = QStringLiteral("DL1NB");
    QString const second = QStringLiteral("G7LFC");
    QString const observer = QStringLiteral("IK7YCE");
    for (QString const& text : {QStringLiteral("DL1NB RR73; G7LFC <LZ2PL> +04"),
                                QStringLiteral("dl1nb rr73;  g7lfc lz2pl +04 a3")}) {
      QVERIFY (hasFoxCombinedMarker(text));
      auto const reply = parseFoxCombinedReply(text);
      QStringList const directed {second, dx, QStringLiteral("+04")};
      QCOMPARE (foxCombinedClickTokens(text, observer), directed);
      QCOMPARE (foxCombinedClickTokens(text, second), directed);
      QVERIFY (foxCombinedClickTokens(text, first).isEmpty());
      QVERIFY (foxCombinedClickTokens(text, dx).isEmpty());
      QCOMPARE (reply.sender, dx);
      QCOMPARE (reply.signoffTo, first);
      QCOMPARE (reply.reportTo, second);
      QCOMPARE (reply.report, QStringLiteral("+04"));
      QCOMPARE (decodedDxCallToken(text), dx);
      QVERIFY (messageIsSentByCall(text, dx, dx));
      for (auto const& recipient : {first, second}) {
        QVERIFY (!messageIsSentByCall(text, recipient, recipient));
        QCOMPARE (directedPeerTokenFromMessage(text, recipient, recipient), dx);
      }
      QVERIFY (directedPeerTokenFromMessage(text, observer, observer).isEmpty());
      QCOMPARE (houndExchange(text, observer, dx).kind, HoundExchange::Ignore);
      QCOMPARE (houndExchange(text, first, dx).kind, HoundExchange::Complete);
      QCOMPARE (houndExchange(text, second, dx).report, QStringLiteral("+04"));
    }
    QVERIFY (!hasFoxCombinedMarker(QStringLiteral("TU; G7LFC LZ2PL 579 0012")));
    for (QString const& bad : {QStringLiteral("DL1NB RR73; G7LFC <...> +04"),
                               QStringLiteral("DL1NB RR73; G7LFC <LZ2PL>"),
                               QStringLiteral("DL1NB RR73; G7LFC <LZ2PL> +04 ?")}) {
      QVERIFY (hasFoxCombinedMarker(bad));
      QVERIFY (foxCombinedClickTokens(bad, observer).isEmpty());
      QVERIFY (parseFoxCombinedReply(bad).sender.isEmpty());
      QVERIFY (decodedDxCallToken(bad).isEmpty());
      QVERIFY (directedPeerTokenFromMessage(bad, first, first).isEmpty());
    }
  }

  void houndReportThenSignoff ()
  {
    using namespace decodium::seq;
    QString const me = QStringLiteral("IK7YCE"), fox = QStringLiteral("DP1POL");
    for (QString const& text : {QStringLiteral("IK7YCE DP1POL -10"),
                                QStringLiteral("G0YCE RR73; IK7YCE <DP1POL> -10"),
                                QStringLiteral("g0yce rr73;  ik7yce dp1pol -10 a3")}) {
      auto const rx = houndExchange(text, me, fox);
      QCOMPARE (rx.kind, HoundExchange::Report);
      QCOMPARE (rx.report, QStringLiteral("-10"));
    }
    for (QString const& text : {QStringLiteral("IK7YCE DP1POL RR73"),
                                QStringLiteral("IK7YCE <DP1POL> RR73 a2"),
                                QStringLiteral("IK7YCE RR73; G0YCE <DP1POL> -10"),
                                QStringLiteral("IK7YCE RR73; G0YCE DP1POL +00")}) {
      auto const rx = houndExchange(text, me, fox);
      QCOMPARE (rx.kind, HoundExchange::Complete);
      QVERIFY (rx.report.isEmpty());
    }
    QCOMPARE (decodedDxCallToken(QStringLiteral("IK7YCE RR73; G0YCE <DP1POL> -10")), fox);
    QCOMPARE (decodedDxCallToken(QStringLiteral("G0YCE RR73; IK7YCE DP1POL -10")), fox);
    QVERIFY (houndSentReport(QStringLiteral("DP1POL IK7YCE R-18"), me, fox));
    QVERIFY (houndSentReport(QStringLiteral("<DP1POL> IK7YCE R+00"), me, fox));
    for (QString const& text : {QStringLiteral("DP1POL IK7YCE JN81"),
                                QStringLiteral("DP1POL IK7YCE -18"),
                                QStringLiteral("DP1POL IK7YCE RR73"),
                                QStringLiteral("DP1POL IK7YCE R-1"),
                                QStringLiteral("DP1POL IK7YCE R+99"),
                                QStringLiteral("DP1POL IK7YCE R-18 TU"),
                                QStringLiteral("G0YCE IK7YCE R-18"),
                                QStringLiteral("DP1POL G0YCE R-18"),
                                QStringLiteral("IK7YCE DP1POL R-18"),
                                QStringLiteral("<...> IK7YCE R-18")})
      QVERIFY2 (!houndSentReport(text, me, fox), qPrintable(text));
  }

  void houndRejectsAmbiguousReplies ()
  {
    using namespace decodium::seq;
    QString const me = QStringLiteral("IK7YCE"), fox = QStringLiteral("DP1POL");
    for (QString const& text : {QString(), QStringLiteral("IK7YCE RR73;"),
                                QStringLiteral("IK7YCE RR73; G0YCE"),
                                QStringLiteral("IK7YCE RR73; IK7YCE <DP1POL> -10"),
                                QStringLiteral("IK7YCE RR73; IK7YCE/P DP1POL -10"),
                                QStringLiteral("IK7YCE RR73; DP1POL DP1POL -10"),
                                QStringLiteral("IK7YCE RR73; CQ DP1POL -10"),
                                QStringLiteral("IK7YCE RR73; <...> DP1POL -10"),
                                QStringLiteral("IK7YCE RR73; G0YCE <...> -10"),
                                QStringLiteral("IK7YCE RR73; G0YCE <DP1POL -10"),
                                QStringLiteral("IK7YCE 73; G0YCE DP1POL -10"),
                                QStringLiteral("IK7YCE RR73; G0YCE DP1POL -1x"),
                                QStringLiteral("IK7YCE RR73; G0YCE DP1POL -09"),
                                QStringLiteral("IK7YCE RR73; G0YCE DP1POL -32"),
                                QStringLiteral("IK7YCE RR73; G0YCE DP1POL +34"),
                                QStringLiteral("IK7YCE RR73; G0YCE DP1POL -00"),
                                QStringLiteral("IK7YCE RR73; G0YCE DP1POL +00 ? a2"),
                                QStringLiteral("IK7YCE RR73; G0YCE DP1POL +00 extra")}) {
      QVERIFY2 (!isFoxCombinedMessage(text), qPrintable(text));
      QVERIFY2 (houndExchange(text, me, fox).kind == HoundExchange::Ignore, qPrintable(text));
    }
    for (QString const& text : {QStringLiteral("IK7YCE DP1POL RR73 ?"),
                                QStringLiteral("IK7YCE DP1POL RR73? a4"),
                                QStringLiteral("IK7YCE DP1POL 73"),
                                QStringLiteral("IK7YCE <...> RR73"),
                                QStringLiteral("IK7YCE G0YCE RR73"),
                                QStringLiteral("G0YCE DP1POL RR73"),
                                QStringLiteral("IK7YCE DP1POL R-10"),
                                QStringLiteral("IK7YCE DP1POL +50"),
                                QStringLiteral("IK7YCE RR73; G0YCE <K8R> -10"),
                                QStringLiteral("W9XYZ RR73; G0YCE DP1POL -10")})
      QVERIFY2 (houndExchange(text, me, fox).kind == HoundExchange::Ignore, qPrintable(text));
    QVERIFY (isFoxCombinedMessage(QStringLiteral("IK7YCE RR73; G0YCE <K8R> -10")));
    QVERIFY (isFoxCombinedMessage(QStringLiteral("IK7YCE RR73; G0YCE <K8R> -30")));
    QVERIFY (isFoxCombinedMessage(QStringLiteral("IK7YCE RR73; G0YCE <K8R> +32")));
    QVERIFY (isFoxCombinedMessage(QStringLiteral("W9XYZ RR73; G0YCE DP1POL -10")));
    QCOMPARE (houndExchange(QStringLiteral("IK7YCE DP1POL RR73"), me, {}).kind, HoundExchange::Ignore);
  }

  void houndCompoundPartnerIdentity ()
  {
    using namespace decodium::seq;
    QString const me = QStringLiteral("IK7YCE/P"), fox = QStringLiteral("KH1/KH7Z");
    QCOMPARE (houndExchange(QStringLiteral("IK7YCE RR73; G0YCE <KH1/KH7Z> -12"), me, fox).kind,
              HoundExchange::Complete);
    QCOMPARE (houndExchange(QStringLiteral("<IK7YCE/P> KH7Z +03"), me, fox).kind, HoundExchange::Report);
    QCOMPARE (houndExchange(QStringLiteral("IK7YCE KH7Z RR73"), me, fox).kind, HoundExchange::Complete);
    QCOMPARE (houndExchange(QStringLiteral("IK7YCE KH2/KH7Z RR73"), me, fox).kind, HoundExchange::Ignore);
    QCOMPARE (houndExchange(QStringLiteral("IK7YCE/M KH7Z RR73"), me, fox).kind, HoundExchange::Ignore);
    QVERIFY (houndSentReport(QStringLiteral("<KH1/KH7Z> IK7YCE R-09"), me, fox));
    QVERIFY (!houndSentReport(QStringLiteral("<KH2/KH7Z> IK7YCE R-09"), me, fox));
    QVERIFY (!houndSentReport(QStringLiteral("KH7Z IK7YCE/M R-09"), me, fox));
    QCOMPARE (houndExchange(QStringLiteral("K8R 9H1SR RR73"), QStringLiteral("K8R/QRP"),
                            QStringLiteral("9H1SR")).kind, HoundExchange::Complete);
    QVERIFY (houndSentReport(QStringLiteral("K8R G0YCE R-05"), QStringLiteral("G0YCE"),
                             QStringLiteral("KH1/K8R")));
  }

  void ft2DirectedTuClick ()
  {
    using namespace decodium::seq;
    auto click = [](QString payload, bool active = true) {
      return ft2TuClick((QStringLiteral("T77RN IW8XOU ") + payload).split(QLatin1Char(' ')), active);
    };
    QVERIFY(click(QStringLiteral("R-09 TU")) == Ft2TuClick::ReplyRR73);
    QVERIFY(click(QStringLiteral("R+20 TU")) == Ft2TuClick::ReplyRR73);
    QVERIFY(click(QStringLiteral("R-09 TU"), false) == Ft2TuClick::Ignore);
    QVERIFY(click(QStringLiteral("R-09 TU ? a8")) == Ft2TuClick::Ignore);
    QVERIFY(click(QStringLiteral("R-09 TU ?")) == Ft2TuClick::Ignore);
    QVERIFY(click(QStringLiteral("R-09 TU?")) == Ft2TuClick::Ignore);
    QVERIFY(click(QStringLiteral("R-XX TU")) == Ft2TuClick::Ignore);
    QVERIFY(click(QStringLiteral("R-09")) == Ft2TuClick::Other);
    QVERIFY(!mayFeedRescuedDecodeToSequencer(QStringLiteral("T77RN IW8XOU R-09 TU ?")));
  }

  void ft2QueuedReplyRequiresSamePartnerAndNoHold ()
  {
    using decodium::seq::ft2ReplyStillCurrent;
    QString const dx = QStringLiteral("W1AW");
    QVERIFY (ft2ReplyStillCurrent (dx, dx, false));
    QVERIFY (!ft2ReplyStillCurrent (dx, QStringLiteral("K1ABC"), false));
    QVERIFY (!ft2ReplyStillCurrent (dx, QString (), false));
    QVERIFY (!ft2ReplyStillCurrent (dx, dx, true));
  }

  void ft2CollisionAndRecovery ()
  {
    using namespace decodium::seq;
    for (int dt = -800; dt <= 800; ++dt) {
      QCOMPARE (ft2PartnerSlot(37500 + dt, 3750), qint64(10));
      QCOMPARE (ft2PartnerSlot(41250 + dt, 3750), qint64(11));
    }
    QVERIFY (ft2CheckCollision(37500, 38000, 45500, 1, 2, 4, true));
    QVERIFY (!ft2CheckCollision(37500, 38000, 45501, 1, 2, 4, true));
    QVERIFY (!ft2CheckCollision(37500, 38000, 40000, 1, 2, 4, false));
    QVERIFY (!ft2CheckCollision(37500, 38000, 40000, 1, 3, 4, true));
    for (int snr : {-18, 0, 127}) {
      QVERIFY (!ft2CheckCollision(37500, 38000, 40000, 1, 1, snr, true));
      QVERIFY (ft2CheckCollision(37500, 38000, 40000, 2, 1, snr, true));
    }
    QVERIFY (!ft2CheckCollision(37500, 38000, 98001, 3, 2, 4, true));
    QVERIFY (!ft2CheckCollision(37500, 38000, 37999, 3, 2, 4, true));
    QString const a = QStringLiteral("IU8LMC"), b = QStringLiteral("W1AW");
    QVERIFY (ft2YieldSlot(3, a, b));
    QVERIFY (!ft2YieldSlot(3, b, a));
    QVERIFY (ft2YieldSlot(1, b, a));
    QVERIFY (ft2CanResume(1000, 121000, false, 1500));
    QVERIFY (!ft2CanResume(1000, 121001, false, 1500));
    QVERIFY (!ft2CanResume(1000, 999, false, 1500));
    QVERIFY (!ft2CanResume(1000, 2000, true, 1500));
    QVERIFY (!ft2CanResume(1000, 2000, false, 0));
  }

  void virtualAudioRequiresVerification ()
  {
    using decodium::seq::isUnverifiedVirtualAudio;
    QString const input = QStringLiteral("CABLE Output (VB-Audio Virtual Cable)");
    QString const output = QStringLiteral("CABLE In 16ch (VB-Audio Virtual Cable)");
    QVERIFY (isUnverifiedVirtualAudio(input, output, false));
    QVERIFY (!isUnverifiedVirtualAudio(input, output, true));
    QVERIFY (!isUnverifiedVirtualAudio(input, QStringLiteral("Radio USB"), false));
    QVERIFY (!isUnverifiedVirtualAudio(QStringLiteral("Radio USB"), output, false));
  }

  void ft2TimerGuards ()
  {
    using namespace decodium::seq;
    QString const dx = QStringLiteral("W1AW"), msg = QStringLiteral("W1AW IU8LMC -08");
    QVERIFY (ft2SameTx(dx, 2, msg, dx, 2, msg));
    QVERIFY (!ft2SameTx(dx, 2, msg, QStringLiteral("K1ABC"), 2, msg));
    QVERIFY (!ft2SameTx(dx, 2, msg, dx, 3, msg));
    QVERIFY (!ft2SameTx(dx, 2, msg, dx, 2, msg + QStringLiteral("1")));
    QCOMPARE (ft2GatePollMs(false, true, 0, dx), 100);
    QCOMPARE (ft2GatePollMs(true, false, 0, dx), 100);
    QCOMPARE (ft2GatePollMs(true, true, -1, dx), 100);
    QString const call = QStringLiteral("IU8LMC");
    int const wake = ft2GatePollMs(true, true, 0, call);
    QCOMPARE (wake, 415);
    // New decode 100 ms before wake restarts the quiet interval.
    QCOMPARE (ft2GatePollMs(true, true, 100, call), 315);
    QCOMPARE (ft2GatePollMs(true, false, wake, call), 100);
    for (int gap = 0; gap <= 400; ++gap) {
      int const wake = gap + ft2GatePollMs(true, true, gap, dx);
      QVERIFY (wake > 400 && wake <= 450);
    }
  }

  void ft2ReplayAfterHold ()
  {
    using namespace decodium::seq;
    QString const reply = QStringLiteral("IU8LMC W1AW -08");
    int previousAccepted = 0, currentAccepted = 0;
    for (int delay : {100, 3750, 4999, 5000, 7500}) {
      QString oldKey, newKey;
      qint64 oldMs = 0, newMs = 0;
      // Previous order recorded the key before testing the manual hold.
      auto previous = [&](bool held, qint64 now) {
        return admitAutoSequenceDecode (false, reply, now, 5000, oldKey, oldMs)
                 == DecodeAdmission::Accepted && !held;
      };
      auto current = [&](bool held, qint64 now) {
        return admitAutoSequenceDecode (held, reply, now, 5000, newKey, newMs)
                 == DecodeAdmission::Accepted;
      };
      QVERIFY (!previous (true, 1000));
      QVERIFY (!current (true, 1000));
      previousAccepted += previous (false, 1000 + delay);
      currentAccepted += current (false, 1000 + delay);
      QVERIFY (!current (false, 1010 + delay));
    }
    QCOMPARE (previousAccepted, 2);
    QCOMPARE (currentAccepted, 5);
  }

  void manualHoldDoesNotConsumeFt2Reply ()
  {
    using decodium::seq::admitAutoSequenceDecode;
    using decodium::seq::DecodeAdmission;
    QString lastKey;
    qint64 lastMs = 0;
    QString const reply = QStringLiteral("IU8LMC K1ABC -12");
    QCOMPARE (admitAutoSequenceDecode (true, reply, 1000, 5000, lastKey, lastMs),
              DecodeAdmission::ManualHold);
    QVERIFY (lastKey.isEmpty ());
    QCOMPARE (lastMs, qint64 (0));
    QCOMPARE (admitAutoSequenceDecode (false, reply, 1100, 5000, lastKey, lastMs),
              DecodeAdmission::Accepted);
    QCOMPARE (admitAutoSequenceDecode (false, reply, 1200, 5000, lastKey, lastMs),
              DecodeAdmission::Duplicate);
    QCOMPARE (admitAutoSequenceDecode (true, QStringLiteral("IU8LMC W1AW -08"),
                                      1300, 5000, lastKey, lastMs), DecodeAdmission::ManualHold);
    QCOMPARE (lastKey, reply);
    QCOMPARE (lastMs, qint64 (1100));
    QCOMPARE (admitAutoSequenceDecode (false, reply, 6100, 5000, lastKey, lastMs),
              DecodeAdmission::Accepted);
  }
    void ft4FinalSignoffTakesAtLeastTwoRr73 ();
    void lateReplyOnlyFromTheStationBeingWorked ();
  void rescuedDecodeNeverClosesTheQso ();
    void ourRr73CountsAsSomethingSentToThePartner ();
    void courtesySignoffIsOneShotAndNeverFromAGuess ();
    void aWeakSignoffAfterOurRr73FreesTheSlot ();
  void ftxUserCapIsAbsolute ()
  {
    // FT2/FT4/FT8: lo spinbox utente è un valore assoluto, conservative NON lo gonfia
    QCOMPARE (deferredSignoffRetryCapForMode ("FT2", 10, 127, false, false, 4, 4, 3), 4);
    QCOMPARE (deferredSignoffRetryCapForMode ("FT4", 10, 127, false, false, 4, 4, 3), 4);
    QCOMPARE (deferredSignoffRetryCapForMode ("FT8", 10, 127, false, false, 4, 4, 3), 3);
    QCOMPARE (deferredSignoffRetryCapForMode ("ft8 ", 10, 127, false, false, 4, 4, 3), 3); // trim+upper
    QCOMPARE (deferredSignoffRetryCapForMode ("FT2", 10, -20, true, false, 4, 4, 3), 4);   // conservative ignorato
  }

  void ftxUserCapClamped ()
  {
    QCOMPARE (deferredSignoffRetryCapForMode ("FT2", 10, 127, false, false, 0, 4, 3), 2);   // 1.0.727: min 2
    QCOMPARE (deferredSignoffRetryCapForMode ("FT2", 10, 127, false, false, 99, 4, 3), 8);  // max 8
  }

  void weakBoostOptIn ()
  {
    // 1.0.437: weakBoost ON + partner <= soglia -> cap + bonus (clampato a 8)
    QCOMPARE (deferredSignoffRetryCapForMode ("FT8", 10, -18, false, false, 4, 4, 3, true, -15, 3), 6);
    QCOMPARE (deferredSignoffRetryCapForMode ("FT8", 10, -14, false, false, 4, 4, 3, true, -15, 3), 3);  // sopra soglia
    QCOMPARE (deferredSignoffRetryCapForMode ("FT8", 10, 127, false, false, 4, 4, 3, true, -15, 3), 3);  // SNR ignoto
    QCOMPARE (deferredSignoffRetryCapForMode ("FT2", 10, -20, false, false, 7, 4, 3, true, -15, 6), 8);  // clamp 8
  }

  void quickGiveUpStrongOnlyReduces ()
  {
    // 1.0.289: partner forte (SNR>0) -> cap ridotto a 4, mai alzato
    QCOMPARE (deferredSignoffRetryCapForMode ("FT2", 10, 5, false, true, 8, 4, 3), 4);
    QCOMPARE (deferredSignoffRetryCapForMode ("FT8", 10, 5, false, true, 4, 4, 2), 2);   // già sotto 4
    QCOMPARE (deferredSignoffRetryCapForMode ("FT2", 10, -5, false, true, 8, 4, 3), 8);  // partner debole: no
  }

  void legacyFallbackQsbAware ()
  {
    // Modi non-FTX: modeCap 3 + extra QSB (1.0.174) + conservative
    QCOMPARE (deferredSignoffRetryCapForMode ("Q65", 10), 3);
    QCOMPARE (deferredSignoffRetryCapForMode ("Q65", 10, -12), 4);          // -12 -> +1
    QCOMPARE (deferredSignoffRetryCapForMode ("Q65", 10, -18), 7);          // -18 -> +4
    QCOMPARE (deferredSignoffRetryCapForMode ("Q65", 10, -30), 7);          // clamp +4
    QCOMPARE (deferredSignoffRetryCapForMode ("Q65", 10, 127, true), 5);    // conservative +2
    QCOMPARE (deferredSignoffRetryCapForMode ("MSK144", 10, -18, true), 9); // 3+4+2
    QCOMPARE (deferredSignoffRetryCapForMode ("Q65", 10, 5, false, true), 3);  // strong give-up: min(3,4)
  }

  // ---- Step A2: regole advanceQsoState ----

  void txStepRemapQuickQso ()
  {
    auto r = remapRequestedTxStep (1, true, 0);
    QCOMPARE (r.txNum, 2);
    QVERIFY (r.reason == TxStepRemapReason::QuickQsoSkipTx1);
    // QuickQSO ha precedenza sul fallback Tx1-disabled (else-if originale)
    r = remapRequestedTxStep (1, true, 0b000001);
    QVERIFY (r.reason == TxStepRemapReason::QuickQsoSkipTx1);
    // Solo TX1 viene rimappato
    r = remapRequestedTxStep (3, true, 0);
    QCOMPARE (r.txNum, 3);
    QVERIFY (r.reason == TxStepRemapReason::None);
  }

  void freshAutoCqCallerCannotInheritRogerReportState ()
  {
    using decodium::seq::mayAdvanceRogerReportToRr73;

    // UX2QX case: a first AutoCQ decode R+08 must never jump to RR73,
    // even if old TX bookkeeping incorrectly looks like TX2/TX3.
    QVERIFY (!mayAdvanceRogerReportToRr73 (true, true, false));
    QVERIFY (!mayAdvanceRogerReportToRr73 (false, true, false));
    QVERIFY (!mayAdvanceRogerReportToRr73 (false, false, true));

    // Normal exchange: same partner already replied and received our report.
    QVERIFY (mayAdvanceRogerReportToRr73 (false, true, true));
  }

  void specialOperationWaitsForQsoFinalisation ()
  {
    QVERIFY (specialOperationTransitionRequiresDeferral (true, false));
    QVERIFY (specialOperationTransitionRequiresDeferral (false, true));
    QVERIFY (!specialOperationTransitionRequiresDeferral (false, false));
  }

  void txStepRemapTx1Disabled ()
  {
    // 1.0.379: Tx1 off + Tx2 on -> risposta parte da TX2
    auto r = remapRequestedTxStep (1, false, 0b000001);
    QCOMPARE (r.txNum, 2);
    QVERIFY (r.reason == TxStepRemapReason::Tx1DisabledFallback);
    // Tx1 off MA anche Tx2 off -> nessun fallback (comportamento originale)
    r = remapRequestedTxStep (1, false, 0b000011);
    QCOMPARE (r.txNum, 1);
    QVERIFY (r.reason == TxStepRemapReason::None);
    // Tutto abilitato -> invariato
    r = remapRequestedTxStep (1, false, 0);
    QCOMPARE (r.txNum, 1);
    QVERIFY (r.reason == TxStepRemapReason::None);
  }

  void txDisabledMaskBits ()
  {
    QVERIFY (isTxStepDisabledInMask (1, 0b000001));
    QVERIFY (isTxStepDisabledInMask (6, 0b100000));
    QVERIFY (!isTxStepDisabledInMask (2, 0b000001));
    QVERIFY (!isTxStepDisabledInMask (0, 0xFF));   // fuori range
    QVERIFY (!isTxStepDisabledInMask (7, 0xFF));
  }

  void qsoProgressMap ()
  {
    QCOMPARE (qsoProgressForTxStep (1), 2);  // REPLYING
    QCOMPARE (qsoProgressForTxStep (2), 3);  // REPORT
    QCOMPARE (qsoProgressForTxStep (3), 4);  // ROGER_REPORT
    QCOMPARE (qsoProgressForTxStep (4), 5);  // SIGNOFF
    QCOMPARE (qsoProgressForTxStep (5), 5);  // SIGNOFF
    QCOMPARE (qsoProgressForTxStep (6), 1);  // CALLING_CQ
    QCOMPARE (qsoProgressForTxStep (0), -1);
    QCOMPARE (qsoProgressForTxStep (7), -1);
  }

  // ---- Step A3: famiglia parsing token/messaggi ----

  void baseCallNormalization ()
  {
    using decodium::seq::normalizedBaseCall;
    QCOMPARE (normalizedBaseCall ("IU8LMC"), QString ("IU8LMC"));
    QCOMPARE (normalizedBaseCall ("iu8lmc/p"), QString ("IU8LMC"));
    QCOMPARE (normalizedBaseCall ("<IU8LMC>"), QString ("IU8LMC"));
  }

  void messageContainsCall ()
  {
    using decodium::seq::messageContainsCallToken;
    QVERIFY (messageContainsCallToken ("IK8OLM IU8LMC JN70", "IU8LMC", "IU8LMC"));
    QVERIFY (messageContainsCallToken ("IK8OLM IU8LMC/P -12", "IU8LMC/P", "IU8LMC"));
    QVERIFY (!messageContainsCallToken ("CQ IZ0ABC JN61", "IU8LMC", "IU8LMC"));
  }

  void signoffPayloadDetection ()
  {
    using decodium::seq::messageCarries73Payload;
    using decodium::seq::messageCarries73PayloadForCall;
    QVERIFY (messageCarries73Payload ("IK8OLM IU8LMC 73"));
    QVERIFY (messageCarries73Payload ("IK8OLM IU8LMC RR73"));
    QVERIFY (!messageCarries73Payload ("IK8OLM IU8LMC -15"));
    QVERIFY (!messageCarries73Payload ("CQ IU8LMC JN70"));
    QVERIFY (messageCarries73PayloadForCall ("IK8OLM IU8LMC RR73", "IK8OLM", "IK8OLM"));
    QVERIFY (!messageCarries73PayloadForCall ("IZ0ABC IW0XYZ RR73", "IK8OLM", "IK8OLM"));
  }

  void directedPeerExtraction ()
  {
    using decodium::seq::directedPeerTokenFromMessage;
    QCOMPARE (directedPeerTokenFromMessage ("IU8LMC IK8OLM -10", "IU8LMC", "IU8LMC"),
              QString ("IK8OLM"));
  }

  void fourLetterDirectedCq ()
  {
    using namespace decodium::seq;
    for (QString const& text : QStringList {"CQ YOTA K8Y FN20", "CQ TRAP KB2KBC FN20",
                                           "CQ CQDX IK1DQG JN44", "CQ VOTA 9H1SR",
                                           "CQ ABCD K1ABC FN42 ? a1", "cq abcd k1abc fn42"}) {
      for (QString const& mode : QStringList {"FT8", "FT4", "FT2"})
        QVERIFY2 (isFourLetterCq (mode, text), qPrintable (mode + ": " + text));
      auto const tokens = normalizedMessageTokens (text);
      QCOMPARE (decodedDxCallToken (text), tokens.at (2));
      QVERIFY (normalizedUsableCallToken (tokens.at (1)).isEmpty ());
      for (QString const& mode : QStringList {"FST4", "Q65"})
        QVERIFY (!isFourLetterCq (mode, text));
    }
    for (QString const& text : QStringList {"QRZ YOTA K8Y FN20", "CQ <YOTA> K8Y FN20",
                                           "CQ Y0TA K8Y FN20", "CQ YO-A K8Y FN20",
                                           "CQ YOTAX K8Y FN20", "CQ YOTA", "CQ YOTA FN20",
                                           "CQ YOTA <...> FN20", "CQ YOTA NOPE FN20",
                                           "CQ YOTA K8Y ZZ99", "CQ YOTA K8Y RR73",
                                           "CQ YOTA K8Y -08", "CQ YOTA K8Y FN20 extra"}) {
      for (QString const& mode : QStringList {"FT8", "FT4", "FT2"})
        QVERIFY2 (!isFourLetterCq (mode, text), qPrintable (mode + ": " + text));
    }
    QVERIFY (isDirectedCqModifierToken ("POTA"));
    QVERIFY (isDirectedCqModifierToken ("DX"));
    QVERIFY (!isDirectedCqModifierToken ("K8Y"));
  }

  void districtAndStateCallsignSuffixes ()
  {
    using namespace decodium::seq;
    // America250 uses the district and state as a suffix on a US call (issue 136).
    for (QString const& call : QStringList {"W1AW/0NE", "W1AW/0MN", "W1AW/0KS", "W1AW/0IA",
                                          "W1AW/0CO", "W1AW/1MA", "W1AW/1VT", "W1MA/1MA",
                                          "W1AW/7UT", "K1A/0NE", "W1AW/0", "1A/K1ABC"}) {
      QVERIFY2 (isStrictAmateurCallsignToken (call), qPrintable (call));
      QVERIFY2 (isPlausibleDecodedCallsignToken (call), qPrintable (call));
    }
    QVERIFY (isPlausibleDecodedCallsignToken ("<w1aw/0mn>"));
    QCOMPARE (Radio::base_callsign ("K1A/0NE"), QString ("K1A"));
    QCOMPARE (Radio::effective_prefix ("w1aw/1ma"), QString ("W1AW"));
    QCOMPARE (Radio::effective_prefix ("W1AW/7AZ"), QString ("W1AW"));
    QCOMPARE (Radio::effective_prefix ("W1AW/KH6"), QString ("KH6"));
    QCOMPARE (Radio::effective_prefix ("IT9JUI/7AZ"), QString ("7AZ"));
    QCOMPARE (decodedDxCallToken ("CQ W1AW/0NE"), QString ("W1AW/0NE"));
    QCOMPARE (decodedDxCallToken ("<K3RH> W1AW/0NE RRR"), QString ("W1AW/0NE"));

    for (QString const& call : QStringList {"0NE/W1AW", "1MA/W1AW", "W1AW/0Z4", "W1AW/1M",
                                          "W1AW/00", "W1AW/0NE/P", "ABCD/0NE", "W1AW/0ZZ",
                                          "W1AW/0MA", "W1AW/1NE", "IT9JUI/0NE"}) {
      QVERIFY2 (!isPlausibleDecodedCallsignToken (call), qPrintable (call));
    }
  }

  void uncommonAndPortableCallsignParsing ()
  {
    using decodium::seq::decodedDxCallToken;
    using decodium::seq::isPlausibleDecodedCallsignToken;

    QVERIFY (isPlausibleDecodedCallsignToken ("8B8FTDM"));
    QVERIFY (isPlausibleDecodedCallsignToken ("8D8DADA"));
    QVERIFY (isPlausibleDecodedCallsignToken ("8A3B"));
    QVERIFY (isPlausibleDecodedCallsignToken ("IZ1ABC/0"));
    QVERIFY (isPlausibleDecodedCallsignToken ("IZ1ABC/1"));
    QVERIFY (isPlausibleDecodedCallsignToken ("8A81JK/LH"));
    QVERIFY (isPlausibleDecodedCallsignToken ("8B81JB/LH"));
    QVERIFY (isPlausibleDecodedCallsignToken ("8A1AA/LH"));
    QVERIFY (isPlausibleDecodedCallsignToken ("8A1AAA/LH"));
    QVERIFY (!isPlausibleDecodedCallsignToken ("ABCDEF12"));

    // Nominativi NON STANDARD: piu' di sei caratteri, quindi il protocollo li
    // manda col tipo 4 e l'altro nominativo come hash. Segnalato in aria
    // l'11/9/2026: II8IHBC chiamava e le sue risposte sparivano.
    QVERIFY (isPlausibleDecodedCallsignToken ("II8IHBC"));
    QVERIFY (isPlausibleDecodedCallsignToken ("IQ8XYZW"));
    QVERIFY (isPlausibleDecodedCallsignToken ("PJ4/K1ABC"));

    // A word after the only digit. WSJT-X and JTDX logged these for weeks; here the row was
    // hidden and the contact never went past TX1.
    using decodium::seq::isSpecialEventStyleCallsignToken;
    for (QString const& call : QStringList {"II8IHBC", "AM3MERCE", "GB5KYLIE", "VI4ANZAC", "PC6REMOTE"}) {
      QVERIFY2 (isPlausibleDecodedCallsignToken (call), qPrintable (call));
      QVERIFY2 (isSpecialEventStyleCallsignToken (call), qPrintable (call));
    }
    // Random characters of a type 4 message, and telemetry.
    for (QString const& call : QStringList {"PB6RQAUTYA", "T2HWBHU/OOK", "TNX4MERCE", "AB1CDEFA"})
      QVERIFY2 (!isPlausibleDecodedCallsignToken (call), qPrintable (call));

    // --- Forma canonica del tipo 4 (nominativi non standard).
    //
    // Questi casi nascono da un difetto vero: "<IU8LMC> II8IHBC" veniva
    // scartato dal filtro semantico come messaggio monco, e l'operatore non
    // vedeva chi lo chiamava. La prima correzione fu INERTE perche' guardava i
    // token gia' normalizzati, dove normalizeCallToken() ha tolto le parentesi
    // angolari e un hash e' indistinguibile da un nominativo qualsiasi.
    // Il primo QVERIFY qui sotto fallisce con entrambe le versioni sbagliate.
    using decodium::seq::isNonStandardDirectedForm;
    using decodium::seq::isHashedCallToken;

    QVERIFY (isNonStandardDirectedForm ("<IU8LMC> II8IHBC"));
    QVERIFY (isNonStandardDirectedForm ("<IU8LMC> II8IHBC ?"));
    QVERIFY (isNonStandardDirectedForm ("II8IHBC <IU8LMC>"));
    QVERIFY (isNonStandardDirectedForm ("<W1ABC> PJ4/K1ABC"));

    // Non e' la forma canonica: c'e' un payload vero, oppure manca l'hash,
    // oppure l'hash e' il segnaposto non risolvibile.
    QVERIFY (!isNonStandardDirectedForm ("<IU8LMC> II8IHBC RR73"));
    QVERIFY (!isNonStandardDirectedForm ("IU8LMC II8IHBC"));
    QVERIFY (!isNonStandardDirectedForm ("<...> II8IHBC"));
    QVERIFY (!isNonStandardDirectedForm ("CQ II8IHBC"));
    QVERIFY (!isNonStandardDirectedForm ("II8IHBC"));
    QVERIFY (!isNonStandardDirectedForm (""));

    QVERIFY (isHashedCallToken ("<IU8LMC>"));
    QVERIFY (!isHashedCallToken ("<...>"));
    QVERIFY (!isHashedCallToken ("IU8LMC"));
    QVERIFY (!isHashedCallToken ("<>"));

    // I due nominativi del tipo 4: il destinatario sta fra le parentesi (gia'
    // risolto dal decoder), il mittente e' quello per esteso. Serve al
    // sequencer per capire che la chiamata e' per lui: senza, il messaggio
    // arrivava alla lista ma il contatto non si chiudeva.
    using decodium::seq::splitNonStandardDirected;
    QString dest, mitt;

    QVERIFY (splitNonStandardDirected ("<IU8LMC> II8IHBC", &dest, &mitt));
    QCOMPARE (dest, QString ("IU8LMC"));
    QCOMPARE (mitt, QString ("II8IHBC"));

    // Ordine invertito: il destinatario resta quello fra parentesi.
    QVERIFY (splitNonStandardDirected ("II8IHBC <IU8LMC>", &dest, &mitt));
    QCOMPARE (dest, QString ("IU8LMC"));
    QCOMPARE (mitt, QString ("II8IHBC"));

    // Col marcatore di bassa confidenza in coda vale lo stesso.
    QVERIFY (splitNonStandardDirected ("<IU8LMC> II8IHBC ?", &dest, &mitt));
    QCOMPARE (mitt, QString ("II8IHBC"));

    // Diretto a un altro: si estrae comunque, decide il chiamante.
    QVERIFY (splitNonStandardDirected ("<IK7YC> II8IHBC", &dest, &mitt));
    QCOMPARE (dest, QString ("IK7YC"));

    // Non e' tipo 4: niente da estrarre.
    QVERIFY (!splitNonStandardDirected ("IU8LMC II8IHBC -12", &dest, &mitt));
    QVERIFY (!splitNonStandardDirected ("<...> II8IHBC", &dest, &mitt));
    QVERIFY (!splitNonStandardDirected ("CQ II8IHBC", &dest, &mitt));

    // Prefisso di paese con cifra d'area davanti al nominativo: in aria il
    // 9/9/2026 il filtro semantico scartava come ghost il 3% delle
    // decodifiche, tutte di questa forma (IH9/IT9JUI 119 volte in 16 ore).
    QVERIFY (isPlausibleDecodedCallsignToken ("IH9/IT9JUI"));
    QVERIFY (isPlausibleDecodedCallsignToken ("SV8/F6BLP"));
    QVERIFY (isPlausibleDecodedCallsignToken ("P4/PE1AZX"));
    QVERIFY (isPlausibleDecodedCallsignToken ("IS0/IK2YCW"));
    QVERIFY (isPlausibleDecodedCallsignToken ("TA1/TF1OL"));
    QVERIFY (isPlausibleDecodedCallsignToken ("SV9/PD9VOG"));
    QVERIFY (isPlausibleDecodedCallsignToken ("EA1/PE5X"));
    QVERIFY (isPlausibleDecodedCallsignToken ("EA8/G6MXL"));
    QVERIFY (isPlausibleDecodedCallsignToken ("VP2E/K1ABC"));
    QVERIFY (isPlausibleDecodedCallsignToken ("IT9JUI/IH9"));
    // Le due meta' entrambe nominativo: vale la piu' lunga, come base_callsign.
    QVERIFY (isPlausibleDecodedCallsignToken ("F6BLP/SV8AB"));
    // Spazzatura con la barra: prefisso impossibile (0...), pezzi senza forma.
    QVERIFY (!isPlausibleDecodedCallsignToken ("0Z4/IT9JUI"));
    QVERIFY (!isPlausibleDecodedCallsignToken ("12345/IT9JUI"));
    QVERIFY (!isPlausibleDecodedCallsignToken ("ABCDE/IT9JUI"));

    QCOMPARE (decodedDxCallToken ("CQ 8B8FTDM OI33"), QString ("8B8FTDM"));
    QCOMPARE (decodedDxCallToken ("CQ 8D8DADA OI33"), QString ("8D8DADA"));
    QCOMPARE (decodedDxCallToken ("CQ 8A3B OI62"), QString ("8A3B"));
    QCOMPARE (decodedDxCallToken ("IU8LMC IZ1ABC/0 -10"), QString ("IZ1ABC/0"));
    QCOMPARE (decodedDxCallToken ("IU8LMC IZ1ABC/1 RR73"), QString ("IZ1ABC/1"));
    QCOMPARE (decodedDxCallToken ("BG5JGG RU6AGR RR73"), QString ("RU6AGR"));
    QCOMPARE (decodedDxCallToken ("IZ1JIZ VU33IN RR73"), QString ("VU33IN"));

    // If the station on the right is unknown, never display the left-hand
    // station as its DXCC identity.
    QVERIFY (decodedDxCallToken ("IU8LMC BADTOKEN RR73").isEmpty ());
    QVERIFY (decodedDxCallToken ("IU8LMC <...> -10").isEmpty ());
  }

  // ---- Step C: seam ISequencerSink + QsoSequencer (contratto) ----

  void sequencerStateDefaults ()
  {
    // La struct raggruppata (step B/B2/B3) parte con i default storici.
    decodium::seq::QsoSequencerState st;
    QCOMPARE (st.currentTx, 1);
    QCOMPARE (st.qsoProgress, 0);
    QCOMPARE (st.nTx73, 0);
    QCOMPARE (st.lastNtx, -1);
    QCOMPARE (st.reportReceived, QString ("-10"));
    QVERIFY (st.sendRR73);
    QVERIFY (!st.qsoLogged);
    QVERIFY (st.qsoFirstReplyOn.isNull());
    QVERIFY (!st.ft2DeferredLogPending);
  }

  void qsoLogTimePrefersFirstReply ()
  {
    decodium::seq::QsoSequencerState st;
    QDateTime const initiated {
        QDate(2026, 8, 10), QTime(12, 0, 0), QTimeZone::UTC};
    QDateTime const firstReply {
        QDate(2026, 8, 10), QTime(12, 7, 30), QTimeZone::UTC};

    st.qsoStartedOn = initiated;
    QCOMPARE(st.effectiveQsoLogTimeOnUtc(), initiated);

    st.qsoFirstReplyOn = firstReply;
    QCOMPARE(st.effectiveQsoLogTimeOnUtc(), firstReply);
  }

  void planAdvanceDecision ()
  {
    // step D: planAdvance replica la DECISIONE di advanceQsoState (remap +
    // QuickQSO-TX3-signoff + progress), composta dalle stesse primitive del
    // bridge → equivalente per costruzione. Copre tutti i rami.
    using decodium::seq::QsoSequencer;
    using R = decodium::seq::TxStepRemapReason;

    // Normale: TX2 -> progress REPORT(3)
    auto p = QsoSequencer::planAdvance (2, /*quick*/false, /*mask*/0);
    QCOMPARE (p.effectiveTxNum, 2); QVERIFY (p.remapReason == R::None);
    QVERIFY (!p.quickQsoTx3Signoff); QCOMPARE (p.progress, 3); QVERIFY (p.valid);

    // QuickQSO: TX1 -> remap TX2
    p = QsoSequencer::planAdvance (1, true, 0);
    QCOMPARE (p.effectiveTxNum, 2); QVERIFY (p.remapReason == R::QuickQsoSkipTx1);
    QVERIFY (!p.quickQsoTx3Signoff); QCOMPARE (p.progress, 3);

    // Tx1 disabilitato -> fallback TX2
    p = QsoSequencer::planAdvance (1, false, 0b000001);
    QCOMPARE (p.effectiveTxNum, 2); QVERIFY (p.remapReason == R::Tx1DisabledFallback);

    // QuickQSO TX3 -> SIGNOFF diretto (progress 5)
    p = QsoSequencer::planAdvance (3, true, 0);
    QCOMPARE (p.effectiveTxNum, 3); QVERIFY (p.quickQsoTx3Signoff);
    QCOMPARE (p.progress, 5); QVERIFY (p.valid);

    // TX3 senza QuickQSO -> ROGER_REPORT(4), NON signoff
    p = QsoSequencer::planAdvance (3, false, 0);
    QVERIFY (!p.quickQsoTx3Signoff); QCOMPARE (p.progress, 4);

    // TX4/TX5 -> SIGNOFF(5); TX6 -> CALLING_CQ(1)
    QCOMPARE (QsoSequencer::planAdvance (4, false, 0).progress, 5);
    QCOMPARE (QsoSequencer::planAdvance (5, false, 0).progress, 5);
    QCOMPARE (QsoSequencer::planAdvance (6, false, 0).progress, 1);

    // Step invalido -> valid=false
    p = QsoSequencer::planAdvance (7, false, 0);
    QVERIFY (!p.valid); QCOMPARE (p.progress, -1);
  }

  void sequencerSeamWiring ()
  {
    // Il seam è implementabile e QsoSequencer si costruisce su State& + Sink&.
    decodium::seq::QsoSequencerState st;
    FakeSink sink;
    decodium::seq::QsoSequencer seq (st, sink);

    QCOMPARE (&seq.state (), &st);
    QCOMPARE (&seq.sink (), static_cast<decodium::seq::ISequencerSink*> (&sink));

    // Un sink chiamato via interfaccia registra correttamente (harness step D).
    decodium::seq::ISequencerSink& s = sink;
    s.requestTransmit (2, "IK8OLM IU8LMC -05", 1500);
    s.diag ("test");
    s.scheduleCallback (250, 0);
    QCOMPARE (sink.txCount, 1);
    QCOMPARE (sink.lastTxNum, 2);
    QCOMPARE (sink.lastAudioFreq, 1500);
    QCOMPARE (sink.lastTxMessage, QString ("IK8OLM IU8LMC -05"));
    QCOMPARE (sink.diagCount, 1);
    QCOMPARE (sink.lastScheduleMs, 250);
  }

  // L'eco della propria trasmissione, decodificata dalla radio, contiene il
  // proprio nominativo ma e' DA noi: non deve valere come risposta.
  void ownTransmissionEchoIsSentByMe ()
  {
    using decodium::seq::messageIsSentByCall;
    QVERIFY (messageIsSentByCall ("IW8AOF IQ8DO -06", "IQ8DO", "IQ8DO"));
    QVERIFY (messageIsSentByCall ("IW8AOF IQ8DO R+24 TU", "IQ8DO", "IQ8DO"));
    QVERIFY (messageIsSentByCall ("IW8AOF IQ8DO RR73", "IQ8DO", "IQ8DO"));
    QVERIFY (messageIsSentByCall ("IW8AOF IQ8DO 73", "IQ8DO", "IQ8DO"));
    QVERIFY (messageIsSentByCall ("CQ IQ8DO JN71", "IQ8DO", "IQ8DO"));
    QVERIFY (messageIsSentByCall ("IW8AOF IQ8DO/P -06", "IQ8DO/P", "IQ8DO"));
  }

  // Quello che la controparte ci manda deve continuare a passare.
  void messagesAddressedToMeAreNotSentByMe ()
  {
    using decodium::seq::messageIsSentByCall;
    QVERIFY (!messageIsSentByCall ("IQ8DO IW8AOF JN70", "IQ8DO", "IQ8DO"));
    QVERIFY (!messageIsSentByCall ("IQ8DO IW8AOF -06", "IQ8DO", "IQ8DO"));
    QVERIFY (!messageIsSentByCall ("IQ8DO IW8AOF R-06", "IQ8DO", "IQ8DO"));
    QVERIFY (!messageIsSentByCall ("IQ8DO IW8AOF RR73", "IQ8DO", "IQ8DO"));
    QVERIFY (!messageIsSentByCall ("IQ8DO IW8AOF 73", "IQ8DO", "IQ8DO"));
    QVERIFY (!messageIsSentByCall ("IQ8DO/P IW8AOF RR73", "IQ8DO/P", "IQ8DO"));
    QVERIFY (!messageIsSentByCall ("<IQ8DO> II8IHBC", "IQ8DO", "IQ8DO"));
    QVERIFY (!messageIsSentByCall ("CQ IW8AOF JN70", "IQ8DO", "IQ8DO"));
    QVERIFY (!messageIsSentByCall ("IQ8DO", "IQ8DO", "IQ8DO"));
    QVERIFY (!messageIsSentByCall (QString {}, "IQ8DO", "IQ8DO"));
  }
};

void TestQsoSequencerRules::lateReplyOnlyFromTheStationBeingWorked ()
{
  using decodium::seq::lateReplyMayAdvance;
  QString const dx {"K1ABC"};
  for (int tx = 1; tx <= 5; ++tx)
    QVERIFY (lateReplyMayAdvance (true, false, tx, dx, QStringLiteral ("k1abc"), false));
  QVERIFY (!lateReplyMayAdvance (true, false, 6, dx, dx, false));   // calling CQ
  QVERIFY (!lateReplyMayAdvance (false, false, 3, dx, dx, false));  // halted
  QVERIFY (!lateReplyMayAdvance (true, true, 3, dx, dx, false));    // held by hand
  QVERIFY (!lateReplyMayAdvance (true, false, 3, dx, QStringLiteral ("W9XYZ"), false));
  QVERIFY (!lateReplyMayAdvance (true, false, 3, dx, dx, true));    // recognised, not read
  QVERIFY (!lateReplyMayAdvance (true, false, 3, QString {}, QString {}, false));
}

void TestQsoSequencerRules::rescuedDecodeNeverClosesTheQso ()
{
    // 26/10/2026, report from T77RN: QSOs were closed and logged on the strength
    // of low-confidence a-priori decodes. They can keep an exchange moving but
    // never end it.
    using decodium::seq::mayFeedRescuedDecodeToSequencer;
    QVERIFY (!mayFeedRescuedDecodeToSequencer (QStringLiteral ("T77RN M0PWL 73 ?")));
    QVERIFY (!mayFeedRescuedDecodeToSequencer (QStringLiteral ("T77RN M0PWL RR73 ?")));
    QVERIFY (!mayFeedRescuedDecodeToSequencer (QStringLiteral ("T77RN M0PWL RRR")));
    QVERIFY (!mayFeedRescuedDecodeToSequencer (QStringLiteral ("T77RN M0PWL R+05 TU ?")));
    QVERIFY (!mayFeedRescuedDecodeToSequencer (QStringLiteral ("T77RN M0PWL 73?")));
    QVERIFY (!mayFeedRescuedDecodeToSequencer (QStringLiteral ("T77RN RR73; W9XYZ <3Y0J> -10")));
    QVERIFY (!mayFeedRescuedDecodeToSequencer (QString ()));
    // the weak-partner cases the shortcut was made for stay allowed
    QVERIFY (mayFeedRescuedDecodeToSequencer (QStringLiteral ("T77RN M0PWL IN69 ?")));
    QVERIFY (mayFeedRescuedDecodeToSequencer (QStringLiteral ("T77RN M0PWL -05 ?")));
    QVERIFY (mayFeedRescuedDecodeToSequencer (QStringLiteral ("T77RN M0PWL R-09 ?")));
}

void TestQsoSequencerRules::ourRr73CountsAsSomethingSentToThePartner ()
{
    // 27/10/2026: LY5A answered our RR73 with RR73; the barrier saw no numeric report
    // in our last message and restarted the QSO at TX2 instead of sending 73 and logging.
    using decodium::seq::lastTxJustifiesSignoff;
    QVERIFY (lastTxJustifiesSignoff (QStringLiteral ("LY5A IU8LMC -03")));
    QVERIFY (lastTxJustifiesSignoff (QStringLiteral ("LY5A IU8LMC R-03")));
    QVERIFY (lastTxJustifiesSignoff (QStringLiteral ("LY5A IU8LMC RR73")));
    QVERIFY (lastTxJustifiesSignoff (QStringLiteral ("LY5A IU8LMC RRR")));
    QVERIFY (lastTxJustifiesSignoff (QStringLiteral ("LY5A IU8LMC 73")));
    // a grid or a CQ is not enough: the stale-closing protection stays
    QVERIFY (!lastTxJustifiesSignoff (QStringLiteral ("LY5A IU8LMC JN71")));
    QVERIFY (!lastTxJustifiesSignoff (QStringLiteral ("CQ IU8LMC JN71")));
    QVERIFY (!lastTxJustifiesSignoff (QString ()));
}

void TestQsoSequencerRules::courtesySignoffIsOneShotAndNeverFromAGuess ()
{
    // 27/10/2026: EA4HUK, RW0AR and T77RN's partners go on calling after the QSO is logged
    // because they did not hear our closing message.
    using decodium::seq::courtesySignoffDue;
    QVERIFY (courtesySignoffDue (QStringLiteral ("IU8LMC EA4HUK IN80"), 0, 2));
    QVERIFY (courtesySignoffDue (QStringLiteral ("IU8LMC EA4HUK R-07"), 1, 2));
    QVERIFY (courtesySignoffDue (QStringLiteral ("IU8LMC EA4HUK RR73"), 0, 2));
    // limit per window
    QVERIFY (!courtesySignoffDue (QStringLiteral ("IU8LMC EA4HUK IN80"), 2, 2));
    // the partner already closed
    QVERIFY (!courtesySignoffDue (QStringLiteral ("IU8LMC EA4HUK 73"), 0, 2));
    // a low-confidence decode is never a reason to key the transmitter
    QVERIFY (!courtesySignoffDue (QStringLiteral ("IU8LMC EA4HUK IN80 ?"), 0, 2));
    QVERIFY (!courtesySignoffDue (QStringLiteral ("IU8LMC EA4HUK R-07?"), 0, 2));
    // not directed at us / too short
    QVERIFY (!courtesySignoffDue (QStringLiteral ("CQ EA4HUK IN80"), 0, 2));
    QVERIFY (!courtesySignoffDue (QStringLiteral ("IU8LMC EA4HUK"), 0, 2));
    QVERIFY (!courtesySignoffDue (QString (), 0, 2));
}

void TestQsoSequencerRules::aWeakSignoffAfterOurRr73FreesTheSlot ()
{
    // 28/10/2026 (T77RN's pile-up): a low-confidence 73 after our RR73 left the slot repeating
    // RR73 x4 while callers waited.
    using decodium::seq::weakSignoffEndsRr73Repeats;
    QString const weak = QStringLiteral ("IU8LMC LZ1DD 73 ?");
    QVERIFY (weakSignoffEndsRr73Repeats (weak, 5, 4, 4, 1, true));
    QVERIFY (weakSignoffEndsRr73Repeats (QStringLiteral ("IU8LMC LZ1DD RR73?"), 4, 4, 4, 3, true));
    // the partner never acknowledged our report: nothing to free
    QVERIFY (!weakSignoffEndsRr73Repeats (weak, 5, 4, 4, 1, false));
    // RR73 not sent yet (or we are not at that step)
    QVERIFY (!weakSignoffEndsRr73Repeats (weak, 5, 4, 4, 0, true));
    QVERIFY (!weakSignoffEndsRr73Repeats (weak, 5, 3, 3, 2, true));
    QVERIFY (!weakSignoffEndsRr73Repeats (weak, 3, 4, 4, 2, true));
    // a clean 73 is the normal sequencer's business, a weak report is not a signoff
    QVERIFY (!weakSignoffEndsRr73Repeats (QStringLiteral ("IU8LMC LZ1DD 73"), 5, 4, 4, 1, true));
    QVERIFY (!weakSignoffEndsRr73Repeats (QStringLiteral ("IU8LMC LZ1DD R-05 ?"), 5, 4, 4, 1, true));
}

void TestQsoSequencerRules::ft4FinalSignoffTakesAtLeastTwoRr73 ()
{
    // 28/10/2026 (paul log): with the operator's FT4 cap at 1, the QSO was closed on the first RR73.
    using decodium::seq::deferredSignoffRetryCapForMode;
    QVERIFY (deferredSignoffRetryCapForMode (QStringLiteral ("FT4"), 1, 127, false, false, 4, 1, 3, false, -10, 0) >= 2);
    QVERIFY (deferredSignoffRetryCapForMode (QStringLiteral ("FT4"), 1, 127, false, false, 4, 4, 3, false, -10, 0) == 4);
    QVERIFY (deferredSignoffRetryCapForMode (QStringLiteral ("FT8"), 1, 127, false, false, 4, 4, 1, false, -10, 0) >= 2);
    QVERIFY (deferredSignoffRetryCapForMode (QStringLiteral ("FT2"), 1, 127, false, false, 1, 4, 3, false, -10, 0) >= 2);
}

QTEST_APPLESS_MAIN (TestQsoSequencerRules)
#include "test_qso_sequencer_rules.moc"
