#include <QtTest>

#include <QByteArray>
#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSink>
#include <QAudioSource>
#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMediaDevices>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QVariantList>
#include <QVariantMap>

#include <limits>
#include <cstring>
#include <random>

#include "controllers/FT2LinkQmlAdapter.hpp"
#include "lib/ft2link/FT2LinkAppModel.hpp"
#include "lib/ft2link/FT2LinkFrame.hpp"
#include "lib/ft2link/FT2LinkWaveform.hpp"
#include "lib/ft2link/FT2LinkWeakAudio.hpp"

namespace
{
QByteArray frameBytes (decodium::ft2link::Frame const& frame)
{
  std::vector<std::uint8_t> const wire =
      decodium::ft2link::serializeFrame (frame);
  return QByteArray (
      reinterpret_cast<char const*> (wire.data ()),
      static_cast<int> (wire.size ()));
}

QVector<short> pcmFromSamples (QVector<float> const& samples, int stride = 1)
{
  QVector<short> out;
  if (stride < 1)
    {
      stride = 1;
    }
  out.reserve (samples.size () / stride + 1);
  for (qsizetype i = 0; i < samples.size (); i += stride)
    {
      int const value = qBound (-32768, qRound (samples[i] * 30000.0f), 32767);
      out.push_back (static_cast<short> (value));
  }
  return out;
}

bool ingestWideSamples (FT2LinkQmlAdapter& receiver,
                        QVector<float> const& samples,
                        QString const& remoteCall,
                        quint64 nowMs)
{
  if (receiver.ingestRxSamples (pcmFromSamples (samples, 4), remoteCall, nowMs))
    {
      return true;
    }
  QVector<short> trailingSilence;
  trailingSilence.fill (0, 32000);
  return receiver.ingestRxSamples (trailingSilence, remoteCall, nowMs + 3000u);
}

bool ingestWideWave (FT2LinkQmlAdapter& receiver,
                     std::vector<float> const& wave,
                     QString const& remoteCall,
                     quint64 nowMs)
{
  QVector<float> samples;
  samples.reserve (static_cast<qsizetype> (wave.size ()));
  for (float sample : wave)
    {
      samples.push_back (sample);
    }
  return ingestWideSamples (receiver, samples, remoteCall, nowMs);
}

QString hexUtf8 (QString const& text)
{
  return QString::fromLatin1 (text.toUtf8 ().toHex ());
}

QString sha256Hex (QByteArray const& bytes)
{
  return QString::fromLatin1 (
      QCryptographicHash::hash (bytes, QCryptographicHash::Sha256).toHex ());
}

bool waitForSignal (QSignalSpy& spy, int timeoutMs = 10000)
{
  return !spy.isEmpty () || spy.wait (timeoutMs);
}

bool takeRadioRequest (QSignalSpy& spy,
                       QVector<float>* samples,
                       QVariantMap* plan = nullptr,
                       QString* display = nullptr,
                       int timeoutMs = 10000)
{
  if (!waitForSignal (spy, timeoutMs))
    {
      return false;
    }
  QList<QVariant> const request = spy.takeFirst ();
  if (request.size () < 3)
    {
      return false;
    }
  if (display)
    {
      *display = request[0].toString ();
    }
  if (samples)
    {
      *samples = request[1].value<QVector<float>> ();
      if (samples->isEmpty ())
        {
          return false;
        }
    }
  if (plan)
    {
      *plan = request[2].toMap ();
    }
  return true;
}

bool deliverRadioRequest (QSignalSpy& spy,
                          FT2LinkQmlAdapter& receiver,
                          quint64 nowMs,
                          QVariantMap* plan = nullptr,
                          int timeoutMs = 10000)
{
  QVector<float> samples;
  QVariantMap localPlan;
  QVariantMap* effectivePlan = plan ? plan : &localPlan;
  if (!takeRadioRequest (spy, &samples, effectivePlan, nullptr, timeoutMs))
    {
      return false;
    }
  QString const profile = effectivePlan->value (
      QStringLiteral ("profileName")).toString ();
  bool const wide = profile == QStringLiteral ("W2300")
      || profile == QStringLiteral ("W500");
  if (wide)
    {
      return ingestWideSamples (receiver, samples, QString {}, nowMs);
    }
  return receiver.ingestRxSamples (pcmFromSamples (samples, 4),
                                   QString {}, nowMs);
}

bool containsMessage (FT2LinkQmlAdapter const& adapter,
                      quint16 sessionId,
                      QString const& direction,
                      QString const& text,
                      QString const& delivery = QString {})
{
  for (QVariant const& value : adapter.messages (sessionId))
    {
      QVariantMap const message = value.toMap ();
      if (message.value (QStringLiteral ("directionName")).toString ()
              != direction
          || message.value (QStringLiteral ("text")).toString () != text)
        {
          continue;
        }
      if (!delivery.isEmpty ()
          && message.value (QStringLiteral ("deliveryName")).toString ()
                 != delivery)
        {
          continue;
        }
      return true;
    }
  return false;
}

bool containsChatLog (FT2LinkQmlAdapter const& adapter,
                      quint16 sessionId,
                      QString const& direction,
                      QString const& text,
                      QString const& delivery = QString {})
{
  for (QVariant const& value : adapter.chatLog (sessionId))
    {
      QVariantMap const message = value.toMap ();
      if (message.value (QStringLiteral ("directionName")).toString ()
              != direction
          || message.value (QStringLiteral ("text")).toString () != text)
        {
          continue;
        }
      if (!delivery.isEmpty ()
          && message.value (QStringLiteral ("deliveryName")).toString ()
                 != delivery)
        {
          continue;
        }
      return true;
    }
  return false;
}

QVariantMap findRecord (QVariantList const& records,
                        QString const& key,
                        QString const& value)
{
  for (QVariant const& item : records)
    {
      QVariantMap const record = item.toMap ();
      if (record.value (key).toString () == value)
        {
          return record;
        }
    }
  return {};
}

int countRecords (QVariantList const& records,
                  QString const& key,
                  QString const& value)
{
  int count = 0;
  for (QVariant const& item : records)
    {
      QVariantMap const record = item.toMap ();
      if (record.value (key).toString () == value)
        {
          ++count;
        }
    }
  return count;
}

}

// The sanitizer build is many times slower: exchanges that follow the real
// clock (ACK timers, paced audio) cannot keep up there.
static bool slowBuild () { return qEnvironmentVariableIntValue ("DECODIUM_TEST_TIME_SCALE") > 1; }
#define SKIP_IF_SLOW() do { if (slowBuild ()) QSKIP ("needs real-time speed"); } while (false)

class TestFt2LinkQmlAdapter
  : public QObject
{
  Q_OBJECT

  static quint16 connectWideSession (FT2LinkQmlAdapter& caller,
                            QString const& remoteCall,
                            QString const& remoteGrid,
                            quint64 nowMs)
{
  caller.observeStation (
      remoteCall, remoteGrid, "", true, true, true, true, true, 2, 0, nowMs);

  QByteArray const hello = caller.startSessionHelloBytes (remoteCall, nowMs + 1u);
  if (hello.isEmpty ())
    {
      return 0u;
    }

  FT2LinkQmlAdapter answerer;
  answerer.setLocalStation (remoteCall, remoteGrid, "");
  answerer.setLocalCapabilities (true, true, true, true, 2, 0);
  auto legacy = answerer.m_model.localCapabilities ();
  legacy.supportsAdaptiveBurst = false;
  answerer.m_model.setLocalCapabilities (legacy);
  QByteArray const ack =
      answerer.answerHelloBytes ("IU8LMC", hello, nowMs + 2u);
  if (ack.isEmpty () || !caller.receiveHelloAckBytes (ack, nowMs + 3u))
    {
      return 0u;
    }

  return caller.activeSessionId ();
  }

private Q_SLOTS:
  void initTestCase ()
  {
    if (slowBuild ())
      qputenv ("DECODIUM_FT2LINK_W2300_MAX_DECODE_MS", "60000");
  }

  void decodeWorkerStopsCleanlyOnAdapterDestruction ()
  {
    {
      FT2LinkQmlAdapter adapter;
      adapter.startDecodeWorker ();

      QVector<short> samples;
      samples.reserve (48000);
      for (int i = 0; i < 48000; ++i)
        {
          samples.push_back ((i % 2) == 0 ? 24000 : -24000);
        }

      for (int i = 0; i < 6; ++i)
        {
          QVERIFY (adapter.ingestRxSamples (
              samples, QString {}, static_cast<quint64> (1000 + i * 250)));
        }
    }

    QVERIFY (true);
  }

  void qmlChatSendUsesRadioPath ()
  {
    QFile qml {
      QStringLiteral (DECODIUM_SOURCE_DIR "/qml/panels/FT2LinkPanel.qml")};
    QVERIFY2 (qml.open (QIODevice::ReadOnly | QIODevice::Text),
              qPrintable (qml.errorString ()));
    QString const source = QString::fromUtf8 (qml.readAll ());

    int const sendIndex = source.indexOf (
        QStringLiteral ("function sendChatText()"));
    QVERIFY (sendIndex >= 0);
    int const nextFunctionIndex = source.indexOf (
        QStringLiteral ("\n    function "), sendIndex + 1);
    QString const sendBody = source.mid (
        sendIndex,
        nextFunctionIndex > sendIndex ? nextFunctionIndex - sendIndex : -1);

    QVERIFY (sendBody.contains (
        QStringLiteral ("transmitPreparedRadioTxAudio")));
    QVERIFY (!sendBody.contains (
        QStringLiteral ("transmitTextLocalAudio")));
    QVERIFY (sendBody.contains (
        QStringLiteral ("ft2Link.setRadioTxArmed(true)")));
    QVERIFY (!sendBody.contains (
        QStringLiteral ("ft2Link.setRadioTxArmed(true)\n            return false")));
    QVERIFY (source.contains (
        QStringLiteral ("required property var modelData")));
    QVERIFY (source.contains (
        QStringLiteral ("readonly property string directionLabel")));
    QVERIFY (source.contains (
        QStringLiteral ("readonly property string peerLabel")));
    QVERIFY (source.contains (
        QStringLiteral ("width: messageList.width")));
    QVERIFY (source.contains (
        QStringLiteral ("root.toolPageIndex === 4")));
    QVERIFY (source.contains (
        QStringLiteral ("? root.broadcasts : root.selectedMessages")));
    QVERIFY (source.contains (
        QStringLiteral ("No broadcast messages")));
    QVERIFY (source.contains (
        QStringLiteral ("function broadcastTxPending()")));
    QVERIFY (source.contains (
        QStringLiteral ("return sendBroadcastText()")));
    QVERIFY (source.contains (
        QStringLiteral ("({ text: text })")));
    QVERIFY (source.contains (
        QStringLiteral ("slotSnifferAction === \"BCAST\"")));
    QVERIFY (source.contains (
        QStringLiteral ("sendBroadcastTextNow(String(payload && payload.text || \"\"))")));
    QVERIFY (source.contains (
        QStringLiteral ("function fileTxPending()")));
    QVERIFY (source.contains (
        QStringLiteral ("return sendFileText()")));
    QVERIFY (source.contains (
        QStringLiteral ("reason !== \"session unavailable\"")));
    QVERIFY (source.contains (
        QStringLiteral ("if (key === \"FILE\")")));
    QVERIFY (source.contains (
        QStringLiteral ("sendFileTextNow(payload)")));
    QVERIFY (source.contains (
        QStringLiteral ("applicationRadioTxReady")));
  }

  void qmlConnectKeepsOnePersistentQueuedRequest ()
  {
    QFile qml {
      QStringLiteral (DECODIUM_SOURCE_DIR "/qml/panels/FT2LinkPanel.qml")};
    QVERIFY2 (qml.open (QIODevice::ReadOnly | QIODevice::Text),
              qPrintable (qml.errorString ()));
    QString const source = QString::fromUtf8 (qml.readAll ());

    int const connectIndex = source.indexOf (
        QStringLiteral ("function connectStationRadio(call)"));
    int const connectEnd = source.indexOf (
        QStringLiteral ("\n    function "), connectIndex + 1);
    QVERIFY (connectIndex >= 0);
    QString const connectBody = source.mid (
        connectIndex, connectEnd - connectIndex);
    QVERIFY (connectBody.contains (
        QStringLiteral ("pendingConnectCall = wanted")));
    QVERIFY (connectBody.contains (
        QStringLiteral ("if (!accepted)")));
    QVERIFY (connectBody.contains (
        QStringLiteral ("!stationConnectEnabled(wanted)")));

    int const continueIndex = source.indexOf (
        QStringLiteral ("function continueSlotSniffer()"));
    int const continueEnd = source.indexOf (
        QStringLiteral ("\n    function "), continueIndex + 1);
    QVERIFY (continueIndex >= 0);
    QString const continueBody = source.mid (
        continueIndex, continueEnd - continueIndex);
    QVERIFY (continueBody.contains (
        QStringLiteral ("slotSnifferAction === \"CONNECT\"")));
    QVERIFY (continueBody.contains (
        QStringLiteral ("slotSnifferAction === \"BCAST\"")));
    QVERIFY (continueBody.contains (
        QStringLiteral ("slotSnifferAction === \"FILE\"")));

    int const dispatchIndex = source.indexOf (
        QStringLiteral ("function dispatchSlotSnifferAction(action, payload)"));
    int const dispatchEnd = source.indexOf (
        QStringLiteral ("\n    function "), dispatchIndex + 1);
    QVERIFY (dispatchIndex >= 0);
    QString const dispatchBody = source.mid (
        dispatchIndex, dispatchEnd - dispatchIndex);
    int const connectBranch = dispatchBody.indexOf (
        QStringLiteral ("if (key === \"CONNECT\")"));
    int const broadcastBranch = dispatchBody.indexOf (
        QStringLiteral ("if (key === \"BCAST\")"), connectBranch);
    QVERIFY (connectBranch >= 0);
    QVERIFY (broadcastBranch > connectBranch);
    QVERIFY (!dispatchBody.mid (
        connectBranch, broadcastBranch - connectBranch).contains (
            QStringLiteral ("armStrictNextTx()")));
  }

  void adapterExposesStationsSessionsAndMessages ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter caller;
    FT2LinkQmlAdapter answerer;

    QSignalSpy stationSpy {&caller, &FT2LinkQmlAdapter::stationCountChanged};
    QSignalSpy sessionSpy {&caller, &FT2LinkQmlAdapter::sessionCountChanged};
    QSignalSpy messageSpy {&caller, &FT2LinkQmlAdapter::messagesChanged};
    QSignalSpy transportSpy {&caller, &FT2LinkQmlAdapter::transportStateChanged};
    QSignalSpy metricsSpy {&caller, &FT2LinkQmlAdapter::transportMetricsChanged};
    QSignalSpy radioArmSpy {&caller, &FT2LinkQmlAdapter::radioTxArmedChanged};
    QSignalSpy radioPlanSpy {&caller, &FT2LinkQmlAdapter::radioTxPlanChanged};
    QSignalSpy radioRequestSpy {&caller, &FT2LinkQmlAdapter::radioTxAudioRequested};

    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    answerer.setLocalStation ("K1ABC", "FN42", "Ann");
    answerer.setLocalCapabilities (true, true, true, true, 2, 1);
    auto legacy = answerer.m_model.localCapabilities ();
    legacy.supportsAdaptiveBurst = false;
    answerer.m_model.setLocalCapabilities (legacy);

    QVERIFY (caller.observeStation (
        "k1abc", "fn42", "Ann", true, true, true, true, true, 2, 1, 1000));
    QVERIFY (caller.setContactTag (QStringLiteral ("K1ABC"),
                                   QStringLiteral ("friend"),
                                   1100));
    QCOMPARE (caller.stationCount (), 1);
    QCOMPARE (stationSpy.size (), 1);

    QVariantList stations = caller.activeStations (1200, 1000, true);
    QCOMPARE (stations.size (), 1);
    QVariantMap station = stations[0].toMap ();
    QCOMPARE (station.value ("call").toString (), QStringLiteral ("K1ABC"));
    QCOMPARE (station.value ("locator").toString (), QStringLiteral ("FN42"));
    QCOMPARE (station.value ("tag").toString (), QStringLiteral ("FRIEND"));
    QVERIFY (station.value ("cq").toBool ());

    QByteArray const hello = caller.startSessionHelloBytes ("K1ABC", 1300);
    QVERIFY (!hello.isEmpty ());
    QVERIFY (caller.lastError ().isEmpty ());
    QCOMPARE (caller.sessionCount (), 1);
    QCOMPARE (sessionSpy.size (), 1);
    quint16 const sessionId = caller.activeSessionId ();
    QVERIFY (sessionId != 0);

    QVariantMap calling = caller.sessionInfo (sessionId);
    QCOMPARE (calling.value ("stateName").toString (), QStringLiteral ("Calling"));
    QCOMPARE (calling.value ("remoteCall").toString (), QStringLiteral ("K1ABC"));
    QVariantMap const callingCapabilities =
        calling.value ("capabilities").toMap ();
    QVERIFY (callingCapabilities.value ("beaconSummary").toString ().contains (
        QStringLiteral ("W2300")));
    QVERIFY (callingCapabilities.value ("beaconSummary").toString ().contains (
        QStringLiteral ("ULTRA")));
    QVERIFY (calling.value ("capabilitySummary").toString ().contains (
        QStringLiteral ("W500")));

    QByteArray const helloAck = answerer.answerHelloBytes ("IU8LMC", hello, 1400);
    QVERIFY (!helloAck.isEmpty ());
    QVERIFY (answerer.lastError ().isEmpty ());
    QCOMPARE (answerer.sessionCount (), 1);
    QCOMPARE (answerer.sessionInfo (sessionId).value ("stateName").toString (),
              QStringLiteral ("Connected"));
    QCOMPARE (answerer.sessionInfo (sessionId).value ("profileName").toString (),
              QStringLiteral ("W2300"));

    QVERIFY (caller.receiveHelloAckBytes (helloAck, 1500));
    QVariantMap connected = caller.sessionInfo (sessionId);
    QCOMPARE (connected.value ("stateName").toString (), QStringLiteral ("Connected"));
    QCOMPARE (connected.value ("profileName").toString (), QStringLiteral ("W2300"));
    QCOMPARE (connected.value ("w2300RateMode").toInt (), 1);

    QVERIFY (caller.queueOutgoingText (sessionId, "Ciao via QML adapter", 1600));
    QVERIFY (caller.appendIncomingText (sessionId, "Ricevuto", 1700));
    QCOMPARE (messageSpy.size (), 2);

    QCOMPARE (caller.qsoLogCount (), 1);
    QCOMPARE (caller.contactCount (), 1);
    QVariantMap qso = caller.qsoLog ().first ().toMap ();
    QCOMPARE (qso.value ("remoteCall").toString (), QStringLiteral ("K1ABC"));
    QCOMPARE (qso.value ("profileName").toString (), QStringLiteral ("W2300"));
    QVERIFY (qso.value ("messageCount").toInt () >= 2);
    QVariantMap contact = caller.contactHistory ().first ().toMap ();
    QCOMPARE (contact.value ("call").toString (), QStringLiteral ("K1ABC"));
    QCOMPARE (contact.value ("tag").toString (), QStringLiteral ("FRIEND"));
    QVERIFY (contact.value ("qsoCount").toInt () >= 1);
    QVERIFY (caller.setContactDetails (QStringLiteral ("K1ABC"),
                                       QStringLiteral ("fn42"),
                                       QStringLiteral ("Ann"),
                                       QStringLiteral ("friend"),
                                       QStringLiteral ("Primary path"),
                                       1750));
    contact = caller.contactHistory ().first ().toMap ();
    QCOMPARE (contact.value ("locator").toString (), QStringLiteral ("FN42"));
    QCOMPARE (contact.value ("name").toString (), QStringLiteral ("Ann"));
    QCOMPARE (contact.value ("tag").toString (), QStringLiteral ("FRIEND"));
    QCOMPARE (contact.value ("comment").toString (),
              QStringLiteral ("Primary path"));
    QVERIFY (caller.qslCard (sessionId).contains (QStringLiteral ("K1ABC")));
    QString const adif = caller.adifRecord (sessionId);
    QVERIFY (adif.contains (QStringLiteral ("<CALL:5>K1ABC")));
    QVERIFY (adif.contains (QStringLiteral ("<MODE:4>MFSK")));
    QVERIFY (adif.contains (QStringLiteral ("<SUBMODE:3>FT2")));
    QVERIFY (adif.contains (QStringLiteral ("<APP_DECODIUM_MODE:8>FT2-LINK")));
    QVERIFY (adif.contains (QStringLiteral ("<APP_DECODIUM_PROFILE:5>W2300")));
    QVERIFY (adif.endsWith (QStringLiteral ("<EOR>")));
    QVERIFY (caller.adifLog ().contains (adif));

    QVariantList messages = caller.messages (sessionId);
    QCOMPARE (messages.size (), 2);
    QCOMPARE (messages[0].toMap ().value ("directionName").toString (),
              QStringLiteral ("Outgoing"));
    QCOMPARE (messages[0].toMap ().value ("deliveryName").toString (),
              QStringLiteral ("Pending"));
    QCOMPARE (messages[1].toMap ().value ("directionName").toString (),
              QStringLiteral ("Incoming"));
    QCOMPARE (messages[1].toMap ().value ("deliveryName").toString (),
              QStringLiteral ("Received"));

    QVERIFY (caller.transmitTextLocalAudio (
        sessionId, "RF local payload", 1800, true, false, false));
    QVERIFY (!caller.transportBusy ());
    QCOMPARE (caller.transportState (), QStringLiteral ("Delivered"));
    QVERIFY (transportSpy.size () >= 2);
    QCOMPARE (metricsSpy.size (), 1);

    QVariantMap metrics = caller.lastTransportMetrics ();
    QVERIFY (metrics.value ("complete").toBool ());
    QVERIFY (!metrics.value ("failed").toBool ());
    QCOMPARE (metrics.value ("profileName").toString (), QStringLiteral ("W2300"));
    QVERIFY (metrics.value ("payloadBytes").toULongLong () > 0);
    QVERIFY (metrics.value ("burstCount").toULongLong () > 0);
    QVERIFY (metrics.value ("effectivePayloadBps").toDouble () > 0.0);

    caller.setRadioTxArmed (true);
    QVERIFY (caller.radioTxArmed ());
    QCOMPARE (radioArmSpy.size (), 1);
    QVERIFY (caller.prepareRadioTxAudio (sessionId, "RF radio plan", 1900));
    QCOMPARE (radioPlanSpy.size (), 2);

    QVariantMap radioPlan = caller.lastRadioTxPlan ();
    QVERIFY (radioPlan.value ("ok").toBool ());
    QVERIFY (radioPlan.value ("armed").toBool ());
    QCOMPARE (radioPlan.value ("profileName").toString (), QStringLiteral ("W2300"));
    QCOMPARE (radioPlan.value ("sampleRate").toDouble (), 48000.0);
    QVERIFY (radioPlan.value ("sampleCount").toULongLong () > 0);
    QVERIFY (radioPlan.value ("burstCount").toULongLong () > 0);
    QVERIFY (radioPlan.value ("audioSeconds").toDouble () > 0.0);

    messages = caller.messages (sessionId);
    QCOMPARE (messages.size (), 3);
    QCOMPARE (messages[2].toMap ().value ("directionName").toString (),
              QStringLiteral ("Outgoing"));
    QCOMPARE (messages[2].toMap ().value ("deliveryName").toString (),
              QStringLiteral ("Delivered"));

    caller.setRadioTxArmed (true);
    QVERIFY (caller.radioTxArmed ());
    QVERIFY (caller.transmitPreparedRadioTxAudio (sessionId, "RF live request", 2000));
    QCOMPARE (radioRequestSpy.size (), 1);
    QVERIFY (!caller.radioTxArmed ());
    QVERIFY (radioArmSpy.size () >= 2);
    QVERIFY (radioPlanSpy.size () >= 4);

    QList<QVariant> const request = radioRequestSpy.takeFirst ();
    QCOMPARE (request[0].toString (), QStringLiteral ("FT2-Link RF live request"));
    QVector<float> requestSamples = request[1].value<QVector<float>> ();
    QVariantMap requestPlan = request[2].toMap ();
    QVERIFY (!requestSamples.isEmpty ());
    QVERIFY (requestPlan.value ("armed").toBool ());
    QCOMPARE (requestPlan.value ("profileName").toString (), QStringLiteral ("W2300"));
    caller.notifyRadioTxFinished ();

    messages = caller.messages (sessionId);
    QCOMPARE (messages.size (), 4);
    QCOMPARE (messages[3].toMap ().value ("directionName").toString (),
              QStringLiteral ("Outgoing"));
    QCOMPARE (messages[3].toMap ().value ("deliveryName").toString (),
              QStringLiteral ("Pending"));

    decodium::ft2link::Frame ack =
        decodium::ft2link::makeAckFrame (
            decodium::ft2link::Profile::Wide2300,
            sessionId,
            0u,
            0x0001u);
    QVERIFY (caller.ingestRadioFrameBytes (
        frameBytes (ack), "K1ABC", 2100, false));
    messages = caller.messages (sessionId);
    QCOMPARE (messages.size (), 4);
    QCOMPARE (messages[3].toMap ().value ("deliveryName").toString (),
              QStringLiteral ("Delivered"));
    QCOMPARE (caller.transportState (), QStringLiteral ("Delivered"));

    decodium::ft2link::Frame data;
    data.type = decodium::ft2link::FrameType::Data;
    data.profile = decodium::ft2link::Profile::Wide2300;
    data.sessionId = sessionId;
    data.sequence = 0u;
    data.flags = decodium::ft2link::FlagEndOfMessage;
    QByteArray const inboundPayload = QByteArrayLiteral ("RX radio payload");
    data.payload.assign (
        inboundPayload.begin (),
        inboundPayload.end ());

    QVERIFY (caller.ingestRadioFrameBytes (
        frameBytes (data), "K1ABC", 200000, true));
    QCOMPARE (radioRequestSpy.size (), 1);
    QList<QVariant> const ackRequest = radioRequestSpy.takeFirst ();
    QCOMPARE (ackRequest[0].toString (), QStringLiteral ("FT2-Link ACK"));
    QVector<float> ackSamples = ackRequest[1].value<QVector<float>> ();
    QVariantMap ackPlan = ackRequest[2].toMap ();
    QVERIFY (!ackSamples.isEmpty ());
    QVERIFY (ackPlan.value ("autoAck").toBool ());
    QCOMPARE (ackPlan.value ("kind").toString (), QStringLiteral ("ACK"));
    QCOMPARE (ackPlan.value ("profileName").toString (), QStringLiteral ("W2300"));
    QCOMPARE (ackPlan.value ("ackBase").toUInt (), 1u);
    caller.notifyRadioTxFinished ();

    messages = caller.messages (sessionId);
    QCOMPARE (messages.size (), 5);
    QCOMPARE (messages[4].toMap ().value ("directionName").toString (),
              QStringLiteral ("Incoming"));
    QCOMPARE (messages[4].toMap ().value ("deliveryName").toString (),
              QStringLiteral ("Received"));
    QCOMPARE (messages[4].toMap ().value ("text").toString (),
              QStringLiteral ("RX radio payload"));

    QVERIFY (caller.ingestRadioFrameBytes (
        frameBytes (data), "K1ABC", 202500, true));
    QCOMPARE (radioRequestSpy.size (), 1);
    messages = caller.messages (sessionId);
    QCOMPARE (messages.size (), 5);

    decodium::ft2link::Frame audioData = data;
    audioData.payload.clear ();
    QByteArray const audioPayload = QByteArrayLiteral ("RX audio decoded");
    audioData.payload.assign (audioPayload.begin (), audioPayload.end ());
    std::string waveformError;
    decodium::ft2link::W2300WaveformConfig audioConfig;
    audioConfig.sampleRate = 48000.0;
    std::vector<float> const audioWave =
        decodium::ft2link::generateW2300FrameWaveform (
            audioData,
            audioConfig,
            &waveformError);
    QVERIFY2 (!audioWave.empty (), waveformError.c_str ());
    QVERIFY (ingestWideWave (caller, audioWave, "K1ABC", 206000));
    QTRY_VERIFY_WITH_TIMEOUT (radioRequestSpy.size () >= 2, 3000);
    radioRequestSpy.clear ();
    messages = caller.messages (sessionId);
    QCOMPARE (messages.size (), 6);
    QCOMPARE (messages[5].toMap ().value ("directionName").toString (),
              QStringLiteral ("Incoming"));
    QCOMPARE (messages[5].toMap ().value ("text").toString (),
              QStringLiteral ("RX audio decoded"));
  }

  void adapterReportsErrorsForUnknownSessions ()
  {
    FT2LinkQmlAdapter adapter;
    QSignalSpy errorSpy {&adapter, &FT2LinkQmlAdapter::lastErrorChanged};

    QVERIFY (!adapter.queueOutgoingText (0x9999u, "missing", 1000));
    QVERIFY (adapter.lastError ().contains ("unknown session"));
    QCOMPARE (errorSpy.size (), 1);
    QVERIFY (adapter.messages (0x9999u).isEmpty ());
    QVERIFY (adapter.sessionInfo (0x9999u).isEmpty ());
  }

  void closeSessionUpdatesStateAndBlocksFurtherMessages ()
  {
    FT2LinkQmlAdapter caller;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    quint16 const sessionId =
        connectWideSession (caller, "K1ABC", "FN42", 1000);
    QVERIFY (sessionId != 0u);

    QSignalSpy sessionsSpy {&caller, &FT2LinkQmlAdapter::sessionsChanged};
    QSignalSpy qsoSpy {&caller, &FT2LinkQmlAdapter::qsoLogChanged};
    QVERIFY (caller.closeSession (sessionId, 2000));
    QVERIFY (sessionsSpy.size () >= 1);
    QVERIFY (qsoSpy.size () >= 1);

    QVariantMap const closed = caller.sessionInfo (sessionId);
    QCOMPARE (closed.value ("stateName").toString (), QStringLiteral ("Closed"));
    QCOMPARE (caller.qsoLog ().first ().toMap ().value ("state").toString (),
              QStringLiteral ("Closed"));
    QVERIFY (!caller.queueOutgoingText (sessionId, "after close", 2100));
    QVERIFY (caller.lastError ().contains ("connected session"));
    QVERIFY (!caller.appendIncomingText (sessionId, "after close", 2200));
    QVERIFY (caller.lastError ().contains ("connected session"));
    QVERIFY (!caller.prepareRadioTxAudio (sessionId, "after close", 2300));
    QVERIFY (caller.lastError ().contains ("connected session"));
  }

  void cannedMessagesExpandOperatorAndSessionTags ()
  {
    FT2LinkQmlAdapter caller;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    caller.setLocalOperatorProfile (
        "Napoli", "salvo@example.test", "Radio and EmComm",
        "IC-7300", "Dipole", "50W", "40.8N 14.3E");
    quint16 const sessionId =
        connectWideSession (caller, "K1ABC", "FN42", 1000);
    QVERIFY (sessionId != 0u);

    QVariantList const canned = caller.cannedMessages ();
    QVERIFY (canned.size () >= 20);
    QCOMPARE (canned[0].toMap ().value ("label").toString (),
              QStringLiteral ("INFO"));
    bool hasQsyUp = false;
    bool hasDisconnect = false;
    bool hasRig = false;
    for (QVariant const& value : canned)
      {
        QVariantMap const item = value.toMap ();
        hasQsyUp = hasQsyUp
            || item.value ("templateText").toString () == QStringLiteral ("<QSYU>");
        hasDisconnect = hasDisconnect
            || item.value ("templateText").toString ().contains (
                QStringLiteral ("<DISC>"));
        hasRig = hasRig
            || item.value ("templateText").toString ().contains (
                QStringLiteral ("<RIG:<RIG>>"));
      }
    QVERIFY (hasQsyUp);
    QVERIFY (hasDisconnect);
    QVERIFY (hasRig);

    QString const expanded = caller.expandCannedMessage (
        QStringLiteral ("73 <CALL> DE <MYCALL> <MYGRID> <NAME> <PROFILE> <RATE> <UTC>"),
        sessionId,
        3600000u);
    QCOMPARE (expanded,
              QStringLiteral ("73 K1ABC DE IU8LMC JN70 Salvo W2300 FAST 0100Z"));

    QString const tagExpanded = caller.expandCannedMessage (
        QStringLiteral ("<NAME:<NAME>> <LOC:<MYGRID>> <UTCDT> <UTCD> <UTCT> <HCALL> <HLOC>"),
        sessionId,
        3600000u);
    QCOMPARE (tagExpanded,
              QStringLiteral ("<NAME:Salvo> <LOC:JN70> 1970-01-01 01:00Z 1970-01-01 01:00Z K1ABC FN42"));
    QString const profileExpanded = caller.expandCannedMessage (
        QStringLiteral ("<QTH:<QTH>> <EM:<EMAIL>> <RIG:<RIG>> <ANT:<ANT>> <PWR:<PWR>> <ICE:<ICE>> <GPS:<GPSLOC>>"),
        sessionId,
        3600000u);
    QCOMPARE (profileExpanded,
              QStringLiteral ("<QTH:Napoli> <EM:salvo@example.test> <RIG:IC-7300> <ANT:Dipole> <PWR:50W> <ICE:Radio and EmComm> <GPS:40.8N 14.3E>"));
  }

  void customCannedMessagesPersistAndCheckInGeneratorWorks ()
  {
    QTemporaryDir tempDir;
    QVERIFY (tempDir.isValid ());
    QString const storePath = tempDir.filePath ("ft2link-store.json");

    FT2LinkQmlAdapter adapter;
    adapter.setLocalStorePath (storePath);
    adapter.setLocalStation ("IU8LMC", "JN70", "Salvo");
    adapter.setLocalOperatorProfile (
        "Napoli", "salvo@example.test", "Radio and EmComm",
        "IC-7300", "Dipole", "50W", "40.8N 14.3E");

    QVariantMap result = adapter.addOrUpdateCannedMessage (
        "wx1", "WX <MYCALL> <QTH>", "Weather quick note");
    QVERIFY (result.value ("ok").toBool ());
    QCOMPARE (result.value ("label").toString (), QStringLiteral ("WX1"));
    QCOMPARE (adapter.customCannedMessages ().size (), 1);

    result = adapter.addOrUpdateCannedMessage (
        "wx1", "WX2 <MYCALL> <QTH>", "Updated");
    QVERIFY (result.value ("ok").toBool ());
    QVERIFY (result.value ("updated").toBool ());
    QCOMPARE (adapter.customCannedMessages ().size (), 1);

    bool foundCustom = false;
    for (QVariant const& value : adapter.cannedMessages ())
      {
        QVariantMap const item = value.toMap ();
        if (item.value ("label").toString () == QStringLiteral ("WX1"))
          {
            foundCustom = item.value ("custom").toBool ()
                && item.value ("templateText").toString ()
                    == QStringLiteral ("WX2 <MYCALL> <QTH>");
          }
      }
    QVERIFY (foundCustom);

    QString const checkIn = adapter.checkInMessage (
        "Napoli", "Campania", "HF", "Clear 20C", 3600000u);
    QCOMPARE (checkIn,
              QStringLiteral ("IU8LMC, Salvo, Napoli, Campania, (HF)\n0100Z, Clear 20C"));

    result = adapter.setCustomAlertTags ("WX, NET");
    QVERIFY (result.value ("ok").toBool ());
    QCOMPARE (adapter.customAlertTags ().size (), 2);

    QVERIFY (adapter.saveLocalStore ());
    FT2LinkQmlAdapter restored;
    restored.setLocalStorePath (storePath);
    QVERIFY (restored.loadLocalStore ());
    QCOMPARE (restored.customCannedMessages ().size (), 1);
    QCOMPARE (restored.customCannedMessages ().first ().toMap ().value (
                  "label").toString (),
              QStringLiteral ("WX1"));
    QStringList const expectedAlertTags {
      QStringLiteral ("WX"), QStringLiteral ("NET")
    };
    QCOMPARE (restored.customAlertTags (), expectedAlertTags);

    result = restored.deleteCannedMessage ("WX1");
    QVERIFY (result.value ("ok").toBool ());
    QCOMPARE (restored.customCannedMessages ().size (), 0);
    result = restored.addOrUpdateCannedMessage ("A", "B", "C");
    QVERIFY (result.value ("ok").toBool ());
    result = restored.resetCannedMessages ();
    QVERIFY (result.value ("ok").toBool ());
    QCOMPARE (restored.customCannedMessages ().size (), 0);
    result = restored.clearCustomAlertTags ();
    QVERIFY (result.value ("ok").toBool ());
    QVERIFY (restored.customAlertTags ().isEmpty ());
  }

  void qsySlotHelpersGenerateVaracStyleTags ()
  {
    FT2LinkQmlAdapter adapter;
    QVariantList const qsySlotList = adapter.qsySlots (750, 2);
    QCOMPARE (qsySlotList.size (), 4);
    QCOMPARE (qsySlotList[0].toMap ().value ("offsetHz").toInt (), 750);
    QCOMPARE (qsySlotList[0].toMap ().value ("tag").toString (),
              QStringLiteral ("<QSYU>"));
    QCOMPARE (qsySlotList[1].toMap ().value ("offsetHz").toInt (), -750);
    QCOMPARE (qsySlotList[1].toMap ().value ("tag").toString (),
              QStringLiteral ("<QSYD>"));
    QCOMPARE (adapter.qsyTagForOffset (1500), QStringLiteral ("<Q:+150>"));
    QCOMPARE (adapter.qsyTagForOffset (-1500), QStringLiteral ("<Q:-150>"));
    QCOMPARE (adapter.qsyFrequencyTag (14105750),
              QStringLiteral ("<QF:14105750>"));
    QVERIFY (adapter.qsyFrequencyTag (0).isEmpty ());
  }

  void qsyPlanParsesInvitations ()
  {
    FT2LinkQmlAdapter adapter;

    QVariantMap const up = adapter.qsyPlanForText (
        QStringLiteral ("PSE <QSYU>"), 14105000);
    QVERIFY (up.value ("valid").toBool ());
    QCOMPARE (up.value ("offsetHz").toInt (), 750);
    QCOMPARE (up.value ("dialFrequencyHz").toLongLong (), 14105750);
    QVERIFY (up.value ("allowed").toBool ());
    QCOMPARE (up.value ("rangeStatus").toString (), QStringLiteral ("Allowed"));
    QCOMPARE (up.value ("acceptTag").toString (), QStringLiteral ("<QSYR>"));
    QCOMPARE (up.value ("rejectTag").toString (), QStringLiteral ("<QSYJ>"));

    QVariantMap const custom = adapter.qsyPlanForText (
        QStringLiteral ("PSE <Q:-75>"), 14105000);
    QVERIFY (custom.value ("valid").toBool ());
    QCOMPARE (custom.value ("offsetHz").toInt (), -750);
    QCOMPARE (custom.value ("dialFrequencyHz").toLongLong (), 14104250);

    QVariantMap const full = adapter.qsyPlanForText (
        QStringLiteral ("PSE <QF:14105750>"), 14105000);
    QVERIFY (full.value ("valid").toBool ());
    QCOMPARE (full.value ("kind").toString (), QStringLiteral ("frequency"));
    QCOMPARE (full.value ("offsetHz").toInt (), 750);
    QCOMPARE (full.value ("dialFrequencyHz").toLongLong (), 14105750);

    QVariantMap const outOfRange = adapter.qsyPlanForText (
        QStringLiteral ("PSE <QF:14250000>"), 14105000);
    QVERIFY (outOfRange.value ("valid").toBool ());
    QVERIFY (!outOfRange.value ("allowed").toBool ());
    QCOMPARE (outOfRange.value ("rangeStatus").toString (),
              QStringLiteral ("Out of range"));

    QVariantMap const none = adapter.qsyPlanForText (
        QStringLiteral ("hello"), 14105000);
    QVERIFY (!none.value ("valid").toBool ());
  }

  void frequencyPlanPersistsAndFeedsScheduleReply ()
  {
    QTemporaryDir tempDir;
    QVERIFY (tempDir.isValid ());
    QString const storePath = tempDir.filePath ("ft2link-store.json");

    FT2LinkQmlAdapter adapter;
    QVERIFY (adapter.frequencyPresets ().size () >= 10);
    QVERIFY (adapter.allowedQsyRanges ().size () >= 10);
    QVERIFY (adapter.qsyFrequencyAllowed (14105750));
    QVERIFY (!adapter.qsyFrequencyAllowed (14250000));
    QVariantMap guard = adapter.callingFrequencyGuard (
        QStringLiteral ("MAIL"), 14105000, 14105000);
    QVERIFY (guard.value ("blocked").toBool ());
    QVERIFY (!guard.value ("allowed").toBool ());
    QVERIFY (guard.value ("message").toString ().contains (
        QStringLiteral ("Calling frequency guard")));
    guard = adapter.callingFrequencyGuard (
        QStringLiteral ("CQ"), 14105000, 14105000);
    QVERIFY (!guard.value ("blocked").toBool ());
    QVERIFY (guard.value ("allowed").toBool ());
    guard = adapter.callingFrequencyGuard (
        QStringLiteral ("MAIL"), 14105750, 14105000);
    QVERIFY (!guard.value ("blocked").toBool ());

    QVariantMap result = adapter.setFrequencyPresets (
        QStringLiteral ("14105750|20m|Net, 7105750|40m|Night"));
    QVERIFY (result.value ("ok").toBool ());
    QCOMPARE (adapter.frequencyPresets ().size (), 2);
    result = adapter.setAllowedQsyRanges (
        QStringLiteral ("14105000-14106000|20m narrow, 7105000-7106500|40m"));
    QVERIFY (result.value ("ok").toBool ());
    QVERIFY (adapter.qsyFrequencyAllowed (14105750));
    QVERIFY (!adapter.qsyFrequencyAllowed (14107000));
    result = adapter.setFrequencySchedule (
        QStringLiteral ("1200-1259|CALLING|14105000|20m call|CHAT, 1300-1359|DATA|14105750|20m data|CQ"));
    QVERIFY (result.value ("ok").toBool ());
    QCOMPARE (adapter.frequencySchedule ().size (), 2);

    quint64 const callWindowMs = static_cast<quint64> (
        QDateTime (QDate (2026, 6, 30),
                   QTime (12, 30),
                   QTimeZone(QByteArrayLiteral("UTC"))).toMSecsSinceEpoch ());
    QVariantMap activeSchedule = adapter.activeFrequencySchedule (callWindowMs);
    QVERIFY (activeSchedule.value ("active").toBool ());
    QCOMPARE (activeSchedule.value ("action").toString (),
              QStringLiteral ("CALLING"));
    QCOMPARE (activeSchedule.value ("cqType").toString (),
              QStringLiteral ("CHAT"));
    guard = adapter.callingFrequencyGuardAt (
        QStringLiteral ("MAIL"), 14105000, 0, callWindowMs);
    QVERIFY (guard.value ("blocked").toBool ());
    QVERIFY (guard.value ("message").toString ().contains (
        QStringLiteral ("Frequency schedule guard")));
    guard = adapter.callingFrequencyGuardAt (
        QStringLiteral ("CQ"), 14105000, 0, callWindowMs);
    QVERIFY (!guard.value ("blocked").toBool ());
    QVERIFY (guard.value ("warning").toString ().contains (
        QStringLiteral ("NARROW")));

    quint64 const dataWindowMs = static_cast<quint64> (
        QDateTime (QDate (2026, 6, 30),
                   QTime (13, 10),
                   QTimeZone(QByteArrayLiteral("UTC"))).toMSecsSinceEpoch ());
    guard = adapter.callingFrequencyGuardAt (
        QStringLiteral ("MAIL"), 14105750, 0, dataWindowMs);
    QVERIFY (!guard.value ("blocked").toBool ());
    QCOMPARE (guard.value ("warning").toString (),
              QStringLiteral ("DATA window active in frequency schedule"));

    adapter.setLocalStorePath (storePath);
    QVERIFY (adapter.saveLocalStore ());

    FT2LinkQmlAdapter restored;
    restored.setLocalStorePath (storePath);
    QVERIFY (restored.loadLocalStore ());
    QCOMPARE (restored.frequencyPresets ().size (), 2);
    QCOMPARE (restored.allowedQsyRanges ().size (), 2);
    QCOMPARE (restored.frequencySchedule ().size (), 2);
    QVERIFY (restored.frequencyPresetsText ().contains (
        QStringLiteral ("14105750|20m|Net")));
    QVERIFY (restored.allowedQsyRangesText ().contains (
        QStringLiteral ("14105000-14106000|20m narrow")));
    QVERIFY (restored.frequencyScheduleText ().contains (
        QStringLiteral ("1200-1259|CALLING|14105000|20m call|CHAT")));

    quint16 const sessionId =
        connectWideSession (restored, "K1ABC", "FN42", 1000);
    QVERIFY (sessionId != 0u);
    QVERIFY (restored.appendIncomingText (
        sessionId, QStringLiteral ("PSE <FSR>"), 1100));
    QVariantList const messages = restored.messages (sessionId);
    bool sawFrequencySchedule = false;
    for (QVariant const& value : messages)
      {
        QString const text = value.toMap ().value ("text").toString ();
        sawFrequencySchedule = sawFrequencySchedule
            || text.contains (QStringLiteral ("<FS:"));
    }
    QVERIFY (sawFrequencySchedule);
  }

  void clusterLastHeardExportsImportsAndPersists ()
  {
    QTemporaryDir tempDir;
    QVERIFY (tempDir.isValid ());
    QString const storePath = tempDir.filePath ("ft2link-cluster.json");

    FT2LinkQmlAdapter source;
    source.setLocalStorePath (storePath);
    source.setLocalStation ("IU8LMC", "JN70", "Salvo");
    QVariantMap config = source.configureCluster (
        true, QStringLiteral ("IU8LMC-MAC"), QStringLiteral ("20m"), 14105000);
    QVERIFY (config.value (QStringLiteral ("ok")).toBool ());
    QCOMPARE (config.value (QStringLiteral ("band")).toString (),
              QStringLiteral ("20M"));
    QCOMPARE (config.value (QStringLiteral ("dialFrequencyHz")).toLongLong (),
              14105000ll);

    QVERIFY (source.observeStation (
        QStringLiteral ("K1ABC"),
        QStringLiteral ("FN42"),
        QStringLiteral ("Ann"),
        true,
        true,
        true,
        true,
        true,
        2,
        0,
        1000));
    QCOMPARE (source.clusterLastHeardCount (), 1);
    QVariantMap first = source.clusterLastHeard ().first ().toMap ();
    QCOMPARE (first.value (QStringLiteral ("call")).toString (),
              QStringLiteral ("K1ABC"));
    QCOMPARE (first.value (QStringLiteral ("band")).toString (),
              QStringLiteral ("20M"));
    QCOMPARE (first.value (QStringLiteral ("nodeId")).toString (),
              QStringLiteral ("IU8LMC-MAC"));
    QVERIFY (first.value (QStringLiteral ("cq")).toBool ());

    source.configureCluster (
        true, QStringLiteral ("IU8LMC-MAC"), QStringLiteral ("40m"), 7105000);
    QVERIFY (source.observeStation (
        QStringLiteral ("K1ABC"),
        QStringLiteral ("FN42"),
        QStringLiteral ("Ann"),
        false,
        true,
        true,
        true,
        true,
        2,
        0,
        2000));
    QCOMPARE (source.clusterLastHeardCount (), 2);

    FT2LinkQmlAdapter peer;
    peer.setLocalStation ("M0ABC", "IO91", "Martino");
    peer.configureCluster (
        true, QStringLiteral ("M0ABC-WIN"), QStringLiteral ("30m"), 10136000);
    QVERIFY (peer.observeStation (
        QStringLiteral ("N0XYZ"),
        QStringLiteral ("EM12"),
        QStringLiteral ("Bob"),
        false,
        true,
        true,
        true,
        true,
        2,
        0,
        3000));
    QString const peerExport = peer.clusterExportJson ();
    QVERIFY (peerExport.contains (
        QStringLiteral ("ft2link-cluster-last-heard")));

    QString const sharePath = tempDir.filePath ("ft2link-cluster-share.json");
    QVariantMap shared = peer.writeClusterShareFile (sharePath);
    QVERIFY (shared.value (QStringLiteral ("ok")).toBool ());
    QCOMPARE (shared.value (QStringLiteral ("records")).toULongLong (), 1ull);
    QVERIFY (QFileInfo::exists (sharePath));

    QVariantMap imported = source.syncClusterShareFile (sharePath, 4000);
    QVERIFY (imported.value (QStringLiteral ("ok")).toBool ());
    QCOMPARE (imported.value (QStringLiteral ("action")).toString (),
              QStringLiteral ("pull-push"));
    QCOMPARE (imported.value (QStringLiteral ("imported")).toInt (), 1);
    QCOMPARE (imported.value (QStringLiteral ("path")).toString (),
              QFileInfo (sharePath).absoluteFilePath ());
    QCOMPARE (source.clusterLastHeardCount (), 3);

    QString const newSharePath = tempDir.filePath ("ft2link-new-share.json");
    QVariantMap pushedNew = source.syncClusterShareFile (newSharePath, 4500);
    QVERIFY (pushedNew.value (QStringLiteral ("ok")).toBool ());
    QCOMPARE (pushedNew.value (QStringLiteral ("action")).toString (),
              QStringLiteral ("push-new"));
    QCOMPARE (pushedNew.value (QStringLiteral ("records")).toULongLong (), 3ull);
    QVERIFY (QFileInfo::exists (newSharePath));

    QVariantMap merged = source.importClusterLastHeard (peerExport, 5000);
    QVERIFY (merged.value (QStringLiteral ("ok")).toBool ());
    QCOMPARE (merged.value (QStringLiteral ("imported")).toInt (), 0);
    QVERIFY (merged.value (QStringLiteral ("merged")).toInt () >= 1);
    QCOMPARE (source.clusterLastHeardCount (), 3);

    QVERIFY (source.clusterLastHeardText ().contains (
        QStringLiteral ("N0XYZ")));
    QVERIFY (source.logsBundleText ().contains (
        QStringLiteral ("--- CLUSTER LAST HEARD ---")));
    QVERIFY (source.statistics ().value (
        QStringLiteral ("clusterLastHeardTotal")).toULongLong () == 3ull);
    QVERIFY (source.localStoreAudit ().value (
        QStringLiteral ("clusterLastHeardCount")).toULongLong () == 3ull);
    QVERIFY (source.saveLocalStore ());

    FT2LinkQmlAdapter restored;
    restored.setLocalStorePath (storePath);
    QVERIFY (restored.loadLocalStore ());
    QCOMPARE (restored.clusterLastHeardCount (), 3);
    QVERIFY (restored.localStoreJson ().contains (
        QStringLiteral ("clusterLastHeard")));
    QVariantList const restoredList = restored.clusterLastHeard ();
    QVERIFY (restoredList.first ().toMap ().value (
        QStringLiteral ("call")).toString () == QStringLiteral ("N0XYZ"));
    restored.clearClusterLastHeard ();
    QCOMPARE (restored.clusterLastHeardCount (), 0);
  }

  void presencePersistsAndQueuesIncomingHelloReply ()
  {
    QTemporaryDir tempDir;
    QVERIFY (tempDir.isValid ());
    QString const storePath = tempDir.filePath ("ft2link-store.json");

    FT2LinkQmlAdapter adapter;
    QSignalSpy presenceSpy {&adapter, &FT2LinkQmlAdapter::presenceChanged};
    QVariantMap result = adapter.configurePresence (
        false,
        false,
        QStringLiteral ("QRX DE <MYCALL>"),
        true,
        QStringLiteral ("HELLO <CALL> DE <MYCALL>"));
    QVERIFY (result.value (QStringLiteral ("ok")).toBool ());
    QCOMPARE (presenceSpy.size (), 1);
    QVERIFY (adapter.welcomeEnabled ());
    QCOMPARE (adapter.welcomeMessage (),
              QStringLiteral ("HELLO <CALL> DE <MYCALL>"));

    adapter.setLocalStorePath (storePath);
    QVERIFY (adapter.saveLocalStore ());

    FT2LinkQmlAdapter restored;
    restored.setLocalStorePath (storePath);
    QVERIFY (restored.loadLocalStore ());
    QVERIFY (restored.welcomeEnabled ());
    QVERIFY (!restored.awayEnabled ());
    QCOMPARE (restored.presence ().value (
                  QStringLiteral ("welcomeMessage")).toString (),
              QStringLiteral ("HELLO <CALL> DE <MYCALL>"));

    FT2LinkQmlAdapter caller;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    QVERIFY (caller.observeStation (
        "K1ABC", "FN42", "Ann", true, true, true, true, true, 2, 0, 1000));
    restored.setLocalStation ("K1ABC", "FN42", "Ann");
    restored.setLocalCapabilities (true, true, true, true, 2, 0);

    QByteArray const hello = caller.startSessionHelloBytes ("K1ABC", 1100);
    QVERIFY (!hello.isEmpty ());
    QByteArray const ack = restored.answerHelloBytes ("IU8LMC", hello, 1200);
    QVERIFY (!ack.isEmpty ());

    quint16 const sessionId = restored.activeSessionId ();
    QVERIFY (sessionId != 0u);
    QVariantList messages = restored.messages (sessionId);
    QCOMPARE (messages.size (), 1);
    QVariantMap const welcome = messages.first ().toMap ();
    QCOMPARE (welcome.value (QStringLiteral ("directionName")).toString (),
              QStringLiteral ("Outgoing"));
    QCOMPARE (welcome.value (QStringLiteral ("deliveryName")).toString (),
              QStringLiteral ("Pending"));
    QCOMPARE (welcome.value (QStringLiteral ("text")).toString (),
              QStringLiteral ("HELLO IU8LMC DE K1ABC"));

    FT2LinkQmlAdapter away;
    away.setLocalStation ("K1ABC", "FN42", "Ann");
    away.setLocalCapabilities (true, true, true, true, 2, 0);
    result = away.configurePresence (
        true,
        true,
        QStringLiteral ("QRX <CALL> DE <MYCALL>"),
        true,
        QStringLiteral ("WELCOME SHOULD NOT BE USED"));
    QVERIFY (result.value (QStringLiteral ("ok")).toBool ());
    QVERIFY (away.awayEnabled ());
    QVERIFY (away.awayAcceptsQsy ());

    FT2LinkQmlAdapter caller2;
    caller2.setLocalStation ("IU8LMC", "JN70", "Salvo");
    QVERIFY (caller2.observeStation (
        "K1ABC", "FN42", "Ann", true, true, true, true, true, 2, 0, 2000));
    QByteArray const hello2 = caller2.startSessionHelloBytes ("K1ABC", 2100);
    QVERIFY (!hello2.isEmpty ());
    QByteArray const ack2 = away.answerHelloBytes ("IU8LMC", hello2, 2200);
    QVERIFY (!ack2.isEmpty ());

    messages = away.messages (away.activeSessionId ());
    QCOMPARE (messages.size (), 1);
    QString const awayText = messages.first ().toMap ().value (
        QStringLiteral ("text")).toString ();
    QVERIFY (awayText.contains (QStringLiteral ("<AWQ>")));
    QVERIFY (awayText.contains (QStringLiteral ("QRX IU8LMC DE K1ABC")));
    QVERIFY (!awayText.contains (QStringLiteral ("WELCOME SHOULD NOT BE USED")));
  }

  void autoReplyQueuesSafeInquireResponses ()
  {
    FT2LinkQmlAdapter caller;
    FT2LinkQmlAdapter answerer;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    answerer.setLocalStation ("K1ABC", "FN42", "Ann");
    answerer.setLocalOperatorProfile (
        QStringLiteral ("Rome"),
        QStringLiteral ("ann@example.net"),
        QStringLiteral ("QRV"),
        QStringLiteral ("IC-7300"),
        QStringLiteral ("Dipole"),
        QStringLiteral ("50W"),
        QStringLiteral ("41.900N 12.500E"));
    answerer.setLocalCapabilities (true, true, true, true, 2, 0);
    QVERIFY (answerer.configurePresence (
        false,
        false,
        QStringLiteral ("QRX DE <MYCALL>"),
        false,
        QStringLiteral ("HELLO <CALL> DE <MYCALL>"))
        .value (QStringLiteral ("ok")).toBool ());
    QVERIFY (answerer.configureAutoReply (true)
                 .value (QStringLiteral ("ok")).toBool ());
    QVERIFY (answerer.autoReplyEnabled ());
    QVERIFY (answerer.setFrequencyPresets (
        QStringLiteral ("14105750|20m|Net")).value (
            QStringLiteral ("ok")).toBool ());

    QVERIFY (caller.observeStation (
        "K1ABC", "FN42", "Ann", true, true, true, true, true, 2, 0, 1000));
    QByteArray const hello = caller.startSessionHelloBytes ("K1ABC", 1100);
    QVERIFY (!hello.isEmpty ());
    QByteArray const ack = answerer.answerHelloBytes ("IU8LMC", hello, 1200);
    QVERIFY (!ack.isEmpty ());
    quint16 const sessionId = answerer.activeSessionId ();
    QVERIFY (sessionId != 0u);

    QVERIFY (answerer.appendIncomingText (
        sessionId,
        QStringLiteral (
            "REQ <INFO> <LOCR> <FSR> <GPSR> <VER> <BLR> <BG:missing.txt>"),
        1300));

    QString autoReply;
    bool sawQueuedNotice = false;
    for (QVariant const& value : answerer.messages (sessionId))
      {
        QVariantMap const message = value.toMap ();
        QString const direction =
            message.value (QStringLiteral ("directionName")).toString ();
        QString const text = message.value (
            QStringLiteral ("text")).toString ();
        if (direction == QStringLiteral ("Outgoing")
            && text.contains (QStringLiteral ("<NAME:Ann>")))
          {
            autoReply = text;
          }
        if (direction == QStringLiteral ("System")
            && text.contains (QStringLiteral ("AUTO REPLY queued")))
          {
            sawQueuedNotice = true;
          }
      }

    QVERIFY (!autoReply.isEmpty ());
    QVERIFY (autoReply.contains (QStringLiteral ("<NAME:Ann>")));
    QVERIFY (autoReply.contains (QStringLiteral ("<QTH:Rome>")));
    QVERIFY (autoReply.contains (QStringLiteral ("<LOC:FN42>")));
    QVERIFY (autoReply.contains (QStringLiteral ("<FS:20m 14105750 Net>")));
    QVERIFY (autoReply.contains (QStringLiteral ("<GPS:41.900N 12.500E>")));
    QVERIFY (autoReply.contains (QStringLiteral ("FT2-Link Decodium v0.1")));
    QVERIFY (autoReply.contains (QStringLiteral ("<BLJ>")));
    QVERIFY (autoReply.contains (QStringLiteral ("<BGJ>")));
    QVERIFY (sawQueuedNotice);
  }

  void autoAwayActivatesClearsAndPersistsOnlySettings ()
  {
    QTemporaryDir tempDir;
    QVERIFY (tempDir.isValid ());
    QString const storePath = tempDir.filePath ("ft2link-store.json");

    FT2LinkQmlAdapter adapter;
    QVariantMap result = adapter.configureAutoAway (true, 1, 1000);
    QVERIFY (result.value (QStringLiteral ("ok")).toBool ());
    QVERIFY (adapter.autoAwayEnabled ());
    QCOMPARE (adapter.autoAwayMinutes (), 1);
    QVERIFY (!adapter.awayEnabled ());
    QVERIFY (!adapter.autoAwayActive ());

    result = adapter.evaluateAutoAway (60000);
    QVERIFY (!result.value (QStringLiteral ("activated")).toBool ());
    QVERIFY (!adapter.awayEnabled ());

    result = adapter.evaluateAutoAway (61000);
    QVERIFY (result.value (QStringLiteral ("activated")).toBool ());
    QVERIFY (adapter.awayEnabled ());
    QVERIFY (adapter.autoAwayActive ());

    adapter.setLocalStorePath (storePath);
    QVERIFY (adapter.saveLocalStore ());
    FT2LinkQmlAdapter restored;
    restored.setLocalStorePath (storePath);
    QVERIFY (restored.loadLocalStore ());
    QVERIFY (restored.autoAwayEnabled ());
    QCOMPARE (restored.autoAwayMinutes (), 1);
    QVERIFY (!restored.awayEnabled ());
    QVERIFY (!restored.autoAwayActive ());

    result = adapter.noteOperatorActivity (62000);
    QVERIFY (result.value (QStringLiteral ("cleared")).toBool ());
    QVERIFY (!adapter.awayEnabled ());
    QVERIFY (!adapter.autoAwayActive ());

    QVERIFY (adapter.configurePresence (
        true,
        false,
        QStringLiteral ("MANUAL AWAY"),
        false,
        QStringLiteral ("HELLO <CALL> DE <MYCALL>"))
                 .value (QStringLiteral ("ok")).toBool ());
    QVERIFY (adapter.awayEnabled ());
    result = adapter.noteOperatorActivity (63000);
    QVERIFY (!result.value (QStringLiteral ("cleared")).toBool ());
    QVERIFY (adapter.awayEnabled ());
    QVERIFY (!adapter.autoAwayActive ());
  }

  void qsoAutomationQueuesCallIdAndDisconnectsIdleSession ()
  {
    QTemporaryDir tempDir;
    QVERIFY (tempDir.isValid ());
    QString const storePath = tempDir.filePath ("ft2link-store.json");

    FT2LinkQmlAdapter caller;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    quint16 const sessionId =
        connectWideSession (caller, "K1ABC", "FN42", 1000);
    QVERIFY (sessionId != 0u);

    QVariantMap result = caller.configureQsoAutomation (1, 0);
    QVERIFY (result.value (QStringLiteral ("ok")).toBool ());
    QCOMPARE (caller.callIdIntervalMinutes (), 1);
    QCOMPARE (caller.autoDisconnectMinutes (), 0);

    result = caller.evaluateQsoAutomation (62000);
    QCOMPARE (result.value (QStringLiteral ("callIdsQueued")).toInt (), 1);
    QCOMPARE (caller.messages (sessionId).size (), 1);
    QVariantMap const callIdMessage = caller.messages (sessionId)
                                          .first ().toMap ();
    QCOMPARE (callIdMessage.value (
                  QStringLiteral ("directionName")).toString (),
              QStringLiteral ("Outgoing"));
    QCOMPARE (callIdMessage.value (QStringLiteral ("text")).toString (),
              QStringLiteral ("DE IU8LMC <ID>"));

    result = caller.evaluateQsoAutomation (130000);
    QCOMPARE (result.value (QStringLiteral ("callIdsQueued")).toInt (), 0);
    QCOMPARE (caller.messages (sessionId).size (), 1);

    result = caller.configureQsoAutomation (1, 3);
    QVERIFY (result.value (QStringLiteral ("ok")).toBool ());
    QVERIFY (caller.configureIncomingPings (false)
                 .value (QStringLiteral ("ok")).toBool ());
    QVERIFY (caller.configureLastHeardPeeking (false)
                 .value (QStringLiteral ("ok")).toBool ());
    QVERIFY (caller.configureLastConnectionsPeeking (false)
                 .value (QStringLiteral ("ok")).toBool ());
    QVERIFY (caller.configureParkedVmailPeeking (false)
                 .value (QStringLiteral ("ok")).toBool ());
    QVERIFY (caller.configureVmailParking (false)
                 .value (QStringLiteral ("ok")).toBool ());
    QVERIFY (caller.configureSnrReportSending (false)
                 .value (QStringLiteral ("ok")).toBool ());
    QVERIFY (caller.configureVerboseSnrAutoAccept (true)
                 .value (QStringLiteral ("ok")).toBool ());
    QVERIFY (caller.configureInfoInquire (false)
                 .value (QStringLiteral ("ok")).toBool ());
    caller.setLocalStorePath (storePath);
    QVERIFY (caller.saveLocalStore ());
    FT2LinkQmlAdapter restored;
    restored.setLocalStorePath (storePath);
    QVERIFY (restored.loadLocalStore ());
    QCOMPARE (restored.callIdIntervalMinutes (), 1);
    QCOMPARE (restored.autoDisconnectMinutes (), 3);
    QVERIFY (!restored.incomingPingsEnabled ());
    QVERIFY (!restored.lastHeardPeekingEnabled ());
    QVERIFY (!restored.lastConnectionsPeekingEnabled ());
    QVERIFY (!restored.parkedVmailPeekingEnabled ());
    QVERIFY (!restored.vmailParkingEnabled ());
    QVERIFY (!restored.snrReportSendingEnabled ());
    QVERIFY (restored.verboseSnrAutoAcceptEnabled ());
    QVERIFY (!restored.infoInquireEnabled ());

    result = caller.evaluateQsoAutomation (182000);
    QCOMPARE (result.value (QStringLiteral ("sessionsClosed")).toInt (), 1);
    QCOMPARE (caller.sessionInfo (sessionId).value (
                  QStringLiteral ("stateName")).toString (),
              QStringLiteral ("Closed"));
    bool sawDisconnect = false;
    for (QVariant const& value : caller.messages (sessionId))
      {
        QString const text = value.toMap ().value (
            QStringLiteral ("text")).toString ();
        if (text.contains (QStringLiteral ("AUTO DISCONNECT")))
          {
            sawDisconnect = true;
          }
      }
    QVERIFY (sawDisconnect);
  }

  void privacyPresetsSummarizeAndPersist ()
  {
    QTemporaryDir tempDir;
    QVERIFY (tempDir.isValid ());
    QString const storePath = tempDir.filePath ("ft2link-privacy.json");

    FT2LinkQmlAdapter adapter;
    adapter.setLocalStorePath (storePath);
    QVariantMap profile = adapter.privacyProfile ();
    QCOMPARE (profile.value (QStringLiteral ("preset")).toString (),
              QStringLiteral ("OPEN"));
    QVERIFY (profile.value (QStringLiteral ("summary")).toString ().contains (
        QStringLiteral ("LH")));

    QVariantMap result = adapter.applyPrivacyPreset (QStringLiteral ("CONTROL"));
    QCOMPARE (result.value (QStringLiteral ("preset")).toString (),
              QStringLiteral ("CONTROL"));
    QVERIFY (adapter.incomingPingsEnabled ());
    QVERIFY (adapter.lastHeardPeekingEnabled ());
    QVERIFY (!adapter.lastConnectionsPeekingEnabled ());
    QVERIFY (!adapter.parkedVmailPeekingEnabled ());
    QVERIFY (adapter.vmailParkingEnabled ());
    QVERIFY (adapter.snrReportSendingEnabled ());
    QVERIFY (adapter.infoInquireEnabled ());
    QCOMPARE (adapter.qsoAutomation ().value (
                  QStringLiteral ("privacyPreset")).toString (),
              QStringLiteral ("CONTROL"));

    result = adapter.applyPrivacyPreset (QStringLiteral ("QUIET"));
    QCOMPARE (result.value (QStringLiteral ("preset")).toString (),
              QStringLiteral ("QUIET"));
    QVERIFY (!adapter.incomingPingsEnabled ());
    QVERIFY (!adapter.lastHeardPeekingEnabled ());
    QVERIFY (!adapter.lastConnectionsPeekingEnabled ());
    QVERIFY (!adapter.parkedVmailPeekingEnabled ());
    QVERIFY (!adapter.vmailParkingEnabled ());
    QVERIFY (!adapter.snrReportSendingEnabled ());
    QVERIFY (!adapter.infoInquireEnabled ());
    QVERIFY (adapter.saveLocalStore ());

    FT2LinkQmlAdapter restored;
    restored.setLocalStorePath (storePath);
    QVERIFY (restored.loadLocalStore ());
    QCOMPARE (restored.privacyProfile ().value (
                  QStringLiteral ("preset")).toString (),
              QStringLiteral ("QUIET"));
    QVERIFY (!restored.incomingPingsEnabled ());
    QVERIFY (!restored.infoInquireEnabled ());

    result = adapter.applyPrivacyPreset (QStringLiteral ("OPEN"));
    QCOMPARE (result.value (QStringLiteral ("preset")).toString (),
              QStringLiteral ("OPEN"));
    QVERIFY (adapter.incomingPingsEnabled ());
    QVERIFY (adapter.lastHeardPeekingEnabled ());
    QVERIFY (adapter.lastConnectionsPeekingEnabled ());
    QVERIFY (adapter.parkedVmailPeekingEnabled ());
    QVERIFY (adapter.vmailParkingEnabled ());
    QVERIFY (adapter.snrReportSendingEnabled ());
    QVERIFY (adapter.infoInquireEnabled ());
  }

  void inquiryPrivacyPanelPreviewsAndPersists ()
  {
    QTemporaryDir tempDir;
    QVERIFY (tempDir.isValid ());
    QString const storePath = tempDir.filePath ("ft2link-inquiry.json");

    FT2LinkQmlAdapter adapter;
    adapter.setLocalStorePath (storePath);
    adapter.setLocalStation ("IU8LMC", "JN70", "Salvo");
    adapter.setLocalOperatorProfile (
        QStringLiteral ("Malta"),
        QStringLiteral ("iu8lmc@example.net"),
        QStringLiteral ("QRV"),
        QStringLiteral ("IC-7300"),
        QStringLiteral ("Vertical"),
        QStringLiteral ("20W"),
        QStringLiteral ("35.9N 14.5E"));
    quint16 const sessionId = connectWideSession (
        adapter, QStringLiteral ("TESTB"), QStringLiteral ("JN71"), 1000);
    QVERIFY (sessionId != 0u);
    QVERIFY (adapter.observeStation (
        "N0NET", "EM12", "Relay", true, true, true, true, true, 2, 0, 1200));
    QVERIFY (adapter.parkMailbox (
        QStringLiteral ("TESTB"),
        QStringLiteral ("Relay"),
        QStringLiteral ("Parked traffic"),
        1300));

    QVariantMap panel = adapter.privacyPanel (2000);
    QVERIFY (panel.value (QStringLiteral ("ok")).toBool ());
    QVERIFY (panel.value (QStringLiteral ("inquirySummary")).toString ().contains (
        QStringLiteral ("parked")));
    QVERIFY (panel.value (QStringLiteral ("exposures")).toList ().size () >= 8);

    QVariantMap preview = adapter.inquiryPreview (
        QStringLiteral ("TESTB"), 2100);
    QCOMPARE (preview.value (QStringLiteral ("remoteCall")).toString (),
              QStringLiteral ("TESTB"));
    QVERIFY (preview.value (QStringLiteral ("sharedCount")).toInt () >= 7);
    QVariantList rows = preview.value (QStringLiteral ("rows")).toList ();
    QVariantMap info = findRecord (rows, QStringLiteral ("key"),
                                   QStringLiteral ("INFO"));
    QVERIFY (info.value (QStringLiteral ("reply")).toString ().contains (
        QStringLiteral ("<NAME:Salvo>")));
    QVariantMap parked = findRecord (rows, QStringLiteral ("key"),
                                     QStringLiteral ("VM"));
    QVERIFY (parked.value (QStringLiteral ("reply")).toString ().contains (
        QStringLiteral ("parked VMail waiting")));

    QVariantMap saved = adapter.configureInquiryPrivacy (
        false, false, false, false, false, false, false, false, false, false,
        2200);
    QVERIFY (saved.value (QStringLiteral ("changed")).toBool ());
    QVERIFY (!adapter.incomingPingsEnabled ());
    QVERIFY (!adapter.lastHeardPeekingEnabled ());
    QVERIFY (!adapter.lastConnectionsPeekingEnabled ());
    QVERIFY (!adapter.parkedVmailPeekingEnabled ());
    QVERIFY (!adapter.vmailParkingEnabled ());
    QVERIFY (!adapter.snrReportSendingEnabled ());
    QVERIFY (!adapter.verboseSnrAutoAcceptEnabled ());
    QVERIFY (!adapter.infoInquireEnabled ());
    QVERIFY (!adapter.autoReplyEnabled ());
    QVERIFY (!adapter.welcomeEnabled ());

    preview = adapter.inquiryPreview (QStringLiteral ("TESTB"), 2300);
    rows = preview.value (QStringLiteral ("rows")).toList ();
    info = findRecord (rows, QStringLiteral ("key"), QStringLiteral ("INFO"));
    QCOMPARE (info.value (QStringLiteral ("status")).toString (),
              QStringLiteral ("HOLD"));
    QVERIFY (!info.value (QStringLiteral ("reply")).toString ().contains (
        QStringLiteral ("<NAME:Salvo>")));
    parked = findRecord (rows, QStringLiteral ("key"), QStringLiteral ("VM"));
    QCOMPARE (parked.value (QStringLiteral ("status")).toString (),
              QStringLiteral ("HOLD"));
    QCOMPARE (findRecord (rows, QStringLiteral ("key"),
                          QStringLiteral ("PING")).value (
                  QStringLiteral ("status")).toString (),
              QStringLiteral ("HOLD"));

    QVERIFY (adapter.addBlockedCall (QStringLiteral ("TESTB")).value (
                 QStringLiteral ("ok")).toBool ());
    preview = adapter.inquiryPreview (QStringLiteral ("TESTB"), 2400);
    QVERIFY (preview.value (QStringLiteral ("blocked")).toBool ());
    rows = preview.value (QStringLiteral ("rows")).toList ();
    QCOMPARE (findRecord (rows, QStringLiteral ("key"),
                          QStringLiteral ("VER")).value (
                  QStringLiteral ("status")).toString (),
              QStringLiteral ("BLOCK"));

    QVERIFY (adapter.saveLocalStore ());
    FT2LinkQmlAdapter restored;
    restored.setLocalStorePath (storePath);
    QVERIFY (restored.loadLocalStore ());
    QVERIFY (!restored.incomingPingsEnabled ());
    QVERIFY (!restored.infoInquireEnabled ());
    QVERIFY (restored.isCallBlocked (QStringLiteral ("TESTB")));
  }

  void blockedCallsignsPersistFilterAndRejectHello ()
  {
    QTemporaryDir tempDir;
    QVERIFY (tempDir.isValid ());
    QString const storePath = tempDir.filePath ("ft2link-store.json");

    FT2LinkQmlAdapter adapter;
    QVERIFY (adapter.observeStation (
        "K1ABC", "FN42", "Ann", true, true, true, true, true, 2, 0, 1000));
    QCOMPARE (adapter.stationCount (), 1);

    QVariantMap result = adapter.setBlockedCalls (
        QStringLiteral ("k1abc, n0bad, Z6/TEST"));
    QVERIFY (result.value (QStringLiteral ("ok")).toBool ());
    QCOMPARE (adapter.blockedCallCount (), 3);
    QVERIFY (adapter.isCallBlocked (QStringLiteral ("K1ABC")));
    QVERIFY (adapter.isCallBlocked (QStringLiteral ("z6/test")));
    QCOMPARE (adapter.stationCount (), 0);
    QVERIFY (adapter.activeStations (1200, 1000, true).isEmpty ());

    adapter.setLocalStorePath (storePath);
    QVERIFY (adapter.saveLocalStore ());
    FT2LinkQmlAdapter restored;
    restored.setLocalStorePath (storePath);
    QVERIFY (restored.loadLocalStore ());
    QCOMPARE (restored.blockedCallCount (), 3);
    QVERIFY (restored.blockedCallsText ().contains (
        QStringLiteral ("K1ABC")));

    FT2LinkQmlAdapter caller;
    FT2LinkQmlAdapter answerer;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    answerer.setLocalStation ("K1ABC", "FN42", "Ann");
    answerer.setLocalCapabilities (true, true, true, true, 2, 0);
    QVERIFY (answerer.addBlockedCall (QStringLiteral ("IU8LMC"))
                 .value (QStringLiteral ("ok")).toBool ());

    QVERIFY (caller.observeStation (
        "K1ABC", "FN42", "Ann", true, true, true, true, true, 2, 0, 2000));
    QByteArray const hello = caller.startSessionHelloBytes ("K1ABC", 2100);
    QVERIFY (!hello.isEmpty ());
    QByteArray const ack = answerer.answerHelloBytes ("IU8LMC", hello, 2200);
    QVERIFY (!ack.isEmpty ());
    quint16 const sessionId = answerer.activeSessionId ();
    QCOMPARE (answerer.sessionInfo (sessionId).value (
                  QStringLiteral ("stateName")).toString (),
              QStringLiteral ("Rejected"));
    QVERIFY (answerer.lastError ().contains (QStringLiteral ("blocked")));

    QVERIFY (!caller.receiveHelloAckBytes (ack, 2300));
    QCOMPARE (caller.sessionInfo (caller.activeSessionId ()).value (
                  QStringLiteral ("stateName")).toString (),
              QStringLiteral ("Rejected"));
    QVERIFY (caller.lastError ().contains (
        QStringLiteral ("rejected"), Qt::CaseInsensitive));

    QVERIFY (!answerer.observeStation (
        "IU8LMC", "JN70", "Salvo", true, true, true, true, true, 2, 0, 2400));
    QVERIFY (answerer.activeStations (2500, 1000, true).isEmpty ());
  }

  void adifLogWriterCreatesWatchableFile ()
  {
    QTemporaryDir tempDir;
    QVERIFY (tempDir.isValid ());
    QString const adifPath = tempDir.filePath (
        QStringLiteral ("ft2link_qso_log.adi"));

    FT2LinkQmlAdapter caller;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    quint16 const sessionId =
        connectWideSession (caller, "K1ABC", "FN42", 1000);
    QVERIFY (sessionId != 0u);
    QVERIFY (caller.queueOutgoingText (
        sessionId, QStringLiteral ("hello"), 1100));
    QVERIFY (caller.closeSession (sessionId, 1200));

    QVariantMap const written = caller.writeAdifLogFile (adifPath);
    QVERIFY (written.value ("ok").toBool ());
    QCOMPARE (written.value ("path").toString (), adifPath);
    QVERIFY (written.value ("bytes").toULongLong () > 0ull);
    QCOMPARE (written.value ("qsoCount").toULongLong (), 1ull);
    QVERIFY (QFile::exists (adifPath));

    QFile file {adifPath};
    QVERIFY (file.open (QIODevice::ReadOnly));
    QString const adif = QString::fromUtf8 (file.readAll ());
    QVERIFY (adif.contains (QStringLiteral ("<ADIF_VER:5>3.1.4")));
    QVERIFY (adif.contains (QStringLiteral ("<CALL:5>K1ABC")));
    QVERIFY (adif.contains (QStringLiteral ("<APP_DECODIUM_MODE:8>FT2-LINK")));
  }

  void logbookOutboxQueuesMarksAndPersists ()
  {
    QTemporaryDir tempDir;
    QVERIFY (tempDir.isValid ());
    QString const storePath = tempDir.filePath (
        QStringLiteral ("ft2link_store.json"));

    FT2LinkQmlAdapter caller;
    caller.setLocalStorePath (storePath);
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    quint16 const sessionId =
        connectWideSession (caller, "K1ABC", "FN42", 1000);
    QVERIFY (sessionId != 0u);
    QVERIFY (caller.queueOutgoingText (
        sessionId, QStringLiteral ("log me"), 1100));
    QVERIFY (caller.closeSession (sessionId, 1200));

    QSignalSpy outboxSpy {
        &caller, &FT2LinkQmlAdapter::logbookOutboxChanged};
    QVariantMap queued = caller.queueLogbookUpload (
        sessionId, QStringLiteral ("qrz"), 1300);
    QVERIFY (queued.value (QStringLiteral ("ok")).toBool ());
    QVERIFY (queued.value (QStringLiteral ("queued")).toBool ());
    QCOMPARE (queued.value (QStringLiteral ("target")).toString (),
              QStringLiteral ("QRZ"));
    QCOMPARE (caller.logbookOutboxCount (), 1);
    QCOMPARE (outboxSpy.size (), 1);

    QVariantMap duplicate = caller.queueLogbookUpload (
        sessionId, QStringLiteral ("QRZ"), 1400);
    QVERIFY (duplicate.value (QStringLiteral ("ok")).toBool ());
    QVERIFY (duplicate.value (QStringLiteral ("duplicate")).toBool ());
    QCOMPARE (caller.logbookOutboxCount (), 1);

    quint32 const uploadId =
        queued.value (QStringLiteral ("id")).toUInt ();
    QVariantMap payload = caller.logbookUploadPayload (uploadId);
    QVERIFY (payload.value (QStringLiteral ("ok")).toBool ());
    QCOMPARE (payload.value (QStringLiteral ("remoteCall")).toString (),
              QStringLiteral ("K1ABC"));
    QVERIFY (payload.value (QStringLiteral ("adif")).toString ().contains (
        QStringLiteral ("<CALL:5>K1ABC")));
    QVERIFY (!payload.value (QStringLiteral ("adifSha256")).toString ().isEmpty ());

    QVariantMap marked = caller.markLogbookUpload (
        uploadId,
        QStringLiteral ("submitted"),
        QStringLiteral ("QRZ Logbook"),
        1500);
    QVERIFY (marked.value (QStringLiteral ("ok")).toBool ());
    QCOMPARE (marked.value (QStringLiteral ("state")).toString (),
              QStringLiteral ("Submitted"));
    QVERIFY (caller.logbookOutboxText ().contains (
        QStringLiteral ("Submitted QRZ K1ABC")));
    QVariantMap stats = caller.statistics ();
    QCOMPARE (stats.value (QStringLiteral ("logbookOutboxTotal")).toULongLong (),
              1ull);
    QCOMPARE (stats.value (QStringLiteral ("logbookSubmitted")).toULongLong (),
              1ull);
    QCOMPARE (caller.localStoreAudit ().value (
                  QStringLiteral ("logbookOutboxCount")).toULongLong (),
              1ull);

    QVERIFY (caller.saveLocalStore ());
    FT2LinkQmlAdapter restored;
    restored.setLocalStorePath (storePath);
    QVERIFY (restored.loadLocalStore ());
    QCOMPARE (restored.logbookOutboxCount (), 1);
    QVariantList restoredOutbox = restored.logbookOutbox ();
    QCOMPARE (restoredOutbox.size (), 1);
    QVariantMap restoredItem = restoredOutbox.first ().toMap ();
    QCOMPARE (restoredItem.value (QStringLiteral ("id")).toUInt (),
              uploadId);
    QCOMPARE (restoredItem.value (QStringLiteral ("state")).toString (),
              QStringLiteral ("Submitted"));
    QVERIFY (restored.logsBundleText ().contains (
        QStringLiteral ("LOGBOOK OUTBOX")));

    QVariantMap sent = restored.markLogbookUpload (
        uploadId, QStringLiteral ("sent"), QStringLiteral ("done"), 1600);
    QVERIFY (sent.value (QStringLiteral ("ok")).toBool ());
    QCOMPARE (sent.value (QStringLiteral ("state")).toString (),
              QStringLiteral ("Sent"));
    restored.clearLogbookOutbox ();
    QCOMPARE (restored.logbookOutboxCount (), 0);
  }

  void cqSlotBeaconCarriesSlotMetadata ()
  {
    decodium::ft2link::FT2LinkAppModel sender {
      decodium::ft2link::StationIdentity {"IU8LMC", "JN70", "Salvo"}};
    decodium::ft2link::Frame const beacon =
        sender.makeLocalBeaconFrame (true, -3, 750);

    decodium::ft2link::FT2LinkAppModel receiver {
      decodium::ft2link::StationIdentity {"K1ABC", "FN42", "Ann"}};
    decodium::ft2link::StationAdvertisement advertisement;
    QVERIFY (receiver.observeBeacon (beacon, 1000u, &advertisement));
    QCOMPARE (QString::fromStdString (advertisement.station.call),
              QStringLiteral ("IU8LMC"));
    QVERIFY (advertisement.cq);
    QCOMPARE (advertisement.cqSlotId, -3);
    QCOMPARE (advertisement.cqSlotSizeHz, 750);
    QCOMPARE (advertisement.cqSlotOffsetHz, -2250);

    FT2LinkQmlAdapter adapter;
    adapter.setLocalStation ("K1ABC", "FN42", "Ann");
    QVERIFY (adapter.ingestRadioFrameBytes (
        frameBytes (beacon), QStringLiteral ("IU8LMC"), 1000u, false));
    QVariantList const active = adapter.activeStations (2000u, 300000u, true);
    QCOMPARE (active.size (), 1);
    QVariantMap const station = active[0].toMap ();
    QCOMPARE (station.value ("cqSlotId").toInt (), -3);
    QCOMPARE (station.value ("cqSlotOffsetHz").toInt (), -2250);
    QCOMPARE (station.value ("cqSlotSizeHz").toInt (), 750);
    QCOMPARE (station.value ("cqSlotLabel").toString (), QStringLiteral ("S-3"));
    QVariantMap const capabilities = station.value ("capabilities").toMap ();
    QVERIFY (capabilities.value ("supportsW2300").toBool ());
    QVERIFY (capabilities.value ("supportsW2300Ultra").toBool ());
    QVERIFY (capabilities.value ("supportsQsy").toBool ());
    QVERIFY (capabilities.value ("beaconSummary").toString ().contains (
        QStringLiteral ("CHAT")));

    decodium::ft2link::Frame const specialBeacon =
        sender.makeLocalBeaconFrame (true, 1, 750, "NET", "JN71");
    QVERIFY (adapter.ingestRadioFrameBytes (
        frameBytes (specialBeacon), QStringLiteral ("IU8LMC"), 2200u, false));
    QVariantList const specialActive =
        adapter.activeStations (2300u, 300000u, true);
    QCOMPARE (specialActive.size (), 1);
    QVariantMap const specialStation = specialActive[0].toMap ();
    QCOMPARE (specialStation.value ("cqType").toString (),
              QStringLiteral ("NET"));
    QCOMPARE (specialStation.value ("cqLocator").toString (),
              QStringLiteral ("JN71"));
    QCOMPARE (specialStation.value ("locator").toString (),
              QStringLiteral ("JN71"));
    QCOMPARE (specialStation.value ("cqSlotId").toInt (), 1);
    QCOMPARE (specialStation.value ("cqSlotOffsetHz").toInt (), 750);
    QCOMPARE (adapter.beaconHistoryCount (), 2);
    QVariantList const history = adapter.beaconHistory ();
    QCOMPARE (history.first ().toMap ().value ("cqType").toString (),
              QStringLiteral ("NET"));
    QCOMPARE (history.first ().toMap ().value ("cqSlotLabel").toString (),
              QStringLiteral ("S+1"));
    QVERIFY (history.first ().toMap ().value (
        "capabilitySummary").toString ().contains (QStringLiteral ("W2300")));
    QVERIFY (adapter.beaconHistoryText ().contains (
        QStringLiteral ("NET | IU8LMC")));
  }

  void adaptiveTxOutcomeUsesMatchingAttempt ()
  {
    using namespace decodium::ft2link;
    FT2LinkQmlAdapter adapter;
    BurstId local{{'T','X','1'}}, remote{{'R','X','1'}};
    auto& state = adapter.m_adaptiveOutbound[123];
    state.sender.reset (new BurstOutbound (123, local, remote, false));
    QVERIFY (state.sender->begin (std::vector<std::uint8_t> {'h','e','l','l','o'}));
    QSignalSpy spy {&adapter, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QVERIFY (adapter.queueAdaptiveAttempt (123, 1000));
    QTRY_COMPARE_WITH_TIMEOUT (spy.size (), 1, 5000);
    QVariantMap plan = spy.takeFirst ()[2].toMap ();
    QVariantMap stale = plan;
    stale.insert (QStringLiteral ("adaptiveAttemptId"), plan.value (QStringLiteral ("adaptiveAttemptId")).toULongLong () + 1);
    auto const busyUntil = adapter.m_radioTxBusyUntilMs;
    adapter.notifyRadioTxOutcome (stale, false);
    QCOMPARE (adapter.m_radioTxBusyUntilMs, busyUntil);
    adapter.notifyRadioTxOutcome (stale, true);
    QVERIFY (state.sender->state () == BurstOutboundState::Queued);
    adapter.notifyRadioTxOutcome (plan, true);
    QVERIFY (state.sender->state () == BurstOutboundState::AwaitingAck);
    QVERIFY (state.sender->deadlineMs () > 0);
    auto const deadline = state.sender->deadlineMs ();
    adapter.notifyRadioTxOutcome (plan, true);
    QCOMPARE (state.sender->deadlineMs (), deadline);
    adapter.notifyRadioTxFinished ();
  }

  void adaptiveTxFailureRetriesAfterQueueRelease ()
  {
    using namespace decodium::ft2link;
    FT2LinkQmlAdapter adapter;
    BurstId local{{'T','X','1'}}, remote{{'R','X','1'}};
    auto& state = adapter.m_adaptiveOutbound[123];
    state.sender.reset (new BurstOutbound (123, local, remote, false));
    QVERIFY (state.sender->begin (std::vector<std::uint8_t> {'h','i'}));
    QSignalSpy spy {&adapter, &FT2LinkQmlAdapter::radioTxAudioRequested};
    connect (&adapter, &FT2LinkQmlAdapter::radioTxAudioRequested, &adapter,
             [&adapter, &spy] (QString const&, QVector<float> const&, QVariantMap const& plan) {
               if (spy.size () == 1) {
                 adapter.notifyRadioTxOutcome (plan, false);
               }
             });
    QVERIFY (adapter.queueAdaptiveAttempt (123, 1000));
    QTRY_COMPARE_WITH_TIMEOUT (spy.size (), 2, 3000);
    QVERIFY (state.sender->state () == BurstOutboundState::Queued);
    QVERIFY (spy[0][2].toMap ().value ("adaptiveAttemptId") != spy[1][2].toMap ().value ("adaptiveAttemptId"));
  }

  void adaptiveAudioPreparationRunsOffUiThread ()
  {
    using namespace decodium::ft2link;
    FT2LinkQmlAdapter adapter;
    BurstId local{{'T','X','1'}}, remote{{'R','X','1'}};
    auto& state = adapter.m_adaptiveOutbound[123];
    state.sender.reset (new BurstOutbound (123, local, remote, false));
    QVERIFY (state.sender->begin (std::vector<std::uint8_t> {'h','i'}));
    BurstAttempt first{}; std::vector<float> audio;
    QVERIFY (state.sender->prepare (&first, &audio, 12000));
    QVERIFY (state.sender->playbackFailed ()); // Next opening uses the long profile.
    QSignalSpy spy {&adapter, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QElapsedTimer elapsed; elapsed.start ();
    QVERIFY (adapter.queueAdaptiveAttempt (123, 1000));
    QVERIFY2 (elapsed.elapsed () < 100, "burst generation blocked the UI thread");
    QTRY_COMPARE_WITH_TIMEOUT (spy.size (), 1, 10000);
    QVERIFY (spy[0][2].toMap ().value ("audioSeconds").toDouble () > 40.0);
  }

  void adaptiveAckIsDecodedFromIncomingChunks ()
  {
    using namespace decodium::ft2link;
    FT2LinkQmlAdapter adapter;
    adapter.startDecodeWorker ();
    BurstId local{{'T','X','1'}}, remote{{'R','X','1'}};
    auto& state = adapter.m_adaptiveOutbound[123];
    state.sender.reset (new BurstOutbound (123, local, remote, false));
    QVERIFY (state.sender->begin (std::vector<std::uint8_t> {'h','i'}));
    QSignalSpy spy {&adapter, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QVERIFY (adapter.queueAdaptiveAttempt (123, 1000));
    QTRY_COMPARE_WITH_TIMEOUT (spy.size (), 1, 5000);
    auto const plan = spy.takeFirst ()[2].toMap ();
    adapter.notifyRadioTxOutcome (plan, true);
    auto const attempt = state.sender->currentAttempt ();
    auto send = [&adapter] (std::vector<float> const& audio) {
      QVector<short> pcm; pcm.reserve (static_cast<qsizetype> (audio.size ()) + 2400);
      pcm.fill (0, 1200);
      for (float sample : audio) pcm.push_back (static_cast<short> (qBound (-32768, qRound (sample * 8000.0), 32767)));
      for (int i=0; i<1200; ++i) pcm.push_back (0);
      for (qsizetype offset=0; offset<pcm.size (); offset+=1200)
        adapter.ingestRxSamples (pcm.mid (offset, 1200), QString {},
            static_cast<quint64> (QDateTime::currentMSecsSinceEpoch ()));
    };
    auto wrong = attempt.expectedAck; wrong[4] ^= 1;
    send (weakEnvelopeToAudio (acknowledgementWave (wrong, 0), 12000));
    QTRY_VERIFY_WITH_TIMEOUT (!state.ackScanActive, 10000);
    QVERIFY (state.sender->state () == BurstOutboundState::AwaitingAck);
    send (weakEnvelopeToAudio (acknowledgementWave (attempt.expectedAck, 0), 12000));
    QTRY_VERIFY_WITH_TIMEOUT (state.sender->state () == BurstOutboundState::Delivered, 10000);
  }

  void adaptiveWeakWorkerDeliversAndAcknowledgesOnce ()
  {
    using namespace decodium::ft2link;
    qRegisterMetaType<QVector<float>> ("QVector<float>");
    FT2LinkDecodeWorker worker;
    BurstId remote{{'T','X','1'}}, local{{'R','X','1'}};
    worker.configureAdaptiveRx (123, remote, local, true);
    QSignalSpy spy {&worker, &FT2LinkDecodeWorker::adaptiveWeakReceived};
    std::vector<std::uint8_t> message {'h','e','l','l','o'};
    auto packet=burstHello (123, remote, local, message, 0);
    auto wave=weakAudioEncode (packet, 0, 0, 12000);
    quint64 now=1000;
    auto feed=[&] {
      QVector<short> pcm; pcm.fill (0, 2400);
      for (float sample : wave) pcm.push_back (static_cast<short> (qBound (-32768, qRound (sample * 8000.0), 32767)));
      for (int i=0; i<72000; ++i) pcm.push_back (0);
      for (qsizetype offset=0; offset<pcm.size (); offset+=6000, now+=500)
        worker.processChunk (pcm.mid (offset, 6000), QString {}, now, false);
    };
    feed (); QCOMPARE (spy.size (), 1);
    QCOMPARE (spy[0][0].toUInt (), 123u);
    QCOMPARE (spy[0][1].toByteArray (), QByteArray ("hello"));
    QVERIFY (!qvariant_cast<QVector<float>> (spy[0][2]).isEmpty ());
    QVERIFY (!spy[0][3].toBool ());
    feed (); QCOMPARE (spy.size (), 2);
    QVERIFY (spy[1][1].toByteArray ().isEmpty ());
    QVERIFY (spy[1][3].toBool ());
    worker.configureAdaptiveRx (123, remote, local, false);
    feed (); QCOMPARE (spy.size (), 2);
  }

  void adaptiveWeakSessionReceivesAudioAndQueuesAck ()
  {
    using namespace decodium::ft2link;
    FT2LinkQmlAdapter caller, receiver;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    receiver.setLocalStation ("K1ABC", "FN42", "Ann");
    auto callerCaps=caller.m_model.localCapabilities ();callerCaps.supportsAdaptiveBurst=true;caller.m_model.setLocalCapabilities (callerCaps);
    auto receiverCaps=receiver.m_model.localCapabilities ();receiverCaps.supportsAdaptiveBurst=true;receiver.m_model.setLocalCapabilities (receiverCaps);
    QVERIFY (caller.observeStation ("K1ABC", "FN42", "", true, true, true, true, true, 2, 0, 1000));
    auto hello=caller.startSessionHelloBytes ("K1ABC", 1001);QVERIFY (!hello.isEmpty ());
    auto ack=receiver.answerHelloBytes ("IU8LMC", hello, 1002);QVERIFY (!ack.isEmpty ());
    QVERIFY (caller.receiveHelloAckBytes (ack, 1003));
    quint16 const session=caller.activeSessionId ();
    QVERIFY (receiver.m_model.session (session)->negotiated.adaptiveBurst);
    BurstId source{},destination{};QVERIFY (burstStationPair ("IU8LMC", "K1ABC", &source, &destination));
    auto packet=burstHello (session, source, destination, std::vector<std::uint8_t> {'h','e','l','l','o'}, 0);
    auto wave=weakAudioEncode (packet, 0, 0, 12000);
    QVector<short> pcm;pcm.fill (0, 2400);
    for (float sample : wave) pcm.push_back (static_cast<short> (qBound (-32768, qRound (sample * 8000.0), 32767)));
    for (int i=0; i<72000; ++i) pcm.push_back (0);
    QSignalSpy radioSpy {&receiver, &FT2LinkQmlAdapter::radioTxAudioRequested};
    receiver.startDecodeWorker ();
    for (qsizetype offset=0; offset<pcm.size (); offset+=6000)
      receiver.ingestRxSamples (pcm.mid (offset, 6000), QString {}, static_cast<quint64> (QDateTime::currentMSecsSinceEpoch ()));
    QTRY_COMPARE_WITH_TIMEOUT (receiver.messages (session).size (), 1, 15000);
    QCOMPARE (receiver.messages (session).first ().toMap ().value ("text").toString (), QStringLiteral ("hello"));
    QTRY_COMPARE_WITH_TIMEOUT (radioSpy.size (), 1, 5000);
    QCOMPARE (radioSpy[0][2].toMap ().value ("kind").toString (), QStringLiteral ("ADAPTIVE_ACK"));
    receiver.notifyRadioTxFinished ();
  }

  void adaptiveChatWaitsForScheduledHelloAck ()
  {
    FT2LinkQmlAdapter caller, answerer;
    caller.setLocalStation ("TESTA", "JM75", "A");
    answerer.setLocalStation ("TESTB", "FN42", "B");
    auto now = [] { return static_cast<quint64> (QDateTime::currentMSecsSinceEpoch ()); };
    QVERIFY (caller.observeStation ("TESTB", "FN42", "", true, true, true, true, true, 2, 0, now ()));
    QByteArray const hello = caller.startSessionHelloBytes ("TESTB", now ());
    QVERIFY (!hello.isEmpty ());
    QSignalSpy tx {&answerer, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QVERIFY (answerer.ingestRadioFrameBytes (hello, "TESTA", now (), true));
    quint16 const session = answerer.activeSessionId ();
    QVERIFY (answerer.m_model.session (session)->negotiated.adaptiveBurst);

    // The operator sees a connected session while HELLO_ACK is still waiting
    // for the original caller to switch back to RX.
    answerer.setRadioTxArmed (true);
    QVERIFY (answerer.transmitPreparedRadioTxAudio (session, "ciao", now ()));
    QVariantMap plan;
    QVERIFY (takeRadioRequest (tx, nullptr, &plan));
    QCOMPARE (plan.value ("kind").toString (), QStringLiteral ("HELLO_ACK"));
    QVERIFY (tx.isEmpty ());
    answerer.notifyRadioTxFinished ();
    QVERIFY (takeRadioRequest (tx, nullptr, &plan));
    QCOMPARE (plan.value ("kind").toString (), QStringLiteral ("ADAPTIVE_DATA"));
    QCOMPARE (plan.value ("sessionId").toUInt (), session);
    QVERIFY (tx.isEmpty ());
  }

  void adaptiveAckReservesTurnaroundAheadOfReadyData ()
  {
    FT2LinkQmlAdapter adapter;
    QSignalSpy tx {&adapter, &FT2LinkQmlAdapter::radioTxAudioRequested};
    auto now = [] { return static_cast<quint64> (QDateTime::currentMSecsSinceEpoch ()); };
    quint16 const session = 42;
    QVector<float> const samples (4800, 0.1f);
    QVariantMap plan {{"sessionId", session}, {"audioSeconds", 0.1}, {"kind", "ADAPTIVE_DATA"}};
    // Queue an already eligible DATA behind a previous playback. A new ACK
    // must reserve the channel even during its own mandatory turnaround.
    adapter.m_radioTxBusyUntilMs = now () + 5000;
    adapter.enqueueRadioTx ("DATA", samples, plan, 1000, false, session, false);
    plan.insert ("kind", "ADAPTIVE_ACK");
    quint64 const receivedAt = now ();
    adapter.enqueueRadioTx ("ACK", samples, plan, receivedAt, true, session, false);
    adapter.notifyRadioTxFinished ();
    QVERIFY (tx.isEmpty ());
    QVariantMap first;
    QVERIFY (takeRadioRequest (tx, nullptr, &first));
    QCOMPARE (first.value ("kind").toString (), QStringLiteral ("ADAPTIVE_ACK"));
    QVERIFY (now () >= receivedAt + 1200);
    QVERIFY (tx.isEmpty ());
    adapter.notifyRadioTxFinished ();
    QVariantMap second;
    QVERIFY (takeRadioRequest (tx, nullptr, &second));
    QCOMPARE (second.value ("kind").toString (), QStringLiteral ("ADAPTIVE_DATA"));
    QVERIFY (tx.isEmpty ());
  }

  void adaptiveDataWaitsForBridgeBeyondPlaybackEstimate ()
  {
    bool busy = false;
    FT2LinkQmlAdapter adapter;
    adapter.setRadioTxBusyProbe ([&busy] { return busy; });
    QSignalSpy tx {&adapter, &FT2LinkQmlAdapter::radioTxAudioRequested};
    quint16 const session = 42;
    QVector<float> const samples (4800, 0.1f);
    QVariantMap const plan {{"sessionId", session}, {"audioSeconds", 0.1}, {"kind", "ADAPTIVE_DATA"}};
    adapter.enqueueRadioTx ("first", samples, plan, 1000, false, session, false);
    QCOMPARE (tx.size (), 1);
    busy = true;
    adapter.enqueueRadioTx ("second", samples, plan, 1001, false, session, false);
    // Expire the fallback estimate while the bridge is still playing audio.
    adapter.m_radioTxBusyUntilMs = static_cast<quint64> (QDateTime::currentMSecsSinceEpoch ()) - 1;
    adapter.drainRadioTxQueue (0);
    QCOMPARE (tx.size (), 1);
    busy = false;
    adapter.notifyRadioTxFinished ();
    QTRY_COMPARE_WITH_TIMEOUT (tx.size (), 2, 3000);
    QCOMPARE (tx.last ()[0].toString (), QStringLiteral ("second"));
  }

  void adaptiveRetryWaitsForFinalIncomingBlock ()
  {
    FT2LinkQmlAdapter a, b;
    a.setLocalStation ("TESTA", "JM75", "A");
    b.setLocalStation ("TESTB", "FN42", "B");
    QVERIFY (a.observeStation ("TESTB", "FN42", "", true, true, true, true, true, 2, 0, 1000));
    auto hello = a.startSessionHelloBytes ("TESTB", 1001);
    auto answer = b.answerHelloBytes ("TESTA", hello, 1002);
    QVERIFY (a.receiveHelloAckBytes (answer, 1003));
    quint16 const session = a.activeSessionId ();
    QSignalSpy tx {&a, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QVector<float> const samples (4800, 0.1f);
    QVariantMap const retry {{"sessionId", session}, {"audioSeconds", 0.1}, {"kind", "ADAPTIVE_DATA"}};
    // A's previous ACK was lost. While B is sending a multi-block reply
    // only its ACKs can go out, even with no energy above the LBT floor.
    a.onAdaptiveWeakReceived (session, {}, samples, false, 1004, false);
    QCOMPARE (tx.size (), 1);
    QCOMPARE (tx.takeFirst ()[2].toMap ().value ("kind").toString (), QStringLiteral ("ADAPTIVE_ACK"));
    a.enqueueRadioTx ("retry", samples, retry, 1005, false, session, false);
    a.notifyRadioTxFinished ();
    QVERIFY (tx.isEmpty ());
    a.onAdaptiveWeakReceived (session, {}, samples, true, 1006, false);
    QTRY_COMPARE_WITH_TIMEOUT (tx.size (), 1, 1000);
    QCOMPARE (tx.takeFirst ()[2].toMap ().value ("kind").toString (), QStringLiteral ("ADAPTIVE_ACK"));
    a.notifyRadioTxFinished ();
    QVERIFY (tx.isEmpty ());
    a.onAdaptiveWeakReceived (session, "ciao TESTA", samples, false, 1007, true);
    QTRY_COMPARE_WITH_TIMEOUT (tx.size (), 1, 1000);
    QCOMPARE (tx.takeFirst ()[2].toMap ().value ("kind").toString (), QStringLiteral ("ADAPTIVE_ACK"));
    a.notifyRadioTxFinished ();
    QCOMPARE (tx.size (), 1);
    QCOMPARE (tx.takeFirst ()[0].toString (), QStringLiteral ("retry"));
    QCOMPARE (a.messages (session).size (), 1);
  }

  void adaptiveChatImmediateReplyThroughAudioChunks ()
  {
    SKIP_IF_SLOW ();
    FT2LinkQmlAdapter a, b;
    a.setLocalStation ("TESTA", "JM75", "A");
    b.setLocalStation ("TESTB", "FN42", "B");
    auto now = [] { return static_cast<quint64> (QDateTime::currentMSecsSinceEpoch ()); };
    QVERIFY (a.observeStation ("TESTB", "FN42", "", true, true, true, true, true, 2, 0, now ()));
    auto const hello = a.startSessionHelloBytes ("TESTB", now ());
    auto const ack = b.answerHelloBytes ("TESTA", hello, now ());
    QVERIFY (a.receiveHelloAckBytes (ack, now ()));
    quint16 const session = a.activeSessionId ();
    QVERIFY (a.m_model.session (session)->negotiated.adaptiveBurst);
    a.startDecodeWorker ();
    b.startDecodeWorker ();
    QSignalSpy txA {&a, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QSignalSpy txB {&b, &FT2LinkQmlAdapter::radioTxAudioRequested};
    auto cross = [&] (QSignalSpy& tx, FT2LinkQmlAdapter& from, FT2LinkQmlAdapter& to, QString const& kind) {
      QVector<float> audio;
      QVariantMap plan;
      QVERIFY (takeRadioRequest (tx, &audio, &plan));
      QCOMPARE (plan.value ("kind").toString (), kind);
      QCOMPARE (plan.value ("sessionId").toUInt (), session);
      QVERIFY (txA.isEmpty () && txB.isEmpty ());
      from.notifyRadioTxOutcome (plan, true);
      from.notifyRadioTxFinished ();
      // 48 kHz mono playback to the other adapter's 12 kHz capture path.
      // Keep the synthetic signal below the generic busy-channel threshold.
      QVector<short> pcm;
      for (qsizetype i = 0; i < audio.size (); i += 4)
        pcm.append (static_cast<short> (qRound (audio[i] * 8000.0)));
      pcm.resize (pcm.size () + 6000);
      for (qsizetype i = 0; i < pcm.size (); i += 1200)
        to.ingestRxSamples (pcm.mid (i, 1200), {}, now ());
    };

    a.setRadioTxArmed (true);
    QVERIFY (a.transmitPreparedRadioTxAudio (session, "ciao", now ()));
    cross (txA, a, b, "ADAPTIVE_DATA");
    QTRY_COMPARE_WITH_TIMEOUT (b.messages (session).size (), 1, 5000);
    QCOMPARE (b.messages (session).first ().toMap ().value ("text").toString (), QStringLiteral ("ciao"));
    // Reply before the first automatic ACK has finished. The reply must not
    // replace the ACK, nor must either station restart the previous transfer.
    b.setRadioTxArmed (true);
    QVERIFY (b.transmitPreparedRadioTxAudio (session, "ricevuto", now ()));
    cross (txB, b, a, "ADAPTIVE_ACK");
    auto delivery = [session] (FT2LinkQmlAdapter& station, int index) {
      return station.messages (session).value (index).toMap ().value ("deliveryName").toString ();
    };
    QTRY_COMPARE_WITH_TIMEOUT (delivery (a, 0), QStringLiteral ("Delivered"), 5000);
    cross (txB, b, a, "ADAPTIVE_DATA");
    QTRY_COMPARE_WITH_TIMEOUT (a.messages (session).size (), 2, 5000);
    QCOMPARE (a.messages (session).last ().toMap ().value ("text").toString (), QStringLiteral ("ricevuto"));
    cross (txA, a, b, "ADAPTIVE_ACK");
    QTRY_COMPARE_WITH_TIMEOUT (delivery (b, 1), QStringLiteral ("Delivered"), 5000);
    QCOMPARE (delivery (b, 0), QStringLiteral ("Received"));
    QCOMPARE (delivery (a, 1), QStringLiteral ("Received"));
    QCOMPARE (a.messages (session).size (), 2);
    QCOMPARE (b.messages (session).size (), 2);
    QVERIFY (txA.isEmpty () && txB.isEmpty ());
  }

  void adaptiveChatRoundTripThroughAudioChunks ()
  {
    SKIP_IF_SLOW ();
    FT2LinkQmlAdapter caller, receiver;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    receiver.setLocalStation ("K1ABC", "FN42", "Ann");
    QVERIFY (caller.observeStation ("K1ABC", "FN42", "", true, true, true, true, true, 2, 0, 1000));
    auto hello=caller.startSessionHelloBytes ("K1ABC", 1001);QVERIFY (!hello.isEmpty ());
    auto ack=receiver.answerHelloBytes ("IU8LMC", hello, 1002);QVERIFY (!ack.isEmpty ());
    QVERIFY (caller.receiveHelloAckBytes (ack, 1003));quint16 const session=caller.activeSessionId ();
    QVERIFY (caller.m_model.session (session)->negotiated.adaptiveBurst);
    QVERIFY (receiver.m_model.session (session)->negotiated.adaptiveBurst);
    caller.startDecodeWorker ();receiver.startDecodeWorker ();
    QSignalSpy tx {&caller, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QSignalSpy rx {&receiver, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QString const message=QStringLiteral ("Hello adaptive FT2-Link 123456789");
    QVERIFY (caller.prepareRadioTxAudio (session, message, 1999));
    QVERIFY (caller.lastRadioTxPlan ().value ("adaptive").toBool ());
    QVERIFY (caller.lastRadioTxPlan ().value ("ok").toBool ());
    QVERIFY (caller.lastRadioTxPlan ().value ("preparationPending").toBool ());
    caller.setRadioTxArmed (true);QVERIFY (caller.transmitPreparedRadioTxAudio (session, message, 2000));
    QVERIFY (!caller.applicationRadioTxReady (session));
    QCOMPARE (caller.messages (session).first ().toMap ().value ("deliveryName").toString (), QStringLiteral ("Pending"));
    auto feed=[](FT2LinkQmlAdapter& target,QVector<float> const& audio,int trailing) {
      QVector<short> pcm;pcm.fill (0, 1200);
      for (qsizetype i=0;i<audio.size ();i+=4)pcm.push_back (static_cast<short> (qBound (-32768, qRound (audio[i]*8000.0), 32767)));
      for (int i=0;i<trailing;++i)pcm.push_back (0);
      for (qsizetype i=0;i<pcm.size ();i+=6000)target.ingestRxSamples (pcm.mid (i,6000), QString {}, static_cast<quint64> (QDateTime::currentMSecsSinceEpoch ()));
    };
    for (int turn=0;turn<2;++turn) {
      QTRY_VERIFY_WITH_TIMEOUT (tx.size () > turn, 5000);
      auto txPlan=tx[turn][2].toMap ();auto samples=qvariant_cast<QVector<float>> (tx[turn][1]);
      QVERIFY (!caller.lastRadioTxPlan ().value ("preparationPending").toBool ());
      QCOMPARE (caller.lastRadioTxPlan ().value ("sampleCount").toULongLong (), static_cast<qulonglong> (samples.size ()));
      if (turn==1) QVERIFY (txPlan.value ("adaptiveMode").toInt () >= 6);
      caller.notifyRadioTxOutcome (txPlan, true);caller.notifyRadioTxFinished ();
      feed (receiver,samples,36000);
      QTRY_VERIFY_WITH_TIMEOUT (rx.size () > turn, 10000);
      auto ackSamples=qvariant_cast<QVector<float>> (rx[turn][1]);receiver.notifyRadioTxFinished ();
      feed (caller,ackSamples,6000);
    }
    QTRY_COMPARE_WITH_TIMEOUT (receiver.messages (session).size (), 1, 10000);
    QCOMPARE (receiver.messages (session).first ().toMap ().value ("text").toString (), message);
    QTRY_COMPARE_WITH_TIMEOUT (caller.messages (session).first ().toMap ().value ("deliveryName").toString (), QStringLiteral ("Delivered"), 10000);
    QVERIFY (caller.applicationRadioTxReady (session));
    QVariantMap fields;fields.insert (QStringLiteral ("subject"),QStringLiteral ("Test"));
    fields.insert (QStringLiteral ("message"),QStringLiteral ("Synthetic form"));
    caller.setRadioTxArmed (true);QVERIFY (caller.transmitFormRadio (session,"K1ABC","ICS213",fields,3000));
    int txIndex=2,rxIndex=2;
    for (int turn=0;turn<6 && caller.forms ().last ().toMap ().value ("state").toString ()!=QStringLiteral ("Delivered");++turn) {
      QTRY_VERIFY_WITH_TIMEOUT (tx.size () > txIndex, 10000);
      auto plan=tx[txIndex][2].toMap ();auto samples=qvariant_cast<QVector<float>> (tx[txIndex++][1]);
      caller.notifyRadioTxOutcome (plan,true);caller.notifyRadioTxFinished ();feed(receiver,samples,36000);
      QTRY_VERIFY_WITH_TIMEOUT (rx.size () > rxIndex, 15000);
      auto reply=qvariant_cast<QVector<float>> (rx[rxIndex++][1]);receiver.notifyRadioTxFinished ();feed(caller,reply,6000);
      QTRY_VERIFY_WITH_TIMEOUT (caller.forms ().last ().toMap ().value ("state").toString ()==QStringLiteral ("Delivered") || tx.size ()>txIndex,10000);
    }
    QCOMPARE (caller.forms ().last ().toMap ().value ("state").toString (),QStringLiteral ("Delivered"));
    QCOMPARE (receiver.forms ().size (),1);
    caller.setRadioTxArmed (true);QVERIFY (caller.transmitMailboxRadio (session,"K1ABC","Subject","Synthetic mail",4000));
    for (int turn=0;turn<6 && caller.mailbox ().last ().toMap ().value ("state").toString ()!=QStringLiteral ("Delivered");++turn) {
      QTRY_VERIFY_WITH_TIMEOUT (tx.size () > txIndex, 10000);
      auto plan=tx[txIndex][2].toMap ();auto samples=qvariant_cast<QVector<float>> (tx[txIndex++][1]);
      caller.notifyRadioTxOutcome (plan,true);caller.notifyRadioTxFinished ();feed(receiver,samples,36000);
      QTRY_VERIFY_WITH_TIMEOUT (rx.size () > rxIndex, 15000);
      auto reply=qvariant_cast<QVector<float>> (rx[rxIndex++][1]);receiver.notifyRadioTxFinished ();feed(caller,reply,6000);
      QTRY_VERIFY_WITH_TIMEOUT (caller.mailbox ().last ().toMap ().value ("state").toString ()==QStringLiteral ("Delivered") || tx.size ()>txIndex,10000);
    }
    QCOMPARE (caller.mailbox ().last ().toMap ().value ("state").toString (),QStringLiteral ("Delivered"));
    QCOMPARE (receiver.mailbox ().size (),1);
    caller.setRadioTxArmed (true);QVERIFY (caller.transmitFileRadio (session,"K1ABC","test.txt","Synthetic file",5000));
    for (int turn=0;turn<6 && caller.fileTransfers ().last ().toMap ().value ("state").toString ()!=QStringLiteral ("Delivered");++turn) {
      QTRY_VERIFY_WITH_TIMEOUT (tx.size () > txIndex, 10000);
      auto plan=tx[txIndex][2].toMap ();auto samples=qvariant_cast<QVector<float>> (tx[txIndex++][1]);
      caller.notifyRadioTxOutcome (plan,true);caller.notifyRadioTxFinished ();feed(receiver,samples,36000);
      QTRY_VERIFY_WITH_TIMEOUT (rx.size () > rxIndex, 15000);
      auto reply=qvariant_cast<QVector<float>> (rx[rxIndex++][1]);receiver.notifyRadioTxFinished ();feed(caller,reply,6000);
      QTRY_VERIFY_WITH_TIMEOUT (caller.fileTransfers ().last ().toMap ().value ("state").toString ()==QStringLiteral ("Delivered") || tx.size ()>txIndex,10000);
    }
    QCOMPARE (caller.fileTransfers ().last ().toMap ().value ("state").toString (),QStringLiteral ("Delivered"));
    QCOMPARE (receiver.fileTransfers ().size (),1);
    caller.setRadioTxArmed (true);QVERIFY (caller.transmitBulletinRadio (session,"NET","LabBBS","BBS OK",6000));
    for (int turn=0;turn<8 && caller.bulletins ().last ().toMap ().value ("state").toString ()!=QStringLiteral ("Delivered");++turn) {
      QTRY_VERIFY_WITH_TIMEOUT (tx.size () > txIndex, 10000);
      auto plan=tx[txIndex][2].toMap ();auto samples=qvariant_cast<QVector<float>> (tx[txIndex++][1]);
      caller.notifyRadioTxOutcome (plan,true);caller.notifyRadioTxFinished ();feed(receiver,samples,36000);
      QTRY_VERIFY_WITH_TIMEOUT (rx.size () > rxIndex, 15000);
      auto reply=qvariant_cast<QVector<float>> (rx[rxIndex++][1]);receiver.notifyRadioTxFinished ();feed(caller,reply,6000);
      QTRY_VERIFY_WITH_TIMEOUT (caller.bulletins ().last ().toMap ().value ("state").toString ()==QStringLiteral ("Delivered") || tx.size ()>txIndex,10000);
    }
    QCOMPARE (caller.bulletins ().last ().toMap ().value ("state").toString (),QStringLiteral ("Delivered"));
    QCOMPARE (receiver.bulletins ().size (),1);
    QCOMPARE (receiver.bulletins ().first ().toMap ().value ("body").toString (),QStringLiteral ("BBS OK"));
  }

  void adaptiveLongMessageRetriesLostAckWithoutDuplicate ()
  {
    SKIP_IF_SLOW ();
    FT2LinkQmlAdapter caller, receiver;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");receiver.setLocalStation ("K1ABC", "FN42", "Ann");
    auto a=caller.m_model.localCapabilities ();a.supportsAdaptiveBurst=true;caller.m_model.setLocalCapabilities (a);
    auto b=receiver.m_model.localCapabilities ();b.supportsAdaptiveBurst=true;receiver.m_model.setLocalCapabilities (b);
    QVERIFY (caller.observeStation ("K1ABC", "FN42", "", true, true, true, true, true, 2, 0, 1000));
    auto hello=caller.startSessionHelloBytes ("K1ABC",1001);auto ack=receiver.answerHelloBytes ("IU8LMC",hello,1002);
    QVERIFY (caller.receiveHelloAckBytes (ack,1003));quint16 const session=caller.activeSessionId ();
    QVERIFY (caller.m_model.session (session)->negotiated.qam1024);
    QVERIFY (receiver.m_model.session (session)->negotiated.qam1024);
    caller.startDecodeWorker ();receiver.startDecodeWorker ();
    QSignalSpy tx {&caller, &FT2LinkQmlAdapter::radioTxAudioRequested};QSignalSpy rx {&receiver, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QString const message(5000, QLatin1Char ('X'));
    caller.setRadioTxArmed (true);QVERIFY (caller.transmitPreparedRadioTxAudio (session,message,2000));
    auto feed=[](FT2LinkQmlAdapter& target,QVector<float> const& audio,int trailing) {
      QVector<short> pcm;pcm.fill (0,1200);for(qsizetype i=0;i<audio.size ();i+=4)pcm.push_back(static_cast<short>(qBound(-32768,qRound(audio[i]*8000.0),32767)));
      for(int i=0;i<trailing;++i)pcm.push_back(0);
      for(qsizetype i=0;i<pcm.size ();i+=6000)target.ingestRxSamples(pcm.mid(i,6000),QString{},static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()));
    };
    auto txToRx=[&](int turn){
      auto plan=tx[turn][2].toMap();auto audio=qvariant_cast<QVector<float>>(tx[turn][1]);
      caller.notifyRadioTxOutcome(plan,true);caller.notifyRadioTxFinished();feed(receiver,audio,36000);
    };
    auto ackToTx=[&](int turn){auto audio=qvariant_cast<QVector<float>>(rx[turn][1]);receiver.notifyRadioTxFinished();feed(caller,audio,6000);};
    QTRY_VERIFY_WITH_TIMEOUT (tx.size ()>=1, 10000);txToRx (0);
    QTRY_VERIFY_WITH_TIMEOUT (rx.size ()>=1, 10000);ackToTx (0);
    QTRY_VERIFY_WITH_TIMEOUT (tx.size ()>=2, 10000);
    QCOMPARE (tx[1][2].toMap ().value ("adaptiveMode").toInt (),16);
    txToRx (1);
    QTRY_VERIFY_WITH_TIMEOUT (rx.size ()>=2, 15000);receiver.notifyRadioTxFinished (); // Deliberately drop ACK.
    QTRY_COMPARE_WITH_TIMEOUT (receiver.messages (session).size (),1,10000);
    auto& outgoing=caller.m_adaptiveOutbound.at (session);
    QVERIFY (outgoing.sender->expire (outgoing.sender->deadlineMs ()));
    QVERIFY (caller.queueAdaptiveAttempt (session,2000));
    QTRY_VERIFY_WITH_TIMEOUT (tx.size ()>=3,10000);
    QCOMPARE (tx[2][2].toMap ().value ("adaptiveMode").toInt (),15);
    txToRx (2);
    QTRY_VERIFY_WITH_TIMEOUT (rx.size ()>=3,15000);ackToTx (2);
    QTRY_COMPARE_WITH_TIMEOUT (caller.messages (session).first ().toMap ().value ("deliveryName").toString (),QStringLiteral("Delivered"),10000);
    QCOMPARE (receiver.messages (session).size (),1);
    QCOMPARE (receiver.messages (session).first ().toMap ().value ("text").toString (),message);
  }

  void adaptiveWeakSignalRoundTrip ()
  {
    SKIP_IF_SLOW ();
    FT2LinkQmlAdapter caller, receiver;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");receiver.setLocalStation ("K1ABC", "FN42", "Ann");
    auto a=caller.m_model.localCapabilities ();a.supportsAdaptiveBurst=true;caller.m_model.setLocalCapabilities (a);
    auto b=receiver.m_model.localCapabilities ();b.supportsAdaptiveBurst=true;receiver.m_model.setLocalCapabilities (b);
    QVERIFY (caller.observeStation ("K1ABC", "FN42", "", true, true, true, true, true, 2, 0, 1000));
    auto hello=caller.startSessionHelloBytes ("K1ABC",1001);auto ack=receiver.answerHelloBytes ("IU8LMC",hello,1002);
    QVERIFY (caller.receiveHelloAckBytes (ack,1003));quint16 const session=caller.activeSessionId ();
    caller.startDecodeWorker ();receiver.startDecodeWorker ();
    QSignalSpy tx {&caller, &FT2LinkQmlAdapter::radioTxAudioRequested};QSignalSpy rx {&receiver, &FT2LinkQmlAdapter::radioTxAudioRequested};
    caller.setRadioTxArmed (true);QVERIFY (caller.transmitPreparedRadioTxAudio (session,"hello",2000));
    QTRY_VERIFY_WITH_TIMEOUT (tx.size ()>=1, 10000);
    caller.notifyRadioTxOutcome (tx[0][2].toMap (),true);caller.notifyRadioTxFinished ();
    auto& outgoing=caller.m_adaptiveOutbound.at (session);
    QVERIFY (outgoing.sender->expire (outgoing.sender->deadlineMs ()));
    QVERIFY (caller.queueAdaptiveAttempt (session,2000));
    QTRY_VERIFY_WITH_TIMEOUT (tx.size ()>=2, 10000);
    QCOMPARE (tx[1][2].toMap ().value ("adaptiveMode").toInt (),0);
    auto future=static_cast<quint64> (QDateTime::currentMSecsSinceEpoch ())+60000;
    QVERIFY (outgoing.sender->playbackFinished (future,3000));caller.notifyRadioTxFinished ();
    auto const attempt=outgoing.sender->currentAttempt ();
    outgoing.ackRequiredSamples=static_cast<qsizetype> (decodium::ft2link::acknowledgementWave (attempt.expectedAck,5).size ()*10);
    std::mt19937 rng(48152);std::normal_distribution<double> gaussian;
    auto feedNoisy=[&rng,&gaussian](FT2LinkQmlAdapter& target,QVector<float> const& audio) {
      double power=0.;for(qsizetype i=0;i<audio.size ();i+=4)power+=audio[i]*audio[i];power/=((audio.size ()+3)/4);
      double sigma=std::sqrt(power*12000.0/(2*2500.0)*std::pow(10.0,24.0/10.0));
      QVector<short> pcm;pcm.reserve (18000+audio.size()/4+72000);
      auto noise=[&] {return gaussian(rng)*sigma;};
      auto append=[&](double value){pcm.push_back(static_cast<short>(qBound(-32768,qRound(value*600.0),32767)));};
      for(int i=0;i<18000;++i)append(noise());
      for(qsizetype i=0;i<audio.size ();i+=4)append(audio[i]+noise());
      for(int i=0;i<72000;++i)append(noise());
      for(qsizetype i=0;i<pcm.size ();i+=6000)target.ingestRxSamples(pcm.mid(i,6000),QString{},static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()));
    };
    feedNoisy(receiver,qvariant_cast<QVector<float>>(tx[1][1]));
    QTRY_VERIFY_WITH_TIMEOUT (rx.size ()>=1, 30000);
    QCOMPARE (receiver.messages (session).size (),1);
    QCOMPARE (receiver.messages (session).first ().toMap ().value ("text").toString (),QStringLiteral("hello"));
    auto reply=qvariant_cast<QVector<float>>(rx[0][1]);receiver.notifyRadioTxFinished ();feedNoisy(caller,reply);
    QTRY_COMPARE_WITH_TIMEOUT (caller.messages (session).first ().toMap ().value ("deliveryName").toString (),QStringLiteral("Delivered"),30000);
  }

  void adaptiveNoisyAckBacklog ()
  {
    using namespace decodium::ft2link;
    FT2LinkQmlAdapter adapter;BurstId a{{'T','X','1'}},b{{'R','X','1'}};
    auto& state=adapter.m_adaptiveOutbound[123];state.sender.reset(new BurstOutbound(123,a,b,false));
    QVERIFY(state.sender->begin(std::vector<std::uint8_t>{'h','i'}));
    BurstAttempt first{};std::vector<float> audio;QVERIFY(state.sender->prepare(&first,&audio,12000));QVERIFY(state.sender->playbackFailed());
    BurstAttempt weak{};QVERIFY(state.sender->prepare(&weak,&audio,12000));QCOMPARE(weak.mode,0);
    QVERIFY(state.sender->playbackFinished(static_cast<quint64>(QDateTime::currentMSecsSinceEpoch())+60000,3000));
    state.attemptId=1;state.ackRequiredSamples=static_cast<qsizetype>(acknowledgementWave(weak.expectedAck,5).size()*10);
    auto wave=weakEnvelopeToAudio(acknowledgementWave(weak.expectedAck,5),12000);double power=0;for(float x:wave)power+=x*x;power/=wave.size();
    double sigma=std::sqrt(power*12000.0/(2*2500.0)*std::pow(10.0,24.0/10.0));std::mt19937 rng(48152);std::normal_distribution<double> normal;
    QVector<short> pcm;pcm.reserve(18000+wave.size()+72000);auto put=[&](double v){pcm.push_back(static_cast<short>(qBound(-32768,qRound(v*600),32767)));};
    for(int i=0;i<18000;++i)put(sigma*normal(rng));
    for(float v:wave)put(v+sigma*normal(rng));
    for(int i=0;i<72000;++i)put(sigma*normal(rng));
    for(qsizetype i=0;i<pcm.size();i+=6000)adapter.ingestAdaptiveAckSamples(pcm.mid(i,6000));
    QTRY_VERIFY_WITH_TIMEOUT(state.sender->state()==BurstOutboundState::Delivered,15000);
  }

  void adaptiveWeakRealtimeVirtualAudio ()
  {
    SKIP_IF_SLOW ();
    FT2LinkQmlAdapter caller,receiver;
    caller.setLocalStation ("IU8LMC","JN70","Salvo");receiver.setLocalStation ("K1ABC","FN42","Ann");
    auto a=caller.m_model.localCapabilities ();a.supportsAdaptiveBurst=true;caller.m_model.setLocalCapabilities(a);
    auto b=receiver.m_model.localCapabilities ();b.supportsAdaptiveBurst=true;receiver.m_model.setLocalCapabilities(b);
    QVERIFY(caller.observeStation("K1ABC","FN42","",true,true,true,true,true,2,0,1000));
    auto hello=caller.startSessionHelloBytes("K1ABC",1001);auto ack=receiver.answerHelloBytes("IU8LMC",hello,1002);
    QVERIFY(caller.receiveHelloAckBytes(ack,1003));quint16 const session=caller.activeSessionId();
    caller.startDecodeWorker();receiver.startDecodeWorker();
    QSignalSpy tx{&caller,&FT2LinkQmlAdapter::radioTxAudioRequested};QSignalSpy rx{&receiver,&FT2LinkQmlAdapter::radioTxAudioRequested};
    caller.setRadioTxArmed(true);QVERIFY(caller.transmitPreparedRadioTxAudio(session,"hello",2000));
    QTRY_VERIFY_WITH_TIMEOUT(tx.size()>=1,10000);caller.notifyRadioTxOutcome(tx[0][2].toMap(),true);caller.notifyRadioTxFinished();
    auto& outgoing=caller.m_adaptiveOutbound.at(session);QVERIFY(outgoing.sender->expire(outgoing.sender->deadlineMs()));
    QVERIFY(caller.queueAdaptiveAttempt(session,2000));QTRY_VERIFY_WITH_TIMEOUT(tx.size()>=2,10000);
    QCOMPARE(tx[1][2].toMap().value("adaptiveMode").toInt(),0);
    std::mt19937 rng(48152);std::normal_distribution<double> gaussian;
    auto feed=[&](FT2LinkQmlAdapter& target,QVector<float> const& audio,int lead,int tail){
      double power=0.;for(qsizetype i=0;i<audio.size();i+=4)power+=audio[i]*audio[i];power/=((audio.size()+3)/4);
      double sigma=std::sqrt(power*12000.0/(2*2500.0)*std::pow(10.0,24.0/10.0));
      QVector<short> pcm;pcm.reserve(lead+audio.size()/4+tail);
      auto put=[&](double v){pcm.push_back(static_cast<short>(qBound(-32768,qRound(v*100.0),32767)));};
      for(int i=0;i<lead;++i)put(sigma*gaussian(rng));
      for(qsizetype i=0;i<audio.size();i+=4)put(audio[i]+sigma*gaussian(rng));
      for(int i=0;i<tail;++i)put(sigma*gaussian(rng));
      for(qsizetype i=0;i<pcm.size();i+=1200){target.ingestRxSamples(pcm.mid(i,1200),QString{},static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()));QTest::qWait(100);}
    };
    QElapsedTimer elapsed;elapsed.start();
    feed(receiver,qvariant_cast<QVector<float>>(tx[1][1]),12000,1200);
    auto txDone=elapsed.elapsed();caller.notifyRadioTxOutcome(tx[1][2].toMap(),true);caller.notifyRadioTxFinished();
    QTRY_VERIFY_WITH_TIMEOUT(rx.size()>=1,10000);
    QCOMPARE(receiver.messages(session).size(),1);
    auto ackAudio=qvariant_cast<QVector<float>>(rx[0][1]);receiver.notifyRadioTxFinished();
    feed(caller,ackAudio,2400,2400);
    QTRY_COMPARE_WITH_TIMEOUT(caller.messages(session).first().toMap().value("deliveryName").toString(),QStringLiteral("Delivered"),5000);
    qInfo()<<"[FT2-REALTIME] tx_audio_done_ms="<<txDone<<" delivered_ms="<<elapsed.elapsed();
  }

  // Opt-in paced benchmark. Both adapters run their normal queue, channel
  // checks, worker threads and ACK timers. No audio device is opened.
  void adaptivePacedGoodput ()
  {
    int const snr = qEnvironmentVariableIntValue ("DECODIUM_FT2LINK_PACED_SNR");
    if (snr <= 0) QSKIP ("Set DECODIUM_FT2LINK_PACED_SNR for a real-time PCM transfer");
    bool const wide = !qEnvironmentVariableIntValue ("DECODIUM_FT2LINK_PACED_NARROW");
    FT2LinkQmlAdapter caller, receiver;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    receiver.setLocalStation ("K1ABC", "FN42", "Ann");
    auto caps = caller.m_model.localCapabilities ();
    caps.supportsW2300 = wide;
    if (!wide) caps.preferredProfile = decodium::ft2link::Profile::Wide500;
    caller.m_model.setLocalCapabilities (caps);
    QVERIFY (caller.observeStation ("K1ABC", "FN42", "", true, true, true, true, true, 2, 0, 1000));
    auto now = [] { return static_cast<quint64> (QDateTime::currentMSecsSinceEpoch ()); };
    auto hello = caller.startSessionHelloBytes ("K1ABC", now ());
    auto answer = receiver.answerHelloBytes ("IU8LMC", hello, now ());
    QVERIFY (caller.receiveHelloAckBytes (answer, now ()));
    quint16 const session = caller.activeSessionId ();
    QVERIFY (caller.m_model.session (session)->negotiated.adaptiveBurst);
    QCOMPARE (caller.m_model.session (session)->negotiated.qam1024, wide);
    caller.startDecodeWorker ();
    receiver.startDecodeWorker ();
    QSignalSpy tx {&caller, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QSignalSpy rx {&receiver, &FT2LinkQmlAdapter::radioTxAudioRequested};
    std::mt19937 rng (4321);
    std::normal_distribution<double> normal;
    QString message;
    for (int i=0; i<64000; ++i) message += QLatin1Char ('A'+rng ()%26);
    QElapsedTimer clock;
    auto feed = [&] (QVector<float> const& audio, FT2LinkQmlAdapter& target) {
      qint64 const start = clock.nsecsElapsed ();
      double energy = 0.;
      for (float v : audio) energy += v*v;
      double const sigma = std::sqrt (energy / (audio.size () - 2*5760)
                                      * 2.4 * std::pow (10., -snr/10.));
      for (qsizetype i=0; i<audio.size (); i+=4800) {
        qsizetype const end = std::min (i+4800, audio.size ());
        QVector<short> pcm;
        pcm.reserve (1200);
        for (qsizetype j=i; j<end; j+=4)
          pcm.append (static_cast<short> (qBound (-32768, qRound ((audio[j]+sigma*normal (rng))*16000.), 32767)));
        qint64 const due = start + end*1000000000LL/48000;
        auto const wait = (due - clock.nsecsElapsed ())/1000000;
        if (wait>0) QTest::qWait (static_cast<int> (wait));
        target.ingestRxSamples (pcm, QString {}, now ());
      }
    };
    caller.setRadioTxArmed (true);
    clock.start ();
    QVERIFY (caller.transmitPreparedRadioTxAudio (session, message, now ()));
    auto delivered = [&] { return caller.messages (session).first ().toMap ().value ("deliveryName").toString () == "Delivered"; };
    int rounds = 0;
    while (!delivered () && rounds < 20) {
      QTRY_VERIFY_WITH_TIMEOUT (!tx.empty (), 8000);
      auto request = tx.takeFirst ();
      auto plan = request[2].toMap ();
      qInfo () << "[PACED] round" << ++rounds << "mode" << plan.value ("adaptiveMode").toInt () << "at_ms" << clock.elapsed ();
      feed (qvariant_cast<QVector<float>> (request[1]), receiver);
      caller.notifyRadioTxOutcome (plan, true);
      caller.notifyRadioTxFinished ();
      QTRY_VERIFY_WITH_TIMEOUT (!rx.empty () || !tx.empty (), 8000);
      if (rx.empty ()) continue;
      QVERIFY (tx.empty ());
      feed (qvariant_cast<QVector<float>> (rx.takeFirst ()[1]), caller);
      receiver.notifyRadioTxFinished ();
      QTRY_VERIFY_WITH_TIMEOUT (delivered () || !tx.empty (), 8000);
    }
    auto const ms = clock.elapsed ();
    QVERIFY (delivered ());
    QCOMPARE (receiver.messages (session).size (), 1);
    QCOMPARE (receiver.messages (session).first ().toMap ().value ("text").toString (), message);
    qInfo () << "[PACED] snr" << snr << "width" << (wide ? 2300 : 500) << "ms" << ms
             << "bps" << 8000.*message.size ()/ms;
  }

  void adaptiveTwoSessionVirtualDevice ()
  {
    if (!qEnvironmentVariableIntValue ("DECODIUM_FT2LINK_VIRTUAL_AUDIO_TEST"))
      QSKIP ("Explicit BlackHole loopback test");
    QAudioDevice input,output;
    for (auto const& device:QMediaDevices::audioInputs ()) if (device.description ()==QStringLiteral ("BlackHole 2ch")) input=device;
    for (auto const& device:QMediaDevices::audioOutputs ()) if (device.description ()==QStringLiteral ("BlackHole 2ch")) output=device;
    if (input.isNull () || output.isNull ()) QSKIP ("BlackHole 2ch unavailable");
    QAudioFormat format;format.setSampleRate (48000);format.setChannelCount (2);format.setSampleFormat (QAudioFormat::Float);
    if (!input.isFormatSupported (format) || !output.isFormatSupported (format)) QSKIP ("48 kHz float unsupported");
    auto loopback=[&](QVector<float> const& wave, FT2LinkQmlAdapter& target) {
      QByteArray bytes;bytes.resize (wave.size ()*8);
      for (qsizetype i=0;i<wave.size ();++i){float value=wave[i];std::memcpy(bytes.data()+i*8,&value,4);std::memcpy(bytes.data()+i*8+4,&value,4);}
      QBuffer playback(&bytes);playback.open(QIODevice::ReadOnly);QAudioSource source(input,format);QAudioSink sink(output,format);
      auto* capture=source.start();if(!capture)return QVector<short>{};
      QByteArray recorded;qsizetype processed=0;QVector<short> chunk;
      auto forward=[&] {
        while(processed+32<=recorded.size()) {
          float value;std::memcpy(&value,recorded.constData()+processed,4);processed+=32;
          if(!std::isfinite(value))return false;
          chunk.push_back(static_cast<short>(qBound(-32768,qRound(value*32767.),32767)));
          if(chunk.size()>=6000) {target.ingestRxSamples(chunk,QString{},static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()));chunk.clear();}
        }
        return true;
      };
      QElapsedTimer timer;timer.start();bool started=false;auto duration=wave.size()*1000/48000;
      while(timer.elapsed()<duration+1800){QCoreApplication::processEvents();recorded+=capture->readAll();if(!forward())return QVector<short>{};if(!started && timer.elapsed()>=300){sink.start(&playback);started=true;}QTest::qWait(10);}
      recorded+=capture->readAll();auto error=source.error()!=QAudio::NoError || sink.error()!=QAudio::NoError;sink.stop();source.stop();if(error)return QVector<short>{};
      if(!forward())return QVector<short>{};
      if(!chunk.isEmpty())target.ingestRxSamples(chunk,QString{},static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()));
      QVector<short> pcm;pcm.push_back(1);return pcm;
    };
    FT2LinkQmlAdapter caller,receiver;caller.setLocalStation("IU8LMC","JN70","Salvo");receiver.setLocalStation("K1ABC","FN42","Ann");
    QVERIFY(caller.observeStation("K1ABC","FN42","",true,true,true,true,true,2,0,1000));
    caller.startDecodeWorker();receiver.startDecodeWorker();
    QSignalSpy tx{&caller,&FT2LinkQmlAdapter::radioTxAudioRequested},rx{&receiver,&FT2LinkQmlAdapter::radioTxAudioRequested};
    caller.setRadioTxArmed(true);QVERIFY(caller.startSessionRadioHandshake("K1ABC",1001));
    QTRY_VERIFY_WITH_TIMEOUT(!tx.isEmpty(),10000);
    auto hello=tx.takeFirst();auto helloPcm=loopback(qvariant_cast<QVector<float>>(hello[1]),receiver);QVERIFY(!helloPcm.isEmpty());
    caller.notifyRadioTxFinished();
    QTRY_VERIFY_WITH_TIMEOUT(!rx.isEmpty(),15000);
    auto handshakeAck=rx.takeFirst();auto ackPcm=loopback(qvariant_cast<QVector<float>>(handshakeAck[1]),caller);QVERIFY(!ackPcm.isEmpty());
    receiver.notifyRadioTxFinished();
    quint16 const session=caller.activeSessionId();
    QTRY_VERIFY_WITH_TIMEOUT(caller.m_model.session(session) && caller.m_model.session(session)->state==decodium::ft2link::AppSessionState::Connected,15000);
    QVERIFY(caller.m_model.session(session)->negotiated.adaptiveBurst);
    QVERIFY(receiver.m_model.session(session)->negotiated.adaptiveBurst);
    QString const text=QStringLiteral("Hello virtual audio 123456789");caller.setRadioTxArmed(true);QVERIFY(caller.transmitPreparedRadioTxAudio(session,text,2000));
    for(int turn=0;turn<2;++turn){
      QTRY_VERIFY_WITH_TIMEOUT(tx.size()>turn,10000);auto plan=tx[turn][2].toMap();auto pcm=loopback(qvariant_cast<QVector<float>>(tx[turn][1]),receiver);QVERIFY(!pcm.isEmpty());
      caller.notifyRadioTxOutcome(plan,true);caller.notifyRadioTxFinished();
      QTRY_VERIFY_WITH_TIMEOUT(rx.size()>turn,10000);auto reply=loopback(qvariant_cast<QVector<float>>(rx[turn][1]),caller);QVERIFY(!reply.isEmpty());receiver.notifyRadioTxFinished();
    }
    QTRY_COMPARE_WITH_TIMEOUT(caller.messages(session).first().toMap().value("deliveryName").toString(),QStringLiteral("Delivered"),10000);
    QCOMPARE(receiver.messages(session).size(),1);QCOMPARE(receiver.messages(session).first().toMap().value("text").toString(),text);
  }

  void cancelledAdaptivePreparationCannotTransmit ()
  {
    using namespace decodium::ft2link;
    FT2LinkQmlAdapter adapter;
    BurstId local{{'T','X','1'}}, remote{{'R','X','1'}};
    auto& state = adapter.m_adaptiveOutbound[123];
    state.sender.reset (new BurstOutbound (123, local, remote, false));
    QVERIFY (state.sender->begin (std::vector<std::uint8_t> {'h','i'}));
    QSignalSpy spy {&adapter, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QVERIFY (adapter.queueAdaptiveAttempt (123, 1000));
    adapter.m_adaptiveOutbound.erase (123);
    QTRY_VERIFY_WITH_TIMEOUT (adapter.findChildren<QFutureWatcherBase*> ().isEmpty (), 10000);
    QCOMPARE (spy.size (), 0);
  }

  void watchdogDoesNotInterruptLongTx ()
  {
    FT2LinkQmlAdapter adapter;
    auto const now = static_cast<quint64> (QDateTime::currentMSecsSinceEpoch ());
    FT2LinkQmlAdapter::RadioTxQueueItem item;
    item.enqueuedAtMs = now - 21000;
    item.displayMessage = QStringLiteral ("queued");
    adapter.m_radioTxQueue.push_back (item);
    adapter.m_radioTxBusyUntilMs = now + 40000;
    QSignalSpy spy {&adapter, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QVERIFY (QMetaObject::invokeMethod (&adapter.m_radioQueueWatchdog, "timeout", Qt::DirectConnection));
    QCOMPARE (spy.size (), 0);
    QCOMPARE (adapter.m_radioTxQueue.size (), std::size_t (1));
    QCOMPARE (adapter.m_radioTxBusyUntilMs, now + 40000);
  }

  void synchronousTxCompletionDoesNotLeaveQueueBusy ()
  {
    FT2LinkQmlAdapter adapter;
    adapter.setLocalStation ("IU8LMC", "JN70", "Salvo");
    int requests = 0;
    connect (&adapter, &FT2LinkQmlAdapter::radioTxAudioRequested, &adapter,
             [&adapter, &requests] (QString const&, QVector<float> const&, QVariantMap const&) {
               ++requests;
               adapter.notifyRadioTxFinished ();
             });
    adapter.setRadioTxArmed (true);
    QVERIFY (adapter.transmitSpecialCqRadio ("NET", "JN71", 1, 750, 1000));
    adapter.setRadioTxArmed (true);
    QVERIFY (adapter.transmitSpecialCqRadio ("NET", "JN71", 1, 750, 1001));
    QCOMPARE (requests, 2);
  }

  void specialCqRadioPlanCarriesTypeAndLocator ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter adapter;
    adapter.setLocalStation ("IU8LMC", "JN70", "Salvo");
    QSignalSpy radioSpy {&adapter, &FT2LinkQmlAdapter::radioTxAudioRequested};

    adapter.setRadioTxArmed (true);
    QVERIFY (adapter.transmitSpecialCqRadio (
        QStringLiteral ("EMCOMM"), QStringLiteral ("JN71"), 2, 750, 1000));
    QVERIFY (!adapter.radioTxArmed ());
    QCOMPARE (radioSpy.size (), 1);
    QList<QVariant> const request = radioSpy.takeFirst ();
    QCOMPARE (request[0].toString (), QStringLiteral ("FT2-Link CQ EMCOMM"));
    QVariantMap const plan = request[2].toMap ();
    QCOMPARE (plan.value ("kind").toString (), QStringLiteral ("CQ EMCOMM"));
    QCOMPARE (plan.value ("cqType").toString (), QStringLiteral ("EMCOMM"));
    QCOMPARE (plan.value ("cqLocator").toString (), QStringLiteral ("JN71"));
    QCOMPARE (plan.value ("sequence").toInt (), 2);
    QCOMPARE (plan.value ("ackBase").toInt (), 750);
    QCOMPARE (plan.value ("ackBitmap").toInt () & 0x000f, 3);
    QVERIFY ((plan.value ("ackBitmap").toInt () & 0xfff0) != 0);
    QCOMPARE (adapter.beaconHistoryCount (), 1);
    QVariantMap const history = adapter.beaconHistory ().first ().toMap ();
    QCOMPARE (history.value ("direction").toString (), QStringLiteral ("TX"));
    QCOMPARE (history.value ("cqType").toString (), QStringLiteral ("EMCOMM"));
    QCOMPARE (history.value ("cqLocator").toString (), QStringLiteral ("JN71"));
    QCOMPARE (history.value ("source").toString (), QStringLiteral ("MANUAL"));
  }

  void incomingControlTagsCreateSystemEventsAndCloseSession ()
  {
    FT2LinkQmlAdapter caller;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    caller.setLocalOperatorProfile (
        "Napoli", "", "", "IC-7300", "Dipole", "50W", "40.8N 14.3E");
    quint16 const sessionId =
        connectWideSession (caller, "K1ABC", "FN42", 1000);
    QVERIFY (sessionId != 0u);
    QVERIFY (caller.observeStation (
        "N0NET", "EM12", "Relay", true, true, true, true, true, 2, 0, 3500));
    QVERIFY (caller.parkMailbox (
        QStringLiteral ("K1ABC"),
        QStringLiteral ("Parked"),
        QStringLiteral ("Waiting for pickup"),
        3600));

    QVERIFY (caller.appendIncomingText (
        sessionId,
        QStringLiteral (
            "HIHI! TU! LIKE! DING RING "
            "<NAME:Ann> <QTH:Boston> <LOC:FN42> <RIG:K3> <ANT:Yagi> <PWR:80W> <R+07> "
            "<AWAY> <TYP> <SR> <INFO> <LOCR> <LHR> <LHC:N0NET> <FSR> <FS:MON 14105750> "
            "<VRP> <VW> <LCR> <LC:K1ABC,N0NET> <GPSR> <VER> <QSYU> <QSYR> <QSYJ> <QJO> "
            "<VSI> <VSIR> <VSIJ> <VSS> <IE> <AE> <TL> <A> <EA> AI: WEATHER <ACIE> OK "
            "<AIJ> <AIE> <AIL> <DISAI> <FC:W/4Z1AC> <SF:file.txt|5> <SFRD> <SFOK> "
            "<SFFA> <SFAB> <SFB:1> <SM> <TO:IU8LMC> <FRM:K1ABC> <TME:2026-06-30> "
            "<SBJ:Hello> <MSG:Body> <EG> <EJ> <U> <SMR> <SMF> <SMFP> "
            "<P:chess> <PM:e2e4> <PA> <PE> <PJ> <PR>"),
        4000));
    QVariantList messages = caller.messages (sessionId);
    QVERIFY (messages.size () >= 9);

    bool sawAway = false;
    bool sawTyping = false;
    bool sawSnrRequest = false;
    bool sawQsy = false;
    bool sawLastHeard = false;
    bool sawLastHeardSpecific = false;
    bool sawFrequencySchedule = false;
    bool sawParkedMailbox = false;
    bool sawRecentConnections = false;
    bool sawGpsReply = false;
    bool sawProfile = false;
    bool sawInfoReply = false;
    bool sawVerboseSnr = false;
    bool sawTestLink = false;
    bool sawAiGateway = false;
    bool sawGesture = false;
    bool sawSoundCue = false;
    bool sawLegacyFile = false;
    bool sawLegacyVmail = false;
    bool sawHamPlay = false;
    int systemCount = 0;
    for (QVariant const& value : messages)
      {
        QVariantMap const message = value.toMap ();
        if (message.value ("directionName").toString ()
            != QStringLiteral ("System"))
          {
            continue;
          }
        ++systemCount;
        QString const text = message.value ("text").toString ();
        sawAway = sawAway || text.contains (QStringLiteral ("is away"));
        sawTyping = sawTyping || text.contains (QStringLiteral ("is typing"));
        sawSnrRequest = sawSnrRequest
            || text.contains (QStringLiteral ("requested SNR"));
        sawQsy = sawQsy || text.contains (QStringLiteral ("QSY up 750 Hz"));
        sawLastHeard = sawLastHeard
            || (text.contains (QStringLiteral ("<LH:"))
                && text.contains (QStringLiteral ("N0NET")));
        sawLastHeardSpecific = sawLastHeardSpecific
            || (text.contains (QStringLiteral ("requested last-heard for N0NET"))
                && text.contains (QStringLiteral ("<LHC:N0NET|EM12|0m>")));
        sawFrequencySchedule = sawFrequencySchedule
            || (text.contains (QStringLiteral ("requested frequency schedule"))
                && text.contains (QStringLiteral ("<FS:")))
            || text.contains (QStringLiteral ("frequency schedule MON 14105750"));
        sawParkedMailbox = sawParkedMailbox
            || (text.contains (QStringLiteral ("requested parked VMail peek"))
                && text.contains (QStringLiteral ("<VW>")));
        sawRecentConnections = sawRecentConnections
            || (text.contains (QStringLiteral ("requested recent connections"))
                && text.contains (QStringLiteral ("<LC:")))
            || text.contains (QStringLiteral ("recent connections K1ABC,N0NET"));
        sawGpsReply = sawGpsReply
            || (text.contains (QStringLiteral ("requested GPS"))
                && text.contains (QStringLiteral ("<GPS:40.8N 14.3E>")));
        sawProfile = sawProfile
            || (text.contains (QStringLiteral ("profile"))
                && text.contains (QStringLiteral ("Boston"))
                && text.contains (QStringLiteral ("K3")));
        sawInfoReply = sawInfoReply
            || (text.contains (QStringLiteral ("suggested reply"))
                && text.contains (QStringLiteral ("<QTH:Napoli>"))
                && text.contains (QStringLiteral ("<RIG:IC-7300>")));
        sawVerboseSnr = sawVerboseSnr
            || text.contains (QStringLiteral ("verbose SNR mode"));
        sawTestLink = sawTestLink
            || text.contains (QStringLiteral ("test-link marker"));
        sawAiGateway = sawAiGateway
            || text.contains (QStringLiteral ("AI gateway"));
        sawGesture = sawGesture
            || text.contains (QStringLiteral ("gesture HIHI"));
        sawSoundCue = sawSoundCue
            || text.contains (QStringLiteral ("sound cue DING"));
        sawLegacyFile = sawLegacyFile
            || text.contains (QStringLiteral ("legacy send-file header"))
            || text.contains (QStringLiteral ("legacy file received"));
        sawLegacyVmail = sawLegacyVmail
            || text.contains (QStringLiteral ("legacy VMail fields"))
            || text.contains (QStringLiteral ("legacy VMail received"));
        sawHamPlay = sawHamPlay
            || text.contains (QStringLiteral ("HamPlay"));
      }
    QVERIFY (systemCount >= 8);
    QVERIFY (sawAway);
    QVERIFY (sawTyping);
    QVERIFY (sawSnrRequest);
    QVERIFY (sawQsy);
    QVERIFY (sawLastHeard);
    QVERIFY (sawLastHeardSpecific);
    QVERIFY (sawFrequencySchedule);
    QVERIFY (sawParkedMailbox);
    QVERIFY (sawRecentConnections);
    QVERIFY (sawGpsReply);
    QVERIFY (sawProfile);
    QVERIFY (sawInfoReply);
    QVERIFY (sawVerboseSnr);
    QVERIFY (sawTestLink);
    QVERIFY (sawAiGateway);
    QVERIFY (sawGesture);
    QVERIFY (sawSoundCue);
    QVERIFY (sawLegacyFile);
    QVERIFY (sawLegacyVmail);
    QVERIFY (sawHamPlay);
    QCOMPARE (caller.typingPeerCount (), 1);
    QVERIFY (caller.typingSummary (4001).contains (QStringLiteral ("K1ABC")));
    QVERIFY (caller.typingIndicators (17001).isEmpty ());
    QCOMPARE (caller.typingPeerCount (), 0);
    QVERIFY (caller.appendIncomingText (
        sessionId, QStringLiteral ("<TYP>"), 18000));
    QCOMPARE (caller.typingPeerCount (), 1);
    QVERIFY (caller.appendIncomingText (
        sessionId, QStringLiteral ("<TYP0>"), 18100));
    QCOMPARE (caller.typingPeerCount (), 0);

    bool contactUpdated = false;
    for (QVariant const& value : caller.contactHistory ())
      {
        QVariantMap const contact = value.toMap ();
        if (contact.value ("call").toString () == QStringLiteral ("K1ABC"))
          {
            contactUpdated =
                contact.value ("name").toString () == QStringLiteral ("Ann")
                && contact.value ("locator").toString () == QStringLiteral ("FN42");
          }
      }
    QVERIFY (contactUpdated);
    QCOMPARE (caller.pathReportCount (), 1);
    QVariantMap const pathReport = caller.pathReports ().first ().toMap ();
    QCOMPARE (pathReport.value (QStringLiteral ("remoteCall")).toString (),
              QStringLiteral ("K1ABC"));
    QCOMPARE (pathReport.value (QStringLiteral ("locator")).toString (),
              QStringLiteral ("FN42"));
    QCOMPARE (pathReport.value (QStringLiteral ("snrValid")).toBool (), true);
    QCOMPARE (pathReport.value (QStringLiteral ("snrDb")).toInt (), 7);
    QVariantMap const pathAnalysis = caller.pathAnalysis (
        QStringLiteral ("K1ABC"),
        QStringLiteral ("FN"));
    QCOMPARE (pathAnalysis.value (QStringLiteral ("snrCount")).toInt (), 1);
    QCOMPARE (pathAnalysis.value (QStringLiteral ("bestHourUtc")).toInt (), 0);
    QCOMPARE (pathAnalysis.value (QStringLiteral ("avgSnr")).toDouble (), 7.0);
    QVariantMap const tagStats = caller.statistics ();
    QCOMPARE (tagStats.value (QStringLiteral ("snrsReceived")).toULongLong (),
              1ull);
    QVERIFY (caller.statisticsText ().contains (
        QStringLiteral ("SNRs received")));
    QCOMPARE (caller.sessionInfo (sessionId).value ("stateName").toString (),
              QStringLiteral ("Connected"));

    QVERIFY (caller.appendIncomingText (
        sessionId, QStringLiteral ("73 <DISC>"), 5000));
    QCOMPARE (caller.sessionInfo (sessionId).value ("stateName").toString (),
              QStringLiteral ("Closed"));
    messages = caller.messages (sessionId);
    bool sawDisconnect = false;
    for (QVariant const& value : messages)
      {
        QVariantMap const message = value.toMap ();
        sawDisconnect = sawDisconnect
            || message.value ("text").toString ().contains (
                QStringLiteral ("requested disconnect"));
      }
    QVERIFY (sawDisconnect);
  }

  void lastHeardAndSnrTogglesRejectInquireSuggestions ()
  {
    FT2LinkQmlAdapter caller;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    quint16 const sessionId =
        connectWideSession (caller, "K1ABC", "FN42", 1000);
    QVERIFY (sessionId != 0u);
    QVERIFY (caller.observeStation (
        "N0NET", "EM12", "Relay", true, true, true, true, true, 2, 0, 2000));
    QVERIFY (caller.configureAutoReply (true)
                 .value (QStringLiteral ("ok")).toBool ());
    QVERIFY (caller.configureLastHeardPeeking (false)
                 .value (QStringLiteral ("ok")).toBool ());
    QVERIFY (caller.configureLastConnectionsPeeking (false)
                 .value (QStringLiteral ("ok")).toBool ());
    QVERIFY (caller.configureSnrReportSending (false)
                 .value (QStringLiteral ("ok")).toBool ());

    QVERIFY (caller.appendIncomingText (
        sessionId, QStringLiteral ("REQ <SR> <LHR> <LHC:N0NET> <LCR>"), 3000));

    bool sawSnrDisabled = false;
    bool sawSnrSuggestion = false;
    bool sawLastHeardRejected = false;
    bool sawLastConnectionsRejected = false;
    bool sawAutoReplyRejected = false;
    bool sawLeakedLastHeard = false;
    bool sawLeakedLastConnections = false;
    for (QVariant const& value : caller.messages (sessionId))
      {
        QVariantMap const message = value.toMap ();
        QString const direction = message.value (
            QStringLiteral ("directionName")).toString ();
        QString const text = message.value (
            QStringLiteral ("text")).toString ();
        if (direction == QStringLiteral ("System"))
          {
            sawSnrDisabled = sawSnrDisabled
                || text.contains (QStringLiteral ("SNR report sending is disabled"));
            sawSnrSuggestion = sawSnrSuggestion
                || text.contains (QStringLiteral ("<R+00>"));
            sawLastHeardRejected = sawLastHeardRejected
                || text.contains (QStringLiteral ("<LHJ>"));
            sawLastConnectionsRejected = sawLastConnectionsRejected
                || text.contains (QStringLiteral ("<LCJ>"));
            sawLeakedLastHeard = sawLeakedLastHeard
                || text.contains (QStringLiteral ("<LH:"))
                || text.contains (QStringLiteral ("<LHC:N0NET|"));
            sawLeakedLastConnections = sawLeakedLastConnections
                || text.contains (QStringLiteral ("<LC:"));
          }
        if (direction == QStringLiteral ("Outgoing"))
          {
            sawAutoReplyRejected = sawAutoReplyRejected
                || (text.contains (QStringLiteral ("<LHJ>"))
                    && text.contains (QStringLiteral ("<LCJ>")));
            sawLeakedLastHeard = sawLeakedLastHeard
                || text.contains (QStringLiteral ("<LH:"))
                || text.contains (QStringLiteral ("<LHC:N0NET|"));
            sawLeakedLastConnections = sawLeakedLastConnections
                || text.contains (QStringLiteral ("<LC:"));
          }
      }

    QVERIFY (sawSnrDisabled);
    QVERIFY (!sawSnrSuggestion);
    QVERIFY (sawLastHeardRejected);
    QVERIFY (sawLastConnectionsRejected);
    QVERIFY (sawAutoReplyRejected);
    QVERIFY (!sawLeakedLastHeard);
    QVERIFY (!sawLeakedLastConnections);
    QVERIFY (caller.statisticsText ().contains (
        QStringLiteral ("Last-heard peeking: off")));
    QVERIFY (caller.statisticsText ().contains (
        QStringLiteral ("Last-connections peeking: off")));
    QVERIFY (caller.statisticsText ().contains (
        QStringLiteral ("SNR report suggestions: off")));
  }

  void infoInquireToggleSuppressesPersonalAutoReplies ()
  {
    FT2LinkQmlAdapter answerer;
    answerer.setLocalStation ("K1ABC", "FN42", "Ann");
    answerer.setLocalOperatorProfile (
        QStringLiteral ("Rome"),
        QStringLiteral ("ann@example.net"),
        QStringLiteral ("QRV"),
        QStringLiteral ("IC-7300"),
        QStringLiteral ("Dipole"),
        QStringLiteral ("50W"),
        QStringLiteral ("41.900N 12.500E"));
    answerer.setLocalCapabilities (true, true, true, true, 2, 0);
    QVERIFY (answerer.configureAutoReply (true)
                 .value (QStringLiteral ("ok")).toBool ());
    QVERIFY (answerer.configureInfoInquire (false)
                 .value (QStringLiteral ("ok")).toBool ());

    FT2LinkQmlAdapter caller;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    QVERIFY (caller.observeStation (
        "K1ABC", "FN42", "Ann", true, true, true, true, true, 2, 0, 1000));
    QByteArray const hello = caller.startSessionHelloBytes ("K1ABC", 1100);
    QVERIFY (!hello.isEmpty ());
    QByteArray const ack = answerer.answerHelloBytes ("IU8LMC", hello, 1200);
    QVERIFY (!ack.isEmpty ());
    quint16 const sessionId = answerer.activeSessionId ();
    QVERIFY (sessionId != 0u);

    QVERIFY (answerer.appendIncomingText (
        sessionId,
        QStringLiteral ("REQ <INFO> <LOCR> <GPSR> <VER>"),
        1300));

    bool sawDisabledNotice = false;
    bool sawPersonalLeak = false;
    bool sawVersionAutoReply = false;
    for (QVariant const& value : answerer.messages (sessionId))
      {
        QVariantMap const message = value.toMap ();
        QString const direction = message.value (
            QStringLiteral ("directionName")).toString ();
        QString const text = message.value (
            QStringLiteral ("text")).toString ();
        sawDisabledNotice = sawDisabledNotice
            || text.contains (QStringLiteral ("information inquiries are disabled"));
        if (direction == QStringLiteral ("Outgoing"))
          {
            sawVersionAutoReply = sawVersionAutoReply
                || text.contains (QStringLiteral ("FT2-Link Decodium v0.1"));
            sawPersonalLeak = sawPersonalLeak
                || text.contains (QStringLiteral ("<NAME:"))
                || text.contains (QStringLiteral ("<QTH:"))
                || text.contains (QStringLiteral ("<LOC:"))
                || text.contains (QStringLiteral ("<GPS:"))
                || text.contains (QStringLiteral ("<RIG:"))
                || text.contains (QStringLiteral ("<ANT:"))
                || text.contains (QStringLiteral ("<PWR:"));
          }
      }

    QVERIFY (sawDisabledNotice);
    QVERIFY (sawVersionAutoReply);
    QVERIFY (!sawPersonalLeak);
    QVERIFY (answerer.statisticsText ().contains (
        QStringLiteral ("Info inquiries: off")));
  }

  void parkedVmailPeekingToggleRejectsMailboxDisclosure ()
  {
    FT2LinkQmlAdapter answerer;
    answerer.setLocalStation ("K1ABC", "FN42", "Ann");
    answerer.setLocalCapabilities (true, true, true, true, 2, 0);
    QVERIFY (answerer.parkMailbox (
        QStringLiteral ("IU8LMC"),
        QStringLiteral ("Relay"),
        QStringLiteral ("Parked traffic"),
        1000));
    QCOMPARE (answerer.mailboxCount (), 1);
    QVERIFY (answerer.configureAutoReply (true)
                 .value (QStringLiteral ("ok")).toBool ());
    QVERIFY (answerer.configureParkedVmailPeeking (false)
                 .value (QStringLiteral ("ok")).toBool ());

    FT2LinkQmlAdapter caller;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    QVERIFY (caller.observeStation (
        "K1ABC", "FN42", "Ann", true, true, true, true, true, 2, 0, 1100));
    QByteArray const hello = caller.startSessionHelloBytes ("K1ABC", 1200);
    QVERIFY (!hello.isEmpty ());
    QByteArray const ack = answerer.answerHelloBytes ("IU8LMC", hello, 1300);
    QVERIFY (!ack.isEmpty ());
    quint16 const sessionId = answerer.activeSessionId ();
    QVERIFY (sessionId != 0u);

    QVERIFY (answerer.appendIncomingText (
        sessionId, QStringLiteral ("REQ <VRP>"), 1400));

    bool sawReject = false;
    bool sawWaitingLeak = false;
    bool sawAutoReject = false;
    for (QVariant const& value : answerer.messages (sessionId))
      {
        QVariantMap const message = value.toMap ();
        QString const direction = message.value (
            QStringLiteral ("directionName")).toString ();
        QString const text = message.value (
            QStringLiteral ("text")).toString ();
        sawReject = sawReject || text.contains (QStringLiteral ("<VRPJ>"));
        sawWaitingLeak = sawWaitingLeak
            || text.contains (QStringLiteral ("<VW>"))
            || text.contains (QStringLiteral ("parked VMail waiting"));
        if (direction == QStringLiteral ("Outgoing"))
          {
            sawAutoReject = sawAutoReject
                || text.contains (QStringLiteral ("<VRPJ>"));
          }
      }

    QVERIFY (sawReject);
    QVERIFY (sawAutoReject);
    QVERIFY (!sawWaitingLeak);
    QVERIFY (answerer.statisticsText ().contains (
        QStringLiteral ("Parked VMail peeking: off")));
  }

  void verboseSnrAutoAcceptQueuesAcceptedReply ()
  {
    FT2LinkQmlAdapter answerer;
    answerer.setLocalStation ("K1ABC", "FN42", "Ann");
    answerer.setLocalCapabilities (true, true, true, true, 2, 0);
    QVERIFY (answerer.configureAutoReply (true)
                 .value (QStringLiteral ("ok")).toBool ());
    QVERIFY (answerer.configureVerboseSnrAutoAccept (true)
                 .value (QStringLiteral ("ok")).toBool ());

    FT2LinkQmlAdapter caller;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    QVERIFY (caller.observeStation (
        "K1ABC", "FN42", "Ann", true, true, true, true, true, 2, 0, 1000));
    QByteArray const hello = caller.startSessionHelloBytes ("K1ABC", 1100);
    QVERIFY (!hello.isEmpty ());
    QByteArray const ack = answerer.answerHelloBytes ("IU8LMC", hello, 1200);
    QVERIFY (!ack.isEmpty ());
    quint16 const sessionId = answerer.activeSessionId ();
    QVERIFY (sessionId != 0u);

    QVERIFY (answerer.appendIncomingText (
        sessionId, QStringLiteral ("REQ <VSI>"), 1300));

    bool sawAutoNotice = false;
    bool sawAcceptedReply = false;
    for (QVariant const& value : answerer.messages (sessionId))
      {
        QVariantMap const message = value.toMap ();
        QString const direction = message.value (
            QStringLiteral ("directionName")).toString ();
        QString const text = message.value (
            QStringLiteral ("text")).toString ();
        sawAutoNotice = sawAutoNotice
            || text.contains (QStringLiteral ("auto-accept reply: <VSIR>"));
        if (direction == QStringLiteral ("Outgoing"))
          {
            sawAcceptedReply = sawAcceptedReply
                || text.contains (QStringLiteral ("<VSIR>"));
          }
      }

    QVERIFY (sawAutoNotice);
    QVERIFY (sawAcceptedReply);
    QVERIFY (answerer.statisticsText ().contains (
        QStringLiteral ("Verbose SNR auto-accept: on")));
  }

  void vmailParkingToggleRejectsThirdPartyRelayEnvelope ()
  {
    FT2LinkQmlAdapter relay;
    relay.setLocalStation ("IU8LMC", "JN70", "Salvo");
    quint16 const sessionId =
        connectWideSession (relay, "K1ABC", "FN42", 1000);
    QVERIFY (sessionId != 0u);
    QVERIFY (relay.configureVmailParking (false)
                 .value (QStringLiteral ("ok")).toBool ());

    QString const envelope = QStringLiteral ("FT2M1|N0CALL|K1ABC|%1|%2")
        .arg (hexUtf8 (QStringLiteral ("Relay needed")),
              hexUtf8 (QStringLiteral ("Do not park this")));
    QVERIFY (relay.appendIncomingText (sessionId, envelope, 1200));

    QCOMPARE (relay.mailboxCount (), 0);
    bool sawRejectedRelay = false;
    for (QVariant const& value : relay.messages (sessionId))
      {
        QString const text = value.toMap ().value (
            QStringLiteral ("text")).toString ();
        sawRejectedRelay = sawRejectedRelay
            || text.contains (QStringLiteral (
                "RELAY MAIL rejected for N0CALL from K1ABC: Relay needed"));
      }

    QVERIFY (sawRejectedRelay);
    QVERIFY (relay.statisticsText ().contains (
        QStringLiteral ("VMail parking: off")));
  }

  void broadcastRadioAndAlertTags ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter adapter;
    adapter.setLocalStation ("IU8LMC", "JN70", "Salvo");
    QSignalSpy radioSpy {&adapter, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QSignalSpy broadcastSpy {&adapter, &FT2LinkQmlAdapter::broadcastsChanged};
    QSignalSpy alertSpy {&adapter, &FT2LinkQmlAdapter::alertsChanged};

    QVERIFY (adapter.alertTags ().contains (QStringLiteral ("SOS")));
    QVariantMap alertConfig = adapter.setCustomAlertTags ("wx, POTA, wx");
    QVERIFY (alertConfig.value ("ok").toBool ());
    QCOMPARE (adapter.customAlertTags ().size (), 2);
    QVERIFY (adapter.alertTags ().contains (QStringLiteral ("WX")));
    adapter.setRadioTxArmed (true);
    QVERIFY (adapter.transmitBroadcastRadio (QStringLiteral ("SOS CHECK NET"), 3000));
    QCOMPARE (radioSpy.size (), 1);
    QCOMPARE (adapter.broadcastCount (), 1);
    QCOMPARE (adapter.alertCount (), 1);
    QVERIFY (!adapter.radioTxArmed ());
    QVERIFY (broadcastSpy.size () >= 1);
    QVERIFY (alertSpy.size () >= 1);

    QList<QVariant> const request = radioSpy.takeFirst ();
    QCOMPARE (request[0].toString (), QStringLiteral ("FT2-Link BCAST"));
    QVariantMap const plan = request[2].toMap ();
    QCOMPARE (plan.value ("kind").toString (), QStringLiteral ("BCAST"));
    QCOMPARE (plan.value ("frameTypeName").toString (), QStringLiteral ("BROADCAST"));
    QCOMPARE (plan.value ("profileName").toString (), QStringLiteral ("NARROW"));

    QVariantMap firstBroadcast = adapter.broadcasts ().first ().toMap ();
    QCOMPARE (firstBroadcast.value ("source").toString (), QStringLiteral ("TX"));
    QCOMPARE (firstBroadcast.value ("fromCall").toString (), QStringLiteral ("IU8LMC"));
    QCOMPARE (firstBroadcast.value ("remoteCall").toString (), QStringLiteral ("ALL"));
    QCOMPARE (firstBroadcast.value ("directionName").toString (),
              QStringLiteral ("Outgoing"));
    QCOMPARE (firstBroadcast.value ("deliveryName").toString (),
              QStringLiteral ("Sent"));
    QCOMPARE (firstBroadcast.value ("kind").toString (), QStringLiteral ("BCAST"));
    QVERIFY (firstBroadcast.value ("broadcast").toBool ());
    QVERIFY (firstBroadcast.value ("alert").toBool ());

    adapter.setRadioTxArmed (true);
    QVERIFY (adapter.transmitBroadcastRadio (QStringLiteral ("WX UPDATE"), 3100));
    QCOMPARE (adapter.broadcastCount (), 2);
    QVERIFY (adapter.alertCount () >= 2);
    QVariantMap customBroadcast = adapter.broadcasts ().last ().toMap ();
    QCOMPARE (customBroadcast.value ("alertTags").toStringList (),
              QStringList {QStringLiteral ("WX")});

    decodium::ft2link::Frame incoming;
    incoming.type = decodium::ft2link::FrameType::Broadcast;
    incoming.profile = decodium::ft2link::Profile::Narrow;
    incoming.flags = decodium::ft2link::FlagEndOfMessage;
    QByteArray const payload = QByteArrayLiteral ("URGENT MEDICAL");
    incoming.payload.assign (
        reinterpret_cast<std::uint8_t const*> (payload.constData ()),
        reinterpret_cast<std::uint8_t const*> (payload.constData ()) + payload.size ());

    QVERIFY (adapter.ingestRadioFrameBytes (frameBytes (incoming),
                                           QStringLiteral ("K1ABC"),
                                           4000,
                                           true));
    QCOMPARE (adapter.broadcastCount (), 3);
    QVERIFY (adapter.alertCount () >= 3);
    QCOMPARE (adapter.transportState (), QStringLiteral ("ALERT RX"));
    QVariantMap secondBroadcast = adapter.broadcasts ().last ().toMap ();
    QCOMPARE (secondBroadcast.value ("source").toString (), QStringLiteral ("RX"));
    QCOMPARE (secondBroadcast.value ("fromCall").toString (), QStringLiteral ("K1ABC"));
    QCOMPARE (secondBroadcast.value ("remoteCall").toString (), QStringLiteral ("K1ABC"));
    QCOMPARE (secondBroadcast.value ("directionName").toString (),
              QStringLiteral ("Incoming"));
    QCOMPARE (secondBroadcast.value ("deliveryName").toString (),
              QStringLiteral ("Received"));
    QCOMPARE (secondBroadcast.value ("kind").toString (), QStringLiteral ("BCAST"));
    QVERIFY (secondBroadcast.value ("broadcast").toBool ());
    QVERIFY (secondBroadcast.value ("alert").toBool ());
  }

  void qsyBroadcastCarriesTargetFrequency ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter sender;
    sender.setLocalStation ("IU8LMC", "JN70", "Salvo");
    QSignalSpy radioSpy {&sender, &FT2LinkQmlAdapter::radioTxAudioRequested};

    QString const text = sender.qsyBroadcastText (
        14105750, QStringLiteral ("20m"), QStringLiteral ("data"));
    QCOMPARE (text, QStringLiteral ("QSY 14105750 Hz 20m [DATA]"));

    sender.setRadioTxArmed (true);
    QVERIFY (sender.transmitQsyBroadcastRadio (
        14105750, QStringLiteral ("20m"), QStringLiteral ("data"), 3000));
    QCOMPARE (radioSpy.size (), 1);
    QCOMPARE (sender.broadcastCount (), 1);
    QVERIFY (!sender.radioTxArmed ());

    QVariantMap const localBroadcast = sender.broadcasts ().last ().toMap ();
    QCOMPARE (localBroadcast.value ("source").toString (), QStringLiteral ("TX"));
    QCOMPARE (localBroadcast.value ("fromCall").toString (), QStringLiteral ("IU8LMC"));
    QVERIFY (localBroadcast.value ("qsy").toBool ());
    QCOMPARE (localBroadcast.value ("dialFrequencyHz").toLongLong (), 14105750LL);
    QCOMPARE (localBroadcast.value ("qsyLabel").toString (),
              QStringLiteral ("20m"));
    QCOMPARE (localBroadcast.value ("qsyReason").toString (),
              QStringLiteral ("DATA"));

    QList<QVariant> const request = radioSpy.takeFirst ();
    QVariantMap const plan = request[2].toMap ();
    QCOMPARE (plan.value ("kind").toString (), QStringLiteral ("BCAST"));

    FT2LinkQmlAdapter receiver;
    decodium::ft2link::Frame incoming;
    incoming.type = decodium::ft2link::FrameType::Broadcast;
    incoming.profile = decodium::ft2link::Profile::Narrow;
    incoming.flags = decodium::ft2link::FlagEndOfMessage;
    QByteArray const payload = text.toUtf8 ();
    incoming.payload.assign (
        reinterpret_cast<std::uint8_t const*> (payload.constData ()),
        reinterpret_cast<std::uint8_t const*> (payload.constData ())
            + payload.size ());

    QVERIFY (receiver.ingestRadioFrameBytes (
        frameBytes (incoming), QStringLiteral ("K1ABC"), 4000, true));
    QCOMPARE (receiver.broadcastCount (), 1);
    QVariantMap const incomingBroadcast = receiver.broadcasts ().last ().toMap ();
    QCOMPARE (incomingBroadcast.value ("source").toString (), QStringLiteral ("RX"));
    QCOMPARE (incomingBroadcast.value ("fromCall").toString (), QStringLiteral ("K1ABC"));
    QCOMPARE (incomingBroadcast.value ("text").toString (), text);
    QVERIFY (incomingBroadcast.value ("qsy").toBool ());
    QCOMPARE (incomingBroadcast.value ("dialFrequencyHz").toLongLong (), 14105750LL);
    QCOMPARE (incomingBroadcast.value ("qsyLabel").toString (),
              QStringLiteral ("20m"));
    QCOMPARE (incomingBroadcast.value ("qsyReason").toString (),
              QStringLiteral ("DATA"));
  }

  void wideBroadcastUsesSelectedWideProfileWhenPayloadExceedsNarrow ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter sender;
    sender.setLocalStation (QStringLiteral ("TESTA"), QStringLiteral ("JN70"), {});
    sender.setLocalCapabilities (true, true, true, true, 1, 0);

    FT2LinkQmlAdapter receiver;
    receiver.setLocalStation (QStringLiteral ("TESTB"), QStringLiteral ("FN42"), {});
    receiver.setLocalCapabilities (true, true, true, true, 1, 0);

    QString const text =
        QStringLiteral ("W500 broadcast payload over narrow");
    QVERIFY (text.toUtf8 ().size ()
             > static_cast<int> (
                 decodium::ft2link::profilePayloadCapacity (
                     decodium::ft2link::Profile::Narrow)));
    QVERIFY (text.toUtf8 ().size ()
             <= static_cast<int> (
                 decodium::ft2link::profilePayloadCapacity (
                     decodium::ft2link::Profile::Wide500)));

    QSignalSpy radioSpy {
      &sender, &FT2LinkQmlAdapter::radioTxAudioRequested};
    sender.setRadioTxArmed (true);
    QVERIFY (sender.transmitBroadcastRadio (text, 5000));
    QCOMPARE (radioSpy.size (), 1);

    QVariantMap plan;
    QVERIFY (deliverRadioRequest (radioSpy, receiver, 6200, &plan));
    QCOMPARE (plan.value (QStringLiteral ("kind")).toString (),
              QStringLiteral ("BCAST"));
    QCOMPARE (plan.value (QStringLiteral ("profileName")).toString (),
              QStringLiteral ("W500"));
    QCOMPARE (plan.value (QStringLiteral ("frameTypeName")).toString (),
              QStringLiteral ("BROADCAST"));

    QVariantMap const broadcast = receiver.broadcasts ().last ().toMap ();
    QCOMPARE (broadcast.value (QStringLiteral ("source")).toString (),
              QStringLiteral ("RX"));
    QCOMPARE (broadcast.value (QStringLiteral ("fromCall")).toString (),
              QStringLiteral ("TESTA"));
    QCOMPARE (broadcast.value (QStringLiteral ("text")).toString (), text);
  }

  void broadcastOverflowsW500EnvelopeToW2300 ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter sender;
    sender.setLocalStation (QStringLiteral ("TESTA"), QStringLiteral ("JN70"), {});
    sender.setLocalCapabilities (true, false, false, false, 1, 0);

    FT2LinkQmlAdapter receiver;
    receiver.setLocalStation (QStringLiteral ("TESTB"), QStringLiteral ("FN42"), {});
    receiver.setLocalCapabilities (true, false, false, false, 1, 0);

    QString const text =
        QStringLiteral ("W500 envelope overflow must climb to W2300");
    QVERIFY (text.toUtf8 ().size ()
             <= static_cast<int> (
                 decodium::ft2link::profilePayloadCapacity (
                     decodium::ft2link::Profile::Wide500)));
    QVERIFY ((QStringLiteral ("D4B1|TESTA|") + text).toUtf8 ().size ()
             > static_cast<int> (
                 decodium::ft2link::profilePayloadCapacity (
                     decodium::ft2link::Profile::Wide500)));

    QSignalSpy radioSpy {
      &sender, &FT2LinkQmlAdapter::radioTxAudioRequested};
    sender.setRadioTxArmed (true);
    QVERIFY (sender.transmitBroadcastRadio (text, 7000));
    QCOMPARE (radioSpy.size (), 1);

    QVariantMap plan;
    QVERIFY (deliverRadioRequest (radioSpy, receiver, 8200, &plan));
    QCOMPARE (plan.value (QStringLiteral ("kind")).toString (),
              QStringLiteral ("BCAST"));
    QCOMPARE (plan.value (QStringLiteral ("profileName")).toString (),
              QStringLiteral ("W2300"));
    QCOMPARE (plan.value (QStringLiteral ("frameTypeName")).toString (),
              QStringLiteral ("BROADCAST"));

    QVariantMap const broadcast = receiver.broadcasts ().last ().toMap ();
    QCOMPARE (broadcast.value (QStringLiteral ("fromCall")).toString (),
              QStringLiteral ("TESTA"));
    QCOMPARE (broadcast.value (QStringLiteral ("text")).toString (), text);
  }

  void pathFinderBroadcastsUseContactHistory ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter relay;
    relay.setLocalStation ("IU8LMC", "JN70", "Salvo");
    QVERIFY (relay.observeStation (
        QStringLiteral ("N0CALL"),
        QStringLiteral ("EM12"),
        QStringLiteral ("Lee"),
        true,
        true,
        true,
        true,
        true,
        2,
        0,
        1000));

    QVariantMap candidate = relay.pathFinderCandidate (
        QStringLiteral ("N0CALL"), 61000);
    QVERIFY (candidate.value ("canRespond").toBool ());
    QCOMPARE (candidate.value ("locator").toString (), QStringLiteral ("EM12"));
    QCOMPARE (candidate.value ("ageMinutes").toULongLong (), 1ull);

    QSignalSpy radioSpy {&relay, &FT2LinkQmlAdapter::radioTxAudioRequested};
    relay.setRadioTxArmed (true);
    QVERIFY (relay.transmitPathFinderResponseRadio (
        QStringLiteral ("N0CALL"), 61000));
    QCOMPARE (radioSpy.size (), 1);
    QCOMPARE (relay.transportState (), QStringLiteral ("PATH RESP TX"));
    QVariantMap responsePlan = radioSpy.takeFirst ()[2].toMap ();
    QCOMPARE (responsePlan.value ("kind").toString (),
              QStringLiteral ("PATH_ACK"));
    QCOMPARE (responsePlan.value ("frameTypeName").toString (),
              QStringLiteral ("BROADCAST"));
    QVERIFY (relay.broadcasts ().last ().toMap ().value (
                 "text").toString ().startsWith (
                     QStringLiteral ("P! N0CALL IU8LMC")));

    FT2LinkQmlAdapter requester;
    requester.setLocalStation ("K1ABC", "FN42", "Ann");
    requester.setRadioTxArmed (true);
    QVERIFY (requester.transmitPathFinderRadio (
        QStringLiteral ("N0CALL"), 70000));
    QCOMPARE (requester.transportState (), QStringLiteral ("PATH TX"));
    QCOMPARE (requester.broadcasts ().last ().toMap ().value (
                  "text").toString (),
              QStringLiteral ("P? N0CALL K1ABC"));

    decodium::ft2link::Frame requestFrame;
    requestFrame.type = decodium::ft2link::FrameType::Broadcast;
    requestFrame.profile = decodium::ft2link::Profile::Narrow;
    requestFrame.flags = decodium::ft2link::FlagEndOfMessage;
    QByteArray const requestPayload = QByteArrayLiteral ("P? N0CALL K1ABC");
    requestFrame.payload.assign (
        reinterpret_cast<std::uint8_t const*> (requestPayload.constData ()),
        reinterpret_cast<std::uint8_t const*> (requestPayload.constData ())
            + requestPayload.size ());

    QVERIFY (relay.ingestRadioFrameBytes (
        frameBytes (requestFrame), QStringLiteral ("K1ABC"), 71000, true));
    QCOMPARE (relay.transportState (), QStringLiteral ("PATH RX"));
    QCOMPARE (relay.pathReportCount (), 1);
    QVariantMap const requestReport = relay.pathReports ().first ().toMap ();
    QCOMPARE (requestReport.value ("kind").toString (), QStringLiteral ("PATH?"));
    QCOMPARE (requestReport.value ("remoteCall").toString (),
              QStringLiteral ("K1ABC"));
    QCOMPARE (requestReport.value ("targetCall").toString (),
              QStringLiteral ("N0CALL"));
    QVERIFY (requestReport.value ("detail").toString ().contains (
        QStringLiteral ("heard 1m ago")));
    QVERIFY (relay.alertCount () >= 1);
    QVariantMap pathAlert = relay.alertEvents ().last ().toMap ();
    QCOMPARE (pathAlert.value ("source").toString (), QStringLiteral ("Path"));
    QCOMPARE (pathAlert.value ("tag").toString (), QStringLiteral ("PATH"));
    QVERIFY (pathAlert.value ("text").toString ().contains (
        QStringLiteral ("PATH request from K1ABC for N0CALL")));

    decodium::ft2link::Frame responseFrame;
    responseFrame.type = decodium::ft2link::FrameType::Broadcast;
    responseFrame.profile = decodium::ft2link::Profile::Narrow;
    responseFrame.flags = decodium::ft2link::FlagEndOfMessage;
    QByteArray const responsePayload =
        QByteArrayLiteral ("P! N0CALL IU8LMC EM12 1M");
    responseFrame.payload.assign (
        reinterpret_cast<std::uint8_t const*> (responsePayload.constData ()),
        reinterpret_cast<std::uint8_t const*> (responsePayload.constData ())
            + responsePayload.size ());

    QVERIFY (requester.ingestRadioFrameBytes (
        frameBytes (responseFrame), QStringLiteral ("IU8LMC"), 72000, true));
    QCOMPARE (requester.transportState (), QStringLiteral ("PATH RX"));
    QCOMPARE (requester.pathReportCount (), 1);
    QVariantMap const responseReport = requester.pathReports ().first ().toMap ();
    QCOMPARE (responseReport.value ("kind").toString (),
              QStringLiteral ("PATH!"));
    QCOMPARE (responseReport.value ("remoteCall").toString (),
              QStringLiteral ("IU8LMC"));
    QCOMPARE (responseReport.value ("targetCall").toString (),
              QStringLiteral ("N0CALL"));
    QCOMPARE (responseReport.value ("relayCall").toString (),
              QStringLiteral ("IU8LMC"));
    QCOMPARE (responseReport.value ("locator").toString (),
              QStringLiteral ("EM12"));
    QVariantMap foundAlert = requester.alertEvents ().last ().toMap ();
    QCOMPARE (foundAlert.value ("source").toString (), QStringLiteral ("Path"));
    QVERIFY (foundAlert.value ("text").toString ().contains (
        QStringLiteral ("PATH found N0CALL via IU8LMC")));
    QVariantMap relayHint = requester.pathRelayCandidate (
        QStringLiteral ("N0CALL"), 73000);
    QVERIFY (relayHint.value ("canRelay").toBool ());
    QCOMPARE (relayHint.value ("relayCall").toString (),
              QStringLiteral ("IU8LMC"));
    QCOMPARE (relayHint.value ("locator").toString (),
              QStringLiteral ("EM12"));
    QCOMPARE (relayHint.value ("parkedMailboxCount").toInt (), 0);

    QVERIFY (requester.parkMailbox (
        QStringLiteral ("N0CALL"),
        QStringLiteral ("Path relay"),
        QStringLiteral ("Message to forward over path relay"),
        73500));
    relayHint = requester.pathRelayCandidate (
        QStringLiteral ("N0CALL"), 74000);
    QCOMPARE (relayHint.value ("parkedMailboxCount").toInt (), 1);
    QVERIFY (relayHint.value ("readyToForward").toBool ());
    QVariantMap workflow = requester.relayWorkflowForStation (
        QStringLiteral ("IU8LMC"), 74000);
    QVERIFY (workflow.value ("canRelay").toBool ());
    QCOMPARE (workflow.value ("targetCall").toString (),
              QStringLiteral ("N0CALL"));
    QVERIFY (requester.observeStation (
        QStringLiteral ("IU8LMC"),
        QStringLiteral ("JN70"),
        QStringLiteral ("Salvo"),
        true,
        true,
        true,
        true,
        true,
        2,
        0,
        74500));
    workflow = requester.relayWorkflowForStation (
        QStringLiteral ("IU8LMC"), 75000);
    QVERIFY (workflow.value ("canRelay").toBool ());
    QVERIFY (workflow.value ("readyToForward").toBool ());
    QCOMPARE (workflow.value ("targetCall").toString (),
              QStringLiteral ("N0CALL"));
    QCOMPARE (workflow.value ("relayCall").toString (),
              QStringLiteral ("IU8LMC"));
    QCOMPARE (workflow.value ("parkedMailboxCount").toInt (), 1);
    QCOMPARE (workflow.value ("priority").toString (),
              QStringLiteral ("NORMAL"));
    QVERIFY (workflow.value ("line").toString ().contains (
        QStringLiteral ("Relay IU8LMC -> N0CALL")));
    QVariantList const relayStations =
        requester.activeStations (75000, 300000, false);
    bool sawRelayBadge = false;
    for (QVariant const& value : relayStations)
      {
        QVariantMap const station = value.toMap ();
        if (station.value ("call").toString () == QStringLiteral ("IU8LMC"))
          {
            sawRelayBadge =
                station.value ("pathRelayTarget").toString ()
                    == QStringLiteral ("N0CALL")
                && station.value ("pathRelayMailboxCount").toInt () == 1
                && station.value ("relayWorkflowReady").toBool ()
                && station.value ("relayWorkflowBadge").toString ()
                    == QStringLiteral ("RLY>N0CALL")
                && station.value ("relayWorkflowLine").toString ().contains (
                    QStringLiteral ("mail 1"));
          }
      }
    QVERIFY (sawRelayBadge);
  }

  void digipeaterForwardsOnceAndDeliversMultiHop ()
  {
    FT2LinkQmlAdapter source;
    source.setLocalStation ("TESTA", "JN70", "A");
    QString const envelope = source.digipeaterEnvelopeText (
        QStringLiteral ("TESTB"),
        QStringLiteral ("multi hop payload"),
        2,
        1000);
    QVERIFY (!envelope.isEmpty ());
    QVERIFY (envelope.startsWith (QStringLiteral ("DG1|TESTA|TESTB|")));

    decodium::ft2link::Frame sourceFrame;
    sourceFrame.type = decodium::ft2link::FrameType::Broadcast;
    sourceFrame.profile = decodium::ft2link::Profile::Wide2300;
    sourceFrame.flags = decodium::ft2link::FlagEndOfMessage;
    QByteArray const sourcePayload = envelope.toUtf8 ();
    sourceFrame.payload.assign (
        reinterpret_cast<std::uint8_t const*> (sourcePayload.constData ()),
        reinterpret_cast<std::uint8_t const*> (sourcePayload.constData ())
            + sourcePayload.size ());

    FT2LinkQmlAdapter relay;
    relay.setLocalStation ("TESTR", "JN71", "Relay");
    QVariantMap const configured = relay.configureDigipeater (true, 2);
    QVERIFY (configured.value (QStringLiteral ("ok")).toBool ());
    QVERIFY (relay.digipeaterEnabled ());

    QSignalSpy relayRadioSpy {&relay, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QVERIFY (relay.ingestRadioFrameBytes (
        frameBytes (sourceFrame), QStringLiteral ("TESTA"), 2000, true));
    QCOMPARE (relayRadioSpy.size (), 1);
    QCOMPARE (relay.transportState (), QStringLiteral ("DIGI RX"));
    QVariantMap const relayEvent =
        relay.digipeaterEvents ().first ().toMap ();
    QCOMPARE (relayEvent.value (QStringLiteral ("state")).toString (),
              QStringLiteral ("Forwarded"));
    QCOMPARE (relayEvent.value (QStringLiteral ("path")).toString (),
              QStringLiteral ("TESTA>TESTR"));

    QString const forwardedText = relay.broadcasts ().last ().toMap ().value (
        QStringLiteral ("text")).toString ();
    QVERIFY (forwardedText.startsWith (QStringLiteral ("DG1|TESTA|TESTB|")));
    QVERIFY (forwardedText.contains (QStringLiteral ("|1|TESTA,TESTR|")));

    QVERIFY (relay.ingestRadioFrameBytes (
        frameBytes (sourceFrame), QStringLiteral ("TESTA"), 2100, true));
    QCOMPARE (relayRadioSpy.size (), 1);
    QCOMPARE (relay.digipeaterEvents ().first ().toMap ().value (
                  QStringLiteral ("state")).toString (),
              QStringLiteral ("Duplicate"));

    decodium::ft2link::Frame forwardedFrame;
    forwardedFrame.type = decodium::ft2link::FrameType::Broadcast;
    forwardedFrame.profile = decodium::ft2link::Profile::Wide2300;
    forwardedFrame.flags = decodium::ft2link::FlagEndOfMessage;
    QByteArray const forwardedPayload = forwardedText.toUtf8 ();
    forwardedFrame.payload.assign (
        reinterpret_cast<std::uint8_t const*> (forwardedPayload.constData ()),
        reinterpret_cast<std::uint8_t const*> (forwardedPayload.constData ())
            + forwardedPayload.size ());

    FT2LinkQmlAdapter dest;
    dest.setLocalStation ("TESTB", "JN72", "B");
    QVERIFY (dest.ingestRadioFrameBytes (
        frameBytes (forwardedFrame), QStringLiteral ("TESTR"), 3000, true));
    QCOMPARE (dest.transportState (), QStringLiteral ("DIGI RX"));
    QVariantMap const delivered =
        dest.digipeaterEvents ().first ().toMap ();
    QCOMPARE (delivered.value (QStringLiteral ("state")).toString (),
              QStringLiteral ("Delivered"));
    QCOMPARE (delivered.value (QStringLiteral ("payloadText")).toString (),
              QStringLiteral ("multi hop payload"));
    QCOMPARE (dest.pathReportCount (), 1);
    QCOMPARE (dest.pathReports ().first ().toMap ().value (
                  QStringLiteral ("kind")).toString (),
              QStringLiteral ("DIGI"));
  }

  void pingRadioRoundTrip ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter sender;
    FT2LinkQmlAdapter receiver;
    sender.setLocalStation ("IU8LMC", "JN70", "Salvo");
    receiver.setLocalStation ("K1ABC", "FN42", "Ann");

    QSignalSpy senderRadioSpy {
        &sender, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QSignalSpy receiverRadioSpy {
        &receiver, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QSignalSpy senderPingSpy {&sender, &FT2LinkQmlAdapter::pingLogChanged};
    QSignalSpy receiverPingSpy {&receiver, &FT2LinkQmlAdapter::pingLogChanged};

    sender.setRadioTxArmed (true);
    QVERIFY (sender.transmitPingRadio (QStringLiteral ("K1ABC"), 3000));
    QCOMPARE (senderRadioSpy.size (), 1);
    QCOMPARE (sender.pingCount (), 1);
    QVERIFY (!sender.radioTxArmed ());
    QVERIFY (senderPingSpy.size () >= 1);

    QList<QVariant> const pingRequest = senderRadioSpy.takeFirst ();
    QCOMPARE (pingRequest[0].toString (), QStringLiteral ("FT2-Link PING"));
    QVariantMap const pingPlan = pingRequest[2].toMap ();
    QCOMPARE (pingPlan.value ("kind").toString (), QStringLiteral ("PING"));
    QCOMPARE (pingPlan.value ("frameTypeName").toString (), QStringLiteral ("PING"));
    QCOMPARE (pingPlan.value ("profileName").toString (), QStringLiteral ("NARROW"));
    QCOMPARE (pingPlan.value ("remoteCall").toString (), QStringLiteral ("K1ABC"));
    quint16 const token = static_cast<quint16> (
        pingPlan.value ("sequence").toUInt ());
    QVERIFY (token != 0u);

    QVariantMap pending = sender.pingLog ().first ().toMap ();
    QCOMPARE (pending.value ("remoteCall").toString (), QStringLiteral ("K1ABC"));
    QCOMPARE (pending.value ("state").toString (), QStringLiteral ("Pending"));
    QCOMPARE (pending.value ("token").toUInt (), static_cast<uint> (token));

    decodium::ft2link::Frame incomingPing;
    incomingPing.type = decodium::ft2link::FrameType::Ping;
    incomingPing.profile = decodium::ft2link::Profile::Narrow;
    incomingPing.flags = decodium::ft2link::FlagEndOfMessage;
    incomingPing.sequence = token;
    QByteArray const senderCall = QByteArrayLiteral ("IU8LMC");
    incomingPing.payload.assign (
        reinterpret_cast<std::uint8_t const*> (senderCall.constData ()),
        reinterpret_cast<std::uint8_t const*> (senderCall.constData ())
            + senderCall.size ());

    QVERIFY (receiver.ingestRadioFrameBytes (
        frameBytes (incomingPing), "", 3100, true));
    QCOMPARE (receiver.pingCount (), 1);
    QCOMPARE (receiver.transportState (), QStringLiteral ("PING RX"));
    QVERIFY (receiverPingSpy.size () >= 1);
    QCOMPARE (receiverRadioSpy.size (), 1);

    QVariantMap received = receiver.pingLog ().first ().toMap ();
    QCOMPARE (received.value ("direction").toString (), QStringLiteral ("Incoming"));
    QCOMPARE (received.value ("remoteCall").toString (), QStringLiteral ("IU8LMC"));
    QCOMPARE (received.value ("state").toString (), QStringLiteral ("Received"));
    QCOMPARE (received.value ("token").toUInt (), static_cast<uint> (token));

    QList<QVariant> const ackRequest = receiverRadioSpy.takeFirst ();
    QCOMPARE (ackRequest[0].toString (), QStringLiteral ("FT2-Link PING_ACK"));
    QVariantMap const ackPlan = ackRequest[2].toMap ();
    QCOMPARE (ackPlan.value ("kind").toString (), QStringLiteral ("PING_ACK"));
    QCOMPARE (ackPlan.value ("frameTypeName").toString (), QStringLiteral ("PING_ACK"));
    QCOMPARE (ackPlan.value ("profileName").toString (), QStringLiteral ("NARROW"));
    QCOMPARE (ackPlan.value ("sequence").toUInt (), static_cast<uint> (token));
    QVERIFY (ackPlan.value ("autoAck").toBool ());

    decodium::ft2link::Frame pingAck;
    pingAck.type = decodium::ft2link::FrameType::PingAck;
    pingAck.profile = decodium::ft2link::Profile::Narrow;
    pingAck.flags = decodium::ft2link::FlagEndOfMessage;
    pingAck.sequence = token;
    QByteArray const receiverCall = QByteArrayLiteral ("K1ABC");
    pingAck.payload.assign (
        reinterpret_cast<std::uint8_t const*> (receiverCall.constData ()),
        reinterpret_cast<std::uint8_t const*> (receiverCall.constData ())
            + receiverCall.size ());

    QVERIFY (sender.ingestRadioFrameBytes (
        frameBytes (pingAck), QStringLiteral ("K1ABC"), 3250, false));
    QCOMPARE (sender.pingCount (), 2);
    QCOMPARE (sender.transportState (), QStringLiteral ("PING OK"));

    QVariantMap reply = sender.pingLog ().first ().toMap ();
    QCOMPARE (reply.value ("direction").toString (), QStringLiteral ("Incoming"));
    QCOMPARE (reply.value ("remoteCall").toString (), QStringLiteral ("K1ABC"));
    QCOMPARE (reply.value ("state").toString (), QStringLiteral ("Reply"));
    QCOMPARE (reply.value ("token").toUInt (), static_cast<uint> (token));
    QCOMPARE (reply.value ("rttMs").toULongLong (), 250ull);

    sender.clearPingLog ();
    QCOMPARE (sender.pingCount (), 0);
    QVERIFY (sender.pingLog ().isEmpty ());

    FT2LinkQmlAdapter muted;
    muted.setLocalStation ("N0PING", "FN31", "Muted");
    QSignalSpy mutedRadioSpy {
        &muted, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QVERIFY (muted.configureIncomingPings (false)
                 .value (QStringLiteral ("ok")).toBool ());
    QVERIFY (!muted.incomingPingsEnabled ());
    QVERIFY (muted.ingestRadioFrameBytes (
        frameBytes (incomingPing), "", 3300, true));
    QCOMPARE (muted.pingCount (), 1);
    QCOMPARE (muted.transportState (), QStringLiteral ("PING REJECTED"));
    QCOMPARE (mutedRadioSpy.size (), 0);
    QVariantMap rejected = muted.pingLog ().first ().toMap ();
    QCOMPARE (rejected.value ("direction").toString (),
              QStringLiteral ("Incoming"));
    QCOMPARE (rejected.value ("state").toString (),
              QStringLiteral ("Rejected"));
  }

  void mailboxEnvelopeUsesReliableDataSession ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter caller;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    quint16 const sessionId =
        connectWideSession (caller, "K1ABC", "FN42", 1000);
    QVERIFY (sessionId != 0u);

    QSignalSpy radioSpy {&caller, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QSignalSpy mailboxSpy {&caller, &FT2LinkQmlAdapter::mailboxChanged};

    caller.setRadioTxArmed (true);
    QVERIFY (caller.transmitMailboxRadio (
        sessionId,
        QStringLiteral ("K1ABC"),
        QStringLiteral ("SITREP"),
        QStringLiteral ("All stations normal"),
        2000));
    QCOMPARE (radioSpy.size (), 1);
    QCOMPARE (caller.mailboxCount (), 1);
    QVERIFY (mailboxSpy.size () >= 1);
    QVERIFY (!caller.radioTxArmed ());
    QCOMPARE (caller.transportState (), QStringLiteral ("MAIL TX"));

    QVariantList mailbox = caller.mailbox ();
    QVariantMap outgoing = mailbox.first ().toMap ();
    QCOMPARE (outgoing.value ("direction").toString (),
              QStringLiteral ("Outgoing"));
    QCOMPARE (outgoing.value ("toCall").toString (), QStringLiteral ("K1ABC"));
    QCOMPARE (outgoing.value ("subject").toString (), QStringLiteral ("SITREP"));
    QCOMPARE (outgoing.value ("state").toString (), QStringLiteral ("Pending"));

    QList<QVariant> const request = radioSpy.takeFirst ();
    QCOMPARE (request[0].toString (), QStringLiteral ("FT2-Link MAIL K1ABC"));
    QVariantMap plan = request[2].toMap ();
    QVERIFY (plan.value ("mailbox").toBool ());
    QCOMPARE (plan.value ("text").toString (),
              QStringLiteral ("MAIL to K1ABC: SITREP"));

    decodium::ft2link::Frame ack =
        decodium::ft2link::makeAckFrame (
            decodium::ft2link::Profile::Wide2300,
            sessionId,
            0u,
            0x0001u);
    QVERIFY (caller.ingestRadioFrameBytes (
        frameBytes (ack), "K1ABC", 2100, false));
    mailbox = caller.mailbox ();
    QCOMPARE (mailbox.first ().toMap ().value ("state").toString (),
              QStringLiteral ("Delivered"));

    QString const inboundEnvelope = QStringLiteral ("FT2M1|IU8LMC|K1ABC|%1|%2")
        .arg (QString::fromLatin1 (QByteArrayLiteral ("Reply").toHex ()),
              QString::fromLatin1 (QByteArrayLiteral ("Received and copied").toHex ()));
    decodium::ft2link::Frame data;
    data.type = decodium::ft2link::FrameType::Data;
    data.profile = decodium::ft2link::Profile::Wide2300;
    data.sessionId = sessionId;
    data.sequence = 0u;
    data.flags = decodium::ft2link::FlagEndOfMessage;
    QByteArray const payload = inboundEnvelope.toUtf8 ();
    data.payload.assign (payload.begin (), payload.end ());

    QVERIFY (caller.ingestRadioFrameBytes (
        frameBytes (data), "K1ABC", 10000, false));
    QCOMPARE (caller.mailboxCount (), 2);
    QVariantMap incoming = caller.mailbox ().last ().toMap ();
    QCOMPARE (incoming.value ("direction").toString (),
              QStringLiteral ("Incoming"));
    QCOMPARE (incoming.value ("fromCall").toString (), QStringLiteral ("K1ABC"));
    QCOMPARE (incoming.value ("subject").toString (), QStringLiteral ("Reply"));
    QCOMPARE (incoming.value ("body").toString (),
              QStringLiteral ("Received and copied"));
    QCOMPARE (incoming.value ("state").toString (), QStringLiteral ("Received"));

    QVariantList messages = caller.messages (sessionId);
    QCOMPARE (messages.last ().toMap ().value ("text").toString (),
              QStringLiteral ("MAIL from K1ABC: Reply"));

    quint32 const incomingMailId = incoming.value ("id").toUInt ();
    QVERIFY (caller.markMailboxRead (incomingMailId, true, 10100));
    QCOMPARE (caller.mailbox ().last ().toMap ().value ("state").toString (),
              QStringLiteral ("Read"));
    QVERIFY (caller.markMailboxRead (incomingMailId, false, 10200));
    QCOMPARE (caller.mailbox ().last ().toMap ().value ("state").toString (),
              QStringLiteral ("Received"));
    QVERIFY (caller.deleteMailboxMessage (incomingMailId));
    QCOMPARE (caller.mailboxCount (), 1);
  }

  void typedMailboxTracksUrgentEmcommUnreadAndExport ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    QTemporaryDir tempDir;
    QVERIFY (tempDir.isValid ());
    QString const storePath = tempDir.filePath (
        QStringLiteral ("ft2link-mail-state.json"));

    FT2LinkQmlAdapter caller;
    caller.setLocalStorePath (storePath);
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    quint16 const sessionId =
        connectWideSession (caller, "K1ABC", "FN42", 1000);
    QVERIFY (sessionId != 0u);

    QSignalSpy radioSpy {&caller, &FT2LinkQmlAdapter::radioTxAudioRequested};
    caller.setRadioTxArmed (true);
    QVERIFY (caller.transmitMailboxRadioTyped (
        sessionId,
        QStringLiteral ("K1ABC"),
        QStringLiteral ("ICS"),
        QStringLiteral ("Shelter needs water"),
        true,
        true,
        2000));
    QCOMPARE (radioSpy.size (), 1);
    QVariantMap outgoing = caller.mailbox ().first ().toMap ();
    QVERIFY (outgoing.value ("urgent").toBool ());
    QVERIFY (outgoing.value ("emcomm").toBool ());
    QCOMPARE (outgoing.value ("priority").toString (),
              QStringLiteral ("URGENT+EMCOMM"));
    QCOMPARE (caller.mailboxUnreadCount (), 0);
    QVariantMap plan = radioSpy.takeFirst ()[2].toMap ();
    QVERIFY (plan.value ("mailboxUrgent").toBool ());
    QVERIFY (plan.value ("mailboxEmcomm").toBool ());
    QCOMPARE (plan.value ("text").toString (),
              QStringLiteral ("MAIL to K1ABC: URGENT EMCOMM ICS"));

    QString const inboundEnvelope = QStringLiteral ("FT2M2|IU8LMC|K1ABC|UE|%1|%2")
        .arg (hexUtf8 (QStringLiteral ("Reply")),
              hexUtf8 (QStringLiteral ("Copy urgent EmComm")));
    QVERIFY (caller.appendIncomingText (sessionId, inboundEnvelope, 3000));
    QCOMPARE (caller.mailboxCount (), 2);
    QCOMPARE (caller.mailboxUnreadCount (), 1);
    QVariantMap incoming = caller.mailbox ().last ().toMap ();
    QVERIFY (incoming.value ("urgent").toBool ());
    QVERIFY (incoming.value ("emcomm").toBool ());
    QVERIFY (incoming.value ("unread").toBool ());
    QCOMPARE (incoming.value ("priority").toString (),
              QStringLiteral ("URGENT+EMCOMM"));
    QCOMPARE (caller.messages (sessionId).last ().toMap ().value (
                  "text").toString (),
              QStringLiteral ("MAIL from K1ABC: URGENT EMCOMM Reply"));
    QString const mailboxExport = caller.mailboxText ();
    QVERIFY (mailboxExport.contains (QStringLiteral ("UNREAD")));
    QVERIFY (mailboxExport.contains (QStringLiteral ("URGENT+EMCOMM")));

    quint32 const incomingMailId = incoming.value ("id").toUInt ();
    QVERIFY (caller.markMailboxRead (incomingMailId, true, 3100));
    QCOMPARE (caller.mailboxUnreadCount (), 0);

    QVERIFY (caller.saveLocalStore ());
    FT2LinkQmlAdapter restored;
    restored.setLocalStorePath (storePath);
    QVERIFY (restored.loadLocalStore ());
    QCOMPARE (restored.mailboxCount (), 2);
    QVariantMap restoredIncoming = restored.mailbox ().last ().toMap ();
    QVERIFY (restoredIncoming.value ("urgent").toBool ());
    QVERIFY (restoredIncoming.value ("emcomm").toBool ());
    QCOMPARE (restoredIncoming.value ("state").toString (),
              QStringLiteral ("Read"));
  }

  void mailboxEmailGatewayBuildsMailtoAndEml ()
  {
    QTemporaryDir tempDir;
    QVERIFY (tempDir.isValid ());
    QString const storePath = tempDir.filePath (
        QStringLiteral ("ft2link-email-gateway-state.json"));

    FT2LinkQmlAdapter adapter;
    adapter.setLocalStorePath (storePath);
    adapter.setLocalStation ("IU8LMC", "JN70", "Salvo");
    adapter.setLocalOperatorProfile (
        QStringLiteral ("Naples"),
        QStringLiteral ("salvo@example.net"),
        QString {},
        QString {},
        QString {},
        QString {},
        QString {});

    QVERIFY (adapter.parkMailboxTyped (
        QStringLiteral ("K1ABC"),
        QStringLiteral ("ICS update"),
        QStringLiteral ("Please forward to k1abc@example.com. Shelter ready."),
        true,
        true,
        1000));
    QCOMPARE (adapter.mailboxCount (), 1);
    QVariantMap mail = adapter.mailbox ().first ().toMap ();
    quint32 const mailId = mail.value (QStringLiteral ("id")).toUInt ();
    QVariantMap draft = adapter.mailboxEmailGateway (mailId, QString {});
    QVERIFY (draft.value (QStringLiteral ("ok")).toBool ());
    QVERIFY (draft.value (QStringLiteral ("mailtoReady")).toBool ());
    QCOMPARE (draft.value (QStringLiteral ("toEmail")).toString (),
              QStringLiteral ("k1abc@example.com"));
    QVERIFY (draft.value (QStringLiteral ("subject")).toString ().contains (
        QStringLiteral ("URGENT+EMCOMM")));
    QVERIFY (draft.value (QStringLiteral ("mailtoUrl")).toString ().startsWith (
        QStringLiteral ("mailto:")));
    QString const eml = draft.value (QStringLiteral ("eml")).toString ();
    QVERIFY (eml.contains (QStringLiteral ("X-Decodium-FT2Link-Mailbox-Id")));
    QVERIFY (eml.contains (QStringLiteral ("X-Decodium-FT2Link-Priority: URGENT+EMCOMM")));
    QVERIFY (eml.contains (QStringLiteral ("Content-Type: text/plain; charset=UTF-8")));
    QVERIFY (eml.contains (QStringLiteral ("Please forward to k1abc@example.com")));
    QVERIFY (draft.value (QStringLiteral ("emlFileName")).toString ().endsWith (
        QStringLiteral (".eml")));
    QCOMPARE (adapter.mailboxEmailGatewayText (mailId, QString {}), eml);
    QVERIFY (adapter.markMailboxEmailGateway (
        mailId,
        QStringLiteral ("Sent"),
        QStringLiteral ("SMTP accepted VMail email"),
        3000));
    mail = adapter.mailbox ().first ().toMap ();
    QCOMPARE (mail.value (QStringLiteral ("emailGatewayState")).toString (),
              QStringLiteral ("Sent"));
    QCOMPARE (mail.value (QStringLiteral ("emailGatewayDetail")).toString (),
              QStringLiteral ("SMTP accepted VMail email"));
    QVERIFY (adapter.mailboxText ().contains (
        QStringLiteral ("Email gateway: Sent")));
    QVERIFY (adapter.saveLocalStore ());

    FT2LinkQmlAdapter restoredGateway;
    restoredGateway.setLocalStorePath (storePath);
    QVERIFY (restoredGateway.loadLocalStore ());
    QVariantMap restoredMail = restoredGateway.mailbox ().first ().toMap ();
    QCOMPARE (restoredMail.value (
                  QStringLiteral ("emailGatewayState")).toString (),
              QStringLiteral ("Sent"));

    QVERIFY (adapter.parkMailboxTyped (
        QStringLiteral ("N0CALL"),
        QStringLiteral ("No address"),
        QStringLiteral ("No email in this VMail"),
        false,
        false,
        2000));
    QVariantMap second = adapter.mailbox ().last ().toMap ();
    QVariantMap fallbackDraft = adapter.mailboxEmailGateway (
        second.value (QStringLiteral ("id")).toUInt (),
        QStringLiteral ("fallback@example.org"));
    QVERIFY (fallbackDraft.value (QStringLiteral ("ok")).toBool ());
    QCOMPARE (fallbackDraft.value (QStringLiteral ("toEmail")).toString (),
              QStringLiteral ("fallback@example.org"));
  }

  void parkedMailboxPromotesWhenDestinationIsHeard ()
  {
    QTemporaryDir tempDir;
    QVERIFY (tempDir.isValid ());
    QString const storePath = tempDir.filePath (
        QStringLiteral ("ft2link-relay-state.json"));

    FT2LinkQmlAdapter adapter;
    adapter.setLocalStorePath (storePath);
    adapter.setLocalStation ("IU8LMC", "JN70", "Salvo");
    QSignalSpy mailboxSpy {&adapter, &FT2LinkQmlAdapter::mailboxChanged};
    QSignalSpy alertSpy {&adapter, &FT2LinkQmlAdapter::alertsChanged};

    QVERIFY (adapter.parkMailbox (
        QStringLiteral ("K1ABC"),
        QStringLiteral ("Relay"),
        QStringLiteral ("Park this for relay"),
        1000));
    QCOMPARE (adapter.mailboxCount (), 1);
    QCOMPARE (adapter.transportState (), QStringLiteral ("MAIL PARK"));

    QVariantMap parked = adapter.mailbox ().first ().toMap ();
    QCOMPARE (parked.value ("direction").toString (),
              QStringLiteral ("Parked"));
    QCOMPARE (parked.value ("state").toString (), QStringLiteral ("Parked"));
    QCOMPARE (parked.value ("toCall").toString (), QStringLiteral ("K1ABC"));
    QCOMPARE (parked.value ("relayReady").toBool (), false);
    QCOMPARE (parked.value ("relayNotifiedAtMs").toULongLong (), 0ull);

    QVERIFY (adapter.observeStation (
        QStringLiteral ("K1ABC"),
        QStringLiteral ("FN42"),
        QStringLiteral ("Ann"),
        true,
        true,
        true,
        true,
        true,
        2,
        0,
        2000));
    QCOMPARE (adapter.mailboxCount (), 1);
    QVariantMap ready = adapter.mailbox ().first ().toMap ();
    QCOMPARE (ready.value ("state").toString (),
              QStringLiteral ("Relay ready"));
    QCOMPARE (ready.value ("relayReady").toBool (), true);
    QCOMPARE (ready.value ("relayNotifiedAtMs").toULongLong (), 2000ull);
    QVariantList const stations = adapter.activeStations (2000, 300000, false);
    QVERIFY (!stations.isEmpty ());
    QVariantMap const station = stations.first ().toMap ();
    QCOMPARE (station.value ("parkedMailboxCount").toInt (), 1);
    QCOMPARE (station.value ("relayReadyMailboxCount").toInt (), 1);
    QVariantMap const stationMail =
        station.value ("mailboxSummary").toMap ();
    QCOMPARE (stationMail.value ("subject").toString (),
              QStringLiteral ("Relay"));
    QCOMPARE (adapter.alertCount (), 1);
    QVariantMap alert = adapter.alertEvents ().first ().toMap ();
    QCOMPARE (alert.value ("fromCall").toString (), QStringLiteral ("K1ABC"));
    QCOMPARE (alert.value ("source").toString (), QStringLiteral ("Relay"));
    QCOMPARE (alert.value ("tag").toString (), QStringLiteral ("MAIL"));
    QVERIFY (alert.value ("text").toString ().contains (
        QStringLiteral ("Parked mail ready")));

    QVERIFY (adapter.observeStation (
        QStringLiteral ("K1ABC"),
        QStringLiteral ("FN42"),
        QStringLiteral ("Ann"),
        true,
        true,
        true,
        true,
        true,
        2,
        0,
        3000));
    QCOMPARE (adapter.alertCount (), 1);
    QVERIFY (mailboxSpy.size () >= 2);
    QCOMPARE (alertSpy.size (), 1);

    QVERIFY (adapter.saveLocalStore ());
    FT2LinkQmlAdapter restored;
    restored.setLocalStorePath (storePath);
    QVERIFY (restored.loadLocalStore ());
    QCOMPARE (restored.mailboxCount (), 1);
    QCOMPARE (restored.alertCount (), 1);
    QVariantMap restoredMail = restored.mailbox ().first ().toMap ();
    QCOMPARE (restoredMail.value ("state").toString (),
              QStringLiteral ("Relay ready"));
    QCOMPARE (restoredMail.value ("relayNotifiedAtMs").toULongLong (), 2000ull);
  }

  void mailboxCenterTracksParkingRelayActionsAndPersistence ()
  {
    QTemporaryDir tempDir;
    QVERIFY (tempDir.isValid ());
    QString const storePath = tempDir.filePath (
        QStringLiteral ("ft2link-mailbox-center-state.json"));

    FT2LinkQmlAdapter adapter;
    adapter.setLocalStorePath (storePath);
    adapter.setLocalStation ("IU8LMC", "JN70", "Salvo");

    QVariantMap center = adapter.mailboxCenter (1000);
    QCOMPARE (center.value (QStringLiteral ("total")).toInt (), 0);
    QCOMPARE (center.value (QStringLiteral ("relayQueue")).toInt (), 0);

    QVERIFY (adapter.parkMailboxTyped (
        QStringLiteral ("N0CALL"),
        QStringLiteral ("Center relay"),
        QStringLiteral ("Parked mailbox center body"),
        true,
        false,
        1000));

    center = adapter.mailboxCenter (61000);
    QCOMPARE (center.value (QStringLiteral ("total")).toInt (), 1);
    QCOMPARE (center.value (QStringLiteral ("parked")).toInt (), 1);
    QCOMPARE (center.value (QStringLiteral ("relayReady")).toInt (), 0);
    QCOMPARE (center.value (QStringLiteral ("relayQueue")).toInt (), 1);
    QCOMPARE (center.value (QStringLiteral ("urgent")).toInt (), 1);
    QVariantList rows = center.value (QStringLiteral ("rows")).toList ();
    QCOMPARE (rows.size (), 1);
    QVariantMap row = rows.first ().toMap ();
    QCOMPARE (row.value (QStringLiteral ("role")).toString (),
              QStringLiteral ("PARKED"));
    QCOMPARE (row.value (QStringLiteral ("centerAction")).toString (),
              QStringLiteral ("MARK_READY"));
    QVERIFY (row.value (QStringLiteral ("summaryLine")).toString ().contains (
        QStringLiteral ("Center relay")));
    QCOMPARE (row.value (QStringLiteral ("ageMinutes")).toULongLong (), 1ull);
    quint32 const mailboxId = row.value (QStringLiteral ("id")).toUInt ();
    QVERIFY (mailboxId != 0u);

    QVERIFY (adapter.markMailboxRelayReady (mailboxId, 70000));
    center = adapter.mailboxCenter (70000);
    QCOMPARE (center.value (QStringLiteral ("relayReady")).toInt (), 1);
    row = center.value (QStringLiteral ("rows")).toList ().first ().toMap ();
    QCOMPARE (row.value (QStringLiteral ("state")).toString (),
              QStringLiteral ("Relay ready"));
    QCOMPARE (row.value (QStringLiteral ("centerAction")).toString (),
              QStringLiteral ("CONNECT_RELAY"));

    quint16 const sessionId =
        connectWideSession (adapter, "N0CALL", "EM12", 80000);
    QVERIFY (sessionId != 0u);
    center = adapter.mailboxCenter (81000);
    QCOMPARE (center.value (QStringLiteral ("canRelayNow")).toInt (), 1);
    row = center.value (QStringLiteral ("rows")).toList ().first ().toMap ();
    QVERIFY (row.value (QStringLiteral ("canRelayNow")).toBool ());
    QCOMPARE (row.value (QStringLiteral ("centerAction")).toString (),
              QStringLiteral ("RELAY_NOW"));

    QVERIFY (adapter.markMailboxPendingRelay (
        mailboxId, QStringLiteral ("N0CALL"), 90000));
    center = adapter.mailboxCenter (90000);
    QCOMPARE (center.value (QStringLiteral ("pendingRelay")).toInt (), 1);
    row = center.value (QStringLiteral ("rows")).toList ().first ().toMap ();
    QCOMPARE (row.value (QStringLiteral ("state")).toString (),
              QStringLiteral ("Pending relay"));
    QCOMPARE (row.value (QStringLiteral ("relayViaCall")).toString (),
              QStringLiteral ("N0CALL"));
    QCOMPARE (row.value (QStringLiteral ("centerAction")).toString (),
              QStringLiteral ("WAIT_ACK"));

    QVERIFY (adapter.cancelMailboxRelay (mailboxId, 100000));
    center = adapter.mailboxCenter (100000);
    row = center.value (QStringLiteral ("rows")).toList ().first ().toMap ();
    QCOMPARE (row.value (QStringLiteral ("state")).toString (),
              QStringLiteral ("Parked"));
    QCOMPARE (row.value (QStringLiteral ("relayNotifiedAtMs")).toULongLong (),
              0ull);

    QVERIFY (adapter.saveLocalStore ());
    FT2LinkQmlAdapter restored;
    restored.setLocalStorePath (storePath);
    QVERIFY (restored.loadLocalStore ());
    center = restored.mailboxCenter (101000);
    QCOMPARE (center.value (QStringLiteral ("total")).toInt (), 1);
    row = center.value (QStringLiteral ("rows")).toList ().first ().toMap ();
    QCOMPARE (row.value (QStringLiteral ("state")).toString (),
              QStringLiteral ("Parked"));
    QCOMPARE (row.value (QStringLiteral ("role")).toString (),
              QStringLiteral ("PARKED"));
  }

  void relayMailboxForwardsParkedThirdPartyMail ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter relay;
    relay.setLocalStation ("IU8LMC", "JN70", "Salvo");
    quint16 const sourceSessionId =
        connectWideSession (relay, "K1ABC", "FN42", 1000);
    QVERIFY (sourceSessionId != 0u);

    QString const envelope = QStringLiteral ("FT2M1|N0CALL|K1ABC|%1|%2")
        .arg (hexUtf8 (QStringLiteral ("Relay needed")),
              hexUtf8 (QStringLiteral ("Message for N0CALL")));
    QVERIFY (relay.appendIncomingText (sourceSessionId, envelope, 1500));
    QCOMPARE (relay.mailboxCount (), 1);
    QVariantMap parked = relay.mailbox ().first ().toMap ();
    QCOMPARE (parked.value ("direction").toString (), QStringLiteral ("Relay"));
    QCOMPARE (parked.value ("state").toString (), QStringLiteral ("Parked"));
    QCOMPARE (parked.value ("fromCall").toString (), QStringLiteral ("K1ABC"));
    QCOMPARE (parked.value ("toCall").toString (), QStringLiteral ("N0CALL"));
    QCOMPARE (relay.messages (sourceSessionId).last ().toMap ().value (
                  "text").toString (),
              QStringLiteral ("RELAY MAIL for N0CALL from K1ABC: Relay needed"));

    QVERIFY (relay.observeStation (
        QStringLiteral ("N0CALL"),
        QStringLiteral ("EM12"),
        QStringLiteral ("Lee"),
        true,
        true,
        true,
        true,
        true,
        2,
        0,
        2000));
    QVariantMap ready = relay.mailbox ().first ().toMap ();
    QCOMPARE (ready.value ("state").toString (),
              QStringLiteral ("Relay ready"));
    QCOMPARE (relay.alertCount (), 1);

    quint16 const destinationSessionId =
        connectWideSession (relay, "N0CALL", "EM12", 3000);
    QVERIFY (destinationSessionId != 0u);
    QVariantMap candidate = relay.relayMailboxForSession (
        destinationSessionId);
    QCOMPARE (candidate.value ("id").toUInt (),
              ready.value ("id").toUInt ());

    QSignalSpy radioSpy {&relay, &FT2LinkQmlAdapter::radioTxAudioRequested};
    relay.setRadioTxArmed (true);
    QVERIFY (relay.transmitRelayMailboxRadio (
        destinationSessionId,
        candidate.value ("id").toUInt (),
        4000));
    QCOMPARE (relay.transportState (), QStringLiteral ("MAIL RELAY"));
    QCOMPARE (relay.mailbox ().first ().toMap ().value (
                  "state").toString (),
              QStringLiteral ("Pending relay"));
    QCOMPARE (radioSpy.size (), 1);
    QVariantMap plan = radioSpy.takeFirst ()[2].toMap ();
    QVERIFY (plan.value ("mailbox").toBool ());
    QVERIFY (plan.value ("relay").toBool ());
    QCOMPARE (plan.value ("mailboxTo").toString (),
              QStringLiteral ("N0CALL"));
    QCOMPARE (plan.value ("relayProtocol").toString (),
              QStringLiteral ("FT2RLY1"));
    QCOMPARE (plan.value ("relayViaCall").toString (),
              QStringLiteral ("N0CALL"));
    QCOMPARE (plan.value ("relayHopCount").toInt (), 1);
    QVariantMap pending = relay.mailbox ().first ().toMap ();
    QCOMPARE (pending.value ("relayProtocol").toString (),
              QStringLiteral ("FT2RLY1"));
    QCOMPARE (pending.value ("relayViaCall").toString (),
              QStringLiteral ("N0CALL"));
    QCOMPARE (pending.value ("relayHopCount").toInt (), 1);
    QCOMPARE (relay.relayQueueCount (), 1);

    decodium::ft2link::Frame ack =
        decodium::ft2link::makeAckFrame (
            decodium::ft2link::Profile::Wide2300,
            destinationSessionId,
            0u,
            0x0001u);
    QVERIFY (relay.ingestRadioFrameBytes (
        frameBytes (ack), "N0CALL", 4100, false));
    QCOMPARE (relay.mailbox ().first ().toMap ().value (
                  "state").toString (),
              QStringLiteral ("Delivered"));
    QCOMPARE (relay.relayQueueCount (), 0);
  }

  void structuredRelayEnvelopeIsStoredQueuedAndPersisted ()
  {
    QTemporaryDir tempDir;
    QVERIFY (tempDir.isValid ());
    QString const storePath = tempDir.filePath (
        QStringLiteral ("ft2link-structured-relay-state.json"));

    FT2LinkQmlAdapter relay;
    relay.setLocalStorePath (storePath);
    relay.setLocalStation ("IU8LMC", "JN70", "Salvo");
    quint16 const sessionId =
        connectWideSession (relay, "K1ABC", "FN42", 1000);
    QVERIFY (sessionId != 0u);

    QString const envelope = QStringLiteral ("FT2RLY1|N0CALL|IU8LMC|K1ABC|UE|2|%1|%2")
        .arg (hexUtf8 (QStringLiteral ("Relay needed")),
              hexUtf8 (QStringLiteral ("Structured relay body")));
    QVERIFY (relay.appendIncomingText (sessionId, envelope, 1500));
    QCOMPARE (relay.mailboxCount (), 1);
    QCOMPARE (relay.relayQueueCount (), 1);

    QVariantMap queued = relay.mailbox ().first ().toMap ();
    QCOMPARE (queued.value ("direction").toString (), QStringLiteral ("Relay"));
    QCOMPARE (queued.value ("state").toString (), QStringLiteral ("Parked"));
    QCOMPARE (queued.value ("fromCall").toString (), QStringLiteral ("K1ABC"));
    QCOMPARE (queued.value ("toCall").toString (), QStringLiteral ("N0CALL"));
    QCOMPARE (queued.value ("relayProtocol").toString (),
              QStringLiteral ("FT2RLY1"));
    QCOMPARE (queued.value ("relayViaCall").toString (),
              QStringLiteral ("IU8LMC"));
    QCOMPARE (queued.value ("relayHopCount").toInt (), 2);
    QVERIFY (queued.value ("relayEnvelope").toBool ());
    QVERIFY (queued.value ("urgent").toBool ());
    QVERIFY (queued.value ("emcomm").toBool ());
    QVERIFY (relay.messages (sessionId).last ().toMap ().value (
                 "text").toString ().contains (
                 QStringLiteral ("RELAY MAIL for N0CALL via IU8LMC")));

    QVariantList const queue = relay.relayQueue (2000);
    QCOMPARE (queue.size (), 1);
    QVariantMap const queueItem = queue.first ().toMap ();
    QCOMPARE (queueItem.value ("id").toUInt (),
              queued.value ("id").toUInt ());
    QCOMPARE (queueItem.value ("relayProtocol").toString (),
              QStringLiteral ("FT2RLY1"));
    QVERIFY (relay.relayQueueText (2000).contains (
        QStringLiteral ("FT2RLY1")));

    QVERIFY (relay.saveLocalStore ());
    FT2LinkQmlAdapter restored;
    restored.setLocalStorePath (storePath);
    QVERIFY (restored.loadLocalStore ());
    QCOMPARE (restored.relayQueueCount (), 1);
    QVariantMap restoredMail = restored.mailbox ().first ().toMap ();
    QCOMPARE (restoredMail.value ("relayProtocol").toString (),
              QStringLiteral ("FT2RLY1"));
    QCOMPARE (restoredMail.value ("relayViaCall").toString (),
              QStringLiteral ("IU8LMC"));
    QCOMPARE (restoredMail.value ("relayHopCount").toInt (), 2);
  }

  void structuredRelayHopLimitPreventsFurtherForwarding ()
  {
    FT2LinkQmlAdapter relay;
    relay.setLocalStation ("IU8LMC", "JN70", "Salvo");
    quint16 const relaySessionId =
        connectWideSession (relay, "K1ABC", "FN42", 1000);
    QVERIFY (relaySessionId != 0u);

    QString const maxHopRelayEnvelope =
        QStringLiteral ("FT2RLY1|N0CALL|IU8LMC|K1ABC|U|9|%1|%2")
            .arg (hexUtf8 (QStringLiteral ("Max hop")),
                  hexUtf8 (QStringLiteral ("Do not forward again")));
    QVERIFY (relay.appendIncomingText (relaySessionId,
                                       maxHopRelayEnvelope,
                                       1500));
    QCOMPARE (relay.mailboxCount (), 0);
    QVERIFY (relay.messages (relaySessionId).last ().toMap ().value (
                 "text").toString ().contains (
                 QStringLiteral ("RELAY MAIL hop limit")));

    FT2LinkQmlAdapter final;
    final.setLocalStation ("IU8LMC", "JN70", "Salvo");
    quint16 const finalSessionId =
        connectWideSession (final, "K1ABC", "FN42", 2000);
    QVERIFY (finalSessionId != 0u);
    QString const maxHopFinalEnvelope =
        QStringLiteral ("FT2RLY1|IU8LMC|N0CALL|K1ABC|E|9|%1|%2")
            .arg (hexUtf8 (QStringLiteral ("Final hop")),
                  hexUtf8 (QStringLiteral ("Deliver at destination")));
    QVERIFY (final.appendIncomingText (finalSessionId,
                                       maxHopFinalEnvelope,
                                       2500));
    QCOMPARE (final.mailboxCount (), 1);
    QVariantMap delivered = final.mailbox ().first ().toMap ();
    QCOMPARE (delivered.value ("direction").toString (),
              QStringLiteral ("Incoming"));
    QCOMPARE (delivered.value ("state").toString (),
              QStringLiteral ("Received"));
    QCOMPARE (delivered.value ("relayHopCount").toInt (), 9);
    QVERIFY (delivered.value ("relayEnvelope").toBool ());
    QVERIFY (delivered.value ("emcomm").toBool ());
  }

  void formsAndSmallFilesUseReliableDataSession ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter caller;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    quint16 const sessionId =
        connectWideSession (caller, "K1ABC", "FN42", 1000);
    QVERIFY (sessionId != 0u);

    QSignalSpy radioSpy {&caller, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QSignalSpy formsSpy {&caller, &FT2LinkQmlAdapter::formsChanged};
    QSignalSpy filesSpy {&caller, &FT2LinkQmlAdapter::fileTransfersChanged};

    QVariantList templates = caller.formTemplates ();
    QVERIFY (templates.size () >= 3);
    QCOMPARE (templates.first ().toMap ().value ("id").toString (),
              QStringLiteral ("ICS213"));

    QVariantMap fields;
    fields.insert (QStringLiteral ("to"), QStringLiteral ("NET"));
    fields.insert (QStringLiteral ("message"), QStringLiteral ("Need water"));

    caller.setRadioTxArmed (true);
    QVERIFY (caller.transmitFormRadio (
        sessionId,
        QStringLiteral ("K1ABC"),
        QStringLiteral ("SITREP"),
        fields,
        2000));
    QCOMPARE (radioSpy.size (), 1);
    QCOMPARE (caller.formCount (), 1);
    QVERIFY (formsSpy.size () >= 1);
    QCOMPARE (caller.transportState (), QStringLiteral ("FORM TX"));
    QVariantMap form = caller.forms ().first ().toMap ();
    QCOMPARE (form.value ("direction").toString (), QStringLiteral ("Outgoing"));
    QCOMPARE (form.value ("formType").toString (), QStringLiteral ("SITREP"));
    QCOMPARE (form.value ("state").toString (), QStringLiteral ("Pending"));
    QVariantMap formPlan = radioSpy.takeFirst ()[2].toMap ();
    QVERIFY (formPlan.value ("form").toBool ());
    caller.notifyRadioTxFinished ();

    decodium::ft2link::Frame ack =
        decodium::ft2link::makeAckFrame (
            decodium::ft2link::Profile::Wide2300,
            sessionId,
            0u,
            0x0001u);
    QVERIFY (caller.ingestRadioFrameBytes (
        frameBytes (ack), "K1ABC", 2100, false));
    QCOMPARE (caller.forms ().first ().toMap ().value ("state").toString (),
              QStringLiteral ("Delivered"));

    QJsonObject incomingFormFields;
    incomingFormFields.insert (QStringLiteral ("message"),
                               QStringLiteral ("Shelter open"));
    incomingFormFields.insert (QStringLiteral ("location"),
                               QStringLiteral ("FN42"));
    QString const formEnvelope = QStringLiteral ("FT2FORM1|IU8LMC|K1ABC|CHECKIN|%1")
        .arg (QString::fromLatin1 (
            QJsonDocument (incomingFormFields).toJson (
                QJsonDocument::Compact).toHex ()));

    decodium::ft2link::Frame formData;
    formData.type = decodium::ft2link::FrameType::Data;
    formData.profile = decodium::ft2link::Profile::Wide2300;
    formData.sessionId = sessionId;
    formData.sequence = 0u;
    formData.flags = decodium::ft2link::FlagEndOfMessage;
    QByteArray const formPayload = formEnvelope.toUtf8 ();
    formData.payload.assign (formPayload.begin (), formPayload.end ());
    QVERIFY (caller.ingestRadioFrameBytes (
        frameBytes (formData), "K1ABC", 10000, false));
    QCOMPARE (caller.formCount (), 2);
    QVariantMap incomingForm = caller.forms ().last ().toMap ();
    QCOMPARE (incomingForm.value ("direction").toString (),
              QStringLiteral ("Incoming"));
    QCOMPARE (incomingForm.value ("formType").toString (),
              QStringLiteral ("CHECKIN"));
    QCOMPARE (incomingForm.value ("fields").toMap ().value ("message").toString (),
              QStringLiteral ("Shelter open"));
    QCOMPARE (caller.messages (sessionId).last ().toMap ().value ("text").toString (),
              QStringLiteral ("FORM CHECKIN from K1ABC"));

    caller.setRadioTxArmed (true);
    QVERIFY (caller.transmitFileRadio (
        sessionId,
        QStringLiteral ("K1ABC"),
        QStringLiteral ("status.txt"),
        QStringLiteral ("line one\nline two"),
        12000));
    QCOMPARE (radioSpy.size (), 1);
    QCOMPARE (caller.fileTransferCount (), 1);
    QVERIFY (filesSpy.size () >= 1);
    QVariantMap filePlan = radioSpy.takeFirst ()[2].toMap ();
    QVERIFY (filePlan.value ("file").toBool ());
    caller.notifyRadioTxFinished ();
    QCOMPARE (caller.fileTransfers ().first ().toMap ().value ("state").toString (),
              QStringLiteral ("Pending"));
    QVERIFY (caller.ingestRadioFrameBytes (
        frameBytes (ack), "K1ABC", 12100, false));
    QCOMPARE (caller.fileTransfers ().first ().toMap ().value ("state").toString (),
              QStringLiteral ("Delivered"));

    QByteArray const fileBytes = QByteArrayLiteral ("remote payload");
    QString const fileEnvelope = QStringLiteral ("FT2FILE1|IU8LMC|K1ABC|%1|%2|%3|%4")
        .arg (hexUtf8 (QStringLiteral ("remote.txt")),
              QString::number (fileBytes.size ()),
              sha256Hex (fileBytes),
              QString::fromLatin1 (fileBytes.toBase64 ()));
    decodium::ft2link::Frame fileData = formData;
    fileData.payload.clear ();
    QByteArray const filePayload = fileEnvelope.toUtf8 ();
    fileData.payload.assign (filePayload.begin (), filePayload.end ());
    QVERIFY (caller.ingestRadioFrameBytes (
        frameBytes (fileData), "K1ABC", 15050, false));
    QCOMPARE (caller.fileTransferCount (), 2);
    QVariantMap incomingFile = caller.fileTransfers ().last ().toMap ();
    QCOMPARE (incomingFile.value ("direction").toString (),
              QStringLiteral ("Incoming"));
    QCOMPARE (incomingFile.value ("fileName").toString (),
              QStringLiteral ("remote.txt"));
    QCOMPARE (incomingFile.value ("content").toString (),
              QStringLiteral ("remote payload"));
    QVariantList const receivedFiles = caller.receivedFiles ();
    QVERIFY (!receivedFiles.isEmpty ());
    QVariantMap const receivedFile = receivedFiles.first ().toMap ();
    QCOMPARE (receivedFile.value ("fileName").toString (),
              QStringLiteral ("remote.txt"));
    QCOMPARE (receivedFile.value ("senderCall").toString (),
              QStringLiteral ("K1ABC"));
    QVERIFY (receivedFile.value ("unread").toBool ());
    QVERIFY (receivedFile.value ("receivedAtMs").toULongLong () >= 15050ull);
    QCOMPARE (receivedFile.value ("preview").toString (),
              QStringLiteral ("remote payload"));
    QVERIFY (caller.markReceivedFileRead (
        receivedFile.value ("id").toUInt (), true, 15120));
    QVariantMap const readFile = caller.receivedFiles ().first ().toMap ();
    QVERIFY (!readFile.value ("unread").toBool ());
    QVERIFY (readFile.value ("read").toBool ());
    QCOMPARE (readFile.value ("state").toString (), QStringLiteral ("Read"));
    QCOMPARE (readFile.value ("receivedAtMs").toULongLong (),
              receivedFile.value ("receivedAtMs").toULongLong ());
    QVERIFY (caller.markReceivedFileRead (
        readFile.value ("id").toUInt (), false, 15130));
    QVariantMap const unreadFile = caller.receivedFiles ().first ().toMap ();
    QVERIFY (unreadFile.value ("unread").toBool ());
    QVERIFY (!unreadFile.value ("read").toBool ());
    QCOMPARE (unreadFile.value ("state").toString (),
              QStringLiteral ("Received"));
    QVariantMap const fileStats = caller.statistics ();
    QCOMPARE (fileStats.value ("filesReceived").toULongLong (), 1ull);
    QCOMPARE (fileStats.value ("filesSent").toULongLong (), 1ull);
    QCOMPARE (fileStats.value ("receivedFileBytes").toULongLong (),
              static_cast<qulonglong> (fileBytes.size ()));
    QVERIFY (caller.statisticsText ().contains (
        QStringLiteral ("Received files: 1")));
    QCOMPARE (caller.messages (sessionId).last ().toMap ().value ("text").toString (),
              QStringLiteral ("FILE from K1ABC: remote.txt"));

    QVERIFY (caller.appendIncomingText (
        sessionId, QStringLiteral ("<BLR>"), 15100));
    bool sawBbsListReply = false;
    for (QVariant const& value : caller.messages (sessionId))
      {
        QString const text = value.toMap ().value ("text").toString ();
        sawBbsListReply = sawBbsListReply
            || (text.contains (QStringLiteral ("requested BBS file list"))
                && text.contains (QStringLiteral ("<BL:"))
                && text.contains (QStringLiteral ("remote.txt")));
      }
    QVERIFY (sawBbsListReply);

    QVERIFY (caller.appendIncomingText (
        sessionId,
        QStringLiteral (
            "<BL:hello.txt|2025-01-01|5> <BG:status.txt> <BG:missing.txt> <BLJ> <BGJ>"),
        15200));
    bool sawRemoteListing = false;
    bool sawAvailableRequest = false;
    bool sawMissingRequest = false;
    bool sawListReject = false;
    bool sawDownloadReject = false;
    for (QVariant const& value : caller.messages (sessionId))
      {
        QString const text = value.toMap ().value ("text").toString ();
        sawRemoteListing = sawRemoteListing
            || text.contains (QStringLiteral ("BBS file hello.txt"));
        sawAvailableRequest = sawAvailableRequest
            || text.contains (QStringLiteral ("requested BBS file status.txt; available"));
        sawMissingRequest = sawMissingRequest
            || text.contains (QStringLiteral ("requested BBS file missing.txt; not found"));
        sawListReject = sawListReject
            || text.contains (QStringLiteral ("rejected BBS file list request"));
        sawDownloadReject = sawDownloadReject
            || text.contains (QStringLiteral ("rejected BBS file download request"));
      }
    QVERIFY (sawRemoteListing);
    QVERIFY (sawAvailableRequest);
    QVERIFY (sawMissingRequest);
    QVERIFY (sawListReject);
    QVERIFY (sawDownloadReject);

    QSignalSpy bulletinSpy {&caller, &FT2LinkQmlAdapter::bulletinsChanged};
    caller.setRadioTxArmed (true);
    QVERIFY (caller.transmitBulletinRadio (
        sessionId,
        QStringLiteral ("NET"),
        QStringLiteral ("Water"),
        QStringLiteral ("Water point open at 1400Z"),
        17000));
    QCOMPARE (radioSpy.size (), 1);
    QCOMPARE (caller.bulletinCount (), 1);
    QVERIFY (bulletinSpy.size () >= 1);
    QVariantMap bulletinPlan = radioSpy.takeFirst ()[2].toMap ();
    QVERIFY (bulletinPlan.value ("bulletin").toBool ());
    QCOMPARE (caller.bulletins ().first ().toMap ().value ("state").toString (),
              QStringLiteral ("Pending"));
    QVERIFY (caller.ingestRadioFrameBytes (
        frameBytes (ack), "K1ABC", 17100, false));
    QCOMPARE (caller.bulletins ().first ().toMap ().value ("state").toString (),
              QStringLiteral ("Delivered"));

    QString const bulletinEnvelope = QStringLiteral ("FT2BBS1|K1ABC|NET|%1|%2")
        .arg (hexUtf8 (QStringLiteral ("Shelter")),
              hexUtf8 (QStringLiteral ("Shelter opens now")));
    decodium::ft2link::Frame bulletinData = formData;
    bulletinData.payload.clear ();
    QByteArray const bulletinPayload = bulletinEnvelope.toUtf8 ();
    bulletinData.payload.assign (bulletinPayload.begin (), bulletinPayload.end ());
    QVERIFY (caller.ingestRadioFrameBytes (
        frameBytes (bulletinData), "K1ABC", 21050, false));
    QCOMPARE (caller.bulletinCount (), 2);
    QVariantMap incomingBulletin = caller.bulletins ().last ().toMap ();
    QCOMPARE (incomingBulletin.value ("direction").toString (),
              QStringLiteral ("Incoming"));
    QCOMPARE (incomingBulletin.value ("group").toString (),
              QStringLiteral ("NET"));
    QCOMPARE (incomingBulletin.value ("title").toString (),
              QStringLiteral ("Shelter"));
    QCOMPARE (caller.messages (sessionId).last ().toMap ().value ("text").toString (),
              QStringLiteral ("BBS NET from K1ABC: Shelter"));
  }

  void bbsFileServerServesSharedFilesAndManagesReceivedFiles ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter server;
    server.setLocalStation ("IU8LMC", "JN70", "Salvo");
    quint16 const sessionId =
        connectWideSession (server, "K1ABC", "FN42", 1000);
    QVERIFY (sessionId != 0u);

    QSignalSpy radioSpy {&server, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QSignalSpy fileSpy {&server, &FT2LinkQmlAdapter::fileTransfersChanged};
    QSignalSpy bbsSpy {&server, &FT2LinkQmlAdapter::bbsFileServerChanged};

    QVariantMap state = server.configureBbsFileServer (true);
    QVERIFY (state.value (QStringLiteral ("enabled")).toBool ());
    QVERIFY (bbsSpy.size () >= 1);

    QVariantMap published = server.publishBbsSharedFileText (
        QStringLiteral ("server.txt"),
        QStringLiteral ("BBS server payload"),
        2000);
    QVERIFY2 (published.value (QStringLiteral ("ok")).toBool (),
              qPrintable (server.lastError ()));
    QCOMPARE (server.bbsSharedFileCount (), 1);
    QVariantList shared = server.bbsSharedFiles ();
    QCOMPARE (shared.size (), 1);
    QCOMPARE (shared.first ().toMap ().value ("fileName").toString (),
              QStringLiteral ("server.txt"));
    QCOMPARE (shared.first ().toMap ().value ("requestCount").toInt (), 0);

    auto acknowledgeSingleFrameTransfer = [&server, sessionId] (
        quint64 nowMs) {
      decodium::ft2link::Frame const ack =
          decodium::ft2link::makeAckFrame (
              decodium::ft2link::Profile::Wide2300,
              sessionId,
              0u,
              0x0001u);
      return server.ingestRadioFrameBytes (
          frameBytes (ack), QStringLiteral ("K1ABC"), nowMs, false);
    };

    QVERIFY (server.transmitBbsSharedFileListRadio (sessionId, 3000));
    QCOMPARE (radioSpy.size (), 1);
    QVariantMap listPlan = radioSpy.takeFirst ()[2].toMap ();
    QVERIFY (listPlan.value (QStringLiteral ("bbsFileList")).toBool ());
    QVERIFY (listPlan.value (QStringLiteral ("bbsFileServer")).toBool ());
    QCOMPARE (server.transportState (), QStringLiteral ("BBS LIST TX"));
    server.notifyRadioTxFinished ();
    QVERIFY (acknowledgeSingleFrameTransfer (3100));

    QVERIFY (server.transmitBbsSharedFileRadio (
        sessionId, QStringLiteral ("server.txt"), 4000));
    QCOMPARE (radioSpy.size (), 1);
    QVariantMap filePlan = radioSpy.takeFirst ()[2].toMap ();
    QVERIFY (filePlan.value (QStringLiteral ("file")).toBool ());
    QCOMPARE (filePlan.value (QStringLiteral ("fileName")).toString (),
              QStringLiteral ("server.txt"));
    server.notifyRadioTxFinished ();
    QVERIFY (acknowledgeSingleFrameTransfer (4100));
    QCOMPARE (server.fileTransferCount (), 1);
    QVERIFY (fileSpy.size () >= 1);
    QVariantMap outgoing = server.fileTransfers ().first ().toMap ();
    QCOMPARE (outgoing.value (QStringLiteral ("direction")).toString (),
              QStringLiteral ("Outgoing"));
    QCOMPARE (outgoing.value (QStringLiteral ("fileName")).toString (),
              QStringLiteral ("server.txt"));
    shared = server.bbsSharedFiles ();
    QCOMPARE (shared.first ().toMap ().value ("requestCount").toInt (), 1);

    radioSpy.clear ();
    QVERIFY (server.appendIncomingText (
        sessionId, QStringLiteral ("<BLR>"), 5000));
    QCOMPARE (radioSpy.size (), 1);
    listPlan = radioSpy.takeFirst ()[2].toMap ();
    QVERIFY (listPlan.value (QStringLiteral ("bbsFileList")).toBool ());
    server.notifyRadioTxFinished ();
    QVERIFY (acknowledgeSingleFrameTransfer (5100));

    radioSpy.clear ();
    QVERIFY (server.appendIncomingText (
        sessionId, QStringLiteral ("<BG:server.txt>"), 6000));
    QCOMPARE (radioSpy.size (), 1);
    filePlan = radioSpy.takeFirst ()[2].toMap ();
    QVERIFY (filePlan.value (QStringLiteral ("file")).toBool ());
    server.notifyRadioTxFinished ();
    QVERIFY (acknowledgeSingleFrameTransfer (6100));
    shared = server.bbsSharedFiles ();
    QCOMPARE (shared.first ().toMap ().value ("requestCount").toInt (), 2);

    QByteArray const firstBytes = QByteArrayLiteral ("first received body");
    QString const firstEnvelope =
        QStringLiteral ("FT2FILE1|IU8LMC|K1ABC|%1|%2|%3|%4")
            .arg (hexUtf8 (QStringLiteral ("first.txt")),
                  QString::number (firstBytes.size ()),
                  sha256Hex (firstBytes),
                  QString::fromLatin1 (firstBytes.toBase64 ()));
    QVERIFY (server.appendIncomingText (sessionId, firstEnvelope, 7000));
    QVariantList received = server.receivedFiles ();
    QCOMPARE (received.size (), 1);
    quint32 const firstId =
        received.first ().toMap ().value (QStringLiteral ("id")).toUInt ();
    QVERIFY (server.markReceivedFileRead (firstId, true, 7100));
    QCOMPARE (server.clearReceivedFiles (true), 1);
    QVERIFY (server.receivedFiles ().isEmpty ());

    QByteArray const secondBytes = QByteArrayLiteral ("second body");
    QString const secondEnvelope =
        QStringLiteral ("FT2FILE1|IU8LMC|K1ABC|%1|%2|%3|%4")
            .arg (hexUtf8 (QStringLiteral ("second.txt")),
                  QString::number (secondBytes.size ()),
                  sha256Hex (secondBytes),
                  QString::fromLatin1 (secondBytes.toBase64 ()));
    QByteArray const thirdBytes = QByteArrayLiteral ("third body");
    QString const thirdEnvelope =
        QStringLiteral ("FT2FILE1|IU8LMC|K1ABC|%1|%2|%3|%4")
            .arg (hexUtf8 (QStringLiteral ("third.txt")),
                  QString::number (thirdBytes.size ()),
                  sha256Hex (thirdBytes),
                  QString::fromLatin1 (thirdBytes.toBase64 ()));
    QVERIFY (server.appendIncomingText (sessionId, secondEnvelope, 8000));
    QVERIFY (server.appendIncomingText (sessionId, thirdEnvelope, 8100));
    received = server.receivedFiles ();
    QCOMPARE (received.size (), 2);
    quint32 const newestId =
        received.first ().toMap ().value (QStringLiteral ("id")).toUInt ();
    quint32 const olderId =
        received.last ().toMap ().value (QStringLiteral ("id")).toUInt ();
    QVERIFY (server.markReceivedFileRead (newestId, true, 8200));
    QCOMPARE (server.clearReceivedFiles (true), 1);
    received = server.receivedFiles ();
    QCOMPARE (received.size (), 1);
    QCOMPARE (received.first ().toMap ().value (QStringLiteral ("id")).toUInt (),
              olderId);
    QVERIFY (server.deleteReceivedFile (olderId));
    QVERIFY (server.receivedFiles ().isEmpty ());

    QVERIFY (server.removeBbsSharedFile (
        shared.first ().toMap ().value (QStringLiteral ("id")).toUInt ()));
    QCOMPARE (server.bbsSharedFileCount (), 0);

    QByteArray binaryBytes;
    binaryBytes.append ('\0');
    binaryBytes.append ("BBSBIN", 6);
    binaryBytes.append (char (0x7f));
    QVariantMap binaryPublished = server.publishBbsSharedFileBytes (
        QStringLiteral ("image.bin"),
        QString::fromLatin1 (binaryBytes.toBase64 ()),
        9000);
    QVERIFY2 (binaryPublished.value (QStringLiteral ("ok")).toBool (),
              qPrintable (server.lastError ()));
    QVERIFY (binaryPublished.value (QStringLiteral ("binary")).toBool ());
    QCOMPARE (binaryPublished.value (QStringLiteral ("sizeBytes")).toInt (),
              binaryBytes.size ());
    QCOMPARE (server.bbsSharedFileCount (), 1);
    radioSpy.clear ();
    QVERIFY (server.transmitBbsSharedFileRadio (
        sessionId, QStringLiteral ("image.bin"), 9100));
    QCOMPARE (radioSpy.size (), 1);
    filePlan = radioSpy.takeFirst ()[2].toMap ();
    QVERIFY (filePlan.value (QStringLiteral ("file")).toBool ());
    QCOMPARE (filePlan.value (QStringLiteral ("fileName")).toString (),
              QStringLiteral ("image.bin"));
    server.notifyRadioTxFinished ();
    QVERIFY (server.removeBbsSharedFile (
        binaryPublished.value (QStringLiteral ("id")).toUInt ()));
    QCOMPARE (server.bbsSharedFileCount (), 0);
  }

  void localStorePersistsOperationalLogs ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    QTemporaryDir tempDir;
    QVERIFY (tempDir.isValid ());
    QString const storePath = tempDir.filePath (
        QStringLiteral ("ft2link-state.json"));

    FT2LinkQmlAdapter source;
    source.setLocalStorePath (storePath);
    QCOMPARE (source.localStorePath (), storePath);
    source.setLocalStation ("IU8LMC", "JN70", "Salvo");
    quint16 const sessionId =
        connectWideSession (source, "K1ABC", "FN42", 1000);
    QVERIFY (sessionId != 0u);
    source.setRadioTxArmed (true);
    QVERIFY (source.transmitBeaconRadio (true, 1020));
    source.setRadioTxArmed (true);
    QVERIFY (source.transmitBeaconRadio (false, 1030));
    QVERIFY (source.observeStation (
        QStringLiteral ("N0XYZ"),
        QStringLiteral ("EM12"),
        QStringLiteral (""),
        false,
        true,
        true,
        true,
        true,
        2,
        0,
        1040));
    QVERIFY (source.observeStation (
        QStringLiteral ("W1AW"),
        QStringLiteral ("FN31"),
        QStringLiteral (""),
        true,
        true,
        true,
        true,
        true,
        2,
        0,
        1045));
    QVERIFY (source.setContactTag (QStringLiteral ("K1ABC"),
                                   QStringLiteral ("HQ"),
                                   1050));
    QVERIFY (source.setContactDetails (QStringLiteral ("K1ABC"),
                                       QStringLiteral ("fn42"),
                                       QStringLiteral ("Ann"),
                                       QStringLiteral ("HQ"),
                                       QStringLiteral ("Net control"),
                                       1060));
    QVERIFY (source.queueOutgoingText (
        sessionId, QStringLiteral ("stored qso line"), 1800));
    QVERIFY (source.queueOutgoingText (
        sessionId, QStringLiteral ("<R-03>"), 1805));

    source.setRadioTxArmed (true);
    QVERIFY (source.transmitBroadcastRadio (
        QStringLiteral ("SOS CHECK NET"), 1900));

    decodium::ft2link::Frame ack =
        decodium::ft2link::makeAckFrame (
            decodium::ft2link::Profile::Wide2300,
            sessionId,
            0u,
            0x0001u);

    source.setRadioTxArmed (true);
    QVERIFY (source.transmitMailboxRadio (
        sessionId,
        QStringLiteral ("K1ABC"),
        QStringLiteral ("Persist"),
        QStringLiteral ("Mailbox body"),
        2000));
    QVERIFY (source.ingestRadioFrameBytes (
        frameBytes (ack), "K1ABC", 2100, false));

    QVariantMap fields;
    fields.insert (QStringLiteral ("message"),
                   QStringLiteral ("Persisted form"));
    source.setRadioTxArmed (true);
    QVERIFY (source.transmitFormRadio (
        sessionId,
        QStringLiteral ("K1ABC"),
        QStringLiteral ("SITREP"),
        fields,
        2200));
    QVERIFY (source.ingestRadioFrameBytes (
        frameBytes (ack), "K1ABC", 2300, false));

    source.setRadioTxArmed (true);
    QVERIFY (source.transmitFileRadio (
        sessionId,
        QStringLiteral ("K1ABC"),
        QStringLiteral ("persist.txt"),
        QStringLiteral ("persistent content"),
        2400));
    QVERIFY (source.ingestRadioFrameBytes (
        frameBytes (ack), "K1ABC", 2500, false));

    source.setRadioTxArmed (true);
    QVERIFY (source.transmitBulletinRadio (
        sessionId,
        QStringLiteral ("NET"),
        QStringLiteral ("Persist BBS"),
        QStringLiteral ("Bulletin body"),
        2600));
    QVERIFY (source.ingestRadioFrameBytes (
        frameBytes (ack), "K1ABC", 2700, false));

    source.setRadioTxArmed (true);
    QVERIFY (source.transmitPingRadio (QStringLiteral ("K1ABC"), 2800));
    QVariantMap const pendingPing = source.pingLog ().first ().toMap ();
    quint16 const pingToken = static_cast<quint16> (
        pendingPing.value (QStringLiteral ("token")).toUInt ());
    decodium::ft2link::Frame pingAck;
    pingAck.type = decodium::ft2link::FrameType::PingAck;
    pingAck.profile = decodium::ft2link::Profile::Narrow;
    pingAck.flags = decodium::ft2link::FlagEndOfMessage;
    pingAck.sequence = pingToken;
    QByteArray const responder = QByteArrayLiteral ("K1ABC");
    pingAck.payload.assign (
        reinterpret_cast<std::uint8_t const*> (responder.constData ()),
        reinterpret_cast<std::uint8_t const*> (responder.constData ())
            + responder.size ());
    QVERIFY (source.ingestRadioFrameBytes (
        frameBytes (pingAck), "K1ABC", 2875, false));

    QVERIFY (source.saveLocalStore ());
    QVERIFY (QFile::exists (storePath));
    QVERIFY (source.lastLocalStoreError ().isEmpty ());

    FT2LinkQmlAdapter restored;
    restored.setLocalStorePath (storePath);
    QVERIFY (restored.loadLocalStore ());
    QVERIFY (restored.localStoreLoaded ());
    QVERIFY (restored.lastLocalStoreError ().isEmpty ());
    QVERIFY (restored.beaconHistoryCount () >= 4);
    QVERIFY (restored.beaconHistoryText ().contains (
        QStringLiteral ("CQ | IU8LMC")));
    QVERIFY (restored.beaconHistoryText ().contains (
        QStringLiteral ("BEACON | N0XYZ")));
    QCOMPARE (restored.broadcastCount (), 1);
    QVERIFY (restored.alertCount () >= 1);
    QCOMPARE (restored.mailboxCount (), 1);
    QCOMPARE (restored.formCount (), 1);
    QCOMPARE (restored.fileTransferCount (), 1);
    QCOMPARE (restored.bulletinCount (), 1);
    QCOMPARE (restored.pingCount (), 2);
    QCOMPARE (restored.qsoLogCount (), 1);

    QCOMPARE (restored.mailbox ().first ().toMap ().value (
                  QStringLiteral ("state")).toString (),
              QStringLiteral ("Delivered"));
    QCOMPARE (restored.forms ().first ().toMap ().value (
                  QStringLiteral ("state")).toString (),
              QStringLiteral ("Delivered"));
    QCOMPARE (restored.fileTransfers ().first ().toMap ().value (
                  QStringLiteral ("fileName")).toString (),
              QStringLiteral ("persist.txt"));
    QCOMPARE (restored.bulletins ().first ().toMap ().value (
                  QStringLiteral ("title")).toString (),
              QStringLiteral ("Persist BBS"));
    QCOMPARE (restored.pingLog ().first ().toMap ().value (
                  QStringLiteral ("state")).toString (),
              QStringLiteral ("Reply"));
    QCOMPARE (restored.pingLog ().first ().toMap ().value (
                  QStringLiteral ("rttMs")).toULongLong (),
              75ull);
    QCOMPARE (restored.qsoLog ().first ().toMap ().value (
                  QStringLiteral ("remoteCall")).toString (),
              QStringLiteral ("K1ABC"));

    QVariantMap contact;
    for (QVariant const& value : restored.contactHistory ())
      {
        QVariantMap const candidate = value.toMap ();
        if (candidate.value (QStringLiteral ("call")).toString ()
            == QStringLiteral ("K1ABC"))
          {
            contact = candidate;
            break;
          }
      }
    QVERIFY (!contact.isEmpty ());
    QCOMPARE (contact.value (QStringLiteral ("tag")).toString (),
              QStringLiteral ("HQ"));
    QCOMPARE (contact.value (QStringLiteral ("comment")).toString (),
              QStringLiteral ("Net control"));
	    QVERIFY (contact.value (QStringLiteral ("mailCount")).toInt () >= 1);
	    QVERIFY (contact.value (QStringLiteral ("formCount")).toInt () >= 1);
	    QVERIFY (contact.value (QStringLiteral ("fileCount")).toInt () >= 1);

	    QVariantList const timeline =
	        restored.contactTimeline (QStringLiteral ("k1abc"));
	    QVERIFY (timeline.size () >= 5);
	    QStringList timelineTypes;
	    quint64 previousAt = std::numeric_limits<quint64>::max ();
	    for (QVariant const& value : timeline)
	      {
	        QVariantMap const entry = value.toMap ();
	        quint64 const atMs = entry.value (
	            QStringLiteral ("atMs")).toULongLong ();
	        QVERIFY (atMs <= previousAt);
	        previousAt = atMs;
	        QString const type = entry.value (
	            QStringLiteral ("type")).toString ();
	        if (!timelineTypes.contains (type))
	          {
	            timelineTypes.push_back (type);
	          }
	      }
	    QVERIFY (timelineTypes.contains (QStringLiteral ("QSO")));
	    QVERIFY (timelineTypes.contains (QStringLiteral ("MAIL")));
	    QVERIFY (timelineTypes.contains (QStringLiteral ("FORM")));
	    QVERIFY (timelineTypes.contains (QStringLiteral ("FILE")));
	    QVERIFY (timelineTypes.contains (QStringLiteral ("PING")));
	    QVERIFY (timelineTypes.contains (QStringLiteral ("PATH")));
	    QVERIFY (restored.contactTimeline (QStringLiteral ("ZZ0ZZZ")).isEmpty ());

	    QVariantMap const stats = restored.statistics ();
	    QCOMPARE (stats.value (QStringLiteral ("qsoTotal")).toULongLong (),
	              1ull);
	    QCOMPARE (stats.value (QStringLiteral ("beaconsSent")).toULongLong (),
	              1ull);
	    QCOMPARE (stats.value (QStringLiteral ("cqsSent")).toULongLong (),
	              1ull);
	    QVERIFY (stats.value (QStringLiteral ("beaconsReceived")).toULongLong ()
	             >= 1ull);
	    QVERIFY (stats.value (QStringLiteral ("cqsReceived")).toULongLong ()
	             >= 2ull);
	    QCOMPARE (stats.value (QStringLiteral ("fileTransfersTotal")).toULongLong (),
	              1ull);
	    QVERIFY (stats.value (QStringLiteral ("broadcastsSent")).toULongLong ()
	             >= 1ull);
	    QCOMPARE (stats.value (QStringLiteral ("pathReportsTotal")).toULongLong (),
	              1ull);
	    QCOMPARE (stats.value (QStringLiteral ("snrsSent")).toULongLong (),
	              1ull);
	    QCOMPARE (stats.value (QStringLiteral ("snrSentMin")).toInt (), -3);
	    QVariantMap const path = restored.pathAnalysis (
	        QStringLiteral ("K1ABC"),
	        QStringLiteral ("FN"));
	    QCOMPARE (path.value (QStringLiteral ("snrCount")).toInt (), 1);
	    QCOMPARE (path.value (QStringLiteral ("avgSnr")).toDouble (), -3.0);
	    QVERIFY (restored.statisticsText ().contains (
	        QStringLiteral ("FT2-Link statistics")));

	    QVariantMap const audit = restored.localStoreAudit ();
	    QVERIFY (audit.value (QStringLiteral ("ok")).toBool ());
	    QVERIFY (audit.value (QStringLiteral ("recordCount")).toULongLong ()
	             >= 1ull);
	    QVERIFY (audit.value (QStringLiteral ("serializedBytes")).toULongLong ()
	             > 0ull);
	    QVERIFY (audit.value (QStringLiteral ("serializedSha256")).toString ()
	             .size () == 64);
	    QVERIFY (restored.chatHistoryLog ().contains (
	        QStringLiteral ("K1ABC")));
	    QVERIFY (restored.operationalLog ().contains (
	        QStringLiteral ("[QSO]")));
	    QVERIFY (restored.localStoreJson ().contains (
	        QStringLiteral ("pathReports")));
	    QVERIFY (restored.logsBundleText ().contains (
	        QStringLiteral ("--- ADIF ---")));

	    QVariantMap const backup = restored.backupLocalStore (tempDir.path ());
	    QVERIFY (backup.value (QStringLiteral ("ok")).toBool ());
	    QVERIFY (QFile::exists (backup.value (
	        QStringLiteral ("path")).toString ()));
	    QVariantMap const fixed = restored.fixLocalStore (true);
	    QVERIFY (fixed.value (QStringLiteral ("ok")).toBool ());
	    QVERIFY (fixed.value (QStringLiteral ("audit")).toMap ().value (
	        QStringLiteral ("ok")).toBool ());

	    QVariantMap localContact;
    for (QVariant const& value : restored.contactHistory ())
      {
        QVariantMap const candidate = value.toMap ();
        if (candidate.value (QStringLiteral ("call")).toString ()
            == QStringLiteral ("IU8LMC"))
          {
            localContact = candidate;
            break;
          }
      }
    QVERIFY (!localContact.isEmpty ());
    QVERIFY (localContact.value (
                 QStringLiteral ("bulletinCount")).toInt () >= 1);

    restored.clearMailbox ();
    FT2LinkQmlAdapter cleared;
    cleared.setLocalStorePath (storePath);
    QVERIFY (cleared.loadLocalStore ());
    QCOMPARE (cleared.mailboxCount (), 0);
    QCOMPARE (cleared.formCount (), 1);
  }

  void radioTxQueueInterleavesNormalTrafficAcrossSessions ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter caller;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    quint16 const firstSession =
        connectWideSession (caller, "K1ABC", "FN42", 1000);
    quint16 const secondSession =
        connectWideSession (caller, "N0XYZ", "EM12", 1100);
    QVERIFY (firstSession != 0u);
    QVERIFY (secondSession != 0u);
    QVERIFY (firstSession != secondSession);

    QSignalSpy radioSpy {&caller, &FT2LinkQmlAdapter::radioTxAudioRequested};

    auto transmit = [&caller] (quint16 sessionId,
                               QString const& text,
                               quint64 nowMs) {
      QVERIFY (caller.prepareRadioTxAudio (sessionId, text, nowMs));
      caller.setRadioTxArmed (true);
      QVERIFY (caller.transmitPreparedRadioTxAudio (sessionId, text, nowMs));
    };

    transmit (firstSession, QStringLiteral ("A1"), 2000);
    QCOMPARE (radioSpy.size (), 1);
    QList<QVariant> const firstRequest = radioSpy.takeFirst ();
    QVariantMap firstPlan = firstRequest[2].toMap ();
    QCOMPARE (firstPlan.value ("sessionId").toUInt (),
              static_cast<uint> (firstSession));
    QVERIFY (!firstPlan.value ("queued").toBool ());

    transmit (firstSession, QStringLiteral ("A2"), 2001);
    transmit (secondSession, QStringLiteral ("B1"), 2002);
    QCOMPARE (radioSpy.size (), 0);

    QTRY_VERIFY_WITH_TIMEOUT (radioSpy.size () >= 1, 25000);
    QList<QVariant> const queuedRequest = radioSpy.takeFirst ();
    QVariantMap queuedPlan = queuedRequest[2].toMap ();
    QCOMPARE (queuedPlan.value ("sessionId").toUInt (),
              static_cast<uint> (secondSession));
    QVERIFY (queuedPlan.value ("queued").toBool ());
  }

  void w2300LiveRetryUsesRobustRate ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter caller;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    quint16 const sessionId =
        connectWideSession (caller, "K1ABC", "FN42", 1000);
    QVERIFY (sessionId != 0u);

    QSignalSpy radioSpy {&caller, &FT2LinkQmlAdapter::radioTxAudioRequested};

    caller.setRadioTxArmed (true);
    QVERIFY (caller.transmitPreparedRadioTxAudio (
        sessionId, QStringLiteral ("needs retry"), 2000));
    QCOMPARE (radioSpy.size (), 1);
    QList<QVariant> const firstRequest = radioSpy.takeFirst ();
    QVariantMap firstPlan = firstRequest[2].toMap ();
    QCOMPARE (firstPlan.value ("w2300RateModeName").toString (),
              QStringLiteral ("FAST"));

    QTRY_VERIFY_WITH_TIMEOUT (radioSpy.size () >= 1, 25000);
    QList<QVariant> const retryRequest = radioSpy.takeFirst ();
    QVariantMap retryPlan = retryRequest[2].toMap ();
    QCOMPARE (retryPlan.value ("retryAttempt").toInt (), 2);
    QVERIFY (retryPlan.value ("retryRateAdapted").toBool ());
    QCOMPARE (retryPlan.value ("w2300RateModeName").toString (),
              QStringLiteral ("ROBUST"));
  }

  void w2300AckFollowsDataProtection_data ()
  {
    QTest::addColumn<int> ("mode");
    QTest::addColumn<bool> ("deep");
    QTest::addColumn<int> ("expected");
    QTest::newRow ("FAST") << 0 << true << 1;
    QTest::newRow ("ROBUST") << 1 << true << 1;
    QTest::newRow ("WEAK") << 2 << false << 2;
    QTest::newRow ("DEEP") << 3 << true << 3;
    QTest::newRow ("ULTRA") << 4 << true << 4;
    QTest::newRow ("limited") << 4 << false << 2;
  }

  void w2300AckFollowsDataProtection ()
  {
    using namespace decodium::ft2link;
    QFETCH (int, mode);
    QFETCH (bool, deep);
    QFETCH (int, expected);
    FT2LinkQmlAdapter caller;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    auto const id = connectWideSession (caller, "K1ABC", "FN42", 1000);
    QVERIFY (id != 0u);
    caller.setDeepRateEnabled (deep);
    caller.setRadioTxArmed (true);
    QSignalSpy spy {&caller, &FT2LinkQmlAdapter::radioTxAudioRequested};
    Frame data;
    data.type = FrameType::Data;
    data.profile = Profile::Wide2300;
    data.sessionId = id;
    data.flags = FlagEndOfMessage;
    data.payload.assign (24u, 'A');
    W2300WaveformConfig config;
    config.sampleRate = 48000;
    config.rateMode = static_cast<W2300RateMode> (mode);
    std::string err;
    auto const wave = generateW2300FrameWaveform (data, config, &err);
    QVERIFY2 (!wave.empty (), err.c_str ());
    QVERIFY (ingestWideWave (caller, wave, "K1ABC", 2500));
    QVector<float> samples;
    QVariantMap plan;
    QVERIFY (takeRadioRequest (spy, &samples, &plan));
    QCOMPARE (plan.value ("w2300RateMode").toInt (), expected);
    QCOMPARE (plan.value ("ackRepeatCount").toInt (), 3);
    Frame ack;
    W2300DecodeMetrics metrics;
    auto const pcm = pcmFromSamples (samples, 4);
    std::vector<float> audio (pcm.begin (), pcm.end ());
    QVERIFY2 (decodeW2300FrameWaveformWithMetrics (audio, &ack, &metrics, {}, &err), err.c_str ());
    QVERIFY (ack.type == FrameType::Ack);
    QCOMPARE (ack.sessionId, id);
    QCOMPARE (ack.ackBase, std::uint16_t (1u));
    QCOMPARE (static_cast<int> (metrics.rateMode), expected);
  }

  void liveW2300DeepSearchOnContinuousAudio ()
  {
    using namespace decodium::ft2link;
    for (bool const deep : {false, true})
      {
        FT2LinkQmlAdapter caller;
        caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
        auto const start = static_cast<quint64> (QDateTime::currentMSecsSinceEpoch ());
        auto const id = connectWideSession (caller, "K1ABC", "FN42", start);
        QVERIFY (id != 0u);
        caller.setDeepRateEnabled (deep);
        caller.setRadioTxArmed (true);
        QSignalSpy spy {&caller, &FT2LinkQmlAdapter::radioTxAudioRequested};
        QSignalSpy metricsSpy {&caller, &FT2LinkQmlAdapter::transportMetricsChanged};
        Frame data;
        data.type = FrameType::Data;
        data.profile = Profile::Wide2300;
        data.sessionId = id;
        data.flags = FlagEndOfMessage;
        data.payload.assign (200u, 'A');
        W2300WaveformConfig config;
        config.rateMode = W2300RateMode::Ultra;
        config.centerFrequencyHz = 1511.0;
        auto const wave = generateW2300FrameWaveform (data, config);
        QVERIFY (!wave.empty ());

        // Fixed weak-signal fixture with 100 ms of noise on either side.
        constexpr int lead = 1200;
        QVector<short> pcm (lead + wave.size () + lead);
        std::uint32_t state = 3u;
        for (std::size_t i = 0; i < static_cast<std::size_t> (pcm.size ()); ++i)
          {
            state = state * 1664525u + 1013904223u;
            double sample = (double ((state >> 8) & 0xffffu) / 32767.5 - 1.0) * 0.92;
            if (i >= lead && i < lead + wave.size ())
              sample += wave[i - lead];
            pcm[i] = static_cast<short> (qRound (sample * 2048.0));
          }
        caller.ingestRxSamples (pcm.mid (0, lead), "K1ABC", start + 100u);
        caller.ingestRxSamples (pcm.mid (lead), "K1ABC", start + 6900u);
        QVERIFY (caller.liveChannelBusy ());
        // A fast computer decodes it here, in the quick search; a slow one below,
        // in the search at the end of the signal.
        if (!deep)
          QVERIFY (metricsSpy.isEmpty ());
        caller.ingestRxSamples (QVector<short> (12000, 0), "K1ABC", start + 7900u);
        QCOMPARE (metricsSpy.size (), deep ? 1 : 0);
        QCOMPARE (containsMessage (caller, id, QStringLiteral ("Incoming"),
                                   QString (200, QLatin1Char ('A')),
                                   QStringLiteral ("Received")), deep);
        if (deep)
          {
            QVector<float> samples;
            QVariantMap plan;
            QVERIFY (takeRadioRequest (spy, &samples, &plan));
            QCOMPARE (plan.value ("w2300RateMode").toInt (),
                      static_cast<int> (W2300RateMode::Ultra));
          }
        else
          QVERIFY (spy.isEmpty ());
      }
  }

  void liveW2300DecodesThroughContinuousNoiseOnce ()
  {
    FT2LinkQmlAdapter caller;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    quint64 const start = static_cast<quint64> (
        QDateTime::currentMSecsSinceEpoch ());
    quint16 const sessionId =
        connectWideSession (caller, "K1ABC", "FN42", start);
    QVERIFY (sessionId != 0u);

    decodium::ft2link::Frame data;
    data.type = decodium::ft2link::FrameType::Data;
    data.profile = decodium::ft2link::Profile::Wide2300;
    data.sessionId = sessionId;
    data.sequence = 0u;
    data.flags = decodium::ft2link::FlagEndOfMessage;
    QByteArray const payload = QByteArrayLiteral ("continuous background");
    data.payload.assign (payload.begin (), payload.end ());
    decodium::ft2link::W2300WaveformConfig config;
    config.rateMode = decodium::ft2link::W2300RateMode::Fast;
    std::string error;
    auto const wave = decodium::ft2link::generateW2300FrameWaveform (
        data, config, &error);
    QVERIFY2 (!wave.empty (), error.c_str ());

    // At 12 kHz each 100 ms chunk remains above the RX busy threshold,
    // including the noise-only chunks before and after the full frame.
    constexpr int chunkSize = 1200;
    constexpr int offset = 2 * chunkSize;
    QVERIFY (offset + wave.size () <= 12000u);
    QVector<short> pcm (12 * chunkSize);
    std::minstd_rand rng {2300u};
    for (short& sample : pcm)
      {
        sample = static_cast<short> (static_cast<int> (rng () % 1201u) - 600);
      }
    for (std::size_t i = 0; i < wave.size (); ++i)
      {
        pcm[offset + i] += static_cast<short> (qRound (wave[i] * 30000.0f));
      }

    QSignalSpy metricsSpy {&caller, &FT2LinkQmlAdapter::transportMetricsChanged};
    for (int i = 0; i < 12; ++i)
      {
        caller.ingestRxSamples (pcm.mid (i * chunkSize, chunkSize),
                                "K1ABC", start + 100u + i * 100u);
      }
    QVERIFY (caller.liveChannelBusy ());
    QCOMPARE (metricsSpy.size (), 1);
    QCOMPARE (caller.lastTransportMetrics ().value ("w2300RateModeName").toString (),
              QStringLiteral ("FAST"));
    QVERIFY (containsMessage (caller, sessionId, QStringLiteral ("Incoming"),
                              QString::fromLatin1 (payload),
                              QStringLiteral ("Received")));

    // Count RF decodes before ARQ deduplication, including the final scan.
    caller.ingestRxSamples (QVector<short> (12000, 0), "K1ABC", start + 2200u);
    QVERIFY (!caller.liveChannelBusy ());
    QCOMPARE (metricsSpy.size (), 1);
  }

  void w2300LiveProbeIncludesWholeUltraBurst ()
  {
    using namespace decodium::ft2link;
    Frame data;
    data.type = FrameType::Data;
    data.profile = Profile::Wide2300;
    data.sessionId = 0x2300u;
    data.payload.assign (224u, 0x47u);
    W2300WaveformConfig config;
    config.rateMode = W2300RateMode::Ultra;
    std::string error;
    auto const wave = generateW2300FrameWaveform (data, config, &error);
    QVERIFY2 (!wave.empty (), error.c_str ());
    config.maxProbeMillis = 20000;   // the search, not the speed of this computer
    W2300RxAudioBuffer rx {config};
    rx.append (std::vector<float> (36047u, 0.0f));
    rx.append (wave);
    rx.append (std::vector<float> (6000u, 0.0f));
    Frame decoded;
    W2300DecodeMetrics metrics;
    QVERIFY2 (rx.decodeReadyFrame (&decoded, &metrics, &error), error.c_str ());
    QVERIFY (decoded.payload == data.payload);
    QVERIFY (metrics.rateMode == W2300RateMode::Ultra);
    QCOMPARE (metrics.sampleOffset, std::size_t (36047u));
    QVERIFY (!rx.decodeReadyFrame (&decoded, &metrics, &error));
    QVERIFY (!rx.decodeNext (&decoded, &metrics, &error));
  }

  void w2300LiveProbePreservesEarlierAudioForFinalScan ()
  {
    using namespace decodium::ft2link;
    Frame data;
    data.type = FrameType::Data;
    data.profile = Profile::Wide2300;
    data.sessionId = 0x2300u;
    data.sequence = 0u;
    data.payload.assign (24u, 0x46u);
    W2300WaveformConfig config;
    config.rateMode = W2300RateMode::Robust;
    std::string error;
    auto const first = generateW2300FrameWaveform (data, config, &error);
    QVERIFY2 (!first.empty (), error.c_str ());
    data.sequence = 1u;
    data.flags = FlagEndOfMessage;
    data.payload.assign (24u, 0x47u);
    config.rateMode = W2300RateMode::Fast;
    auto const second = generateW2300FrameWaveform (data, config, &error);
    QVERIFY2 (!second.empty (), error.c_str ());

    config.maxDecodeMillis = 20000;
    config.maxProbeMillis = 20000;   // the search, not the speed of this computer
    W2300RxAudioBuffer rx {config};
    rx.append (first);
    // Keep the earlier frame outside the nine-second live search.
    rx.append (std::vector<float> (108000u, 0.0f));
    std::size_t const before = rx.bufferedSamples ();
    Frame decoded;
    W2300DecodeMetrics metrics;
    QVERIFY (!rx.decodeReadyFrame (&decoded, &metrics, &error));
    QCOMPARE (rx.bufferedSamples (), before);

    rx.append (second);
    rx.append (std::vector<float> (1200u, 0.0f));
    QVERIFY2 (rx.decodeReadyFrame (&decoded, &metrics, &error), error.c_str ());
    QCOMPARE (decoded.sequence, std::uint16_t (1u));
    QVERIFY (decoded.payload == data.payload);
    QVERIFY (metrics.rateMode == W2300RateMode::Fast);
    QVERIFY (!rx.decodeReadyFrame (&decoded, &metrics, &error));
    QVERIFY2 (rx.decodeNext (&decoded, &metrics, &error), error.c_str ());
    QCOMPARE (decoded.sequence, std::uint16_t (0u));
    QVERIFY (metrics.rateMode == W2300RateMode::Robust);
    QVERIFY (!rx.decodeNext (&decoded, &metrics, &error));
  }

  void liveW2300RxMetricsAdaptNextPreparedRate ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter caller;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    quint16 const sessionId =
        connectWideSession (caller, "K1ABC", "FN42", 1000);
    QVERIFY (sessionId != 0u);

    QVERIFY (caller.prepareRadioTxAudio (
        sessionId, QStringLiteral ("before metrics"), 1900));
    QVariantMap plan = caller.lastRadioTxPlan ();
    QCOMPARE (plan.value ("w2300RateModeName").toString (),
              QStringLiteral ("FAST"));
    QCOMPARE (plan.value ("w2300RateSource").toString (),
              QStringLiteral ("negotiated"));

    QSignalSpy metricsSpy {&caller, &FT2LinkQmlAdapter::transportMetricsChanged};

    decodium::ft2link::Frame weakData;
    weakData.type = decodium::ft2link::FrameType::Data;
    weakData.profile = decodium::ft2link::Profile::Wide2300;
    weakData.sessionId = sessionId;
    weakData.sequence = 0u;
    weakData.flags = decodium::ft2link::FlagEndOfMessage;
    QByteArray const weakPayload = QByteArrayLiteral ("offset rx metrics");
    weakData.payload.assign (weakPayload.begin (), weakPayload.end ());

    decodium::ft2link::W2300WaveformConfig weakConfig;
    weakConfig.sampleRate = 48000.0;
    weakConfig.centerFrequencyHz = 1520.0;
    std::string error;
    std::vector<float> weakWave =
        decodium::ft2link::generateW2300FrameWaveform (
            weakData, weakConfig, &error);
    QVERIFY2 (!weakWave.empty (), error.c_str ());
    QVERIFY (ingestWideWave (caller, weakWave, "K1ABC", 2500));
    QVERIFY (metricsSpy.size () >= 1);
    QVariantMap metrics = caller.lastTransportMetrics ();
    QVERIFY (metrics.value ("liveRx").toBool ());
    QCOMPARE (metrics.value ("nextW2300RateModeName").toString (),
              QStringLiteral ("ROBUST"));

    QVERIFY (caller.prepareRadioTxAudio (
        sessionId, QStringLiteral ("after weak rx"), 2600));
    plan = caller.lastRadioTxPlan ();
    QCOMPARE (plan.value ("w2300RateModeName").toString (),
              QStringLiteral ("ROBUST"));
    QCOMPARE (plan.value ("w2300RateSource").toString (),
              QStringLiteral ("live_rx"));
    QVERIFY (plan.value ("liveRateAdapted").toBool ());

    decodium::ft2link::Frame cleanAck =
        decodium::ft2link::makeAckFrame (
            decodium::ft2link::Profile::Wide2300,
            sessionId,
            0u,
            0x0001u);
    decodium::ft2link::W2300WaveformConfig cleanConfig;
    cleanConfig.sampleRate = 48000.0;
    std::vector<float> cleanWave =
        decodium::ft2link::generateW2300FrameWaveform (
            cleanAck,
            cleanConfig,
            &error);
    QVERIFY2 (!cleanWave.empty (), error.c_str ());
    QVERIFY (ingestWideWave (caller, cleanWave, "K1ABC", 2700));
    metrics = caller.lastTransportMetrics ();
    QCOMPARE (metrics.value ("nextW2300RateModeName").toString (),
              QStringLiteral ("FAST"));

    QVERIFY (caller.prepareRadioTxAudio (
        sessionId, QStringLiteral ("after clean rx"), 2800));
    plan = caller.lastRadioTxPlan ();
    QCOMPARE (plan.value ("w2300RateModeName").toString (),
              QStringLiteral ("FAST"));
    QCOMPARE (plan.value ("w2300RateSource").toString (),
              QStringLiteral ("live_rx"));
    QVERIFY (!plan.value ("liveRateAdapted").toBool ());
  }

  void lbtDoesNotTreatObservedRxNoiseFloorAsBusy ()
  {
    FT2LinkQmlAdapter adapter;
    adapter.setLocalStation ("IU8LMC", "JN70", "Salvo");

    // Match the steady high receiver level seen in the Decodium diagnostic
    // log (about 0.19 RMS and 0.31 peak), then check a clearly stronger burst.
    QVector<short> receiverNoise;
    receiverNoise.reserve (24000);
    for (int i = 0; i < 24000; ++i)
      {
        int const magnitude = i % 16 == 0 ? 10020 : 6130;
        receiverNoise.push_back (i % 2 == 0 ? magnitude : -magnitude);
      }
    quint64 const nowMs =
        static_cast<quint64> (QDateTime::currentMSecsSinceEpoch ());

    QVERIFY (!adapter.ingestRxSamples (receiverNoise, "", nowMs));
    QVERIFY (adapter.liveChannelBusy ());
    QVERIFY (!adapter.liveChannelLbtBusy ());

    QVector<short> clicks (1200, 1000);
    clicks[20] = 20000;
    QVERIFY (!adapter.ingestRxSamples (clicks, "", nowMs + 1u));
    QVERIFY (!adapter.liveChannelLbtBusy ());

    QVector<short> strongBurst;
    strongBurst.reserve (1200);
    for (int i = 0; i < 1200; ++i)
      {
        strongBurst.push_back (i % 2 == 0 ? 12000 : -12000);
      }
    QVERIFY (!adapter.ingestRxSamples (strongBurst, "", nowMs + 1u));
    QVERIFY (adapter.liveChannelLbtBusy ());
  }

  void radioTxWaitsForLiveChannelBusy ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter caller;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    quint16 const sessionId =
        connectWideSession (caller, "K1ABC", "FN42", 1000);
    QVERIFY (sessionId != 0u);

    QVector<short> busySamples;
    busySamples.reserve (1200);
    for (int i = 0; i < 1200; ++i)
      {
        busySamples.push_back (i % 2 == 0 ? 12000 : -12000);
      }
    quint64 const nowMs =
        static_cast<quint64> (QDateTime::currentMSecsSinceEpoch ());

    QVector<short> noisyIdleSamples;
    noisyIdleSamples.reserve (2400);
    for (int i = 0; i < 2400; ++i)
      {
        noisyIdleSamples.push_back (
            i % 40 == 0 ? 7000 : (i % 2 == 0 ? 1400 : -1400));
      }
    QVERIFY (!caller.ingestRxSamples (noisyIdleSamples, "", nowMs));
    QVERIFY (caller.liveChannelBusy ());
    QVERIFY (!caller.liveChannelLbtBusy ());

    QVERIFY (!caller.ingestRxSamples (busySamples, "", nowMs));
    QVERIFY (caller.liveChannelLbtBusy ());

    QSignalSpy radioSpy {&caller, &FT2LinkQmlAdapter::radioTxAudioRequested};
    caller.setRadioTxArmed (true);
    QVERIFY (caller.transmitPreparedRadioTxAudio (
        sessionId, QStringLiteral ("defer until clear"), nowMs + 1u));
    QCOMPARE (caller.transportState (), QStringLiteral ("LBT wait"));
    QCOMPARE (radioSpy.size (), 0);

    QTRY_VERIFY_WITH_TIMEOUT (radioSpy.size () >= 1, 3000);
    QList<QVariant> const request = radioSpy.takeFirst ();
    QVariantMap plan = request[2].toMap ();
    QVERIFY (plan.value ("queued").toBool ());
    QVERIFY (plan.value ("lbtDeferred").toBool ());
  }

  void connectCommandQueuesOnceAndTransmitsWhenChannelClears ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter caller;
    caller.setLocalStation ("TESTA", "JN70", "Salvo");
    quint64 const nowMs =
        static_cast<quint64> (QDateTime::currentMSecsSinceEpoch ());
    QVERIFY (caller.observeStation (
        "TESTB", "JN71", "Martino",
        true, true, true, true, true, 2, 0, nowMs));

    QVector<short> busySamples;
    busySamples.reserve (1200);
    for (int i = 0; i < 1200; ++i)
      {
        busySamples.push_back (i % 2 == 0 ? 12000 : -12000);
      }
    QVERIFY (!caller.ingestRxSamples (busySamples, "", nowMs));
    QVERIFY (caller.liveChannelLbtBusy ());

    QSignalSpy radioSpy {&caller, &FT2LinkQmlAdapter::radioTxAudioRequested};
    caller.setRadioTxArmed (true);
    caller.armStrictListenBeforeTransmit (5000);
    QVERIFY (caller.startSessionRadioHandshake ("TESTB", nowMs + 1u));
    QCOMPARE (caller.sessionCount (), 1);
    QCOMPARE (caller.sessionInfo (caller.activeSessionId ()).value (
                  "stateName").toString (),
              QStringLiteral ("Calling"));
    QCOMPARE (radioSpy.size (), 0);

    QTRY_VERIFY_WITH_TIMEOUT (radioSpy.size () >= 1, 3000);
    QCOMPARE (radioSpy.size (), 1);
    QVariantMap const plan = radioSpy.takeFirst ()[2].toMap ();
    QCOMPARE (plan.value ("kind").toString (), QStringLiteral ("HELLO"));
    QVERIFY (plan.value ("queued").toBool ());
    QVERIFY (plan.value ("lbtDeferred").toBool ());
    QVERIFY (!plan.value ("strictLbt").toBool ());
    caller.notifyRadioTxFinished ();
  }

  void broadcastCommandQueuesOnceAndTransmitsWhenChannelClears ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter sender;
    sender.setLocalStation ("TESTA", "JN70", "Salvo");
    quint64 const nowMs =
        static_cast<quint64> (QDateTime::currentMSecsSinceEpoch ());

    QVector<short> busySamples;
    busySamples.reserve (1200);
    for (int i = 0; i < 1200; ++i)
      {
        busySamples.push_back (i % 2 == 0 ? 12000 : -12000);
      }
    QVERIFY (!sender.ingestRxSamples (busySamples, "", nowMs));
    QVERIFY (sender.liveChannelLbtBusy ());

    QSignalSpy radioSpy {&sender, &FT2LinkQmlAdapter::radioTxAudioRequested};
    sender.setRadioTxArmed (true);
    sender.armStrictListenBeforeTransmit (5000);
    QVERIFY (sender.transmitBroadcastRadio (
        QStringLiteral ("QUEUED BCAST"), nowMs + 1u));
    QCOMPARE (sender.broadcastCount (), 1);
    QCOMPARE (radioSpy.size (), 0);

    QTRY_VERIFY_WITH_TIMEOUT (radioSpy.size () >= 1, 3000);
    QCOMPARE (radioSpy.size (), 1);
    QVariantMap const plan = radioSpy.takeFirst ()[2].toMap ();
    QCOMPARE (plan.value ("kind").toString (), QStringLiteral ("BCAST"));
    QVERIFY (plan.value ("queued").toBool ());
    QVERIFY (plan.value ("lbtDeferred").toBool ());
    QVERIFY (!plan.value ("strictLbt").toBool ());
    sender.notifyRadioTxFinished ();
  }

  void fileCommandQueuesOnceAndTransmitsWhenChannelClears ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter sender;
    sender.setLocalStation ("TESTA", "JN70", "Salvo");
    quint16 const sessionId =
        connectWideSession (sender, "TESTB", "JN71", 1000);
    QVERIFY (sessionId != 0u);
    QVERIFY (sender.applicationRadioTxReady (sessionId));
    quint64 const nowMs =
        static_cast<quint64> (QDateTime::currentMSecsSinceEpoch ());

    QVector<short> busySamples;
    busySamples.reserve (1200);
    for (int i = 0; i < 1200; ++i)
      {
        busySamples.push_back (i % 2 == 0 ? 12000 : -12000);
      }
    QVERIFY (!sender.ingestRxSamples (busySamples, "", nowMs));
    QVERIFY (sender.liveChannelLbtBusy ());

    QSignalSpy radioSpy {&sender, &FT2LinkQmlAdapter::radioTxAudioRequested};
    sender.setRadioTxArmed (true);
    sender.armStrictListenBeforeTransmit (5000);
    QVERIFY (sender.transmitFileRadio (
        sessionId,
        QStringLiteral ("TESTB"),
        QStringLiteral ("queued.txt"),
        QStringLiteral ("queued file payload"),
        nowMs + 1u));
    QVERIFY (!sender.applicationRadioTxReady (sessionId));
    QCOMPARE (radioSpy.size (), 0);
    QCOMPARE (sender.fileTransfers ().size (), 1);

    sender.setRadioTxArmed (true);
    QVERIFY (!sender.transmitFileRadio (
        sessionId,
        QStringLiteral ("TESTB"),
        QStringLiteral ("duplicate.txt"),
        QStringLiteral ("must not replace the queued transfer"),
        nowMs + 2u));
    QCOMPARE (sender.fileTransfers ().size (), 1);

    QTRY_VERIFY_WITH_TIMEOUT (radioSpy.size () >= 1, 3000);
    QCOMPARE (radioSpy.size (), 1);
    QVariantMap const plan = radioSpy.takeFirst ()[2].toMap ();
    QCOMPARE (plan.value ("kind").toString (), QStringLiteral ("FILE"));
    QVERIFY (plan.value ("queued").toBool ());
    QVERIFY (plan.value ("lbtDeferred").toBool ());
    QVERIFY (!plan.value ("strictLbt").toBool ());
    sender.notifyRadioTxFinished ();
  }

  void radioTxUsesPreTxCcaForWallClockRequests ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter caller;
    caller.setLocalStation ("TESTA", "JN70", "Salvo");
    quint16 const sessionId =
        connectWideSession (caller, "TESTB", "JN71", 1000);
    QVERIFY (sessionId != 0u);

    quint64 const nowMs =
        static_cast<quint64> (QDateTime::currentMSecsSinceEpoch ());

    QSignalSpy radioSpy {&caller, &FT2LinkQmlAdapter::radioTxAudioRequested};
    caller.setRadioTxArmed (true);
    QVERIFY (caller.transmitPreparedRadioTxAudio (
        sessionId, QStringLiteral ("cca collision guard"), nowMs));
    QCOMPARE (radioSpy.size (), 0);
    QCOMPARE (caller.transportState (), QStringLiteral ("CCA wait"));

    QTRY_VERIFY_WITH_TIMEOUT (radioSpy.size () >= 1, 3000);
    QVariantMap const plan = radioSpy.takeFirst ()[2].toMap ();
    QVERIFY (plan.value (QStringLiteral ("queued")).toBool ());
    QVERIFY (plan.value (QStringLiteral ("ccaDeferred")).toBool ());
    QVERIFY (plan.value (QStringLiteral ("preTxCcaMs")).toULongLong () >= 280u);
  }

  void radioTxStaggersSimultaneousWallClockRequests ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter testa;
    FT2LinkQmlAdapter testb;
    testa.setLocalStation ("TESTA", "JN70", "Salvo");
    testb.setLocalStation ("TESTB", "JN71", "Martino");
    quint16 const sessionA =
        connectWideSession (testa, "TESTB", "JN71", 1000);
    quint16 const sessionB =
        connectWideSession (testb, "TESTA", "JN70", 1000);
    QVERIFY (sessionA != 0u);
    QVERIFY (sessionB != 0u);

    quint64 const nowMs =
        static_cast<quint64> (QDateTime::currentMSecsSinceEpoch ());

    QSignalSpy radioSpyA {&testa, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QSignalSpy radioSpyB {&testb, &FT2LinkQmlAdapter::radioTxAudioRequested};
    testa.setRadioTxArmed (true);
    testb.setRadioTxArmed (true);
    QVERIFY (testa.transmitPreparedRadioTxAudio (
        sessionA, QStringLiteral ("simultaneous guard"), nowMs));
    QVERIFY (testb.transmitPreparedRadioTxAudio (
        sessionB, QStringLiteral ("simultaneous guard"), nowMs));

    QCOMPARE (radioSpyA.size (), 0);
    QCOMPARE (radioSpyB.size (), 0);
    QCOMPARE (testa.transportState (), QStringLiteral ("CCA wait"));
    QCOMPARE (testb.transportState (), QStringLiteral ("CCA wait"));

    QTRY_VERIFY_WITH_TIMEOUT (radioSpyA.size () >= 1, 3000);
    QTRY_VERIFY_WITH_TIMEOUT (radioSpyB.size () >= 1, 3000);
    QVariantMap const planA = radioSpyA.takeFirst ()[2].toMap ();
    QVariantMap const planB = radioSpyB.takeFirst ()[2].toMap ();
    quint64 const delayA =
        planA.value (QStringLiteral ("preTxCcaMs")).toULongLong ();
    quint64 const delayB =
        planB.value (QStringLiteral ("preTxCcaMs")).toULongLong ();
    QVERIFY (delayA >= 280u);
    QVERIFY (delayB >= 280u);
    QVERIFY (delayA <= 1000u);
    QVERIFY (delayB <= 1000u);
    QVERIFY (delayA != delayB);
  }

  void adapterRoundTripsNarrowBeaconAudio ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter sender;
    FT2LinkQmlAdapter receiver;
    sender.setLocalStation ("IU8LMC", "JN70", "Salvo");

    QSignalSpy radioSpy {&sender, &FT2LinkQmlAdapter::radioTxAudioRequested};
    sender.setRadioTxArmed (true);
    QVERIFY (sender.transmitBeaconRadio (true, 1000));
    QVERIFY (!sender.radioTxArmed ());
    QCOMPARE (sender.beaconCooldownSeconds (1000), 60);
    QCOMPARE (sender.beaconCooldownSeconds (60000), 1);
    QCOMPARE (sender.beaconCooldownSeconds (61000), 0);
    QCOMPARE (radioSpy.size (), 1);

    QList<QVariant> const request = radioSpy.takeFirst ();
    QCOMPARE (request[0].toString (), QStringLiteral ("FT2-Link CQ"));
    QVector<float> samples = request[1].value<QVector<float>> ();
    QVariantMap plan = request[2].toMap ();
    QVERIFY (!samples.isEmpty ());
    QCOMPARE (plan.value ("kind").toString (), QStringLiteral ("CQ"));
    QCOMPARE (plan.value ("frameTypeName").toString (), QStringLiteral ("BEACON"));
    QVERIFY (plan.value ("cq").toBool ());
    sender.notifyRadioTxFinished ();

    QVERIFY (receiver.ingestRxSamples (pcmFromSamples (samples, 4), "", 2200));
    QCOMPARE (receiver.stationCount (), 1);
    QVariantList stations = receiver.activeStations (2300, 1000, true);
    QCOMPARE (stations.size (), 1);
    QCOMPARE (stations[0].toMap ().value ("call").toString (),
              QStringLiteral ("IU8LMC"));
	    QCOMPARE (stations[0].toMap ().value ("locator").toString (),
	              QStringLiteral ("JN70"));
	    QVERIFY (stations[0].toMap ().value ("cq").toBool ());

	    sender.setRadioTxArmed (true);
	    QVERIFY (sender.transmitBeaconRadio (true, 30000));
	    QVERIFY (!sender.radioTxArmed ());
	    QCOMPARE (radioSpy.size (), 1);
	    QList<QVariant> const secondManualRequest = radioSpy.takeFirst ();
	    QCOMPARE (secondManualRequest[0].toString (),
	              QStringLiteral ("FT2-Link CQ"));
	    QCOMPARE (secondManualRequest[2].toMap ().value ("kind").toString (),
	              QStringLiteral ("CQ"));
	    sender.notifyRadioTxFinished ();

	    QVERIFY (!sender.configureAutoBeacon (true, 30, true, 31000));
	    QVERIFY (sender.lastError ().contains ("ARM"));
	    QVERIFY (!sender.autoBeaconEnabled ());

	    sender.setRadioTxArmed (true);
	    QVERIFY (sender.configureAutoBeacon (true, 30, true, 32000));
	    QVERIFY (sender.autoBeaconEnabled ());
    QCOMPARE (sender.autoBeaconIntervalSeconds (), 60);
    QVERIFY (!sender.radioTxArmed ());
    QCOMPARE (sender.transportState (), QStringLiteral ("AUTO CQ WAIT"));
    QCOMPARE (radioSpy.size (), 0);

	    QVERIFY (sender.configureAutoBeacon (false, 60, true, 33000));
	    QVERIFY (!sender.autoBeaconEnabled ());

	    sender.setRadioTxArmed (true);
	    QVERIFY (sender.configureAutoBeacon (true, 30, true, 91000));
    QVERIFY (sender.autoBeaconEnabled ());
    QCOMPARE (sender.autoBeaconIntervalSeconds (), 60);
    QVERIFY (sender.autoBeaconCq ());
    QVERIFY (!sender.radioTxArmed ());
    QCOMPARE (radioSpy.size (), 1);
    QList<QVariant> const autoRequest = radioSpy.takeFirst ();
    QCOMPARE (autoRequest[0].toString (), QStringLiteral ("FT2-Link AUTO CQ"));
    QVariantMap autoPlan = autoRequest[2].toMap ();
    QCOMPARE (autoPlan.value ("kind").toString (), QStringLiteral ("AUTO CQ"));
    QCOMPARE (autoPlan.value ("frameTypeName").toString (), QStringLiteral ("BEACON"));

	    QVERIFY (sender.configureAutoBeacon (true, 300, true, 92000));
    QCOMPARE (sender.autoBeaconIntervalSeconds (), 300);
    QCOMPARE (radioSpy.size (), 0);
	    QVERIFY (sender.configureAutoBeacon (false, 300, true, 93000));
    QVERIFY (!sender.autoBeaconEnabled ());
  }

  void adapterRoundTripsNarrowRadioHandshakeAudio ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter caller;
    FT2LinkQmlAdapter answerer;
    caller.setLocalStation ("IU8LMC", "JN70", "Salvo");
    answerer.setLocalStation ("K1ABC", "FN42", "Ann");

    QVERIFY (caller.observeStation (
        "K1ABC", "FN42", "Ann", true, true, true, true, true, 2, 0, 1000));

    QSignalSpy callerRadioSpy {&caller, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QSignalSpy answererRadioSpy {&answerer, &FT2LinkQmlAdapter::radioTxAudioRequested};

    caller.setRadioTxArmed (true);
    QVERIFY (caller.startSessionRadioHandshake ("K1ABC", 1100));
    QCOMPARE (callerRadioSpy.size (), 1);
    QList<QVariant> const helloRequest = callerRadioSpy.takeFirst ();
    QCOMPARE (helloRequest[0].toString (), QStringLiteral ("FT2-Link HELLO"));
    QVariantMap helloPlan = helloRequest[2].toMap ();
    QCOMPARE (helloPlan.value ("kind").toString (), QStringLiteral ("HELLO"));
    QCOMPARE (helloPlan.value ("profileName").toString (), QStringLiteral ("NARROW"));

    QVector<float> helloSamples = helloRequest[1].value<QVector<float>> ();
    QVERIFY (!helloSamples.isEmpty ());
    QVERIFY (answerer.ingestRxSamples (pcmFromSamples (helloSamples, 4), "", 2200));
    QTRY_VERIFY_WITH_TIMEOUT (answererRadioSpy.size () >= 1, 5000);
    QCOMPARE (answerer.sessionCount (), 1);
    quint16 const sessionId = caller.activeSessionId ();
    QCOMPARE (answerer.sessionInfo (sessionId).value ("stateName").toString (),
              QStringLiteral ("Connected"));
    QCOMPARE (answerer.sessionInfo (sessionId).value ("remoteCall").toString (),
              QStringLiteral ("IU8LMC"));

    QList<QVariant> const helloAckRequest = answererRadioSpy.takeFirst ();
    QCOMPARE (helloAckRequest[0].toString (), QStringLiteral ("FT2-Link HELLO_ACK"));
    QVariantMap helloAckPlan = helloAckRequest[2].toMap ();
    QCOMPARE (helloAckPlan.value ("kind").toString (), QStringLiteral ("HELLO_ACK"));

    QVector<float> helloAckSamples = helloAckRequest[1].value<QVector<float>> ();
    QVERIFY (!helloAckSamples.isEmpty ());
    QVERIFY (caller.ingestRxSamples (pcmFromSamples (helloAckSamples, 4), "", 3300));
    QCOMPARE (caller.sessionInfo (sessionId).value ("stateName").toString (),
              QStringLiteral ("Connected"));
    QCOMPARE (caller.sessionInfo (sessionId).value ("profileName").toString (),
              QStringLiteral ("W2300"));
  }

  void twoAdaptersRoundTripW2300DataAudio ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter stationA;
    FT2LinkQmlAdapter stationB;
    stationA.setLocalStation ("TESTA", "JN70", "Lab A");
    stationB.setLocalStation ("TESTB", "FN42", "Lab B");
    auto legacy = stationB.m_model.localCapabilities ();
    legacy.supportsAdaptiveBurst = false;
    stationB.m_model.setLocalCapabilities (legacy);

    QVERIFY (stationA.observeStation (
        "TESTB", "FN42", "Lab B", true, true, true, true, true, 2, 0, 1000));

    QSignalSpy radioA {&stationA, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QSignalSpy radioB {&stationB, &FT2LinkQmlAdapter::radioTxAudioRequested};

    stationA.setRadioTxArmed (true);
    QVERIFY (stationA.startSessionRadioHandshake ("TESTB", 1100));
    QCOMPARE (radioA.size (), 1);
    QList<QVariant> const helloRequest = radioA.takeFirst ();
    QCOMPARE (helloRequest[2].toMap ().value ("profileName").toString (),
              QStringLiteral ("NARROW"));
    QCOMPARE (helloRequest[2].toMap ().value ("kind").toString (),
              QStringLiteral ("HELLO"));

    QVector<float> helloSamples = helloRequest[1].value<QVector<float>> ();
    QVERIFY (!helloSamples.isEmpty ());
    QVERIFY (stationB.ingestRxSamples (pcmFromSamples (helloSamples, 4),
                                       QString {}, 2200));
    QTRY_VERIFY_WITH_TIMEOUT (radioB.size () >= 1, 5000);
    quint16 const sessionId = stationA.activeSessionId ();
    QVERIFY (sessionId != 0u);
    QCOMPARE (stationB.sessionInfo (sessionId).value ("stateName").toString (),
              QStringLiteral ("Connected"));

    QList<QVariant> const helloAckRequest = radioB.takeFirst ();
    QCOMPARE (helloAckRequest[2].toMap ().value ("profileName").toString (),
              QStringLiteral ("NARROW"));
    QCOMPARE (helloAckRequest[2].toMap ().value ("kind").toString (),
              QStringLiteral ("HELLO_ACK"));

    QVector<float> helloAckSamples = helloAckRequest[1].value<QVector<float>> ();
    QVERIFY (!helloAckSamples.isEmpty ());
    QVERIFY (stationA.ingestRxSamples (pcmFromSamples (helloAckSamples, 4),
                                       QString {}, 3300));
    QCOMPARE (stationA.sessionInfo (sessionId).value ("stateName").toString (),
              QStringLiteral ("Connected"));
    QCOMPARE (stationA.sessionInfo (sessionId).value ("profileName").toString (),
              QStringLiteral ("W2300"));

    QString const payload = QStringLiteral ("W2300 lab payload");
    stationA.setRadioTxArmed (true);
    QVERIFY (stationA.transmitPreparedRadioTxAudio (sessionId, payload, 4400));
    QTRY_VERIFY_WITH_TIMEOUT (radioA.size () >= 1, 10000);
    QList<QVariant> const dataRequest = radioA.takeFirst ();
    QVariantMap const dataPlan = dataRequest[2].toMap ();
    QCOMPARE (dataPlan.value ("profileName").toString (),
              QStringLiteral ("W2300"));
    QCOMPARE (dataPlan.value ("audioCarrierHz").toString (),
              QStringLiteral ("600,1200,1800,2400"));
    QCOMPARE (dataPlan.value ("audioCenterHz").toDouble (), 1500.0);

    QVector<float> dataSamples = dataRequest[1].value<QVector<float>> ();
    QVERIFY (!dataSamples.isEmpty ());
    QVERIFY (ingestWideSamples (stationB, dataSamples, QString {}, 5500));
    QTRY_VERIFY_WITH_TIMEOUT (radioB.size () >= 1, 10000);

    QVERIFY (containsChatLog (stationB,
                              sessionId,
                              QStringLiteral ("Incoming"),
                              payload,
                              QStringLiteral ("Received")));

    QVariantList bMessages = stationB.messages (sessionId);
    bool receivedPayload = false;
    for (QVariant const& value : bMessages)
      {
        QVariantMap const message = value.toMap ();
        receivedPayload = receivedPayload
            || (message.value ("directionName").toString ()
                    == QStringLiteral ("Incoming")
                && message.value ("text").toString () == payload);
      }
    QVERIFY (receivedPayload);

    QList<QVariant> const ackRequest = radioB.takeFirst ();
    QVariantMap const ackPlan = ackRequest[2].toMap ();
    QCOMPARE (ackPlan.value ("kind").toString (), QStringLiteral ("ACK"));
    QCOMPARE (ackPlan.value ("profileName").toString (),
              QStringLiteral ("W2300"));

    QVector<float> ackSamples = ackRequest[1].value<QVector<float>> ();
    QVERIFY (!ackSamples.isEmpty ());
    QVERIFY (ingestWideSamples (stationA, ackSamples, QString {}, 6600));

    QVERIFY (containsChatLog (stationA,
                              sessionId,
                              QStringLiteral ("Outgoing"),
                              payload,
                              QStringLiteral ("Delivered")));

    QVariantList aMessages = stationA.messages (sessionId);
    bool deliveredPayload = false;
    for (QVariant const& value : aMessages)
      {
        QVariantMap const message = value.toMap ();
        deliveredPayload = deliveredPayload
            || (message.value ("directionName").toString ()
                    == QStringLiteral ("Outgoing")
                && message.value ("text").toString () == payload
                && message.value ("deliveryName").toString ()
                    == QStringLiteral ("Delivered"));
      }
    QVERIFY (deliveredPayload);
  }

  void broadcastWaitsForPendingSessionTraffic ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter stationA;
    FT2LinkQmlAdapter stationB;
    stationA.setLocalStation ("TESTA", "JN70", "Lab A");
    stationB.setLocalStation ("TESTB", "FN42", "Lab B");
    stationA.setLocalCapabilities (true, true, true, true, 2, 0);
    stationB.setLocalCapabilities (true, true, true, true, 2, 0);
    auto legacy = stationB.m_model.localCapabilities ();
    legacy.supportsAdaptiveBurst = false;
    stationB.m_model.setLocalCapabilities (legacy);

    QVERIFY (stationA.observeStation (
        "TESTB", "FN42", "Lab B", true, true, true, true, true, 2, 0, 1000));

    QSignalSpy radioA {&stationA, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QSignalSpy radioB {&stationB, &FT2LinkQmlAdapter::radioTxAudioRequested};

    QVariantMap plan;
    stationA.setRadioTxArmed (true);
    QVERIFY (stationA.startSessionRadioHandshake ("TESTB", 1100));
    QVERIFY (deliverRadioRequest (radioA, stationB, 2200, &plan));
    QCOMPARE (plan.value ("kind").toString (), QStringLiteral ("HELLO"));
    QVERIFY (deliverRadioRequest (radioB, stationA, 3300, &plan));
    QCOMPARE (plan.value ("kind").toString (), QStringLiteral ("HELLO_ACK"));

    quint16 const sessionId = stationA.activeSessionId ();
    QVERIFY (sessionId != 0u);
    QCOMPARE (stationA.sessionInfo (sessionId).value ("stateName").toString (),
              QStringLiteral ("Connected"));

    stationA.setRadioTxArmed (true);
    QVERIFY (stationA.transmitPreparedRadioTxAudio (
        sessionId, QStringLiteral ("SESSION FIRST"), 4400));
    QVector<float> dataSamples;
    QVariantMap dataPlan;
    QVERIFY (takeRadioRequest (radioA, &dataSamples, &dataPlan, nullptr, 25000));
    QCOMPARE (dataPlan.value ("kind").toString (), QStringLiteral ("CHAT"));
    QCOMPARE (dataPlan.value ("profileName").toString (),
              QStringLiteral ("W2300"));
    stationA.notifyRadioTxFinished ();

    stationA.setRadioTxArmed (true);
    QVERIFY (stationA.transmitBroadcastRadio (
        QStringLiteral ("BCAST AFTER ACK"), 4500));
    QCOMPARE (radioA.size (), 0);

    QVERIFY (ingestWideSamples (stationB, dataSamples, QString {}, 5500));
    QVERIFY (deliverRadioRequest (radioB, stationA, 6600, &plan));
    QCOMPARE (plan.value ("kind").toString (), QStringLiteral ("ACK"));
    stationB.notifyRadioTxFinished ();

    QTRY_VERIFY_WITH_TIMEOUT (radioA.size () >= 1, 25000);
    QList<QVariant> const broadcastRequest = radioA.takeFirst ();
    QVariantMap const broadcastPlan = broadcastRequest[2].toMap ();
    QCOMPARE (broadcastPlan.value ("kind").toString (),
              QStringLiteral ("BCAST"));
    QVERIFY (broadcastPlan.value ("sessionDeferred").toBool ());
    QVERIFY (broadcastPlan.value ("queued").toBool ());
  }

  void twoAdaptersRoundTripApplicationPayloadsAudio ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter stationA;
    FT2LinkQmlAdapter stationB;
    stationA.setLocalStation ("TESTA", "JN70", "Lab A");
    stationB.setLocalStation ("TESTB", "FN42", "Lab B");
    stationA.setLocalCapabilities (true, true, true, true, 2, 0);
    stationB.setLocalCapabilities (true, true, true, true, 2, 0);
    auto legacy = stationB.m_model.localCapabilities ();
    legacy.supportsAdaptiveBurst = false;
    stationB.m_model.setLocalCapabilities (legacy);

    QVERIFY (stationA.observeStation (
        "TESTB", "FN42", "Lab B", true, true, true, true, true, 2, 0, 1000));

    QSignalSpy radioA {&stationA, &FT2LinkQmlAdapter::radioTxAudioRequested};
    QSignalSpy radioB {&stationB, &FT2LinkQmlAdapter::radioTxAudioRequested};

    QVariantMap plan;
    stationA.setRadioTxArmed (true);
    QVERIFY (stationA.startSessionRadioHandshake ("TESTB", 1100));
    QVERIFY (deliverRadioRequest (radioA, stationB, 2200, &plan));
    stationA.notifyRadioTxFinished ();
    QCOMPARE (plan.value ("kind").toString (), QStringLiteral ("HELLO"));
    QCOMPARE (plan.value ("profileName").toString (), QStringLiteral ("NARROW"));

    QVERIFY (deliverRadioRequest (radioB, stationA, 3300, &plan));
    stationB.notifyRadioTxFinished ();
    QCOMPARE (plan.value ("kind").toString (), QStringLiteral ("HELLO_ACK"));
    QCOMPARE (plan.value ("profileName").toString (), QStringLiteral ("NARROW"));

    quint16 const sessionId = stationA.activeSessionId ();
    QVERIFY (sessionId != 0u);
    QCOMPARE (stationA.sessionInfo (sessionId).value ("stateName").toString (),
              QStringLiteral ("Connected"));
    QCOMPARE (stationB.sessionInfo (sessionId).value ("stateName").toString (),
              QStringLiteral ("Connected"));
    QCOMPARE (stationA.sessionInfo (sessionId).value ("profileName").toString (),
              QStringLiteral ("W2300"));

    QVariantMap ackPlan;

    QString const chatText = QStringLiteral ("CHAT LAB OK");
    stationA.setRadioTxArmed (true);
    QVERIFY (stationA.transmitPreparedRadioTxAudio (
        sessionId, chatText, 8000));
    QVERIFY (deliverRadioRequest (radioA, stationB, 9000, &plan));
    stationA.notifyRadioTxFinished ();
    QCOMPARE (plan.value ("profileName").toString (), QStringLiteral ("W2300"));
    QCOMPARE (plan.value ("audioCarrierHz").toString (),
              QStringLiteral ("600,1200,1800,2400"));
    QVERIFY (containsMessage (
        stationB, sessionId, QStringLiteral ("Incoming"), chatText));
    QVERIFY (containsChatLog (stationB,
                              sessionId,
                              QStringLiteral ("Incoming"),
                              chatText,
                              QStringLiteral ("Received")));
    QVERIFY (deliverRadioRequest (radioB, stationA, 10000, &ackPlan));
    stationB.notifyRadioTxFinished ();
    QCOMPARE (ackPlan.value ("kind").toString (), QStringLiteral ("ACK"));
    QCOMPARE (ackPlan.value ("profileName").toString (),
              QStringLiteral ("W2300"));
    QVERIFY (containsMessage (stationA,
                              sessionId,
                              QStringLiteral ("Outgoing"),
                              chatText,
                              QStringLiteral ("Delivered")));
    QVERIFY (containsChatLog (stationA,
                              sessionId,
                              QStringLiteral ("Outgoing"),
                              chatText,
                              QStringLiteral ("Delivered")));

    stationA.setRadioTxArmed (true);
    QVERIFY (stationA.transmitMailboxRadioTyped (
        sessionId,
        QStringLiteral ("TESTB"),
        QStringLiteral ("LabMail"),
        QStringLiteral ("Mail OK"),
        true,
        true,
        15000));
    QVERIFY (deliverRadioRequest (radioA, stationB, 16000, &plan));
    stationA.notifyRadioTxFinished ();
    QVERIFY (plan.value ("mailbox").toBool ());
    QCOMPARE (plan.value ("profileName").toString (), QStringLiteral ("W2300"));
    QVariantMap mail = findRecord (
        stationB.mailbox (),
        QStringLiteral ("subject"),
        QStringLiteral ("LabMail"));
    QVERIFY (!mail.isEmpty ());
    QCOMPARE (mail.value ("direction").toString (), QStringLiteral ("Incoming"));
    QCOMPARE (mail.value ("fromCall").toString (), QStringLiteral ("TESTA"));
    QCOMPARE (mail.value ("toCall").toString (), QStringLiteral ("TESTB"));
    QCOMPARE (mail.value ("body").toString (), QStringLiteral ("Mail OK"));
    QVERIFY (mail.value ("urgent").toBool ());
    QVERIFY (mail.value ("emcomm").toBool ());
    QVERIFY (deliverRadioRequest (radioB, stationA, 17000, &ackPlan));
    stationB.notifyRadioTxFinished ();
    QCOMPARE (ackPlan.value ("kind").toString (), QStringLiteral ("ACK"));
    mail = findRecord (
        stationA.mailbox (),
        QStringLiteral ("subject"),
        QStringLiteral ("LabMail"));
    QVERIFY (!mail.isEmpty ());
    QCOMPARE (mail.value ("state").toString (), QStringLiteral ("Delivered"));

    QVariantMap fields;
    fields.insert (QStringLiteral ("to"), QStringLiteral ("TESTB"));
    fields.insert (QStringLiteral ("message"), QStringLiteral ("Form OK"));
    stationA.setRadioTxArmed (true);
    QVERIFY (stationA.transmitFormRadio (
        sessionId,
        QStringLiteral ("TESTB"),
        QStringLiteral ("ICS213"),
        fields,
        18500));
    QVERIFY (deliverRadioRequest (radioA, stationB, 19000, &plan));
    stationA.notifyRadioTxFinished ();
    QVERIFY (plan.value ("form").toBool ());
    QCOMPARE (plan.value ("profileName").toString (), QStringLiteral ("W2300"));
    QVariantMap form = findRecord (
        stationB.forms (),
        QStringLiteral ("formType"),
        QStringLiteral ("ICS213"));
    QVERIFY (!form.isEmpty ());
    QCOMPARE (form.value ("direction").toString (), QStringLiteral ("Incoming"));
    QCOMPARE (form.value ("fields").toMap ().value (
                  QStringLiteral ("message")).toString (),
              QStringLiteral ("Form OK"));
    QVERIFY (deliverRadioRequest (radioB, stationA, 20000, &ackPlan));
    stationB.notifyRadioTxFinished ();
    QCOMPARE (ackPlan.value ("kind").toString (), QStringLiteral ("ACK"));
    form = findRecord (
        stationA.forms (),
        QStringLiteral ("formType"),
        QStringLiteral ("ICS213"));
    QVERIFY (!form.isEmpty ());
    QCOMPARE (form.value ("state").toString (), QStringLiteral ("Delivered"));

    stationA.setRadioTxArmed (true);
    QVERIFY (stationA.transmitFileRadio (
        sessionId,
        QStringLiteral ("TESTB"),
        QStringLiteral ("lab.txt"),
        QStringLiteral ("file ok"),
        29000));
    QVector<float> fileSamples;
    QVERIFY (takeRadioRequest (radioA, &fileSamples, &plan, nullptr, 10000));
    stationA.notifyRadioTxFinished ();
    QVERIFY (ingestWideSamples (stationB, fileSamples, QString {}, 30000));
    QVERIFY (plan.value ("file").toBool ());
    QCOMPARE (plan.value ("profileName").toString (), QStringLiteral ("W2300"));
    QVariantMap file = findRecord (
        stationB.fileTransfers (),
        QStringLiteral ("fileName"),
        QStringLiteral ("lab.txt"));
    QVERIFY (!file.isEmpty ());
    QCOMPARE (file.value ("direction").toString (), QStringLiteral ("Incoming"));
    QCOMPARE (file.value ("content").toString (), QStringLiteral ("file ok"));
    QVERIFY (!stationB.receivedFiles ().isEmpty ());
    QVERIFY (deliverRadioRequest (radioB, stationA, 31000, &ackPlan));
    stationB.notifyRadioTxFinished ();
    QCOMPARE (ackPlan.value ("kind").toString (), QStringLiteral ("ACK"));
    QVERIFY (ackPlan.value ("ackRepeatCount").toInt () > 1);
    file = findRecord (
        stationA.fileTransfers (),
        QStringLiteral ("fileName"),
        QStringLiteral ("lab.txt"));
    QVERIFY (!file.isEmpty ());
    QCOMPARE (file.value ("state").toString (), QStringLiteral ("Delivered"));

    QVERIFY (ingestWideSamples (stationB, fileSamples, QString {}, 90000));
    QTRY_VERIFY_WITH_TIMEOUT (radioB.size () >= 1, 10000);
    QVERIFY (takeRadioRequest (radioB, nullptr, &ackPlan, nullptr, 10000));
    stationB.notifyRadioTxFinished ();
    QCOMPARE (ackPlan.value ("kind").toString (), QStringLiteral ("ACK"));
    QVERIFY (ackPlan.value ("ackRepeatCount").toInt () > 1);
    QCOMPARE (countRecords (stationB.fileTransfers (),
                            QStringLiteral ("fileName"),
                            QStringLiteral ("lab.txt")),
              1);

    stationA.setRadioTxArmed (true);
    QVERIFY (stationA.transmitBulletinRadio (
        sessionId,
        QStringLiteral ("NET"),
        QStringLiteral ("LabBBS"),
        QStringLiteral ("BBS OK"),
        93000));
    QVERIFY (deliverRadioRequest (radioA, stationB, 94000, &plan));
    stationA.notifyRadioTxFinished ();
    QVERIFY (plan.value ("bulletin").toBool ());
    QCOMPARE (plan.value ("profileName").toString (), QStringLiteral ("W2300"));
    QVariantMap bulletin = findRecord (
        stationB.bulletins (),
        QStringLiteral ("title"),
        QStringLiteral ("LabBBS"));
    QVERIFY (!bulletin.isEmpty ());
    QCOMPARE (bulletin.value ("direction").toString (),
              QStringLiteral ("Incoming"));
    QCOMPARE (bulletin.value ("group").toString (), QStringLiteral ("NET"));
    QCOMPARE (bulletin.value ("body").toString (), QStringLiteral ("BBS OK"));
    QVERIFY (deliverRadioRequest (radioB, stationA, 100000, &ackPlan));
    stationB.notifyRadioTxFinished ();
    QCOMPARE (ackPlan.value ("kind").toString (), QStringLiteral ("ACK"));
    bulletin = findRecord (
        stationA.bulletins (),
        QStringLiteral ("title"),
        QStringLiteral ("LabBBS"));
    QVERIFY (!bulletin.isEmpty ());
    QCOMPARE (bulletin.value ("state").toString (),
              QStringLiteral ("Delivered"));
    radioA.clear ();

    stationA.setRadioTxArmed (true);
    QVERIFY (stationA.transmitBroadcastRadio (
        QStringLiteral ("LAB BCAST"), 112000));
    QVERIFY (deliverRadioRequest (radioA, stationB, 113000, &plan));
    stationA.notifyRadioTxFinished ();
    QCOMPARE (plan.value ("kind").toString (), QStringLiteral ("BCAST"));
    QCOMPARE (plan.value ("profileName").toString (),
              QStringLiteral ("NARROW"));
    QVariantMap broadcast = findRecord (
        stationB.broadcasts (),
        QStringLiteral ("text"),
        QStringLiteral ("LAB BCAST"));
    QVERIFY (!broadcast.isEmpty ());
    QCOMPARE (broadcast.value ("source").toString (), QStringLiteral ("RX"));

    stationA.setRadioTxArmed (true);
    QVERIFY (stationA.transmitPingRadio (QStringLiteral ("TESTB"), 126000));
    QVERIFY (deliverRadioRequest (radioA, stationB, 127000, &plan, 25000));
    stationA.notifyRadioTxFinished ();
    QCOMPARE (plan.value ("kind").toString (), QStringLiteral ("PING"));
    QCOMPARE (plan.value ("profileName").toString (),
              QStringLiteral ("NARROW"));
    QVERIFY (deliverRadioRequest (radioB, stationA, 139000, &ackPlan, 25000));
    stationB.notifyRadioTxFinished ();
    QCOMPARE (ackPlan.value ("kind").toString (), QStringLiteral ("PING_ACK"));
    QVariantMap pingReply = findRecord (
        stationA.pingLog (),
        QStringLiteral ("state"),
        QStringLiteral ("Reply"));
    QVERIFY (!pingReply.isEmpty ());
    QCOMPARE (pingReply.value ("remoteCall").toString (),
              QStringLiteral ("TESTB"));
    QVERIFY (pingReply.value ("rttMs").toULongLong () > 0ull);
  }

  void rfLabGeneratesAndReplaysReferenceWavs ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());

    FT2LinkQmlAdapter adapter;
    QVariantMap const report = adapter.runRfLabSelfTest (dir.path ());
    QVERIFY2 (report.value ("ok").toBool (),
              qPrintable (QJsonDocument::fromVariant (report).toJson (
                  QJsonDocument::Compact)));
    QCOMPARE (report.value ("passed").toInt (), 3);
    QCOMPARE (report.value ("total").toInt (), 3);

    QVariantList const cases = report.value ("cases").toList ();
    QCOMPARE (cases.size (), 3);
    for (QVariant const& value : cases)
      {
        QVariantMap const one = value.toMap ();
        QVERIFY2 (one.value ("ok").toBool (),
                  qPrintable (QJsonDocument::fromVariant (one).toJson (
                      QJsonDocument::Compact)));
        QString const path = one.value ("path").toString ();
        QVERIFY2 (QFile::exists (path), qPrintable (path));
        QVariantMap const replay = one.value ("replay").toMap ();
        QVERIFY (replay.value ("decodedCount").toInt () >= 1);
      }
  }

  void rfLabAppliesMildChannelImpairments ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());

    FT2LinkQmlAdapter adapter;
    QVariantMap options;
    options.insert (QStringLiteral ("frameType"), QStringLiteral ("DATA"));
    options.insert (QStringLiteral ("sampleRate"), 48000);
    options.insert (QStringLiteral ("snrDb"), 30.0);
    options.insert (QStringLiteral ("frequencyOffsetHz"), 2.0);
    options.insert (QStringLiteral ("driftHz"), 1.0);
    options.insert (QStringLiteral ("fadeDepthDb"), 3.0);
    options.insert (QStringLiteral ("fadeHz"), 0.20);
    options.insert (QStringLiteral ("clipLevel"), 0.97);
    options.insert (QStringLiteral ("filter"), QStringLiteral ("WIDE"));
    options.insert (QStringLiteral ("burstDelayMs"), 250);
    options.insert (QStringLiteral ("sampleRatePpm"), 20.0);

    QString const path = dir.filePath (QStringLiteral ("mild-w2300.wav"));
    QVariantMap const generated = adapter.generateRfLabWav (
        path,
        QStringLiteral ("W2300"),
        QStringLiteral ("RFLAB MILD CHANNEL"),
        options);
    QVERIFY2 (generated.value ("ok").toBool (),
              qPrintable (QJsonDocument::fromVariant (generated).toJson (
                  QJsonDocument::Compact)));

    QVariantMap const channel = generated.value ("channel").toMap ();
    QCOMPARE (channel.value ("snrDb").toDouble (), 30.0);
    QCOMPARE (channel.value ("frequencyOffsetHz").toDouble (), 2.0);
    QCOMPARE (channel.value ("driftHz").toDouble (), 1.0);
    QCOMPARE (channel.value ("fadeDepthDb").toDouble (), 3.0);
    QCOMPARE (channel.value ("clipLevel").toDouble (), 0.97);
    QCOMPARE (channel.value ("sampleRatePpm").toDouble (), 20.0);
    QCOMPARE (channel.value ("filter").toString (), QStringLiteral ("WIDE"));

    QVariantMap const replay = adapter.replayRfLabWav (path);
    QVERIFY2 (replay.value ("ok").toBool (),
              qPrintable (QJsonDocument::fromVariant (replay).toJson (
                  QJsonDocument::Compact)));
    QVERIFY2 (replay.value ("decodedCount").toInt () >= 1,
              qPrintable (QJsonDocument::fromVariant (replay).toJson (
                  QJsonDocument::Compact)));
  }

  void rfLabGeneratesAndReplaysWeakW2300 ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());

    FT2LinkQmlAdapter adapter;
    QVariantMap options;
    options.insert (QStringLiteral ("frameType"), QStringLiteral ("DATA"));
    options.insert (QStringLiteral ("sampleRate"), 48000);
    options.insert (QStringLiteral ("w2300RateMode"), 2);
    options.insert (QStringLiteral ("snrDb"), 6.0);

    QString const path = dir.filePath (QStringLiteral ("weak-w2300.wav"));
    QVariantMap const generated = adapter.generateRfLabWav (
        path,
        QStringLiteral ("W2300"),
        QStringLiteral ("RFLAB WEAK W2300"),
        options);
    QVERIFY2 (generated.value ("ok").toBool (),
              qPrintable (QJsonDocument::fromVariant (generated).toJson (
                  QJsonDocument::Compact)));

    QVariantMap const replay = adapter.replayRfLabWav (path);
    QVERIFY2 (replay.value ("ok").toBool (),
              qPrintable (QJsonDocument::fromVariant (replay).toJson (
                  QJsonDocument::Compact)));
    QCOMPARE (replay.value ("decodedCount").toInt (), 1);
    QVariantList const frames = replay.value ("frames").toList ();
    QVERIFY (!frames.isEmpty ());
    QVariantMap const metrics = frames.first ().toMap ().value ("metrics").toMap ();
    QCOMPARE (metrics.value ("rateMode").toString (), QStringLiteral ("WEAK"));
  }

  void rfLabGeneratesAndReplaysUltraMinus3DbW2300 ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());

    FT2LinkQmlAdapter adapter;
    QVariantMap options;
    options.insert (QStringLiteral ("frameType"), QStringLiteral ("DATA"));
    options.insert (QStringLiteral ("sampleRate"), 48000);
    options.insert (QStringLiteral ("w2300RateMode"), 4);
    options.insert (QStringLiteral ("snrDb"), -3.0);

    QString const path = dir.filePath (QStringLiteral ("ultra-minus3-w2300.wav"));
    QVariantMap const generated = adapter.generateRfLabWav (
        path,
        QStringLiteral ("W2300"),
        QStringLiteral ("RFLAB ULTRA MINUS THREE DB"),
        options);
    QVERIFY2 (generated.value ("ok").toBool (),
              qPrintable (QJsonDocument::fromVariant (generated).toJson (
                  QJsonDocument::Compact)));

    QVariantMap const replay = adapter.replayRfLabWav (path);
    QVERIFY2 (replay.value ("ok").toBool (),
              qPrintable (QJsonDocument::fromVariant (replay).toJson (
                  QJsonDocument::Compact)));
    QVERIFY2 (replay.value ("decodedCount").toInt () >= 1,
              qPrintable (QJsonDocument::fromVariant (replay).toJson (
                  QJsonDocument::Compact)));
    QVariantList const frames = replay.value ("frames").toList ();
    QVERIFY (!frames.isEmpty ());
    QVariantMap const metrics = frames.first ().toMap ().value ("metrics").toMap ();
    QCOMPARE (metrics.value ("rateMode").toString (), QStringLiteral ("ULTRA"));
  }

  void rfLabChannelSweepCanRunQuickSubset ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());

    FT2LinkQmlAdapter adapter;
    QVariantMap options;
    options.insert (QStringLiteral ("profiles"), QStringLiteral ("W2300"));
    options.insert (QStringLiteral ("maxCases"), 3);

    QVariantMap const report = adapter.runRfLabChannelSweep (dir.path (), options);
    QVERIFY2 (report.value ("ok").toBool (),
              qPrintable (QJsonDocument::fromVariant (report).toJson (
                  QJsonDocument::Compact)));
    QCOMPARE (report.value ("total").toInt (), 3);
    QCOMPARE (report.value ("generationFailed").toInt (), 0);
    QVERIFY2 (report.value ("allDecoded").toBool (),
              qPrintable (QJsonDocument::fromVariant (report).toJson (
                  QJsonDocument::Compact)));
  }

  void nonTerminalDataWindowQueuesSelectiveAckAsynchronously ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter receiver;
    receiver.setLocalStation ("IU8LMC", "JN70", "Salvo");
    quint16 const sessionId =
        connectWideSession (receiver, "TESTB", "JN71", 1000u);
    QVERIFY (sessionId != 0u);

    std::vector<std::uint8_t> payload (1400u, 0x46u);
    decodium::ft2link::OutboundTransfer tx {
      decodium::ft2link::Profile::Wide2300, sessionId, payload
    };
    tx.setWindowSize (4u);
    std::vector<decodium::ft2link::Frame> const frames =
        tx.framesToSend (2000u);
    QCOMPARE (frames.size (), static_cast<std::size_t> (4u));

    QSignalSpy radioSpy {
      &receiver, &FT2LinkQmlAdapter::radioTxAudioRequested
    };
    QVERIFY (receiver.ingestRadioFrameBytes (
        frameBytes (frames[0]), "TESTB", 2100u, true));
    QVERIFY (receiver.ingestRadioFrameBytes (
        frameBytes (frames[2]), "TESTB", 2200u, true));
    QVERIFY (receiver.ingestRadioFrameBytes (
        frameBytes (frames[3]), "TESTB", 2300u, true));
    QCOMPARE (radioSpy.size (), 0);

    QTRY_VERIFY_WITH_TIMEOUT (radioSpy.size () >= 1, 1500);
    QVariantMap const plan = radioSpy.takeFirst ()[2].toMap ();
    QCOMPARE (plan.value ("kind").toString (), QStringLiteral ("ACK"));
    QCOMPARE (plan.value ("ackBase").toUInt (), 1u);
    QCOMPARE (plan.value ("ackBitmap").toUInt (), 0x0006u);
    receiver.notifyRadioTxFinished ();
  }

  void partialAckQueuesSelectiveRetryAndNextFramesImmediately ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter sender;
    sender.setLocalStation ("TESTA", "JN70", "Salvo");
    quint16 const sessionId =
        connectWideSession (sender, "TESTB", "JN71", 1000u);
    QVERIFY (sessionId != 0u);

    QSignalSpy radioSpy {&sender, &FT2LinkQmlAdapter::radioTxAudioRequested};
    sender.setRadioTxArmed (true);
    QVERIFY (sender.transmitFileRadio (
        sessionId,
        QStringLiteral ("TESTB"),
        QStringLiteral ("window.txt"),
        QString (1800, QLatin1Char ('F')),
        2000u));
    QCOMPARE (radioSpy.size (), 1);
    QVariantMap const firstPlan = radioSpy.takeFirst ()[2].toMap ();
    QCOMPARE (firstPlan.value ("arqSequences").toString (),
              QStringLiteral ("0,1,2,3"));
    sender.notifyRadioTxFinished ();

    decodium::ft2link::Frame const ack =
        decodium::ft2link::makeAckFrame (
            decodium::ft2link::Profile::Wide2300,
            sessionId,
            1u,
            0x0006u);
    QVERIFY (sender.ingestRadioFrameBytes (
        frameBytes (ack), "TESTB", 3000u, false));
    QCOMPARE (radioSpy.size (), 1);

    QVariantMap const nextPlan = radioSpy.takeFirst ()[2].toMap ();
    QVERIFY (nextPlan.value ("arqWindowAdvance").toBool ());
    QVERIFY (nextPlan.value ("selectiveRetry").toBool ());
    QCOMPARE (nextPlan.value ("arqSequences").toString (),
              QStringLiteral ("1,4,5,6"));
    QCOMPARE (nextPlan.value ("w2300RateModeName").toString (),
              QStringLiteral ("ROBUST"));
    sender.notifyRadioTxFinished ();
  }

  void multiWindowFileCompletesThroughAudioArqLoopback ()
  {
    qRegisterMetaType<QVector<float>> ("QVector<float>");

    FT2LinkQmlAdapter sender;
    FT2LinkQmlAdapter receiver;
    sender.setLocalStation ("TESTA", "JN70", "Salvo");
    receiver.setLocalStation ("TESTB", "JN71", "Martino");
    quint16 const senderSession =
        connectWideSession (sender, "TESTB", "JN71", 1000u);
    quint16 const receiverSession =
        connectWideSession (receiver, "TESTA", "JN70", 1000u);
    QVERIFY (senderSession != 0u);
    QCOMPARE (receiverSession, senderSession);

    QSignalSpy senderRadio {
      &sender, &FT2LinkQmlAdapter::radioTxAudioRequested
    };
    QSignalSpy receiverRadio {
      &receiver, &FT2LinkQmlAdapter::radioTxAudioRequested
    };
    QString const content (1800, QLatin1Char ('L'));
    sender.setRadioTxArmed (true);
    QVERIFY (sender.transmitFileRadio (
        senderSession,
        QStringLiteral ("TESTB"),
        QStringLiteral ("multi-window.txt"),
        content,
        2000u));

    bool delivered = false;
    for (int window = 0; window < 8 && !delivered; ++window)
      {
        QVector<float> dataSamples;
        QVariantMap dataPlan;
        QVERIFY2 (takeRadioRequest (
                      senderRadio, &dataSamples, &dataPlan, nullptr, 5000),
                  "missing next ARQ data window");
        sender.notifyRadioTxFinished ();
        QVERIFY (ingestWideSamples (
            receiver, dataSamples, QStringLiteral ("TESTA"),
            3000u + static_cast<quint64> (window) * 2000u));

        QVector<float> ackSamples;
        QVariantMap ackPlan;
        QVERIFY2 (takeRadioRequest (
                      receiverRadio, &ackSamples, &ackPlan, nullptr, 5000),
                  "missing asynchronous window ACK");
        QCOMPARE (ackPlan.value ("kind").toString (), QStringLiteral ("ACK"));
        receiver.notifyRadioTxFinished ();
        QVERIFY (ingestWideSamples (
            sender, ackSamples, QStringLiteral ("TESTB"),
            4000u + static_cast<quint64> (window) * 2000u));

        QVariantMap const outgoing = findRecord (
            sender.fileTransfers (),
            QStringLiteral ("fileName"),
            QStringLiteral ("multi-window.txt"));
        delivered = outgoing.value ("state").toString ()
            == QStringLiteral ("Delivered");
      }

    QVERIFY (delivered);
    QVariantMap const incoming = findRecord (
        receiver.fileTransfers (),
        QStringLiteral ("fileName"),
        QStringLiteral ("multi-window.txt"));
    QVERIFY (!incoming.isEmpty ());
    QCOMPARE (incoming.value ("state").toString (),
              QStringLiteral ("Received"));
    QCOMPARE (incoming.value ("content").toString (), content);
    QCOMPARE (senderRadio.size (), 0);
  }
};

QTEST_MAIN (TestFt2LinkQmlAdapter)

#include "test_ft2link_qml_adapter.moc"
