#include "Transceiver/TCITransceiver.hpp"
#include "Detector/LegacyAudioTail.hpp"

#include <QRegularExpression>
#include <QLocale>
#include <QThread>
#include <QQueue>
#include <cstdlib>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <limits>
#include <qmath.h>

#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
#include <QRandomGenerator>
#endif

#include <QString>
#include "widgets/itoneAndicw.h"
#include "widgets/FoxWaveGuard.hpp"
#include "Network/NetworkServerLookup.hpp"
#include "PrecisionTime.hpp"
#include "moc_TCITransceiver.cpp"

#include <QStandardPaths>
#include <QDir>
#include <QDebug>
#include <QDateTime>
#include <QTimer>
#include <QReadLocker>

namespace
{
  char const * const TCI_transceiver_1_name {"TCI Client RX1"};
  char const * const TCI_transceiver_2_name {"TCI Client RX2"};

  QString map_mode (Transceiver::MODE mode)
  {
    switch (mode)
      {
      case Transceiver::AM: return "am";
      case Transceiver::CW: return "cw";
//      case Transceiver::CW_R: return "CW-R";
      case Transceiver::USB: return "usb";
      case Transceiver::LSB: return "lsb";
      case Transceiver::FSK: return "fsk";
      case Transceiver::FSK_R: return "fsk-r";
      case Transceiver::DIG_L: return "digl";
      case Transceiver::DIG_U: return "digu";
      case Transceiver::FM: return "wfm";
      case Transceiver::DIG_FM:
        return "nfm";
      default: break;
      }
    return "";
  }
  static const QString SmTZ(";");
  static const QString SmDP(":");
  static const QString SmCM(",");
  static const QString SmTrue("true");
  static const QString SmFalse("false");
  static constexpr bool kVerboseTciConsoleTrace = false;

#define TCI_VERBOSE_PRINTF(...) do { if (kVerboseTciConsoleTrace) std::printf(__VA_ARGS__); } while (false)

  QString tci_unescape (QString const& input)
  {
    QString out;
    out.reserve (input.size ());
    bool escaped = false;
    for (auto const ch : input)
      {
        if (escaped)
          {
            out.append (ch);
            escaped = false;
            continue;
          }
        if (ch == QChar {'\\'})
          {
            escaped = true;
            continue;
          }
        out.append (ch);
      }
    if (escaped)
      {
        out.append (QChar {'\\'});
      }
    return out;
  }

  QStringList tci_split_escaped (QString const& input, QChar delimiter, Qt::SplitBehavior behavior)
  {
    QStringList out;
    QString current;
    current.reserve (input.size ());
    bool escaped = false;
    for (auto const ch : input)
      {
        if (escaped)
          {
            current.append (ch);
            escaped = false;
            continue;
          }
        if (ch == QChar {'\\'})
          {
            escaped = true;
            continue;
          }
        if (ch == delimiter)
          {
            if (behavior == Qt::KeepEmptyParts || !current.isEmpty ())
              {
                out << current;
              }
            current.clear ();
            continue;
          }
        current.append (ch);
      }
    if (escaped)
      {
        current.append (QChar {'\\'});
      }
    if (behavior == Qt::KeepEmptyParts || !current.isEmpty ())
      {
        out << current;
      }
    return out;
  }

  bool tci_split_command (QString const& command, QString * name, QString * args)
  {
    bool escaped = false;
    int sep = -1;
    for (int i = 0; i < command.size (); ++i)
      {
        auto const ch = command.at (i);
        if (escaped)
          {
            escaped = false;
            continue;
          }
        if (ch == QChar {'\\'})
          {
            escaped = true;
            continue;
          }
        if (ch == QChar {':'})
          {
            sep = i;
            break;
          }
      }

    if (sep < 0)
      {
        if (name) *name = command;
        if (args) *args = QString {};
        return !command.trimmed ().isEmpty ();
      }

    if (name) *name = command.left (sep);
    if (args) *args = command.mid (sep + 1);
    return true;
  }

  // Command maps
  static const QString CmdDevice("device");
  static const QString CmdReceiveOnly("receive_only");
  static const QString CmdTrxCount("trx_count");
  static const QString CmdChannelCount("channels_count");
  static const QString CmdVfoLimits("vfo_limits");
  static const QString CmdIfLimits("if_limits");
  static const QString CmdModeList("modulations_list");
  static const QString CmdMode("modulation");
  static const QString CmdReady("ready");
  static const QString CmdStop("stop");
  static const QString CmdStart("start");
  static const QString CmdPreamp("preamp");
  static const QString CmdDds("dds");
  static const QString CmdIf("if");
  static const QString CmdTrx("trx");
  static const QString CmdRxEnable("rx_enable");
  static const QString CmdTxEnable("tx_enable");
  static const QString CmdRxChannelEnable("rx_channel_enable");
  static const QString CmdRitEnable("rit_enable");
  static const QString CmdRitOffset("rit_offset");
  static const QString CmdXitEnable("xit_enable");
  static const QString CmdXitOffset("xit_offset");
  static const QString CmdSplitEnable("split_enable");
  static const QString CmdIqSR("iq_samplerate");
  static const QString CmdIqStart("iq_start");
  static const QString CmdIqStop("iq_stop");
  static const QString CmdCWSpeed("cw_macros_speed");
  static const QString CmdCWDelay("cw_macros_delay");
  static const QString CmdSpot("spot");
  static const QString CmdSpotDelete("spot_delete");
  static const QString CmdFilterBand("rx_filter_band");
  static const QString CmdVFO("vfo");
  static const QString CmdVersion("protocol"); //protocol:esdr,1.2;
  static const QString CmdTune("tune");
  static const QString CmdRxMute("rx_mute");
  static const QString CmdSmeter("rx_smeter");
  static const QString CmdPower("tx_power");
  static const QString CmdSWR("tx_swr");
  static const QString CmdECoderRX("ecoder_switch_rx");
  static const QString CmdECoderVFO("ecoder_switch_channel");
  static const QString CmdAudioSR("audio_samplerate");
  static const QString CmdAudioStart("audio_start");
  static const QString CmdAudioStop("audio_stop");
  static const QString CmdAudioStreamSampleType("audio_stream_sample_type");
  static const QString CmdAudioStreamChannels("audio_stream_channels");
  static const QString CmdAudioStreamSamples("audio_stream_samples");
  static const QString CmdTxStreamAudioBuffering("tx_stream_audio_buffering");
  static const QString CmdAppFocus("app_focus");
  static const QString CmdVolume("volume");
  static const QString CmdSqlEnable("sql_enable");
  static const QString CmdSqlLevel("sql_level");
  static const QString CmdDrive("drive");
  static const QString CmdTuneDrive("tune_drive");
  static const QString CmdMute("mute");
  static const QString CmdRxSensorsEnable("rx_sensors_enable");
  static const QString CmdTxSensorsEnable("tx_sensors_enable");
  static const QString CmdRxSensors("rx_sensors");
  static const QString CmdTxSensors("tx_sensors");
  static const QString CmdRxChannelSensors("rx_channel_sensors");
  static const QString CmdAgcMode("agc_mode");
  static const QString CmdAgcGain("agc_gain");
  static const QString CmdLock("lock");

  constexpr int kMaxKin = NTMAX * RX_SAMPLE_RATE;

  // 1.0.542 iu8lmc - ritmo del ripiego push e finestra di cortesia entro cui
  // si lascia comandare il server se manda TxChrono.
  constexpr int kTxPushIntervalMs = 40;
  constexpr qint64 kTxChronoGraceMs = 500;
  // margine di audio che si tiene in anticipo sul tempo reale, per coprire
  // il jitter del timer senza accumulare ritardo.
  constexpr qint64 kTxPushLeadUs = 120000;

  quint64 sample_size_for_format (quint32 format)
  {
    switch (format)
      {
      case SampleInt16: return 2;
      case SampleInt24: return 3;
      case SampleInt32:
      case SampleFloat32: return 4;
      default: return 0;
      }
  }

  quint32 stream_channels (Data_Stream const * stream)
  {
    return stream && stream->channels ? stream->channels : 2;
  }

  bool checked_payload_size (quint32 length, quint32 format, int available_bytes, quint64 * required_bytes)
  {
    if (available_bytes < 0)
      {
        return false;
      }
    auto const bytes_per_sample = sample_size_for_format (format);
    if (!bytes_per_sample)
      {
        return false;
      }
    quint64 req = static_cast<quint64> (length) * bytes_per_sample;
    if (req > static_cast<quint64> (available_bytes))
      {
        return false;
      }
    if (required_bytes)
      {
        *required_bytes = req;
      }
    return true;
  }

  quint32 supported_tx_sample_format (quint32 format)
  {
    switch (format)
      {
      case SampleInt16:
      case SampleInt24:
      case SampleInt32:
      case SampleFloat32:
        return format;
      default:
        return SampleFloat32;
      }
  }

  double unit_sample (float sample)
  {
    if (!std::isfinite (sample))
      {
        return 0.0;
      }
    return qBound (-1.0, static_cast<double> (sample), 1.0);
  }

  qint64 scaled_pcm_sample (float sample, double scale)
  {
    return std::llround (unit_sample (sample) * scale);
  }

  void write_signed_le (char * out, qint64 value, int bytes)
  {
    quint64 const raw = static_cast<quint64> (value);
    for (int i = 0; i < bytes; ++i)
      {
        out[i] = static_cast<char> ((raw >> (8 * i)) & 0xffu);
      }
  }

  void pack_tci_tx_audio (float const * samples, quint32 sample_count, quint32 format, char * out)
  {
    switch (format)
      {
      case SampleInt16:
        for (quint32 i = 0; i < sample_count; ++i)
          {
            write_signed_le (out + i * 2,
                             qBound<qint64> (-32767LL, scaled_pcm_sample (samples[i], 32767.0), 32767LL),
                             2);
          }
        break;
      case SampleInt24:
        for (quint32 i = 0; i < sample_count; ++i)
          {
            write_signed_le (out + i * 3,
                             qBound<qint64> (-8388607LL, scaled_pcm_sample (samples[i], 8388607.0), 8388607LL),
                             3);
          }
        break;
      case SampleInt32:
        for (quint32 i = 0; i < sample_count; ++i)
          {
            write_signed_le (out + i * 4,
                             qBound<qint64> (-2147483647LL, scaled_pcm_sample (samples[i], 2147483647.0), 2147483647LL),
                             4);
          }
        break;
      case SampleFloat32:
      default:
        std::memcpy (out, samples, static_cast<size_t> (sample_count) * sizeof (float));
        break;
      }
  }

  bool parse_decimal_tenths (QString const& value, int * out)
  {
    if (!out)
      {
        return false;
      }
    bool ok = false;
    double const parsed = QLocale::c ().toDouble (value.trimmed (), &ok);
    double const scaled = parsed * 10.0;
    if (!ok
        || !std::isfinite (parsed)
        || !std::isfinite (scaled)
        || scaled < 0.0
        || scaled > static_cast<double> (std::numeric_limits<int>::max ()))
      {
        return false;
      }
    *out = qRound (scaled);
    return true;
  }

  QUrl make_tci_ws_url (QString const& server)
  {
    auto endpoint = server.trimmed ();
    QUrl url;
    if (endpoint.contains ("://"))
      {
        url = QUrl {endpoint};
      }
    else
      {
        url = QUrl {"ws://" + endpoint};
      }

    if (url.scheme () == "http")
      {
        url.setScheme ("ws");
      }
    else if (url.scheme () == "https")
      {
        url.setScheme ("wss");
      }
    else if (url.scheme ().isEmpty ())
      {
        url.setScheme ("ws");
      }

    if (url.host ().isEmpty ())
      {
        url.setHost ("localhost");
      }
    if (url.port () == -1)
      {
        url.setPort (url.scheme ().toLower () == "wss" ? 443 : 50001);
      }
    return url;
  }
}

class TciSocketWorker final : public QObject
{
  Q_OBJECT
public:
  explicit TciSocketWorker (QObject * parent = nullptr)
    : QObject {parent}
  {
  }

public slots:
  void openSocket (QUrl const& url)
  {
    if (!socket_)
      {
        socket_ = new QWebSocket {};
        socket_->setParent (this);
        connect (socket_, &QWebSocket::connected, this, &TciSocketWorker::connected);
        connect (socket_, &QWebSocket::disconnected, this, &TciSocketWorker::disconnected);
        connect (socket_, &QWebSocket::textMessageReceived, this, &TciSocketWorker::textFrame);
        connect (socket_, &QWebSocket::binaryMessageReceived, this, &TciSocketWorker::binaryFrame);
        connect (socket_, QOverload<QAbstractSocket::SocketError>::of (&QWebSocket::error),
                 this, [this] (QAbstractSocket::SocketError err) {
                   Q_EMIT socketError (static_cast<int> (err), socket_->errorString ());
                 });
      }
    socket_->open (url);
  }

  void closeSocket ()
  {
    if (socket_)
      {
        socket_->close (QWebSocketProtocol::CloseCodeNormal, QStringLiteral ("end"));
      }
  }

  void sendText (QString const& message)
  {
    if (socket_ && socket_->state () == QAbstractSocket::ConnectedState)
      {
        socket_->sendTextMessage (message);
      }
  }

  void sendBinary (QByteArray const& payload)
  {
    if (socket_ && socket_->state () == QAbstractSocket::ConnectedState)
      {
        socket_->sendBinaryMessage (payload);
      }
  }

signals:
  void connected ();
  void disconnected ();
  void textFrame (QString const& text);
  void binaryFrame (QByteArray const& data);
  void socketError (int err, QString const& message);

private:
  QWebSocket * socket_ {nullptr};
};

extern "C" {
  void   fil4_(qint16*, qint32*, qint16*, qint32*, short int*);
}
extern dec_data dec_data;

extern float gran();		// Noise generator (for tests only)

#define RAMP_INCREMENT 64  // MUST be an integral factor of 2^16

#if defined (WSJT_SOFT_KEYING)
# define SOFT_KEYING WSJT_SOFT_KEYING
#else
# define SOFT_KEYING 1
#endif

double constexpr TCITransceiver::m_twoPi;

void TCITransceiver::register_transceivers (logger_type *, TransceiverFactory::Transceivers * registry, unsigned id1, unsigned id2)
{
  (*registry)[TCI_transceiver_1_name] = TransceiverFactory::Capabilities {id1, TransceiverFactory::Capabilities::tci, true};
  (*registry)[TCI_transceiver_2_name] = TransceiverFactory::Capabilities {id2, TransceiverFactory::Capabilities::tci, true};
}

static constexpr quint32 AudioHeaderSize = 16u*sizeof(quint32);
static_assert(offsetof(Data_Stream, data) == AudioHeaderSize, "TCI stream header must be 64 bytes");

TCITransceiver::TCITransceiver (logger_type * logger, std::unique_ptr<TransceiverBase> wrapped,QString const& rignr,
                               QString const& address, bool use_for_ptt,
                               int poll_interval, QObject * parent)
  : PollingTransceiver {logger, poll_interval, parent}
  , wrapped_ {std::move (wrapped)}
  , rx_ {rignr}
  , server_ {address}
  , use_for_ptt_ {use_for_ptt}
  , errortable {tr("ConnectionRefused"),
                tr("RemoteHostClosed"),
                tr("HostNotFound"),
                tr("SocketAccess"),
                tr("SocketResource"),
                tr("SocketTimeout"),
                tr("DatagramTooLarge"),
                tr("Network"),
                tr("AddressInUse"),
                tr("SocketAddressNotAvailable"),
                tr("UnsupportedSocketOperation"),
                tr("UnfinishedSocketOperation"),
                tr("ProxyAuthenticationRequired"),
                tr("SslHandshakeFailed"),
                tr("ProxyConnectionRefused"),
                tr("ProxyConnectionClosed"),
                tr("ProxyConnectionTimeout"),
                tr("ProxyNotFound"),
                tr("ProxyProtocol"),
                tr("Operation"),
                tr("SslInternal"),
                tr("SslInvalidUserData"),
                tr("Temporary"),
                tr("UnknownSocket") }
  , error_ {""}
  , do_snr_ {(poll_interval & do__snr) == do__snr}
  , do_pwr_ {(poll_interval & do__pwr) == do__pwr}
  , rig_power_ {(poll_interval & rig__power) == rig__power}
  , rig_power_off_ {(poll_interval & rig__power_off) == rig__power_off}
  , tci_audio_ {(poll_interval & tci__audio) == tci__audio}
  , tci_timer1_ {nullptr}
  , tci_timer2_ {nullptr}
  , tci_timer3_ {nullptr}
  , tci_timer4_ {nullptr}
  , tci_timer5_ {nullptr}
  , tci_timer6_ {nullptr}
  , tci_timer7_ {nullptr}
  , tci_timer8_ {nullptr}
  , wavptr_ {nullptr}
  , m_downSampleFactor {4}
  , m_buffer ((m_downSampleFactor > 1) ?
              new short [max_buffer_size * m_downSampleFactor] : nullptr)
  , m_quickClose {false}
  , m_phi {0.0}
  , m_toneSpacing {0.0}
  , m_fSpread {0.0}
  , m_state {Idle}
  , m_tuning {false}
  , m_cwLevel {false}
  , m_j0 {-1}
  , m_toneFrequency0 {1500.0}
  , wav_file_ {QDir(QStandardPaths::writableLocation (QStandardPaths::AppLocalDataLocation)).absoluteFilePath ("tx.wav").toStdString()}
{
  m_samplesPerFFT = 6912 / 2;
  tci_Ready = false;
  trxA = 0;
  trxB = 0;
  cntIQ = 0;
  bIQ = false;
  inConnected = false;
  audioSampleRate = 48000u;
  audioStreamSamples_ = 2048u;
  audioStreamChannels_ = 2u;
  txChronoFrames_ = 0;
  txAudioFrames_ = 0;
  lastTxChronoLogMs_ = 0;
  mapCmd_[CmdDevice]       = Cmd_Device;
  mapCmd_[CmdReceiveOnly]  = Cmd_ReceiveOnly;
  mapCmd_[CmdTrxCount]     = Cmd_TrxCount;
  mapCmd_[CmdChannelCount] = Cmd_ChannelCount;
  mapCmd_[CmdVfoLimits]    = Cmd_VfoLimits;
  mapCmd_[CmdIfLimits]     = Cmd_IfLimits;
  mapCmd_[CmdModeList]     = Cmd_ModeList;
  mapCmd_[CmdMode]         = Cmd_Mode;
  mapCmd_[CmdReady]        = Cmd_Ready;
  mapCmd_[CmdStop]         = Cmd_Stop;
  mapCmd_[CmdStart]        = Cmd_Start;
  mapCmd_[CmdPreamp]       = Cmd_Preamp;
  mapCmd_[CmdDds]          = Cmd_Dds;
  mapCmd_[CmdIf]           = Cmd_If;
  mapCmd_[CmdTrx]          = Cmd_Trx;
  mapCmd_[CmdRxEnable]     = Cmd_RxEnable;
  mapCmd_[CmdTxEnable]     = Cmd_TxEnable;
  mapCmd_[CmdRxChannelEnable] = Cmd_RxChannelEnable;
  mapCmd_[CmdRitEnable]    = Cmd_RitEnable;
  mapCmd_[CmdRitOffset]    = Cmd_RitOffset;
  mapCmd_[CmdXitEnable]    = Cmd_XitEnable;
  mapCmd_[CmdXitOffset]    = Cmd_XitOffset;
  mapCmd_[CmdSplitEnable]  = Cmd_SplitEnable;
  mapCmd_[CmdIqSR]         = Cmd_IqSR;
  mapCmd_[CmdIqStart]      = Cmd_IqStart;
  mapCmd_[CmdIqStop]       = Cmd_IqStop;
  mapCmd_[CmdCWSpeed]      = Cmd_CWSpeed;
  mapCmd_[CmdCWDelay]      = Cmd_CWDelay;
  mapCmd_[CmdFilterBand]   = Cmd_FilterBand;
  mapCmd_[CmdVFO]          = Cmd_VFO;
  mapCmd_[CmdVersion]      = Cmd_Version;
  mapCmd_[CmdTune]         = Cmd_Tune;
  mapCmd_[CmdRxMute]       = Cmd_RxMute;
  mapCmd_[CmdSmeter]       = Cmd_Smeter;
  mapCmd_[CmdPower]        = Cmd_Power;
  mapCmd_[CmdSWR]          = Cmd_SWR;
  mapCmd_[CmdECoderRX]     = Cmd_ECoderRX;
  mapCmd_[CmdECoderVFO]    = Cmd_ECoderVFO;
  mapCmd_[CmdAudioSR]      = Cmd_AudioSR;
  mapCmd_[CmdAudioStart]   = Cmd_AudioStart;
  mapCmd_[CmdAudioStop]    = Cmd_AudioStop;
  mapCmd_[CmdAudioStreamSampleType] = Cmd_AudioStreamSampleType;
  mapCmd_[CmdAudioStreamChannels] = Cmd_AudioStreamChannels;
  mapCmd_[CmdAudioStreamSamples] = Cmd_AudioStreamSamples;
  mapCmd_[CmdTxStreamAudioBuffering] = Cmd_TxStreamAudioBuffering;
  mapCmd_[CmdAppFocus]     = Cmd_AppFocus;
  mapCmd_[CmdVolume]       = Cmd_Volume;
  mapCmd_[CmdSqlEnable]    = Cmd_SqlEnable;
  mapCmd_[CmdSqlLevel]     = Cmd_SqlLevel;
  mapCmd_[CmdDrive]        = Cmd_Drive;
  mapCmd_[CmdTuneDrive]    = Cmd_TuneDrive;
  mapCmd_[CmdMute]         = Cmd_Mute;
  mapCmd_[CmdRxSensorsEnable] = Cmd_RxSensorsEnable;
  mapCmd_[CmdTxSensorsEnable] = Cmd_TxSensorsEnable;
  mapCmd_[CmdRxSensors]    = Cmd_RxSensors;
  mapCmd_[CmdTxSensors]    = Cmd_TxSensors;
  mapCmd_[CmdRxChannelSensors] = Cmd_RxChannelSensors;
  mapCmd_[CmdAgcMode]      = Cmd_AgcMode;
  mapCmd_[CmdAgcGain]      = Cmd_AgcGain;
  mapCmd_[CmdLock]         = Cmd_Lock;
}

TCITransceiver::~TCITransceiver ()
{
  shutdown_socket_worker ();
}

void TCITransceiver::ensure_socket_worker ()
{
  if (socket_thread_ && socket_worker_)
    {
      return;
    }

  if (!parse_queue_timer_)
    {
      parse_queue_timer_ = new QTimer {this};
      parse_queue_timer_->setSingleShot (true);
      connect (parse_queue_timer_, &QTimer::timeout, this, &TCITransceiver::process_pending_tci_frames);
    }

  socket_thread_ = new QThread {this};
  socket_thread_->setObjectName (QStringLiteral ("TCIWebSocketThread"));
  auto * worker = new TciSocketWorker {};
  socket_worker_ = worker;
  worker->moveToThread (socket_thread_);
  connect (socket_thread_, &QThread::finished, worker, &QObject::deleteLater);

  connect (this, &TCITransceiver::request_socket_open, worker, &TciSocketWorker::openSocket, Qt::QueuedConnection);
  connect (this, &TCITransceiver::request_socket_close, worker, &TciSocketWorker::closeSocket, Qt::QueuedConnection);
  connect (this, &TCITransceiver::request_socket_send_text, worker, &TciSocketWorker::sendText, Qt::QueuedConnection);
  connect (this, &TCITransceiver::request_socket_send_binary, worker, &TciSocketWorker::sendBinary, Qt::QueuedConnection);

  connect (worker, &TciSocketWorker::connected, this, &TCITransceiver::onConnected, Qt::QueuedConnection);
  connect (worker, &TciSocketWorker::disconnected, this, &TCITransceiver::onDisconnected, Qt::QueuedConnection);
  connect (worker, &TciSocketWorker::textFrame, this, &TCITransceiver::onSocketTextFrame, Qt::QueuedConnection);
  connect (worker, &TciSocketWorker::binaryFrame, this, &TCITransceiver::onSocketBinaryFrame, Qt::QueuedConnection);
  connect (worker, &TciSocketWorker::socketError, this, [this] (int err, QString const& message) {
    auto const casted = static_cast<QAbstractSocket::SocketError> (err);
    onError (casted);
    if (!message.isEmpty ())
      {
        error_ = tr ("TCI websocket error: %1").arg (message);
      }
  }, Qt::QueuedConnection);

  socket_thread_->start ();
}

void TCITransceiver::shutdown_socket_worker ()
{
  if (socket_thread_)
    {
      if (socket_worker_)
        {
          Q_EMIT request_socket_close ();
        }
      socket_thread_->quit ();
      socket_thread_->wait (500);
      socket_worker_ = nullptr;
      socket_thread_->deleteLater ();
      socket_thread_ = nullptr;
    }
  pending_text_frames_.clear ();
  pending_binary_frames_.clear ();
}

void TCITransceiver::onConnected()
{
  inConnected = true;
  error_.clear ();
  if (reconnect_timer_) reconnect_timer_->stop ();
  if (ptt_off_pending_)
    {
      sendTextMessage (CmdTrx + SmDP + rx_ + SmCM + QStringLiteral ("false")
                       + (tci_audio_ ? SmCM + QStringLiteral ("tci") : QString {}) + SmTZ);
      ++ptt_off_retries_;
    }
  CAT_TRACE ("TCITransceiver entered TCI onConnected and inConnected==true\n");

  sendTextMessage (CmdIqStop + SmDP + QStringLiteral ("0") + SmTZ);
  sendTextMessage (CmdIqStop + SmDP + QStringLiteral ("1") + SmTZ);

  if (!cw_mode_active () && !busy_split_)
    {
      busy_split_ = true;
      const QString cmd = CmdSplitEnable + SmDP + rx_ + SmCM + "false" + SmTZ;
      sendTextMessage (cmd);
      arm_wait_timer (tci_timer5_, 500, "startup/split-off");
    }
  if (rig_power_ && !_power_)
    {
      rig_power (true);
      arm_wait_timer (tci_timer6_, 1000, "startup/power-on");
    }
}

void TCITransceiver::onDisconnected()
{
  inConnected = false;
  resetRxAudioBlock ();
  pending_binary_frames_.clear ();
  ptt_off_pending_ = ptt_off_pending_ || requested_PTT_;
  requested_PTT_ = false;
  PTT_ = false;
  tci_Ready = false;
  update_PTT (false);
  if (!stopping_ && reconnect_timer_ && !reconnect_timer_->isActive ())
    reconnect_timer_->start ();
  CAT_TRACE ("TCITransceiver entered TCI onDisonnected and inConnected==false\n");
}


void TCITransceiver::onError(QAbstractSocket::SocketError err)
{
  qDebug() << "WebInThread::onError";
  CAT_TRACE ("TCITransceiver entered TCI onError and ErrorNumber is " + QString::number(err) + '\n');
  auto const index = static_cast<int> (err);
  auto const error_name = (index >= 0 && index < errortable.size ())
      ? errortable.at (index)
      : tr ("UnknownSocket");
  error_ = tr ("TCI websocket error: %1").arg (error_name);
  if (!stopping_ && reconnect_timer_)
    {
      qWarning () << error_ << "- reconnecting TCI";
      error_.clear ();
      if (!reconnect_timer_->isActive ()) reconnect_timer_->start ();
    }
}

void TCITransceiver::onSocketTextFrame(QString const& text)
{
  static constexpr int kMaxQueuedTextFrames = 2048;
  if (pending_text_frames_.size () >= kMaxQueuedTextFrames)
    {
      pending_text_frames_.dequeue ();
    }
  pending_text_frames_.enqueue (text);
  if (parse_queue_timer_ && !parse_queue_timer_->isActive ())
    {
      parse_queue_timer_->start (0);
    }
}

void TCITransceiver::onSocketBinaryFrame(QByteArray const& data)
{
  static constexpr int kMaxQueuedBinaryFrames = 256;
  if (pending_binary_frames_.size () >= kMaxQueuedBinaryFrames)
    {
      m_bufferPos = 0;
      pending_binary_frames_.dequeue ();
    }
  pending_binary_frames_.enqueue (data);
  if (parse_queue_timer_ && !parse_queue_timer_->isActive ())
    {
      parse_queue_timer_->start (0);
    }
}

void TCITransceiver::process_pending_tci_frames()
{
  static constexpr int kTextBudgetPerTick = 64;
  static constexpr int kBinaryBudgetPerTick = 16;

  int text_budget = kTextBudgetPerTick;
  while (text_budget-- > 0 && !pending_text_frames_.isEmpty ())
    {
      onMessageReceived (pending_text_frames_.dequeue ());
    }

  int binary_budget = kBinaryBudgetPerTick;
  while (binary_budget-- > 0 && !pending_binary_frames_.isEmpty ())
    {
      onBinaryReceived (pending_binary_frames_.dequeue ());
    }

  if (( !pending_text_frames_.isEmpty () || !pending_binary_frames_.isEmpty ())
      && parse_queue_timer_)
    {
      parse_queue_timer_->start (0);
    }
}

int TCITransceiver::do_start ()
{
  stopping_ = false;
  if (!reconnect_timer_)
    {
      reconnect_timer_ = new QTimer {this};
      reconnect_timer_->setInterval (5000);
      connect (reconnect_timer_, &QTimer::timeout, this, [this] {
        if (!stopping_ && !inConnected)
          Q_EMIT request_socket_open (url_);
      });
    }
  // 1.0.326 B3: removed QThread::HighPriority - on Windows it preempts the main thread (audio watchdog restart)
  CAT_TRACE ("TCITransceiver entered TCI do_start and tci_Ready is " + QString::number(tci_Ready) + '\n');
  qDebug () << "qDebug says do_start tci_Ready is: " << tci_Ready;
  if (wrapped_) wrapped_->start (0);
  url_ = make_tci_ws_url (server_);
  ensure_socket_worker ();
  if (!tci_timer1_) {
    tci_timer1_ = new QTimer {this};
    tci_timer1_ -> setSingleShot(true);
    connect(this, &TCITransceiver::tci_done1, this, [this]() {
      if (tci_timer1_ && tci_timer1_->isActive()) tci_timer1_->stop();
    });
  }
  if (!tci_timer2_) {
    tci_timer2_ = new QTimer {this};
    tci_timer2_ -> setSingleShot(true);
    connect(this, &TCITransceiver::tci_done2, this, [this]() {
      busy_other_frequency_ = false;
      if (tci_timer2_ && tci_timer2_->isActive()) tci_timer2_->stop();
    });
    connect(tci_timer2_, &QTimer::timeout, this, [this]() { busy_other_frequency_ = false; });
  }
  if (!tci_timer3_) {
    tci_timer3_ = new QTimer {this};
    tci_timer3_ -> setSingleShot(true);
    connect(this, &TCITransceiver::tci_done3, this, [this]() {
      busy_PTT_ = false;
      if (tci_timer3_ && tci_timer3_->isActive()) tci_timer3_->stop();
    });
    connect(tci_timer3_, &QTimer::timeout, this, [this]() { busy_PTT_ = false; });
  }
  if (!tci_timer4_) {
    tci_timer4_ = new QTimer {this};
    tci_timer4_ -> setSingleShot(true);
    connect(this, &TCITransceiver::tci_done4, this, [this]() {
      busy_rx2_ = false;
      if (tci_timer4_ && tci_timer4_->isActive()) tci_timer4_->stop();
    });
    connect(tci_timer4_, &QTimer::timeout, this, [this]() { busy_rx2_ = false; });
  }
  if (!tci_timer5_) {
    tci_timer5_ = new QTimer {this};
    tci_timer5_ -> setSingleShot(true);
    connect(this, &TCITransceiver::tci_done5, this, [this]() {
      busy_split_ = false;
      if (tci_timer5_ && tci_timer5_->isActive()) tci_timer5_->stop();
    });
    connect(tci_timer5_, &QTimer::timeout, this, [this]() { busy_split_ = false; });
  }
  if (!tci_timer6_) {
    tci_timer6_ = new QTimer {this};
    tci_timer6_ -> setSingleShot(true);
    connect(this, &TCITransceiver::tci_done6, this, [this]() {
      if (tci_timer6_ && tci_timer6_->isActive()) tci_timer6_->stop();
    });
  }
  if (!tci_timer7_) {
      tci_timer7_ = new QTimer {this};
      tci_timer7_ -> setSingleShot(true);
      connect(this, &TCITransceiver::tci_done7, this, [this]() {
        busy_rx_frequency_ = false;
        if (tci_timer7_ && tci_timer7_->isActive()) tci_timer7_->stop();
      });
      connect(tci_timer7_, &QTimer::timeout, this, [this]() { busy_rx_frequency_ = false; });
  }
  if (!tci_timer8_) {
      tci_timer8_ = new QTimer {this};
      tci_timer8_ -> setSingleShot(true);
      connect(this, &TCITransceiver::tci_done8, this, [this]() {
        busy_mode_ = false;
        if (tci_timer8_ && tci_timer8_->isActive()) tci_timer8_->stop();
      });
      connect(tci_timer8_, &QTimer::timeout, this, [this]() { busy_mode_ = false; });
  }

  tx_fifo = 0; tx_top_ = true;
  tci_Ready = false;
  ESDR3 = false;
  HPSDR = false;
  band_change = false;
  trxA = 0;
  trxB = 0;
  busy_rx_frequency_ = false;
  busy_mode_ = false;
  busy_other_frequency_ = false;
  busy_split_ = false;
  busy_drive_ = false;
  busy_PTT_ = false;
  busy_rx2_ = false;
  rx2_ = false;
  requested_rx2_ = false;
  started_rx2_ = false;
  split_ = false;
  requested_split_ = false;
  started_split_ = false;
  PTT_ = false;
  requested_PTT_ = false;
  mode_ = "";
  requested_mode_ = "";
  started_mode_ = "";
  requested_rx_frequency_ = "";
  rx_frequency_ = "";
  requested_other_frequency_ = "";
  other_frequency_ = "";
  requested_drive_ = "";
  drive_ = "";
  level_ = -54;
  rxAtten = 0;   // 0 dB: nessuna attenuazione sull'audio RX via TCI
  txAtten = 45;
  power_ = 0;
  swr_ = 0;
  resetRxAudioBlock ();
  m_downSampleFactor =4;
  m_ns = 999;
  audio_ = false;
  requested_stream_audio_ = false;
  stream_audio_ = false;
  _power_ = false;
  CAT_TRACE ("TCITransceiver entered TCI do_start and url " + url_.toString() + " rig_power:" + QString::number(rig_power_) + " rig_power_off:" + QString::number(rig_power_off_) + " tci_audio:" + QString::number(tci_audio_) + " do_snr:" + QString::number(do_snr_) + " do_pwr:" + QString::number(do_pwr_) + '\n');
  Q_EMIT request_socket_open (url_);
  tci_done6();
  arm_wait_timer (tci_timer6_, 2000, "startup/open");
  if (error_.isEmpty()) {
    CAT_TRACE ("TCITransceiver startup pending async websocket handshake\n");
    return 0;
  } else {
    CAT_TRACE("TCITransceiver not started with error " + error_ + '\n');

    if (error_.isEmpty())
      throw error {tr ("TCI could not be opened")};
    else
      throw error {error_};
  }
}

void TCITransceiver::do_stop ()
{
  resetRxAudioBlock ();
  stopping_ = true;
  if (reconnect_timer_) reconnect_timer_->stop ();
  if (inConnected && (requested_PTT_ || ptt_off_pending_))
    sendTextMessage (CmdTrx + SmDP + rx_ + SmCM + QStringLiteral ("false")
                       + (tci_audio_ ? SmCM + QStringLiteral ("tci") : QString {}) + SmTZ);
  CAT_TRACE ("TCITransceiver TCI close\n");
  //TCI_VERBOSE_PRINTF("TCI close\n");
  if (stream_audio_ && tci_Ready && inConnected && _power_) {
    stream_audio (false);
    arm_wait_timer (tci_timer1_, 500, "stop/audio-off");
    CAT_TRACE ("TCI audio closed\n");
    //TCI_VERBOSE_PRINTF("TCI audio closed\n");
  }
  if (tci_Ready && inConnected && _power_) {
    if (!cw_mode_active ()) {
      requested_other_frequency_ = "";
      busy_split_ = true;
      const QString cmd = CmdSplitEnable + SmDP + rx_ + SmCM + "false" + SmTZ;
      sendTextMessage(cmd);
      arm_wait_timer (tci_timer5_, 500, "stop/split-off");
      requested_split_ = false;
      rig_split();
    }
    if (started_mode_ != mode_) sendTextMessage(mode_to_command(started_mode_));
    if (!started_rx2_ && rx2_) {
      rx2_enable (false);
    }
  }
  if (_power_ && rig_power_off_ && tci_Ready && inConnected) {
    rig_power(false);
    arm_wait_timer (tci_timer1_, 500, "stop/power-off");
    CAT_TRACE ("TCI power down\n");
    //TCI_VERBOSE_PRINTF("TCI power down\n");
  }
  tci_Ready = false;
  Q_EMIT request_socket_close ();
  shutdown_socket_worker ();
  CAT_TRACE ("closed websocket worker:");
  if (tci_timer1_)
  {
    if (tci_timer1_->isActive()) tci_timer1_->stop();
    CAT_TRACE ("timer1 ");
  }
  if (tci_timer2_)
  {
    if (tci_timer2_->isActive()) tci_timer2_->stop();
    CAT_TRACE ("timer2 ");
  }
  if (tci_timer3_)
  {
    if (tci_timer3_->isActive()) tci_timer3_->stop();
    CAT_TRACE ("timer3 ");
  }
  if (tci_timer4_)
  {
    if (tci_timer4_->isActive()) tci_timer4_->stop();
    CAT_TRACE ("timer4 ");
  }
  if (tci_timer5_)
  {
    if (tci_timer5_->isActive()) tci_timer5_->stop();
    CAT_TRACE ("timer5 ");
  }
  if (tci_timer6_)
  {
    if (tci_timer6_->isActive()) tci_timer6_->stop();
    CAT_TRACE ("timer6 ");
  }
  if (tci_timer7_)
  {
      if (tci_timer7_->isActive()) tci_timer7_->stop();
      CAT_TRACE ("timer7 ");
  }
  if (tci_timer8_)
  {
      if (tci_timer8_->isActive()) tci_timer8_->stop();
      CAT_TRACE ("timer8 ");
  }
  if (wrapped_) wrapped_->stop ();
  CAT_TRACE ("& closed TCITransceiver\n");
}

void TCITransceiver::onMessageReceived(const QString &str)
{
  if (kVerboseTciConsoleTrace) qDebug() << "From WEB" << str;
  QStringList const cmd_list = tci_split_escaped (str, QChar {';'}, SkipEmptyParts);
  for (QString const& cmds : cmd_list){
    QString command_name_raw;
    QString args_raw;
    if (!tci_split_command (cmds, &command_name_raw, &args_raw))
      {
        continue;
      }

    auto const command_name = tci_unescape (command_name_raw).trimmed ().toLower ();
    if (command_name.isEmpty ())
      {
        continue;
      }

    auto args = args_raw.isEmpty ()
        ? QStringList {}
        : tci_split_escaped (args_raw, QChar {','}, Qt::KeepEmptyParts);
    for (auto& item : args)
      {
        item = tci_unescape (item).trimmed ();
      }
    auto const arg = [&args] (int index) -> QString { return args.value (index).trimmed (); };
    Tci_Cmd idCmd = mapCmd_.value (command_name, Cmd_Unknown);
    if (idCmd != Cmd_Power && idCmd != Cmd_SWR && idCmd != Cmd_Smeter && idCmd != Cmd_AppFocus && idCmd != Cmd_RxSensors && idCmd != Cmd_RxChannelSensors && idCmd != Cmd_TxSensors) { TCI_VERBOSE_PRINTF("%s TCI message received:|%s| ",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),str.toStdString().c_str()); TCI_VERBOSE_PRINTF("idCmd : %d args : %s\n",idCmd,args.join("|").toStdString().c_str());}
    if (kVerboseTciConsoleTrace) qDebug() << cmds << idCmd;
    if (idCmd <=0) continue;

    switch (idCmd) {
      case Cmd_Smeter:
        if(arg (0) == rx_ && arg (1) == "0") level_ = arg (2).toInt() + 73;
        break;
      case Cmd_RxSensors:
        if(arg (0) == rx_) level_ = arg (1).split ('.', Qt::KeepEmptyParts).value (0).toInt () + 73;
        TCI_VERBOSE_PRINTF("Smeter=%d\n",level_);
        break;
      case Cmd_RxChannelSensors:
        if(arg (0) == rx_ && arg (1) == "0") level_ = arg (2).split ('.', Qt::KeepEmptyParts).value (0).toInt () + 73;
        TCI_VERBOSE_PRINTF("Smeter=%d\n",level_);
        break;
      case Cmd_TxSensors:
        if(arg (0) == rx_) {
          int parsed = 0;
          if (parse_decimal_tenths (arg (3), &parsed))
            {
              power_ = parsed;
            }
          if (parse_decimal_tenths (arg (4), &parsed))
            {
              swr_ = parsed;
            }
          TCI_VERBOSE_PRINTF("Power=%d SWR=%d\n",power_,swr_);
        }
        break;
      case Cmd_SWR:
        TCI_VERBOSE_PRINTF("%s Cmd_SWR : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        {
          int parsed = 0;
          if (parse_decimal_tenths (arg (0), &parsed))
            {
              swr_ = parsed;
            }
        }
        break;
      case Cmd_Power:
        {
          int parsed = 0;
          if (parse_decimal_tenths (arg (0), &parsed))
            {
              power_ = parsed;
            }
        }
        TCI_VERBOSE_PRINTF("%s Cmd_Power : %s %d\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str(),power_);
        break;
      case Cmd_VFO:
        TCI_VERBOSE_PRINTF("%s Cmd_VFO : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        TCI_VERBOSE_PRINTF("band_change:%d busy_other_frequency_:%d timer1_remaining:%d timer2_remaining:%d",band_change,busy_other_frequency_,tci_timer7_ ? tci_timer7_->remainingTime() : -1,tci_timer2_ ? tci_timer2_->remainingTime() : -1); //was timer1 and timer2
        if(arg (0) == rx_ && arg (1) == "0") {
          if (arg (2).left(1) != "-") rx_frequency_ = arg (2);
          CAT_TRACE("Rx VFO Frequency from SDR is :");
          CAT_TRACE(rx_frequency_);
          if (!tci_Ready && requested_rx_frequency_.isEmpty()) requested_rx_frequency_ = rx_frequency_;
          if (busy_rx_frequency_ && !band_change) {
            TCI_VERBOSE_PRINTF(" cmdvfo0 done1");
            tci_done7(); //was tci_done1 (do_frequency)
          } else if (tci_timer2_ && !tci_timer2_->isActive() && split_) {
            TCI_VERBOSE_PRINTF(" cmdvfo0 timer2 start 210");
            tci_timer2_->start(210);
          }
        }
        else if (arg (0) == rx_ && arg (1) == "1") {
          if (arg (2).left(1) != "-") other_frequency_ = arg (2);
          CAT_TRACE("Tx VFO (other) Frequency from SDR is :");
          CAT_TRACE(other_frequency_);
          if (!tci_Ready && requested_other_frequency_.isEmpty()) requested_other_frequency_ = other_frequency_;
          if (band_change && tci_timer7_ && tci_timer7_->isActive()) { //was tci_timer1
            TCI_VERBOSE_PRINTF(" cmdvfo1 done1");
            band_change = false;
            if (tci_timer2_) tci_timer2_->start(210);
            tci_done7(); //was tci_done1 (do_frequency)
          } else if (busy_other_frequency_) {
            TCI_VERBOSE_PRINTF(" cmdvfo1 done2");
            tci_done2();
          } else if (tci_timer2_ && tci_timer2_->isActive()) {
            TCI_VERBOSE_PRINTF(" cmdvfo1 timer2 reset 210");
            tci_timer2_->start(210);
          } else if (tci_timer2_ && other_frequency_ != requested_other_frequency_ && tci_Ready && split_ && !tci_timer2_->isActive()) {
            TCI_VERBOSE_PRINTF(" cmdvfo1 timer2 start 210");
            tci_timer2_->start(210);
          }
        }
        break;
      case Cmd_Mode:
        TCI_VERBOSE_PRINTF("%s Cmd_Mode : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        if(arg (0) == rx_) {
          QString const previousMode = mode_;
          if (ESDR3 || HPSDR) {
            if (arg (1) == "0" ) mode_ = arg (2).toLower(); else mode_ = arg (1).toLower();
          } else mode_ = arg (1);
          if (previousMode.compare (mode_, Qt::CaseInsensitive) != 0) resetRxAudioBlock ();
          if (started_mode_.isEmpty()) started_mode_ = mode_;
          if (busy_mode_ && requested_mode_.compare (mode_, Qt::CaseInsensitive) == 0) {
            tci_done8();
            update_mode (get_mode ());
          }
          else if (!busy_mode_ && !requested_mode_.isEmpty() && requested_mode_ != mode_ && !band_change) {
            sendTextMessage(mode_to_command(requested_mode_));
          }
        }
        break;
      case Cmd_SplitEnable:
        TCI_VERBOSE_PRINTF("%s Cmd_SplitEnable : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        if(arg (0) == rx_) {
          if (arg (1).compare (QStringLiteral ("false"), Qt::CaseInsensitive) == 0) split_ = false;
          else if (arg (1).compare (QStringLiteral ("true"), Qt::CaseInsensitive) == 0) split_ = true;
          if (!tci_Ready) {started_split_ = split_;}
          else if (busy_split_) tci_done5();  //was tci_done2
          else if (!cw_mode_active () && tci_timer5_ && requested_split_ != split_ && !tci_timer5_->isActive()) {
              CAT_TRACE("tci_timer5 started in onMessageReceived-Cmd_SplitEnable");
            tci_timer5_->start(210);  //was tci_timer2
            rig_split();
          }
        }
        break;
      case Cmd_Drive:
        TCI_VERBOSE_PRINTF("%s Cmd_Drive : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        if((!ESDR3 && !HPSDR) || arg (0) == rx_) {
          if (ESDR3 || HPSDR) drive_ = arg (1); else drive_ = arg (0);
          if (requested_drive_.isEmpty()) requested_drive_ = drive_;
          busy_drive_ = false;
        }
        break;
      case Cmd_Volume:
        break;
      case Cmd_Trx:
        TCI_VERBOSE_PRINTF("%s Cmd_Trx : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        if(arg (0) == rx_) {
          if (arg (1).compare (QStringLiteral ("false"), Qt::CaseInsensitive) == 0) PTT_ = false;
          else if (arg (1).compare (QStringLiteral ("true"), Qt::CaseInsensitive) == 0) PTT_ = true;
          if (!PTT_) {
            ptt_off_pending_ = false;
            ptt_off_retries_ = 0;
          } else if (ptt_off_pending_ && !requested_PTT_ && inConnected && ptt_off_retries_ < 3) {
            sendTextMessage (CmdTrx + SmDP + rx_ + SmCM + QStringLiteral ("false")
                       + (tci_audio_ ? SmCM + QStringLiteral ("tci") : QString {}) + SmTZ);
            ++ptt_off_retries_;
          }
          if (tci_Ready && requested_PTT_ == PTT_) tci_done3();
          else if (tci_Ready && !PTT_) {
            requested_PTT_ = PTT_;
            update_PTT(PTT_);
            power_ = 0; if (do_pwr_) update_power (0);
            swr_ = 0; if (do_pwr_) update_swr (0);
          }
        }
        break;
      case Cmd_AudioStart:
        TCI_VERBOSE_PRINTF("%s Cmd_AudioStart : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        if(arg (0) == rx_) {
          if (!stream_audio_) resetRxAudioBlock ();
          stream_audio_ = true;
          if (tci_Ready) {
            TCI_VERBOSE_PRINTF("cmdaudiostart done1\n");
            tci_done7(); //was tci_done1 (do_frequency)
          }
        }
        break;
      case Cmd_RxEnable:
        TCI_VERBOSE_PRINTF("%s Cmd_RxEnable : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        if(arg (0) == "1") {
          if (arg (1).compare (QStringLiteral ("false"), Qt::CaseInsensitive) == 0) rx2_ = false;
          else if (arg (1).compare (QStringLiteral ("true"), Qt::CaseInsensitive) == 0) rx2_ = true;
          if(!tci_Ready) {requested_rx2_ = rx2_; started_rx2_ = rx2_;}
          else if (tci_Ready && busy_rx2_ && requested_rx2_ == rx2_) {
            tci_done4();
          }
        }
        break;
      case Cmd_AudioStop:
        TCI_VERBOSE_PRINTF("%s CmdAudioStop : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        if(arg (0) == rx_) {
          resetRxAudioBlock ();
          stream_audio_ = false;
          if (tci_Ready) {
            TCI_VERBOSE_PRINTF("cmdaudiostop done1\n");
            tci_done7(); //was tci_done1 (do_frequency)
          }
        }
        break;
      case Cmd_AudioSR:
        {
          bool ok = false;
          quint32 const rate = arg (0).toUInt (&ok);
          if (ok && rate > 0)
            {
              negotiatedSampleRate_ = rate;
              if (rate != audioSampleRate && !warnedSampleRateMismatch_)
                {
                  warnedSampleRateMismatch_ = true;
                  qWarning () << "TCI: audio_samplerate del server" << rate
                              << "diverso da quello che generiamo" << audioSampleRate
                              << "- l'audio TX viene timbrato col rate reale";
                }
            }
        }
        break;
      case Cmd_AudioStreamSampleType:
        break;
      case Cmd_AudioStreamChannels:
        {
          bool ok = false;
          quint32 const channels = arg (0).toUInt (&ok);
          if (ok && channels > 0)
            {
              audioStreamChannels_ = qBound<quint32> (1, channels, 2);
            }
        }
        break;
      case Cmd_AudioStreamSamples:
        {
          bool ok = false;
          quint32 const samples = arg (0).toUInt (&ok);
          if (ok && samples > 0)
            {
              audioStreamSamples_ = qBound<quint32> (100, samples, 2048);
            }
        }
        break;
      case Cmd_TxStreamAudioBuffering:
        break;
      case Cmd_Start:
        TCI_VERBOSE_PRINTF("%s CmdStart : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        _power_ = true;
        TCI_VERBOSE_PRINTF("cmdstart done1\n");
        if (tci_Ready) {
          tci_done7(); //was tci_done1 (do_frequency)
        }
        break;
      case Cmd_Stop:
        TCI_VERBOSE_PRINTF("%s CmdStop : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        if (tci_Ready && PTT_) {
          PTT_ = false;
          requested_PTT_ = PTT_;
          update_PTT(PTT_);
          power_ = 0; if (do_pwr_) update_power (0);
          swr_ = 0; if (do_pwr_) update_swr (0);
          m_state = Idle;
          Q_EMIT tci_mod_active(m_state != Idle);
        }
        _power_ = false;
        if (tci_timer1_ && tci_timer1_->isActive()) {  //was tci_timer1
          TCI_VERBOSE_PRINTF("cmdstop done1\n");
          tci_done1();
        } else {
          tci_Ready = false;
        }
        break;
      case Cmd_Version:
        TCI_VERBOSE_PRINTF("%s CmdVersion : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        if(arg (0).compare (QStringLiteral ("ExpertSDR3"), Qt::CaseInsensitive) == 0) ESDR3 = true;
        else if (arg (0).compare (QStringLiteral ("Thetis"), Qt::CaseInsensitive) == 0) HPSDR = true;
        break;
      case Cmd_Device:
        TCI_VERBOSE_PRINTF("%s CmdDevice : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        if((arg (0) == "SunSDR2DX" || arg (0) == "SunSDR2PRO") && !ESDR3) tx_top_ = false;
        // 1.0.537 iu8lmc - il nome del dispositivo finisce nel registro
        // diagnostico: serve a distinguere ColibriNANO e le altre
        // chiavette Expert Electronics dai transceiver veri e propri.
        device_name_ = arg (0);
        qInfo () << "[TCI] device:" << device_name_;
        TCI_VERBOSE_PRINTF("tx_top_:%d\n",tx_top_);
        break;
      case Cmd_Ready:
        TCI_VERBOSE_PRINTF("%s CmdReady : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        tci_done7(); //was tci_done1 (do_frequency)
        break;

      default:
        break;
    }
  }
}

void TCITransceiver::sendTextMessage(const QString &message)
{
  if (inConnected && socket_worker_) {
    Q_EMIT request_socket_send_text (message);
    CAT_TRACE ("TCI Command Sent: " + message + '\n');
  }
}

void TCITransceiver::onBinaryReceived(const QByteArray &data)
{
  if (data.size () < static_cast<int> (AudioHeaderSize))
    {
      qWarning () << "TCI: dropping truncated binary frame (no header), size=" << data.size ();
      return;
    }

  auto const * pStream = reinterpret_cast<Data_Stream const *> (data.constData ());
  auto const payload_bytes = data.size () - static_cast<int> (AudioHeaderSize);
  if (pStream->type != last_type)
    {
      last_type = pStream->type;
    }

  if (pStream->type == TxChrono)
    {
      quint32 sample_count = pStream->length;
      if (sample_count == 0)
        {
          sample_count = qMax<quint32> (2, audioStreamSamples_ * qMax<quint32> (1, audioStreamChannels_));
        }
      quint32 const tx_format = supported_tx_sample_format (pStream->format);
      quint32 const tx_channels = qBound<quint32> (1, stream_channels (pStream), 2);
      if (sample_count & 1u)
        {
          ++sample_count;
        }
      sample_count = qBound<quint32> (2, sample_count, 8192);
      quint64 const bytes_per_sample = sample_size_for_format (tx_format);

      quint64 const ssize64 = static_cast<quint64> (AudioHeaderSize)
          + static_cast<quint64> (sample_count) * bytes_per_sample;
      if (ssize64 > static_cast<quint64> (std::numeric_limits<int>::max ()))
        {
          qWarning () << "TCI: dropping oversized TxChrono response, bytes=" << ssize64;
          return;
        }

      lastTxChronoMs_ = QDateTime::currentMSecsSinceEpoch ();
      if (txPushActive_)
        {
          txPushActive_ = false;
          if (tx_push_timer_) tx_push_timer_->stop ();
          qInfo () << "TCI: arrivato un TxChrono, ripiego push disattivato";
        }
      send_tx_audio_frame (pStream->receiver, sample_count, tx_format, tx_channels);
      return;
    }

  quint64 required_bytes = 0;
  if (!checked_payload_size (pStream->length, pStream->format, payload_bytes, &required_bytes))
    {
      qWarning () << "TCI: dropping malformed binary frame, type=" << pStream->type
                  << "length=" << pStream->length
                  << "format=" << pStream->format
                  << "payload=" << payload_bytes;
      return;
    }

  if (pStream->format != SampleFloat32)
    {
      qWarning () << "TCI: unsupported stream sample format" << pStream->format
                  << "type=" << pStream->type;
      return;
    }

  if (pStream->type == Iq_Stream)
    {
      return;
    }
  else if (pStream->type == RxAudioStream && pStream->receiver == rx_.toUInt ())
    {
      if (!audio_)
        {
          return;
        }
      if (stream_channels (pStream) != 2)
        {
          qWarning () << "TCI: unsupported RX audio channel count" << stream_channels (pStream);
          return;
        }
      writeAudioData (const_cast<float *> (pStream->data), static_cast<qint32> (pStream->length),
                      QDateTime::currentMSecsSinceEpoch ());
    }
}


// 1.0.542 iu8lmc - arma o disarma il ripiego push. Si attiva solo se stiamo
// trasmettendo e il server non ha mandato un TxChrono di recente: con
// ExpertSDR, che scandisce sempre lui, non entra mai in funzione.
void TCITransceiver::update_tx_push_state ()
{
  // 1.0.542 iu8lmc - condizione stretta: non basta che il modulatore sia
  // armato (tx_audio_ resta vero anche a trasmissione finita), serve che il
  // trasmettitore sia davvero in emissione. Con la sola tx_audio_ il ripiego
  // push continuava a spingere frame all'infinito verso il server TCI.
  bool const keyed = PTT_ || requested_PTT_ || m_tuning;
  bool const transmitting = keyed && (tx_audio_ || m_tuning);
  if (!tci_audio_ || !transmitting || !inConnected || !stream_audio_)
    {
      if (txPushActive_)
        {
          txPushActive_ = false;
          qInfo () << "TCI: ripiego push TX disattivato (trasmissione finita)";
        }
      if (tx_push_timer_) tx_push_timer_->stop ();
      return;
    }

  if (!tx_push_timer_)
    {
      tx_push_timer_ = new QTimer {this};
      tx_push_timer_->setTimerType (Qt::PreciseTimer);
      connect (tx_push_timer_, &QTimer::timeout, this, &TCITransceiver::on_tx_push_tick);
    }
  if (!tx_push_timer_->isActive ())
    {
      tx_push_timer_->start (kTxPushIntervalMs);
    }
}

// Un tick ogni 40 ms. Finche' i TxChrono arrivano non si fa nulla: si spinge
// solo dopo mezzo secondo di silenzio del server, e da quel momento si tiene
// il ritmo da soli.
void TCITransceiver::on_tx_push_tick ()
{
  // 1.0.542 iu8lmc - condizione stretta: non basta che il modulatore sia
  // armato (tx_audio_ resta vero anche a trasmissione finita), serve che il
  // trasmettitore sia davvero in emissione. Con la sola tx_audio_ il ripiego
  // push continuava a spingere frame all'infinito verso il server TCI.
  bool const keyed = PTT_ || requested_PTT_ || m_tuning;
  bool const transmitting = keyed && (tx_audio_ || m_tuning);
  if (!tci_audio_ || !transmitting || !inConnected || !stream_audio_)
    {
      update_tx_push_state ();
      return;
    }

  qint64 const now = QDateTime::currentMSecsSinceEpoch ();
  if (lastTxChronoMs_ > 0 && now - lastTxChronoMs_ < kTxChronoGraceMs)
    {
      return;   // il server sta scandendo lui: non ci si intromette
    }

  if (!txPushActive_)
    {
      txPushActive_ = true;
      txPushStartMs_ = now;
      txPushAudioUs_ = 0;
      qInfo () << "TCI: nessun TxChrono dal server, il client inizia a spingere"
               << "l'audio TX da solo; ultimo chrono"
               << (lastTxChronoMs_ > 0 ? now - lastTxChronoMs_ : -1) << "ms fa";
    }

  quint32 const channels = qBound<quint32> (1, audioStreamChannels_, 2);
  quint32 sample_count = qMax<quint32> (2, audioStreamSamples_ * channels);
  if (sample_count & 1u) ++sample_count;
  sample_count = qBound<quint32> (2, sample_count, 8192);

  // 1.0.542 iu8lmc - il ritmo va misurato, non dato per buono. Un frame porta
  // sample_count/canali campioni per canale, cioe' 42,7 ms a 48 kHz, mentre il
  // timer scatta ogni 40: senza questo controllo si genera il 6,7% piu' veloce
  // del tempo reale e su una trasmissione FT8 si accumula quasi un secondo di
  // ritardo nel buffer del server, con la coda oltre lo slot. Si spedisce solo
  // finche' l'audio prodotto non supera il tempo trascorso piu' un margine.
  quint32 const frames_per_channel = qMax<quint32> (1, sample_count / qMax<quint32> (1, channels));
  quint32 const rate = audioSampleRate ? audioSampleRate : 48000u;
  qint64 const frame_us = (static_cast<qint64> (frames_per_channel) * 1000000LL) / rate;
  qint64 const elapsed_us = (now - txPushStartMs_) * 1000LL;
  if (txPushAudioUs_ > elapsed_us + kTxPushLeadUs)
    {
      return;   // siamo gia' avanti: si lascia scorrere il tempo reale
    }

  txPushAudioUs_ += frame_us;
  send_tx_audio_frame (rx_.toUInt (), sample_count, SampleFloat32, channels);
}
// 1.0.542 iu8lmc - impacchetta e spedisce un frame di audio TX. Estratta dal
// ramo TxChrono perche' la usa anche il ripiego push, per i server che non
// scandiscono il ritmo con TxChrono.
void TCITransceiver::send_tx_audio_frame (quint32 receiver, quint32 sample_count,
                                         quint32 format, quint32 channels)
{
  quint64 const bytes_per_sample = sample_size_for_format (format);
  quint64 const ssize64 = static_cast<quint64> (AudioHeaderSize)
      + static_cast<quint64> (sample_count) * bytes_per_sample;
  if (ssize64 > static_cast<quint64> (std::numeric_limits<int>::max ()))
    {
      qWarning () << "TCI: frame audio TX troppo grande, byte=" << ssize64;
      return;
    }

      std::lock_guard<std::mutex> lock (mtx_);
      tx_fifo = (tx_fifo + 1) & 7;
      int const ssize = static_cast<int> (ssize64);
      if (m_tx1[tx_fifo].size () != ssize)
        {
          m_tx1[tx_fifo].resize (ssize);
        }

      auto * pOStream1 = reinterpret_cast<Data_Stream *> (m_tx1[tx_fifo].data ());
      std::memset (pOStream1, 0, AudioHeaderSize);
      pOStream1->receiver = receiver;
      // 1.0.542 iu8lmc - si dichiara il rate a cui i campioni sono stati
      // davvero generati. Prima si ripeteva quello del server: se i due
      // valori differivano, il server riproduceva audio a 48000 credendolo
      // di un'altra frequenza.
      pOStream1->sampleRate = audioSampleRate;
      pOStream1->format = format;
      pOStream1->codec = 0;
      pOStream1->crc = 0;
      pOStream1->length = sample_count;
      pOStream1->type = TxAudioStream;
      pOStream1->channels = channels;

      quint32 const generated_count = channels == 1 ? sample_count * 2u : sample_count;
      QVector<float> generated (static_cast<int> (generated_count));
      quint16 done = readAudioData (generated.data (), static_cast<qint32> (generated_count), txAtten);
      if (done && done != generated_count)
        {
          quint16 const ready = done;
          readAudioData (generated.data () + ready, static_cast<qint32> (generated_count - ready), txAtten);
        }
      QVector<float> mono;
      float const * samples = generated.constData ();
      if (channels == 1)
        {
          mono.resize (static_cast<int> (sample_count));
          for (quint32 i = 0; i < sample_count; ++i)
            {
              mono[static_cast<int> (i)] = generated[static_cast<int> (i * 2u)];
            }
          samples = mono.constData ();
        }
      pack_tci_tx_audio (samples,
                         sample_count,
                         format,
                         reinterpret_cast<char *> (pOStream1->data));

      ++txChronoFrames_;
      tx_fifo2 = tx_fifo;
      if (inConnected && socket_worker_)
        {
          ++txAudioFrames_;
          Q_EMIT request_socket_send_binary (m_tx1[tx_fifo2]);
        }

      qint64 const nowMs = QDateTime::currentMSecsSinceEpoch ();
      if (nowMs - lastTxChronoLogMs_ > 1000)
        {
          lastTxChronoLogMs_ = nowMs;
          qInfo () << "TCI TX audio frame:"
                   << "rx=" << receiver
                   << "txLen=" << pOStream1->length
                   << "format=" << pOStream1->format
                   << "channels=" << pOStream1->channels
                   << "state=" << m_state
                   << "tune=" << m_tuning
                   << "txAudio=" << tx_audio_
                   << "frames=" << txChronoFrames_
                   << "sent=" << txAudioFrames_
                   << "ptt=" << PTT_
                   << "push=" << txPushActive_
                   << "serverRate=" << negotiatedSampleRate_;
        }
}
void TCITransceiver::txAudioData(quint32 len, float * data)
{
  QByteArray tx;
  quint32 const sample_count = len * 2;
  tx.resize(AudioHeaderSize + sample_count * sizeof(float));
  Data_Stream * pStream = (Data_Stream*)(tx.data());
  std::memset (pStream, 0, AudioHeaderSize);
  pStream->receiver = 0;
  pStream->sampleRate = audioSampleRate;
  pStream->format = SampleFloat32;
  pStream->codec = 0;
  pStream->crc = 0;
  pStream->length = sample_count;
  pStream->type = TxAudioStream;
  pStream->channels = 2;
  memcpy(pStream->data, data, sample_count * sizeof(float));
  if (inConnected && socket_worker_)
    {
      Q_EMIT request_socket_send_binary (tx);
    }
}

void TCITransceiver::resetRxAudioBlock ()
{
  m_bufferPos = 0;
  m_lastRxAudioMs = -1;
}

quint32 TCITransceiver::writeAudioData (float * data, qint32 maxSize, qint64 nowMs)
{
  if (data && maxSize > 0)
    {
      // The legacy destination wraps at UTC boundaries. Its 48 kHz input
      // block belongs to the stream: a 15 s FT8 period is 52 * 3456 + 288
      // output samples. Discarding the remainder shifts each following slot.
      // FT2 stations do not wait for the slot either: the receiver searches a
      // continuous ring, and a cut of up to 256 ms breaks the message being sent.
      qint64 const periodMs = qMax<qint64> (1, qRound64 (1000.0 * m_period));
      bool const newSlot = m_lastRxAudioMs < 0 || nowMs / periodMs != m_lastRxAudioMs / periodMs;
      bool const continuous = (periodMs == 15000 || periodMs == 3750) && m_downSampleFactor == 4 && m_samplesPerFFT == 3456;
      // A stalled event loop can delay the usual 43 ms packets. Discard
      // only the incomplete block on a large gap, not the current slot.
      bool const interrupted = nowMs < m_lastRxAudioMs || nowMs - m_lastRxAudioMs > 1000;
      if (newSlot) dec_data.params.kin = 0;
      if (interrupted || (newSlot && !continuous)) m_bufferPos = 0;
      m_lastRxAudioMs = nowMs;

      if (dec_data.params.kin < 0 || dec_data.params.kin > kMaxKin)
        {
          qWarning () << "TCI: clamping out-of-range kin:" << dec_data.params.kin;
          dec_data.params.kin = qBound (0, dec_data.params.kin, kMaxKin);
        }
      Q_ASSERT (dec_data.params.kin >= 0);

      // no torn frames
      Q_ASSERT (!(maxSize % static_cast<qint32> (bytesPerFrame)));

      // block below adjusts receive audio attenuation
      if (rx_scaled_buffer_.size () < maxSize)
        {
          rx_scaled_buffer_.resize (maxSize);
        }
      float const gain = static_cast<float> (pow (10, 0.05 * rxAtten));
      for (qint32 i = 0; i < maxSize; ++i)
        {
          rx_scaled_buffer_[static_cast<int> (i)] = gain * data[i];
        }

      int const boundedKin0 = qBound (0, dec_data.params.kin, kMaxKin);
      size_t const framesAcceptable ((static_cast<size_t> (kMaxKin - boundedKin0)) * m_downSampleFactor);
      size_t const framesInput = static_cast<size_t> (maxSize / bytesPerFrame);
      size_t const framesAccepted = qMin (framesInput, framesAcceptable);

      if (framesAccepted < framesInput)
        {
          qDebug () << "dropped " << framesInput - framesAccepted
                    << " frames of data on the floor!"
                    << dec_data.params.kin << nowMs % periodMs;
        }

      for (size_t remaining = framesAccepted; remaining; )
        {
          size_t const numFramesProcessed (qMin (static_cast<size_t> (m_samplesPerFFT) *
                                                 m_downSampleFactor - m_bufferPos, remaining));

          if (m_downSampleFactor > 1)
            {
              store (&rx_scaled_buffer_[static_cast<int> ((framesAccepted - remaining) * bytesPerFrame)],
                     numFramesProcessed, &m_buffer[m_bufferPos]);
              m_bufferPos += numFramesProcessed;

              if (m_bufferPos == static_cast<unsigned> (m_samplesPerFFT * m_downSampleFactor))
                {
                  qint32 framesToProcess (m_samplesPerFFT * m_downSampleFactor);
                  qint32 framesAfterDownSample (m_samplesPerFFT);
                  int const boundedKin = qBound (0, dec_data.params.kin, kMaxKin);
                  if (boundedKin <= (kMaxKin - framesAfterDownSample))
                    {
                      auto write = decodium::legacy::mainAudioTail.writingThrough (
                          boundedKin + framesAfterDownSample);
                      fil4_ (&m_buffer[0], &framesToProcess, &dec_data.d2[boundedKin],
                             &framesAfterDownSample, &dec_data.d2[boundedKin]);
                      QVector<short> pcm (framesAfterDownSample);
                      std::memcpy (pcm.data (), &dec_data.d2[boundedKin],
                                   static_cast<size_t> (framesAfterDownSample) * sizeof (short));
                      dec_data.params.kin = boundedKin + framesAfterDownSample;
                      write.unlock ();
                      Q_EMIT tciPcmSamplesReady (pcm);
                    }
                  else
                    {
                      qWarning () << "TCI: dropping downsample block due to kin bounds"
                                  << boundedKin << framesAfterDownSample;
                    }
                  Q_EMIT tciframeswritten (dec_data.params.kin);
                  m_bufferPos = 0;
                }
              remaining -= numFramesProcessed;
            }
          else
            {
              int const boundedKin = qBound (0, dec_data.params.kin, kMaxKin);
              size_t const writableFrames = qMin (numFramesProcessed, static_cast<size_t> (kMaxKin - boundedKin));
              if (writableFrames == 0)
                {
                  qWarning () << "TCI: no writable frames left in dec_data.d2";
                  break;
                }
              {
                auto const write = decodium::legacy::mainAudioTail.writingThrough (
                    boundedKin + static_cast<int> (writableFrames));
                store (&rx_scaled_buffer_[static_cast<int> ((framesAccepted - remaining) * bytesPerFrame)],
                       writableFrames, &dec_data.d2[boundedKin]);
              }
              m_bufferPos += writableFrames;
              dec_data.params.kin = boundedKin + static_cast<int> (writableFrames);
              if (writableFrames < numFramesProcessed)
                {
                  qWarning () << "TCI: truncated write to dec_data.d2 due to bounds";
                }
              if (writableFrames > 0)
                {
                  QVector<short> pcm (static_cast<int> (writableFrames));
                  std::memcpy (pcm.data (), &dec_data.d2[boundedKin],
                               writableFrames * sizeof (short));
                  Q_EMIT tciPcmSamplesReady (pcm);
                }
              if (m_bufferPos >= static_cast<unsigned> (m_samplesPerFFT))
                {
                  Q_EMIT tciframeswritten (dec_data.params.kin);
                  m_bufferPos = 0;
                }
              remaining -= writableFrames;
            }
        }
    }
  return maxSize;    // we drop any data past the end of the buffer on
  // the floor until the next period starts
}

void TCITransceiver::rx2_enable (bool on)
{
  TCI_VERBOSE_PRINTF("%s TCI rx2_enable:%d->%d busy:%d\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),rx2_,on,busy_rx2_);
  if (busy_rx2_) return;
  requested_rx2_ = on;
  busy_rx2_ = true;
  const QString cmd = CmdRxEnable + SmDP + "1" + SmCM + (requested_rx2_ ? "true" : "false") + SmTZ;
  sendTextMessage(cmd);
  arm_wait_timer (tci_timer4_, 1000, "rx2_enable");
}

void TCITransceiver::rig_split ()
{
  TCI_VERBOSE_PRINTF("%s TCI rig_split:%d->%d busy:%d\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),split_,requested_split_,busy_split_);
  if (busy_split_) return;
  if (tci_timer5_ && tci_timer5_->isActive()) return;
  busy_split_ = true;
  const QString cmd = CmdSplitEnable + SmDP + rx_ + SmCM + (requested_split_ ? "true" : "false") + SmTZ;
  sendTextMessage(cmd);
  arm_wait_timer (tci_timer5_, 500, "rig_split");
  if (requested_split_ == split_) update_split (split_);
}

void TCITransceiver::rig_power (bool on)
{
  TRACE_CAT ("TCITransceiver", on << state ());
  TCI_VERBOSE_PRINTF("%s TCI rig_power:%d _power_:%d\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),on,_power_);
  if (on != _power_) {
    if (on) {
      const QString cmd = CmdStart + SmTZ;
      sendTextMessage(cmd);
    } else {
      const QString cmd = CmdStop + SmTZ;
      sendTextMessage(cmd);
    }
  }
}

void TCITransceiver::stream_audio (bool on)
{
  TRACE_CAT ("TCITransceiver", on << state ());
  // 1.0.537 iu8lmc - si confronta anche con l'intento gia' inviato: un
  // audio_start subito dopo un audio_stop non va scartato solo perche'
  // l'eco del server non e' ancora tornata.
  if ((on != stream_audio_ || on != requested_stream_audio_) && tci_Ready) {
    requested_stream_audio_ = on;
    if (on) {
      audioStreamChannels_ = 2;
      audioStreamSamples_ = 2048;
      sendTextMessage (CmdAudioSR + SmDP + QString::number (audioSampleRate) + SmTZ);
      sendTextMessage (CmdAudioStreamSampleType + SmDP + QStringLiteral ("float32") + SmTZ);
      sendTextMessage (CmdAudioStreamChannels + SmDP + QStringLiteral ("2") + SmTZ);
      sendTextMessage (CmdAudioStreamSamples + SmDP + QStringLiteral ("2048") + SmTZ);
      sendTextMessage (CmdTxStreamAudioBuffering + SmDP + QStringLiteral ("50") + SmTZ);
      const QString cmd = CmdAudioStart + SmDP + rx_ + SmTZ;
      sendTextMessage(cmd);
    } else {
      const QString cmd = CmdAudioStop + SmDP + rx_ + SmTZ;
      sendTextMessage(cmd);
    }
  }
}

void TCITransceiver::do_audio (bool on)
{
  TRACE_CAT ("TCITransceiver", on << state ());
  audio_ = on;
  resetRxAudioBlock ();
  if (on) dec_data.params.kin = 0;
  if (tci_audio_ && tci_Ready && inConnected && _power_) {
    bool const tx_needs_stream = tx_audio_ || m_tuning || PTT_ || requested_PTT_;
    if (on || !tx_needs_stream) {
      stream_audio (on);
    }
  }
}

void TCITransceiver::do_period (double period)
{
  TRACE_CAT ("TCITransceiver", period << state ());
  if (m_period != period) resetRxAudioBlock ();
  m_period = period;
}

void TCITransceiver::do_volume (qreal volume)
{
  rxAtten = volume;
}


void TCITransceiver::do_txvolume (qreal txvolume)
{
  txAtten = txvolume;
}

void TCITransceiver::do_blocksize (qint32 blocksize)
{
  TRACE_CAT ("TCITransceiver", blocksize << state ());
  if (m_samplesPerFFT != blocksize) resetRxAudioBlock ();
  m_samplesPerFFT = blocksize;
}

void TCITransceiver::do_ptt (bool on)
{
  TRACE_CAT ("TCITransceiver", on << state ());
  if (use_for_ptt_) {
    if (on && (!inConnected || ptt_off_pending_)) return;
    bool const force_off = !on && (PTT_ || requested_PTT_ || busy_PTT_);
    if (on != PTT_ || force_off) {
      if (!inConnected && !error_.isEmpty()) throw error {error_};
      if (!tci_Ready || !_power_) {
        if (!on) {
          busy_PTT_ = false;
          requested_PTT_ = false;
          PTT_ = false;
          update_PTT(false);
          power_ = 0; if (do_pwr_) update_power (0);
          swr_ = 0; if (do_pwr_) update_swr (0);
        }
        return;
      }
      if (busy_PTT_ && on) return;
      busy_PTT_ = true;
      requested_PTT_ = on;
      if (!on) {
        ptt_off_pending_ = true;
        ptt_off_retries_ = 1;
      }
      if (tci_audio_ && on && !stream_audio_ && inConnected) {
        stream_audio (true);
      }
      QString cmd = CmdTrx + SmDP + rx_ + SmCM + (on ? "true" : "false");
      if (tci_audio_) {
        cmd += SmCM + QStringLiteral ("tci");
      }
      cmd += SmTZ;
      sendTextMessage(cmd);
      PTT_ = on;
      update_PTT(on);
      if (!on) {
        power_ = 0; if (do_pwr_) update_power (0);
        swr_ = 0; if (do_pwr_) update_swr (0);
      }
      arm_wait_timer (tci_timer3_, 1000, "do_ptt");
    } else update_PTT(on);
  }
  else
  {
    TRACE_CAT ("TCITransceiver", "TCI should use PTT via CAT");
    throw error {tr ("TCI should use PTT via CAT")};
  }
}

void TCITransceiver::do_frequency (Frequency f, MODE m, bool no_ignore)
{
  if (kVerboseTciConsoleTrace) qDebug() << no_ignore;
  TRACE_CAT ("TCITransceiver", f << state ());
  auto f_string = frequency_to_string (f);
  if (busy_rx_frequency_) {
    return;
  } else {
    requested_rx_frequency_ = f_string;
    requested_mode_ = map_mode (m);
  }
  if (tci_Ready && _power_) {
    if ((rx_frequency_ != requested_rx_frequency_)) {
      busy_rx_frequency_ = true;
      band_change = abs(rx_frequency_.toInt()-requested_rx_frequency_.toInt()) > 1000000;
      const QString cmd = CmdVFO + SmDP + rx_ + SmCM + "0" + SmCM + requested_rx_frequency_ + SmTZ;
      if(f > 100000 && f< 250000000000) sendTextMessage(cmd);
      arm_wait_timer (tci_timer7_, 2000, "do_frequency/vfo");
    } else update_rx_frequency (string_to_frequency (rx_frequency_));

    if (!requested_mode_.isEmpty() && requested_mode_ != mode_ && !busy_mode_) {
      busy_mode_ = true;
      sendTextMessage(mode_to_command(requested_mode_));
      arm_wait_timer (tci_timer8_, 1000, "do_frequency/mode");
    }
  } else {
    update_rx_frequency (f);
    update_mode (m);
  }
}

void TCITransceiver::do_tx_frequency (Frequency tx, MODE mode, bool no_ignore)
{
  TRACE_CAT ("%s TCITransceiver", tx << state ());
  auto f_string = frequency_to_string (tx);
  if (tci_Ready && busy_other_frequency_ && no_ignore) {
      CAT_TRACE("TCI do_txfrequency critical no_ignore set tx vfo will be missed\n");
    TCI_VERBOSE_PRINTF("%s TCI do_txfrequency critical no_ignore set tx vfo will be missed\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str());
  }
  if (busy_other_frequency_) return;
  requested_other_frequency_ = f_string;
  requested_mode_ = map_mode (mode);
  if (tx) {
    requested_split_ = true;
    if (tci_Ready && _power_) {
      if (requested_split_ != split_) rig_split();
      else update_split (split_);
      if (other_frequency_ != requested_other_frequency_) {
        busy_other_frequency_ = true;
        TCI_VERBOSE_PRINTF("%s TCI VFO1 command sent\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str());
        const QString cmd = CmdVFO + SmDP + rx_ + SmCM + "1" + SmCM + requested_other_frequency_ + SmTZ;
        if(tx > 100000 && tx < 250000000000) sendTextMessage(cmd);
        arm_wait_timer (tci_timer2_, 1000, "do_tx_frequency/vfo1");
      } else update_other_frequency (string_to_frequency (other_frequency_));

    } else {
      update_split (requested_split_);
      update_other_frequency (tx);
    }
  }
  else {
    requested_split_ = false;
    requested_other_frequency_ = "";
    if (tci_Ready && _power_) {
      if (requested_split_ != split_) rig_split();
      else update_split (split_);
      update_other_frequency (tx);
    } else {
      update_split (requested_split_);
      update_other_frequency (tx);
    }
  }
}

//do_mode is never called.
void TCITransceiver::do_mode (MODE m)
{
  TRACE_CAT ("TCITransceiver", m << state ());
  auto m_string = map_mode (m);
  if (requested_mode_ != m_string) requested_mode_ = m_string;
  if (!requested_mode_.isEmpty() && mode_ != requested_mode_ && !busy_mode_) {
    busy_mode_ = true;
    sendTextMessage(mode_to_command(requested_mode_));
    arm_wait_timer (tci_timer8_, 1000, "do_mode");
  } else if (requested_mode_ == mode_) {
    update_mode (m);
  }
}

void TCITransceiver::do_poll ()
{
  if (!error_.isEmpty()) {tci_Ready = false; throw error {error_};}
  if (!tci_Ready)
    {
      // Non-blocking startup: wait for async websocket/radio handshake.
      if (inConnected && _power_)
        {
          tci_Ready = true;
          if (rx_ == "1" && !rx2_)
            {
              rx2_enable (true);
            }
          sendTextMessage (CmdTxEnable + SmDP + rx_ + SmCM + QStringLiteral ("true") + SmTZ);
          sendTextMessage (CmdRxEnable + SmDP + rx_ + SmCM + QStringLiteral ("true") + SmTZ);
          sendTextMessage (CmdRxMute + SmDP + rx_ + SmCM + QStringLiteral ("false") + SmTZ);
          if (tci_audio_ && audio_)
            {
              stream_audio (true);
              arm_wait_timer (tci_timer6_, 500, "startup/audio-on");
            }
          if (ESDR3 || HPSDR)
            {
              const QString cmd = CmdRxSensorsEnable + SmDP + (do_snr_ ? "true" : "false") + SmCM + "500" +  SmTZ;
              sendTextMessage (cmd);
            }
          else if (do_snr_)
            {
              const QString cmd = CmdSmeter + SmDP + rx_ + SmCM + "0" +  SmTZ;
              sendTextMessage (cmd);
            }
          if (ESDR3 || HPSDR)
            {
              const QString cmd = CmdTxSensorsEnable + SmDP + (do_pwr_ ? "true" : "false") + SmCM + "500" +  SmTZ;
              sendTextMessage (cmd);
            }
          if (stream_audio_)
            {
              do_audio (true);
            }
          CAT_TRACE ("TCITransceiver async websocket handshake complete\n");
        }
      else
        {
          return;
        }
    }
  if (tci_audio_ && tci_Ready && inConnected && _power_)
    {
      bool const tx_needs_stream = tx_audio_ || m_tuning || PTT_ || requested_PTT_;
      if ((audio_ || tx_needs_stream) && !stream_audio_)
        {
          stream_audio (true);
          arm_wait_timer (tci_timer6_, 500, "poll/audio-on");
        }
      else if (!audio_ && !tx_needs_stream && stream_audio_)
        {
          stream_audio (false);
          arm_wait_timer (tci_timer6_, 500, "poll/audio-off");
        }
    }
  update_tx_push_state ();
  update_rx_frequency (string_to_frequency (rx_frequency_));
  update_split(split_);
  if (state ().split ()) {
    // In CW a different VFO B is a manual change. Publish it without
    // trying to put the last digital TX frequency back on the radio.
    if (cw_mode_active () || other_frequency_ == requested_other_frequency_)
      update_other_frequency (string_to_frequency (other_frequency_));
    else if (!busy_rx_frequency_) do_tx_frequency(string_to_frequency (requested_other_frequency_),get_mode(true),false);
  }
  update_mode (get_mode());
  if (do_pwr_ && PTT_) {update_power (power_ * 100); update_swr (swr_*10);}
  if (do_snr_ && !PTT_) {
    update_level (level_);
    if(!ESDR3 && !HPSDR) {
      const QString cmd = CmdSmeter + SmDP + rx_ + SmCM + "0" +  SmTZ;
      sendTextMessage(cmd);
    }
  }
}

auto TCITransceiver::get_mode (bool requested) -> MODE
{
  MODE m {UNK};
  if (requested) {
    if ("am" == requested_mode_)
    {
      m = AM;
    }
    else if ("cw" == requested_mode_)
    {
      m = CW;
    }
    else if ("wfm" == requested_mode_)
    {
      m = FM;
    }
    else if ("nfm" == requested_mode_)
    {
      m = DIG_FM;
    }
    else if ("lsb" == requested_mode_)
    {
      m = LSB;
    }
    else if ("usb" == requested_mode_)
    {
      m = USB;
    }
    else if ("fsk" == requested_mode_ || "rtty" == requested_mode_)
    {
      m = FSK;
    }
    else if ("fsk-r" == requested_mode_ || "fskr" == requested_mode_
             || "rtty-r" == requested_mode_ || "rttyr" == requested_mode_)
    {
      m = FSK_R;
    }
    else if ("digl" == requested_mode_)
    {
      m = DIG_L;
    }
    else if ("digu" == requested_mode_)
    {
      m = DIG_U;
    }
  } else {
    if ("am" == mode_)
    {
      m = AM;
    }
    else if ("cw" == mode_)
    {
      m = CW;
    }
    else if ("wfm" == mode_)
    {
      m = FM;
    }
    else if ("nfm" == mode_)
    {
      m = DIG_FM;
    }
    else if ("lsb" == mode_)
    {
      m = LSB;
    }
    else if ("usb" == mode_)
    {
      m = USB;
    }
    else if ("fsk" == mode_ || "rtty" == mode_)
    {
      m = FSK;
    }
    else if ("fsk-r" == mode_ || "fskr" == mode_
             || "rtty-r" == mode_ || "rttyr" == mode_)
    {
      m = FSK_R;
    }
    else if ("digl" == mode_)
    {
      m = DIG_L;
    }
    else if ("digu" == mode_)
    {
      m = DIG_U;
    }
  }
  return m;
}

QString TCITransceiver::mode_to_command (QString m_string) const
{
  //    if (ESDR3) {
  //      const QString cmd = CmdMode + SmDP + rx_ + SmCM + m_string.toUpper() + SmTZ;
  //      return cmd;
  //    } else {
  const QString cmd = CmdMode + SmDP + rx_ + SmCM + m_string + SmTZ;
  return cmd;
  //    }
}

QString TCITransceiver::frequency_to_string (Frequency f) const
{
  // number is localized and in kHz, avoid floating point translation
  // errors by adding a small number (0.1Hz)
  auto f_string = QString {}.setNum(f);
  TCI_VERBOSE_PRINTF("frequency_to_string3 |%s|\n",f_string.toStdString().c_str());
  return f_string;
}

auto TCITransceiver::string_to_frequency (QString s) const -> Frequency
{
  // temporary hack because Commander is returning invalid UTF-8 bytes
  s.replace (QChar {QChar::ReplacementCharacter}, locale_.groupSeparator ());

  bool ok;

  auto f = QLocale::c ().toDouble (s, &ok); // temporary fix

  if (!ok)
  {
    TCI_VERBOSE_PRINTF("Frequency rejected is ***%s***\n",s.toStdString().c_str());
    // throw error {tr ("TCI sent an unrecognized frequency") + " |" + s + "|"};
  }
  return f;
}

void TCITransceiver::arm_wait_timer (QTimer * timer, int ms, char const * context)
{
  if (!timer || ms <= 0)
    {
      return;
    }
  timer->start (ms);
  CAT_TRACE (QString {"TCI async wait armed (%1 ms) for %2"}.arg (ms).arg (context));
}
// Modulator part

void TCITransceiver::do_modulator_start (QString mode, unsigned symbolsLength, double framesPerSymbol,
                                        double frequency, double toneSpacing, bool synchronize, bool fastMode, double dBSNR, double TRperiod)
{
  // Use Decodium's NTP-corrected clock so TCI starts on the same slot clock as local audio.
  qint64 ms0 = ntpCorrectedCurrentMSecsSinceEpoch() % 86400000;
  if (kVerboseTciConsoleTrace) qDebug() << "ModStart" << QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.sss");
  unsigned mstr = ms0 % int(1000.0*m_period); // ms into the nominal Tx start time
  if (m_state != Idle) {
    //    stop ();
    throw error {tr ("TCI modulator not Idle")};
  }
  m_quickClose = false;
  m_symbolsLength = symbolsLength;
  m_isym0 = std::numeric_limits<unsigned>::max (); // big number
  m_frequency0 = 0.;
  m_phi = 0.;
  m_addNoise = dBSNR < 0.;
  m_nsps = framesPerSymbol;
  m_trfrequency = frequency;
  m_amp = std::numeric_limits<qint16>::max ();
  m_toneSpacing = toneSpacing;
  m_bFastMode=fastMode;
  m_TRperiod=TRperiod;
  m_waveSnapshot.clear ();
  if (!m_tuning && m_toneSpacing < 0.0)
    {
      qint64 requiredSamples = static_cast<qint64> (std::ceil (symbolsLength * 4.0 * framesPerSymbol)) + 2;
      if (m_bFastMode && m_TRperiod > 0.0)
        {
          requiredSamples = qMax (requiredSamples, static_cast<qint64> (std::ceil (m_TRperiod * 48000.0 - 24000.0)) + 2);
        }
      int const kFoxWaveSampleCount = FOXCOM_WAVE_SIZE;
      int const copySamples = static_cast<int> (qBound<qint64> (qint64(1), requiredSamples, qint64(kFoxWaveSampleCount)));
      m_waveSnapshot.resize (copySamples);
      QReadLocker wave_lock {&fox_wave_lock ()};
      std::memcpy (m_waveSnapshot.data (), foxcom_.wave, static_cast<size_t> (copySamples) * sizeof (float));
    }
  unsigned delay_ms=1000;

  if((mode=="FT8" and m_nsps==1920) or (mode=="FST4" and m_nsps==720)) delay_ms=500;  //FT8, FST4-15
  if((mode=="FT8" and m_nsps==1024)) delay_ms=400;            //SuperFox Qary Polar Code transmission
  if(mode=="Q65" and m_nsps<=3600) delay_ms=500;              //Q65-15 and Q65-30
  if(mode=="FT4") delay_ms=500;                               //FT4, match JTDX lead-in
  if(mode=="FT2") delay_ms=100;                               //FT2 async: minimal delay

  // noise generator parameters
  if (m_addNoise) {
    m_snr = qPow (10.0, 0.05 * (dBSNR - 6.0));
    m_fac = 3000.0;
    if (m_snr > 1.0) m_fac = 3000.0 / m_snr;
  }

  // round up to an exact portion of a second that allows for startup delays
  m_ic = 0;
  m_silentFrames = 0;
  if (synchronize && !m_tuning) {
    auto mstr2 = mstr - delay_ms;
    if (mstr <= delay_ms) {
      m_ic = 0;
      // calculate number of silent frames to send
      m_silentFrames = audioSampleRate / (1000 / delay_ms) - (mstr * (audioSampleRate / 1000));
    } else {
      m_ic = mstr2 * (audioSampleRate / 1000);
    }
  }
  m_state = (synchronize && m_silentFrames) ?
                Synchronizing : Active;
  tx_audio_ = true;
  // 1.0.542 iu8lmc - si arma subito il ripiego push: se in questa sessione
  // non e' mai arrivato un TxChrono, l'audio parte comunque al primo tick.
  // Lo spegnimento non serve agganciarlo qui: il tick stesso si disarma
  // appena la trasmissione finisce.
  update_tx_push_state ();
  TCI_VERBOSE_PRINTF("%s TCI modulator startdelay_ms=%d ASR=%d mstr=%d m_ic=%d s_Frames=%lld synchronize=%d m_tuning=%d State=%d\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),delay_ms,audioSampleRate,mstr,m_ic,m_silentFrames,synchronize,m_tuning,m_state);
  Q_EMIT tci_mod_active(m_state != Idle);
}

void TCITransceiver::do_tune (bool newState)
{
  m_tuning = newState;
  if (!m_tuning) do_modulator_stop (true);
}

void TCITransceiver::do_modulator_stop (bool quick)
{
  m_quickClose = quick;
  m_waveSnapshot.clear ();
  if(m_state != Idle) {
    m_state = Idle;
    Q_EMIT tci_mod_active(m_state != Idle);
  }
  tx_audio_ = false;
}

quint16 TCITransceiver::readAudioData (float * data, qint32 maxSize, qreal txAtten)
{
  double toneFrequency=1500.0;
  if(m_nsps==6) {
    toneFrequency=1000.0;
    m_trfrequency=1000.0;
    m_frequency0=1000.0;
  }
  if(maxSize==0) return 0;

  qreal newVolume = qBound<qreal>(0.0,
                                  0.9 * pow(2.22222 * (45 - txAtten) * 0.01, 2),
                                  0.9);
  //TCI_VERBOSE_PRINTF("txAtten is %f and newVolume is %f\n",txAtten, newVolume);

  qint64 numFrames (maxSize/bytesPerFrame);
  float * samples (reinterpret_cast<float *> (data));
  float * end (samples + numFrames * bytesPerFrame);
  qint64 framesGenerated (0);

  switch (m_state)
  {
    case Synchronizing:
    {
      if (m_silentFrames)	{  // send silence up to first second
        framesGenerated = qMin (m_silentFrames, numFrames);
        for ( ; samples != end; samples = load (0, samples)) { // silence
        }
        m_silentFrames -= framesGenerated;
        return framesGenerated * bytesPerFrame;
      }
      m_state = Active;
      Q_EMIT tci_mod_active(m_state != Idle);
      m_cwLevel = false;
      m_ramp = 0;		// prepare for CW wave shaping
    }
      // fall through

    case Active:
    {
      unsigned int isym=0;
      qint16 sample=0;
      if(!m_tuning) isym=m_ic/(4.0*m_nsps);          // Actual fsample=48000
      bool slowCwId=((isym >= m_symbolsLength) && (icw[0] > 0));
      m_nspd=2560;                 // 22.5 WPM

      if(m_TRperiod > 16.0 && slowCwId) {     // Transmit CW ID?
        m_dphi = m_twoPi*m_trfrequency/audioSampleRate;
        unsigned ic0 = m_symbolsLength * 4 * m_nsps;
        unsigned j(0);

        while (samples != end) {
          j = (m_ic - ic0)/m_nspd + 1; // symbol of this sample
          bool level {bool (icw[j])};
          m_phi += m_dphi;
          if (m_phi > m_twoPi) m_phi -= m_twoPi;
          sample=0;
          float amp=32767.0;
          float x=0.0;
          if(m_ramp!=0) {
            x=qSin(float(m_phi));
            if(SOFT_KEYING) {
              amp=qAbs(qint32(m_ramp));
              if(amp>32767.0) amp=32767.0;
            }
            sample=round(newVolume * amp * x);
          }
          if (int (j) <= icw[0] && j < NUM_CW_SYMBOLS) { // stopu condition
            samples = load (postProcessSample (sample), samples);
            ++framesGenerated;
            ++m_ic;
          } else {
            m_state = Idle;
            tx_audio_ = false;
            Q_EMIT tci_mod_active(m_state != Idle);
            return framesGenerated * bytesPerFrame;
          }

          // adjust ramp
          if ((m_ramp != 0 && m_ramp != std::numeric_limits<qint16>::min ()) || level != m_cwLevel) {
            // either ramp has terminated at max/min or direction has changed
            m_ramp += RAMP_INCREMENT; // ramp
          }
          m_cwLevel = level;
        }
        return framesGenerated * bytesPerFrame;
      } //End of code for CW ID

      double const baud (12000.0 / m_nsps);
      // fade out parameters (no fade out for tuning)
      unsigned int i0,i1;
      if(m_tuning) {
        i1 = i0 =  (m_bFastMode ? 999999 : 9999) * m_nsps;
      } else {
        i0=(m_symbolsLength - 0.017) * 4.0 * m_nsps;
        i1= m_symbolsLength * 4.0 * m_nsps;
        // Precomputed wave (FT2/Fox): include ramp-up/down symbols (+2)
        if (m_toneSpacing < 0) {
          i1 = (m_symbolsLength + 2) * 4.0 * m_nsps;
          i0 = i1;  // wave has built-in ramp, disable internal fade-out
        }
      }
      if(m_bFastMode and !m_tuning) {
        i1=m_TRperiod*48000.0 - 24000.0;
        i0=i1-816;
      }

      sample=0;
      for (unsigned i = 0; i < numFrames && m_ic <= i1; ++i) {
        isym=0;
        if(!m_tuning and m_TRperiod!=3.0) isym=m_ic/(4.0*m_nsps);   //Actual fsample=48000
        if(m_bFastMode) isym=isym%m_symbolsLength;
        if (isym != m_isym0 || m_trfrequency != m_frequency0) {
          if(itone[0]>=100) {
            m_toneFrequency0=itone[0];
          } else {
            if(m_toneSpacing==0.0) {
              m_toneFrequency0=m_trfrequency + itone[isym]*baud;
            } else {
              m_toneFrequency0=m_trfrequency + itone[isym]*m_toneSpacing;
            }
          }
          m_dphi = m_twoPi * m_toneFrequency0 / audioSampleRate;
          m_isym0 = isym;
          m_frequency0 = m_trfrequency;         //???
        }

        int j=m_ic/480;
        if(m_fSpread>0.0 and j!=m_j0) {
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
          float x1=QRandomGenerator::global ()->generateDouble ();
          float x2=QRandomGenerator::global ()->generateDouble ();
#else
          float x1=static_cast<float>(std::rand())/static_cast<float>(RAND_MAX);
          float x2=static_cast<float>(std::rand())/static_cast<float>(RAND_MAX);
#endif
          toneFrequency = m_toneFrequency0 + 0.5*m_fSpread*(x1+x2-1.0);
          m_dphi = m_twoPi * toneFrequency / audioSampleRate;
          m_j0=j;
        }

        m_phi += m_dphi;
        if (m_phi > m_twoPi) m_phi -= m_twoPi;
        //ramp for first tone
        if (m_ic==0) m_amp = m_amp * 0.008144735;
        if (m_ic > 0 and  m_ic < 191) m_amp = m_amp / 0.975;
        //ramp for last tone
        if (m_ic > i0) m_amp = 0.99 * m_amp;
        if (m_ic > i1) m_amp = 0.0;
        sample=qRound(newVolume * m_amp*qSin(m_phi));

        //transmit from a precomputed FT8 wave[] array:
        if(!m_tuning and (m_toneSpacing < 0.0)) {
          m_amp=32767.0;
          float wave_sample = 0.0f;
          if (m_ic < static_cast<unsigned> (m_waveSnapshot.size ()))
            {
              wave_sample = m_waveSnapshot[static_cast<int> (m_ic)];
            }
          sample=qRound(newVolume * m_amp * wave_sample);
        }
        samples = load (postProcessSample (sample), samples);
        ++framesGenerated;
        ++m_ic;
      }

      // Precomputed wave finished (FT2/Fox) Ã¢â‚¬â€ clean exit after ramp-down
      if (!m_tuning && m_toneSpacing < 0 && m_ic > i1) {
        m_state = Idle;
        tx_audio_ = false;
        Q_EMIT tci_mod_active(m_state != Idle);
        return framesGenerated * bytesPerFrame;
      }

      if (m_amp == 0.0) { // TODO G4WJS: compare double with zero might not be wise
        if (icw[0] == 0) {
          // no CW ID to send
          m_state = Idle;
          tx_audio_ = false;
          Q_EMIT tci_mod_active(m_state != Idle);
          return framesGenerated * bytesPerFrame;
        }
        m_phi = 0.0;
      }

      m_frequency0 = m_trfrequency;
      // done for this chunk - continue on next call
      if (samples != end && framesGenerated) {
      }
      while (samples != end) { // pad block with silence
        samples = load (0, samples);
        ++framesGenerated;
      }
      return framesGenerated * bytesPerFrame;
    }
      // fall through

    case Idle:
      while (samples != end) samples = load (0, samples);
  }

  Q_ASSERT (Idle == m_state);
  return 0;
}

qint16 TCITransceiver::postProcessSample (qint16 sample) const
{
  if (m_addNoise) {  // Test frame, we'll add noise
    qint32 s = m_fac * (gran () + sample * m_snr / 32768.0);
    if (s > std::numeric_limits<qint16>::max ()) {
      s = std::numeric_limits<qint16>::max ();
    }
    if (s < std::numeric_limits<qint16>::min ()) {
      s = std::numeric_limits<qint16>::min ();
    }
    sample = s;
  }
  return sample;
}

#include "TCITransceiver.moc"
