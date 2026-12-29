#include "HRDTransceiver.hpp"

#include <algorithm>
#include <cstddef>
#include <QDateTime>
#include <QHostAddress>
#include <QByteArray>
#include <QElapsedTimer>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QThread>
#include <QStandardPaths>
#include <QDir>
#include <QSettings>

#include "Network/NetworkServerLookup.hpp"
#include "DecodiumLogging.hpp"
#include "qt_helpers.hpp"

namespace
{
  char const * const HRD_transceiver_name = "Ham Radio Deluxe";

  // some commands require a settling time, particularly "RX A" and
  // "RX B" on the Yaesu FTdx3000.
  int constexpr yaesu_delay {350};
  int constexpr hrd_connect_timeout_ms {5000};
  int constexpr hrd_write_timeout_ms {1500};
  int constexpr hrd_probe_reply_timeout_ms {1000};
  unsigned constexpr hrd_probe_reply_retries {60};
  int constexpr hrd_startup_protocol_silent_timeout_ms {15000};
  int constexpr hrd_startup_command_reply_timeout_ms {2000};
  unsigned constexpr hrd_startup_command_reply_retries {8};
  int constexpr hrd_command_reply_timeout_ms {1000};
  unsigned constexpr hrd_command_reply_retries {5};
  int constexpr hrd_data_mode_settle_ms {12000};
  qsizetype constexpr hrd_max_reply_bytes {16 * 1024 * 1024};
  qsizetype constexpr hrd_v5_header_size {16};
  quint32 constexpr hrd_v5_magic_1 {0x1234ABCDu};
  quint32 constexpr hrd_v5_magic_2 {0xABCD1234u};

  bool hrd_is_data_mode (Transceiver::MODE mode)
  {
    switch (mode)
      {
      case Transceiver::DIG_U:
      case Transceiver::DIG_L:
      case Transceiver::DIG_FM:
        return true;
      default:
        return false;
      }
  }

  bool hrd_data_carrier_matches (Transceiver::MODE data_mode, Transceiver::MODE carrier_mode)
  {
    switch (data_mode)
      {
      case Transceiver::DIG_U:  return carrier_mode == Transceiver::USB;
      case Transceiver::DIG_L:  return carrier_mode == Transceiver::LSB;
      case Transceiver::DIG_FM: return carrier_mode == Transceiver::FM;
      default:                  return false;
      }
  }

  auto hrd_data_carrier_mode (Transceiver::MODE data_mode) -> Transceiver::MODE
  {
    switch (data_mode)
      {
      case Transceiver::DIG_U:  return Transceiver::USB;
      case Transceiver::DIG_L:  return Transceiver::LSB;
      case Transceiver::DIG_FM: return Transceiver::FM;
      default:                  return data_mode;
      }
  }

  void hrd_append_le16 (QByteArray& data, quint16 value)
  {
    data.append (static_cast<char> (value & 0xffu));
    data.append (static_cast<char> ((value >> 8) & 0xffu));
  }

  void hrd_append_le32 (QByteArray& data, quint32 value)
  {
    data.append (static_cast<char> (value & 0xffu));
    data.append (static_cast<char> ((value >> 8) & 0xffu));
    data.append (static_cast<char> ((value >> 16) & 0xffu));
    data.append (static_cast<char> ((value >> 24) & 0xffu));
  }

  quint16 hrd_read_le16 (QByteArray const& data, qsizetype offset)
  {
    auto const * bytes = reinterpret_cast<unsigned char const *> (data.constData ());
    return static_cast<quint16> (bytes[offset])
         | static_cast<quint16> (bytes[offset + 1] << 8);
  }

  quint32 hrd_read_le32 (QByteArray const& data, qsizetype offset)
  {
    auto const * bytes = reinterpret_cast<unsigned char const *> (data.constData ());
    return static_cast<quint32> (bytes[offset])
         | (static_cast<quint32> (bytes[offset + 1]) << 8)
         | (static_cast<quint32> (bytes[offset + 2]) << 16)
         | (static_cast<quint32> (bytes[offset + 3]) << 24);
  }

  QByteArray hrd_v5_encode_message (QString const& payload)
  {
    auto const payload_bytes = static_cast<quint32> ((payload.size () + 1) * 2);
    auto const packet_size = static_cast<quint32> (hrd_v5_header_size) + payload_bytes;

    QByteArray message;
    message.reserve (static_cast<qsizetype> (packet_size));
    hrd_append_le32 (message, packet_size);
    hrd_append_le32 (message, hrd_v5_magic_1);
    hrd_append_le32 (message, hrd_v5_magic_2);
    hrd_append_le32 (message, 0u); // checksum, unused by HRD

    for (auto const ch : payload)
      {
        hrd_append_le16 (message, ch.unicode ());
      }
    hrd_append_le16 (message, 0u);
    return message;
  }

  bool hrd_v5_has_valid_header (QByteArray const& packet)
  {
    return packet.size () >= hrd_v5_header_size
        && hrd_read_le32 (packet, 4) == hrd_v5_magic_1
        && hrd_read_le32 (packet, 8) == hrd_v5_magic_2;
  }

  quint32 hrd_v5_packet_size (QByteArray const& packet)
  {
    return hrd_read_le32 (packet, 0);
  }

  QString hrd_v5_decode_payload (QByteArray const& packet, quint32 packet_size)
  {
    auto const payload_bytes = static_cast<qsizetype> (packet_size) - hrd_v5_header_size;
    auto const payload_chars = payload_bytes / 2;
    QString result;
    result.reserve (static_cast<int> (payload_chars));
    for (qsizetype i = 0; i < payload_chars; ++i)
      {
        auto const code_unit = hrd_read_le16 (packet, hrd_v5_header_size + i * 2);
        if (0u == code_unit)
          {
            break;
          }
        result.append (QChar {code_unit});
      }
    return result;
  }

  bool is_startup_probe (QString const& cmd)
  {
    return 0 == cmd.compare (QStringLiteral ("get id"), Qt::CaseInsensitive)
        || 0 == cmd.compare (QStringLiteral ("get context"), Qt::CaseInsensitive);
  }

  QString hrd_protocol_name (int protocol)
  {
    switch (protocol)
      {
      case 1: return QStringLiteral ("v4");
      case 2: return QStringLiteral ("v5");
      default: return QStringLiteral ("none");
      }
  }

  QString hrd_socket_state_name (QTcpSocket const * socket)
  {
    if (!socket) return QStringLiteral ("null");
    switch (socket->state ())
      {
      case QAbstractSocket::UnconnectedState: return QStringLiteral ("unconnected");
      case QAbstractSocket::HostLookupState: return QStringLiteral ("lookup");
      case QAbstractSocket::ConnectingState: return QStringLiteral ("connecting");
      case QAbstractSocket::ConnectedState: return QStringLiteral ("connected");
      case QAbstractSocket::BoundState: return QStringLiteral ("bound");
      case QAbstractSocket::ClosingState: return QStringLiteral ("closing");
      case QAbstractSocket::ListeningState: return QStringLiteral ("listening");
      default: return QStringLiteral ("unknown");
      }
  }

  QString hrd_preview (QString text, int limit = 180)
  {
    text.replace (QLatin1Char ('\r'), QStringLiteral ("\\r"));
    text.replace (QLatin1Char ('\n'), QStringLiteral ("\\n"));
    text.replace (QLatin1Char ('\t'), QLatin1Char (' '));
    while (text.contains (QStringLiteral ("  ")))
      {
        text.replace (QStringLiteral ("  "), QLatin1String (" "));
      }
    if (text.size () > limit)
      {
        text = text.left (limit) + QStringLiteral ("...");
      }
    return text;
  }

  QString hrd_hex_preview (QByteArray const& data, int limit = 32)
  {
    QString text = QString::fromLatin1 (data.left (limit).toHex (' '));
    if (data.size () > limit)
      {
        text += QStringLiteral (" ...");
      }
    return text;
  }

  QString hrd_normalized_radio_name (QString text)
  {
    return text.trimmed ().simplified ().toCaseFolded ();
  }

  unsigned hrd_context_id_from_reply (QString const& text)
  {
    bool ok {false};
    auto const direct = text.trimmed ().toUInt (&ok);
    if (ok)
      {
        return direct;
      }

    QRegularExpression const first_number {QStringLiteral ("(\\d+)")};
    auto const match = first_number.match (text);
    if (!match.hasMatch ())
      {
        return 0;
      }

    auto const parsed = match.captured (1).toUInt (&ok);
    return ok ? parsed : 0;
  }

  void hrd_diag (QString const& message)
  {
    DIAG_CAT (QStringLiteral ("[HRD] ") + message);
  }

  class ScopedStartupDiagnostics
  {
  public:
    explicit ScopedStartupDiagnostics (bool& active)
      : active_ {active}
    {
      active_ = true;
    }

    ~ScopedStartupDiagnostics ()
    {
      active_ = false;
    }

  private:
    bool& active_;
  };
}

#include "moc_HRDTransceiver.cpp"

void HRDTransceiver::register_transceivers (logger_type *,
                                            TransceiverFactory::Transceivers * registry,
                                            unsigned id)
{
  (*registry)[HRD_transceiver_name] = TransceiverFactory::Capabilities (id, TransceiverFactory::Capabilities::network, true, true /* maybe */);
}

HRDTransceiver::HRDTransceiver (logger_type * logger
                                , std::unique_ptr<TransceiverBase> wrapped
                                , QString const& server
                                , bool use_for_ptt
                                , TransceiverFactory::TXAudioSource audio_source
                                , int poll_interval
                                , QObject * parent)
  : PollingTransceiver {logger, poll_interval, parent}
  , wrapped_ {std::move (wrapped)}
  , use_for_ptt_ {use_for_ptt}
  , audio_source_ {audio_source}
  , server_ {server}
  , hrd_ {0}
  , protocol_ {none}
  , current_radio_ {0}
  , vfo_count_ {0}
  , vfo_A_button_ {-1}
  , vfo_B_button_ {-1}
  , vfo_toggle_button_ {-1}
  , mode_A_dropdown_ {-1}
  , mode_B_dropdown_ {-1}
  , data_mode_toggle_button_ {-1}
  , data_mode_on_button_ {-1}
  , data_mode_off_button_ {-1}
  , data_mode_dropdown_ {-1}
  , split_mode_button_ {-1}
  , split_mode_dropdown_ {-1}
  , split_mode_dropdown_write_only_ {false}
  , split_off_button_ {-1}
  , tx_A_button_ {-1}
  , tx_B_button_ {-1}
  , rx_A_button_ {-1}
  , rx_B_button_ {-1}
  , receiver_dropdown_ {-1}
  , ptt_button_ {-1}
  , alt_ptt_button_ {-1}
  , reversed_ {false}
  , pending_data_mode_ {UNK}
  , pending_data_mode_until_ms_ {0}
  , startup_diagnostics_active_ {false}
  , hrd_command_sequence_ {0}
{
}

int HRDTransceiver::do_start ()
{
  CAT_TRACE ("starting");
  QElapsedTimer startup_timer;
  startup_timer.start ();
  ScopedStartupDiagnostics diagnostics_guard {startup_diagnostics_active_};
  hrd_command_sequence_ = 0;
  pending_data_mode_ = UNK;
  pending_data_mode_until_ms_ = 0;
  radios_.clear ();
  buttons_.clear ();
  dropdown_names_.clear ();
  dropdowns_.clear ();
  slider_names_.clear ();
  sliders_.clear ();
  mode_A_map_.clear ();
  mode_B_map_.clear ();
  data_mode_dropdown_selection_on_.clear ();
  data_mode_dropdown_selection_off_.clear ();
  split_mode_dropdown_selection_on_.clear ();
  split_mode_dropdown_selection_off_.clear ();
  rx_A_selection_.clear ();
  rx_B_selection_.clear ();
  current_radio_ = 0;
  vfo_count_ = 0;
  vfo_A_button_ = -1;
  vfo_B_button_ = -1;
  vfo_toggle_button_ = -1;
  mode_A_dropdown_ = -1;
  mode_B_dropdown_ = -1;
  data_mode_toggle_button_ = -1;
  data_mode_on_button_ = -1;
  data_mode_off_button_ = -1;
  data_mode_dropdown_ = -1;
  split_mode_button_ = -1;
  split_mode_dropdown_ = -1;
  split_mode_dropdown_write_only_ = false;
  split_off_button_ = -1;
  tx_A_button_ = -1;
  tx_B_button_ = -1;
  rx_A_button_ = -1;
  rx_B_button_ = -1;
  receiver_dropdown_ = -1;
  ptt_button_ = -1;
  alt_ptt_button_ = -1;
  reversed_ = false;
  hrd_diag (QStringLiteral ("startup begin server='%1' usePtt=%2 audioSource=%3")
            .arg (server_)
            .arg (use_for_ptt_ ? 1 : 0)
            .arg (static_cast<int> (audio_source_)));

  if (wrapped_) wrapped_->start (0);

  // HRD's TCP server on Windows is normally IPv4-only even when "localhost"
  // resolves to ::1 first. Keep this aligned with the diagnostic probe and
  // DXLab, otherwise Decodium can try a healthy HRD install through the wrong
  // loopback family.
  auto server_details = network_server_lookup (server_, 7809u, QHostAddress::LocalHost, QAbstractSocket::IPv4Protocol);
  if (!hrd_)
    {
      hrd_ = new QTcpSocket {this}; // QObject takes ownership
    }
  auto const host = std::get<0> (server_details);
  auto const port = std::get<1> (server_details);
  auto const host_text = host.toString ();
  CAT_INFO ("HRD TCP connecting to" << host_text << port);
  hrd_diag (QStringLiteral ("tcp connect host=%1 port=%2 state=%3")
            .arg (host_text)
            .arg (port)
            .arg (hrd_socket_state_name (hrd_)));
  hrd_->connectToHost (host, port);
  if (!hrd_->waitForConnected (hrd_connect_timeout_ms))
    {
      CAT_ERROR ("failed to connect:" <<  hrd_->errorString ());
      hrd_diag (QStringLiteral ("tcp connect failed host=%1 port=%2 state=%3 error=%4")
                .arg (host_text)
                .arg (port)
                .arg (hrd_socket_state_name (hrd_))
                .arg (hrd_->errorString ()));
      throw error {tr ("Failed to connect to Ham Radio Deluxe\n") + hrd_->errorString ()};
    }
  CAT_INFO ("HRD TCP connected to" << host_text << port);
  hrd_diag (QStringLiteral ("tcp connected host=%1 port=%2 local=%3:%4")
            .arg (host_text)
            .arg (port)
            .arg (hrd_->localAddress ().toString ())
            .arg (hrd_->localPort ()));

  if (none == protocol_)
    {
      protocol_ = v5;	// try this first (works for v6 too)
      bool accepted {false};
      for (auto const& probe_command : {QStringLiteral ("get id"), QStringLiteral ("get context")})
        {
          CAT_INFO ("HRD protocol probe v5 starting");
          hrd_diag (QStringLiteral ("protocol probe v5 start command='%1'").arg (probe_command));
          try
            {
              auto probe_id = send_command (probe_command, false, false);
              CAT_INFO ("HRD protocol probe v5 accepted:" << probe_id);
              hrd_diag (QStringLiteral ("protocol probe v5 accepted command='%1' reply='%2'")
                        .arg (probe_command, hrd_preview (probe_id)));
              accepted = true;
              break;
            }
          catch (error const& e)
            {
              CAT_ERROR ("HRD protocol probe v5 failed:" << e.what ());
              hrd_diag (QStringLiteral ("protocol probe v5 failed command='%1': %2")
                        .arg (probe_command, QString::fromUtf8 (e.what ())));
            }
        }
      if (!accepted)
        {
          protocol_ = none;
        }
    }

  if (none == protocol_)
    {
      hrd_->close ();

      protocol_ = v4;		// try again with older protocol
      CAT_INFO ("HRD TCP reconnecting for protocol v4 to" << host_text << port);
      hrd_diag (QStringLiteral ("tcp reconnect for protocol v4 host=%1 port=%2")
                .arg (host_text)
                .arg (port));
      hrd_->connectToHost (host, port);
      if (!hrd_->waitForConnected (hrd_connect_timeout_ms))
        {
          CAT_ERROR ("failed to connect:" <<  hrd_->errorString ());
          hrd_diag (QStringLiteral ("tcp reconnect v4 failed host=%1 port=%2 state=%3 error=%4")
                    .arg (host_text)
                    .arg (port)
                    .arg (hrd_socket_state_name (hrd_))
                    .arg (hrd_->errorString ()));
          throw error {tr ("Failed to connect to Ham Radio Deluxe\n") + hrd_->errorString ()};
        }

      bool accepted {false};
      QString last_error;
      for (auto const& probe_command : {QStringLiteral ("get id"), QStringLiteral ("get context")})
        {
          CAT_INFO ("HRD protocol probe v4 starting");
          hrd_diag (QStringLiteral ("protocol probe v4 start command='%1'").arg (probe_command));
          try
            {
              auto probe_id = send_command (probe_command, false, false);
              CAT_INFO ("HRD protocol probe v4 accepted:" << probe_id);
              hrd_diag (QStringLiteral ("protocol probe v4 accepted command='%1' reply='%2'")
                        .arg (probe_command, hrd_preview (probe_id)));
              accepted = true;
              break;
            }
          catch (error const& e)
            {
              last_error = QString::fromUtf8 (e.what ());
              CAT_ERROR ("HRD protocol probe v4 failed:" << e.what ());
              hrd_diag (QStringLiteral ("protocol probe v4 failed command='%1': %2")
                        .arg (probe_command, last_error));
            }
        }
      if (!accepted)
        {
          throw error {last_error.isEmpty ()
                         ? tr ("Ham Radio Deluxe failed protocol probe using get id/get context")
                         : last_error};
        }
    }

  QFile HRD_info_file {QDir {QStandardPaths::writableLocation (QStandardPaths::AppLocalDataLocation)}.absoluteFilePath ("HRD Interface Information.txt")};
  if (!HRD_info_file.open (QFile::WriteOnly | QFile::Text | QFile::Truncate))
    {
      throw error {tr ("Failed to open file \"%1\": %2.").arg (HRD_info_file.fileName ()).arg (HRD_info_file.errorString ())};
    }
  QTextStream HRD_info {&HRD_info_file};

  auto id = send_command ("get id", false, false);
  auto version = send_command ("get version", false, false);

  CAT_INFO ("Id: " << id << "Version: " << version);
  HRD_info << "Id: " << id << "\n";
  HRD_info << "Version: " << version << "\n";

  auto radios = send_command ("get radios", false, false).trimmed ().split (',', SkipEmptyParts);
  if (radios.isEmpty ())
    {
      CAT_ERROR ("no rig found");
      throw error {tr ("Ham Radio Deluxe: no rig found")};
    }

  HRD_info << "Radios:\n";
  Q_FOREACH (auto const& radio, radios)
    {
      HRD_info << "\t" << radio << "\n";
      auto entries = radio.trimmed ().split (':', SkipEmptyParts);
      if (entries.size () < 2)
        {
          CAT_ERROR ("malformed HRD radio entry:" << radio);
          hrd_diag (QStringLiteral ("malformed radio entry raw='%1'").arg (hrd_preview (radio)));
          continue;
        }
      radios_.push_back (std::forward_as_tuple (entries[0].toUInt (), entries[1]));
    }
  if (radios_.empty ())
    {
      CAT_ERROR ("no parseable rig found");
      hrd_diag (QStringLiteral ("no parseable radio entries"));
      throw error {tr ("Ham Radio Deluxe: no rig found")};
    }

  CAT_TRACE ("radios:-");
  Q_FOREACH (auto const& radio, radios_)
    {
      CAT_TRACE ("\t[" << std::get<0> (radio) << "] " << std::get<1> (radio));
    }

  auto current_radio_name = send_command ("get radio", false, false);
  HRD_info << "Current radio: " << current_radio_name << "\n";
  hrd_diag (QStringLiteral ("radio inventory count=%1 current='%2'")
            .arg (static_cast<int> (radios_.size ()))
            .arg (hrd_preview (current_radio_name)));
  if (current_radio_name.isEmpty ())
    {
      CAT_ERROR ("no rig found");
      throw error {tr ("Ham Radio Deluxe: no rig found")};
    }
  auto const normalized_current = hrd_normalized_radio_name (current_radio_name);
  auto radio_name_matches = [&current_radio_name, &normalized_current] (RadioMap::value_type const& radio)
    {
      return std::get<1> (radio) == current_radio_name
          || hrd_normalized_radio_name (std::get<1> (radio)) == normalized_current;
    };

  std::vector<RadioMap::iterator> matching_radios;
  for (auto it = radios_.begin (); it != radios_.end (); ++it)
    {
      if (radio_name_matches (*it))
        {
          matching_radios.push_back (it);
        }
    }

  auto current_radio_iter = matching_radios.empty () ? radios_.end () : matching_radios.front ();
  QString current_context_reply;
  unsigned current_context_id {0};
  if (matching_radios.size () > 1)
    {
      try
        {
          current_context_reply = send_command (QStringLiteral ("get context"), false, false);
          current_context_id = hrd_context_id_from_reply (current_context_reply);
          HRD_info << "Current context: " << current_context_reply << "\n";
          hrd_diag (QStringLiteral ("current context reply='%1' parsed=%2")
                    .arg (hrd_preview (current_context_reply))
                    .arg (current_context_id));
        }
      catch (error const& e)
        {
          hrd_diag (QStringLiteral ("get context unavailable while selecting radio: %1")
                    .arg (QString::fromUtf8 (e.what ())));
        }
    }

  if (current_context_id)
    {
      auto context_iter = std::find_if (radios_.begin (), radios_.end (), [current_context_id] (RadioMap::value_type const& radio)
                                        {
                                          return std::get<0> (radio) == current_context_id;
                                        });
      if (context_iter != radios_.end ())
        {
          if (radio_name_matches (*context_iter))
            {
              current_radio_iter = context_iter;
            }
          else
            {
              hrd_diag (QStringLiteral ("current context id=%1 name='%2' does not match current radio name='%3'; keeping name match")
                        .arg (current_context_id)
                        .arg (hrd_preview (std::get<1> (*context_iter)))
                        .arg (hrd_preview (current_radio_name)));
            }
        }
      else
        {
          hrd_diag (QStringLiteral ("current context id=%1 not found in radio inventory")
                    .arg (current_context_id));
        }
    }

  if (matching_radios.size () > 1 && current_radio_iter != radios_.end ())
    {
      hrd_diag (QStringLiteral ("duplicate HRD radio name '%1' matches=%2 selected context id=%3")
                .arg (hrd_preview (current_radio_name))
                .arg (static_cast<int> (matching_radios.size ()))
                .arg (std::get<0> (*current_radio_iter)));
    }
  if (current_radio_iter == radios_.end ())
    {
      CAT_ERROR ("current HRD radio missing from inventory:" << current_radio_name);
      // Strict match (default true, restored in 1.0.184): refuse the silent fallback to
      // the first inventory radio introduced in 1.0.176 upstream (b1b2ec9). When the
      // configured radio is no longer current in HRD, fail loudly instead of driving a
      // different rig without telling the user.
      QSettings strictSettings (QSettings::IniFormat, QSettings::UserScope, QStringLiteral ("Decodium"), QStringLiteral ("Decodium3"));
      strictSettings.beginGroup (QStringLiteral ("Transceiver"));
      bool const strict_radio_match = strictSettings.value (QStringLiteral ("hrdStrictRadioMatch"), true).toBool ();
      strictSettings.endGroup ();
      if (strict_radio_match)
        {
          hrd_diag (QStringLiteral ("current radio missing from inventory current='%1'; strict match enabled, aborting")
                    .arg (hrd_preview (current_radio_name)));
          throw error {tr ("Ham Radio Deluxe: rig has disappeared or changed")};
        }
      current_radio_iter = radios_.begin ();
      hrd_diag (QStringLiteral ("current radio missing from inventory current='%1'; strict match disabled, using first inventory context id=%2 name='%3'")
                .arg (hrd_preview (current_radio_name))
                .arg (std::get<0> (*current_radio_iter))
                .arg (hrd_preview (std::get<1> (*current_radio_iter))));
    }
  current_radio_ = std::get<0> (*current_radio_iter);
  hrd_diag (QStringLiteral ("selected radio context id=%1 name='%2'")
            .arg (current_radio_)
            .arg (hrd_preview (current_radio_name)));

  vfo_count_ = send_command ("get vfo-count").toUInt ();
  HRD_info << "VFO count: " << vfo_count_ << "\n";
  CAT_TRACE ("vfo count:" << vfo_count_);

  buttons_ = send_command ("get buttons").trimmed ().split (',', SkipEmptyParts).replaceInStrings (" ", "~");
  CAT_TRACE ("HRD Buttons: " << buttons_.join (", "));
  HRD_info << "Buttons: {" << buttons_.join (", ") << "}\n";

  dropdown_names_ = send_command ("get dropdowns").trimmed ().split (',', SkipEmptyParts);
  CAT_TRACE ("Dropdowns:");
  HRD_info << "Dropdowns:\n";
  Q_FOREACH (auto const& dd, dropdown_names_)
    {
      auto selections = send_command ("get dropdown-list {" + dd + "}").trimmed ().split (',');
      CAT_TRACE ("\t" << dd << ": {" << selections.join (", ") << "}");
      HRD_info << "\t" << dd << ": {" << selections.join (", ") << "}\n";
      dropdowns_[dd] = selections;
    }

  slider_names_ = send_command ("get sliders").trimmed ().split (',', SkipEmptyParts).replaceInStrings (" ", "~");
  CAT_TRACE ("Sliders:-");
  HRD_info << "Sliders:\n";
  Q_FOREACH (auto const& s, slider_names_)
    {
      auto range = send_command ("get slider-range " + current_radio_name + " " + s).trimmed ().split (',', SkipEmptyParts);
      CAT_TRACE ("\t" << s << ": {" << range.join (", ") << "}");
      HRD_info << "\t" << s << ": {" << range.join (", ") << "}\n";
      sliders_[s] = range;
    }

  // set RX VFO
  rx_A_button_ = find_button (QRegularExpression ("^(RX~A)$"));
  rx_B_button_ = find_button (QRegularExpression ("^(RX~B)$"));

  // select VFO (sometime set as well)
  vfo_A_button_ = find_button (QRegularExpression ("^(VFO~A|Main)$"));
  vfo_B_button_ = find_button (QRegularExpression ("^(VFO~B|Sub)$"));

  vfo_toggle_button_ = find_button (QRegularExpression ("^(A~/~B|VFO~A/B)$"));

  split_mode_button_ = find_button (QRegularExpression ("^(Spl~On|Spl_On|Split|Split~On)$"));
  split_off_button_ = find_button (QRegularExpression ("^(Spl~Off|Spl_Off|Split~Off)$"));

  if ((split_mode_dropdown_ = find_dropdown (QRegularExpression ("^(Split)$"))) >= 0)
    {
      split_mode_dropdown_selection_on_ = find_dropdown_selection (split_mode_dropdown_, QRegularExpression ("^(On)$"));
      split_mode_dropdown_selection_off_ = find_dropdown_selection (split_mode_dropdown_, QRegularExpression ("^(Off)$"));
    }
  else if ((receiver_dropdown_ = find_dropdown (QRegularExpression ("^Receiver$"))) >= 0)
    {
      rx_A_selection_ = find_dropdown_selection (receiver_dropdown_, QRegularExpression ("^(RX / Off)$"));
      rx_B_selection_ = find_dropdown_selection (receiver_dropdown_, QRegularExpression ("^(Mute / RX)$"));
    }

  tx_A_button_ = find_button (QRegularExpression ("^(TX~main|TX~-~A|TX~A)$"));
  tx_B_button_ = find_button (QRegularExpression ("^(TX~sub|TX~-~B|TX~B)$"));

  if ((mode_A_dropdown_ = find_dropdown (QRegularExpression ("^(Main Mode|Mode|Mode A)$"))) >= 0)
    {
      map_modes (mode_A_dropdown_, &mode_A_map_);
    }
  else
    {
      Q_ASSERT (mode_A_dropdown_ <= 0);
    }

  if ((mode_B_dropdown_ = find_dropdown (QRegularExpression ("^(Sub Mode|Mode B)$"))) >= 0)
    {
      map_modes (mode_B_dropdown_, &mode_B_map_);
    }

  // Can't do this with ^Data$ as the button name because some Kenwood
  // rigs have a "Data" button which is for turning the DSP on and off
  // so we must filter by rig name as well
  if (current_radio_name.startsWith ("IC")) // works with Icom transceivers
    {
      data_mode_toggle_button_ = find_button (QRegularExpression ("^(Data)$"));
    }

  data_mode_on_button_ = find_button (QRegularExpression ("^(DATA-ON\\(mid\\))$"));
  data_mode_off_button_ = find_button (QRegularExpression ("^(DATA-OFF)$"));

  // Some newer Icoms have a Data drop down with (Off,On,D1,D2,D3)
  // Some newer Icoms have a Data drop down with (Off,D1,D2,D3)
  // Some newer Icoms (IC-7300) have a Data drop down with
  // (Off,,D1-FIL1,D1-FIL2,D1-FIL3) the missing value counts as an
  // index value - I think it is a drop down separator line - this
  // appears to be an HRD defect and we cannot work around it
  if ((data_mode_dropdown_ = find_dropdown (QRegularExpression ("^(Data)$"))) >= 0)
    {
      auto const data_mode_generic_on =
        find_dropdown_selection (data_mode_dropdown_, QRegularExpression ("^(On)$"));
      auto const data_mode_profile_on =
        find_dropdown_selection (data_mode_dropdown_, QRegularExpression ("^(Data1|D1|D1-FIL1)$"));
      data_mode_dropdown_selection_off_ = find_dropdown_selection (data_mode_dropdown_, QRegularExpression ("^(Off)$"));

      for (auto const selection : data_mode_generic_on)
        {
          prefer_data_mode_dropdown_selection (selection);
        }
      for (auto const selection : data_mode_profile_on)
        {
          prefer_data_mode_dropdown_selection (selection);
        }

      // Prefer the user's active Icom data profile when it is a concrete
      // profile. On IC-7100 HRD accepts "Data On" but reports "Data Off"
      // again as soon as PTT starts; the stable setting in the tap is "D1".
      if (data_mode_dropdown_selection_off_.size ())
        {
          try
            {
              auto const current_data_selection = get_dropdown (data_mode_dropdown_);
              if (current_data_selection >= 0
                  && current_data_selection != data_mode_dropdown_selection_off_.front ()
                  && data_mode_generic_on.cend () == std::find (data_mode_generic_on.cbegin (),
                                                                data_mode_generic_on.cend (),
                                                                current_data_selection))
                {
                  prefer_data_mode_dropdown_selection (current_data_selection);
                }
            }
          catch (error const& e)
            {
              hrd_diag (QStringLiteral ("unable to read initial Data dropdown selection: %1")
                        .arg (QString::fromUtf8 (e.what ())));
            }
        }
    }

  ptt_button_ = find_button (QRegularExpression ("^(TX)$"));
  alt_ptt_button_ = find_button (QRegularExpression ("^(TX~Alt|TX~Data)$"));

  if (!cw_mode_active () && vfo_count_ == 1 && ((vfo_B_button_ >= 0 && vfo_A_button_ >= 0) || vfo_toggle_button_ >= 0))
    {
      // put the rig into a known state for tricky cases like Icoms

      auto f = send_command ("get frequency").toUInt ();
      auto m = get_data_mode (lookup_mode (get_dropdown (mode_A_dropdown_), mode_A_map_));
      set_button (vfo_B_button_ >= 0 ? vfo_B_button_ : vfo_toggle_button_);
      auto fo = send_command ("get frequency").toUInt ();
      update_other_frequency (fo);
      auto mo = get_data_mode (lookup_mode (get_dropdown (mode_A_dropdown_), mode_A_map_));
      set_button (vfo_A_button_ >= 0 ? vfo_A_button_ : vfo_toggle_button_);
      if (f != fo || m != mo)
        {
          // we must have started with A/MAIN
          update_rx_frequency (f);
          update_mode (m);
        }
      else
        {
          update_rx_frequency (send_command ("get frequency").toUInt ());
          update_mode (get_data_mode (lookup_mode (get_dropdown (mode_A_dropdown_), mode_A_map_)));
        }
    }

  int resolution {0};
  auto f = send_command ("get frequency").toUInt ();
  if (!cw_mode_active () && f && !(f % 10))
    {
      auto test_frequency = f - f % 100 + 55;
      send_simple_command ("set frequency-hz " + QString::number (test_frequency));
      auto new_frequency = send_command ("get frequency").toUInt ();
      switch (static_cast<Radio::FrequencyDelta> (new_frequency - test_frequency))
        {
        case -5: resolution = -1; break;  // 10Hz truncated
        case 5: resolution = 1; break;    // 10Hz rounded
        case -15: resolution = -2; break; // 20Hz truncated
        case -55: resolution = -2; break; // 100Hz truncated
        case 45: resolution = 2; break;   // 100Hz rounded
        }
      if (1 == resolution)      // may be 20Hz rounded
        {
          test_frequency = f - f % 100 + 51;
          send_simple_command ("set frequency-hz " + QString::number (test_frequency));
          new_frequency = send_command ("get frequency").toUInt ();
          if (9 == static_cast<Radio::FrequencyDelta> (new_frequency - test_frequency))
            {
              resolution = 2;   // 20Hz rounded
            }
        }
      send_simple_command ("set frequency-hz " + QString::number (f));
    }
  hrd_diag (QStringLiteral ("startup complete ms=%1 protocol=%2 vfoCount=%3 buttons=%4 dropdowns=%5 sliders=%6 resolution=%7")
            .arg (startup_timer.elapsed ())
            .arg (hrd_protocol_name (protocol_))
            .arg (vfo_count_)
            .arg (buttons_.size ())
            .arg (dropdown_names_.size ())
            .arg (slider_names_.size ())
            .arg (resolution));
  return resolution;
}

void HRDTransceiver::do_stop ()
{
  if (hrd_)
    {
      hrd_->close ();
    }

  if (wrapped_) wrapped_->stop ();
  CAT_TRACE ("stopped" << state () << "reversed" << reversed_);
}

int HRDTransceiver::find_button (QRegularExpression const& re) const
{
  return buttons_.indexOf (re);
}

int HRDTransceiver::find_dropdown (QRegularExpression const& re) const
{
  return dropdown_names_.indexOf (re);
}

std::vector<int> HRDTransceiver::find_dropdown_selection (int dropdown, QRegularExpression const& re) const
{
  std::vector<int> indices;
  auto list = dropdowns_.value (dropdown_names_.value (dropdown));
  int index {0};
  while (-1 != (index = list.lastIndexOf (re, index - 1)))
    {
      // search backwards because more specialized modes tend to be
      // later in list
      indices.push_back (index);
      if (!index)
        {
          break;
        }
    }
  return indices;
}

void HRDTransceiver::map_modes (int dropdown, ModeMap *map)
{
  // order matters here (both in the map and in the regexps)
  auto with_fallback = [] (std::vector<int> selections, std::vector<int> fallback)
    {
      selections.insert (selections.end (), fallback.cbegin (), fallback.cend ());
      return selections;
    };
  auto usb_selection = find_dropdown_selection (dropdown, QRegularExpression ("^(USB\\(N\\)|USB)$"));
  auto lsb_selection = find_dropdown_selection (dropdown, QRegularExpression ("^(LSB\\(N\\)|LSB)$"));
  auto fm_selection = find_dropdown_selection (dropdown, QRegularExpression ("^(FM|FM\\(N\\)|FM-N|WFM)$"));

  map->push_back (std::forward_as_tuple (CW, find_dropdown_selection (dropdown, QRegularExpression ("^(CW|CW\\(N\\)|CW-LSB|CWL)$"))));
  map->push_back (std::forward_as_tuple (CW_R, find_dropdown_selection (dropdown, QRegularExpression ("^(CW-R|CW-R\\(N\\)|CW|CW-USB|CWU)$"))));
  map->push_back (std::forward_as_tuple (LSB, lsb_selection));
  map->push_back (std::forward_as_tuple (USB, usb_selection));
  map->push_back (std::forward_as_tuple (DIG_U, with_fallback (find_dropdown_selection (dropdown, QRegularExpression ("^(DIG|DIGU|USB-D|USB-D[123]|DATA-U|DATA-USB|PKT-U|DATA|AFSK|USER-U)$")), usb_selection)));
  map->push_back (std::forward_as_tuple (DIG_L, with_fallback (find_dropdown_selection (dropdown, QRegularExpression ("^(DIG|DIGL|LSB-D|LSB-D[123]|DATA-L|DATA-LSB|PKT-L|DATA-R|USER-L)$")), lsb_selection)));
  map->push_back (std::forward_as_tuple (FSK, find_dropdown_selection (dropdown, QRegularExpression ("^(DIG|FSK|RTTY|RTTY-LSB)$"))));
  map->push_back (std::forward_as_tuple (FSK_R, find_dropdown_selection (dropdown, QRegularExpression ("^(DIG|FSK-R|RTTY-R|RTTY|RTTY-USB)$"))));
  map->push_back (std::forward_as_tuple (AM, find_dropdown_selection (dropdown, QRegularExpression ("^(AM|DSB|SAM|DRM)$"))));
  map->push_back (std::forward_as_tuple (FM, fm_selection));
  map->push_back (std::forward_as_tuple (DIG_FM, with_fallback (find_dropdown_selection (dropdown, QRegularExpression ("^(FM-D|FM-D[123]|DATA-FM|PKT-FM|PKT|DATA\\(FM\\))$")), fm_selection)));

  CAT_TRACE ("for dropdown" << dropdown_names_[dropdown]);
  std::for_each (map->begin (), map->end (), [this, dropdown] (ModeMap::value_type const& item)
                 {
                   auto const& rhs = std::get<1> (item);
                   CAT_TRACE ('\t' << std::get<0> (item) << "<->" << (rhs.size () ? dropdowns_[dropdown_names_[dropdown]][rhs.front ()] : "None"));
                 });
}

int HRDTransceiver::lookup_mode (MODE mode, ModeMap const& map) const
{
  auto it = std::find_if (map.begin (), map.end (), [mode] (ModeMap::value_type const& item) {return std::get<0> (item) == mode;});
  if (map.end () == it)
    {
      throw error {tr ("Ham Radio Deluxe: rig doesn't support mode")};
    }
  auto const& selections = std::get<1> (*it);
  if (selections.empty ())
    {
      throw error {tr ("Ham Radio Deluxe: rig doesn't support mode")};
    }
  return selections.front ();
}

auto HRDTransceiver::lookup_mode (int mode, ModeMap const& map) const -> MODE
{
  if (mode < 0)
    {
      return UNK;               // no mode dropdown
    }

  auto it = std::find_if (map.begin (), map.end (), [mode] (ModeMap::value_type const& item)
                          {
                            auto const& indices = std::get<1> (item);
                            return indices.cend () != std::find (indices.cbegin (), indices.cend (), mode);
                          });
  if (map.end () == it)
    {
      throw error {tr ("Ham Radio Deluxe: sent an unrecognised mode")};
    }
  return std::get<0> (*it);
}

bool HRDTransceiver::set_mode_dropdown (int dropdown, ModeMap const& map, MODE mode)
{
  if (dropdown < 0 || UNK == mode)
    {
      return false;
    }

  auto const desired_selection = lookup_mode (mode, map);
  if (hrd_is_data_mode (mode))
    {
      auto const carrier_mode = hrd_data_carrier_mode (mode);
      int carrier_selection {-1};
      try
        {
          carrier_selection = lookup_mode (carrier_mode, map);
        }
      catch (error const&)
        {
          carrier_selection = -1;
        }

      // Some HRD radio profiles do not expose USB-D/DATA-U in the Mode
      // dropdown. They expose plain USB plus a separate Data control. In that
      // case selecting the fallback USB item creates a visible USB -> USB-D
      // bounce on Icom rigs. If the carrier is already correct, leave the Mode
      // dropdown alone and only assert the Data control.
      if (carrier_selection >= 0 && desired_selection == carrier_selection)
        {
          int current_selection {-1};
          try
            {
              current_selection = get_dropdown (dropdown);
            }
          catch (error const&)
            {
              current_selection = -1;
            }
          if (current_selection == carrier_selection)
            {
              hrd_diag (QStringLiteral ("skipping carrier fallback mode write for Data mode %1 on dropdown %2 selection=%3")
                        .arg (mode)
                        .arg (dropdown_names_.value (dropdown))
                        .arg (carrier_selection));
              return false;
            }

          try
            {
              auto const current_mode = lookup_mode (current_selection, map);
              if (hrd_data_carrier_matches (mode, current_mode))
                {
                  hrd_diag (QStringLiteral ("skipping carrier-equivalent mode write for Data mode %1 currentMode=%2 dropdown=%3")
                            .arg (mode)
                            .arg (current_mode)
                            .arg (dropdown_names_.value (dropdown)));
                  return false;
                }
            }
          catch (error const&)
            {
              // Fall through and set the dropdown explicitly. This matches the
              // previous behaviour for unrecognised HRD mode values.
            }

          // If the carrier really must change, keep DATA latched before the
          // carrier write as well as after it. This avoids clearing the data
          // profile on HRD/Icom combinations where Data is a separate control.
          set_data_mode (mode);
        }
    }

  set_dropdown (dropdown, desired_selection);
  return true;
}

int HRDTransceiver::get_dropdown (int dd)
{
  if (dd < 0)
    {
      return -1;                // no dropdown to interrogate
    }

  auto dd_name = dropdown_names_.value (dd);
  auto reply = send_command ("get dropdown-text {" + dd_name + "}");
  auto colon_index = reply.indexOf (':');

  if (colon_index < 0)
    {
      return -1;
    }

  Q_ASSERT (reply.left (colon_index).trimmed () == dd_name);
  return dropdowns_.value (dropdown_names_.value (dd)).indexOf (reply.mid (colon_index + 1).trimmed ());
}

void HRDTransceiver::set_dropdown (int dd, int value)
{
  auto dd_name = dropdown_names_.value (dd);
  if (value >= 0)
    {
      send_simple_command ("set dropdown " + dd_name.replace (' ', '~') + ' ' + dropdowns_.value (dd_name).value (value).replace (' ', '~') + ' ' + QString::number (value));
    }
  else
    {
      CAT_ERROR ("item" << value << "not found in" << dd_name);
      throw error {tr ("Ham Radio Deluxe: item not found in %1 dropdown list").arg (dd_name)};
    }
}

void HRDTransceiver::do_ptt (bool on)
{
  CAT_TRACE (on);
  if (on)
    {
      auto ptt_mode = state ().mode ();
      auto const now_ms = QDateTime::currentMSecsSinceEpoch ();
      if (!hrd_is_data_mode (ptt_mode)
          && pending_data_mode_ != UNK
          && now_ms <= pending_data_mode_until_ms_)
        {
          ptt_mode = pending_data_mode_;
        }
      if (hrd_is_data_mode (ptt_mode))
        {
          hrd_diag (QStringLiteral ("PTT data-mode guard mode=%1").arg (ptt_mode));
          set_data_mode (ptt_mode);
        }
    }
  if (use_for_ptt_)
    {
      if (alt_ptt_button_ >= 0 && TransceiverFactory::TX_audio_source_rear == audio_source_)
        {
          set_button (alt_ptt_button_, on);
        }
      else if (ptt_button_ >= 0)
        {
          set_button (ptt_button_, on);
        }
      // else
      // allow for pathological HRD rig interfaces that don't do
      // PTT by simply not even trying
    }
  else
    {
      Q_ASSERT (wrapped_);
      TransceiverState new_state {wrapped_->state ()};
      new_state.ptt (on);
      wrapped_->set (new_state, 0);
    }
  update_PTT (on);
}

void HRDTransceiver::set_button (int button_index, bool checked)
{
  if (button_index >= 0)
    {
      send_simple_command ("set button-select " + buttons_.value (button_index) + (checked ? " 1" : " 0"));
      if (button_index == rx_A_button_ || button_index == rx_B_button_)
        {
          QThread::msleep (yaesu_delay);
        }
    }
  else
    {
      CAT_ERROR ("invalid button");
      throw error {tr ("Ham Radio Deluxe: button not available")};
    }
}

void HRDTransceiver::prefer_data_mode_dropdown_selection (int selection)
{
  if (selection < 0)
    {
      return;
    }

  auto const existing = std::find (data_mode_dropdown_selection_on_.begin (),
                                   data_mode_dropdown_selection_on_.end (),
                                   selection);
  if (data_mode_dropdown_selection_on_.end () == existing)
    {
      data_mode_dropdown_selection_on_.insert (data_mode_dropdown_selection_on_.begin (), selection);
    }
  else if (data_mode_dropdown_selection_on_.begin () != existing)
    {
      data_mode_dropdown_selection_on_.erase (existing);
      data_mode_dropdown_selection_on_.insert (data_mode_dropdown_selection_on_.begin (), selection);
    }
}

auto HRDTransceiver::protect_pending_data_mode (MODE mode) const -> MODE
{
  if (hrd_is_data_mode (mode)
      || pending_data_mode_ == UNK
      || QDateTime::currentMSecsSinceEpoch () > pending_data_mode_until_ms_)
    {
      return mode;
    }

  return hrd_data_carrier_matches (pending_data_mode_, mode)
       ? pending_data_mode_
       : mode;
}

void HRDTransceiver::set_data_mode (MODE m)
{
  auto const requested_mode = m;
  m = protect_pending_data_mode (m);
  if (m != requested_mode)
    {
      hrd_diag (QStringLiteral ("preserving pending Data mode %1 while HRD reports carrier mode %2")
                .arg (m)
                .arg (requested_mode));
    }

  bool sent_data_command {false};
  if (data_mode_toggle_button_ >= 0)
    {
      switch (m)
        {
        case DIG_U:
        case DIG_L:
        case DIG_FM:
          set_button (data_mode_toggle_button_, true);
          break;
        default:
          set_button (data_mode_toggle_button_, false);
          break;
        }
      sent_data_command = true;
    }
  else if (data_mode_on_button_ >= 0 && data_mode_off_button_ >= 0)
    {
      switch (m)
        {
        case DIG_U:
        case DIG_L:
        case DIG_FM:
          set_button (data_mode_on_button_, true);
          break;
        default:
          set_button (data_mode_off_button_, true);
          break;
        }
      sent_data_command = true;
    }
  else if (data_mode_dropdown_ >= 0
      && data_mode_dropdown_selection_off_.size ()
      && data_mode_dropdown_selection_on_.size ())
    {
      switch (m)
        {
        case DIG_U:
        case DIG_L:
        case DIG_FM:
          set_dropdown (data_mode_dropdown_, data_mode_dropdown_selection_on_.front ());
          break;
        default:
          set_dropdown (data_mode_dropdown_, data_mode_dropdown_selection_off_.front ());
          break;
        }
      sent_data_command = true;
    }

  if (sent_data_command)
    {
      if (hrd_is_data_mode (m))
        {
          pending_data_mode_ = m;
          pending_data_mode_until_ms_ = QDateTime::currentMSecsSinceEpoch () + hrd_data_mode_settle_ms;
        }
      else
        {
          pending_data_mode_ = UNK;
          pending_data_mode_until_ms_ = 0;
        }
    }
}

auto HRDTransceiver::get_data_mode (MODE m) -> MODE
{
  auto const now_ms = QDateTime::currentMSecsSinceEpoch ();
  if (data_mode_dropdown_ >= 0
      && data_mode_dropdown_selection_off_.size ())
    {
      auto selection = get_dropdown (data_mode_dropdown_);
      // can't check for on here as there may be multiple on values so
      // we must rely on the initial parse finding valid on values
      if (selection >= 0 && selection != data_mode_dropdown_selection_off_.front ())
        {
          prefer_data_mode_dropdown_selection (selection);
          switch (m)
            {
            case USB: m = DIG_U; break;
            case LSB: m = DIG_L; break;
            case FM: m = DIG_FM; break;
            default: break;
            }
          // HRD can briefly report the Data dropdown as active and then
          // drop back to Off while PTT is still settling. Keep the guard
          // alive until its timeout instead of clearing it on the first
          // successful readback.
        }
      else if (selection >= 0
               && pending_data_mode_ != UNK
               && now_ms <= pending_data_mode_until_ms_
               && hrd_data_carrier_matches (pending_data_mode_, m))
        {
          if (data_mode_dropdown_selection_on_.size ())
            {
              hrd_diag (QStringLiteral ("HRD reported Data Off while mode %1 is pending on carrier %2; reasserting Data selection %3")
                        .arg (pending_data_mode_)
                        .arg (m)
                        .arg (data_mode_dropdown_selection_on_.front ()));
              set_dropdown (data_mode_dropdown_, data_mode_dropdown_selection_on_.front ());
              pending_data_mode_until_ms_ = now_ms + hrd_data_mode_settle_ms;
            }
          return pending_data_mode_;
        }
    }
  if (pending_data_mode_ != UNK && now_ms > pending_data_mode_until_ms_)
    {
      pending_data_mode_ = UNK;
      pending_data_mode_until_ms_ = 0;
    }
  return m;
}

void HRDTransceiver::do_frequency (Frequency f, MODE m, bool /*no_ignore*/)
{
  m = protect_pending_data_mode (m);
  CAT_TRACE (f << "reversed" << reversed_);
  hrd_diag (QStringLiteral ("QSY RX context=%1 hz=%2 mode=%3 reversed=%4")
            .arg (current_radio_)
            .arg (QString::number (f))
            .arg (m)
            .arg (reversed_ ? 1 : 0));
  if (UNK != m)
    {
      do_mode (m);
    }
  auto fo_string = QString::number (f);
  if (vfo_count_ > 1 && reversed_)
    {
      auto frequencies = send_command ("get frequencies").trimmed ().split ('-', SkipEmptyParts);
      send_simple_command ("set frequencies-hz " + QString::number (frequencies[0].toUInt ()) + ' ' + fo_string);
    }
  else
    {
      send_simple_command ("set frequency-hz " + QString::number (f));
    }
  update_rx_frequency (f);
  if (hrd_is_data_mode (m))
    {
      set_data_mode (m);
    }
}

void HRDTransceiver::do_tx_frequency (Frequency tx, MODE mode, bool /*no_ignore*/)
{
  mode = protect_pending_data_mode (mode);
  CAT_TRACE (tx << "reversed" << reversed_);
  hrd_diag (QStringLiteral ("QSY TX context=%1 hz=%2 mode=%3 reversed=%4")
            .arg (current_radio_)
            .arg (QString::number (tx))
            .arg (mode)
            .arg (reversed_ ? 1 : 0));

  // re-check if reversed VFOs
  bool rx_A {true};
  bool rx_B {false};
  if (receiver_dropdown_ >= 0 && rx_A_selection_.size ())
    {
      auto selection = get_dropdown (receiver_dropdown_);
      rx_A = selection == rx_A_selection_.front ();
      if (!rx_A && rx_B_selection_.size ())
        {
          rx_B = selection == rx_B_selection_.front ();
        }
    }
  else if (vfo_B_button_ >= 0 || rx_B_button_ >= 0)
    {
      rx_A = is_button_checked (rx_A_button_ >= 0 ? rx_A_button_ : vfo_A_button_);
      if (!rx_A)
        {
          rx_B = is_button_checked (rx_B_button_ >= 0 ? rx_B_button_ : vfo_B_button_);
        }
    }
  reversed_ = rx_B;

  bool split {tx != 0};
  if (split)
    {
      if (mode != UNK)
        {
          if (!reversed_ && mode_B_dropdown_ >= 0)
            {
              set_mode_dropdown (mode_B_dropdown_, mode_B_map_, mode);
            }
          else if (reversed_ && mode_B_dropdown_ >= 0)
            {
              set_mode_dropdown (mode_A_dropdown_, mode_A_map_, mode);
            }
          else
            {
              Q_ASSERT (mode_A_dropdown_ >= 0 && ((vfo_A_button_ >=0 && vfo_B_button_ >=0) || vfo_toggle_button_ >= 0));

              if (rx_B_button_ >= 0)
                {
                  set_button (reversed_ ? rx_A_button_ : rx_B_button_);
                  set_mode_dropdown (mode_A_dropdown_, mode_A_map_, mode);
                  set_data_mode (mode);
                  set_button (reversed_ ? rx_B_button_ : rx_A_button_);
                }
              else if (receiver_dropdown_ >= 0
                       && rx_A_selection_.size () && rx_B_selection_.size ())
                {
                  set_dropdown (receiver_dropdown_, (reversed_ ? rx_A_selection_ : rx_B_selection_).front ());
                  set_mode_dropdown (mode_A_dropdown_, mode_A_map_, mode);
                  set_data_mode (mode);
                  set_dropdown (receiver_dropdown_, (reversed_ ? rx_B_selection_ : rx_A_selection_).front ());
                }
              else if (vfo_count_ > 1 && ((vfo_A_button_ >=0 && vfo_B_button_ >=0) || vfo_toggle_button_ >= 0))
                {
                  set_button (vfo_A_button_ >= 0 ? (reversed_ ? vfo_A_button_ : vfo_B_button_) : vfo_toggle_button_);
                  set_mode_dropdown (mode_A_dropdown_, mode_A_map_, mode);
                  set_data_mode (mode);
                  set_button (vfo_A_button_ >= 0 ? (reversed_ ? vfo_B_button_ : vfo_A_button_) : vfo_toggle_button_);
                }
              // else Tx VFO mode gets set with frequency below or we
              // don't have a way of setting it so we assume it is
              // always the same as the Rx VFO mode
            }
        }

      auto fo_string = QString::number (tx);
      if (reversed_)
        {
          Q_ASSERT (vfo_count_ > 1);

          auto frequencies = send_command ("get frequencies").trimmed ().split ('-', SkipEmptyParts);
          send_simple_command ("set frequencies-hz " + fo_string + ' ' + QString::number (frequencies[1].toUInt ()));
        }
      else
        {
          if (vfo_count_ > 1)
            {
              auto frequencies = send_command ("get frequencies").trimmed ().split ('-', SkipEmptyParts);
              send_simple_command ("set frequencies-hz " + QString::number (frequencies[0].toUInt ()) + ' ' + fo_string);
            }
          else if ((vfo_B_button_ >= 0 && vfo_A_button_ >= 0) || vfo_toggle_button_ >= 0)
            {
              // we rationalise the modes here as well as the frequencies
              set_button (vfo_B_button_ >= 0 ? vfo_B_button_ : vfo_toggle_button_);
              send_simple_command ("set frequency-hz " + fo_string);
              if (mode != UNK && mode_B_dropdown_ < 0)
                {
                  // do this here rather than later so we only
                  // toggle/switch VFOs once
                  set_mode_dropdown (mode_A_dropdown_, mode_A_map_, mode);
                  set_data_mode (mode);
                }
              set_button (vfo_A_button_ >= 0 ? vfo_A_button_ : vfo_toggle_button_);
            }
        }
    }
  update_other_frequency (tx);
  if (hrd_is_data_mode (mode))
    {
      set_data_mode (mode);
    }

  if (split_mode_button_ >= 0)
    {
      if (split_off_button_ >= 0 && !split)
        {
          set_button (split_off_button_);
        }
      else
        {
          set_button (split_mode_button_, split);
        }
    }
  else if (split_mode_dropdown_ >= 0
           && split_mode_dropdown_selection_off_.size ()
           && split_mode_dropdown_selection_on_.size ())
    {
      set_dropdown (split_mode_dropdown_, split ? split_mode_dropdown_selection_on_.front () : split_mode_dropdown_selection_off_.front ());
    }
  else if (vfo_A_button_ >= 0 && vfo_B_button_ >= 0 && tx_A_button_ >= 0 && tx_B_button_ >= 0)
    {
      if (split)
        {
          if (reversed_ != is_button_checked (tx_A_button_))
            {
              if (rx_A_button_ >= 0 && rx_B_button_ >= 0)
                {
                  set_button (reversed_ ? rx_B_button_ : rx_A_button_);
                }
              else if (receiver_dropdown_ >= 0
                       && rx_A_selection_.size () && rx_B_selection_.size ())
                {
                  set_dropdown (receiver_dropdown_, (reversed_ ? rx_B_selection_ : rx_A_selection_).front ());
                }
              else
                {
                  set_button (reversed_ ? vfo_B_button_ : vfo_A_button_);
                }
              set_button (reversed_ ? tx_A_button_ : tx_B_button_);
            }
        }
      else
        {
          if (reversed_ != is_button_checked (tx_B_button_))
            {
              if (rx_A_button_ >= 0 && rx_B_button_ >= 0)
                {
                  set_button (reversed_ ? rx_B_button_ : rx_A_button_);
                }
              else if (receiver_dropdown_ >= 0
                       && rx_A_selection_.size () && rx_B_selection_.size ())
                {
                  set_dropdown (receiver_dropdown_, (reversed_ ? rx_B_selection_ : rx_A_selection_).front ());
                }
              else
                {
                  set_button (reversed_ ? vfo_B_button_ : vfo_A_button_);
                }
              set_button (reversed_ ? tx_B_button_ : tx_A_button_);
            }
        }
    }
  update_split (split);
}

void HRDTransceiver::do_mode (MODE mode)
{
  mode = protect_pending_data_mode (mode);
  CAT_TRACE (mode);
  if (reversed_ && mode_B_dropdown_ >= 0)
    {
      set_mode_dropdown (mode_B_dropdown_, mode_B_map_, mode);
    }
  else
    {
      set_mode_dropdown (mode_A_dropdown_, mode_A_map_, mode);
    }
  if (!cw_mode_active () && mode != UNK && state ().split ()) // rationalise mode if split
    {
      if (reversed_)
        {
          if (mode_B_dropdown_ >= 0)
            {
              set_mode_dropdown (mode_A_dropdown_, mode_A_map_, mode);
            }
          else
            {
              Q_ASSERT ((vfo_B_button_ >= 0 && vfo_A_button_ >= 0) || vfo_toggle_button_ >= 0);

              if (rx_B_button_ >= 0)
                {
                  set_button (rx_A_button_);
                  set_mode_dropdown (mode_A_dropdown_, mode_A_map_, mode);
                  set_button (rx_B_button_);
                }
              else if (receiver_dropdown_ >= 0
                       && rx_A_selection_.size () && rx_B_selection_.size ())
                {
                  set_dropdown (receiver_dropdown_, rx_A_selection_.front ());
                  set_mode_dropdown (mode_A_dropdown_, mode_A_map_, mode);
                  set_dropdown (receiver_dropdown_, rx_B_selection_.front ());
                }
              else if (vfo_count_ > 1 && ((vfo_A_button_ >=0 && vfo_B_button_ >=0) || vfo_toggle_button_ >= 0))
                {
                  set_button (vfo_A_button_ >= 0 ? vfo_A_button_ : vfo_toggle_button_);
                  set_mode_dropdown (mode_A_dropdown_, mode_A_map_, mode);
                  set_button (vfo_B_button_ >= 0 ? vfo_B_button_ : vfo_toggle_button_);
                }
              // else Tx VFO mode gets set when Tx VFO frequency is
              // set

              if ( tx_A_button_ >= 0)
                {
                  set_button (tx_A_button_);
                }
            }
        }
      else
        {
          if (mode_B_dropdown_ >= 0)
            {
              set_mode_dropdown (mode_B_dropdown_, mode_B_map_, mode);
            }
          else
            {
              Q_ASSERT ((vfo_B_button_ >= 0 && vfo_A_button_ >= 0) || vfo_toggle_button_ >= 0);

              if (rx_B_button_ >= 0)
                {
                  set_button (rx_B_button_);
                  set_mode_dropdown (mode_A_dropdown_, mode_A_map_, mode);
                  set_button (rx_A_button_);
                }
              else if (receiver_dropdown_ >= 0
                       && rx_A_selection_.size () && rx_B_selection_.size ())
                {
                  set_dropdown (receiver_dropdown_, rx_B_selection_.front ());
                  set_mode_dropdown (mode_A_dropdown_, mode_A_map_, mode);
                  set_dropdown (receiver_dropdown_, rx_A_selection_.front ());
                }
              else if (vfo_count_ > 1 && ((vfo_A_button_ >=0 && vfo_B_button_ >=0) || vfo_toggle_button_ >= 0))
                {
                  set_button (vfo_B_button_ >= 0 ? vfo_B_button_ : vfo_toggle_button_);
                  set_mode_dropdown (mode_A_dropdown_, mode_A_map_, mode);
                  set_button (vfo_A_button_ >= 0 ? vfo_A_button_ : vfo_toggle_button_);
                }
              // else Tx VFO mode gets set when Tx VFO frequency is
              // set

              if ( tx_B_button_ >= 0)
                {
                  set_button (tx_B_button_);
                }
            }
        }
    }
  set_data_mode (mode);
  update_mode (mode);
}

bool HRDTransceiver::is_button_checked (int button_index)
{
  if (button_index < 0)
    {
      return false;
    }

  auto reply = send_command ("get button-select " + buttons_.value (button_index));
  if ("1" != reply && "0" != reply)
    {
      CAT_ERROR ("bad response");
      throw error {tr ("Ham Radio Deluxe didn't respond as expected")};
    }
  return "1" == reply;
}

void HRDTransceiver::do_poll ()
{
  CAT_TRACE ("+++++++ poll dump +++++++");
  CAT_TRACE ("reversed:" << reversed_);
  is_button_checked (vfo_A_button_);
  is_button_checked (vfo_B_button_);
  is_button_checked (vfo_toggle_button_);
  is_button_checked (split_mode_button_);
  is_button_checked (split_off_button_);
  is_button_checked (rx_A_button_);
  is_button_checked (rx_B_button_);
  get_dropdown (receiver_dropdown_);
  is_button_checked (tx_A_button_);
  is_button_checked (tx_B_button_);
  is_button_checked (ptt_button_);
  is_button_checked (alt_ptt_button_);
  get_dropdown (mode_A_dropdown_);
  get_dropdown (mode_B_dropdown_);
  is_button_checked (data_mode_toggle_button_);
  is_button_checked (data_mode_on_button_);
  is_button_checked (data_mode_off_button_);
  if (data_mode_dropdown_ >=0
      && data_mode_dropdown_selection_off_.size ()
      && data_mode_dropdown_selection_on_.size ())
    {
      get_dropdown (data_mode_dropdown_);
    }
  if (!split_mode_dropdown_write_only_)
    {
      get_dropdown (split_mode_dropdown_);
    }
  CAT_TRACE ("------- poll dump -------");

  if (split_off_button_ >= 0)
    {
      // we are probably dealing with an Icom and have to guess SPLIT mode :(
    }
  else if (split_mode_button_ >= 0 && !(tx_A_button_ >= 0 && tx_B_button_ >= 0))
    {
      update_split (is_button_checked (split_mode_button_));
    }
  else if (split_mode_dropdown_ >= 0)
    {
      if (!split_mode_dropdown_write_only_)
        {
          auto selection = get_dropdown (split_mode_dropdown_);
          if (selection >= 0
              && split_mode_dropdown_selection_off_.size ())
            {
              update_split (selection == split_mode_dropdown_selection_on_.front ());
            }
          else
            {
              // leave split alone as we can't query it - it should be
              // correct so long as rig or HRD haven't been changed
              split_mode_dropdown_write_only_ = true;
            }
        }
    }
  else if (vfo_A_button_ >= 0 && vfo_B_button_ >= 0 && tx_A_button_ >= 0 && tx_B_button_ >= 0)
    {
      bool rx_A {true};         // no Rx taken as not reversed
      bool rx_B {false};

      auto tx_A = is_button_checked (tx_A_button_);

      // some rigs have dual Rx, we take VFO A/MAIN receiving as
      // normal and only say reversed when only VFO B/SUB is active
      // i.e. VFO A/MAIN muted VFO B/SUB active
      if (receiver_dropdown_ >= 0 && rx_A_selection_.size ())
        {
          auto selection = get_dropdown (receiver_dropdown_);
          rx_A = selection == rx_A_selection_.front ();
          if (!rx_A && rx_B_selection_.size ())
            {
              rx_B = selection == rx_B_selection_.front ();
            }
        }
      else if (vfo_B_button_ >= 0 || rx_B_button_ >= 0)
        {
          rx_A = is_button_checked (rx_A_button_ >= 0 ? rx_A_button_ : vfo_A_button_);
          if (!rx_A)
            {
              rx_B = is_button_checked (rx_B_button_ >= 0 ? rx_B_button_ : vfo_B_button_);
            }
        }

      update_split (rx_B == tx_A);
      reversed_ = rx_B;
    }

  if (vfo_count_ > 1)
    {
      auto frequencies = send_command ("get frequencies").trimmed ().split ('-', SkipEmptyParts);
      update_rx_frequency (frequencies[reversed_ ? 1 : 0].toUInt ());
      update_other_frequency (frequencies[reversed_ ? 0 : 1].toUInt ());
    }
  else
    {
      // read frequency is unreliable on single VFO addressing rigs
      // while transmitting
      if (!state ().ptt ())
        {
          update_rx_frequency (send_command ("get frequency").toUInt ());
        }
    }

  // read mode is unreliable on single VFO addressing rigs while
  // transmitting
  if (vfo_count_ > 1 || !state ().ptt ())
    {
      update_mode (get_data_mode (lookup_mode (get_dropdown (mode_A_dropdown_), mode_A_map_)));
    }
}

QString HRDTransceiver::send_command (QString const& cmd, bool prepend_context, bool recurse)
{
  if (!hrd_) return QString {};

  quint64 const sequence = ++hrd_command_sequence_;
  QElapsedTimer command_timer;
  command_timer.start ();
  QString result;

  if (current_radio_ && prepend_context && vfo_count_ < 2)
    {
      // required on some radios because commands don't get executed
      // correctly otherwise (ICOM for example)
      QThread::msleep (50);
   }

  if (!recurse && prepend_context && 0u == current_radio_)
    {
      auto radio_name = send_command ("get radio", current_radio_, true);
      auto radio_iter = std::find_if (radios_.begin (), radios_.end (), [&radio_name] (RadioMap::value_type const& radio)
                                      {
                                        return std::get<1> (radio) == radio_name;
                                      });
      if (radio_iter == radios_.end ())
        {
          CAT_TRACE ("rig disappeared or changed");
          throw error {tr ("Ham Radio Deluxe: rig has disappeared or changed")};
        }

      if (0u == current_radio_ || std::get<0> (*radio_iter) != current_radio_)
        {
          current_radio_ = std::get<0> (*radio_iter);
        }
    }

  auto context = '[' + QString::number (current_radio_) + "] ";
  auto const wire_command = prepend_context ? context + cmd : cmd;
  bool const log_command = startup_diagnostics_active_;

  if (QTcpSocket::ConnectedState != hrd_->state ())
    {
      CAT_ERROR (cmd << "failed" << hrd_->errorString ());
      hrd_diag (QStringLiteral ("#%1 socket not connected state=%2 error=%3 cmd='%4'")
                .arg (QString::number (sequence))
                .arg (hrd_socket_state_name (hrd_))
                .arg (hrd_->errorString ())
                .arg (hrd_preview (wire_command)));
      throw error {
        tr ("Ham Radio Deluxe send command \"%1\" failed %2\n")
          .arg (cmd)
          .arg (hrd_->errorString ())
          };
    }

  auto const stale_bytes_available = hrd_->bytesAvailable ();
  if (stale_bytes_available > 0)
    {
      auto const stale = hrd_->readAll ();
      hrd_diag (QStringLiteral ("#%1 discarded stale HRD bytes before write proto=%2 pendingBefore=%3 discarded=%4 hex=%5 cmd='%6'")
                .arg (QString::number (sequence))
                .arg (hrd_protocol_name (protocol_))
                .arg (stale_bytes_available)
                .arg (stale.size ())
                .arg (hrd_hex_preview (stale))
                .arg (hrd_preview (wire_command)));
    }

  if (log_command)
    {
      hrd_diag (QStringLiteral ("#%1 >>> proto=%2 recurse=%3 prepend=%4 pending=%5 cmd='%6'")
                .arg (QString::number (sequence))
                .arg (hrd_protocol_name (protocol_))
                .arg (recurse ? 1 : 0)
                .arg (prepend_context ? 1 : 0)
                .arg (hrd_->bytesAvailable ())
                .arg (hrd_preview (wire_command)));
    }

  if (v4 == protocol_)
    {
      auto message = (wire_command + "\r").toLocal8Bit ();
      if (!write_to_port (message.constData (), message.size ()))
        {
          CAT_ERROR ("failed to write command" << cmd << "to HRD");
          hrd_diag (QStringLiteral ("#%1 write failed proto=v4 state=%2 error=%3 cmd='%4'")
                    .arg (QString::number (sequence))
                    .arg (hrd_socket_state_name (hrd_))
                    .arg (hrd_->errorString ())
                    .arg (hrd_preview (wire_command)));
          throw error {
            tr ("Ham Radio Deluxe: failed to write command \"%1\"")
              .arg (cmd)
              };
        }
      if (log_command)
        {
          hrd_diag (QStringLiteral ("#%1 wrote proto=v4 bytes=%2")
                    .arg (QString::number (sequence))
                    .arg (message.size ()));
        }
    }
  else
    {
      auto const message = hrd_v5_encode_message (wire_command);
      if (!write_to_port (message.constData (), message.size ()))
        {
          CAT_ERROR ("failed to write command" << cmd << "to HRD");
          hrd_diag (QStringLiteral ("#%1 write failed proto=v5 bytes=%2 state=%3 error=%4 cmd='%5'")
                    .arg (QString::number (sequence))
                    .arg (message.size ())
                    .arg (hrd_socket_state_name (hrd_))
                    .arg (hrd_->errorString ())
                    .arg (hrd_preview (wire_command)));
          throw error {
            tr ("Ham Radio Deluxe: failed to write command \"%1\"")
              .arg (cmd)
            };
        }
      if (log_command)
        {
          hrd_diag (QStringLiteral ("#%1 wrote proto=v5 bytes=%2")
                    .arg (QString::number (sequence))
                    .arg (message.size ()));
        }
    }

  auto buffer = read_reply (cmd, sequence);
  if (v4 == protocol_)
    {
      while (!buffer.contains ('\r') && !buffer.contains ('\n') && buffer.size () < hrd_max_reply_bytes)
        {
          if (log_command)
            {
              hrd_diag (QStringLiteral ("#%1 partial v4 reply bytes=%2")
                        .arg (QString::number (sequence))
                        .arg (buffer.size ()));
            }
          buffer += read_reply (cmd, sequence);
        }
      if (buffer.size () >= hrd_max_reply_bytes)
        {
          CAT_ERROR (cmd << "reply too large");
          hrd_diag (QStringLiteral ("#%1 v4 reply too large bytes=%2 cmd='%3'")
                    .arg (QString::number (sequence))
                    .arg (buffer.size ())
                    .arg (hrd_preview (wire_command)));
          throw error {
            tr ("Ham Radio Deluxe reply to command \"%1\" is too large")
              .arg (cmd)
              };
        }
      result = QString::fromLocal8Bit (buffer).trimmed ();
    }
  else
    {
      while (buffer.size () < hrd_v5_header_size)
        {
          if (log_command)
            {
              hrd_diag (QStringLiteral ("#%1 partial v5 header bytes=%2/%3 hex=%4")
                        .arg (QString::number (sequence))
                        .arg (buffer.size ())
                        .arg (hrd_v5_header_size)
                        .arg (hrd_hex_preview (buffer)));
            }
          buffer += read_reply (cmd, sequence);
        }

      if (!hrd_v5_has_valid_header (buffer))
        {
          CAT_ERROR (cmd << "invalid reply header");
          hrd_diag (QStringLiteral ("#%1 invalid v5 header bytes=%2 hex=%3 cmd='%4'")
                    .arg (QString::number (sequence))
                    .arg (buffer.size ())
                    .arg (hrd_hex_preview (buffer))
                    .arg (hrd_preview (wire_command)));
          throw error {
            tr ("Ham Radio Deluxe sent an invalid reply to our command \"%1\"")
              .arg (cmd)
              };
        }

      auto packet_size = hrd_v5_packet_size (buffer);
      if (packet_size < static_cast<quint32> (hrd_v5_header_size)
          || packet_size > static_cast<quint32> (hrd_max_reply_bytes))
        {
          CAT_ERROR (cmd << "invalid reply size" << packet_size);
          hrd_diag (QStringLiteral ("#%1 invalid v5 size=%2 header=%3 max=%4 cmd='%5'")
                    .arg (QString::number (sequence))
                    .arg (packet_size)
                    .arg (hrd_v5_header_size)
                    .arg (hrd_max_reply_bytes)
                    .arg (hrd_preview (wire_command)));
          throw error {
            tr ("Ham Radio Deluxe sent an invalid reply size to our command \"%1\"")
              .arg (cmd)
              };
        }

      // keep reading until expected size arrives
      while (buffer.size () < static_cast<qsizetype> (packet_size))
        {
          if (log_command)
            {
              hrd_diag (QStringLiteral ("#%1 partial v5 packet bytes=%2/%3")
                        .arg (QString::number (sequence))
                        .arg (buffer.size ())
                        .arg (packet_size));
            }
          buffer += read_reply (cmd, sequence);
        }

      result = hrd_v5_decode_payload (buffer, packet_size);
    }
  CAT_TRACE (cmd << " ->" << result);
  if (log_command || command_timer.elapsed () >= 250)
    {
      hrd_diag (QStringLiteral ("#%1 <<< ok ms=%2 proto=%3 bytes=%4 result='%5'")
                .arg (QString::number (sequence))
                .arg (command_timer.elapsed ())
                .arg (hrd_protocol_name (protocol_))
                .arg (buffer.size ())
                .arg (hrd_preview (result)));
    }
  return result;
}

bool HRDTransceiver::write_to_port (char const * data, qint64 length)
{
  qint64 total_bytes_sent {0};
  while (total_bytes_sent < length)
    {
      auto bytes_sent = hrd_->write (data + total_bytes_sent, length - total_bytes_sent);
      if (bytes_sent < 0 || !hrd_->waitForBytesWritten (hrd_write_timeout_ms))
        {
          return false;
        }

      total_bytes_sent += bytes_sent;
    }
  return true;
}

QByteArray HRDTransceiver::read_reply (QString const& cmd, quint64 sequence)
{
  // HRD can accept the TCP socket before the remote protocol has a reply
  // ready. JTDX/WSJT-X tolerate this on slower Windows installs; keep the
  // initial protocol probe patient enough to match that behavior without
  // making ordinary CAT polling sluggish.
  QElapsedTimer total_timer;
  total_timer.start ();
  bool const startup_probe = is_startup_probe (cmd);
  int const timeout_ms = startup_probe ? hrd_probe_reply_timeout_ms
                                       : (startup_diagnostics_active_ ? hrd_startup_command_reply_timeout_ms
                                                                      : hrd_command_reply_timeout_ms);
  unsigned retries = startup_probe ? hrd_probe_reply_retries
                                   : (startup_diagnostics_active_ ? hrd_startup_command_reply_retries
                                                                  : hrd_command_reply_retries);
  bool replied {false};
  unsigned attempt {0};
  while (!replied && retries--)
    {
      ++attempt;
      replied = hrd_->waitForReadyRead (timeout_ms);
      if (!replied && hrd_->error () != QAbstractSocket::SocketTimeoutError)
        {
          CAT_ERROR (cmd << "failed to reply" << hrd_->errorString ());
          hrd_diag (QStringLiteral ("#%1 read failed attempt=%2 state=%3 error=%4 cmd='%5'")
                    .arg (QString::number (sequence))
                    .arg (attempt)
                    .arg (hrd_socket_state_name (hrd_))
                    .arg (hrd_->errorString ())
                    .arg (hrd_preview (cmd)));
          throw error {
            tr ("Ham Radio Deluxe failed to reply to command \"%1\" %2\n")
              .arg (cmd)
              .arg (hrd_->errorString ())
              };
        }
      if (!replied && startup_probe)
        {
          auto const elapsed_ms = total_timer.elapsed ();
          auto const pending_bytes = hrd_ ? hrd_->bytesAvailable () : qint64 {0};
          if (0 == pending_bytes && elapsed_ms >= hrd_startup_protocol_silent_timeout_ms)
            {
              CAT_ERROR ("HRD TCP accepted, protocol silent, reconnecting");
              hrd_diag (QStringLiteral ("#%1 TCP accepted, protocol silent, reconnecting command='%2' attempt=%3 elapsedMs=%4 timeoutMs=%5 state=%6 protocol=%7")
                        .arg (QString::number (sequence))
                        .arg (hrd_preview (cmd))
                        .arg (attempt)
                        .arg (elapsed_ms)
                        .arg (timeout_ms)
                        .arg (hrd_socket_state_name (hrd_))
                        .arg (hrd_protocol_name (protocol_)));
              if (hrd_)
                {
                  hrd_->abort ();
                }
              throw error {
                tr ("Ham Radio Deluxe TCP accepted, protocol silent while probing command \"%1\"")
                  .arg (cmd)
                  };
            }
        }
      if (!replied && startup_diagnostics_active_)
        {
          auto const elapsed_ms = total_timer.elapsed ();
          auto const pending_bytes = hrd_ ? hrd_->bytesAvailable () : qint64 {0};
          hrd_diag (QStringLiteral ("#%1 startup blocked command='%2' attempt=%3 timeoutMs=%4 elapsedMs=%5 state=%6 pendingBytes=%7 startupProbe=%8")
                    .arg (QString::number (sequence))
                    .arg (hrd_preview (cmd))
                    .arg (attempt)
                    .arg (timeout_ms)
                    .arg (elapsed_ms)
                    .arg (hrd_socket_state_name (hrd_))
                    .arg (pending_bytes)
                    .arg (startup_probe ? 1 : 0));
          hrd_diag (QStringLiteral ("#%1 read timeout attempt=%2 timeoutMs=%3 elapsedMs=%4 startupProbe=%5 cmd='%6'")
                    .arg (QString::number (sequence))
                    .arg (attempt)
                    .arg (timeout_ms)
                    .arg (elapsed_ms)
                    .arg (startup_probe ? 1 : 0)
                    .arg (hrd_preview (cmd)));
        }
    }
  if (!replied)
    {
      CAT_ERROR (cmd << "retries exhausted, timeoutMs=" << timeout_ms);
      if (startup_diagnostics_active_)
        {
          hrd_diag (QStringLiteral ("#%1 startup blocked command final='%2' attempts=%3 timeoutMs=%4 totalMs=%5 state=%6 pendingBytes=%7 startupProbe=%8")
                    .arg (QString::number (sequence))
                    .arg (hrd_preview (cmd))
                    .arg (attempt)
                    .arg (timeout_ms)
                    .arg (total_timer.elapsed ())
                    .arg (hrd_socket_state_name (hrd_))
                    .arg (hrd_ ? hrd_->bytesAvailable () : qint64 {0})
                    .arg (startup_probe ? 1 : 0));
        }
      hrd_diag (QStringLiteral ("#%1 read retries exhausted attempts=%2 timeoutMs=%3 elapsedMs=%4 startupProbe=%5 state=%6 cmd='%7'")
                .arg (QString::number (sequence))
                .arg (attempt)
                .arg (timeout_ms)
                .arg (total_timer.elapsed ())
                .arg (startup_probe ? 1 : 0)
                .arg (hrd_socket_state_name (hrd_))
                .arg (hrd_preview (cmd)));
      throw error {
        tr ("Ham Radio Deluxe retries exhausted sending command \"%1\"")
          .arg (cmd)
          };
    }
  auto const chunk = hrd_->readAll ();
  if (startup_diagnostics_active_ || total_timer.elapsed () >= 250)
    {
      hrd_diag (QStringLiteral ("#%1 read chunk bytes=%2 waitMs=%3 hex=%4")
                .arg (QString::number (sequence))
                .arg (chunk.size ())
                .arg (total_timer.elapsed ())
                .arg (hrd_hex_preview (chunk)));
    }
  return chunk;
}

void HRDTransceiver::send_simple_command (QString const& command)
{
  if ("OK" != send_command (command))
    {
      CAT_ERROR (command << "unexpected response");
      throw error {
        tr ("Ham Radio Deluxe didn't respond to command \"%1\" as expected")
          .arg (command)
          };
    }
}
