#include "Configuration.hpp"

//
// Read me!
//
// This file defines a configuration dialog with the user. The general
// strategy is to expose agreed  configuration parameters via a custom
// interface (See  Configuration.hpp). The state exposed  through this
// public   interface  reflects   stored  or   derived  data   in  the
// Configuration::impl object.   The Configuration::impl  structure is
// an implementation of the PIMPL (a.k.a.  Cheshire Cat or compilation
// firewall) implementation hiding idiom that allows internal state to
// be completely removed from the public interface.
//
// There  is a  secondary level  of parameter  storage which  reflects
// current settings UI  state, these parameters are not  copied to the
// state   store  that   the  public   interface  exposes   until  the
// Configuration:impl::accept() operation is  successful. The accept()
// operation is  tied to the settings  OK button. The normal  and most
// convenient place to store this intermediate settings UI state is in
// the data models of the UI  controls, if that is not convenient then
// separate member variables  must be used to store that  state. It is
// important for the user experience that no publicly visible settings
// are changed  while the  settings UI are  changed i.e.  all settings
// changes   must    be   deferred   until   the    "OK"   button   is
// clicked. Conversely, all changes must  be discarded if the settings
// UI "Cancel" button is clicked.
//
// There is  a complication related  to the radio interface  since the
// this module offers  the facility to test the  radio interface. This
// test means  that the  public visibility to  the radio  being tested
// must be  changed.  To  maintain the  illusion of  deferring changes
// until they  are accepted, the  original radio related  settings are
// stored upon showing  the UI and restored if the  UI is dismissed by
// canceling.
//
// It  should be  noted that  the  settings UI  lives as  long as  the
// application client that uses it does. It is simply shown and hidden
// as it  is needed rather than  creating it on demand.  This strategy
// saves a  lot of  expensive UI  drawing at the  expense of  a little
// storage and  gives a  convenient place  to deliver  settings values
// from.
//
// Here is an overview of the high level flow of this module:
//
// 1)  On  construction the  initial  environment  is initialized  and
// initial   values  for   settings  are   read  from   the  QSettings
// database. At  this point  default values for  any new  settings are
// established by  providing a  default value  to the  QSettings value
// queries. This should be the only place where a hard coded value for
// a   settings  item   is   defined.   Any   remaining  one-time   UI
// initialization is also done. At the end of the constructor a method
// initialize_models()  is called  to  load the  UI  with the  current
// settings values.
//
// 2) When the settings UI is displayed by a client calling the exec()
// operation, only temporary state need be stored as the UI state will
// already mirror the publicly visible settings state.
//
// 3) As  the user makes  changes to  the settings UI  only validation
// need be  carried out since the  UI control data models  are used as
// the temporary store of unconfirmed settings.  As some settings will
// depend  on each  other a  validate() operation  is available,  this
// operation implements a check of any complex multi-field values.
//
// 4) If the  user discards the settings changes by  dismissing the UI
// with the  "Cancel" button;  the reject()  operation is  called. The
// reject() operation calls initialize_models()  which will revert all
// the  UI visible  state  to  the values  as  at  the initial  exec()
// operation.  No   changes  are  moved   into  the  data   fields  in
// Configuration::impl that  reflect the  settings state  published by
// the public interface (Configuration.hpp).
//
// 5) If  the user accepts the  settings changes by dismissing  the UI
// with the "OK" button; the  accept() operation is called which calls
// the validate() operation  again and, if it passes,  the fields that
// are used  to deliver  the settings  state are  updated from  the UI
// control models  or other temporary  state variables. At the  end of
// the accept()  operation, just  before hiding  the UI  and returning
// control to the caller; the new  settings values are stored into the
// settings database by a call to the write_settings() operation, thus
// ensuring that  settings changes are  saved even if  the application
// crashes or is subsequently killed.
//
// 6)  On  destruction,  which   only  happens  when  the  application
// terminates,  the settings  are saved  to the  settings database  by
// calling the  write_settings() operation. This is  largely redundant
// but is still done to save the default values of any new settings on
// an initial run.
//
// To add a new setting:
//
// 1) Update the UI with the new widget to view and change the value.
//
// 2)  Add  a member  to  Configuration::impl  to store  the  accepted
// setting state. If the setting state is dynamic; add a new signal to
// broadcast the setting value.
//
// 3) Add a  query method to the  public interface (Configuration.hpp)
// to access the  new setting value. If the settings  is dynamic; this
// step  is optional  since  value  changes will  be  broadcast via  a
// signal.
//
// 4) Add a forwarding operation to implement the new query (3) above.
//
// 5)  Add a  settings read  call to  read_settings() with  a sensible
// default value. If  the setting value is dynamic, add  a signal emit
// call to broadcast the setting value change.
//
// 6) Add  code to  initialize_models() to  load the  widget control's
// data model with the current value.
//
// 7) If there is no convenient data model field, add a data member to
// store the proposed new value. Ensure  this member has a valid value
// on exit from read_settings().
//
// 8)  Add  any  required  inter-field validation  to  the  validate()
// operation.
//
// 9) Add code to the accept()  operation to extract the setting value
// from  the  widget   control  data  model  and  load   it  into  the
// Configuration::impl  member  that  reflects  the  publicly  visible
// setting state. If  the setting value is dynamic; add  a signal emit
// call to broadcast any changed state of the setting.
//
// 10) Add  a settings  write call  to save the  setting value  to the
// settings database.
//

#include <stdexcept>
#include <iterator>
#include <algorithm>
#include <functional>
#include <limits>
#include <cmath>

#include <QApplication>
#include <QGuiApplication>
#include <QCursor>
#include <QMetaType>
#include <QList>
#include <QPair>
#include <QVariant>
#include <QSettings>
#include <QAudioDevice>
#include <QMediaDevices>
#include <QDialog>
#include <QPointer>
#include <QAbstractButton>
#include <QAction>
#include <QButtonGroup>
#include <QFileDialog>
#include <QDir>
#include <QFileInfo>
#include <QTemporaryFile>
#include <QFormLayout>
#include <QString>
#include <QStringList>
#include <QStringListModel>
#include <QLineEdit>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QIntValidator>
#include <QThread>
#include <QTimer>
#include <QProcess>
#include <QStandardPaths>
#include <QFont>
#include <QFontDialog>
#include <QComboBox>
#include <QGroupBox>
#include <QGridLayout>
#include <QScopedPointer>
#include <QNetworkInterface>
#include <QHostInfo>
#include <QHostAddress>
#include <QStandardItem>
#include <QDebug>
#include <QDateTimeEdit>
#include <QScreen>
#include <QWindow>
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonArray>
#include <QSerialPortInfo>
#include <QSpinBox>
#include <QScrollArea>
#include <QFrame>
#include <QLayout>
#include <QSizePolicy>
#include <vector>
#include <utility>
#include <iostream>

#include "pimpl_impl.hpp"
#include "Logger.hpp"
#include "qt_helpers.hpp"
#include "MetaDataRegistry.hpp"
#include "SettingsGroup.hpp"
#include "widgets/FrequencyLineEdit.hpp"
#include "widgets/FrequencyDeltaLineEdit.hpp"
#include "item_delegates/CandidateKeyFilter.hpp"
#include "item_delegates/ForeignKeyDelegate.hpp"
#include "item_delegates/FrequencyDelegate.hpp"
#include "item_delegates/FrequencyDeltaDelegate.hpp"
#include "item_delegates/MessageItemDelegate.hpp"
#include "Transceiver/TransceiverFactory.hpp"
#include "Transceiver/Transceiver.hpp"
#include "models/Bands.hpp"
#include "models/IARURegions.hpp"
#include "models/Modes.hpp"
#include "models/FrequencyList.hpp"
#include "models/StationList.hpp"
#include "Network/NetworkServerLookup.hpp"
#include "Network/FoxVerifier.hpp"
#include "widgets/MessageBox.hpp"
#include "validators/MaidenheadLocatorValidator.hpp"
#include "validators/CallsignValidator.hpp"
#include "Network/LotWUsers.hpp"
#include "Network/Cloudlog.hpp"
#include "models/DecodeHighlightingModel.hpp"
#include "logbook/logbook.h"
#include "widgets/LazyFillComboBox.hpp"
#include "Network/FileDownload.hpp"
#include "SecureSettings.hpp"

#include "ui_Configuration.h"
#include "moc_Configuration.cpp"

namespace
{
  // these undocumented flag values when stored in (Qt::UserRole - 1)
  // of a ComboBox item model index allow the item to be enabled or
  // disabled
  int const combo_box_item_enabled (32 | 1);
  int const combo_box_item_disabled (0);

  int set_checked_button_or_fallback (QButtonGroup * group, int requested_id, int fallback_id, char const * setting_name)
  {
    if (!group)
      {
        qWarning () << "Missing radio button group for setting" << setting_name;
        return requested_id;
      }

    int actual_id = requested_id;
    auto * button = group->button (actual_id);
    if (!button)
      {
        qWarning () << "Ignoring invalid saved radio button id" << requested_id
                    << "for" << setting_name << "- falling back to" << fallback_id;
        actual_id = fallback_id;
        button = group->button (actual_id);
      }

    if (!button)
      {
        if (auto * checked = group->checkedButton ())
          {
            actual_id = group->id (checked);
            button = checked;
          }
      }

    if (!button)
      {
        auto const buttons = group->buttons ();
        if (!buttons.isEmpty ())
          {
            button = buttons.constFirst ();
            actual_id = group->id (button);
          }
      }

    if (!button)
      {
        qWarning () << "Radio button group for setting" << setting_name << "has no buttons";
        return requested_id;
      }

    button->setChecked (true);
    return actual_id;
  }

  bool should_trace_transceiver_state (Transceiver::TransceiverState const& state, bool force = false)
  {
    return force
      || state.frequency ()
      || state.tx_frequency ()
      || state.ptt ()
      || state.tune ()
      || state.audio ()
      || state.tx_audio ();
  }

//  QRegExp message_alphabet {"[- A-Za-z0-9+./?]*"};
  QRegularExpression message_alphabet {"[- @A-Za-z0-9+./?#<>;$]*"};
  QRegularExpression RTTY_roundup_exchange_re {
    R"(
        (
           AL|AZ|AR|CA|CO|CT|DE|FL|GA      # 48 contiguous states
          |ID|IL|IN|IA|KS|KY|LA|ME|MD
          |MA|MI|MN|MS|MO|MT|NE|NV|NH|NJ
          |NM|NY|NC|ND|OH|OK|OR|PA|RI|SC
          |SD|TN|TX|UT|VT|VA|WA|WV|WI|WY
          |NB|NS|QC|ON|MB|SK|AB|BC|NWT|NF  # VE provinces
          |LB|NU|YT|PEI
          |DC                              # District of Columbia
          |DX                              # anyone else
          |SCC                             # Slovenia Contest Club contest
          |DR|FR|GD|GR|OV|ZH|ZL            # Dutch provinces (also FL,NH,UT,NB,LB)
          |X01|X02|X03|X04|X05|X06|X07     # 99 neutral exchanges
          |X08|X09|X10|X11|X12|X13|X14
          |X15|X16|X17|X18|X19|X20|X21
          |X22|X23|X24|X25|X26|X27|X28
          |X29|X30|X31|X32|X33|X34|X35
          |X36|X37|X38|X39|X40|X41|X42
          |X43|X44|X45|X46|X47|X48|X49
          |X50|X51|X52|X53|X54|X55|X56
          |X57|X58|X59|X60|X61|X62|X63
          |X64|X65|X66|X67|X68|X69|X70
          |X71|X72|X73|X74|X75|X76|X77
          |X78|X79|X80|X81|X82|X83|X84
          |X85|X86|X87|X88|X89|X90|X91
          |X92|X93|X94|X95|X96|X97|X98
          |X99
          |[0][0][0][1-9]                  # 4-digit numbers
          |[0][0-9][1-9][0-9]              # between 0001
          |[1-7][0-9][0-9][0-9]            # and 7999
        )
      )", QRegularExpression::CaseInsensitiveOption | QRegularExpression::ExtendedPatternSyntaxOption};

  QRegularExpression field_day_exchange_re {
    R"(
        (
           [1-9]                          # # transmitters (1 to 32 inc.)
          |[0-2]\d
          |3[0-2]
        )
        [A-F]\ *                          # class and optional space
        (
           AB|AK|AL|AR|AZ|BC|CO|CT|DE|EB  # ARRL/RAC section
          |EMA|ENY|EPA|EWA|GA|GH|IA|ID
          |IL|IN|KS|KY|LA|LAX|MB|MDC|ME
          |MI|MN|MO|MS|MT|NB|NC|ND|NE|NFL
          |NH|NL|NLI|NM|NNJ|NNY|NS|NTX|NV
          |OH|OK|ONE|ONN|ONS|OR|ORG|PAC
          |PE|PR|QC|RI|SB|SC|SCV|SD|SDG
          |SF|SFL|SJV|SK|SNJ|STX|SV|TER
          |TN|UT|VA|VI|VT|WCF|WI|WMA|WNY
          |WPA|WTX|WV|WWA|WY
          |DX                             # anyone else
        )
      )", QRegularExpression::CaseInsensitiveOption | QRegularExpression::ExtendedPatternSyntaxOption};

  // Magic numbers for file validation
  constexpr quint32 qrg_magic {0xadbccbdb};
  constexpr quint32 qrg_version {101}; // M.mm
  constexpr quint32 qrg_version_100 {100};

  QHostAddress select_preferred_udp_address (QString const& requested_name, QList<QHostAddress> const& addresses)
  {
    if (addresses.isEmpty ())
      {
        return {};
      }

    QString const requested = requested_name.trimmed ();
    QHostAddress literal;
    bool const explicit_literal = literal.setAddress (requested);
    bool const explicit_ipv6 = explicit_literal && literal.protocol () == QAbstractSocket::IPv6Protocol;
    bool const prefer_loopback_v4 = !explicit_ipv6
                                    && 0 == requested.compare (QStringLiteral ("localhost"), Qt::CaseInsensitive);

    auto const first_matching = [&] (QAbstractSocket::NetworkLayerProtocol protocol, bool loopback_only) {
      for (auto const& address : addresses)
        {
          if (address.protocol () != protocol)
            {
              continue;
            }
          if (loopback_only && !address.isLoopback ())
            {
              continue;
            }
          return address;
        }
      return QHostAddress {};
    };

    if (prefer_loopback_v4)
      {
        auto const loopback_v4 = first_matching (QAbstractSocket::IPv4Protocol, true);
        if (!loopback_v4.isNull ())
          {
            return loopback_v4;
          }
      }

    if (!explicit_ipv6)
      {
        auto const any_v4 = first_matching (QAbstractSocket::IPv4Protocol, false);
        if (!any_v4.isNull ())
          {
            return any_v4;
          }
      }

    if (explicit_ipv6)
      {
        auto const any_v6 = first_matching (QAbstractSocket::IPv6Protocol, false);
        if (!any_v6.isNull ())
          {
            return any_v6;
          }
      }

    if (!explicit_ipv6)
      {
        auto const any_v6 = first_matching (QAbstractSocket::IPv6Protocol, false);
        if (!any_v6.isNull ())
          {
            return any_v6;
          }
      }

    return addresses.constFirst ();
  }

}


//
// Dialog to get a new Frequency item
//
class FrequencyDialog final
  : public QDialog
{
  Q_OBJECT

public:
  using Item = FrequencyList_v2_101::Item;

  explicit FrequencyDialog (IARURegions * regions_model, Modes * modes_model, QWidget * parent = nullptr)
    : QDialog {parent}
  {
    start_date_time_edit_ = new QDateTimeEdit(QDateTime(QDate::currentDate(), QTime(0,0,0,0), Qt::UTC), parent);
    end_date_time_edit_ = new QDateTimeEdit(QDateTime(QDate::currentDate().addDays(2), QTime(0,0,0,0), Qt::UTC), parent);

    enable_dates_checkbox_ = new QCheckBox {tr ("")};
    start_date_time_edit_->setDisplayFormat("yyyy.MM.dd hh:mm:ss 'UTC'");
    start_date_time_edit_->setTimeSpec(Qt::UTC);
    start_date_time_edit_->setMinimumDate(QDate::currentDate().addDays(-365));

    end_date_time_edit_->setDisplayFormat("yyyy.MM.dd hh:mm:ss 'UTC'");
    end_date_time_edit_->setTimeSpec(Qt::UTC);
    end_date_time_edit_->setMinimumDate(QDate::currentDate().addDays(-365));
    preferred_frequency_checkbox_ = new QCheckBox {tr ("")};

    setWindowTitle (QApplication::applicationName () + " - " +
                    tr ("Add Frequency"));

    region_combo_box_.setModel (regions_model);
    mode_combo_box_.setModel (modes_model);

    auto form_layout = new QFormLayout ();
    form_layout->addRow (tr ("IARU &Region:"), &region_combo_box_);
    form_layout->addRow (tr ("&Mode:"), &mode_combo_box_);
    form_layout->addRow (tr ("&Frequency (MHz):"), &frequency_line_edit_);
    form_layout->addRow (tr ("&Preferred for Band/Mode:"), preferred_frequency_checkbox_);
    form_layout->addRow (tr ("&Description:"), &description_line_edit_);
    form_layout->addRow (tr ("&Enable Date Range:"), enable_dates_checkbox_);
    form_layout->addRow (tr ("S&tart:"), start_date_time_edit_);
    form_layout->addRow (tr ("&End:"), end_date_time_edit_);
    form_layout->addRow (tr ("&Source:"), &source_line_edit_);

    auto main_layout = new QVBoxLayout (this);
    main_layout->addLayout (form_layout);

    button_box = new QDialogButtonBox {QDialogButtonBox::Ok | QDialogButtonBox::Cancel};
    main_layout->addWidget (button_box);

    connect (button_box, &QDialogButtonBox::accepted, this, &FrequencyDialog::accept);
    connect (button_box, &QDialogButtonBox::rejected, this, &FrequencyDialog::reject);
    connect (start_date_time_edit_, &QDateTimeEdit::dateTimeChanged, this, &FrequencyDialog::checkSaneDates);
    connect (end_date_time_edit_, &QDateTimeEdit::dateTimeChanged, this, &FrequencyDialog::checkSaneDates);
    connect (enable_dates_checkbox_, &QCheckBox::stateChanged, this, &FrequencyDialog::toggleValidity);
    toggleValidity();
  }

    void toggleValidity()
    {
        start_date_time_edit_->setEnabled(enable_dates_checkbox_->isChecked());
        end_date_time_edit_->setEnabled(enable_dates_checkbox_->isChecked());
        checkSaneDates();
    }

    void checkSaneDates()
    {
        if (enable_dates_checkbox_->isChecked() && start_date_time_edit_->dateTime().isValid() && end_date_time_edit_->dateTime().isValid())
        {
            if (start_date_time_edit_->dateTime() > end_date_time_edit_->dateTime())
            {
                MessageBox::warning_message(this, tr("Invalid Date Range"), tr("Start date must be before end date"));
                button_box->button(QDialogButtonBox::Ok)->setEnabled(false);
                return;
            }
        }
        button_box->button(QDialogButtonBox::Ok)->setEnabled(true);
    }

  Item item () const
  {
    QDateTime start_time = enable_dates_checkbox_->isChecked() ? start_date_time_edit_->dateTime() : QDateTime();
    QDateTime end_time = enable_dates_checkbox_->isChecked() ? end_date_time_edit_->dateTime()  : QDateTime();
    return {
            frequency_line_edit_.frequency(),
            Modes::value(mode_combo_box_.currentText()),
            IARURegions::value(region_combo_box_.currentText()),
            description_line_edit_.text(), source_line_edit_.text(),
            start_time,
            end_time,
            preferred_frequency_checkbox_->isChecked()
    };
  }

private:
  QComboBox region_combo_box_;
  QComboBox mode_combo_box_;
  FrequencyLineEdit frequency_line_edit_;
  QLineEdit description_line_edit_;
  QLineEdit source_line_edit_;
  QDialogButtonBox * button_box;
  QCheckBox *enable_dates_checkbox_;
  QCheckBox *preferred_frequency_checkbox_;
  QDateTimeEdit *end_date_time_edit_;
  QDateTimeEdit *start_date_time_edit_;
};


//
// Dialog to get a new Station item
//
class StationDialog final
  : public QDialog
{
  Q_OBJECT

public:
  explicit StationDialog (StationList const * stations, Bands * bands, QWidget * parent = nullptr)
    : QDialog {parent}
    , filtered_bands_ {new CandidateKeyFilter {bands, stations, 0, 0}}
  {
    setWindowTitle (QApplication::applicationName () + " - " + tr ("Add Station"));

    band_.setModel (filtered_bands_.data ());
      
    auto form_layout = new QFormLayout ();
    form_layout->addRow (tr ("&Band:"), &band_);
    form_layout->addRow (tr ("&Offset (MHz):"), &delta_);
    form_layout->addRow (tr ("&Antenna:"), &description_);

    auto main_layout = new QVBoxLayout (this);
    main_layout->addLayout (form_layout);

    auto button_box = new QDialogButtonBox {QDialogButtonBox::Ok | QDialogButtonBox::Cancel};
    main_layout->addWidget (button_box);

    connect (button_box, &QDialogButtonBox::accepted, this, &StationDialog::accept);
    connect (button_box, &QDialogButtonBox::rejected, this, &StationDialog::reject);

    if (delta_.text ().isEmpty ())
      {
        delta_.setText ("0");
      }
  }

  StationList::Station station () const
  {
    return {band_.currentText (), delta_.frequency_delta (), description_.text ()};
  }

  int exec () override
  {
    filtered_bands_->set_active_key ();
    return QDialog::exec ();
  }

private:
  QScopedPointer<CandidateKeyFilter> filtered_bands_;

  QComboBox band_;
  FrequencyDeltaLineEdit delta_;
  QLineEdit description_;
};

class RearrangableMacrosModel
  : public QStringListModel
{
public:
  Qt::ItemFlags flags (QModelIndex const& index) const override
  {
    auto flags = QStringListModel::flags (index);
    if (index.isValid ())
      {
        // disallow drop onto existing items
        flags &= ~Qt::ItemIsDropEnabled;
      }
    return flags;
  }
};




// Internal implementation of the Configuration class.
class Configuration::impl final
  : public QDialog
{
  Q_OBJECT;

public:
  using FrequencyDelta = Radio::FrequencyDelta;
  using port_type = Configuration::port_type;
  using audio_info_type = QPair<QAudioDevice , QList<QVariant> >;

  explicit impl (Configuration * self
                 , QNetworkAccessManager * network_manager
                 , QDir const& temp_directory
                 , QSettings * settings
                 , LogBook * logbook
                 , QWidget * parent);
  ~impl ();

  bool have_rig (bool show_error = true);

  void transceiver_frequency (Frequency);
  void transceiver_tx_frequency (Frequency);
  void transceiver_mode (MODE);
  void set_transceiver_mode_override (MODE);
  void transceiver_ptt (bool);
  void transceiver_audio (bool);
  void transceiver_tune (bool);
  void transceiver_send_morse (QString const&, int);   // CW keying
  void transceiver_period (double);
  void transceiver_blocksize (qint32);
  void transceiver_modulator_start (QString, unsigned, double, double, double, bool, bool, double, double);
  void transceiver_modulator_stop (bool);
  void transceiver_spread (double);
  void transceiver_nsym (int);
  void transceiver_trfrequency (double);
  void transceiver_volume (double);
  void transceiver_txvolume (double);
  void sync_transceiver (bool force_signal);
  void set_split_mode (QString const& mode, bool reopen_rig);

  Q_SLOT int exec () override;
  Q_SLOT void accept () override;
  Q_SLOT void reject () override;
  Q_SLOT void done (int) override;

private:
  typedef QList<QAudioDevice> AudioDevices;

  void read_settings ();
  void write_settings ();

  void find_audio_devices ();
  QAudioDevice find_audio_device (QAudioDevice::Mode, QComboBox *, QString const& device_name);
  void load_audio_devices (QAudioDevice::Mode, QComboBox *, QAudioDevice *);
  void update_audio_channels (QComboBox const *, int, QComboBox *, bool);

  void load_network_interfaces (CheckableItemComboBox *, QStringList current);
  Q_SLOT void validate_network_interfaces (QString const&);
  QStringList get_selected_network_interfaces (CheckableItemComboBox *);
  Q_SLOT void host_info_results (QHostInfo);
  void check_multicast (QHostAddress const&);

  void find_tab (QWidget *);

  void initialize_models ();
  bool split_mode () const
  {
    return
      (WSJT_RIG_NONE_CAN_SPLIT || !rig_is_dummy_) &&
      (rig_params_.split_mode != TransceiverFactory::split_mode_none);
  }
  void set_cached_mode ();
  bool open_rig (bool force = false, QString * open_error = nullptr);
  void finish_accept (TransceiverFactory::ParameterPack const&, bool rig_open_failed);
  void dismiss_rig_message ();
  MessageBox * make_rig_message (QString const& title, QString const& info = {}, bool confirm = false);
  void reset_failed_rig ();
  //bool set_mode ();
  void close_rig ();
  TransceiverFactory::ParameterPack gather_rig_data ();
  void enumerate_rigs ();
  void set_rig_invariants ();
  bool validate ();
  void fill_port_combo_box (QComboBox *);
  Frequency apply_calibration (Frequency) const;
  Frequency remove_calibration (Frequency) const;

  void delete_frequencies ();
  void load_frequencies ();
  void merge_frequencies ();
  void save_frequencies ();
  void reset_frequencies ();
  void insert_frequency ();
  void size_frequency_table_columns();

    FrequencyList_v2_101::FrequencyItems read_frequencies_file (QString const&);

  void delete_stations ();
  void insert_station ();

  Q_SLOT void on_font_push_button_clicked ();
  Q_SLOT void on_decoded_text_font_push_button_clicked ();
  Q_SLOT void on_PTT_port_combo_box_activated (int);
  Q_SLOT void on_CAT_port_combo_box_activated (int);
  Q_SLOT void on_CAT_serial_baud_combo_box_currentIndexChanged (int);
  Q_SLOT void handleCatDataBitsGroupClicked (int);
  Q_SLOT void handleCatStopBitsGroupClicked (int);
  Q_SLOT void handleCatHandshakeGroupClicked (int);
  Q_SLOT void on_CAT_poll_interval_spin_box_valueChanged (int);
  Q_SLOT void handleSplitModeGroupClicked (int);
  Q_SLOT void on_test_CAT_push_button_clicked ();
  Q_SLOT void on_test_PTT_push_button_clicked (bool checked);
  Q_SLOT void on_pbTestCloudlog_clicked ();
  Q_SLOT void on_gbCloudlog_clicked ();
  Q_SLOT void on_force_DTR_combo_box_currentIndexChanged (int);
  Q_SLOT void on_force_RTS_combo_box_currentIndexChanged (int);
  Q_SLOT void on_rig_combo_box_currentIndexChanged (int);
  Q_SLOT void on_refresh_push_button_clicked ();
  Q_SLOT void on_tci_audio_check_box_clicked(bool checked);
  Q_SLOT void handleTciSpinBoxValueChanged (int a);
  Q_SLOT void on_add_macro_push_button_clicked (bool = false);
  Q_SLOT void on_delete_macro_push_button_clicked (bool = false);
  Q_SLOT void handlePttMethodGroupClicked (int);
  Q_SLOT void on_add_macro_line_edit_editingFinished ();
  Q_SLOT void delete_macro ();
  void delete_selected_macros (QModelIndexList);
  void after_CTY_downloaded();
  void set_CTY_DAT_version(QString const& version);
  void error_during_CTY_download (QString const& reason);
  void after_CALL3_downloaded();
  void error_during_CALL3_download (QString const& reason);
  void read_CALL3_version();
  Q_SLOT void on_udp_server_line_edit_textChanged (QString const&);
  Q_SLOT void on_udp_server_line_edit_editingFinished ();
  Q_SLOT void on_save_path_select_push_button_clicked (bool);
  Q_SLOT void on_azel_path_select_push_button_clicked (bool);
  Q_SLOT void on_calibration_intercept_spin_box_valueChanged (double);
  Q_SLOT void handle_leavingSettings ();
  Q_SLOT void on_calibration_slope_ppm_spin_box_valueChanged (double);
  Q_SLOT void handle_transceiver_tciframeswritten (qint64);
  Q_SLOT void handle_transceiver_tci_mod_active (bool);
  Q_SLOT void handle_transceiver_update (TransceiverState const&, unsigned sequence_number);
  Q_SLOT void handle_transceiver_failure (QString const& reason);
  Q_SLOT void on_DXCC_check_box_clicked(bool checked);
  Q_SLOT void on_PWR_and_SWR_check_box_clicked(bool checked);
  Q_SLOT void on_cbHighDPI_clicked(bool checked);
  Q_SLOT void on_reset_highlighting_to_defaults_push_button_clicked (bool);
  Q_SLOT void on_reset_highlighting_to_defaults2_push_button_clicked (bool);
  Q_SLOT void on_rescan_log_push_button_clicked (bool);
  Q_SLOT void on_CTY_download_button_clicked (bool);
  Q_SLOT void on_CALL3_download_button_clicked (bool);
  Q_SLOT void on_CALL3_EME_download_button_clicked (bool);
  Q_SLOT void on_LotW_CSV_fetch_push_button_clicked (bool);
  Q_SLOT void on_hamlib_download_button_clicked (bool);
  Q_SLOT void on_revert_update_button_clicked (bool);
  Q_SLOT void on_gbSpecialOpActivity_clicked (bool);
  Q_SLOT void on_rbFox_clicked (bool);
  Q_SLOT void on_rbHound_clicked (bool);
  Q_SLOT void on_rbNA_VHF_Contest_clicked (bool);
  Q_SLOT void on_rbEU_VHF_Contest_clicked (bool);
  Q_SLOT void on_rbWW_DIGI_clicked (bool);
  Q_SLOT void on_rbQ65pileup_clicked (bool);
  Q_SLOT void on_rbField_Day_clicked (bool);
  Q_SLOT void on_rbRTTY_Roundup_clicked (bool);
  Q_SLOT void on_rbARRL_Digi_clicked (bool);
  Q_SLOT void on_cbSuperFox_clicked (bool);
  Q_SLOT void on_cbContestName_clicked (bool);
  Q_SLOT void on_cbOTP_clicked (bool);
  Q_SLOT void on_cbShowOTP_clicked (bool);
  Q_SLOT void on_cb_NCCC_Sprint_clicked (bool);
  void error_during_hamlib_download (QString const& reason);
  void after_hamlib_downloaded();
  void display_file_information();
  void check_visibility();

  Q_SLOT void on_cbx2ToneSpacing_clicked(bool);
  Q_SLOT void on_cbx4ToneSpacing_clicked(bool);
  Q_SLOT void on_prompt_to_log_check_box_clicked(bool);
  Q_SLOT void on_cbAutoLog_clicked(bool);
  Q_SLOT void on_Field_Day_Exchange_editingFinished ();
  Q_SLOT void on_RTTY_Exchange_editingFinished ();
  Q_SLOT void on_OTPUrl_textEdited (QString const&);
  Q_SLOT void on_OTPSeed_textEdited (QString const&);
  Q_SLOT void on_cbSortAlphabetically_clicked(bool);
  Q_SLOT void on_cbHideCARD_clicked(bool);
  Q_SLOT void on_Contest_Name_editingFinished ();
  Q_SLOT void on_Blacklist1_editingFinished ();
  Q_SLOT void on_Blacklist2_editingFinished ();
  Q_SLOT void on_Blacklist3_editingFinished ();
  Q_SLOT void on_Blacklist4_editingFinished ();
  Q_SLOT void on_Blacklist5_editingFinished ();
  Q_SLOT void on_Blacklist6_editingFinished ();
  Q_SLOT void on_Blacklist7_editingFinished ();
  Q_SLOT void on_Blacklist8_editingFinished ();
  Q_SLOT void on_Blacklist9_editingFinished ();
  Q_SLOT void on_Blacklist10_editingFinished ();
  Q_SLOT void on_Blacklist11_editingFinished ();
  Q_SLOT void on_Blacklist12_editingFinished ();
  Q_SLOT void on_Whitelist1_editingFinished ();
  Q_SLOT void on_Whitelist2_editingFinished ();
  Q_SLOT void on_Whitelist3_editingFinished ();
  Q_SLOT void on_Whitelist4_editingFinished ();
  Q_SLOT void on_Whitelist5_editingFinished ();
  Q_SLOT void on_Whitelist6_editingFinished ();
  Q_SLOT void on_Whitelist7_editingFinished ();
  Q_SLOT void on_Whitelist8_editingFinished ();
  Q_SLOT void on_Whitelist9_editingFinished ();
  Q_SLOT void on_Whitelist10_editingFinished ();
  Q_SLOT void on_Whitelist11_editingFinished ();
  Q_SLOT void on_Whitelist12_editingFinished ();
  Q_SLOT void on_Pass1_editingFinished ();
  Q_SLOT void on_Pass2_editingFinished ();
  Q_SLOT void on_Pass3_editingFinished ();
  Q_SLOT void on_Pass4_editingFinished ();
  Q_SLOT void on_Pass5_editingFinished ();
  Q_SLOT void on_Pass6_editingFinished ();
  Q_SLOT void on_Pass7_editingFinished ();
  Q_SLOT void on_Pass8_editingFinished ();
  Q_SLOT void on_Pass9_editingFinished ();
  Q_SLOT void on_Pass10_editingFinished ();
  Q_SLOT void on_Pass11_editingFinished ();
  Q_SLOT void on_Pass12_editingFinished ();
  Q_SLOT void on_Territory1_editingFinished ();
  Q_SLOT void on_Territory2_editingFinished ();
  Q_SLOT void on_Territory3_editingFinished ();
  Q_SLOT void on_Territory4_editingFinished ();
  Q_SLOT void on_highlight_orange_callsigns_editingFinished ();
  Q_SLOT void on_highlight_blue_callsigns_editingFinished ();

  // typenames used as arguments must match registered type names :(
  Q_SIGNAL void start_transceiver (unsigned seqeunce_number) const;
  Q_SIGNAL void set_transceiver (Transceiver::TransceiverState const&,
                                 unsigned sequence_number) const;
  Q_SIGNAL void stop_transceiver () const;
  Q_SIGNAL void send_morse_to_rig (QString const& text, int wpm) const;  // CW keying

  Configuration * const self_;	// back pointer to public interface

  QThread * transceiver_thread_;
  TransceiverFactory transceiver_factory_;
  QList<QMetaObject::Connection> rig_connections_;

  QScopedPointer<Ui::configuration_dialog> ui_;

  QNetworkAccessManager * network_manager_;
  QSettings * settings_;
  LogBook * logbook_;

  QDir doc_dir_;
  QDir data_dir_;
  QDir temp_dir_;
  QDir writeable_data_dir_;
  QDir default_save_directory_;
  QDir save_directory_;
  QDir default_azel_directory_;
  QDir azel_directory_;

  QFont font_;
  QFont next_font_;

  QFont decoded_text_font_;
  QFont next_decoded_text_font_;

  LotWUsers lotw_users_;
  Cloudlog cloudlog_;

  bool restart_sound_input_device_;
  bool restart_sound_output_device_;
  bool restart_tci_device_;

  Type2MsgGen type_2_msg_gen_;

  QStringListModel macros_;
  RearrangableMacrosModel next_macros_;
  QAction * macro_delete_action_;

  Bands bands_;
  IARURegions regions_;
  IARURegions::Region region_;
  Modes modes_;
  FrequencyList_v2_101 frequencies_;
  FrequencyList_v2_101 next_frequencies_;
  StationList stations_;
  StationList next_stations_;
  FrequencyDelta current_offset_;
  FrequencyDelta current_tx_offset_;

  QAction * frequency_delete_action_;
  QAction * frequency_insert_action_;
  QAction * load_frequencies_action_;
  QAction * save_frequencies_action_;
  QAction * merge_frequencies_action_;
  QAction * reset_frequencies_action_;
  FrequencyDialog * frequency_dialog_;

  QAction station_delete_action_;
  QAction station_insert_action_;
  StationDialog * station_dialog_;

  DecodeHighlightingModel decode_highlighing_model_;
  DecodeHighlightingModel next_decode_highlighing_model_;
  bool highlight_by_mode_;
  bool highlight_only_fields_;
  bool include_WAE_entities_;
  bool highlight_73_;
  bool highlight_orange_;
  bool highlight_blue_;
  bool bSpecialOp_;
  bool alternate_erase_button_;
  bool show_country_names_;
  bool show_greyline_;
  int LotW_days_since_upload_;

  // Experimental remote web dashboard controls (Settings -> General).
  QGroupBox * remote_web_group_box_ {nullptr};
  QLabel * remote_web_warning_label_ {nullptr};
  QCheckBox * remote_web_enable_check_box_ {nullptr};
  QSpinBox * remote_http_port_spin_box_ {nullptr};
  QLineEdit * remote_ws_bind_line_edit_ {nullptr};
  QLineEdit * remote_user_line_edit_ {nullptr};
  QLineEdit * remote_token_line_edit_ {nullptr};
  QGroupBox * dx_cluster_group_box_ {nullptr};
  QLineEdit * dx_cluster_host_line_edit_ {nullptr};
  QSpinBox * dx_cluster_port_spin_box_ {nullptr};
  QCheckBox * auto_spot_check_box_ {nullptr};
  QGroupBox * rtty_modem_group_box_ {nullptr};
  QDoubleSpinBox * rtty_baud_rate_spin_box_ {nullptr};
  QSpinBox * rtty_mark_tone_spin_box_ {nullptr};
  QSpinBox * rtty_shift_spin_box_ {nullptr};
  QCheckBox * rtty_reverse_check_box_ {nullptr};
  QComboBox * rtty_stop_bits_combo_box_ {nullptr};
  QLineEdit * rtty_macro_cq_line_edit_ {nullptr};
  QLineEdit * rtty_macro_73_line_edit_ {nullptr};

  TransceiverFactory::ParameterPack rig_params_;
  TransceiverFactory::ParameterPack saved_rig_params_;
  TransceiverFactory::Capabilities::PortType last_port_type_;
  bool rig_is_dummy_;
  bool is_tci_;
  bool rig_active_;
  bool have_rig_;
  bool rig_changed_;
  QPointer<MessageBox> rig_message_;
  TransceiverState cached_rig_state_;
  int rig_resolution_;          // see Transceiver::resolution signal
  CalibrationParams calibration_;
  bool frequency_calibration_disabled_; // not persistent
  unsigned transceiver_command_number_;
  QString dynamic_grid_;

  // configuration fields that we publish
  QString my_callsign_;
  QString my_grid_;
  QString lotw_pwd_;      //avt 9/23/25
  bool nonQsl_;      //avt 9/23/25
  QString FD_exchange_;
  QString RTTY_exchange_;
  double rtty_baud_rate_ {45.45};
  int rtty_mark_tone_ {2125};
  int rtty_shift_ {170};
  bool rtty_reverse_ {false};
  double rtty_stop_bits_ {2.0};
  QString rtty_macro_cq_ {QStringLiteral ("CQ CQ CQ DE <MYCALL> <MYCALL> K")};
  QString rtty_macro_73_ {QStringLiteral ("TU 73 SK")};
  QString Contest_Name_;
  QString Blacklist1_;
  QString Blacklist2_;
  QString Blacklist3_;
  QString Blacklist4_;
  QString Blacklist5_;
  QString Blacklist6_;
  QString Blacklist7_;
  QString Blacklist8_;
  QString Blacklist9_;
  QString Blacklist10_;
  QString Blacklist11_;
  QString Blacklist12_;
  QString Whitelist1_;
  QString Whitelist2_;
  QString Whitelist3_;
  QString Whitelist4_;
  QString Whitelist5_;
  QString Whitelist6_;
  QString Whitelist7_;
  QString Whitelist8_;
  QString Whitelist9_;
  QString Whitelist10_;
  QString Whitelist11_;
  QString Whitelist12_;
  QString Pass1_;
  QString Pass2_;
  QString Pass3_;
  QString Pass4_;
  QString Pass5_;
  QString Pass6_;
  QString Pass7_;
  QString Pass8_;
  QString Pass9_;
  QString Pass10_;
  QString Pass11_;
  QString Pass12_;
  QString Territory1_;
  QString Territory2_;
  QString Territory3_;
  QString Territory4_;
  QString highlight_orange_callsigns_;
  QString highlight_blue_callsigns_;
  QString hamlib_backed_up_;
  QString cloudLogApiUrl_;
  QString cloudLogApiKey_;
  bool remote_web_enabled_ {false};
  quint16 remote_http_port_ {19091};
  QString remote_ws_bind_ {"0.0.0.0"};
  QString remote_user_ {"admin"};
  QString remote_token_;
  QString dx_cluster_host_ {"iq8do.aricaserta.it"};
  quint16 dx_cluster_port_ {7300};
  bool auto_spot_enabled_ {false};

  QString OTPUrl_;
  QString OTPSeed_;
  bool  OTPEnabled_;
  bool  ShowOTP_;
  qint32 OTPinterval_;

  qint32 id_interval_;
  qint32 align_steps_;
  qint32 align_steps2_;
  qint32 ntrials_;
  qint32 volume_;
  qint32 aggressive_;
  qint32 RxBandwidth_;
  qint32 cloudLogStationID_;
  bool PWR_and_SWR_;
  bool check_SWR_;
  double degrade_;
  double txDelay_;
  bool tci_audio_;
  bool id_after_73_;
  bool tx_QSY_allowed_;
  bool progressBar_red_;
  bool spot_to_psk_reporter_;
  bool psk_reporter_tcpip_;
  bool monitor_off_at_startup_;
  bool monitor_last_used_;
  bool log_as_RTTY_;
  bool report_in_comments_;
  bool specOp_in_comments_;
  bool prompt_to_log_;
  bool autoLog_;
  bool contestingOnly_;
  bool ZZ00_;
  bool log4digitGrids_;
  bool decodes_from_top_;
  bool insert_blank_;
  bool detailed_blank_;
  bool DXCC_;
  bool gridMap_;
  bool gridMapAll_;
  bool ppfx_;
  bool miles_;
  bool quick_call_;
  bool map_single_click_starts_tx_;
  bool disable_TX_on_73_;
  bool force_call_1st_;
  bool alternate_bindings_;
  int watchdog_;
  int tune_watchdog_time_;
  bool tune_watchdog_;
  bool TX_messages_;
  bool enable_VHF_features_;
  bool decode_at_52s_;
  bool kHz_without_k_;
  bool button_coloring_disabled_;
  bool Wait_features_enabled_;
  bool showDistance_;
  bool showAzimuth_;
  bool align_;
  bool repeat_Tx_;
  bool auto_astro_;
  bool single_decode_;
  bool twoPass_;
  bool dt_clamp_custom_enabled_;
  qint32 dt_clamp_synced_ms_;
  qint32 dt_clamp_unsynced_ms_;
  bool highDPI_;
  bool largerTabWidget_;
  bool bSuperFox_;
  bool Individual_Contest_Name_;
  bool NCCC_Sprint_;
  bool Blacklisted_;
  bool Whitelisted_;
  bool AlwaysPass_;
  bool filters_for_Wait_and_Pounce_only_;
  bool filters_for_word2_;
  bool twoDays_;
  bool bCloudLog_;
  int  SelectedActivity_;
  bool x2ToneSpacing_;
  bool x4ToneSpacing_;
  bool use_dynamic_grid_;
  QString opCall_;
  QString udp_server_name_;
  bool udp_server_name_edited_;
  int dns_lookup_id_;
  port_type udp_server_port_;
  port_type udp_listen_port_;   // porta fissa dove Decodium ascolta comandi in ingresso
  QStringList udp_interface_names_;
  QString loopback_interface_name_;
  int udp_TTL_;
  QString n1mm_server_name_;
  port_type n1mm_server_port_;
  bool broadcast_to_n1mm_;
  bool accept_udp_requests_;
  bool udpWindowToFront_;
  bool udpWindowRestore_;
  DataMode data_mode_;
  MODE transceiver_mode_override_ {Transceiver::UNK};
  bool bLowSidelobes_;
  bool sortAlphabetically_;
  bool hideCARD_;
  bool AzElExtraLines_;
  bool pwrBandTxMemory_;
  bool pwrBandTuneMemory_;
  bool highlight_DXcall_;
  bool clear_DXcall_;
  bool highlight_DXgrid_;
  bool clear_DXgrid_;
  bool erase_BandActivity_;
  bool set_RXtoTX_;
  bool alert_CQ_;
  bool alert_MyCall_;
  bool alert_DXCC_;
  bool alert_DXCCOB_;
  bool alert_Grid_;
  bool alert_GridOB_;
  bool alert_Continent_;
  bool alert_ContinentOB_;
  bool alert_CQZ_;
  bool alert_CQZOB_;
  bool alert_ITUZ_;
  bool alert_ITUZOB_;
  bool alert_DXcall_;
  bool alert_QSYmessage_;
  bool alert_Enabled_;

  QAudioDevice audio_input_device_;
  QAudioDevice next_audio_input_device_;
  AudioDevice::Channel audio_input_channel_;
  AudioDevice::Channel next_audio_input_channel_;
  QAudioDevice audio_output_device_;
  QAudioDevice next_audio_output_device_;
  AudioDevice::Channel audio_output_channel_;
  AudioDevice::Channel next_audio_output_channel_;
  FileDownload cty_download;
  
  bool default_audio_input_device_selected_;
  bool default_audio_output_device_selected_;
  
  bool isExternalCtrlMode_;
 
  friend class Configuration;
};

#include "Configuration.moc"


// delegate to implementation class
Configuration::Configuration (QNetworkAccessManager * network_manager, QDir const& temp_directory,
                              QSettings * settings, LogBook * logbook, QWidget * parent)
  : m_ {this, network_manager, temp_directory, settings, logbook, parent}
{
}

Configuration::~Configuration ()
{
}
QDir Configuration::doc_dir () const {return m_->doc_dir_;}
QDir Configuration::data_dir () const {return m_->data_dir_;}
QDir Configuration::writeable_data_dir () const {return m_->writeable_data_dir_;}
QDir Configuration::temp_dir () const {return m_->temp_dir_;}

void Configuration::select_tab (int index) {m_->ui_->configuration_tabs->setCurrentIndex (index);}
int Configuration::exec () {return m_->exec ();}
bool Configuration::is_active () const {return m_->isVisible ();}

QAudioDevice const& Configuration::audio_input_device () const {return m_->audio_input_device_;}
AudioDevice::Channel Configuration::audio_input_channel () const {return m_->audio_input_channel_;}
QAudioDevice const& Configuration::audio_output_device () const {return m_->audio_output_device_;}
AudioDevice::Channel Configuration::audio_output_channel () const {return m_->audio_output_channel_;}
void Configuration::set_audio_input_device (QString const& device_name)
{
  if (device_name.isEmpty ())
    {
      return;
    }

  auto const devices = QMediaDevices::audioInputs ();
  Q_FOREACH (auto const& device, devices)
    {
      if (device.description () != device_name)
        {
          continue;
        }

      int max_channels = qMax (device.maximumChannelCount (), device.preferredFormat ().channelCount ());
      if (max_channels <= 0) max_channels = 1;

      m_->audio_input_device_ = device;
      m_->next_audio_input_device_ = device;
      if (max_channels < 2 && m_->audio_input_channel_ != AudioDevice::Mono)
        {
          m_->audio_input_channel_ = AudioDevice::Mono;
          m_->next_audio_input_channel_ = AudioDevice::Mono;
          m_->settings_->setValue ("AudioInputChannel", AudioDevice::toString (AudioDevice::Mono));
        }
      m_->settings_->setValue ("SoundInName", device.description ());
      m_->restart_sound_input_device_ = true;
      return;
    }
}

void Configuration::set_audio_output_device (QString const& device_name)
{
  if (device_name.isEmpty ())
    {
      return;
    }

  auto const devices = QMediaDevices::audioOutputs ();
  Q_FOREACH (auto const& device, devices)
    {
      if (device.description () != device_name)
        {
          continue;
        }

      int max_channels = qMax (device.maximumChannelCount (), device.preferredFormat ().channelCount ());
      if (max_channels <= 0) max_channels = 1;

      m_->audio_output_device_ = device;
      m_->next_audio_output_device_ = device;
      if (max_channels < 2 && m_->audio_output_channel_ != AudioDevice::Mono)
        {
          m_->audio_output_channel_ = AudioDevice::Mono;
          m_->next_audio_output_channel_ = AudioDevice::Mono;
          m_->settings_->setValue ("AudioOutputChannel", AudioDevice::toString (AudioDevice::Mono));
        }
      m_->settings_->setValue ("SoundOutName", device.description ());
      m_->restart_sound_output_device_ = true;
      return;
    }
}

void Configuration::set_audio_input_channel (AudioDevice::Channel channel)
{
  if (channel > AudioDevice::Both)
    {
      channel = AudioDevice::Mono;
    }
  if (m_->audio_input_device_.maximumChannelCount () < 2 && channel != AudioDevice::Mono)
    {
      channel = AudioDevice::Mono;
    }
  if (m_->audio_input_channel_ == channel && m_->next_audio_input_channel_ == channel)
    {
      return;
    }

  m_->audio_input_channel_ = channel;
  m_->next_audio_input_channel_ = channel;
  m_->settings_->setValue ("AudioInputChannel", AudioDevice::toString (channel));
  m_->restart_sound_input_device_ = true;
}

void Configuration::set_audio_output_channel (AudioDevice::Channel channel)
{
  if (channel > AudioDevice::Both)
    {
      channel = AudioDevice::Mono;
    }
  if (m_->audio_output_device_.maximumChannelCount () < 2 && channel != AudioDevice::Mono)
    {
      channel = AudioDevice::Mono;
    }
  if (m_->audio_output_channel_ == channel && m_->next_audio_output_channel_ == channel)
    {
      return;
    }

  m_->audio_output_channel_ = channel;
  m_->next_audio_output_channel_ = channel;
  m_->settings_->setValue ("AudioOutputChannel", AudioDevice::toString (channel));
  m_->restart_sound_output_device_ = true;
}
bool Configuration::restart_audio_input () const {return m_->restart_sound_input_device_;}
bool Configuration::restart_audio_output () const {return m_->restart_sound_output_device_;}
bool Configuration::restart_tci () const {return m_->restart_tci_device_;}
auto Configuration::type_2_msg_gen () const -> Type2MsgGen {return m_->type_2_msg_gen_;}
QString Configuration::my_callsign () const {return m_->my_callsign_;}
QString Configuration::lotw_pwd () const {return m_->lotw_pwd_;}      //avt 9/23/25
bool Configuration::nonQsl () const {return m_->nonQsl_;}      //avt 9/23/25
QFont Configuration::text_font () const {return m_->font_;}
QFont Configuration::decoded_text_font () const {return m_->decoded_text_font_;}
qint32 Configuration::id_interval () const {return m_->id_interval_;}
qint32 Configuration::align_steps () const {return m_->align_steps_;}
qint32 Configuration::align_steps2 () const {return m_->align_steps2_;}
qint32 Configuration::ntrials() const {return m_->ntrials_;}
qint32 Configuration::volume() const {return m_->volume_;}
qint32 Configuration::aggressive() const {return m_->aggressive_;}
double Configuration::degrade() const {return m_->degrade_;}
double Configuration::txDelay() const {return m_->txDelay_;}
qint32 Configuration::RxBandwidth() const {return m_->RxBandwidth_;}
bool Configuration::tci_audio () const {return m_->tci_audio_;}
bool Configuration::id_after_73 () const {return m_->id_after_73_;}
bool Configuration::tx_QSY_allowed () const {return m_->tx_QSY_allowed_;}
bool Configuration::progressBar_red () const {return m_->progressBar_red_;}
bool Configuration::spot_to_psk_reporter () const
{
  // rig must be open and working to spot externally
  return is_transceiver_online () && (m_->spot_to_psk_reporter_);
}
bool Configuration::psk_reporter_tcpip () const {return m_->psk_reporter_tcpip_;}
bool Configuration::monitor_off_at_startup () const {return false;}
bool Configuration::monitor_last_used () const {return m_->rig_is_dummy_ || m_->monitor_last_used_;}
bool Configuration::log_as_RTTY () const {return m_->log_as_RTTY_;}
bool Configuration::report_in_comments () const {return m_->report_in_comments_;}
bool Configuration::specOp_in_comments () const {return m_->specOp_in_comments_;}
bool Configuration::cloudlog_enabled () const {return m_->bCloudLog_;}
QString Configuration::cloudlog_api_url () const {return m_->cloudLogApiUrl_;}
QString Configuration::cloudlog_api_key () const {return m_->cloudLogApiKey_;}
qint32 Configuration::cloudlog_api_station_id () const {return m_->cloudLogStationID_;}
bool Configuration::prompt_to_log () const {return m_->prompt_to_log_;}
bool Configuration::autoLog() const {return !m_externalCtrlMode and m_->autoLog_;}    //avt 10/2/25
bool Configuration::contestingOnly() const {return m_->contestingOnly_;}
bool Configuration::ZZ00() const {return m_->ZZ00_;}
bool Configuration::log4digitGrids() const {return m_->log4digitGrids_;}
bool Configuration::decodes_from_top () const {return m_->decodes_from_top_;}
bool Configuration::insert_blank () const {return m_->insert_blank_;}
bool Configuration::detailed_blank () const {return m_->detailed_blank_;}
bool Configuration::DXCC () const {return m_->DXCC_;}
bool Configuration::GridMap() const { return m_->gridMap_;}
bool Configuration::GridMapAll() const { return m_->gridMapAll_;}
bool Configuration::show_greyline () const {return m_->show_greyline_;}
bool Configuration::ppfx() const {return m_->ppfx_;}
bool Configuration::miles () const {return m_->miles_;}
bool Configuration::quick_call () const {return !m_externalCtrlMode and m_->quick_call_;}   //avt 10/2/25
bool Configuration::map_single_click_starts_tx () const {return m_->map_single_click_starts_tx_;}
bool Configuration::disable_TX_on_73 () const {return m_->disable_TX_on_73_;}
bool Configuration::force_call_1st() const {return m_->force_call_1st_;}
bool Configuration::alternate_bindings() const {return m_->alternate_bindings_;}
int Configuration::watchdog () const {return m_->watchdog_;}
void Configuration::set_watchdog (int minutes)
{
  m_->watchdog_ = qBound (0, minutes, 999);
  if (m_->ui_ && m_->ui_->tx_watchdog_spin_box)
    {
      bool const blocked = m_->ui_->tx_watchdog_spin_box->blockSignals (true);
      m_->ui_->tx_watchdog_spin_box->setValue (m_->watchdog_);
      m_->ui_->tx_watchdog_spin_box->blockSignals (blocked);
    }
  m_->settings_->setValue ("TxWatchdog", m_->watchdog_);
  m_->settings_->sync ();
}
int Configuration::tune_watchdog_time () const {return m_->tune_watchdog_time_;}
bool Configuration::tune_watchdog () const {return m_->tune_watchdog_;}
bool Configuration::TX_messages () const {return m_->TX_messages_;}
bool Configuration::enable_VHF_features () const {return m_->enable_VHF_features_;}
bool Configuration::decode_at_52s () const {return m_->decode_at_52s_;}
bool Configuration::kHz_without_k () const {return m_->kHz_without_k_;}
bool Configuration::button_coloring_disabled () const {return m_->button_coloring_disabled_;}
bool Configuration::Wait_features_enabled () const {return !m_externalCtrlMode and m_->Wait_features_enabled_;}    //avt 10/2/25
bool Configuration::showDistance() const {return m_->showDistance_;}
bool Configuration::showAzimuth() const {return m_->showAzimuth_;}
bool Configuration::align() const {return m_->align_;}
bool Configuration::repeat_Tx () const {return m_->repeat_Tx_;}
bool Configuration::auto_astro () const {return m_->auto_astro_;}
bool Configuration::single_decode () const {return m_->single_decode_;}
bool Configuration::twoPass() const {return m_->twoPass_;}
bool Configuration::highDPI() const {return m_->highDPI_;}
bool Configuration::largerTabWidget() const {return m_->largerTabWidget_;}
bool Configuration::superFox() const {return m_->bSuperFox_;}
bool Configuration::Individual_Contest_Name() const {return m_->Individual_Contest_Name_;}
bool Configuration::NCCC_Sprint() const {return m_->NCCC_Sprint_;}
bool Configuration::Blacklisted() const {return m_->Blacklisted_;}
bool Configuration::Whitelisted() const {return m_->Whitelisted_;}
bool Configuration::AlwaysPass() const {return m_->AlwaysPass_;}
bool Configuration::filters_for_Wait_and_Pounce_only() const {return m_->filters_for_Wait_and_Pounce_only_;}
bool Configuration::filters_for_word2() const {return m_->filters_for_word2_;}
bool Configuration::twoDays() const {return m_->twoDays_;}
bool Configuration::PWR_and_SWR () const {return (m_externalCtrlMode and is_pwr_swr_supported()) or m_->PWR_and_SWR_;}  //avt 1/25/26
bool Configuration::check_SWR () const {return m_->check_SWR_;}
bool Configuration::x2ToneSpacing() const {return m_->x2ToneSpacing_;}
bool Configuration::x4ToneSpacing() const {return m_->x4ToneSpacing_;}
bool Configuration::split_mode () const {return m_->split_mode ();}
void Configuration::set_split_mode (QString const& mode, bool reopen_rig) {m_->set_split_mode (mode, reopen_rig);}
QString Configuration::opCall() const {return m_->opCall_;}
void Configuration::opCall (QString const& call) {m_->opCall_ = call;}
QString Configuration::udp_server_name () const {return m_->udp_server_name_;}
auto Configuration::udp_server_port () const -> port_type {return m_->udp_server_port_;}
auto Configuration::udp_listen_port () const -> port_type {return m_->udp_listen_port_;}
QStringList Configuration::udp_interface_names () const {return m_->udp_interface_names_;}
int Configuration::udp_TTL () const {return m_->udp_TTL_;}
bool Configuration::accept_udp_requests () const {return m_->accept_udp_requests_;}
QString Configuration::n1mm_server_name () const {return m_->n1mm_server_name_;}
auto Configuration::n1mm_server_port () const -> port_type {return m_->n1mm_server_port_;}
bool Configuration::broadcast_to_n1mm () const {return m_->broadcast_to_n1mm_;}
bool Configuration::broadcast_to_cloudlog () const {return m_->bCloudLog_;}
bool Configuration::lowSidelobes() const {return m_->bLowSidelobes_;}
bool Configuration::udpWindowToFront () const {return m_->udpWindowToFront_;}
bool Configuration::udpWindowRestore () const {return m_->udpWindowRestore_;}
Bands * Configuration::bands () {return &m_->bands_;}
Bands const * Configuration::bands () const {return &m_->bands_;}
StationList * Configuration::stations () {return &m_->stations_;}
StationList const * Configuration::stations () const {return &m_->stations_;}
IARURegions::Region Configuration::region () const {return m_->region_;}
FrequencyList_v2_101 * Configuration::frequencies () {return &m_->frequencies_;}
FrequencyList_v2_101 const * Configuration::frequencies () const {return &m_->frequencies_;}
QStringListModel * Configuration::macros () {return &m_->macros_;}
QStringListModel const * Configuration::macros () const {return &m_->macros_;}
QDir Configuration::save_directory () const {return m_->save_directory_;}
QDir Configuration::azel_directory () const {return m_->azel_directory_;}
QString Configuration::rig_name () const {return m_->rig_params_.rig_name;}
bool Configuration::AzElExtraLines () const {return m_->AzElExtraLines_;}
bool Configuration::pwrBandTxMemory () const {return m_->pwrBandTxMemory_;}
bool Configuration::pwrBandTuneMemory () const {return m_->pwrBandTuneMemory_;}
LotWUsers const& Configuration::lotw_users () const {return m_->lotw_users_;}
DecodeHighlightingModel const& Configuration::decode_highlighting () const {return m_->decode_highlighing_model_;}
bool Configuration::highlight_by_mode () const {return m_->highlight_by_mode_;}
bool Configuration::highlight_only_fields () const {return m_->highlight_only_fields_;}
bool Configuration::include_WAE_entities () const {return m_->include_WAE_entities_;}
bool Configuration::highlight_73 () const {return m_->highlight_73_;}
bool Configuration::highlight_orange () const {return m_->highlight_orange_;}
bool Configuration::highlight_blue () const {return m_->highlight_blue_;}
bool Configuration::bSpecialOp () const {return m_->bSpecialOp_;}
bool Configuration::alternate_erase_button () const {return m_->alternate_erase_button_;}
bool Configuration::show_country_names () const {return m_->show_country_names_;}
bool Configuration::highlight_DXcall () const {return m_->highlight_DXcall_;}
bool Configuration::clear_DXcall () const {return !m_externalCtrlMode and m_->clear_DXcall_;}   //avt 10/2/25
bool Configuration::highlight_DXgrid () const {return m_->highlight_DXgrid_;}
bool Configuration::clear_DXgrid () const {return !m_externalCtrlMode and m_->clear_DXgrid_;}   //avt 10/2/25
bool Configuration::erase_BandActivity () const {return m_->erase_BandActivity_;}
bool Configuration::set_RXtoTX () const {return m_->set_RXtoTX_;}
bool Configuration::alert_CQ () const {return m_->alert_CQ_;}
bool Configuration::alert_MyCall () const {return m_->alert_MyCall_;}
bool Configuration::alert_DXCC () const {return m_->alert_DXCC_;}
bool Configuration::alert_DXCCOB () const {return m_->alert_DXCCOB_;}
bool Configuration::alert_Grid () const {return m_->alert_Grid_;}
bool Configuration::alert_GridOB () const {return m_->alert_GridOB_;}
bool Configuration::alert_Continent () const {return m_->alert_Continent_;}
bool Configuration::alert_ContinentOB () const {return m_->alert_ContinentOB_;}
bool Configuration::alert_CQZ () const {return m_->alert_CQZ_;}
bool Configuration::alert_CQZOB () const {return m_->alert_CQZOB_;}
bool Configuration::alert_ITUZ () const {return m_->alert_ITUZ_;}
bool Configuration::alert_ITUZOB () const {return m_->alert_ITUZOB_;}
bool Configuration::alert_DXcall () const {return m_->alert_DXcall_;}
bool Configuration::alert_QSYmessage () const {return m_->alert_QSYmessage_;}
bool Configuration::alert_Enabled () const {return m_->alert_Enabled_;}


void Configuration::set_CTY_DAT_version(QString const& version)
{
  m_->set_CTY_DAT_version(version);
}

void Configuration::read_CALL3_version ()
{
  m_->read_CALL3_version ();
}

void Configuration::set_calibration (CalibrationParams params)
{
  m_->calibration_ = params;
}

void Configuration::enable_calibration (bool on)
{
  auto target_frequency = m_->remove_calibration (m_->cached_rig_state_.frequency ()) - m_->current_offset_;
  m_->frequency_calibration_disabled_ = !on;
  transceiver_frequency (target_frequency);
}

bool Configuration::is_transceiver_online () const
{
  return m_->rig_active_;
}

void Configuration::refresh_audio_devices ()
{
  SettingsGroup g {m_->settings_, "Configuration"};
  m_->find_audio_devices ();
  m_->audio_input_device_ = m_->next_audio_input_device_;
  m_->audio_input_channel_ = m_->next_audio_input_channel_;
  m_->audio_output_device_ = m_->next_audio_output_device_;
  m_->audio_output_channel_ = m_->next_audio_output_channel_;
}

bool Configuration::is_dummy_rig () const
{
  return m_->rig_is_dummy_;
}

bool Configuration::is_tci () const
{
  return m_->is_tci_;
}

bool Configuration::transceiver_online (bool show_error)
{
  if (should_trace_transceiver_state (m_->cached_rig_state_))
    {
      LOG_TRACE (m_->cached_rig_state_);
    }
  return m_->have_rig (show_error);
}

int Configuration::transceiver_resolution () const
{
  return m_->rig_resolution_;
}

void Configuration::transceiver_offline ()
{
  if (should_trace_transceiver_state (m_->cached_rig_state_))
    {
      LOG_TRACE (m_->cached_rig_state_);
    }
  m_->close_rig ();
}

void Configuration::transceiver_frequency (Frequency f)
{
  if (f || should_trace_transceiver_state (m_->cached_rig_state_))
    {
      LOG_TRACE (f << ' ' << m_->cached_rig_state_);
    }
  m_->transceiver_frequency (f);
}

void Configuration::transceiver_tx_frequency (Frequency f)
{
  if (f || should_trace_transceiver_state (m_->cached_rig_state_))
    {
      LOG_TRACE (f << ' ' << m_->cached_rig_state_);
    }
  m_->transceiver_tx_frequency (f);
}

void Configuration::transceiver_mode (MODE mode)
{
  if (should_trace_transceiver_state (m_->cached_rig_state_))
    {
      LOG_TRACE (mode << ' ' << m_->cached_rig_state_);
    }
  m_->transceiver_mode (mode);
}

void Configuration::set_transceiver_mode_override (MODE mode)
{
  if (should_trace_transceiver_state (m_->cached_rig_state_))
    {
      LOG_TRACE (mode << ' ' << m_->cached_rig_state_);
    }
  m_->set_transceiver_mode_override (mode);
}

void Configuration::transceiver_ptt (bool on)
{
  if (on || should_trace_transceiver_state (m_->cached_rig_state_))
    {
      LOG_TRACE (on << ' ' << m_->cached_rig_state_);
    }
  m_->transceiver_ptt (on);
}

void Configuration::transceiver_send_morse (QString const& text, int wpm)
{
  m_->transceiver_send_morse (text, wpm);
}

void Configuration::transceiver_audio (bool on)
{
  if (on || should_trace_transceiver_state (m_->cached_rig_state_))
    {
      LOG_TRACE (on << ' ' << m_->cached_rig_state_);
    }
  m_->transceiver_audio (on);
}

void Configuration::transceiver_tune (bool on)
{
  if (on || should_trace_transceiver_state (m_->cached_rig_state_))
    {
      LOG_TRACE (on << ' ' << m_->cached_rig_state_);
    }
  m_->transceiver_tune (on);
}

void Configuration::transceiver_period (double period)
{
#if WSJT_TRACE_CAT
  qDebug () << "Configuration::transceiver_period:" << period << m_->cached_rig_state_;
#endif

  m_->transceiver_period (period);
}

void Configuration::transceiver_blocksize (qint32 blocksize)
{
#if WSJT_TRACE_CAT
  qDebug () << "Configuration::transceiver_blocksize:" << blocksize << m_->cached_rig_state_;
#endif

  m_->transceiver_blocksize (blocksize);
}

void Configuration::transceiver_modulator_start(QString jtmode, unsigned symbolslength, double framespersymbol, double trfrequency,
                     double tonespacing, bool synchronize, bool fastmode, double dbsnr, double trperiod)
{
#if WSJT_TRACE_CAT
  qDebug () << "Configuration::transceiver_modulator_start:" << symbolslength << m_->cached_rig_state_;
#endif

  m_->transceiver_modulator_start(jtmode, symbolslength,framespersymbol,trfrequency,tonespacing,synchronize,fastmode,dbsnr,trperiod);
}

void Configuration::transceiver_modulator_stop (bool on)
{
#if WSJT_TRACE_CAT
  qDebug () << "Configuration::transceiver_stop:" << on << m_->cached_rig_state_;
#endif

  m_->transceiver_modulator_stop (on);
}

void Configuration::transceiver_spread (double spread)
{
#if WSJT_TRACE_CAT
  qDebug () << "Configuration::transceiver_spread:" << spread << m_->cached_rig_state_;
#endif

  m_->transceiver_spread (spread);
}

void Configuration::transceiver_nsym (qint32 nsym)
{
#if WSJT_TRACE_CAT
  qDebug () << "Configuration::transceiver_nsym:" << nsym << m_->cached_rig_state_;
#endif

  m_->transceiver_nsym (nsym);
}

void Configuration::transceiver_trfrequency (double trfrequency)
{
#if WSJT_TRACE_CAT
  qDebug () << "Configuration::transceiver_trfrequency:" << trfrequency << m_->cached_rig_state_;
#endif

  m_->transceiver_trfrequency (trfrequency);
}

void Configuration::transceiver_txvolume (qreal txvolume)
{
#if WSJT_TRACE_CAT
  qDebug () << "Configuration::transceiver_txvolume:" << txvolume << m_->cached_rig_state_;
#endif

  m_->transceiver_txvolume (txvolume);
}

void Configuration::transceiver_volume (qreal volume)
{
#if WSJT_TRACE_CAT
  qDebug () << "Configuration::transceiver_volume:" << volume << m_->cached_rig_state_;
#endif

  m_->transceiver_volume (volume);
}


void Configuration::sync_transceiver (bool force_signal, bool enforce_mode_and_split)
{
  if (should_trace_transceiver_state (m_->cached_rig_state_, force_signal || enforce_mode_and_split))
    {
      LOG_TRACE ("force signal: " << force_signal << " enforce_mode_and_split: " << enforce_mode_and_split << ' ' << m_->cached_rig_state_);
    }
  m_->sync_transceiver (force_signal);
  if (!enforce_mode_and_split)
    {
      m_->transceiver_tx_frequency (0);
    }
}

void Configuration::invalidate_audio_input_device (QString /* error */)
{
  m_->audio_input_device_ = QAudioDevice {};
}

void Configuration::invalidate_audio_output_device (QString /* error */)
{
  m_->audio_output_device_ = QAudioDevice {};
}

// OTP seed can be empty, in which case it is not used, or a valid 16 character base32 string.
bool Configuration::validate_otp_seed(QString seed)
{
  if (seed.isEmpty())
    {
      return true;
    }
  if (seed.size() != 16)
    {
      return false;
    }
  for (QChar c: seed)
  {
    if (!QString(BASE32_CHARSET).contains(c))
    {
      return false;
    }
  }
  return true;
}
bool Configuration::valid_n1mm_info () const
{
  // do very rudimentary checking on the n1mm server name and port number.
  //
  auto server_name = m_->n1mm_server_name_;
  auto port_number = m_->n1mm_server_port_;
  return(!(server_name.trimmed().isEmpty() || port_number == 0));
}

QString Configuration::my_grid() const
{
  auto the_grid = m_->my_grid_;
  if (m_->use_dynamic_grid_ && m_->dynamic_grid_.size () >= 4) {
    the_grid = m_->dynamic_grid_;
  }
  return the_grid;
}

QString Configuration::Field_Day_Exchange() const
{
  return m_->FD_exchange_;
}

QString Configuration::RTTY_Exchange() const
{
  return m_->RTTY_exchange_;
}

double Configuration::rtty_baud_rate () const
{
  return m_->rtty_baud_rate_;
}

int Configuration::rtty_mark_tone () const
{
  return m_->rtty_mark_tone_;
}

int Configuration::rtty_shift () const
{
  return m_->rtty_shift_;
}

bool Configuration::rtty_reverse () const
{
  return m_->rtty_reverse_;
}

double Configuration::rtty_stop_bits () const
{
  return m_->rtty_stop_bits_;
}

QString Configuration::rtty_macro_cq () const
{
  return m_->rtty_macro_cq_;
}

QString Configuration::rtty_macro_73 () const
{
  return m_->rtty_macro_73_;
}

QString Configuration::Contest_Name() const
{
  return m_->Contest_Name_;
}

QString Configuration::Blacklist1() const
{
  return m_->Blacklist1_;
}

QString Configuration::Blacklist2() const
{
  return m_->Blacklist2_;
}

QString Configuration::Blacklist3() const
{
  return m_->Blacklist3_;
}

QString Configuration::Blacklist4() const
{
  return m_->Blacklist4_;
}

QString Configuration::Blacklist5() const
{
  return m_->Blacklist5_;
}

QString Configuration::Blacklist6() const
{
  return m_->Blacklist6_;
}

QString Configuration::Blacklist7() const
{
  return m_->Blacklist7_;
}

QString Configuration::Blacklist8() const
{
  return m_->Blacklist8_;
}

QString Configuration::Blacklist9() const
{
  return m_->Blacklist9_;
}

QString Configuration::Blacklist10() const
{
  return m_->Blacklist10_;
}

QString Configuration::Blacklist11() const
{
  return m_->Blacklist11_;
}

QString Configuration::Blacklist12() const
{
  return m_->Blacklist12_;
}

QString Configuration::Whitelist1() const
{
  return m_->Whitelist1_;
}

QString Configuration::Whitelist2() const
{
  return m_->Whitelist2_;
}

QString Configuration::Whitelist3() const
{
  return m_->Whitelist3_;
}

QString Configuration::Whitelist4() const
{
  return m_->Whitelist4_;
}

QString Configuration::Whitelist5() const
{
  return m_->Whitelist5_;
}

QString Configuration::Whitelist6() const
{
  return m_->Whitelist6_;
}

QString Configuration::Whitelist7() const
{
  return m_->Whitelist7_;
}

QString Configuration::Whitelist8() const
{
  return m_->Whitelist8_;
}

QString Configuration::Whitelist9() const
{
  return m_->Whitelist9_;
}

QString Configuration::Whitelist10() const
{
  return m_->Whitelist10_;
}

QString Configuration::Whitelist11() const
{
  return m_->Whitelist11_;
}

QString Configuration::Whitelist12() const
{
  return m_->Whitelist12_;
}

QString Configuration::Pass1() const
{
  return m_->Pass1_;
}

QString Configuration::Pass2() const
{
  return m_->Pass2_;
}

QString Configuration::Pass3() const
{
  return m_->Pass3_;
}

QString Configuration::Pass4() const
{
  return m_->Pass4_;
}

QString Configuration::Pass5() const
{
  return m_->Pass5_;
}

QString Configuration::Pass6() const
{
  return m_->Pass6_;
}

QString Configuration::Pass7() const
{
  return m_->Pass7_;
}

QString Configuration::Pass8() const
{
  return m_->Pass8_;
}

QString Configuration::Pass9() const
{
  return m_->Pass9_;
}

QString Configuration::Pass10() const
{
  return m_->Pass10_;
}

QString Configuration::Pass11() const
{
  return m_->Pass11_;
}

QString Configuration::Pass12() const
{
  return m_->Pass12_;
}

QString Configuration::Territory1() const
{
  return m_->Territory1_;
}

QString Configuration::Territory2() const
{
  return m_->Territory2_;
}

QString Configuration::Territory3() const
{
  return m_->Territory3_;
}

QString Configuration::Territory4() const
{
  return m_->Territory4_;
}

QString Configuration::highlight_orange_callsigns() const
{
  return m_->highlight_orange_callsigns_;
}

QString Configuration::highlight_blue_callsigns() const
{
  return m_->highlight_blue_callsigns_;
}

auto Configuration::special_op_id () const -> SpecialOperatingActivity
{
  return m_->bSpecialOp_ ? static_cast<SpecialOperatingActivity> (m_->SelectedActivity_) : SpecialOperatingActivity::NONE;
}

void Configuration::set_location (QString const& grid_descriptor)
{
  // change the dynamic grid
  // qDebug () << "Configuration::set_location - location:" << grid_descriptor;
  m_->dynamic_grid_ = grid_descriptor.trimmed ();
}

void Configuration::setSpecial_Q65_Pileup()
{
  m_->bSpecialOp_=true;
  m_->ui_->gbSpecialOpActivity->setChecked(m_->bSpecialOp_);
  m_->ui_->rbQ65pileup->setChecked(true);
  m_->SelectedActivity_ = static_cast<int> (SpecialOperatingActivity::Q65_PILEUP);
  m_->write_settings();
}

void Configuration::setSpecial_Hound()
{
  m_->bSpecialOp_=true;
  m_->ui_->gbSpecialOpActivity->setChecked(m_->bSpecialOp_);
  m_->ui_->rbHound->setChecked(true);
  m_->SelectedActivity_ = static_cast<int> (SpecialOperatingActivity::HOUND);
  m_->write_settings();
}

void Configuration::setSpecial_Fox()
{
  m_->bSpecialOp_=true;
  m_->ui_->gbSpecialOpActivity->setChecked(m_->bSpecialOp_);
  m_->ui_->rbFox->setChecked(true);
  m_->SelectedActivity_ = static_cast<int> (SpecialOperatingActivity::FOX);
  m_->write_settings();
}

void Configuration::setSpecial_Activity(int activity)
{
  int const activityId = qBound(static_cast<int> (SpecialOperatingActivity::NONE),
                                activity,
                                static_cast<int> (SpecialOperatingActivity::Q65_PILEUP));
  bool const enabled = activityId != static_cast<int> (SpecialOperatingActivity::NONE);
  m_->bSpecialOp_ = enabled;
  m_->ui_->gbSpecialOpActivity->setChecked(m_->bSpecialOp_);
  if (enabled) {
    auto * button = m_->ui_->special_op_activity_button_group->button(activityId);
    if (button) {
      button->setChecked(true);
    }
    m_->SelectedActivity_ = activityId;
  }
  // A mode toggle must not rewrite unrelated credentials/keychain entries.
  SettingsGroup group {m_->settings_, "Configuration"};
  m_->settings_->setValue("SpecialOpActivity", m_->bSpecialOp_);
  m_->settings_->setValue("SelectedActivity", m_->SelectedActivity_);
}

void Configuration::setSpecial_None()
{
  m_->bSpecialOp_=false;
  m_->ui_->gbSpecialOpActivity->setChecked(m_->bSpecialOp_);
  m_->write_settings();
}

void Configuration::setSpecial_On()
{
  m_->bSpecialOp_=true;
  m_->ui_->gbSpecialOpActivity->setChecked(m_->bSpecialOp_);
  m_->write_settings();
}

void Configuration::toggle_SF()
{
  if (m_->bSuperFox_) {
    m_->ui_->cbSuperFox->setChecked(false);
  } else {
    m_->ui_->cbSuperFox->setChecked(true);
  }
  m_->bSuperFox_ = m_->ui_->cbSuperFox->isChecked ();
  SettingsGroup group {m_->settings_, "Configuration"};
  m_->settings_->setValue("SuperFox", m_->bSuperFox_);
}

QString Configuration::OTPSeed() const
{
  return m_->OTPSeed_;
}

QString Configuration::OTPUrl() const
{
  return m_->OTPUrl_;
}

unsigned int Configuration::OTPinterval() const
{
  return m_->OTPinterval_;
}

bool Configuration::OTPEnabled() const
{
  return m_->OTPSeed_.size() == 16 && m_->OTPEnabled_;
}

bool Configuration::ShowOTP () const
{
  return m_->ShowOTP_;
}

bool Configuration::remote_web_enabled () const
{
  return m_->remote_web_enabled_;
}

quint16 Configuration::remote_http_port () const
{
  return m_->remote_http_port_;
}

QString Configuration::remote_ws_bind () const
{
  return m_->remote_ws_bind_;
}

QString Configuration::remote_user () const
{
  return m_->remote_user_;
}

QString Configuration::remote_token () const
{
  return m_->remote_token_;
}

QString Configuration::dx_cluster_host () const
{
  return m_->dx_cluster_host_;
}

quint16 Configuration::dx_cluster_port () const
{
  return m_->dx_cluster_port_;
}

bool Configuration::auto_spot_enabled () const
{
  return m_->auto_spot_enabled_;
}

void Configuration::setExternalCtrlMode(bool active) 
{         //avt  10/2/25
  m_externalCtrlMode = active;
  m_->isExternalCtrlMode_ = active;
  m_->ui_->enable_Wait_features_check_box->setVisible (!active);
  m_->set_rig_invariants ();
}

void Configuration::setPskReporter(bool enable)
{
  m_->spot_to_psk_reporter_ = enable;
  m_->ui_->psk_reporter_check_box->setChecked (enable);
}


bool Configuration::is_pwr_swr_supported() const
{
  return TransceiverFactory::basic_transceiver_name_ != m_->ui_->rig_combo_box->currentText ()
        && !m_->ui_->rig_combo_box->currentText().startsWith("OmniRig") 
        && !m_->ui_->rig_combo_box->currentText().startsWith("OmniRig") 
        && !m_->ui_->rig_combo_box->currentText().startsWith("DX Lab") 
        && !m_->ui_->rig_combo_box->currentText().startsWith("Ham Radio") 
        && !m_->ui_->rig_combo_box->currentText().startsWith("Kenwood TS-480") 
        && !m_->ui_->rig_combo_box->currentText().startsWith("Kenwood TS-850") 
        && !m_->ui_->rig_combo_box->currentText().startsWith("Kenwood TS-870");
}


namespace
{
#if defined (Q_OS_MAC)
  char const * app_root = "/../../../";
#else
  char const * app_root = "/../";
#endif

#if defined (Q_OS_MAC)
  QString mac_bundle_resources_path ()
  {
    return QDir::cleanPath (QDir {QApplication::applicationDirPath ()}.absoluteFilePath ("../Resources"));
  }
#endif

  QString doc_path ()
  {
#if CMAKE_BUILD
#if defined (Q_OS_MAC)
    auto const resources = mac_bundle_resources_path ();
    auto const bundled_doc = QDir::cleanPath (resources + "/doc/wsjtx");
    if (QDir {bundled_doc}.exists ())
      {
        return bundled_doc;
      }
    auto const bundled_doc_root = QDir::cleanPath (resources + "/doc");
    if (QDir {bundled_doc_root}.exists ())
      {
        return bundled_doc_root;
      }
#endif
    if (QDir::isRelativePath (CMAKE_INSTALL_DOCDIR))
      {
        auto const candidate = QDir::cleanPath (QApplication::applicationDirPath () + app_root + CMAKE_INSTALL_DOCDIR);
        if (QDir {candidate}.exists ())
          {
            return candidate;
          }
        return candidate;
      }
    return CMAKE_INSTALL_DOCDIR;
#else
    return QApplication::applicationDirPath ();
#endif
  }

  QString data_path ()
  {
#if CMAKE_BUILD
#if defined (Q_OS_MAC)
    auto const resources = mac_bundle_resources_path ();
    auto const bundled_data = QDir::cleanPath (resources + "/wsjtx");
    if (QDir {bundled_data}.exists ())
      {
        return bundled_data;
      }
    if (QDir {resources}.exists ())
      {
        return resources;
      }
#endif
    if (QDir::isRelativePath (CMAKE_INSTALL_DATADIR))
      {
        auto const data_root = QDir::cleanPath (QApplication::applicationDirPath () + app_root + CMAKE_INSTALL_DATADIR);
        auto const candidate = QDir::cleanPath (data_root + QChar {'/'} + CMAKE_PROJECT_NAME);
        if (QDir {candidate}.exists ())
          {
            return candidate;
          }
        if (QDir {data_root}.exists ())
          {
            return data_root;
          }
        return candidate;
      }
    return CMAKE_INSTALL_DATADIR;
#else
    return QApplication::applicationDirPath ();
#endif
  }

  QDir embedded_legacy_writeable_data_dir ()
  {
    QString const explicit_path =
      qApp ? qApp->property ("decodiumEmbeddedLegacyDataDir").toString ().trimmed ()
           : QString {};
    if (!explicit_path.isEmpty ())
      {
        QDir dir {explicit_path};
        dir.mkpath (QStringLiteral ("."));
        return dir;
      }

    QString root = QStandardPaths::writableLocation (QStandardPaths::GenericDataLocation);
    if (root.isEmpty ())
      {
        root = QStandardPaths::writableLocation (QStandardPaths::AppLocalDataLocation);
      }

    QString leaf = QApplication::applicationName ().trimmed ();
    if (leaf.isEmpty ())
      {
        leaf = QStringLiteral ("ft2");
      }

    QDir dir {root};
    dir.mkpath (leaf);
    return QDir {dir.absoluteFilePath (leaf)};
  }

  QDir effective_writeable_data_dir ()
  {
    bool const embedded_legacy_shell =
      qApp && qApp->property ("decodiumEmbeddedLegacyShell").toBool ();
    if (embedded_legacy_shell)
      {
        return embedded_legacy_writeable_data_dir ();
      }
    return QDir {QStandardPaths::writableLocation (QStandardPaths::AppLocalDataLocation)};
  }
}

Configuration::impl::impl (Configuration * self, QNetworkAccessManager * network_manager
                           , QDir const& temp_directory, QSettings * settings, LogBook * logbook
                           , QWidget * parent)
  : QDialog {parent}
  , self_ {self}
  , transceiver_thread_ {nullptr}
  , ui_ {new Ui::configuration_dialog}
  , network_manager_ {network_manager}
  , settings_ {settings}
  , logbook_ {logbook}
  , doc_dir_ {doc_path ()}
  , data_dir_ {data_path ()}
  , temp_dir_ {temp_directory}
  , writeable_data_dir_ {effective_writeable_data_dir ()}
  , lotw_users_ {network_manager_}
  , cloudlog_ {self, network_manager_}
  , restart_sound_input_device_ {false}
  , restart_sound_output_device_ {false}
  , restart_tci_device_ {false}
  , frequencies_ {&bands_}
  , next_frequencies_ {&bands_}
  , stations_ {&bands_}
  , next_stations_ {&bands_}
  , current_offset_ {0}
  , current_tx_offset_ {0}
  , frequency_dialog_ {new FrequencyDialog {&regions_, &modes_, this}}
  , station_delete_action_ {tr ("&Delete"), nullptr}
  , station_insert_action_ {tr ("&Insert ..."), nullptr}
  , station_dialog_ {new StationDialog {&next_stations_, &bands_, this}}
  , highlight_by_mode_ {false}
  , highlight_only_fields_ {false}
  , include_WAE_entities_ {false}
  , highlight_73_ {false}
  , highlight_orange_ {false}
  , highlight_blue_ {false}
  , bSpecialOp_ {false}
  , alternate_erase_button_ {false}
  , show_country_names_ {false}
  , show_greyline_ {true}
  , LotW_days_since_upload_ {0}
  , last_port_type_ {TransceiverFactory::Capabilities::none}
  , rig_is_dummy_ {false}
  , is_tci_ {false}
  , rig_active_ {false}
  , have_rig_ {false}
  , rig_changed_ {false}
  , rig_resolution_ {0}
  , frequency_calibration_disabled_ {false}
  , transceiver_command_number_ {0}
  , degrade_ {0.}               // initialize to zero each run, not
                                // saved in settings
  , udp_server_name_edited_ {false}
  , dns_lookup_id_ {-1}
  , default_audio_input_device_selected_ {false}
  , default_audio_output_device_selected_ {false}
  , isExternalCtrlMode_ {false}
{
  ui_->setupUi (this);

  // Experimental remote web dashboard settings.
  // Kept in General tab to be immediately discoverable.
  if (auto * generalLayout = qobject_cast<QVBoxLayout *> (ui_->general_tab->layout ()))
    {
      remote_web_group_box_ = new QGroupBox {tr ("Remote Web Dashboard (LAN)"), this};
      auto * remoteLayout = new QGridLayout {remote_web_group_box_};

      remote_web_warning_label_ = new QLabel {tr ("ATTENZIONE SEZIONE SPERIMENTALE"), remote_web_group_box_};
      QFont warnFont = remote_web_warning_label_->font ();
      warnFont.setBold (true);
      remote_web_warning_label_->setFont (warnFont);
      remote_web_warning_label_->setStyleSheet (QStringLiteral ("color:#b00020;"));

      remote_web_enable_check_box_ = new QCheckBox {tr ("Enable remote web dashboard"), remote_web_group_box_};
      remote_web_enable_check_box_->setToolTip (
        tr ("Enables the HTTP/WS remote dashboard for browser control on your LAN."));

      auto * remotePortLabel = new QLabel {tr ("HTTP port:"), remote_web_group_box_};
      remote_http_port_spin_box_ = new QSpinBox {remote_web_group_box_};
      remote_http_port_spin_box_->setRange (1025, 65535);
      remote_http_port_spin_box_->setValue (19091);
      remote_http_port_spin_box_->setToolTip (
        tr ("HTTP dashboard port. WebSocket port is HTTP port minus 1."));
      remotePortLabel->setBuddy (remote_http_port_spin_box_);

      auto * remoteBindLabel = new QLabel {tr ("WS bind address:"), remote_web_group_box_};
      remote_ws_bind_line_edit_ = new QLineEdit {remote_web_group_box_};
      remote_ws_bind_line_edit_->setPlaceholderText (QStringLiteral ("0.0.0.0"));
      remote_ws_bind_line_edit_->setToolTip (
        tr ("Listening address for WS/HTTP (examples: 0.0.0.0, 127.0.0.1, ::)."));
      remoteBindLabel->setBuddy (remote_ws_bind_line_edit_);

      auto * remoteUserLabel = new QLabel {tr ("Username:"), remote_web_group_box_};
      remote_user_line_edit_ = new QLineEdit {remote_web_group_box_};
      remote_user_line_edit_->setPlaceholderText (QStringLiteral ("admin"));
      remote_user_line_edit_->setToolTip (
        tr ("Username requested by the remote dashboard login page."));
      remoteUserLabel->setBuddy (remote_user_line_edit_);

      auto * remoteTokenLabel = new QLabel {tr ("Access token (password):"), remote_web_group_box_};
      remote_token_line_edit_ = new QLineEdit {remote_web_group_box_};
      remote_token_line_edit_->setEchoMode (QLineEdit::Password);
      remote_token_line_edit_->setPlaceholderText (tr ("Required by web login page"));
      remote_token_line_edit_->setToolTip (
        tr ("Password requested by the remote dashboard login page."));
      remoteTokenLabel->setBuddy (remote_token_line_edit_);

      auto * remoteHint = new QLabel {
        tr ("Changes apply on next application start."),
        remote_web_group_box_};
      remoteHint->setStyleSheet (QStringLiteral ("color:#666;"));

      remoteLayout->addWidget (remote_web_warning_label_, 0, 0, 1, 2);
      remoteLayout->addWidget (remote_web_enable_check_box_, 1, 0, 1, 2);
      remoteLayout->addWidget (remotePortLabel, 2, 0);
      remoteLayout->addWidget (remote_http_port_spin_box_, 2, 1);
      remoteLayout->addWidget (remoteBindLabel, 3, 0);
      remoteLayout->addWidget (remote_ws_bind_line_edit_, 3, 1);
      remoteLayout->addWidget (remoteUserLabel, 4, 0);
      remoteLayout->addWidget (remote_user_line_edit_, 4, 1);
      remoteLayout->addWidget (remoteTokenLabel, 5, 0);
      remoteLayout->addWidget (remote_token_line_edit_, 5, 1);
      remoteLayout->addWidget (remoteHint, 6, 0, 1, 2);
      remoteLayout->setColumnStretch (0, 0);
      remoteLayout->setColumnStretch (1, 1);

      auto updateRemoteEnabledUi = [this] {
        bool enabled = remote_web_enable_check_box_ && remote_web_enable_check_box_->isChecked ();
        if (remote_http_port_spin_box_) remote_http_port_spin_box_->setEnabled (enabled);
        if (remote_ws_bind_line_edit_) remote_ws_bind_line_edit_->setEnabled (enabled);
        if (remote_user_line_edit_) remote_user_line_edit_->setEnabled (enabled);
        if (remote_token_line_edit_) remote_token_line_edit_->setEnabled (enabled);
      };
      connect (remote_web_enable_check_box_, &QCheckBox::toggled, this, [updateRemoteEnabledUi] (bool) {
          updateRemoteEnabledUi ();
        });
      updateRemoteEnabledUi ();

      generalLayout->addWidget (remote_web_group_box_);

      dx_cluster_group_box_ = new QGroupBox {tr ("AutoSpot"), this};
      auto * clusterLayout = new QGridLayout {dx_cluster_group_box_};

      auto * clusterHostLabel = new QLabel {tr ("Submit host:"), dx_cluster_group_box_};
      dx_cluster_host_line_edit_ = new QLineEdit {dx_cluster_group_box_};
      dx_cluster_host_line_edit_->setPlaceholderText (QStringLiteral ("iq8do.aricaserta.it"));
      dx_cluster_host_line_edit_->setToolTip (
        tr ("DX cluster node host/IP used both by the cluster window feed and by AutoSpot submit.\n"
            "Use a DxSpider-compatible node that accepts telnet login and spot commands."));
      clusterHostLabel->setBuddy (dx_cluster_host_line_edit_);

      auto * clusterPortLabel = new QLabel {tr ("Submit port:"), dx_cluster_group_box_};
      dx_cluster_port_spin_box_ = new QSpinBox {dx_cluster_group_box_};
      dx_cluster_port_spin_box_->setRange (1, 65535);
      dx_cluster_port_spin_box_->setValue (7300);
      dx_cluster_port_spin_box_->setToolTip (
        tr ("DX cluster node port used both by the cluster window feed and by AutoSpot submit.\n"
            "Set the telnet port required by your cluster server."));
      clusterPortLabel->setBuddy (dx_cluster_port_spin_box_);

      auto_spot_check_box_ = new QCheckBox {
        tr ("Enable AutoSpot after QSO log (after confirmed 73)"),
        dx_cluster_group_box_};
      auto_spot_check_box_->setToolTip (
        tr ("When enabled, Decodium sends a DX cluster spot at QSO close after log.\n"
            "Requires a writable cluster endpoint."));

      auto * clusterHint = new QLabel {
        tr ("Default node: iq8do.aricaserta.it:7300\n"
            "The cluster window and AutoSpot now use the same endpoint."),
        dx_cluster_group_box_};
      clusterHint->setStyleSheet (QStringLiteral ("color:#666;"));

      clusterLayout->addWidget (clusterHostLabel, 0, 0);
      clusterLayout->addWidget (dx_cluster_host_line_edit_, 0, 1);
      clusterLayout->addWidget (clusterPortLabel, 1, 0);
      clusterLayout->addWidget (dx_cluster_port_spin_box_, 1, 1);
      clusterLayout->addWidget (auto_spot_check_box_, 2, 0, 1, 2);
      clusterLayout->addWidget (clusterHint, 3, 0, 1, 2);
      clusterLayout->setColumnStretch (0, 0);
      clusterLayout->setColumnStretch (1, 1);

      generalLayout->addWidget (dx_cluster_group_box_);

      rtty_modem_group_box_ = new QGroupBox {tr ("RTTY Modem"), this};
      auto * rttyLayout = new QGridLayout {rtty_modem_group_box_};

      auto * baudLabel = new QLabel {tr ("Baud rate:"), rtty_modem_group_box_};
      rtty_baud_rate_spin_box_ = new QDoubleSpinBox {rtty_modem_group_box_};
      rtty_baud_rate_spin_box_->setDecimals (2);
      rtty_baud_rate_spin_box_->setRange (10.0, 300.0);
      rtty_baud_rate_spin_box_->setSingleStep (0.05);
      rtty_baud_rate_spin_box_->setToolTip (
        tr ("RTTY baud rate used for both receive and transmit."));
      baudLabel->setBuddy (rtty_baud_rate_spin_box_);

      auto * markLabel = new QLabel {tr ("Mark tone (Hz):"), rtty_modem_group_box_};
      rtty_mark_tone_spin_box_ = new QSpinBox {rtty_modem_group_box_};
      rtty_mark_tone_spin_box_->setRange (100, 5000);
      rtty_mark_tone_spin_box_->setSingleStep (5);
      rtty_mark_tone_spin_box_->setToolTip (
        tr ("Base mark tone. Space tone is mark tone plus shift."));
      markLabel->setBuddy (rtty_mark_tone_spin_box_);

      auto * shiftLabel = new QLabel {tr ("Shift (Hz):"), rtty_modem_group_box_};
      rtty_shift_spin_box_ = new QSpinBox {rtty_modem_group_box_};
      rtty_shift_spin_box_->setRange (10, 3000);
      rtty_shift_spin_box_->setSingleStep (5);
      rtty_shift_spin_box_->setToolTip (
        tr ("Difference between mark and space tones."));
      shiftLabel->setBuddy (rtty_shift_spin_box_);

      auto * stopBitsLabel = new QLabel {tr ("Stop bits:"), rtty_modem_group_box_};
      rtty_stop_bits_combo_box_ = new QComboBox {rtty_modem_group_box_};
      rtty_stop_bits_combo_box_->addItem (QStringLiteral ("1"), 1.0);
      rtty_stop_bits_combo_box_->addItem (QStringLiteral ("1.5"), 1.5);
      rtty_stop_bits_combo_box_->addItem (QStringLiteral ("2"), 2.0);
      rtty_stop_bits_combo_box_->setToolTip (
        tr ("Transmit stop bits appended after each 5-bit Baudot character."));
      stopBitsLabel->setBuddy (rtty_stop_bits_combo_box_);

      rtty_reverse_check_box_ = new QCheckBox {tr ("Reverse / normal"), rtty_modem_group_box_};
      rtty_reverse_check_box_->setToolTip (
        tr ("Swap mark and space tones for both decoding and transmitting."));

      auto * macroCqLabel = new QLabel {tr ("Macro CQ:"), rtty_modem_group_box_};
      rtty_macro_cq_line_edit_ = new QLineEdit {rtty_modem_group_box_};
      rtty_macro_cq_line_edit_->setToolTip (
        tr ("Text sent by the CQ macro button. Supported placeholders: <MYCALL>, <MYGRID>, <DXCALL>, <DXGRID>."));
      macroCqLabel->setBuddy (rtty_macro_cq_line_edit_);

      auto * macro73Label = new QLabel {tr ("Macro 73:"), rtty_modem_group_box_};
      rtty_macro_73_line_edit_ = new QLineEdit {rtty_modem_group_box_};
      rtty_macro_73_line_edit_->setToolTip (
        tr ("Text sent by the 73 macro button. Supported placeholders: <MYCALL>, <MYGRID>, <DXCALL>, <DXGRID>."));
      macro73Label->setBuddy (rtty_macro_73_line_edit_);

      auto * rttyHint = new QLabel {
        tr ("These settings apply to the built-in RTTY modem. Mark stays fixed; space is mark tone plus shift. "
            "Reverse swaps mark and space. Placeholders for CQ/73 macros: <MYCALL>, <MYGRID>, <DXCALL>, <DXGRID>."),
        rtty_modem_group_box_};
      rttyHint->setWordWrap (true);
      rttyHint->setStyleSheet (QStringLiteral ("color:#666;"));

      rttyLayout->addWidget (baudLabel, 0, 0);
      rttyLayout->addWidget (rtty_baud_rate_spin_box_, 0, 1);
      rttyLayout->addWidget (markLabel, 0, 2);
      rttyLayout->addWidget (rtty_mark_tone_spin_box_, 0, 3);
      rttyLayout->addWidget (shiftLabel, 1, 0);
      rttyLayout->addWidget (rtty_shift_spin_box_, 1, 1);
      rttyLayout->addWidget (stopBitsLabel, 1, 2);
      rttyLayout->addWidget (rtty_stop_bits_combo_box_, 1, 3);
      rttyLayout->addWidget (rtty_reverse_check_box_, 2, 0, 1, 4);
      rttyLayout->addWidget (macroCqLabel, 3, 0);
      rttyLayout->addWidget (rtty_macro_cq_line_edit_, 3, 1, 1, 3);
      rttyLayout->addWidget (macro73Label, 4, 0);
      rttyLayout->addWidget (rtty_macro_73_line_edit_, 4, 1, 1, 3);
      rttyLayout->addWidget (rttyHint, 5, 0, 1, 4);
      rttyLayout->setColumnStretch (1, 1);
      rttyLayout->setColumnStretch (3, 1);

      generalLayout->addWidget (rtty_modem_group_box_);
      rtty_modem_group_box_->setVisible (false);
    }

  {
    // Make sure the default save directory exists
    QString save_dir {"save"};
    default_save_directory_ = writeable_data_dir_;
    default_azel_directory_ = writeable_data_dir_;
    if (!default_save_directory_.mkpath (save_dir) || !default_save_directory_.cd (save_dir))
      {
        MessageBox::critical_message (this, tr ("Failed to create save directory"),
                                      tr ("path: \"%1\"")
                                      .arg (default_save_directory_.absoluteFilePath (save_dir)));
        throw std::runtime_error {"Failed to create save directory"};
      }

    // we now have a deafult save path that exists

    // make sure samples directory exists
    QString samples_dir {"samples"};
    if (!default_save_directory_.mkpath (samples_dir))
      {
        MessageBox::critical_message (this, tr ("Failed to create samples directory"),
                                      tr ("path: \"%1\"")
                                      .arg (default_save_directory_.absoluteFilePath (samples_dir)));
        throw std::runtime_error {"Failed to create samples directory"};
      }

    // copy in any new sample files to the sample directory
    QDir dest_dir {default_save_directory_};
    dest_dir.cd (samples_dir);
    
    QDir source_dir {":/" + samples_dir};
    source_dir.cd (save_dir);
    source_dir.cd (samples_dir);
    auto list = source_dir.entryInfoList (QStringList {{"*.wav"}}, QDir::Files | QDir::Readable);
    Q_FOREACH (auto const& item, list)
      {
        if (!dest_dir.exists (item.fileName ()))
          {
            QFile file {item.absoluteFilePath ()};
            file.copy (dest_dir.absoluteFilePath (item.fileName ()));
          }
      }
  }

  // this must be done after the default paths above are set
  read_settings ();

  // set up dynamic loading of audio devices
  connect (ui_->sound_input_combo_box, &LazyFillComboBox::about_to_show_popup, [this] () {
      QGuiApplication::setOverrideCursor (QCursor {Qt::WaitCursor});
      load_audio_devices (QAudioDevice::Input, ui_->sound_input_combo_box, &next_audio_input_device_);
      update_audio_channels (ui_->sound_input_combo_box, ui_->sound_input_combo_box->currentIndex (), ui_->sound_input_channel_combo_box, false);
      ui_->sound_input_channel_combo_box->setCurrentIndex (next_audio_input_channel_);
      QGuiApplication::restoreOverrideCursor ();
    });
  connect (ui_->sound_output_combo_box, &LazyFillComboBox::about_to_show_popup, [this] () {
      QGuiApplication::setOverrideCursor (QCursor {Qt::WaitCursor});
      load_audio_devices (QAudioDevice::Output, ui_->sound_output_combo_box, &next_audio_output_device_);
      update_audio_channels (ui_->sound_output_combo_box, ui_->sound_output_combo_box->currentIndex (), ui_->sound_output_channel_combo_box, true);
      ui_->sound_output_channel_combo_box->setCurrentIndex (next_audio_output_channel_);
      QGuiApplication::restoreOverrideCursor ();
    });

  // set up dynamic loading of network interfaces
  connect (ui_->udp_interfaces_combo_box, &LazyFillComboBox::about_to_show_popup, [this] () {
      QGuiApplication::setOverrideCursor (QCursor {Qt::WaitCursor});
      // Preserve unsaved in-dialog choices when reloading the list.
      auto selected = get_selected_network_interfaces (ui_->udp_interfaces_combo_box);
      if (!selected.size ())
        {
          selected = udp_interface_names_;
        }
      load_network_interfaces (ui_->udp_interfaces_combo_box, selected);
      QGuiApplication::restoreOverrideCursor ();
    });
  connect (ui_->udp_interfaces_combo_box, &QComboBox::currentTextChanged, this, &Configuration::impl::validate_network_interfaces);

  // set up LoTW users CSV file fetching
  connect (&lotw_users_, &LotWUsers::load_finished, [this] () {
    ui_->LotW_CSV_fetch_push_button->setEnabled (true);
  });

  connect(&lotw_users_, &LotWUsers::progress, [this] (QString const& msg) {
      ui_->LotW_CSV_status_label->setText(msg);
  });

  lotw_users_.set_local_file_path (writeable_data_dir_.absoluteFilePath ("lotw-user-activity.csv"));

  // set up Cloudlog API key test button
  connect (&cloudlog_, &Cloudlog::apikey_ok, [this] () {
      ui_->pbTestCloudlog->setStyleSheet ("QPushButton {background-color: green;}");
      ui_->pbTestCloudlog->setToolTip (tr ("API key OK"));
    });
  connect (&cloudlog_, &Cloudlog::apikey_ro, [this] () {
      ui_->pbTestCloudlog->setStyleSheet ("QPushButton {background-color: orange;}");
      ui_->pbTestCloudlog->setToolTip (tr ("API key read-only"));
    });
  connect (&cloudlog_, &Cloudlog::apikey_invalid, [this] () {
      ui_->pbTestCloudlog->setStyleSheet ("QPushButton {background-color: red;}");
      ui_->pbTestCloudlog->setToolTip (tr ("API key invalid"));
    });

  //
  // validation
  //
  ui_->callsign_line_edit->setValidator (new CallsignValidator {this});
  ui_->grid_line_edit->setValidator (new MaidenheadLocatorValidator {this});
  ui_->add_macro_line_edit->setValidator (new QRegularExpressionValidator {message_alphabet, this});
  ui_->Field_Day_Exchange->setValidator (new QRegularExpressionValidator {field_day_exchange_re, this});
  ui_->RTTY_Exchange->setValidator (new QRegularExpressionValidator {RTTY_roundup_exchange_re, this});
  ui_->lotwEntry->setEchoMode (QLineEdit::Password);
  ui_->leCloudlogApiKey->setEchoMode (QLineEdit::Password);
  ui_->OTPSeed->setEchoMode (QLineEdit::Password);
  QRegularExpression b32(QString("(^[") + QString(BASE32_CHARSET)+QString(BASE32_CHARSET).toLower() + QString("]{16}$)|(^$)"));
  ui_->OTPSeed->setValidator(new QRegularExpressionValidator(b32, this));

  //
  // assign ids to radio buttons
  //
  ui_->CAT_data_bits_button_group->setId (ui_->CAT_default_bit_radio_button, TransceiverFactory::default_data_bits);
  ui_->CAT_data_bits_button_group->setId (ui_->CAT_7_bit_radio_button, TransceiverFactory::seven_data_bits);
  ui_->CAT_data_bits_button_group->setId (ui_->CAT_8_bit_radio_button, TransceiverFactory::eight_data_bits);

  ui_->CAT_stop_bits_button_group->setId (ui_->CAT_default_stop_bit_radio_button, TransceiverFactory::default_stop_bits);
  ui_->CAT_stop_bits_button_group->setId (ui_->CAT_one_stop_bit_radio_button, TransceiverFactory::one_stop_bit);
  ui_->CAT_stop_bits_button_group->setId (ui_->CAT_two_stop_bit_radio_button, TransceiverFactory::two_stop_bits);

  ui_->CAT_handshake_button_group->setId (ui_->CAT_handshake_default_radio_button, TransceiverFactory::handshake_default);
  ui_->CAT_handshake_button_group->setId (ui_->CAT_handshake_none_radio_button, TransceiverFactory::handshake_none);
  ui_->CAT_handshake_button_group->setId (ui_->CAT_handshake_xon_radio_button, TransceiverFactory::handshake_XonXoff);
  ui_->CAT_handshake_button_group->setId (ui_->CAT_handshake_hardware_radio_button, TransceiverFactory::handshake_hardware);

  ui_->PTT_method_button_group->setId (ui_->PTT_VOX_radio_button, TransceiverFactory::PTT_method_VOX);
  ui_->PTT_method_button_group->setId (ui_->PTT_CAT_radio_button, TransceiverFactory::PTT_method_CAT);
  ui_->PTT_method_button_group->setId (ui_->PTT_DTR_radio_button, TransceiverFactory::PTT_method_DTR);
  ui_->PTT_method_button_group->setId (ui_->PTT_RTS_radio_button, TransceiverFactory::PTT_method_RTS);

  ui_->TX_audio_source_button_group->setId (ui_->TX_source_mic_radio_button, TransceiverFactory::TX_audio_source_front);
  ui_->TX_audio_source_button_group->setId (ui_->TX_source_data_radio_button, TransceiverFactory::TX_audio_source_rear);

  ui_->TX_mode_button_group->setId (ui_->mode_none_radio_button, data_mode_none);
  ui_->TX_mode_button_group->setId (ui_->mode_USB_radio_button, data_mode_USB);
  ui_->TX_mode_button_group->setId (ui_->mode_data_radio_button, data_mode_data);

  ui_->split_mode_button_group->setId (ui_->split_none_radio_button, TransceiverFactory::split_mode_none);
  ui_->split_mode_button_group->setId (ui_->split_rig_radio_button, TransceiverFactory::split_mode_rig);
  ui_->split_mode_button_group->setId (ui_->split_emulate_radio_button, TransceiverFactory::split_mode_emulate);

  connect (ui_->CAT_data_bits_button_group, &QButtonGroup::idClicked,
           this, &Configuration::impl::handleCatDataBitsGroupClicked);
  connect (ui_->CAT_stop_bits_button_group, &QButtonGroup::idClicked,
           this, &Configuration::impl::handleCatStopBitsGroupClicked);
  connect (ui_->CAT_handshake_button_group, &QButtonGroup::idClicked,
           this, &Configuration::impl::handleCatHandshakeGroupClicked);
  connect (ui_->split_mode_button_group, &QButtonGroup::idClicked,
           this, &Configuration::impl::handleSplitModeGroupClicked);
  connect (ui_->PTT_method_button_group, &QButtonGroup::idClicked,
           this, &Configuration::impl::handlePttMethodGroupClicked);
  connect (ui_->TCI_spin_box, QOverload<int>::of (&QSpinBox::valueChanged),
           this, &Configuration::impl::handleTciSpinBoxValueChanged);

  ui_->special_op_activity_button_group->setId (ui_->rbNA_VHF_Contest, static_cast<int> (SpecialOperatingActivity::NA_VHF));
  ui_->special_op_activity_button_group->setId (ui_->rbEU_VHF_Contest, static_cast<int> (SpecialOperatingActivity::EU_VHF));
  ui_->special_op_activity_button_group->setId (ui_->rbField_Day, static_cast<int> (SpecialOperatingActivity::FIELD_DAY));
  ui_->special_op_activity_button_group->setId (ui_->rbRTTY_Roundup, static_cast<int> (SpecialOperatingActivity::RTTY));
  ui_->special_op_activity_button_group->setId (ui_->rbWW_DIGI, static_cast<int> (SpecialOperatingActivity::WW_DIGI));
  ui_->special_op_activity_button_group->setId (ui_->rbARRL_Digi, static_cast<int> (SpecialOperatingActivity::ARRL_DIGI));
  ui_->special_op_activity_button_group->setId (ui_->rbFox, static_cast<int> (SpecialOperatingActivity::FOX));
  ui_->special_op_activity_button_group->setId (ui_->rbHound, static_cast<int> (SpecialOperatingActivity::HOUND));
  ui_->special_op_activity_button_group->setId (ui_->rbQ65pileup, static_cast<int> (SpecialOperatingActivity::Q65_PILEUP));

  //
  // setup PTT port combo box drop down content
  //
  fill_port_combo_box (ui_->PTT_port_combo_box);
  ui_->PTT_port_combo_box->addItem ("CAT");
  ui_->PTT_port_combo_box->setItemData (ui_->PTT_port_combo_box->count () - 1, "Delegate to proxy CAT service", Qt::ToolTipRole);

  //
  // setup hooks to keep audio channels aligned with devices
  //
  {
    using namespace std;
    using namespace std::placeholders;

    function<void (int)> cb (bind (&Configuration::impl::update_audio_channels, this, ui_->sound_input_combo_box, _1, ui_->sound_input_channel_combo_box, false));
    connect (ui_->sound_input_combo_box, static_cast<void (QComboBox::*)(int)> (&QComboBox::currentIndexChanged), cb);
    cb = bind (&Configuration::impl::update_audio_channels, this, ui_->sound_output_combo_box, _1, ui_->sound_output_channel_combo_box, true);
    connect (ui_->sound_output_combo_box, static_cast<void (QComboBox::*)(int)> (&QComboBox::currentIndexChanged), cb);
  }

  // Keep translated channel names fully visible (e.g. Italian labels) and avoid clipped combos.
  ui_->sound_input_channel_combo_box->setSizeAdjustPolicy (QComboBox::AdjustToContents);
  ui_->sound_output_channel_combo_box->setSizeAdjustPolicy (QComboBox::AdjustToContents);
  ui_->sound_input_channel_combo_box->setMinimumContentsLength (10);
  ui_->sound_output_channel_combo_box->setMinimumContentsLength (10);

  //
  // setup macros list view
  //
  ui_->macros_list_view->setModel (&next_macros_);
  ui_->macros_list_view->setItemDelegate (new MessageItemDelegate {this});

  macro_delete_action_ = new QAction {tr ("&Delete"), ui_->macros_list_view};
  ui_->macros_list_view->insertAction (nullptr, macro_delete_action_);
  connect (macro_delete_action_, &QAction::triggered, this, &Configuration::impl::delete_macro);

  // setup IARU region combo box model
  ui_->region_combo_box->setModel (&regions_);

  //
  // setup working frequencies table model & view
  //
  frequencies_.sort (FrequencyList_v2_101::frequency_column);

  ui_->frequencies_table_view->setModel (&next_frequencies_);
  ui_->frequencies_table_view->horizontalHeader ()->setSectionResizeMode (QHeaderView::ResizeToContents);

  ui_->frequencies_table_view->horizontalHeader ()->setResizeContentsPrecision (0);
  ui_->frequencies_table_view->horizontalHeader ()->moveSection(8, 3); // swap preferred to be in front of description
  ui_->frequencies_table_view->verticalHeader ()->setSectionResizeMode (QHeaderView::ResizeToContents);
  ui_->frequencies_table_view->verticalHeader ()->setResizeContentsPrecision (0);
  ui_->frequencies_table_view->sortByColumn (FrequencyList_v2_101::frequency_column, Qt::AscendingOrder);
  ui_->frequencies_table_view->setColumnHidden (FrequencyList_v2_101::frequency_mhz_column, true);
  ui_->frequencies_table_view->setColumnHidden (FrequencyList_v2_101::source_column, true);

  // delegates
  ui_->frequencies_table_view->setItemDelegateForColumn (FrequencyList_v2_101::frequency_column, new FrequencyDelegate {this});
  ui_->frequencies_table_view->setItemDelegateForColumn (FrequencyList_v2_101::region_column, new ForeignKeyDelegate {&regions_, 0, this});
  ui_->frequencies_table_view->setItemDelegateForColumn (FrequencyList_v2_101::mode_column, new ForeignKeyDelegate {&modes_, 0, this});

  // actions
  frequency_delete_action_ = new QAction {tr ("&Delete"), ui_->frequencies_table_view};
  ui_->frequencies_table_view->insertAction (nullptr, frequency_delete_action_);
  connect (frequency_delete_action_, &QAction::triggered, this, &Configuration::impl::delete_frequencies);

  frequency_insert_action_ = new QAction {tr ("&Insert ..."), ui_->frequencies_table_view};
  ui_->frequencies_table_view->insertAction (nullptr, frequency_insert_action_);
  connect (frequency_insert_action_, &QAction::triggered, this, &Configuration::impl::insert_frequency);

  load_frequencies_action_ = new QAction {tr ("&Load ..."), ui_->frequencies_table_view};
  ui_->frequencies_table_view->insertAction (nullptr, load_frequencies_action_);
  connect (load_frequencies_action_, &QAction::triggered, this, &Configuration::impl::load_frequencies);

  save_frequencies_action_ = new QAction {tr ("&Save as ..."), ui_->frequencies_table_view};
  ui_->frequencies_table_view->insertAction (nullptr, save_frequencies_action_);
  connect (save_frequencies_action_, &QAction::triggered, this, &Configuration::impl::save_frequencies);

  merge_frequencies_action_ = new QAction {tr ("&Merge ..."), ui_->frequencies_table_view};
  ui_->frequencies_table_view->insertAction (nullptr, merge_frequencies_action_);
  connect (merge_frequencies_action_, &QAction::triggered, this, &Configuration::impl::merge_frequencies);

  reset_frequencies_action_ = new QAction {tr ("&Reset"), ui_->frequencies_table_view};
  ui_->frequencies_table_view->insertAction (nullptr, reset_frequencies_action_);
  connect (reset_frequencies_action_, &QAction::triggered, this, &Configuration::impl::reset_frequencies);

  //
  // setup stations table model & view
  //
  stations_.sort (StationList::band_column);
  ui_->stations_table_view->setModel (&next_stations_);
  ui_->stations_table_view->horizontalHeader ()->setSectionResizeMode (QHeaderView::ResizeToContents);
  ui_->stations_table_view->horizontalHeader ()->setResizeContentsPrecision (0);
  ui_->stations_table_view->verticalHeader ()->setSectionResizeMode (QHeaderView::ResizeToContents);
  ui_->stations_table_view->verticalHeader ()->setResizeContentsPrecision (0);
  ui_->stations_table_view->sortByColumn (StationList::band_column, Qt::AscendingOrder);

  // stations delegates
  ui_->stations_table_view->setItemDelegateForColumn (StationList::offset_column, new FrequencyDeltaDelegate {this});
  ui_->stations_table_view->setItemDelegateForColumn (StationList::band_column, new ForeignKeyDelegate {&bands_, &next_stations_, 0, StationList::band_column, this});

  // stations actions
  ui_->stations_table_view->addAction (&station_delete_action_);
  connect (&station_delete_action_, &QAction::triggered, this, &Configuration::impl::delete_stations);

  ui_->stations_table_view->addAction (&station_insert_action_);
  connect (&station_insert_action_, &QAction::triggered, this, &Configuration::impl::insert_station);

  //
  // colours and highlighting setup
  //
  ui_->highlighting_list_view->setModel (&next_decode_highlighing_model_);

  enumerate_rigs ();
  initialize_models ();
  restart_tci_device_ = false;

  audio_input_device_ = next_audio_input_device_;
  audio_input_channel_ = next_audio_input_channel_;
  audio_output_device_ = next_audio_output_device_;
  audio_output_channel_ = next_audio_output_channel_;

  bool fetch_if_needed {false};
  for (auto const& item : decode_highlighing_model_.items ())
    {
      if (DecodeHighlightingModel::Highlight::LotW == item.type_)
        {
          fetch_if_needed = item.enabled_;
          break;
        }
    }
  // load the LoTW users dictionary if it exists, fetch and load if it
  // doesn't and we need it
  // avt 2/10/26 prevent crash, wait until very large logbook read
  QTimer::singleShot (30000, [=] {lotw_users_.load (ui_->LotW_CSV_URL_line_edit->text (), fetch_if_needed);});

  // Auto-update cty.dat at startup:
  // - missing file: download immediately
  // - stale file (>30 days): delayed background refresh
  //
  // In the embedded QML shell we already have a bundled/new DXCC path, so
  // avoid legacy startup refreshes that can produce noisy network popups.
  {
    bool const embedded_legacy_shell =
      qApp && qApp->property ("decodiumEmbeddedLegacyShell").toBool ();
    if (!embedded_legacy_shell)
      {
        QDir dataPath {effective_writeable_data_dir ()};
        QFileInfo ctyInfo (dataPath.absoluteFilePath ("cty.dat"));
        bool const missing = !ctyInfo.exists ();
        bool const stale = ctyInfo.exists ()
                           && ctyInfo.lastModified ().daysTo (QDateTime::currentDateTime ()) > 30;
        if (missing) {
          QTimer::singleShot (0, this, [this] { on_CTY_download_button_clicked (true); });
        } else if (stale) {
          QTimer::singleShot (5000, this, [this] { on_CTY_download_button_clicked (true); });
        }
      }
  }

  transceiver_thread_ = new QThread {this};
  transceiver_thread_->start ();
}

Configuration::impl::~impl ()
{
  transceiver_thread_->quit ();
  transceiver_thread_->wait ();
  auto const* app = QCoreApplication::instance ();
  bool const shutting_down =
    !app
    || QCoreApplication::closingDown ()
    || app->property ("decodiumShuttingDown").toBool ();
  if (!shutting_down)
    {
      write_settings ();
    }
}

void Configuration::impl::initialize_models ()
{
  next_audio_input_device_ = audio_input_device_;
  next_audio_input_channel_ = audio_input_channel_;
  next_audio_output_device_ = audio_output_device_;
  next_audio_output_channel_ = audio_output_channel_;
  restart_sound_input_device_ = false;
  restart_sound_output_device_ = false;
  restart_tci_device_ = false;

  {
    SettingsGroup g {settings_, "Configuration"};
    find_audio_devices ();
  }
  auto pal = ui_->callsign_line_edit->palette ();
  if (my_callsign_.isEmpty ())
    {
      pal.setColor (QPalette::Base, "#ffccff");
    }
  else
    {
      pal.setColor (QPalette::Base, Qt::white);
    }
  ui_->callsign_line_edit->setPalette (pal);
  ui_->grid_line_edit->setPalette (pal);
  ui_->callsign_line_edit->setText (my_callsign_);
  ui_->grid_line_edit->setText (my_grid_);
  ui_->use_dynamic_grid->setChecked(use_dynamic_grid_);
  ui_->CW_id_interval_spin_box->setValue (id_interval_);
  ui_->align_spin_box->setValue (align_steps_);
  ui_->align_spin_box2->setValue (align_steps2_);
  ui_->sbNtrials->setValue (ntrials_);
  ui_->TCI_spin_box->setValue (volume_);
  ui_->sbTxDelay->setValue (txDelay_);
  ui_->sbAggressive->setValue (aggressive_);
  ui_->sbDegrade->setValue (degrade_);
  ui_->sbBandwidth->setValue (RxBandwidth_);
  ui_->tci_audio_check_box->setChecked (tci_audio_);
  rig_params_.ptt_type = static_cast<TransceiverFactory::PTTMethod> (
    set_checked_button_or_fallback (ui_->PTT_method_button_group,
                                    static_cast<int> (rig_params_.ptt_type),
                                    static_cast<int> (TransceiverFactory::PTT_method_VOX),
                                    "PTTMethod"));
  ui_->PWR_and_SWR_check_box->setChecked (PWR_and_SWR_);
  ui_->check_SWR_check_box->setChecked (check_SWR_);
  if (!ui_->PWR_and_SWR_check_box->isChecked()) ui_->check_SWR_check_box->setEnabled (false);
  ui_->save_path_display_label->setText (save_directory_.absolutePath ());
  ui_->azel_path_display_label->setText (azel_directory_.absolutePath ());
  ui_->CW_id_after_73_check_box->setChecked (id_after_73_);
  ui_->tx_QSY_check_box->setChecked (tx_QSY_allowed_);
  ui_->progress_bar_check_box->setChecked (progressBar_red_);
  ui_->psk_reporter_check_box->setChecked (spot_to_psk_reporter_);
  ui_->psk_reporter_tcpip_check_box->setChecked (psk_reporter_tcpip_);
  ui_->monitor_off_check_box->setChecked (monitor_off_at_startup_);
  ui_->monitor_last_used_check_box->setChecked (monitor_last_used_);
  ui_->log_as_RTTY_check_box->setChecked (log_as_RTTY_);
  if (rtty_baud_rate_spin_box_)
    {
      rtty_baud_rate_spin_box_->setValue (rtty_baud_rate_);
    }
  if (rtty_mark_tone_spin_box_)
    {
      rtty_mark_tone_spin_box_->setValue (rtty_mark_tone_);
    }
  if (rtty_shift_spin_box_)
    {
      rtty_shift_spin_box_->setValue (rtty_shift_);
    }
  if (rtty_reverse_check_box_)
    {
      rtty_reverse_check_box_->setChecked (rtty_reverse_);
    }
  if (rtty_stop_bits_combo_box_)
    {
      int const index = rtty_stop_bits_combo_box_->findData (rtty_stop_bits_);
      rtty_stop_bits_combo_box_->setCurrentIndex (index >= 0 ? index : 2);
    }
  if (rtty_macro_cq_line_edit_)
    {
      rtty_macro_cq_line_edit_->setText (rtty_macro_cq_);
    }
  if (rtty_macro_73_line_edit_)
    {
      rtty_macro_73_line_edit_->setText (rtty_macro_73_);
    }
  ui_->report_in_comments_check_box->setChecked (report_in_comments_);
  ui_->specOp_in_comments_check_box->setChecked (specOp_in_comments_);
  ui_->prompt_to_log_check_box->setChecked (prompt_to_log_);
  ui_->lotwEntry->setText (lotw_pwd_);      //avt 9/23/25
  ui_->nonqsl_check_box->setChecked(nonQsl_);      //avt 9/23/25
  ui_->cbAutoLog->setChecked(autoLog_);
  ui_->cbContestingOnly->setChecked(contestingOnly_);
  ui_->cbZZ00->setChecked(ZZ00_);
  ui_->cbLog4digitGrids->setChecked(log4digitGrids_);
  ui_->decodes_from_top_check_box->setChecked (decodes_from_top_);
  ui_->insert_blank_check_box->setChecked (insert_blank_);
  ui_->cb_detailed_blank_line->setChecked (detailed_blank_);
  ui_->DXCC_check_box->setChecked (DXCC_);
  ui_->show_greyline_check_box->setChecked (show_greyline_);
  if (remote_web_enable_check_box_)
    {
      remote_web_enable_check_box_->setChecked (remote_web_enabled_);
    }
  if (remote_http_port_spin_box_)
    {
      remote_http_port_spin_box_->setValue (remote_http_port_);
    }
  if (remote_ws_bind_line_edit_)
    {
      remote_ws_bind_line_edit_->setText (remote_ws_bind_);
    }
  if (remote_user_line_edit_)
    {
      remote_user_line_edit_->setText (remote_user_);
    }
  if (remote_token_line_edit_)
    {
      remote_token_line_edit_->setText (remote_token_);
    }
  if (dx_cluster_host_line_edit_)
    {
      dx_cluster_host_line_edit_->setText (dx_cluster_host_);
    }
  if (dx_cluster_port_spin_box_)
    {
      dx_cluster_port_spin_box_->setValue (dx_cluster_port_);
    }
  if (auto_spot_check_box_)
    {
      auto_spot_check_box_->setChecked (auto_spot_enabled_);
    }
  ui_->ppfx_check_box->setChecked (ppfx_);
  ui_->show_country_names_check_box->setChecked (show_country_names_);
  if (!ui_->DXCC_check_box->isChecked()) {
    ui_->ppfx_check_box->setEnabled (false);
  }
  ui_->Map_Grid_to_State->setChecked(gridMap_);
  ui_->Map_All_Messages->setChecked(gridMapAll_);
  ui_->miles_check_box->setChecked (miles_);
  ui_->quick_call_check_box->setChecked (quick_call_);
  ui_->map_single_click_starts_tx_check_box->setChecked (map_single_click_starts_tx_);
  ui_->disable_TX_on_73_check_box->setChecked (disable_TX_on_73_);
  ui_->force_call_1st_check_box->setChecked (force_call_1st_);
  ui_->alternate_bindings_check_box->setChecked (alternate_bindings_);
  ui_->tx_watchdog_spin_box->setValue (watchdog_);
  ui_->tune_watchdog_check_box->setChecked(tune_watchdog_);
  ui_->tune_watchdog_spin_box->setValue (tune_watchdog_time_);
  ui_->TX_messages_check_box->setChecked (TX_messages_);
  ui_->enable_VHF_features_check_box->setChecked(enable_VHF_features_);
  ui_->decode_at_52s_check_box->setChecked(decode_at_52s_);
  ui_->kHz_without_k_check_box->setChecked(kHz_without_k_);
  ui_->disable_button_coloring_check_box->setChecked(button_coloring_disabled_);
  ui_->enable_Wait_features_check_box->setChecked(Wait_features_enabled_);
  ui_->cb_showDistance->setChecked(showDistance_);
  ui_->cb_showAzimuth->setChecked(showAzimuth_);
  ui_->cb_Align->setChecked(align_);
  ui_->repeat_Tx_check_box->setChecked(repeat_Tx_);
  ui_->auto_astro_check_box->setChecked(auto_astro_);
  ui_->single_decode_check_box->setChecked(single_decode_);
  ui_->cbTwoPass->setChecked(twoPass_);
  ui_->groupBox_dt_clamp_top->setChecked(dt_clamp_custom_enabled_);
  ui_->sbDtClampSyncedAdv->setValue(dt_clamp_synced_ms_);
  ui_->sbDtClampUnsyncedAdv->setValue(dt_clamp_unsynced_ms_);
  ui_->cbHighDPI->setChecked(highDPI_);
  ui_->cbLargerTabWidget->setChecked(largerTabWidget_);
  ui_->cbSuperFox->setChecked(bSuperFox_);
  ui_->cbContestName->setChecked(Individual_Contest_Name_);
  ui_->cb_NCCC_Sprint->setChecked(NCCC_Sprint_);
  ui_->cbBlacklist->setChecked(Blacklisted_);
  ui_->cbWhitelist->setChecked(Whitelisted_);
  ui_->cbPass->setChecked(AlwaysPass_);
  ui_->cb_filters_for_Wait_and_Pounce_only->setChecked(filters_for_Wait_and_Pounce_only_);
  ui_->cb_filters_for_word2->setChecked(filters_for_word2_);
  ui_->cb_twoDays->setChecked(twoDays_);
  ui_->gbSpecialOpActivity->setChecked(bSpecialOp_);
  ui_->gbCloudlog->setChecked(bCloudLog_);
  ui_->leCloudlogApiUrl->setText(cloudLogApiUrl_);
  ui_->leCloudlogApiKey->setText(cloudLogApiKey_);
  ui_->sbCloudlogStationID->setValue (cloudLogStationID_);
  SelectedActivity_ =
    set_checked_button_or_fallback (ui_->special_op_activity_button_group,
                                    SelectedActivity_,
                                    static_cast<int> (SpecialOperatingActivity::NA_VHF),
                                    "SelectedActivity");
  ui_->cbx2ToneSpacing->setChecked(x2ToneSpacing_);
  ui_->cbx4ToneSpacing->setChecked(x4ToneSpacing_);
  ui_->type_2_msg_gen_combo_box->setCurrentIndex (type_2_msg_gen_);
  ui_->rig_combo_box->setCurrentText (rig_params_.rig_name);
  data_mode_ = static_cast<DataMode> (
    set_checked_button_or_fallback (ui_->TX_mode_button_group,
                                    static_cast<int> (data_mode_),
                                    static_cast<int> (data_mode_none),
                                    "DataMode"));
  rig_params_.split_mode = static_cast<TransceiverFactory::SplitMode> (
    set_checked_button_or_fallback (ui_->split_mode_button_group,
                                    static_cast<int> (rig_params_.split_mode),
                                    static_cast<int> (TransceiverFactory::split_mode_none),
                                    "SplitMode"));
  ui_->CAT_serial_baud_combo_box->setCurrentText (QString::number (rig_params_.baud));
  rig_params_.data_bits = static_cast<TransceiverFactory::DataBits> (
    set_checked_button_or_fallback (ui_->CAT_data_bits_button_group,
                                    static_cast<int> (rig_params_.data_bits),
                                    static_cast<int> (TransceiverFactory::default_data_bits),
                                    "CATDataBits"));
  rig_params_.stop_bits = static_cast<TransceiverFactory::StopBits> (
    set_checked_button_or_fallback (ui_->CAT_stop_bits_button_group,
                                    static_cast<int> (rig_params_.stop_bits),
                                    static_cast<int> (TransceiverFactory::default_stop_bits),
                                    "CATStopBits"));
  rig_params_.handshake = static_cast<TransceiverFactory::Handshake> (
    set_checked_button_or_fallback (ui_->CAT_handshake_button_group,
                                    static_cast<int> (rig_params_.handshake),
                                    static_cast<int> (TransceiverFactory::handshake_default),
                                    "CATHandshake"));
  ui_->cbSortAlphabetically->setChecked(sortAlphabetically_);
  ui_->cbHideCARD->setChecked(hideCARD_);
  ui_->checkBoxAzElExtraLines->setChecked(AzElExtraLines_);
  ui_->checkBoxPwrBandTxMemory->setChecked(pwrBandTxMemory_);
  ui_->checkBoxPwrBandTuneMemory->setChecked(pwrBandTuneMemory_);
  if (rig_params_.force_dtr)
    {
      ui_->force_DTR_combo_box->setCurrentIndex (rig_params_.dtr_high ? 1 : 2);
    }
  else
    {
      ui_->force_DTR_combo_box->setCurrentIndex (0);
    }
  if (rig_params_.force_rts)
    {
      ui_->force_RTS_combo_box->setCurrentIndex (rig_params_.rts_high ? 1 : 2);
    }
  else
    {
      ui_->force_RTS_combo_box->setCurrentIndex (0);
    }
  rig_params_.audio_source = static_cast<TransceiverFactory::TXAudioSource> (
    set_checked_button_or_fallback (ui_->TX_audio_source_button_group,
                                    static_cast<int> (rig_params_.audio_source),
                                    static_cast<int> (TransceiverFactory::TX_audio_source_front),
                                    "TXAudioSource"));
  ui_->CAT_poll_interval_spin_box->setValue (rig_params_.poll_interval & 0x7fff);
  ui_->opCallEntry->setText (opCall_);
  ui_->udp_server_line_edit->setEnabled(false);
  ui_->udp_server_line_edit->setText (udp_server_name_);
  ui_->udp_server_line_edit->setEnabled(true);
  on_udp_server_line_edit_editingFinished ();
  ui_->udp_server_port_spin_box->setValue (udp_server_port_);
  ui_->udp_listen_port_spin_box->setValue (udp_listen_port_);
  load_network_interfaces (ui_->udp_interfaces_combo_box, udp_interface_names_);
  ui_->udp_TTL_spin_box->setValue (udp_TTL_);
  ui_->accept_udp_requests_check_box->setChecked (accept_udp_requests_);
  ui_->accept_udp_requests_check_box->setEnabled(true);
  ui_->n1mm_server_name_line_edit->setText (n1mm_server_name_);
  ui_->n1mm_server_port_spin_box->setValue (n1mm_server_port_);
  ui_->enable_n1mm_broadcast_check_box->setChecked (broadcast_to_n1mm_);
  ui_->udpWindowToFront->setChecked(udpWindowToFront_);
  ui_->udpWindowRestore->setChecked(udpWindowRestore_);
  ui_->calibration_intercept_spin_box->setValue (calibration_.intercept);
  ui_->calibration_slope_ppm_spin_box->setValue (calibration_.slope_ppm);
  ui_->rbLowSidelobes->setChecked(bLowSidelobes_);
  if(!bLowSidelobes_) ui_->rbMaxSensitivity->setChecked(true);

  if (rig_params_.ptt_port.isEmpty ())
    {
      if (ui_->PTT_port_combo_box->count ())
        {
          ui_->PTT_port_combo_box->setCurrentText (ui_->PTT_port_combo_box->itemText (0));
        }
    }
  else
    {
      ui_->PTT_port_combo_box->setCurrentText (rig_params_.ptt_port);
    }

  ui_->region_combo_box->setCurrentIndex (region_);

  next_macros_.setStringList (macros_.stringList ());
  next_frequencies_.frequency_list (frequencies_.frequency_list ());
  next_stations_.station_list (stations_.station_list ());

  next_decode_highlighing_model_.items (decode_highlighing_model_.items ());
  ui_->highlight_by_mode_check_box->setChecked (highlight_by_mode_);
  ui_->only_fields_check_box->setChecked (highlight_only_fields_);
  ui_->include_WAE_check_box->setChecked (include_WAE_entities_);
  ui_->highlight_73_check_box->setChecked (highlight_73_);
  ui_->highlight_orange_check_box->setChecked (highlight_orange_);
  ui_->highlight_blue_check_box->setChecked (highlight_blue_);
  ui_->alternate_erase_button_check_box->setChecked (alternate_erase_button_);
  ui_->LotW_days_since_upload_spin_box->setValue (LotW_days_since_upload_);
  ui_->cbHighlightDXcall->setChecked(highlight_DXcall_);
  ui_->cbClearDXcall->setChecked(clear_DXcall_);
  ui_->cbHighlightDXgrid->setChecked(highlight_DXgrid_);
  ui_->cbClearDXgrid->setChecked(clear_DXgrid_);
  ui_->cbEraseBandActivity->setChecked(erase_BandActivity_);
  ui_->cbRxToTxAfterQSO->setChecked(set_RXtoTX_);
  ui_->cbCQ->setChecked(alert_CQ_);
  ui_->cbMyCall->setChecked(alert_MyCall_);
  ui_->cbDXCC->setChecked(alert_DXCC_);
  ui_->cbDXCCOB->setChecked(alert_DXCCOB_);
  ui_->cbGrid->setChecked(alert_Grid_);
  ui_->cbGridOB->setChecked(alert_GridOB_);
  ui_->cbContinent->setChecked(alert_Continent_);
  ui_->cbContinentOB->setChecked(alert_ContinentOB_);
  ui_->cbCQZ->setChecked(alert_CQZ_);
  ui_->cbCQZOB->setChecked(alert_CQZOB_);
  ui_->cbITUZ->setChecked(alert_ITUZ_);
  ui_->cbITUZOB->setChecked(alert_ITUZOB_);
  ui_->cbDXcall->setChecked(alert_DXcall_);
  ui_->cbQSYmessage->setChecked(alert_QSYmessage_);
  ui_->pbAlerts->setChecked(alert_Enabled_);

  ui_->pbTestCloudlog->setStyleSheet ("QPushButton {background-color: none;}");

  check_visibility ();

  set_rig_invariants ();
}

void Configuration::impl::done (int r)
{
  dismiss_rig_message ();
  // do this here since window is still on screen at this point
  SettingsGroup g {settings_, "Configuration"};
  settings_->setValue ("window/geometry", saveGeometry ());
  handle_leavingSettings();

  QDialog::done (r);
}

void Configuration::impl::read_settings ()
{
  SettingsGroup g {settings_, "Configuration"};
  LOG_INFO(QString{"Configuration Settings (%1)"}.arg(settings_->fileName()));
  QStringList keys = settings_->allKeys();

  restoreGeometry (settings_->value ("window/geometry").toByteArray ());

  my_callsign_ = settings_->value ("MyCall", QString {}).toString ();
  my_grid_ = settings_->value ("MyGrid", QString {}).toString ();
  FD_exchange_ = settings_->value ("Field_Day_Exchange",QString {}).toString ();
  RTTY_exchange_ = settings_->value ("RTTY_Exchange",QString {}).toString ();
  rtty_baud_rate_ = qBound (10.0, settings_->value ("RTTYBaudRate", 45.45).toDouble (), 300.0);
  rtty_mark_tone_ = qBound (100, settings_->value ("RTTYMarkTone", 2125).toInt (), 5000);
  rtty_shift_ = qBound (10, settings_->value ("RTTYShift", 170).toInt (), 3000);
  rtty_reverse_ = settings_->value ("RTTYReverse", false).toBool ();
  rtty_stop_bits_ = settings_->value ("RTTYStopBits", 2.0).toDouble ();
  if (rtty_stop_bits_ != 1.0 && rtty_stop_bits_ != 1.5 && rtty_stop_bits_ != 2.0)
    {
      rtty_stop_bits_ = 2.0;
    }
  rtty_macro_cq_ = settings_->value ("RTTYMacroCQ", QStringLiteral ("CQ CQ CQ DE <MYCALL> <MYCALL> K")).toString ();
  rtty_macro_73_ = settings_->value ("RTTYMacro73", QStringLiteral ("TU 73 SK")).toString ();
  Contest_Name_ = settings_->value ("Contest_Name",QString {}).toString ();
  ui_->Field_Day_Exchange->setText(FD_exchange_);
  ui_->RTTY_Exchange->setText(RTTY_exchange_);
  ui_->Contest_Name->setText(Contest_Name_);

  Blacklist1_ = settings_->value ("Blacklist1",QString {}).toString ();
  Blacklist2_ = settings_->value ("Blacklist2",QString {}).toString ();
  Blacklist3_ = settings_->value ("Blacklist3",QString {}).toString ();
  Blacklist4_ = settings_->value ("Blacklist4",QString {}).toString ();
  Blacklist5_ = settings_->value ("Blacklist5",QString {}).toString ();
  Blacklist6_ = settings_->value ("Blacklist6",QString {}).toString ();
  Blacklist7_ = settings_->value ("Blacklist7",QString {}).toString ();
  Blacklist8_ = settings_->value ("Blacklist8",QString {}).toString ();
  Blacklist9_ = settings_->value ("Blacklist9",QString {}).toString ();
  Blacklist10_ = settings_->value ("Blacklist10",QString {}).toString ();
  Blacklist11_ = settings_->value ("Blacklist11",QString {}).toString ();
  Blacklist12_ = settings_->value ("Blacklist12",QString {}).toString ();
  Whitelist1_ = settings_->value ("Whitelist1",QString {}).toString ();
  Whitelist2_ = settings_->value ("Whitelist2",QString {}).toString ();
  Whitelist3_ = settings_->value ("Whitelist3",QString {}).toString ();
  Whitelist4_ = settings_->value ("Whitelist4",QString {}).toString ();
  Whitelist5_ = settings_->value ("Whitelist5",QString {}).toString ();
  Whitelist6_ = settings_->value ("Whitelist6",QString {}).toString ();
  Whitelist7_ = settings_->value ("Whitelist7",QString {}).toString ();
  Whitelist8_ = settings_->value ("Whitelist8",QString {}).toString ();
  Whitelist9_ = settings_->value ("Whitelist9",QString {}).toString ();
  Whitelist10_ = settings_->value ("Whitelist10",QString {}).toString ();
  Whitelist11_ = settings_->value ("Whitelist11",QString {}).toString ();
  Whitelist12_ = settings_->value ("Whitelist12",QString {}).toString ();
  Pass1_ = settings_->value ("Pass1",QString {}).toString ();
  Pass2_ = settings_->value ("Pass2",QString {}).toString ();
  Pass3_ = settings_->value ("Pass3",QString {}).toString ();
  Pass4_ = settings_->value ("Pass4",QString {}).toString ();
  Pass5_ = settings_->value ("Pass5",QString {}).toString ();
  Pass6_ = settings_->value ("Pass6",QString {}).toString ();
  Pass7_ = settings_->value ("Pass7",QString {}).toString ();
  Pass8_ = settings_->value ("Pass8",QString {}).toString ();
  Pass9_ = settings_->value ("Pass9",QString {}).toString ();
  Pass10_ = settings_->value ("Pass10",QString {}).toString ();
  Pass11_ = settings_->value ("Pass11",QString {}).toString ();
  Pass12_ = settings_->value ("Pass12",QString {}).toString ();
  Territory1_ = settings_->value ("Territory1",QString {}).toString ();
  Territory2_ = settings_->value ("Territory2",QString {}).toString ();
  Territory3_ = settings_->value ("Territory3",QString {}).toString ();
  Territory4_ = settings_->value ("Territory4",QString {}).toString ();
  highlight_orange_callsigns_ = settings_->value ("HighlightOrangeCallsigns",QString {}).toString ();
  highlight_blue_callsigns_ = settings_->value ("HighlightBlueCallsigns",QString {}).toString ();
  hamlib_backed_up_ = settings_->value ("HamlibBackedUp",QString {}).toString ();
  ui_->Blacklist1->setText(Blacklist1_);
  ui_->Blacklist2->setText(Blacklist2_);
  ui_->Blacklist3->setText(Blacklist3_);
  ui_->Blacklist4->setText(Blacklist4_);
  ui_->Blacklist5->setText(Blacklist5_);
  ui_->Blacklist6->setText(Blacklist6_);
  ui_->Blacklist7->setText(Blacklist7_);
  ui_->Blacklist8->setText(Blacklist8_);
  ui_->Blacklist9->setText(Blacklist9_);
  ui_->Blacklist10->setText(Blacklist10_);
  ui_->Blacklist11->setText(Blacklist11_);
  ui_->Blacklist12->setText(Blacklist12_);
  ui_->Whitelist1->setText(Whitelist1_);
  ui_->Whitelist2->setText(Whitelist2_);
  ui_->Whitelist3->setText(Whitelist3_);
  ui_->Whitelist4->setText(Whitelist4_);
  ui_->Whitelist5->setText(Whitelist5_);
  ui_->Whitelist6->setText(Whitelist6_);
  ui_->Whitelist7->setText(Whitelist7_);
  ui_->Whitelist8->setText(Whitelist8_);
  ui_->Whitelist9->setText(Whitelist9_);
  ui_->Whitelist10->setText(Whitelist10_);
  ui_->Whitelist11->setText(Whitelist11_);
  ui_->Whitelist12->setText(Whitelist12_);
  ui_->Pass1->setText(Pass1_);
  ui_->Pass2->setText(Pass2_);
  ui_->Pass3->setText(Pass3_);
  ui_->Pass4->setText(Pass4_);
  ui_->Pass5->setText(Pass5_);
  ui_->Pass6->setText(Pass6_);
  ui_->Pass7->setText(Pass7_);
  ui_->Pass8->setText(Pass8_);
  ui_->Pass9->setText(Pass9_);
  ui_->Pass10->setText(Pass10_);
  ui_->Pass11->setText(Pass11_);
  ui_->Pass12->setText(Pass12_);
  ui_->Territory1->setText(Territory1_);
  ui_->Territory2->setText(Territory2_);
  ui_->Territory3->setText(Territory3_);
  ui_->Territory4->setText(Territory4_);
  ui_->highlight_orange_callsigns->setText(highlight_orange_callsigns_);
  ui_->highlight_blue_callsigns->setText(highlight_blue_callsigns_);
  PWR_and_SWR_ = settings_->value ("PWRandSWR", false).toBool ();
  check_SWR_ = settings_->value ("CheckSWR", false).toBool ();

  auto const secure_service = secure_settings::service (my_callsign_);

  OTPinterval_ = settings_->value ("OTPinterval", 1).toUInt ();
  OTPUrl_ = settings_->value ("OTPUrl", FoxVerifier::default_url()).toString ();
  OTPSeed_ = secure_settings::load_or_import (
    settings_,
    secure_service,
    QStringLiteral ("OTPSeed"),
    settings_->value ("OTPSeed", QString {}).toString ());
  OTPEnabled_ = settings_->value ("OTPEnabled", false).toBool ();
  ShowOTP_ = settings_->value ("ShowOTP", false).toBool ();

  ui_->sbOTPinterval->setValue(OTPinterval_);
  ui_->OTPUrl->setText(OTPUrl_);
  ui_->OTPSeed->setText(OTPSeed_);
  ui_->cbOTP->setChecked(OTPEnabled_);
  ui_->cbShowOTP->setChecked(ShowOTP_);


  if (next_font_.fromString (settings_->value ("Font", QGuiApplication::font ().toString ()).toString ())
      && next_font_ != font_)
    {
      font_ = next_font_;
      Q_EMIT self_->text_font_changed (font_);
    }
  else
    {
      next_font_ = font_;
    }
  if (next_decoded_text_font_.fromString (settings_->value ("DecodedTextFont", "Courier, 10").toString ())
      && next_decoded_text_font_ != decoded_text_font_)
    {
      decoded_text_font_ = next_decoded_text_font_;
      next_decode_highlighing_model_.set_font (decoded_text_font_);
      ui_->highlighting_list_view->reset ();
      Q_EMIT self_->decoded_text_font_changed (decoded_text_font_);
    }
  else
    {
      next_decoded_text_font_ = decoded_text_font_;
    }

  id_interval_ = settings_->value ("IDint", 0).toInt ();
  align_steps_ = settings_->value ("AlignSteps", 2).toInt ();
  align_steps2_ = settings_->value ("AlignSteps2", 0).toInt ();
  ntrials_ = settings_->value ("nTrials", 6).toInt ();
  volume_ = settings_->value ("volume", 0).toInt ();
  txDelay_ = settings_->value ("TxDelay",0.2).toDouble();
  aggressive_ = settings_->value ("Aggressive", 4).toInt ();
  RxBandwidth_ = settings_->value ("RxBandwidth", 2500).toInt ();
  save_directory_.setPath (settings_->value ("SaveDir", default_save_directory_.absolutePath ()).toString ());
  azel_directory_.setPath (settings_->value ("AzElDir", default_azel_directory_.absolutePath ()).toString ());
  if (!azel_directory_.exists ()) {
    azel_directory_.mkpath (".");
  }

  tci_audio_ = settings_->value ("TCIAudio", tci_audio_).toBool ();

  type_2_msg_gen_ = settings_->value ("Type2MsgGen", QVariant::fromValue (Configuration::type_2_msg_3_full)).value<Configuration::Type2MsgGen> ();

  monitor_off_at_startup_ = false;
  settings_->setValue ("MonitorOFF", false);
  monitor_last_used_ = settings_->value ("MonitorLastUsed", false).toBool ();
  spot_to_psk_reporter_ = settings_->value ("PSKReporter", false).toBool ();
  psk_reporter_tcpip_ = settings_->value ("PSKReporterTCPIP", false).toBool ();
  id_after_73_ = settings_->value ("After73", false).toBool ();
  tx_QSY_allowed_ = settings_->value ("TxQSYAllowed", false).toBool ();
  progressBar_red_ = settings_->value ("ProgressBarRed", true).toBool ();
  use_dynamic_grid_ = settings_->value ("AutoGrid", false).toBool ();

  macros_.setStringList (settings_->value ("Macros", QStringList {"TNX 73 GL"}).toStringList ());

  region_ = settings_->value ("Region", QVariant::fromValue (IARURegions::ALL)).value<IARURegions::Region> ();

  LOG_INFO(QString{"Reading frequencies"});

  if (settings_->contains ("FrequenciesForRegionModes_v2"))
    {
      LOG_INFO(QString{"read_settings found FrequenciesForRegionModes_v2"});
      if (settings_->contains ("FrequenciesForRegionModes"))
        {
          LOG_INFO(QString{"read_settings ALSO found FrequenciesForRegionModes"});
        }

      auto const& v = settings_->value ("FrequenciesForRegionModes_v2");
      if (v.isValid ())
        {
          frequencies_.frequency_list (v.value<FrequencyList_v2_101::FrequencyItems> ());
        }
      else
        {
          frequencies_.reset_to_defaults ();
        }
    }
  else
    {
      LOG_INFO(QString{"read_settings looking for FrequenciesForRegionModes"});
      if (settings_->contains ("FrequenciesForRegionModes")) // has the old ones.
        {
          LOG_INFO(QString{"found FrequenciesForRegionModes"});
          auto const& v = settings_->value("FrequenciesForRegionModes");
          LOG_INFO(QString{"v is %1"}.arg(v.typeName()));
          if (v.isValid())
            {
              LOG_INFO(QString{"read_settings found VALID FrequenciesForRegionModes"});
              FrequencyList_v2_101::FrequencyItems list;
              FrequencyList_v2::FrequencyItems v100 = v.value<FrequencyList_v2::FrequencyItems>();
              LOG_INFO(QString{"read_settings read %1 old_format items from FrequenciesForRegionModes"}.arg(v100.size()));

              Q_FOREACH (auto const& item, v100)
              {
                list << FrequencyList_v2_101::Item{item.frequency_, item.mode_, item.region_, QString(), QString(), QDateTime(),
                                               QDateTime(), false};
              }
              LOG_INFO(QString{"converted %1 items to FrequenciesForRegionModes_v2"}.arg(list.size()));

              frequencies_.frequency_list(list);
            }
            else
            {
              LOG_ERROR(QString{"read_settings INVALID FrequenciesForRegionModes — resetting to defaults (old key preserved as FrequenciesForRegionModes_backup)"});
              settings_->setValue ("FrequenciesForRegionModes_backup", settings_->value ("FrequenciesForRegionModes"));
              frequencies_.reset_to_defaults();
            }
        }
      else
        {
          frequencies_.reset_to_defaults();
        }
    }

  // Existing WSJT-X/Decodium profiles may miss newer default rows. Merge new
  // defaults by band/mode/region without replacing an operator's custom QRGs.
  {
    FrequencyList_v2_101 defaults {&bands_, this};
    defaults.reset_to_defaults ();
    FrequencyList_v2_101::FrequencyItems missing_defaults;
    auto has_equivalent_row = [this] (FrequencyList_v2_101::Item const& candidate) {
      auto const candidate_band = bands_.find (candidate.frequency_);
      for (auto const& item : frequencies_.frequency_list ()) {
        if (item.mode_ != candidate.mode_ || item.region_ != candidate.region_) {
          continue;
        }
        auto const item_band = bands_.find (item.frequency_);
        if (!candidate_band.isEmpty () && !item_band.isEmpty ()) {
          if (item_band == candidate_band) {
            return true;
          }
          continue;
        }
        if (item.frequency_ == candidate.frequency_) {
          return true;
        }
      }
      return false;
    };
    for (auto const& item : defaults.frequency_list ()) {
      if (!has_equivalent_row (item)) {
        missing_defaults << item;
      }
    }
    if (!missing_defaults.isEmpty ()) {
      frequencies_.frequency_list_merge (missing_defaults);
    }
  }

  stations_.station_list (settings_->value ("stations").value<StationList::Stations> ());

  auto highlight_items = settings_->value ("DecodeHighlighting", QVariant::fromValue (DecodeHighlightingModel::default_items ())).value<DecodeHighlightingModel::HighlightItems> ();
  if (!highlight_items.size ()) highlight_items = DecodeHighlightingModel::default_items ();
  decode_highlighing_model_.items (highlight_items);
  highlight_by_mode_ = settings_->value("HighlightByMode", false).toBool ();
  highlight_only_fields_ = settings_->value("OnlyFieldsSought", false).toBool ();
  include_WAE_entities_ = settings_->value("IncludeWAEEntities", false).toBool ();
  highlight_73_ = settings_->value("Highlight73", true).toBool ();
  highlight_orange_ = settings_->value("HighlightOrange", false).toBool ();
  highlight_blue_ = settings_->value("HighlightBlue", false).toBool ();
  alternate_erase_button_ = settings_->value("AlternateEraseButtonBehavior", true).toBool ();
  show_country_names_ = settings_->value("AlwaysShowCountryNames", false).toBool ();
  LotW_days_since_upload_ = settings_->value ("LotWDaysSinceLastUpload", 365).toInt ();
  lotw_users_.set_age_constraint (LotW_days_since_upload_);

  log_as_RTTY_ = settings_->value ("toRTTY", false).toBool ();
  report_in_comments_ = settings_->value("dBtoComments", false).toBool ();
  specOp_in_comments_ = settings_->value("specOptoComments", false).toBool ();
  rig_params_.rig_name = settings_->value ("Rig", TransceiverFactory::basic_transceiver_name_).toString ();
  rig_is_dummy_ = TransceiverFactory::basic_transceiver_name_ == rig_params_.rig_name;
  is_tci_ = rig_params_.rig_name.startsWith("TCI Cli");
  rig_params_.tci_port = settings_->value ("CATTCIPort","").toString ();
  rig_params_.network_port = settings_->value ("CATNetworkPort").toString ();
  rig_params_.usb_port = settings_->value ("CATUSBPort").toString ();
  rig_params_.serial_port = settings_->value ("CATSerialPort").toString ();
  rig_params_.baud = settings_->value ("CATSerialRate", 4800).toInt ();
  rig_params_.data_bits = settings_->value ("CATDataBits", QVariant::fromValue (TransceiverFactory::default_data_bits)).value<TransceiverFactory::DataBits> ();
  rig_params_.stop_bits = settings_->value ("CATStopBits", QVariant::fromValue (TransceiverFactory::default_stop_bits)).value<TransceiverFactory::StopBits> ();
  rig_params_.handshake = settings_->value ("CATHandshake", QVariant::fromValue (TransceiverFactory::handshake_default)).value<TransceiverFactory::Handshake> ();
  rig_params_.force_dtr = settings_->value ("CATForceDTR", false).toBool ();
  rig_params_.dtr_high = settings_->value ("DTR", false).toBool ();
  rig_params_.force_rts = settings_->value ("CATForceRTS", false).toBool ();
  rig_params_.rts_high = settings_->value ("RTS", false).toBool ();
  rig_params_.ptt_type = settings_->value ("PTTMethod", QVariant::fromValue (TransceiverFactory::PTT_method_VOX)).value<TransceiverFactory::PTTMethod> ();
  rig_params_.audio_source = settings_->value ("TXAudioSource", QVariant::fromValue (TransceiverFactory::TX_audio_source_front)).value<TransceiverFactory::TXAudioSource> ();
  rig_params_.ptt_port = settings_->value ("PTTport").toString ();
  data_mode_ = settings_->value ("DataMode", QVariant::fromValue (data_mode_none)).value<Configuration::DataMode> ();
  bLowSidelobes_ = settings_->value("LowSidelobes",true).toBool();
  bool const has_prompt_to_log_setting = settings_->contains ("PromptToLog");
  bool const has_auto_log_setting = settings_->contains ("AutoLog");
  prompt_to_log_ = settings_->value ("PromptToLog", false).toBool ();
  lotw_pwd_ = secure_settings::load_or_import (
    settings_,
    secure_service,
    QStringLiteral ("Lotw_pwd"),
    settings_->value ("Lotw_pwd", QString {}).toString ());    //avt 9/23/25
  nonQsl_ = settings_->value ("NonQsl", false).toBool ();    //avt 9/23/25
  autoLog_ = settings_->value ("AutoLog", true).toBool ();
  if (prompt_to_log_ == autoLog_) {
    if (prompt_to_log_ && has_prompt_to_log_setting && !has_auto_log_setting) {
      autoLog_ = false;
    } else {
      prompt_to_log_ = false;
      autoLog_ = true;
    }
    settings_->setValue ("PromptToLog", prompt_to_log_);
    settings_->setValue ("AutoLog", autoLog_);
  }
  contestingOnly_ = settings_->value ("ContestingOnly", false).toBool ();
  ZZ00_ = settings_->value("ZZ00",false).toBool ();
  log4digitGrids_ = settings_->value ("Log4digitGrids", false).toBool ();
  decodes_from_top_ = settings_->value ("DecodesFromTop", false).toBool ();
  insert_blank_ = settings_->value ("InsertBlank", true).toBool ();
  detailed_blank_ = settings_->value ("DetailedBlank", true).toBool ();
  DXCC_ = settings_->value ("DXCCEntity", true).toBool ();
  show_greyline_ = settings_->value ("MapShowGreyline", true).toBool ();
  remote_web_enabled_ = settings_->value ("RemoteWebEnabled", false).toBool ();
  {
    bool ok {false};
    auto port = settings_->value ("RemoteHttpPort", 19091).toInt (&ok);
    if (!ok) port = 19091;
    remote_http_port_ = static_cast<quint16> (qBound (1025, port, 65535));
  }
  remote_ws_bind_ = settings_->value ("RemoteWsBind", QString {"0.0.0.0"}).toString ().trimmed ();
  if (remote_ws_bind_.isEmpty ())
    {
      remote_ws_bind_ = QStringLiteral ("0.0.0.0");
    }
  remote_user_ = settings_->value ("RemoteUser", QString {"admin"}).toString ().trimmed ();
  if (remote_user_.isEmpty ())
    {
      remote_user_ = QStringLiteral ("admin");
    }
  remote_token_ = secure_settings::load_or_import (
    settings_,
    secure_service,
    QStringLiteral ("RemoteToken"),
    settings_->value ("RemoteToken", QString {}).toString ());
  dx_cluster_host_ = settings_->value ("DXClusterHost", QString {"iq8do.aricaserta.it"}).toString ().trimmed ();
  if (dx_cluster_host_.isEmpty ())
    {
      dx_cluster_host_ = QStringLiteral ("iq8do.aricaserta.it");
    }
  {
    bool ok {false};
    auto port = settings_->value ("DXClusterPort", 7300).toInt (&ok);
    if (!ok) port = 7300;
    dx_cluster_port_ = static_cast<quint16> (qBound (1, port, 65535));
  }
  if ((dx_cluster_host_.compare (QStringLiteral ("www.hamqth.com"), Qt::CaseInsensitive) == 0
       && dx_cluster_port_ == 443)
      || (dx_cluster_host_.compare (QStringLiteral ("ik5pwj-6.dyndns.org"), Qt::CaseInsensitive) == 0
          && dx_cluster_port_ == 8000)
      || (dx_cluster_host_.compare (QStringLiteral ("dxc.sv5fri.eu"), Qt::CaseInsensitive) == 0
          && dx_cluster_port_ == 7300))
    {
      dx_cluster_host_ = QStringLiteral ("iq8do.aricaserta.it");
      dx_cluster_port_ = 7300;
    }
  auto_spot_enabled_ = settings_->value ("AutoSpotEnabled", false).toBool ();
  gridMap_ = settings_->value("MapGridEntity", true).toBool();
  gridMapAll_ = settings_->value("MapGridAllEntity", true).toBool();
  ppfx_ = settings_->value ("PrincipalPrefix", false).toBool ();
  miles_ = settings_->value ("Miles", false).toBool ();
  quick_call_ = settings_->value ("QuickCall", true).toBool ();
  if (settings_->contains ("MapSingleClickStartsTx"))
    {
      map_single_click_starts_tx_ = settings_->value ("MapSingleClickStartsTx", false).toBool ();
    }
  else
    {
      SettingsGroup main_window_group {settings_, "MainWindow"};
      map_single_click_starts_tx_ = settings_->value ("MapSingleClickStartsTx", false).toBool ();
    }
  disable_TX_on_73_ = settings_->value ("73TxDisable", true).toBool ();
  force_call_1st_ = settings_->value ("ForceCallFirst", false).toBool ();
  alternate_bindings_ = settings_->value ("AlternateBindings", false).toBool ();
  watchdog_ = settings_->value ("TxWatchdog", 6).toInt ();
  tune_watchdog_ = settings_->value("TuneWatchdog",true).toBool ();
  tune_watchdog_time_ = settings_->value ("TuneWatchdogTime", 90).toInt ();
  TX_messages_ = settings_->value ("Tx2QSO", true).toBool ();
  enable_VHF_features_ = settings_->value("VHFUHF",false).toBool ();
  decode_at_52s_ = settings_->value("Decode52",false).toBool ();
  kHz_without_k_ = settings_->value("kHzWithoutK",false).toBool ();
  button_coloring_disabled_ = settings_->value("TxWarningDisabled",false).toBool ();
  Wait_features_enabled_ = settings_->value("WaitFeaturesEnabled",true).toBool ();
  showDistance_ = settings_->value("showDistance", false).toBool();
  showAzimuth_ = settings_->value("showAzimuth", false).toBool();
  align_ = settings_->value("AlignDistanceAzimuth", true).toBool();
  repeat_Tx_ = settings_->value("RepeatTx",false).toBool ();
  auto_astro_ = settings_->value("AutoAstroWindow",false).toBool ();
  single_decode_ = settings_->value("SingleDecode",false).toBool ();
  twoPass_ = settings_->value("TwoPass",true).toBool ();
  dt_clamp_custom_enabled_ = settings_->value("DTClampCustomEnabled", false).toBool ();
  dt_clamp_synced_ms_ = settings_->value("DTClampSynced_ms", 600).toInt ();
  dt_clamp_unsynced_ms_ = settings_->value("DTClampUnsynced_ms", 2000).toInt ();
  if (dt_clamp_synced_ms_ < 100) dt_clamp_synced_ms_ = 100;
  if (dt_clamp_synced_ms_ > 5000) dt_clamp_synced_ms_ = 5000;
  if (dt_clamp_unsynced_ms_ < 100) dt_clamp_unsynced_ms_ = 100;
  if (dt_clamp_unsynced_ms_ > 10000) dt_clamp_unsynced_ms_ = 10000;
  if (dt_clamp_unsynced_ms_ < dt_clamp_synced_ms_) dt_clamp_unsynced_ms_ = dt_clamp_synced_ms_;
  highDPI_ = settings_->value("HighDPI",true).toBool ();
  largerTabWidget_ = settings_->value("LargerTabWidget",false).toBool ();
  bSuperFox_ = settings_->value("SuperFox",false).toBool ();
  Individual_Contest_Name_ = settings_->value("Individual_Contest_Name",false).toBool ();
  NCCC_Sprint_ = settings_->value("NCCC_Sprint",false).toBool ();
  Blacklisted_ = settings_->value("Blacklisted",false).toBool ();
  Whitelisted_ = settings_->value("Whitelisted",false).toBool ();
  AlwaysPass_ = settings_->value("AlwaysPass",false).toBool ();
  filters_for_Wait_and_Pounce_only_ = settings_->value("FiltersForWaitAndPounceOnly",false).toBool ();
  filters_for_word2_ = settings_->value("FiltersForWord2",false).toBool ();
  twoDays_ = settings_->value("TwoDays",false).toBool ();
  bSpecialOp_ = settings_->value("SpecialOpActivity",false).toBool ();
  bCloudLog_ = settings_->value("CloudLog",false).toBool ();
  cloudLogApiUrl_ = settings_->value ("CloudLogApiUrl", QString {}).toString ();
  cloudLogApiKey_ = secure_settings::load_or_import (
    settings_,
    secure_service,
    QStringLiteral ("CloudLogApiKey"),
    settings_->value ("CloudLogApiKey", QString {}).toString ());
  cloudLogStationID_ = settings_->value("CloudLogStationID",1).toInt ();
  SelectedActivity_ = settings_->value("SelectedActivity",1).toInt ();
  x2ToneSpacing_ = settings_->value("x2ToneSpacing",false).toBool ();
  x4ToneSpacing_ = settings_->value("x4ToneSpacing",false).toBool ();
  rig_params_.poll_interval = settings_->value ("Polling", 0).toInt ();
  rig_params_.split_mode = settings_->value ("SplitMode", QVariant::fromValue (TransceiverFactory::split_mode_none)).value<TransceiverFactory::SplitMode> ();
  // Sicurezza: se il valore salvato è incoerente, forza split_mode_none
  if (rig_params_.split_mode != TransceiverFactory::split_mode_none &&
      rig_params_.split_mode != TransceiverFactory::split_mode_rig &&
      rig_params_.split_mode != TransceiverFactory::split_mode_emulate) {
    rig_params_.split_mode = TransceiverFactory::split_mode_none;
  }
  opCall_ = settings_->value ("OpCall", "").toString ();
  udp_server_name_ = settings_->value ("UDPServer", "127.0.0.1").toString ();
  udp_interface_names_ = settings_->value ("UDPInterface").toStringList ();
  udp_TTL_ = settings_->value ("UDPTTL", 1).toInt ();
  udp_server_port_ = settings_->value ("UDPServerPort", 2237).toUInt ();
  udp_listen_port_ = settings_->value ("UDPListenPort", 0).toUInt ();
  n1mm_server_name_ = settings_->value ("N1MMServer", "127.0.0.1").toString ();
  n1mm_server_port_ = settings_->value ("N1MMServerPort", 2333).toUInt ();
  broadcast_to_n1mm_ = settings_->value ("BroadcastToN1MM", false).toBool ();
  accept_udp_requests_ = settings_->value ("AcceptUDPRequests", true).toBool ();
  udpWindowToFront_ = settings_->value ("udpWindowToFront",false).toBool ();
  udpWindowRestore_ = settings_->value ("udpWindowRestore",false).toBool ();
  calibration_.intercept = qBound (-1000., settings_->value ("CalibrationIntercept", 0.).toDouble (), 1000.);
  calibration_.slope_ppm = qBound (-200., settings_->value ("CalibrationSlopePPM", 0.).toDouble (), 200.);
  sortAlphabetically_ = settings_->value("SortAlphabetically",true).toBool ();
  hideCARD_ = settings_->value("HideCARD",true).toBool ();
  AzElExtraLines_ = settings_->value("AzElExtraLines",false).toBool ();
  pwrBandTxMemory_ = settings_->value("pwrBandTxMemory",false).toBool ();
  pwrBandTuneMemory_ = settings_->value("pwrBandTuneMemory",false).toBool ();
  highlight_DXcall_ = settings_->value("highlight_DXcall",true).toBool ();
  clear_DXcall_ = settings_->value("clear_DXcall",false).toBool ();
  highlight_DXgrid_ = settings_->value("highlight_DXgrid",true).toBool ();
  clear_DXgrid_ = settings_->value("clear_DXgrid",false).toBool ();
  erase_BandActivity_ = settings_->value("erase_BandActivity",false).toBool ();
  set_RXtoTX_ = settings_->value("set_RXtoTX",false).toBool ();
  alert_CQ_ = settings_->value("alert_CQ",false).toBool ();
  alert_MyCall_ = settings_->value("alert_MyCall",false).toBool ();
  alert_DXCC_ = settings_->value("alert_DXCC",false).toBool ();
  alert_DXCCOB_ = settings_->value("alert_DXCCOB",false).toBool ();
  alert_Grid_ = settings_->value("alert_Grid",false).toBool ();
  alert_GridOB_ = settings_->value("alert_GridOB",false).toBool ();
  alert_Continent_ = settings_->value("alert_Continent",false).toBool ();
  alert_ContinentOB_ = settings_->value("alert_ContinentOB",false).toBool ();
  alert_CQZ_ = settings_->value("alert_CQZ",false).toBool ();
  alert_CQZOB_ = settings_->value("alert_CQZOB",false).toBool ();
  alert_ITUZ_ = settings_->value("alert_ITUZ",false).toBool ();
  alert_ITUZOB_ = settings_->value("alert_ITUZOB",false).toBool ();
  alert_DXcall_ = settings_->value("alert_DXcall",false).toBool ();
  alert_QSYmessage_ = settings_->value("alert_QSYmessage",false).toBool ();
  alert_Enabled_ = settings_->value("alert_Enabled",false).toBool ();
  // Reset Rig to None if TCI was selected but no IP address was specified
  if (is_tci_ && settings_->value("CATTCIPort")=="") {
    rig_params_.rig_name = "None";
    if (rig_params_.ptt_type == TransceiverFactory::PTT_method_CAT) rig_params_.ptt_type = TransceiverFactory::PTT_method_VOX;
  }
#ifdef WIN32
  QTimer::singleShot (2500, [=] {display_file_information ();});
#else
  ui_->hamlib_groupBox->setTitle("Hamlib Version");
  ui_->rbHamlib64->setVisible(false);
  ui_->rbHamlib32->setVisible(false);
  ui_->hamlib_download_button->setVisible(false);
  ui_->revert_update_button->setVisible(false);
  ui_->backed_up_text->setVisible(false);
  ui_->backed_up->setVisible(false);
  QTimer::singleShot (2500, [=] {display_file_information ();});
#endif
}

void Configuration::impl::find_audio_devices ()
{
  //
  // retrieve audio input device
  //
  auto saved_name = settings_->value ("SoundInName").toString ();
  if (is_tci_ && tci_audio_) saved_name = "TCI audio";  // TCI
  if (next_audio_input_device_.description () != saved_name || next_audio_input_device_.isNull ())
    {
      next_audio_input_device_ = find_audio_device (QAudioDevice::Input, ui_->sound_input_combo_box, saved_name);
      next_audio_input_channel_ = AudioDevice::fromString (settings_->value ("AudioInputChannel", "Mono").toString ());
      update_audio_channels (ui_->sound_input_combo_box, ui_->sound_input_combo_box->currentIndex (), ui_->sound_input_channel_combo_box, false);
      ui_->sound_input_channel_combo_box->setCurrentIndex (next_audio_input_channel_);
      // Re-run channel validation after applying persisted value.
      update_audio_channels (ui_->sound_input_combo_box, ui_->sound_input_combo_box->currentIndex (), ui_->sound_input_channel_combo_box, false);
      next_audio_input_channel_ = static_cast<AudioDevice::Channel> (ui_->sound_input_channel_combo_box->currentIndex ());
    }
  //
  // retrieve audio output device
  //
  saved_name = settings_->value("SoundOutName").toString();
  if (is_tci_ && tci_audio_) saved_name = "TCI audio";  // TCI
  if (next_audio_output_device_.description () != saved_name || next_audio_output_device_.isNull ())
    {
      next_audio_output_device_ = find_audio_device (QAudioDevice::Output, ui_->sound_output_combo_box, saved_name);
      next_audio_output_channel_ = AudioDevice::fromString (settings_->value ("AudioOutputChannel", "Mono").toString ());
      update_audio_channels (ui_->sound_output_combo_box, ui_->sound_output_combo_box->currentIndex (), ui_->sound_output_channel_combo_box, true);
      ui_->sound_output_channel_combo_box->setCurrentIndex (next_audio_output_channel_);
      // Re-run channel validation after applying persisted value.
      update_audio_channels (ui_->sound_output_combo_box, ui_->sound_output_combo_box->currentIndex (), ui_->sound_output_channel_combo_box, true);
      next_audio_output_channel_ = static_cast<AudioDevice::Channel> (ui_->sound_output_channel_combo_box->currentIndex ());
    }
}

void Configuration::impl::write_settings ()
{
  SettingsGroup g {settings_, "Configuration"};
  auto const secure_service = secure_settings::service (my_callsign_);

  settings_->setValue ("MyCall", my_callsign_);
  settings_->setValue ("MyGrid", my_grid_);
  settings_->setValue ("Field_Day_Exchange", FD_exchange_);
  settings_->setValue ("RTTY_Exchange", RTTY_exchange_);
  settings_->setValue ("RTTYBaudRate", rtty_baud_rate_);
  settings_->setValue ("RTTYMarkTone", rtty_mark_tone_);
  settings_->setValue ("RTTYShift", rtty_shift_);
  settings_->setValue ("RTTYReverse", rtty_reverse_);
  settings_->setValue ("RTTYStopBits", rtty_stop_bits_);
  settings_->setValue ("RTTYMacroCQ", rtty_macro_cq_);
  settings_->setValue ("RTTYMacro73", rtty_macro_73_);
  settings_->setValue ("Contest_Name", Contest_Name_);
  settings_->setValue ("Blacklist1", Blacklist1_);
  settings_->setValue ("Blacklist2", Blacklist2_);
  settings_->setValue ("Blacklist3", Blacklist3_);
  settings_->setValue ("Blacklist4", Blacklist4_);
  settings_->setValue ("Blacklist5", Blacklist5_);
  settings_->setValue ("Blacklist6", Blacklist6_);
  settings_->setValue ("Blacklist7", Blacklist7_);
  settings_->setValue ("Blacklist8", Blacklist8_);
  settings_->setValue ("Blacklist9", Blacklist9_);
  settings_->setValue ("Blacklist10", Blacklist10_);
  settings_->setValue ("Blacklist11", Blacklist11_);
  settings_->setValue ("Blacklist12", Blacklist12_);
  settings_->setValue ("Whitelist1", Whitelist1_);
  settings_->setValue ("Whitelist2", Whitelist2_);
  settings_->setValue ("Whitelist3", Whitelist3_);
  settings_->setValue ("Whitelist4", Whitelist4_);
  settings_->setValue ("Whitelist5", Whitelist5_);
  settings_->setValue ("Whitelist6", Whitelist6_);
  settings_->setValue ("Whitelist7", Whitelist7_);
  settings_->setValue ("Whitelist8", Whitelist8_);
  settings_->setValue ("Whitelist9", Whitelist9_);
  settings_->setValue ("Whitelist10", Whitelist10_);
  settings_->setValue ("Whitelist11", Whitelist11_);
  settings_->setValue ("Whitelist12", Whitelist12_);
  settings_->setValue ("Pass1", Pass1_);
  settings_->setValue ("Pass2", Pass2_);
  settings_->setValue ("Pass3", Pass3_);
  settings_->setValue ("Pass4", Pass4_);
  settings_->setValue ("Pass5", Pass5_);
  settings_->setValue ("Pass6", Pass6_);
  settings_->setValue ("Pass7", Pass7_);
  settings_->setValue ("Pass8", Pass8_);
  settings_->setValue ("Pass9", Pass9_);
  settings_->setValue ("Pass10", Pass10_);
  settings_->setValue ("Pass11", Pass11_);
  settings_->setValue ("Pass12", Pass12_);
  settings_->setValue ("Territory1", Territory1_);
  settings_->setValue ("Territory2", Territory2_);
  settings_->setValue ("Territory3", Territory3_);
  settings_->setValue ("Territory4", Territory4_);
  settings_->setValue ("HighlightOrangeCallsigns", highlight_orange_callsigns_);
  settings_->setValue ("HighlightBlueCallsigns", highlight_blue_callsigns_);
  settings_->setValue ("PWRandSWR", PWR_and_SWR_);
  settings_->setValue ("CheckSWR", check_SWR_);

  settings_->setValue ("Font", font_.toString ());
  settings_->setValue ("DecodedTextFont", decoded_text_font_.toString ());
  settings_->setValue ("IDint", id_interval_);
  settings_->setValue ("AlignSteps", align_steps_);
  settings_->setValue ("AlignSteps2", align_steps2_);
  settings_->setValue ("nTrials", ntrials_);
  settings_->setValue ("volume", volume_);
  settings_->setValue ("TxDelay", txDelay_);
  settings_->setValue ("Aggressive", aggressive_);
  settings_->setValue ("RxBandwidth", RxBandwidth_);
  settings_->setValue ("TCIAudio", tci_audio_);
  settings_->setValue ("CATTCIPort", rig_params_.tci_port);
  settings_->setValue ("PTTMethod", QVariant::fromValue (rig_params_.ptt_type));
  settings_->setValue ("PTTport", rig_params_.ptt_port);
  settings_->setValue ("SaveDir", save_directory_.absolutePath ());
  settings_->setValue ("AzElDir", azel_directory_.absolutePath ());
  if (!audio_input_device_.isNull ()) {
      settings_->setValue ("SoundInName", audio_input_device_.description ());
      settings_->setValue ("AudioInputChannel", AudioDevice::toString (audio_input_channel_));
  } else if (is_tci_ && tci_audio_) {
    settings_->setValue ("SoundInName", "TCI audio");
    settings_->setValue ("AudioInputChannel", "TCI audio");
  }
  if (!audio_output_device_.isNull ()) {
    settings_->setValue ("SoundOutName", audio_output_device_.description ());
    settings_->setValue ("AudioOutputChannel", AudioDevice::toString (audio_output_channel_));
  } else if (is_tci_ && tci_audio_) {
    settings_->setValue ("SoundOutName", "TCI audio");
    settings_->setValue ("AudioOutputChannel", "TCI audio");
  }
  settings_->setValue ("Type2MsgGen", QVariant::fromValue (type_2_msg_gen_));
  settings_->setValue ("MonitorOFF", false);
  settings_->setValue ("MonitorLastUsed", monitor_last_used_);
  settings_->setValue ("PSKReporter", spot_to_psk_reporter_);
  settings_->setValue ("PSKReporterTCPIP", psk_reporter_tcpip_);
  settings_->setValue ("After73", id_after_73_);
  settings_->setValue ("TxQSYAllowed", tx_QSY_allowed_);
  settings_->setValue ("ProgressBarRed", progressBar_red_);
  settings_->setValue ("Macros", macros_.stringList ());
  settings_->setValue ("stations", QVariant::fromValue (stations_.station_list ()));
  settings_->setValue ("FrequenciesForRegionModes_v2", QVariant::fromValue (frequencies_.frequency_list ()));
  settings_->setValue ("DecodeHighlighting", QVariant::fromValue (decode_highlighing_model_.items ()));
  settings_->setValue ("HighlightByMode", highlight_by_mode_);
  settings_->setValue ("OnlyFieldsSought", highlight_only_fields_);
  settings_->setValue ("IncludeWAEEntities", include_WAE_entities_);
  settings_->setValue ("Highlight73", highlight_73_);
  settings_->setValue ("HighlightOrange", highlight_orange_);
  settings_->setValue ("HighlightBlue", highlight_blue_);
  settings_->setValue ("AlternateEraseButtonBehavior", alternate_erase_button_);
  settings_->setValue ("AlwaysShowCountryNames", show_country_names_);
  settings_->setValue ("LotWDaysSinceLastUpload", LotW_days_since_upload_);
  settings_->setValue ("toRTTY", log_as_RTTY_);
  settings_->setValue ("dBtoComments", report_in_comments_);
  settings_->setValue ("specOptoComments", specOp_in_comments_);
  settings_->setValue ("Rig", rig_params_.rig_name);
  settings_->setValue ("CATNetworkPort", rig_params_.network_port);
  settings_->setValue ("CATUSBPort", rig_params_.usb_port);
  settings_->setValue ("CATSerialPort", rig_params_.serial_port);
  settings_->setValue ("CATSerialRate", rig_params_.baud);
  settings_->setValue ("CATDataBits", QVariant::fromValue (rig_params_.data_bits));
  settings_->setValue ("CATStopBits", QVariant::fromValue (rig_params_.stop_bits));
  settings_->setValue ("CATHandshake", QVariant::fromValue (rig_params_.handshake));
  settings_->setValue ("DataMode", QVariant::fromValue (data_mode_));
  settings_->setValue ("LowSidelobes",bLowSidelobes_);
  if (prompt_to_log_ == autoLog_) {
    if (prompt_to_log_) {
      prompt_to_log_ = false;
    } else {
      autoLog_ = true;
    }
  }
  settings_->setValue ("PromptToLog", prompt_to_log_);
  settings_->setValue (
    "Lotw_pwd",
    secure_settings::value_for_write (secure_service, QStringLiteral ("Lotw_pwd"), lotw_pwd_));      //avt 9/23/25
  settings_->setValue ("NonQsl", nonQsl_);      //avt 9/23/25
  settings_->setValue ("AutoLog", autoLog_);
  settings_->setValue ("ContestingOnly", contestingOnly_);
  settings_->setValue ("ZZ00", ZZ00_);
  settings_->setValue ("Log4digitGrids", log4digitGrids_);
  settings_->setValue ("DecodesFromTop", decodes_from_top_);
  settings_->setValue ("InsertBlank", insert_blank_);
  settings_->setValue ("DetailedBlank", detailed_blank_);
  settings_->setValue ("DXCCEntity", DXCC_);
  settings_->setValue ("MapShowGreyline", show_greyline_);
  settings_->setValue ("RemoteWebEnabled", remote_web_enabled_);
  settings_->setValue ("RemoteHttpPort", remote_http_port_);
  settings_->setValue ("RemoteWsBind", remote_ws_bind_);
  settings_->setValue ("RemoteUser", remote_user_);
  settings_->setValue (
    "RemoteToken",
    secure_settings::value_for_write (secure_service, QStringLiteral ("RemoteToken"), remote_token_));
  settings_->setValue ("DXClusterHost", dx_cluster_host_);
  settings_->setValue ("DXClusterPort", dx_cluster_port_);
  settings_->setValue ("AutoSpotEnabled", auto_spot_enabled_);
  settings_->setValue ("MapGridEntity", gridMap_);
  settings_->setValue ("MapGridAllEntity", gridMapAll_);
  settings_->setValue ("PrincipalPrefix", ppfx_);
  settings_->setValue ("Miles", miles_);
  settings_->setValue ("QuickCall", quick_call_);
  settings_->setValue ("MapSingleClickStartsTx", map_single_click_starts_tx_);
  settings_->setValue ("73TxDisable", disable_TX_on_73_);
  settings_->setValue ("ForceCallFirst", force_call_1st_);
  settings_->setValue ("AlternateBindings", alternate_bindings_);
  settings_->setValue ("TxWatchdog", watchdog_);
  settings_->setValue ("TuneWatchdog", tune_watchdog_);
  settings_->setValue ("TuneWatchdogTime", tune_watchdog_time_);
  settings_->setValue ("Tx2QSO", TX_messages_);
  settings_->setValue ("CATForceDTR", rig_params_.force_dtr);
  settings_->setValue ("DTR", rig_params_.dtr_high);
  settings_->setValue ("CATForceRTS", rig_params_.force_rts);
  settings_->setValue ("RTS", rig_params_.rts_high);
  settings_->setValue ("TXAudioSource", QVariant::fromValue (rig_params_.audio_source));
  settings_->setValue ("Polling", rig_params_.poll_interval);
  settings_->setValue ("SplitMode", QVariant::fromValue (rig_params_.split_mode));
  settings_->setValue ("VHFUHF", enable_VHF_features_);
  settings_->setValue ("Decode52", decode_at_52s_);
  settings_->setValue ("kHzWithoutK", kHz_without_k_);
  settings_->setValue ("TxWarningDisabled", button_coloring_disabled_);
  settings_->setValue ("WaitFeaturesEnabled", Wait_features_enabled_);
  settings_->setValue ("showDistance", showDistance_);
  settings_->setValue ("showAzimuth", showAzimuth_);
  settings_->setValue ("AlignDistanceAzimuth", align_);
  settings_->setValue ("RepeatTx", repeat_Tx_);
  settings_->setValue ("AutoAstroWindow", auto_astro_);
  settings_->setValue ("SingleDecode", single_decode_);
  settings_->setValue ("TwoPass", twoPass_);
  settings_->setValue ("DTClampCustomEnabled", dt_clamp_custom_enabled_);
  settings_->setValue ("DTClampSynced_ms", dt_clamp_synced_ms_);
  settings_->setValue ("DTClampUnsynced_ms", dt_clamp_unsynced_ms_);
  settings_->setValue ("HighDPI", highDPI_);
  settings_->setValue ("LargerTabWidget", largerTabWidget_);
  settings_->setValue ("SuperFox", bSuperFox_);
  settings_->setValue ("Individual_Contest_Name", Individual_Contest_Name_);
  settings_->setValue ("NCCC_Sprint", NCCC_Sprint_);
  settings_->setValue ("Blacklisted", Blacklisted_);
  settings_->setValue ("Whitelisted", Whitelisted_);
  settings_->setValue ("AlwaysPass", AlwaysPass_);
  settings_->setValue ("FiltersForWaitAndPounceOnly", filters_for_Wait_and_Pounce_only_);
  settings_->setValue ("FiltersForWord2", filters_for_word2_);
  settings_->setValue ("TwoDays", twoDays_);
  settings_->setValue ("SelectedActivity", SelectedActivity_);
  settings_->setValue ("SpecialOpActivity", bSpecialOp_);
  settings_->setValue ("CloudLog", bCloudLog_);
  settings_->setValue ("CloudLogApiUrl", cloudLogApiUrl_);
  settings_->setValue (
    "CloudLogApiKey",
    secure_settings::value_for_write (secure_service, QStringLiteral ("CloudLogApiKey"), cloudLogApiKey_));
  settings_->setValue ("CloudLogStationID", cloudLogStationID_);
  settings_->setValue ("x2ToneSpacing", x2ToneSpacing_);
  settings_->setValue ("x4ToneSpacing", x4ToneSpacing_);
  settings_->setValue ("OpCall", opCall_);
  settings_->setValue ("UDPServer", udp_server_name_);
  settings_->setValue ("UDPServerPort", udp_server_port_);
  settings_->setValue ("UDPListenPort", udp_listen_port_);
  settings_->setValue ("UDPInterface", QVariant::fromValue (udp_interface_names_));
  settings_->setValue ("UDPTTL", udp_TTL_);
  settings_->setValue ("N1MMServer", n1mm_server_name_);
  settings_->setValue ("N1MMServerPort", n1mm_server_port_);
  settings_->setValue ("BroadcastToN1MM", broadcast_to_n1mm_);
  settings_->setValue ("AcceptUDPRequests", accept_udp_requests_);
  settings_->setValue ("udpWindowToFront", udpWindowToFront_);
  settings_->setValue ("udpWindowRestore", udpWindowRestore_);
  settings_->setValue ("CalibrationIntercept", calibration_.intercept);
  settings_->setValue ("CalibrationSlopePPM", calibration_.slope_ppm);
  settings_->setValue ("SortAlphabetically", sortAlphabetically_);
  settings_->setValue ("HideCARD", hideCARD_);
  settings_->setValue ("AzElExtraLines", AzElExtraLines_);
  settings_->setValue ("pwrBandTxMemory", pwrBandTxMemory_);
  settings_->setValue ("pwrBandTuneMemory", pwrBandTuneMemory_);
  settings_->setValue ("Region", QVariant::fromValue (region_));
  settings_->setValue ("AutoGrid", use_dynamic_grid_);
  settings_->setValue ("highlight_DXcall", highlight_DXcall_);
  settings_->setValue ("clear_DXcall", clear_DXcall_);
  settings_->setValue ("highlight_DXgrid", highlight_DXgrid_);
  settings_->setValue ("OTPinterval", OTPinterval_);
  settings_->setValue ("OTPUrl", OTPUrl_);
  settings_->setValue (
    "OTPSeed",
    secure_settings::value_for_write (secure_service, QStringLiteral ("OTPSeed"), OTPSeed_));
  settings_->setValue ("OTPEnabled", OTPEnabled_);
  settings_->setValue ("ShowOTP", ShowOTP_);
  settings_->setValue ("clear_DXgrid", clear_DXgrid_);
  settings_->setValue ("erase_BandActivity", erase_BandActivity_);
  settings_->setValue ("set_RXtoTX", set_RXtoTX_);
  settings_->setValue ("alert_CQ", alert_CQ_);
  settings_->setValue ("alert_MyCall", alert_MyCall_);
  settings_->setValue ("alert_DXCC", alert_DXCC_);
  settings_->setValue ("alert_DXCCOB", alert_DXCCOB_);
  settings_->setValue ("alert_Grid", alert_Grid_);
  settings_->setValue ("alert_GridOB", alert_GridOB_);
  settings_->setValue ("alert_Continent", alert_Continent_);
  settings_->setValue ("alert_ContinentOB", alert_ContinentOB_);
  settings_->setValue ("alert_CQZ", alert_CQZ_);
  settings_->setValue ("alert_CQZOB", alert_CQZOB_);
  settings_->setValue ("alert_ITUZ", alert_ITUZ_);
  settings_->setValue ("alert_ITUZOB", alert_ITUZOB_);
  settings_->setValue ("alert_DXcall", alert_DXcall_);
  settings_->setValue ("alert_QSYmessage", alert_QSYmessage_);
  settings_->setValue ("alert_Enabled", alert_Enabled_);
  settings_->sync ();
}

void Configuration::impl::set_rig_invariants ()
{
  auto const& rig = ui_->rig_combo_box->currentText ();
  auto const& ptt_port = ui_->PTT_port_combo_box->currentText ();
  auto ptt_method = static_cast<TransceiverFactory::PTTMethod> (ui_->PTT_method_button_group->checkedId ());

  auto CAT_PTT_enabled = transceiver_factory_.has_CAT_PTT (rig);
  auto CAT_indirect_serial_PTT = transceiver_factory_.has_CAT_indirect_serial_PTT (rig);
  auto asynchronous_CAT = transceiver_factory_.has_asynchronous_CAT (rig);
  auto is_hw_handshake = ui_->CAT_handshake_group_box->isEnabled ()
    && TransceiverFactory::handshake_hardware == static_cast<TransceiverFactory::Handshake> (ui_->CAT_handshake_button_group->checkedId ());
  is_tci_ = ui_->rig_combo_box->currentText().startsWith("TCI Cli");
  ui_->tci_audio_check_box->setVisible(is_tci_);
  ui_->TCI_spin_box->setVisible(is_tci_);
//  ui_->refresh_push_button->setVisible(is_tci_);
  if (is_tci_ && tci_audio_) {
    find_audio_devices ();
    ui_->sound_input_channel_combo_box->setCurrentIndex (0);
    ui_->sound_output_channel_combo_box->setCurrentIndex (0);
  }
  ui_->test_CAT_push_button->setStyleSheet ({});
  ui_->test_CAT_push_button->setText("Test CAT");    //avt 2/10/26
  ui_->CAT_poll_interval_label->setEnabled (!asynchronous_CAT);
  ui_->CAT_poll_interval_spin_box->setEnabled (!asynchronous_CAT);

  auto port_type = transceiver_factory_.CAT_port_type (rig);

  bool is_serial_CAT (TransceiverFactory::Capabilities::serial == port_type);
  auto const& cat_port = ui_->CAT_port_combo_box->currentText ();

  // only enable CAT option if transceiver has CAT PTT
  ui_->PTT_CAT_radio_button->setEnabled (CAT_PTT_enabled);
  ui_->PTT_VOX_radio_button->setEnabled (!is_tci_);
  ui_->PTT_DTR_radio_button->setEnabled (!is_tci_);

  auto enable_ptt_port = TransceiverFactory::PTT_method_CAT != ptt_method && TransceiverFactory::PTT_method_VOX != ptt_method;
  ui_->PTT_port_combo_box->setEnabled (enable_ptt_port);
  ui_->PTT_port_label->setEnabled (enable_ptt_port);

  if (CAT_indirect_serial_PTT)
    {
      ui_->PTT_port_combo_box->setItemData (ui_->PTT_port_combo_box->findText ("CAT")
                                            , combo_box_item_enabled, Qt::UserRole - 1);
    }
  else
    {
      ui_->PTT_port_combo_box->setItemData (ui_->PTT_port_combo_box->findText ("CAT")
                                            , combo_box_item_disabled, Qt::UserRole - 1);
      if ("CAT" == ui_->PTT_port_combo_box->currentText () && ui_->PTT_port_combo_box->currentIndex () > 0)
        {
          ui_->PTT_port_combo_box->setCurrentIndex (ui_->PTT_port_combo_box->currentIndex () - 1);
        }
    }
  ui_->PTT_RTS_radio_button->setEnabled (!((is_serial_CAT && ptt_port == cat_port && is_hw_handshake) || is_tci_));

  if (TransceiverFactory::basic_transceiver_name_ == rig)
    {
      // makes no sense with rig as "None"
      ui_->monitor_last_used_check_box->setEnabled (false);

      ui_->CAT_control_group_box->setEnabled (false);
      ui_->test_CAT_push_button->setEnabled (false);
      ui_->test_PTT_push_button->setEnabled (TransceiverFactory::PTT_method_DTR == ptt_method
                                             || TransceiverFactory::PTT_method_RTS == ptt_method);
      ui_->TX_audio_source_group_box->setEnabled (false);
      ui_->PWR_and_SWR_check_box->setChecked (false);
      ui_->PWR_and_SWR_check_box->setEnabled (false);
      ui_->check_SWR_check_box->setChecked (false);
      ui_->check_SWR_check_box->setEnabled (false);
    }
  else
    {
      ui_->monitor_last_used_check_box->setEnabled (true);
      ui_->CAT_control_group_box->setEnabled (true);
      if(!ui_->rig_combo_box->currentText().startsWith("OmniRig") && !ui_->rig_combo_box->currentText().startsWith("DX Lab") &&
         !ui_->rig_combo_box->currentText().startsWith("Ham Radio") && !ui_->rig_combo_box->currentText().startsWith("Kenwood TS-480") &&
         !ui_->rig_combo_box->currentText().startsWith("Kenwood TS-850") &&
         !ui_->rig_combo_box->currentText().startsWith("Kenwood TS-870")) {
         ui_->PWR_and_SWR_check_box->setEnabled (true);
         
      }
      ui_->test_CAT_push_button->setEnabled (true);
      ui_->test_PTT_push_button->setEnabled (false);
      // Keep Front/Rear selection editable for any real rig.
      // Several Windows paths (Hamlib/proxy backends and some rigs with
      // incomplete capability reporting) can still make use of the saved
      // preference even when the static CAT mic/data capability probe says
      // "unsupported". Backends that truly do not support the distinction
      // simply ignore the value at runtime.
      ui_->TX_audio_source_group_box->setEnabled (true);
      if (port_type != last_port_type_)
        {
          last_port_type_ = port_type;
          switch (port_type)
            {
            case TransceiverFactory::Capabilities::serial:
              fill_port_combo_box (ui_->CAT_port_combo_box);
              ui_->CAT_port_combo_box->setCurrentText (rig_params_.serial_port);
              if (ui_->CAT_port_combo_box->currentText ().isEmpty () && ui_->CAT_port_combo_box->count ())
                {
                  ui_->CAT_port_combo_box->setCurrentText (ui_->CAT_port_combo_box->itemText (0));
                }
              ui_->CAT_port_label->setText (tr ("Serial Port:"));
              ui_->CAT_port_combo_box->setToolTip (tr ("Serial port used for CAT control"));
              ui_->CAT_port_combo_box->setEnabled (true);
              break;

            case TransceiverFactory::Capabilities::tci:
              ui_->CAT_port_combo_box->clear ();
              ui_->CAT_port_combo_box->setCurrentText (rig_params_.tci_port);
              ui_->CAT_port_label->setText (tr ("TCI Server:"));
              ui_->CAT_port_combo_box->setToolTip (tr ("Optional hostname and port of TCI service.\n"
                                                     "Leave blank for a sensible default on this machine.\n"
                                                     "Formats:\n"
                                                     "\thostname:port\n"
                                                     "\tIPv4-address:port\n"
                                                     "\t[IPv6-address]:port"));
              ui_->CAT_port_combo_box->setEnabled (true);
              break;

            case TransceiverFactory::Capabilities::network:
              ui_->CAT_port_combo_box->clear ();
              ui_->CAT_port_combo_box->setCurrentText (rig_params_.network_port);
              ui_->CAT_port_label->setText (tr ("Network Server:"));
              ui_->CAT_port_combo_box->setToolTip (tr ("Optional hostname and port of network service.\n"
                                                       "Leave blank for a sensible default on this machine.\n"
                                                       "Formats:\n"
                                                       "\thostname:port\n"
                                                       "\tIPv4-address:port\n"
                                                       "\t[IPv6-address]:port"));
              ui_->CAT_port_combo_box->setEnabled (true);
              break;

            case TransceiverFactory::Capabilities::usb:
              ui_->CAT_port_combo_box->clear ();
              ui_->CAT_port_combo_box->setCurrentText (rig_params_.usb_port);
              ui_->CAT_port_label->setText (tr ("USB Device:"));
              ui_->CAT_port_combo_box->setToolTip (tr ("Optional device identification.\n"
                                                       "Leave blank for a sensible default for the rig.\n"
                                                       "Format:\n"
                                                       "\t[VID[:PID[:VENDOR[:PRODUCT]]]]"));
              ui_->CAT_port_combo_box->setEnabled (true);
              break;

            default:
              ui_->CAT_port_combo_box->clear ();
              ui_->CAT_port_combo_box->setEnabled (false);
              break;
            }
        }
      ui_->CAT_serial_port_parameters_group_box->setEnabled (is_serial_CAT);
      ui_->force_DTR_combo_box->setEnabled (is_serial_CAT
                                            && (cat_port != ptt_port
                                                || !ui_->PTT_DTR_radio_button->isEnabled ()
                                                || !ui_->PTT_DTR_radio_button->isChecked ()));
      ui_->force_RTS_combo_box->setEnabled (is_serial_CAT
                                            && !is_hw_handshake
                                            && (cat_port != ptt_port
                                                || !ui_->PTT_RTS_radio_button->isEnabled ()
                                                || !ui_->PTT_RTS_radio_button->isChecked ()));
    }
  ui_->mode_group_box->setEnabled (WSJT_RIG_NONE_CAN_SPLIT
                                   || TransceiverFactory::basic_transceiver_name_ != rig);
  ui_->split_operation_group_box->setEnabled (WSJT_RIG_NONE_CAN_SPLIT
                                              || TransceiverFactory::basic_transceiver_name_ != rig);
}

bool Configuration::impl::validate ()
{
  if (ui_->sound_input_combo_box->currentIndex () < 0
      && next_audio_input_device_.isNull ())
    {
      find_tab (ui_->sound_input_combo_box);
      MessageBox::critical_message (this, tr ("Invalid audio input device"));
      return false;
    }

  if (ui_->sound_input_channel_combo_box->currentIndex () < 0
      && next_audio_input_device_.isNull ())
    {
      find_tab (ui_->sound_input_combo_box);
      MessageBox::critical_message (this, tr ("Invalid audio input device"));
      return false;
    }

  if (ui_->sound_output_combo_box->currentIndex () < 0
      && next_audio_output_device_.isNull ())
    {
      find_tab (ui_->sound_output_combo_box);
      MessageBox::information_message (this, tr ("Invalid audio output device"));
      // don't reject as we can work without an audio output
    }

  auto * checked_ptt_button = ui_->PTT_method_button_group->checkedButton ();
  if (!checked_ptt_button || !checked_ptt_button->isEnabled ())
    {
      make_rig_message (tr ("Invalid PTT method"))->showNonModal ();
      return false;
    }

  auto ptt_method = static_cast<TransceiverFactory::PTTMethod> (ui_->PTT_method_button_group->checkedId ());
  auto ptt_port = ui_->PTT_port_combo_box->currentText ();
  if ((TransceiverFactory::PTT_method_DTR == ptt_method || TransceiverFactory::PTT_method_RTS == ptt_method)
      && (ptt_port.isEmpty ()
          || combo_box_item_disabled == ui_->PTT_port_combo_box->itemData (ui_->PTT_port_combo_box->findText (ptt_port), Qt::UserRole - 1)))
    {
      make_rig_message (tr ("Invalid PTT port"))->showNonModal ();
      return false;
    }

  if (ui_->rbField_Day->isEnabled () && ui_->rbField_Day->isChecked () &&
      !ui_->Field_Day_Exchange->hasAcceptableInput ())
    {
      find_tab (ui_->Field_Day_Exchange);
      MessageBox::critical_message (this, tr ("Invalid Contest Exchange")
                                    , tr ("You must input a valid ARRL Field Day exchange"));
      return false;
    }

  if (ui_->rbRTTY_Roundup->isEnabled () && ui_->rbRTTY_Roundup->isChecked () &&
      !ui_->RTTY_Exchange->hasAcceptableInput ())
    {
      find_tab (ui_->RTTY_Exchange);
      MessageBox::critical_message (this, tr ("Invalid Contest Exchange")
                                    , tr ("You must input a valid ARRL RTTY Roundup exchange"));
      return false;
    }

  if (dns_lookup_id_ > -1)
    {
      MessageBox::information_message (this, tr ("Pending DNS lookup, please try again later"));
      return false;
    }

  return true;
}

int Configuration::impl::exec ()
{
  // macros can be modified in the main window
  next_macros_.setStringList (macros_.stringList ());

  have_rig_ = rig_active_;	// record that we started with a rig open
  saved_rig_params_ = rig_params_; // used to detect changes that
                                   // require the Transceiver to be
                                   // re-opened
  rig_changed_ = false;

  initialize_models ();

  auto resolveScreen = [this] () -> QScreen *
    {
      QScreen * screen = this->windowHandle () ? this->windowHandle ()->screen () : nullptr;
      if (!screen)
        {
          screen = QGuiApplication::screenAt (QCursor::pos ());
        }
      if (!screen)
        {
          screen = QGuiApplication::primaryScreen ();
        }
      return screen;
    };

  QScreen * screen = resolveScreen ();
  if (screen) {
    QRect const available = screen->availableGeometry ();
    int const maxWidth = qMax (600, available.width () - 40);
    int const maxHeight = qMax (420, available.height () - 40);

    // On some desktop/font setups, tab contents exceed screen height.
    // Wrap each tab page into a scroll area so the OK button always stays reachable.
    // Do this cross-platform because the extended General tab can overflow on macOS
    // as well, especially after adding remote dashboard, AutoSpot, and RTTY sections.
    if (ui_->configuration_tabs
        && !ui_->configuration_tabs->property ("ft2_scroll_wrapped").toBool ())
      {
        int const currentTab = ui_->configuration_tabs->currentIndex ();
        int const count = ui_->configuration_tabs->count ();
        for (int i = 0; i < count; ++i)
          {
            QWidget * page = ui_->configuration_tabs->widget (i);
            if (!page || qobject_cast<QScrollArea *> (page))
              {
                continue;
              }

            auto const text = ui_->configuration_tabs->tabText (i);
            auto const icon = ui_->configuration_tabs->tabIcon (i);
            auto const toolTip = ui_->configuration_tabs->tabToolTip (i);
            auto const whatsThis = ui_->configuration_tabs->tabWhatsThis (i);

            ui_->configuration_tabs->removeTab (i);

            if (auto * pageLayout = page->layout ())
              {
                pageLayout->setSizeConstraint (QLayout::SetNoConstraint);
              }
            page->setMinimumSize (0, 0);
            page->setSizePolicy (QSizePolicy::Preferred, QSizePolicy::Preferred);

            auto * scroll = new QScrollArea {ui_->configuration_tabs};
            scroll->setObjectName (page->objectName () + QStringLiteral ("_scroll"));
            scroll->setWidgetResizable (true);
            scroll->setFrameShape (QFrame::NoFrame);
            scroll->setHorizontalScrollBarPolicy (Qt::ScrollBarAsNeeded);
            scroll->setVerticalScrollBarPolicy (Qt::ScrollBarAsNeeded);
            scroll->setSizePolicy (QSizePolicy::Expanding, QSizePolicy::Expanding);
            scroll->setMinimumSize (0, 0);
            page->setParent (scroll);
            scroll->setWidget (page);

            ui_->configuration_tabs->insertTab (i, scroll, icon, text);
            ui_->configuration_tabs->setTabToolTip (i, toolTip);
            ui_->configuration_tabs->setTabWhatsThis (i, whatsThis);
          }

        ui_->configuration_tabs->setProperty ("ft2_scroll_wrapped", true);
        if (ui_->configuration_tabs->count () > 0)
          {
            ui_->configuration_tabs->setCurrentIndex (qBound (0, currentTab, ui_->configuration_tabs->count () - 1));
          }
      }

    if (ui_->configuration_tabs)
      {
        ui_->configuration_tabs->setSizePolicy (QSizePolicy::Expanding, QSizePolicy::Expanding);
        ui_->configuration_tabs->setMinimumSize (0, 0);
      }
    if (auto * rootLayout = layout ())
      {
        rootLayout->setSizeConstraint (QLayout::SetNoConstraint);
      }

    if (auto * rootVBox = qobject_cast<QVBoxLayout *> (layout ()))
      {
        rootVBox->setStretch (0, 1); // tabs take remaining space
        rootVBox->setStretch (1, 0); // keep OK/Cancel visible at bottom
      }

    // Preserve the user's resized dialog size across closes/relaunches.
    // adjustSize() gives us the minimum layout-driven size, but must not
    // shrink a geometry restored from settings.
    QSize const restoredOrCurrentSize = size ();
    adjustSize ();
    QSize const minimumLayoutSize = size ();
    QSize const targetSize {
      qMax (restoredOrCurrentSize.width (), minimumLayoutSize.width ()),
      qMax (restoredOrCurrentSize.height (), minimumLayoutSize.height ())
    };
    QSize const clamped = targetSize.boundedTo (QSize {maxWidth, maxHeight});
    resize (clamped);

    int x = geometry ().x ();
    int y = geometry ().y ();
    if (x < available.left ()) x = available.left ();
    if (y < available.top ()) y = available.top ();
    if (x + width () > available.right ()) x = available.right () - width () + 1;
    if (y + height () > available.bottom ()) y = available.bottom () - height () + 1;
    move (x, y);
  }

  return QDialog::exec();
}

TransceiverFactory::ParameterPack Configuration::impl::gather_rig_data ()
{
  TransceiverFactory::ParameterPack result;
  result.rig_name = ui_->rig_combo_box->currentText ();

  switch (transceiver_factory_.CAT_port_type (result.rig_name))
    {
    case TransceiverFactory::Capabilities::tci:
      result.tci_port = ui_->CAT_port_combo_box->currentText ();
      result.network_port = rig_params_.network_port;
      result.usb_port = rig_params_.usb_port;
      result.serial_port = rig_params_.serial_port;
      break;

    case TransceiverFactory::Capabilities::network:
      result.network_port = ui_->CAT_port_combo_box->currentText ();
      result.tci_port = rig_params_.tci_port;
      result.usb_port = rig_params_.usb_port;
      result.serial_port = rig_params_.serial_port;
      break;

    case TransceiverFactory::Capabilities::usb:
      result.usb_port = ui_->CAT_port_combo_box->currentText ();
      result.tci_port = rig_params_.tci_port;
      result.network_port = rig_params_.network_port;
      result.serial_port = rig_params_.serial_port;
      break;

    default:
      result.serial_port = ui_->CAT_port_combo_box->currentText ();
      result.tci_port = rig_params_.tci_port;
      result.network_port = rig_params_.network_port;
      result.usb_port = rig_params_.usb_port;
      break;
    }

  result.baud = ui_->CAT_serial_baud_combo_box->currentText ().toInt ();
  result.data_bits = static_cast<TransceiverFactory::DataBits> (ui_->CAT_data_bits_button_group->checkedId ());
  result.stop_bits = static_cast<TransceiverFactory::StopBits> (ui_->CAT_stop_bits_button_group->checkedId ());
  result.handshake = static_cast<TransceiverFactory::Handshake> (ui_->CAT_handshake_button_group->checkedId ());
  result.force_dtr = ui_->force_DTR_combo_box->isEnabled () && ui_->force_DTR_combo_box->currentIndex () > 0;
  result.dtr_high = ui_->force_DTR_combo_box->isEnabled () && 1 == ui_->force_DTR_combo_box->currentIndex ();
  result.force_rts = ui_->force_RTS_combo_box->isEnabled () && ui_->force_RTS_combo_box->currentIndex () > 0;
  result.rts_high = ui_->force_RTS_combo_box->isEnabled () && 1 == ui_->force_RTS_combo_box->currentIndex ();
  bool const pwr_and_swr = ui_->PWR_and_SWR_check_box->isChecked () or isExternalCtrlMode_;
  result.poll_interval = pwr_and_swr ? 1 : ui_->CAT_poll_interval_spin_box->value ();
  if (pwr_and_swr) result.poll_interval |= do__pwr;  //avt 1/25/26
  if (is_tci_ && ui_->tci_audio_check_box->isChecked ()) result.poll_interval |= tci__audio;
  result.ptt_type = static_cast<TransceiverFactory::PTTMethod> (ui_->PTT_method_button_group->checkedId ());
  result.ptt_port = ui_->PTT_port_combo_box->currentText ();
  auto tx_audio_source_id = ui_->TX_audio_source_button_group->checkedId ();
  if (tx_audio_source_id < 0)
    {
      tx_audio_source_id = static_cast<int> (rig_params_.audio_source);
    }
  result.audio_source = static_cast<TransceiverFactory::TXAudioSource> (tx_audio_source_id);
  result.split_mode = static_cast<TransceiverFactory::SplitMode> (ui_->split_mode_button_group->checkedId ());
  return result;
}

void Configuration::impl::accept ()
{
  // Called when OK button is clicked.
  dismiss_rig_message ();
  if (!validate ())
    {
      return;			// not accepting
    }

  // extract all rig related configuration parameters into temporary
  // structure for checking if the rig needs re-opening without
  // actually updating our live state
  auto temp_rig_params = gather_rig_data ();

  // open_rig() uses values from models so we use it to validate the
  // Transceiver settings before agreeing to accept the configuration.
  //
  // Storico: il fallimento veniva trattato come rifiuto totale di accept(),
  // facendo perdere TUTTE le modifiche del dialog (audio, font, e gli stessi
  // parametri CAT appena editati). Sintomo riportato da IW4BFF: "non
  // memorizza porta COM / baud rate". In pratica l'utente apriva Settings
  // con la radio spenta, modificava i parametri, premeva OK → il rig si
  // rifiutava di aprirsi e TUTTE le modifiche venivano scartate.
  //
  // Nuovo comportamento: se l'apertura rig fallisce, chiediamo all'utente
  // se vuole comunque salvare le impostazioni. Rispondere Sì permette di
  // preparare la configurazione a radio spenta e riconnettersi in seguito.
  QString open_error;
  if (temp_rig_params != rig_params_ && !open_rig (false, &open_error))
    {
      auto * question = make_rig_message (
          tr ("Rig connection failed"),
          tr ("The transceiver could not be opened with the selected "
              "settings.\n\nSave the configuration anyway? You can "
              "reconnect later from the main window."), true);
      question->setDetailedText (open_error);
      question->setDefaultButton (MessageBox::No);
      connect (question, &QDialog::finished, this, [this, question, temp_rig_params] (int result) {
        // A retry, a new prompt or closing Settings invalidates this decision.
        if (rig_message_ != question || result != MessageBox::Yes || !isVisible ()
            || rig_active_ || gather_rig_data () != temp_rig_params || !validate ()) return;
        // Validation may have shown another dialog and dispatched events.
        if (rig_message_ != question || !isVisible () || rig_active_
            || gather_rig_data () != temp_rig_params) return;
        rig_message_.clear ();
        finish_accept (temp_rig_params, true);
      });
      question->showNonModal ();
      return;
    }
  finish_accept (temp_rig_params, false);
}

void Configuration::impl::finish_accept (TransceiverFactory::ParameterPack const& temp_rig_params,
                                          bool rig_open_failed)
{
  QDialog::accept();            // do this before accessing custom
                                // models so that any changes in
                                // delegates in views get flushed to
                                // the underlying models before we
                                // access them

  // Skip sync_transceiver se il rig non è aperto: inviare comandi a un
  // Transceiver inattivo genera solo warning/rumore nel log.
  if (!rig_open_failed)
    {
      sync_transceiver (true);	// force an update
      // Flush queued signals so the rig state is synchronized before
      // the caller acts on the new configuration values.
      QApplication::processEvents (QEventLoop::ExcludeUserInputEvents, 500);
    }

  //
  // from here on we are bound to accept the new configuration
  // parameters so extract values from models and make them live
  //

  if (next_font_ != font_)
    {
      font_ = next_font_;
      Q_EMIT self_->text_font_changed (font_);
    }

  if (next_decoded_text_font_ != decoded_text_font_)
    {
      decoded_text_font_ = next_decoded_text_font_;
      next_decode_highlighing_model_.set_font (decoded_text_font_);
      ui_->highlighting_list_view->reset ();
      Q_EMIT self_->decoded_text_font_changed (decoded_text_font_);
    }

  rig_params_ = temp_rig_params; // now we can go live with the rig
                                 // related configuration parameters
  rig_is_dummy_ = TransceiverFactory::basic_transceiver_name_ == rig_params_.rig_name;
  is_tci_ = rig_params_.rig_name.startsWith("TCI Cli");
  // Check to see whether SoundInThread must be restarted,
  // and save user parameters.
  {
    auto const& selected_device = ui_->sound_input_combo_box->currentData ().value<audio_info_type> ().first;
    if (selected_device != next_audio_input_device_)
      {
        next_audio_input_device_ = selected_device;
      }
  }

  {
    auto const& selected_device = ui_->sound_output_combo_box->currentData ().value<audio_info_type> ().first;
    if (selected_device != next_audio_output_device_)
      {
        next_audio_output_device_ = selected_device;
      }
  }

  if (next_audio_input_channel_ != static_cast<AudioDevice::Channel> (ui_->sound_input_channel_combo_box->currentIndex ()))
    {
      next_audio_input_channel_ = static_cast<AudioDevice::Channel> (ui_->sound_input_channel_combo_box->currentIndex ());
    }
  Q_ASSERT (next_audio_input_channel_ <= AudioDevice::Both);

  if (next_audio_output_channel_ != static_cast<AudioDevice::Channel> (ui_->sound_output_channel_combo_box->currentIndex ()))
    {
      next_audio_output_channel_ = static_cast<AudioDevice::Channel> (ui_->sound_output_channel_combo_box->currentIndex ());
    }
  Q_ASSERT (next_audio_output_channel_ <= AudioDevice::Both);

  if (audio_input_device_ != next_audio_input_device_ || next_audio_input_device_.isNull ())
    {
      audio_input_device_ = next_audio_input_device_;
      restart_sound_input_device_ = true;
    }
  if (audio_input_channel_ != next_audio_input_channel_)
    {
      audio_input_channel_ = next_audio_input_channel_;
      restart_sound_input_device_ = true;
    }
  if (audio_output_device_ != next_audio_output_device_ || next_audio_output_device_.isNull ())
    {
      audio_output_device_ = next_audio_output_device_;
      restart_sound_output_device_ = true;
    }
  if (audio_output_channel_ != next_audio_output_channel_)
    {
      audio_output_channel_ = next_audio_output_channel_;
      restart_sound_output_device_ = true;
    }
  // qDebug () << "Configure::accept: audio i/p:" << audio_input_device_.deviceName ()
  //           << "chan:" << audio_input_channel_
  //           << "o/p:" << audio_output_device_.deviceName ()
  //           << "chan:" << audio_output_channel_
  //           << "reset i/p:" << restart_sound_input_device_
  //           << "reset o/p:" << restart_sound_output_device_;

  auto const old_remote_web_enabled = remote_web_enabled_;
  auto const old_remote_http_port = remote_http_port_;
  auto const old_remote_ws_bind = remote_ws_bind_;
  auto const old_remote_user = remote_user_;
  auto const old_remote_token = remote_token_;

  my_callsign_ = ui_->callsign_line_edit->text ().trimmed ().toUpper ();
  if (my_callsign_.isEmpty ())
    {
      MessageBox::warning_message (this, tr ("Callsign is empty"),
                                   tr ("Please enter your callsign before saving."));
    }
  my_grid_ = ui_->grid_line_edit->text ();
  FD_exchange_= ui_->Field_Day_Exchange->text ().toUpper ();
  RTTY_exchange_= ui_->RTTY_Exchange->text ().toUpper ();
  Contest_Name_= ui_->Contest_Name->text ().toUpper ();
  Blacklist1_= ui_->Blacklist1->text ().toUpper ();
  Blacklist2_= ui_->Blacklist2->text ().toUpper ();
  Blacklist3_= ui_->Blacklist3->text ().toUpper ();
  Blacklist4_= ui_->Blacklist4->text ().toUpper ();
  Blacklist5_= ui_->Blacklist5->text ().toUpper ();
  Blacklist6_= ui_->Blacklist6->text ().toUpper ();
  Blacklist7_= ui_->Blacklist7->text ().toUpper ();
  Blacklist8_= ui_->Blacklist8->text ().toUpper ();
  Blacklist9_= ui_->Blacklist9->text ().toUpper ();
  Blacklist10_= ui_->Blacklist10->text ().toUpper ();
  Blacklist11_= ui_->Blacklist11->text ().toUpper ();
  Blacklist12_= ui_->Blacklist12->text ().toUpper ();
  Whitelist1_= ui_->Whitelist1->text ().toUpper ();
  Whitelist2_= ui_->Whitelist2->text ().toUpper ();
  Whitelist3_= ui_->Whitelist3->text ().toUpper ();
  Whitelist4_= ui_->Whitelist4->text ().toUpper ();
  Whitelist5_= ui_->Whitelist5->text ().toUpper ();
  Whitelist6_= ui_->Whitelist6->text ().toUpper ();
  Whitelist7_= ui_->Whitelist7->text ().toUpper ();
  Whitelist8_= ui_->Whitelist8->text ().toUpper ();
  Whitelist9_= ui_->Whitelist9->text ().toUpper ();
  Whitelist10_= ui_->Whitelist10->text ().toUpper ();
  Whitelist11_= ui_->Whitelist11->text ().toUpper ();
  Whitelist12_= ui_->Whitelist12->text ().toUpper ();
  Pass1_= ui_->Pass1->text ().toUpper ();
  Pass2_= ui_->Pass2->text ().toUpper ();
  Pass3_= ui_->Pass3->text ().toUpper ();
  Pass4_= ui_->Pass4->text ().toUpper ();
  Pass5_= ui_->Pass5->text ().toUpper ();
  Pass6_= ui_->Pass6->text ().toUpper ();
  Pass7_= ui_->Pass7->text ().toUpper ();
  Pass8_= ui_->Pass8->text ().toUpper ();
  Pass9_= ui_->Pass9->text ().toUpper ();
  Pass10_= ui_->Pass10->text ().toUpper ();
  Pass11_= ui_->Pass11->text ().toUpper ();
  Pass12_= ui_->Pass12->text ().toUpper ();
  Territory1_= ui_->Territory1->text ();
  Territory2_= ui_->Territory2->text ();
  Territory3_= ui_->Territory3->text ();
  Territory4_= ui_->Territory4->text ();
  highlight_orange_callsigns_= ui_-> highlight_orange_callsigns->text ().toUpper ();
  highlight_blue_callsigns_= ui_-> highlight_blue_callsigns->text ().toUpper ();
  PWR_and_SWR_ = ui_->PWR_and_SWR_check_box->isChecked ();
  check_SWR_ = ui_->check_SWR_check_box->isChecked ();

  spot_to_psk_reporter_ = ui_->psk_reporter_check_box->isChecked ();
  psk_reporter_tcpip_ = ui_->psk_reporter_tcpip_check_box->isChecked ();
  id_interval_ = ui_->CW_id_interval_spin_box->value ();
  align_steps_ = ui_->align_spin_box->value ();
  align_steps2_ = ui_->align_spin_box2->value ();
  ntrials_ = ui_->sbNtrials->value ();
  volume_ = ui_->TCI_spin_box->value ();
  txDelay_ = ui_->sbTxDelay->value ();
  aggressive_ = ui_->sbAggressive->value ();
  degrade_ = ui_->sbDegrade->value ();
  RxBandwidth_ = ui_->sbBandwidth->value ();
  tci_audio_ = ui_->tci_audio_check_box->isChecked ();
  id_after_73_ = ui_->CW_id_after_73_check_box->isChecked ();
  tx_QSY_allowed_ = ui_->tx_QSY_check_box->isChecked ();
  progressBar_red_ = ui_->progress_bar_check_box->isChecked ();
  monitor_off_at_startup_ = false;
  if (ui_->monitor_off_check_box)
    ui_->monitor_off_check_box->setChecked (false);
  monitor_last_used_ = ui_->monitor_last_used_check_box->isChecked ();
  type_2_msg_gen_ = static_cast<Type2MsgGen> (ui_->type_2_msg_gen_combo_box->currentIndex ());
  log_as_RTTY_ = ui_->log_as_RTTY_check_box->isChecked ();
  if (rtty_baud_rate_spin_box_)
    {
      rtty_baud_rate_ = qBound (10.0, rtty_baud_rate_spin_box_->value (), 300.0);
    }
  if (rtty_mark_tone_spin_box_)
    {
      rtty_mark_tone_ = qBound (100, rtty_mark_tone_spin_box_->value (), 5000);
    }
  if (rtty_shift_spin_box_)
    {
      rtty_shift_ = qBound (10, rtty_shift_spin_box_->value (), 3000);
    }
  if (rtty_reverse_check_box_)
    {
      rtty_reverse_ = rtty_reverse_check_box_->isChecked ();
    }
  if (rtty_stop_bits_combo_box_)
    {
      rtty_stop_bits_ = rtty_stop_bits_combo_box_->currentData ().toDouble ();
      if (rtty_stop_bits_ != 1.0 && rtty_stop_bits_ != 1.5 && rtty_stop_bits_ != 2.0)
        {
          rtty_stop_bits_ = 2.0;
        }
    }
  if (rtty_macro_cq_line_edit_)
    {
      rtty_macro_cq_ = rtty_macro_cq_line_edit_->text ().trimmed ();
      if (rtty_macro_cq_.isEmpty ())
        {
          rtty_macro_cq_ = QStringLiteral ("CQ CQ CQ DE <MYCALL> <MYCALL> K");
        }
    }
  if (rtty_macro_73_line_edit_)
    {
      rtty_macro_73_ = rtty_macro_73_line_edit_->text ().trimmed ();
      if (rtty_macro_73_.isEmpty ())
        {
          rtty_macro_73_ = QStringLiteral ("TU 73 SK");
        }
    }
  report_in_comments_ = ui_->report_in_comments_check_box->isChecked ();
  specOp_in_comments_ = ui_->specOp_in_comments_check_box->isChecked ();
  prompt_to_log_ = ui_->prompt_to_log_check_box->isChecked ();
  lotw_pwd_ = ui_->lotwEntry->text ();      //avt 9/23/25
  nonQsl_ = ui_->nonqsl_check_box->isChecked ();      //avt 9/23/25
  autoLog_ = ui_->cbAutoLog->isChecked();
  contestingOnly_ = ui_->cbContestingOnly->isChecked();
  ZZ00_ = ui_->cbZZ00->isChecked ();
  log4digitGrids_ = ui_->cbLog4digitGrids->isChecked();
  decodes_from_top_ = ui_->decodes_from_top_check_box->isChecked ();
  insert_blank_ = ui_->insert_blank_check_box->isChecked ();
  detailed_blank_ = ui_->cb_detailed_blank_line->isChecked ();
  DXCC_ = ui_->DXCC_check_box->isChecked ();
  show_greyline_ = ui_->show_greyline_check_box->isChecked ();
  if (remote_web_enable_check_box_)
    {
      remote_web_enabled_ = remote_web_enable_check_box_->isChecked ();
    }
  if (remote_http_port_spin_box_)
    {
      remote_http_port_ = static_cast<quint16> (qBound (1025, remote_http_port_spin_box_->value (), 65535));
    }
  if (remote_ws_bind_line_edit_)
    {
      remote_ws_bind_ = remote_ws_bind_line_edit_->text ().trimmed ();
      if (remote_ws_bind_.isEmpty ())
        {
          remote_ws_bind_ = QStringLiteral ("0.0.0.0");
        }
    }
  if (remote_user_line_edit_)
    {
      remote_user_ = remote_user_line_edit_->text ().trimmed ();
      if (remote_user_.isEmpty ())
        {
          remote_user_ = QStringLiteral ("admin");
        }
    }
  if (remote_token_line_edit_)
    {
      remote_token_ = remote_token_line_edit_->text ();
    }
  if (dx_cluster_host_line_edit_)
    {
      dx_cluster_host_ = dx_cluster_host_line_edit_->text ().trimmed ();
      if (dx_cluster_host_.isEmpty ())
        {
          dx_cluster_host_ = QStringLiteral ("iq8do.aricaserta.it");
        }
    }
  if (dx_cluster_port_spin_box_)
    {
      dx_cluster_port_ = static_cast<quint16> (qBound (1, dx_cluster_port_spin_box_->value (), 65535));
    }
  if (auto_spot_check_box_)
    {
      auto_spot_enabled_ = auto_spot_check_box_->isChecked ();
    }
  gridMap_= ui_->Map_Grid_to_State->isChecked ();
  gridMapAll_ = ui_->Map_All_Messages->isChecked();
  ppfx_ = ui_->ppfx_check_box->isChecked ();
  miles_ = ui_->miles_check_box->isChecked ();
  quick_call_ = ui_->quick_call_check_box->isChecked ();
  map_single_click_starts_tx_ = ui_->map_single_click_starts_tx_check_box->isChecked ();
  disable_TX_on_73_ = ui_->disable_TX_on_73_check_box->isChecked ();
  force_call_1st_ = ui_->force_call_1st_check_box->isChecked ();
  alternate_bindings_ = ui_->alternate_bindings_check_box->isChecked ();
  watchdog_ = ui_->tx_watchdog_spin_box->value ();
  tune_watchdog_ = ui_->tune_watchdog_check_box->isChecked ();
  tune_watchdog_time_ = ui_->tune_watchdog_spin_box->value ();
  TX_messages_ = ui_->TX_messages_check_box->isChecked ();
  data_mode_ = static_cast<DataMode> (ui_->TX_mode_button_group->checkedId ());
  bLowSidelobes_ = ui_->rbLowSidelobes->isChecked();
  save_directory_.setPath (ui_->save_path_display_label->text ());
  azel_directory_.setPath (ui_->azel_path_display_label->text ());
  enable_VHF_features_ = ui_->enable_VHF_features_check_box->isChecked ();
  decode_at_52s_ = ui_->decode_at_52s_check_box->isChecked ();
  kHz_without_k_ = ui_->kHz_without_k_check_box->isChecked ();
  button_coloring_disabled_ = ui_->disable_button_coloring_check_box->isChecked ();
  Wait_features_enabled_ = ui_->enable_Wait_features_check_box->isChecked ();
  showDistance_ = ui_->cb_showDistance->isChecked();
  showAzimuth_ = ui_->cb_showAzimuth->isChecked();
  align_ = ui_->cb_Align->isChecked();
  repeat_Tx_ = ui_->repeat_Tx_check_box->isChecked ();
  auto_astro_ = ui_->auto_astro_check_box->isChecked ();
  single_decode_ = ui_->single_decode_check_box->isChecked ();
  twoPass_ = ui_->cbTwoPass->isChecked ();
  dt_clamp_custom_enabled_ = ui_->groupBox_dt_clamp_top->isChecked ();
  dt_clamp_synced_ms_ = ui_->sbDtClampSyncedAdv->value ();
  dt_clamp_unsynced_ms_ = ui_->sbDtClampUnsyncedAdv->value ();
  if (dt_clamp_unsynced_ms_ < dt_clamp_synced_ms_) {
    dt_clamp_unsynced_ms_ = dt_clamp_synced_ms_;
  }
  highDPI_ = ui_->cbHighDPI->isChecked ();
  largerTabWidget_ = ui_->cbLargerTabWidget->isChecked ();
  bSuperFox_ = ui_->cbSuperFox->isChecked ();
  Individual_Contest_Name_ = ui_->cbContestName->isChecked ();
  NCCC_Sprint_ = ui_->cb_NCCC_Sprint->isChecked ();
  Blacklisted_ = ui_->cbBlacklist->isChecked ();
  Whitelisted_ = ui_->cbWhitelist->isChecked ();
  AlwaysPass_ = ui_->cbPass->isChecked ();
  filters_for_Wait_and_Pounce_only_ = ui_->cb_filters_for_Wait_and_Pounce_only->isChecked ();
  filters_for_word2_ = ui_->cb_filters_for_word2->isChecked ();
  twoDays_ = ui_->cb_twoDays->isChecked ();
  bSpecialOp_ = ui_->gbSpecialOpActivity->isChecked ();
  bCloudLog_ = ui_->gbCloudlog->isChecked ();
  cloudLogApiUrl_ = ui_->leCloudlogApiUrl->text ();
  cloudLogApiKey_ = ui_->leCloudlogApiKey->text ();
  cloudLogStationID_ = ui_->sbCloudlogStationID->value ();
  SelectedActivity_ = ui_->special_op_activity_button_group->checkedId();
  x2ToneSpacing_ = ui_->cbx2ToneSpacing->isChecked ();
  x4ToneSpacing_ = ui_->cbx4ToneSpacing->isChecked ();
  calibration_.intercept = ui_->calibration_intercept_spin_box->value ();
  calibration_.slope_ppm = ui_->calibration_slope_ppm_spin_box->value ();
  sortAlphabetically_ = ui_->cbSortAlphabetically->isChecked ();
  hideCARD_ = ui_->cbHideCARD->isChecked ();
  AzElExtraLines_ = ui_->checkBoxAzElExtraLines->isChecked ();
  pwrBandTxMemory_ = ui_->checkBoxPwrBandTxMemory->isChecked ();
  pwrBandTuneMemory_ = ui_->checkBoxPwrBandTuneMemory->isChecked ();
  opCall_=ui_->opCallEntry->text();
  OTPinterval_=ui_->sbOTPinterval->value();
  OTPSeed_=ui_->OTPSeed->text();
  OTPUrl_=ui_->OTPUrl->text();
  OTPEnabled_=ui_->cbOTP->isChecked();
  ShowOTP_=ui_->cbShowOTP->isChecked();

  auto new_server = ui_->udp_server_line_edit->text ().trimmed ();
  auto new_interfaces = get_selected_network_interfaces (ui_->udp_interfaces_combo_box);
  if (new_server != udp_server_name_ || new_interfaces != udp_interface_names_)
    {
      udp_server_name_ = new_server;
      udp_interface_names_ = new_interfaces;
      Q_EMIT self_->udp_server_changed (udp_server_name_, udp_interface_names_);
    }

  auto new_port = ui_->udp_server_port_spin_box->value ();
  if (new_port != udp_server_port_)
    {
      udp_server_port_ = new_port;
      Q_EMIT self_->udp_server_port_changed (udp_server_port_);
    }

  auto new_TTL = ui_->udp_TTL_spin_box->value ();
  if (new_TTL != udp_TTL_)
    {
      udp_TTL_ = new_TTL;
      Q_EMIT self_->udp_TTL_changed (udp_TTL_);
    }

  auto new_listen_port = static_cast<port_type> (ui_->udp_listen_port_spin_box->value ());
  if (new_listen_port != udp_listen_port_)
    {
      udp_listen_port_ = new_listen_port;
      Q_EMIT self_->udp_listen_port_changed (udp_listen_port_);
    }

  if (ui_->accept_udp_requests_check_box->isChecked () != accept_udp_requests_)
    {
      accept_udp_requests_ = ui_->accept_udp_requests_check_box->isChecked ();
      Q_EMIT self_->accept_udp_requests_changed (accept_udp_requests_);
    }

  n1mm_server_name_ = ui_->n1mm_server_name_line_edit->text ();
  n1mm_server_port_ = ui_->n1mm_server_port_spin_box->value ();
  broadcast_to_n1mm_ = ui_->enable_n1mm_broadcast_check_box->isChecked ();

  udpWindowToFront_ = ui_->udpWindowToFront->isChecked ();
  udpWindowRestore_ = ui_->udpWindowRestore->isChecked ();

  if (macros_.stringList () != next_macros_.stringList ())
    {
      macros_.setStringList (next_macros_.stringList ());
    }

  region_ = IARURegions::value (ui_->region_combo_box->currentText ());

  if (frequencies_.frequency_list () != next_frequencies_.frequency_list ())
    {
      frequencies_.frequency_list (next_frequencies_.frequency_list ());
      frequencies_.sort (FrequencyList_v2_101::frequency_column);
    }

  if (stations_.station_list () != next_stations_.station_list ())
    {
      stations_.station_list (next_stations_.station_list ());
      stations_.sort (StationList::band_column);
    }

  if (decode_highlighing_model_.items () != next_decode_highlighing_model_.items ())
    {
      decode_highlighing_model_.items (next_decode_highlighing_model_.items ());
      Q_EMIT self_->decode_highlighting_changed (decode_highlighing_model_);
    }
  highlight_by_mode_ = ui_->highlight_by_mode_check_box->isChecked ();
  highlight_only_fields_ = ui_->only_fields_check_box->isChecked ();
  include_WAE_entities_ = ui_->include_WAE_check_box->isChecked ();
  highlight_73_ = ui_->highlight_73_check_box->isChecked ();
  highlight_orange_ = ui_->highlight_orange_check_box->isChecked ();
  highlight_blue_ = ui_->highlight_blue_check_box->isChecked ();
  alternate_erase_button_ = ui_->alternate_erase_button_check_box->isChecked ();
  show_country_names_ = ui_->show_country_names_check_box->isChecked ();
  LotW_days_since_upload_ = ui_->LotW_days_since_upload_spin_box->value ();
  lotw_users_.set_age_constraint (LotW_days_since_upload_);

  if (ui_->use_dynamic_grid->isChecked() && !use_dynamic_grid_ )
  {
    // turning on so clear it so only the next location update gets used
    dynamic_grid_.clear ();
  }
  use_dynamic_grid_ = ui_->use_dynamic_grid->isChecked();
  highlight_DXcall_ = ui_->cbHighlightDXcall->isChecked();
  clear_DXcall_ = ui_->cbClearDXcall->isChecked();
  highlight_DXgrid_ = ui_->cbHighlightDXgrid->isChecked();
  clear_DXgrid_ = ui_->cbClearDXgrid->isChecked();
  erase_BandActivity_ = ui_->cbEraseBandActivity->isChecked();
  set_RXtoTX_ = ui_->cbRxToTxAfterQSO->isChecked();
  ZZ00_ = ui_->cbZZ00->isChecked();
  NCCC_Sprint_ = ui_->cb_NCCC_Sprint->isChecked();
  Blacklisted_ = ui_->cbBlacklist->isChecked();
  Whitelisted_ = ui_->cbWhitelist->isChecked();
  AlwaysPass_ = ui_->cbPass->isChecked();
  filters_for_Wait_and_Pounce_only_ = ui_->cb_filters_for_Wait_and_Pounce_only->isChecked();
  filters_for_word2_ = ui_->cb_filters_for_word2->isChecked();
  twoDays_ = ui_->cb_twoDays->isChecked();
  alert_CQ_ = ui_->cbCQ->isChecked();
  alert_MyCall_ = ui_->cbMyCall->isChecked();
  alert_DXCC_ = ui_->cbDXCC->isChecked();
  alert_DXCCOB_ = ui_->cbDXCCOB->isChecked();
  alert_Grid_ = ui_->cbGrid->isChecked();
  alert_GridOB_ = ui_->cbGridOB->isChecked();
  alert_Continent_ = ui_->cbContinent->isChecked();
  alert_ContinentOB_ = ui_->cbContinentOB->isChecked();
  alert_CQZ_ = ui_->cbCQZ->isChecked();
  alert_CQZOB_ = ui_->cbCQZOB->isChecked();
  alert_ITUZ_ = ui_->cbITUZ->isChecked();
  alert_ITUZOB_ = ui_->cbITUZOB->isChecked();
  alert_DXcall_ = ui_->cbDXcall->isChecked();
  alert_QSYmessage_ = ui_->cbQSYmessage->isChecked();
  alert_Enabled_ = ui_->pbAlerts->isChecked();

  bool const remote_settings_changed =
    (old_remote_web_enabled != remote_web_enabled_) ||
    (old_remote_http_port != remote_http_port_) ||
    (0 != old_remote_ws_bind.compare (remote_ws_bind_, Qt::CaseSensitive)) ||
    (0 != old_remote_user.compare (remote_user_, Qt::CaseSensitive)) ||
    (0 != old_remote_token.compare (remote_token_, Qt::CaseSensitive));

  if (remote_settings_changed)
    {
      MessageBox::information_message (
        this,
        tr ("Remote Dashboard Settings"),
        tr ("Remote dashboard settings were saved.\nRestart the application to apply listener changes."));
    }

  write_settings ();		// make visible to all
}

void Configuration::impl::reject ()
{
  if (dns_lookup_id_ > -1)
    {
      QHostInfo::abortHostLookup (dns_lookup_id_);
      dns_lookup_id_ = -1;
    }

  initialize_models ();		// reverts to settings as at exec ()

  QString restore_error;
  // check if the Transceiver instance changed, in which case we need
  // to re open any prior Transceiver type
  if (rig_changed_)
    {
      if (have_rig_)
        {
          // we have to do this since the rig has been opened since we
          // were exec'ed even though it might fail
          open_rig (false, &restore_error);
        }
      else
        {
          close_rig ();
        }
    }

  // qDebug () << "Configure::reject: audio i/p:" << audio_input_device_.deviceName ()
  //           << "chan:" << audio_input_channel_
  //           << "o/p:" << audio_output_device_.deviceName ()
  //           << "chan:" << audio_output_channel_
  //           << "reset i/p:" << restart_sound_input_device_
  //           << "reset o/p:" << restart_sound_output_device_;

  QDialog::reject ();
  // A child notification shown just before reject() would disappear with Settings.
  if (!restore_error.isEmpty ()) Q_EMIT self_->transceiver_failure (restore_error);
}

void Configuration::impl::on_font_push_button_clicked ()
{
  next_font_ = QFontDialog::getFont (0, next_font_, this);
}

void Configuration::impl::on_reset_highlighting_to_defaults_push_button_clicked (bool /*checked*/)
{
  if (MessageBox::Yes == MessageBox::query_message (this
                                                    , tr ("Reset Decode Highlighting")
                                                    , tr ("Reset all decode highlighting and priorities to default values")))
    {
      next_decode_highlighing_model_.items (DecodeHighlightingModel::default_items ());
    }
}

void Configuration::impl::on_reset_highlighting_to_defaults2_push_button_clicked (bool /*checked*/)
{
    if (MessageBox::Yes == MessageBox::query_message (this
                             , tr ("Reset Decode Highlighting")
                             , tr ("Reset all decode highlighting and priorities to default values")))
    {
      next_decode_highlighing_model_.items (DecodeHighlightingModel::default_items2 ());
    }
}

void Configuration::impl::on_rescan_log_push_button_clicked (bool /*clicked*/)
{
  if (logbook_) {
    logbook_->rescan ();
  }
}

void Configuration::impl::on_CTY_download_button_clicked (bool /*clicked*/)
{
  ui_->CTY_download_button->setEnabled (false); // disable button until download is complete
  QDir dataPath {effective_writeable_data_dir ()};
  cty_download.configure(network_manager_,
                         "https://www.country-files.com/bigcty/cty.dat",
                         dataPath.absoluteFilePath("cty.dat"),
                         "Decodium v3.0 SE KP5 CTY Downloader");

  // set up LoTW users CSV file fetching
  connect (&cty_download, &FileDownload::complete, this, &Configuration::impl::after_CTY_downloaded, Qt::UniqueConnection);
  connect (&cty_download, &FileDownload::error, this, &Configuration::impl::error_during_CTY_download, Qt::UniqueConnection);
  cty_download.start_download();
}

void Configuration::impl::set_CTY_DAT_version(QString const& version)
{
  ui_->CTY_file_label->setText(QString{"CTY File Version: %1"}.arg(version));
}

void Configuration::impl::error_during_CTY_download (QString const& reason)
{
  bool const embedded_legacy_shell =
    qApp && qApp->property ("decodiumEmbeddedLegacyShell").toBool ();

  if (embedded_legacy_shell)
    {
      QString const title = tr ("Error Loading CTY.DAT");
      QString const detail =
        tr ("The legacy CTY.DAT refresh failed, but Decodium will continue "
            "using the currently available country file.\n\nNetwork detail: %1")
          .arg (reason);

      bool handled = false;
      if (auto * parent = parentWidget ())
        {
          handled = QMetaObject::invokeMethod (parent, "legacyRaiseWarning",
                                               Qt::DirectConnection,
                                               Q_ARG (QString, title),
                                               Q_ARG (QString, reason),
                                               Q_ARG (QString, detail));
        }

      if (!handled)
        {
          MessageBox::warning_message (this, title, reason, detail);
        }
    }
  else
    {
      MessageBox::warning_message (this, tr ("Error Loading CTY.DAT"), reason);
    }
  after_CTY_downloaded();
}

void Configuration::impl::after_CTY_downloaded ()
{
  ui_->CTY_download_button->setEnabled (true);
  if (logbook_) {
    logbook_->rescan ();
    ui_->CTY_file_label->setText(QString{"CTY File Version: %1"}.arg(logbook_->cty_version()));
  }
}

void Configuration::impl::on_CALL3_download_button_clicked (bool /*clicked*/)
{
  ui_->CALL3_download_button->setEnabled (false); // disable button until download is complete
  QDir dataPath {effective_writeable_data_dir ()};
  QFile g {dataPath.absolutePath() + "/" + "CALL3_backup.TXT"};
  if (g.exists()) QFile::rename(dataPath.absolutePath() + "/" + "CALL3_backup.TXT", dataPath.absolutePath() + "/" + "CALL3_backup.tmp");
  QFile f {dataPath.absolutePath() + "/" + "CALL3.TXT"};
  if (f.exists()) QFile::rename(dataPath.absolutePath() + "/" + "CALL3.TXT", dataPath.absolutePath() + "/" + "CALL3_backup.TXT");
  cty_download.configure(network_manager_,
                         "https://wsjt-x-improved.sourceforge.io/CALL3.TXT",
                         dataPath.absoluteFilePath("CALL3.TXT"),
                         "Downloading latest CALL3.TXT file");

  // set up CALL3.TXT file fetching
  connect (&cty_download, &FileDownload::complete, this, &Configuration::impl::after_CALL3_downloaded, Qt::UniqueConnection);
  connect (&cty_download, &FileDownload::error, this, &Configuration::impl::error_during_CALL3_download, Qt::UniqueConnection);
  cty_download.start_download();
  ui_->CALL3_file_label->setText("Downloading ...");
}

void Configuration::impl::on_CALL3_EME_download_button_clicked (bool /*clicked*/)
{
  ui_->CALL3_EME_download_button->setEnabled (false); // disable button until download is complete
  QDir dataPath {effective_writeable_data_dir ()};
  QFile g {dataPath.absolutePath() + "/" + "CALL3_backup.TXT"};
  if (g.exists()) QFile::rename(dataPath.absolutePath() + "/" + "CALL3_backup.TXT", dataPath.absolutePath() + "/" + "CALL3_backup.tmp");
  QFile f {dataPath.absolutePath() + "/" + "CALL3.TXT"};
  if (f.exists()) QFile::rename(dataPath.absolutePath() + "/" + "CALL3.TXT", dataPath.absolutePath() + "/" + "CALL3_backup.TXT");
  cty_download.configure(network_manager_,
                         "https://wsjt-x-improved.sourceforge.io/CALL3_EME.TXT",
                         dataPath.absoluteFilePath("CALL3.TXT"),
                         "Downloading latest CALL3.TXT file");

  // set up CALL3.TXT file fetching
  connect (&cty_download, &FileDownload::complete, this, &Configuration::impl::after_CALL3_downloaded, Qt::UniqueConnection);
  connect (&cty_download, &FileDownload::error, this, &Configuration::impl::error_during_CALL3_download, Qt::UniqueConnection);
  cty_download.start_download();
  ui_->CALL3_file_label->setText("Downloading ...");
}

void Configuration::impl::error_during_CALL3_download (QString const& reason)
{
  MessageBox::warning_message (this, tr ("Error Loading CALL3.TXT file"), reason);
  ui_->CALL3_download_button->setEnabled (true);
  ui_->CALL3_EME_download_button->setEnabled (true);
  QDir dataPath {effective_writeable_data_dir ()};
  QFile f {dataPath.absolutePath() + "/" + "CALL3.TXT"};
  if (!f.exists()) QFile::copy(dataPath.absolutePath() + "/" + "CALL3_backup.TXT", dataPath.absolutePath() + "/" + "CALL3.TXT");
  QFile g {dataPath.absolutePath() + "/" + "CALL3_backup.TXT"};
  QFile h {dataPath.absolutePath() + "/" + "CALL3_backup.tmp"};
  if (!g.exists() and h.exists()) {
    QFile::rename(dataPath.absolutePath() + "/" + "CALL3_backup.tmp", dataPath.absolutePath() + "/" + "CALL3_backup.TXT");
  } else {
    if (h.exists()) QFile::remove(dataPath.absolutePath() + "/" + "CALL3_backup.tmp");
  }
  read_CALL3_version ();
}

void Configuration::impl::after_CALL3_downloaded ()
{
  ui_->CALL3_download_button->setEnabled (true);
  ui_->CALL3_EME_download_button->setEnabled (true);
  QDir dataPath {effective_writeable_data_dir ()};
  QFile g {dataPath.absolutePath() + "/" + "CALL3_backup.TXT"};
  QFile h {dataPath.absolutePath() + "/" + "CALL3_backup.tmp"};
  if (!g.exists() and h.exists()) {
    QFile::rename(dataPath.absolutePath() + "/" + "CALL3_backup.tmp", dataPath.absolutePath() + "/" + "CALL3_backup.TXT");
  } else {
    if (h.exists()) QFile::remove(dataPath.absolutePath() + "/" + "CALL3_backup.tmp");
  }
  read_CALL3_version ();
}

void Configuration::impl::read_CALL3_version ()
{
  QString text;
  QDir dataPath {effective_writeable_data_dir ()};
  QFile call3file {dataPath.absolutePath() + "/" + "CALL3.TXT"};
    QTextStream call3stream(&call3file);
    if(call3file.open (QIODevice::ReadOnly | QIODevice::Text)) {
        while (!call3stream.atEnd()) {
            text = call3stream.readLine();
            if (text.contains("// Version:")) break;
        }
        call3stream.flush();
        call3file.close();
    }
  if (text.contains("// Version:")) {
    ui_->CALL3_file_label->setText("CALL3 File Version:" + text.mid(11,30));
  } else {
    ui_->CALL3_file_label->setText("CALL3 File Version: not available");
  }
}

void Configuration::impl::on_LotW_CSV_fetch_push_button_clicked (bool /*checked*/)
{
  lotw_users_.load (ui_->LotW_CSV_URL_line_edit->text (), true, true);
  ui_->LotW_CSV_fetch_push_button->setEnabled (false);
}

void Configuration::impl::on_decoded_text_font_push_button_clicked ()
{
  next_decoded_text_font_ = QFontDialog::getFont (0, decoded_text_font_ , this
                                                  , tr ("Decodium v3.0 SE KP5 Decoded Text Font Chooser")
                                                  , QFontDialog::MonospacedFonts
                                                  );
}

void Configuration::impl::on_hamlib_download_button_clicked (bool /*clicked*/)
{
#ifdef WIN32
  extern char* hamlib_version2;
  QString hamlib = QString(QLatin1String(hamlib_version2));
  SettingsGroup g {settings_, "Configuration"};
  settings_->setValue ("HamlibBackedUp", hamlib);
  settings_->sync ();
  QDir dataPath = QCoreApplication::applicationDirPath();
  QFile f1 {dataPath.absolutePath() + "/" + "libhamlib-4_old.dll"};
  QFile f2 {dataPath.absolutePath() + "/" + "libhamlib-4_new.dll"};
  if (f1.exists()) f1.remove();
  if (f2.exists()) f2.remove();
  ui_->hamlib_download_button->setEnabled (false);
  ui_->revert_update_button->setEnabled (false);
  if (ui_->rbHamlib32->isChecked()) {
    cty_download.configure(network_manager_,
                           "https://n0nb.users.sourceforge.net/dll32/libhamlib-4.dll",
                           dataPath.absoluteFilePath("libhamlib-4_new.dll"),
                           "Downloading latest libhamlib-4.dll");
  } else {
    cty_download.configure(network_manager_,
                           "https://n0nb.users.sourceforge.net/dll64/libhamlib-4.dll",
                           dataPath.absoluteFilePath("libhamlib-4_new.dll"),
                           "Downloading latest libhamlib-4.dll");
  }
  connect (&cty_download, &FileDownload::complete, this, &Configuration::impl::after_hamlib_downloaded, Qt::UniqueConnection);
  connect (&cty_download, &FileDownload::error, this, &Configuration::impl::error_during_hamlib_download, Qt::UniqueConnection);
  ui_->in_use->setText("Downloading ...");

  cty_download.start_download();
#else
  MessageBox::warning_message (this, tr ("Hamlib update only available on Windows."));
#endif
}

void Configuration::impl::error_during_hamlib_download (QString const& reason)
{
  QDir dataPath = QCoreApplication::applicationDirPath();
  MessageBox::warning_message (this, tr ("Error Loading libhamlib-4.dll"), reason);
  ui_->hamlib_download_button->setEnabled (true);
  ui_->revert_update_button->setEnabled (true);
#ifdef WIN32
  extern char* hamlib_version2;
  QString hamlib = QString(QLatin1String(hamlib_version2));
  ui_->in_use->setText(hamlib);
#else
  extern char* hamlib_version2;
  QString hamlib = QString(QLatin1String(hamlib_version2));
  ui_->in_use->setText(hamlib);
#endif
}

void Configuration::impl::after_hamlib_downloaded ()
{
  QDir dataPath = QCoreApplication::applicationDirPath();
  QFile::rename(dataPath.absolutePath() + "/" + "libhamlib-4.dll", dataPath.absolutePath() + "/" + "libhamlib-4_old.dll");
  QTimer::singleShot (1000, [=] {
    QFile::rename(dataPath.absolutePath() + "/" + "libhamlib-4_new.dll", dataPath.absolutePath() + "/" + "libhamlib-4.dll");
    ui_->in_use->setText("Download completed. Restart the program.");
  });
  QTimer::singleShot (1500, [=] {
    MessageBox::information_message (this, tr ("Hamlib Update successful \n\nNew Hamlib will be used after restart"));
    ui_->revert_update_button->setEnabled (true);
    ui_->hamlib_download_button->setEnabled (true);
  });
}

void Configuration::impl::on_revert_update_button_clicked (bool /*clicked*/)
{
#ifdef WIN32
  QDir dataPath = QCoreApplication::applicationDirPath();
  QFile f {dataPath.absolutePath() + "/" + "libhamlib-4_old.dll"};
  if (f.exists()) {
    ui_->revert_update_button->setEnabled (false);
    ui_->hamlib_download_button->setEnabled (false);
    QFile::rename(dataPath.absolutePath() + "/" + "libhamlib-4.dll", dataPath.absolutePath() + "/" + "libhamlib-4_new.dll");
    QTimer::singleShot (1000, [=] {
      QFile::copy(dataPath.absolutePath() + "/" + "libhamlib-4_old.dll", dataPath.absolutePath() + "/" + "libhamlib-4.dll");
    });
    QTimer::singleShot (2000, [=] {
      MessageBox::information_message (this, tr ("Hamlib successfully reverted \n\nReverted Hamlib will be used after restart"));
      ui_->revert_update_button->setEnabled (true);
      ui_->hamlib_download_button->setEnabled (true);
    });
  } else {
    MessageBox::warning_message (this, tr ("No Hamlib update found that could be reverted"));
  }
#else
  MessageBox::warning_message (this, tr ("Hamlib update only available on Windows."));
#endif
}

void Configuration::impl::display_file_information ()
{
#ifdef WIN32
  QDir dataPath = QCoreApplication::applicationDirPath();
  extern char* hamlib_version2;
  QString hamlib = QString(QLatin1String(hamlib_version2));
  ui_->in_use->setText(hamlib);
  QFileInfo fi2(dataPath.absolutePath() + "/" + "libhamlib-4_old.dll");
  QString birthTime2 = fi2.birthTime().toString("yyyy-MM-dd hh:mm");
  QFile f {dataPath.absolutePath() + "/" + "libhamlib-4_old.dll"};
  if (f.exists()) {
    if (hamlib_backed_up_=="") {
      ui_->backed_up->setText(QString{"no hamlib data available, file saved %1"}.arg(birthTime2));
    } else {
      ui_->backed_up->setText(hamlib_backed_up_);
    }
  } else {
      ui_->backed_up->setText("");
  }
#else
  extern char* hamlib_version2;
  QString hamlib = QString(QLatin1String(hamlib_version2));
  ui_->in_use->setText(hamlib);
#endif
}

void Configuration::impl::on_DXCC_check_box_clicked(bool checked)
{
    ui_->ppfx_check_box->setEnabled (checked);
}

void Configuration::impl::on_PTT_port_combo_box_activated (int /* index */)
{
  set_rig_invariants ();
}

void Configuration::impl::on_CAT_port_combo_box_activated (int /* index */)
{
  set_rig_invariants ();
}

void Configuration::impl::on_CAT_serial_baud_combo_box_currentIndexChanged (int /* index */)
{
  set_rig_invariants ();
}

void Configuration::impl::handleCatHandshakeGroupClicked (int /* id */)
{
  set_rig_invariants ();
}

void Configuration::impl::on_rig_combo_box_currentIndexChanged (int /* index */)
{
  set_rig_invariants ();
  if(ui_->rig_combo_box->currentText().startsWith("OmniRig") || ui_->rig_combo_box->currentText().startsWith("DX Lab") ||
     ui_->rig_combo_box->currentText().startsWith("Ham Radio") || ui_->rig_combo_box->currentText().startsWith("Kenwood TS-480") ||
     ui_->rig_combo_box->currentText().startsWith("Kenwood TS-850") ||
     ui_->rig_combo_box->currentText().startsWith("Kenwood TS-870")) {
     ui_->PWR_and_SWR_check_box->setChecked (false);
     ui_->PWR_and_SWR_check_box->setEnabled (false);
     ui_->check_SWR_check_box->setChecked (false);
     ui_->check_SWR_check_box->setEnabled (false);
  }
}

void Configuration::impl::on_PWR_and_SWR_check_box_clicked(bool checked)
{
    if (checked) {
        ui_->check_SWR_check_box->setEnabled (true);
    } else {
        ui_->check_SWR_check_box->setEnabled (false);
    }
}

void Configuration::impl::on_cbHighDPI_clicked(bool checked)
{
  if (checked) {
      QFile::remove ("DisableHighDpiScaling");
  } else {
      static QFile f("DisableHighDpiScaling");
      if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
          QString EventConfig = ("DisableHighDpiScaling=\"true\"");
          QTextStream out(&f);
          out << EventConfig;
          f.close();
      }
  }
}

void Configuration::impl::handleCatDataBitsGroupClicked (int /* id */)
{
  set_rig_invariants ();
}

void Configuration::impl::handleCatStopBitsGroupClicked (int /* id */)
{
  set_rig_invariants ();
}

void Configuration::impl::on_CAT_poll_interval_spin_box_valueChanged (int /* value */)
{
  set_rig_invariants ();
}

static TransceiverFactory::SplitMode split_mode_from_text (QString const& text)
{
  QString const normalized = text.trimmed ().toLower ();
  if (normalized == QStringLiteral ("rig"))
    {
      return TransceiverFactory::split_mode_rig;
    }
  if (normalized == QStringLiteral ("emulate") || normalized == QStringLiteral ("fake")
      || normalized == QStringLiteral ("fake it"))
    {
      return TransceiverFactory::split_mode_emulate;
    }
  return TransceiverFactory::split_mode_none;
}

void Configuration::impl::set_split_mode (QString const& mode, bool reopen_rig)
{
  TransceiverFactory::SplitMode const splitMode = split_mode_from_text (mode);
  if (rig_params_.split_mode == splitMode)
    {
      return;
    }

  rig_params_.split_mode = splitMode;
  if (ui_ && ui_->split_mode_button_group)
    {
      if (auto *button = ui_->split_mode_button_group->button (static_cast<int> (splitMode)))
        {
          button->setChecked (true);
        }
    }

  settings_->setValue ("SplitMode", QVariant::fromValue (rig_params_.split_mode));
  settings_->sync ();
  set_rig_invariants ();

  if (reopen_rig && rig_active_)
    {
      open_rig (true);
    }
}

void Configuration::impl::handleSplitModeGroupClicked (int /* id */)
{
  set_rig_invariants ();
}

void Configuration::impl::on_test_CAT_push_button_clicked ()
{
  if (!validate ())
    {
      return;
    }

  ui_->test_CAT_push_button->setStyleSheet ({});
  ui_->test_CAT_push_button->setText("Test CAT");    //avt 2/10/26
  if (open_rig (true))
    {
       // Q_EMIT sync (true);
    }

  set_rig_invariants ();
}

void Configuration::impl::on_pbTestCloudlog_clicked ()
{
  //fprintf(stderr, "API URL: %s\n", ui_->leCloudlogApiUrl->text().toStdString().c_str());
  cloudlog_.testApi(ui_->leCloudlogApiUrl->text(), ui_->leCloudlogApiKey->text());
}

void Configuration::impl::on_gbCloudlog_clicked ()
{
  ui_->pbTestCloudlog->setStyleSheet ("QPushButton {background-color: none;}");
}

void Configuration::impl::on_test_PTT_push_button_clicked (bool checked)
{
  ui_->test_PTT_push_button->setChecked (!checked); // let status
  ui_->test_PTT_push_button->setText("Test PTT");       //avt 2/10/26

                                                    // update check us
  if (!validate ())
    {
      return;
    }

  if (open_rig ())
    {
      Q_EMIT self_->transceiver_ptt (checked);
    }
}

void Configuration::impl::on_force_DTR_combo_box_currentIndexChanged (int /* index */)
{
  set_rig_invariants ();
}

void Configuration::impl::on_force_RTS_combo_box_currentIndexChanged (int /* index */)
{
  set_rig_invariants ();
}

void Configuration::impl::handlePttMethodGroupClicked (int /* id */)
{
  set_rig_invariants ();
}

void Configuration::impl::on_refresh_push_button_clicked ()
{
  //
  // load combo boxes with audio setup choices
  //
//  default_audio_input_device_selected_ = load_audio_devices (QAudio::AudioInput, ui_->sound_input_combo_box, &audio_input_device_);
//  default_audio_output_device_selected_ = load_audio_devices (QAudio::AudioOutput, ui_->sound_output_combo_box, &audio_output_device_);

  update_audio_channels (ui_->sound_input_combo_box, ui_->sound_input_combo_box->currentIndex (), ui_->sound_input_channel_combo_box, false);
  update_audio_channels (ui_->sound_output_combo_box, ui_->sound_output_combo_box->currentIndex (), ui_->sound_output_channel_combo_box, true);

  ui_->sound_input_channel_combo_box->setCurrentIndex (audio_input_channel_);
  ui_->sound_output_channel_combo_box->setCurrentIndex (audio_output_channel_);

  restart_sound_input_device_ = false;
  restart_sound_output_device_ = false;
  restart_tci_device_ = false;
}

void Configuration::impl::on_tci_audio_check_box_clicked(bool checked)
{
  tci_audio_ = checked;
  if (is_tci_ && checked) {
    find_audio_devices ();
    ui_->sound_input_channel_combo_box->setCurrentIndex (0);
    ui_->sound_output_channel_combo_box->setCurrentIndex (0);
  }
}

void Configuration::impl::handleTciSpinBoxValueChanged (int a)
{
  volume_ = a;
}


void Configuration::impl::on_add_macro_line_edit_editingFinished ()
{
  ui_->add_macro_line_edit->setText (ui_->add_macro_line_edit->text ().toUpper ());
}

void Configuration::impl::on_delete_macro_push_button_clicked (bool /* checked */)
{
  auto selection_model = ui_->macros_list_view->selectionModel ();
  if (selection_model->hasSelection ())
    {
      // delete all selected items
      delete_selected_macros (selection_model->selectedRows ());
    }
}

void Configuration::impl::delete_macro ()
{
  auto selection_model = ui_->macros_list_view->selectionModel ();
  if (!selection_model->hasSelection ())
    {
      // delete item under cursor if any
      auto index = selection_model->currentIndex ();
      if (index.isValid ())
        {
          next_macros_.removeRow (index.row ());
        }
    }
  else
    {
      // delete the whole selection
      delete_selected_macros (selection_model->selectedRows ());
    }
}

void Configuration::impl::delete_selected_macros (QModelIndexList selected_rows)
{
  // sort in reverse row order so that we can delete without changing
  // indices underneath us
  std::sort (selected_rows.begin (), selected_rows.end (), [] (QModelIndex const& lhs, QModelIndex const& rhs)
             {
               return rhs.row () < lhs.row (); // reverse row ordering
             });

  // now delete them
  Q_FOREACH (auto index, selected_rows)
    {
      next_macros_.removeRow (index.row ());
    }
}

void Configuration::impl::on_add_macro_push_button_clicked (bool /* checked */)
{
  if (next_macros_.insertRow (next_macros_.rowCount ()))
    {
      auto index = next_macros_.index (next_macros_.rowCount () - 1);
      ui_->macros_list_view->setCurrentIndex (index);
      next_macros_.setData (index, ui_->add_macro_line_edit->text ());
      ui_->add_macro_line_edit->clear ();
    }
}

void Configuration::impl::on_udp_server_line_edit_textChanged (QString const&)
{
  udp_server_name_edited_ = true;
}

void Configuration::impl::on_udp_server_line_edit_editingFinished ()
{
  if (!this->isVisible () || !udp_server_name_edited_)
    {
      return;
    }

  auto const server = ui_->udp_server_line_edit->text ().trimmed ();
  QHostAddress ha;
  if (server.isEmpty ())
    {
      check_multicast (ha);
      udp_server_name_edited_ = false;
      return;
    }

  if (ha.setAddress (server))
    {
      check_multicast (ha);
      udp_server_name_edited_ = false;
      return;
    }

  static QRegularExpression const ipv4_like_re {QStringLiteral ("^[0-9.]+$")};
  if (ipv4_like_re.match (server).hasMatch ())
    {
      MessageBox::warning_message (this, tr ("Error in network address"),
                                   tr ("Invalid IPv4 address"));
      udp_server_name_edited_ = false;
      return;
    }

  // queue a host address lookup for hostnames such as localhost or DNS names
#if QT_VERSION >= QT_VERSION_CHECK(5, 9, 0)
  dns_lookup_id_ = QHostInfo::lookupHost (server, this, &Configuration::impl::host_info_results);
#else
  dns_lookup_id_ = QHostInfo::lookupHost (server, this, SLOT (host_info_results (QHostInfo)));
#endif
  udp_server_name_edited_ = false;
}

void Configuration::impl::host_info_results (QHostInfo host_info)
{
  if (host_info.lookupId () != dns_lookup_id_) return;
  dns_lookup_id_ = -1;
  if (QHostInfo::NoError != host_info.error ())
    {
      MessageBox::critical_message (this, tr ("UDP server DNS lookup failed"), host_info.errorString ());
    }
  else
    {
      auto const& server_addresses = host_info.addresses ();
      // qDebug () << "message server addresses:" << server_addresses;
      if (server_addresses.size ())
        {
          check_multicast (select_preferred_udp_address (host_info.hostName (), server_addresses));
        }
    }
}

void Configuration::impl::check_multicast (QHostAddress const& ha)
{
  auto is_multicast = is_multicast_address (ha);
  ui_->udp_interfaces_label->setVisible (is_multicast);
  ui_->udp_interfaces_combo_box->setVisible (is_multicast);
  ui_->udp_TTL_label->setVisible (is_multicast);
  ui_->udp_TTL_spin_box->setVisible (is_multicast);
  if (is_multicast && udp_interface_names_.isEmpty ())
    {
      auto const selected = get_selected_network_interfaces (ui_->udp_interfaces_combo_box);
      bool has_non_loopback {false};
      for (auto const& if_name : selected)
        {
          if (if_name != loopback_interface_name_)
            {
              has_non_loopback = true;
              break;
            }
        }

      if (!has_non_loopback)
        {
          // With no saved interface preference yet, multicast should default
          // to LAN-capable interfaces rather than loopback only.
          load_network_interfaces (ui_->udp_interfaces_combo_box, {});
        }
    }
  if (isVisible ())
    {
      if (is_MAC_ambiguous_multicast_address (ha))
        {
          MessageBox::warning_message (this, tr ("MAC-ambiguous multicast groups addresses not supported"));
          find_tab (ui_->udp_server_line_edit);
          ui_->udp_server_line_edit->clear ();
        }
    }
  udp_server_name_edited_ = false;
}

void Configuration::impl::size_frequency_table_columns()
{
  ui_->frequencies_table_view->setVisible(false);
  ui_->frequencies_table_view->resizeColumnsToContents();
  ui_->frequencies_table_view->setVisible(true);
}

void Configuration::impl::delete_frequencies ()
{
  auto selection_model = ui_->frequencies_table_view->selectionModel ();
  selection_model->select (selection_model->selection (), QItemSelectionModel::SelectCurrent | QItemSelectionModel::Rows);
  next_frequencies_.removeDisjointRows (selection_model->selectedRows ());
  ui_->frequencies_table_view->resizeColumnToContents (FrequencyList_v2_101::mode_column);
  size_frequency_table_columns ();
}

void Configuration::impl::load_frequencies ()
{
  auto file_name = QFileDialog::getOpenFileName (this, tr ("Load Working Frequencies"), writeable_data_dir_.absolutePath (), tr ("Frequency files (*.qrg *.qrg.json);;All files (*.*)"));
  if (!file_name.isNull ())
    {
      auto const list = read_frequencies_file (file_name);
      if (list.size ()
          && (!next_frequencies_.frequency_list ().size ()
              || MessageBox::Yes == MessageBox::query_message (this
                                                               , tr ("Replace Working Frequencies")
                                                               , tr ("Are you sure you want to discard your current "
                                                                     "working frequencies and replace them with the "
                                                                     "loaded ones?"))))
        {
          next_frequencies_.frequency_list (list); // update the model
        }
      size_frequency_table_columns();
    }
}

void Configuration::impl::merge_frequencies ()
{
  auto file_name = QFileDialog::getOpenFileName (this, tr ("Merge Working Frequencies"), writeable_data_dir_.absolutePath (), tr ("Frequency files (*.qrg *.qrg.json);;All files (*.*)"));
  if (!file_name.isNull ())
    {
      next_frequencies_.frequency_list_merge (read_frequencies_file (file_name)); // update the model
      size_frequency_table_columns();
    }
}

FrequencyList_v2_101::FrequencyItems Configuration::impl::read_frequencies_file (QString const& file_name)
{
  QFile frequencies_file {file_name};
  FrequencyList_v2_101::FrequencyItems list;
  FrequencyList_v2::FrequencyItems list_v100;
  if (!frequencies_file.open (QFile::ReadOnly))
    {
      return list;
    }
  QDataStream ids {&frequencies_file};

  // read file as json if ends with qrg.json.
  if (file_name.endsWith(".qrg.json", Qt::CaseInsensitive))
    {
      try
        {
          list = FrequencyList_v2_101::from_json_file(&frequencies_file);
        }
      catch (ReadFileException const &e)
        {
          MessageBox::critical_message(this, tr("Error reading frequency file"), e.message_);
        }
      return list;
    }

  quint32 magic;
  ids >> magic;
  if (qrg_magic != magic)
    {
      MessageBox::warning_message (this, tr ("Not a valid frequencies file"), tr ("Incorrect file magic"));
      return list;
    }
  quint32 version;
  ids >> version;
  // handle version checks and QDataStream version here if
  // necessary
  if (version > qrg_version)
    {
      MessageBox::warning_message (this, tr ("Not a valid frequencies file"), tr ("Version is too new"));
      return list;
    }

  // de-serialize the data using version if necessary to
  // handle old schema
  if (version == qrg_version_100)
    {
      ids >> list_v100;
      Q_FOREACH (auto const& item, list_v100)
        {
          list << FrequencyList_v2_101::Item{item.frequency_, item.mode_, item.region_, QString(), QString(), QDateTime(),
                                         QDateTime(), false};
        }
    }
    else
    {
      ids >> list;
    }

  if (ids.status () != QDataStream::Ok || !ids.atEnd ())
    {
      MessageBox::warning_message (this, tr ("Not a valid frequencies file"), tr ("Contents corrupt"));
      list.clear ();
      return list;
    }
  return list;
}

void Configuration::impl::save_frequencies ()
{
  auto file_name = QFileDialog::getSaveFileName (this, tr ("Save Working Frequencies"), writeable_data_dir_.absolutePath (), tr ("Frequency files (*.qrg *.qrg.json);;All files (*.*)"));
  if (!file_name.isNull ())
    {
      bool b_write_json = file_name.endsWith(".qrg.json", Qt::CaseInsensitive);

      QFile frequencies_file {file_name};
      if (!frequencies_file.open (QFile::WriteOnly))
        {
          return;
        }

      QDataStream ods {&frequencies_file};

      auto selection_model = ui_->frequencies_table_view->selectionModel ();
      if (selection_model->hasSelection ()
          && MessageBox::Yes == MessageBox::query_message (this
                                                           , tr ("Only Save Selected  Working Frequencies")
                                                           , tr ("Are you sure you want to save only the "
                                                                 "working frequencies that are currently selected? "
                                                                 "Click No to save all.")))
        {
          selection_model->select (selection_model->selection (), QItemSelectionModel::SelectCurrent | QItemSelectionModel::Rows);
          if (b_write_json)
            {
              next_frequencies_.to_json_file(&frequencies_file, "0x" + QString::number(qrg_magic, 16).toUpper(),
                                               "0x" + QString::number(qrg_version, 16).toUpper(),
                                               next_frequencies_.frequency_list(selection_model->selectedRows()));
            } else
            {
              ods << qrg_magic << qrg_version << next_frequencies_.frequency_list(selection_model->selectedRows());
            }
        }
      else
        {
          if (b_write_json)
            {
              next_frequencies_.to_json_file(&frequencies_file,
                                               "0x" + QString::number(qrg_magic, 16).toUpper(),
                                               "0x" + QString::number(qrg_version, 16).toUpper(),
                                                             next_frequencies_.frequency_list());
            } else
            {
              ods << qrg_magic << qrg_version << next_frequencies_.frequency_list();
            }
        }
    }
}

void Configuration::impl::reset_frequencies ()
{
  if (MessageBox::Yes == MessageBox::query_message (this, tr ("Reset Working Frequencies")
                                                    , tr ("Are you sure you want to discard your current "
                                                          "working frequencies and replace them with default "
                                                          "ones?")))
    {
      next_frequencies_.reset_to_defaults ();
    }
    size_frequency_table_columns ();
}

void Configuration::impl::insert_frequency ()
{
  if (QDialog::Accepted == frequency_dialog_->exec ())
    {
      ui_->frequencies_table_view->setCurrentIndex (next_frequencies_.add (frequency_dialog_->item ()));
      ui_->frequencies_table_view->resizeColumnToContents (FrequencyList_v2_101::mode_column);
      size_frequency_table_columns();
    }
}

void Configuration::impl::delete_stations ()
{
  auto selection_model = ui_->stations_table_view->selectionModel ();
  selection_model->select (selection_model->selection (), QItemSelectionModel::SelectCurrent | QItemSelectionModel::Rows);
  next_stations_.removeDisjointRows (selection_model->selectedRows ());
  ui_->stations_table_view->resizeColumnToContents (StationList::band_column);
  ui_->stations_table_view->resizeColumnToContents (StationList::offset_column);
}

void Configuration::impl::insert_station ()
{
  if (QDialog::Accepted == station_dialog_->exec ())
    {
      ui_->stations_table_view->setCurrentIndex (next_stations_.add (station_dialog_->station ()));
      ui_->stations_table_view->resizeColumnToContents (StationList::band_column);
      ui_->stations_table_view->resizeColumnToContents (StationList::offset_column);
    }
}

void Configuration::impl::on_save_path_select_push_button_clicked (bool /* checked */)
{
  QFileDialog fd {this, tr ("Save Directory"), ui_->save_path_display_label->text ()};
  fd.setFileMode (QFileDialog::Directory);
  fd.setOption (QFileDialog::ShowDirsOnly);
  if (fd.exec ())
    {
      if (fd.selectedFiles ().size ())
        {
          ui_->save_path_display_label->setText (fd.selectedFiles ().at (0));
        }
    }
}

void Configuration::impl::on_azel_path_select_push_button_clicked (bool /* checked */)
{
  QFileDialog fd {this, tr ("AzEl Directory"), ui_->azel_path_display_label->text ()};
  fd.setFileMode (QFileDialog::Directory);
  fd.setOption (QFileDialog::ShowDirsOnly);
  if (fd.exec ()) {
    if (fd.selectedFiles ().size ()) {
      ui_->azel_path_display_label->setText(fd.selectedFiles().at(0));
    }
  }
}

void Configuration::impl::on_calibration_intercept_spin_box_valueChanged (double)
{
  rig_active_ = false;          // force reset
}

void Configuration::impl::on_calibration_slope_ppm_spin_box_valueChanged (double)
{
  rig_active_ = false;          // force reset
}

void Configuration::impl::on_prompt_to_log_check_box_clicked(bool checked)
{
  if(checked) {
    ui_->cbAutoLog->setChecked(false);
  } else if (!ui_->cbAutoLog->isChecked ()) {
    ui_->cbAutoLog->setChecked(true);
  }
  ui_->cbContestingOnly->setEnabled(ui_->cbAutoLog->isChecked ());
}

void Configuration::impl::on_cbAutoLog_clicked(bool checked)
{
  if(checked) {
    ui_->prompt_to_log_check_box->setChecked(false);
  } else if (!ui_->prompt_to_log_check_box->isChecked ()) {
    ui_->prompt_to_log_check_box->setChecked(true);
  }
  ui_->cbContestingOnly->setEnabled(ui_->cbAutoLog->isChecked ());
}

void Configuration::impl::on_cbx2ToneSpacing_clicked(bool b)
{
  if(b) ui_->cbx4ToneSpacing->setChecked(false);
}

void Configuration::impl::on_cbx4ToneSpacing_clicked(bool b)
{
  if(b) ui_->cbx2ToneSpacing->setChecked(false);
}

void Configuration::impl::on_gbSpecialOpActivity_clicked (bool)
{
  check_visibility ();
}

void Configuration::impl::on_rbFox_clicked (bool)
{
  check_visibility ();
}

void Configuration::impl::on_rbHound_clicked (bool)
{
  check_visibility ();
}

void Configuration::impl::on_rbNA_VHF_Contest_clicked (bool)
{
  check_visibility ();
}

void Configuration::impl::on_rbEU_VHF_Contest_clicked (bool)
{
  check_visibility ();
}

void Configuration::impl::on_rbWW_DIGI_clicked (bool)
{
  check_visibility ();
}

void Configuration::impl::on_rbQ65pileup_clicked (bool)
{
  check_visibility ();
}

void Configuration::impl::on_rbField_Day_clicked (bool)
{
  check_visibility ();
}

void Configuration::impl::on_rbRTTY_Roundup_clicked (bool)
{
  check_visibility ();
}

void Configuration::impl::on_rbARRL_Digi_clicked (bool)
{
  check_visibility ();
}

void Configuration::impl::on_cbSuperFox_clicked (bool)
{
  check_visibility ();
}

void Configuration::impl::on_cbContestName_clicked (bool)
{
  check_visibility ();
}

void Configuration::impl::on_cb_NCCC_Sprint_clicked (bool)
{
  check_visibility ();
}

void Configuration::impl::on_cbOTP_clicked(bool)
{
  check_visibility();
}

void Configuration::impl::on_cbShowOTP_clicked(bool)
{
  check_visibility();
}

void Configuration::impl::check_visibility ()
{
  if (ui_->rbField_Day->isChecked() and ui_->gbSpecialOpActivity->isChecked()) {
    ui_->labFD->setEnabled (true);
    ui_->Field_Day_Exchange->setEnabled (true);
  } else {
    ui_->labFD->setEnabled (false);
    ui_->Field_Day_Exchange->setEnabled (false);
  }
  if (ui_->rbRTTY_Roundup->isChecked() and ui_->gbSpecialOpActivity->isChecked()) {
    ui_->labRTTY->setEnabled (true);
    ui_->RTTY_Exchange->setEnabled (true);
  } else {
    ui_->labRTTY->setEnabled (false);
    ui_->RTTY_Exchange->setEnabled (false);
  }
  if (ui_->cbContestName->isChecked() and !ui_->rbFox->isChecked() and !ui_->rbHound->isChecked()
      and  !ui_->rbQ65pileup->isChecked() and ui_->gbSpecialOpActivity->isChecked()) {
    ui_->labCN->setEnabled (true);
    ui_->Contest_Name->setEnabled (true);
  } else {
    ui_->labCN->setEnabled (false);
    ui_->Contest_Name->setEnabled (false);
  }
  if ((ui_->rbFox->isChecked() or ui_->rbHound->isChecked()) and ui_->gbSpecialOpActivity->isChecked()) {
    ui_->cbSuperFox->setEnabled (true);
    ui_->cbOTP->setEnabled (true);
  } else {
    ui_->cbSuperFox->setEnabled (false);
    ui_->cbOTP->setEnabled (false);
    ui_->cbShowOTP->setEnabled(false);
  }
  if (!ui_->rbFox->isChecked() and !ui_->rbHound->isChecked() and !ui_->rbQ65pileup->isChecked()
      and ui_->gbSpecialOpActivity->isChecked()) {
    ui_->cbContestName->setEnabled (true);
  } else {
    ui_->cbContestName->setEnabled (false);
  }
  if (ui_->rbNA_VHF_Contest->isChecked() and ui_->gbSpecialOpActivity->isChecked()) {
    ui_->cb_NCCC_Sprint->setEnabled (true);
  } else {
    ui_->cb_NCCC_Sprint->setEnabled (false);
  }
  if (!ui_->cbOTP->isChecked() or !ui_->gbSpecialOpActivity->isChecked()) {
    ui_->OTPSeed->setEnabled(false);
    ui_->OTPUrl->setEnabled(false);
    ui_->sbOTPinterval->setEnabled(false);
    ui_->lblOTPSeed->setEnabled(false);
    ui_->lblOTPUrl->setEnabled(false);
    ui_->lblOTPEvery->setEnabled(false);
    ui_->cbShowOTP->setEnabled(false);
  } else {
    if (ui_->rbHound->isChecked()) {
      if (ui_->OTPUrl->text().isEmpty())
      {
        ui_->OTPUrl->setText(FoxVerifier::default_url());
      }
      ui_->OTPUrl->setEnabled(true);
      ui_->lblOTPUrl->setEnabled(true);
      ui_->cbShowOTP->setEnabled(true);
    } else {
      ui_->OTPUrl->setEnabled(false);
      ui_->lblOTPUrl->setEnabled(false);
    }
    if (ui_->rbFox->isChecked()) {
      ui_->sbOTPinterval->setEnabled(true);
      ui_->OTPSeed->setEnabled(true);
      ui_->lblOTPSeed->setEnabled(true);
      ui_->lblOTPEvery->setEnabled(true);
      ui_->cbShowOTP->setEnabled(false);
    } else {
      ui_->OTPSeed->setEnabled(false);
      ui_->lblOTPSeed->setEnabled(false);
      ui_->lblOTPEvery->setEnabled(false);
      ui_->sbOTPinterval->setEnabled(false);
    }
  }
}
void Configuration::impl::on_OTPUrl_textEdited (QString const& url){
    auto text = url;
    if (text.size() == 0)
    {
      ui_->OTPUrl->setText(FoxVerifier::default_url());
    }
}
void Configuration::impl::on_OTPSeed_textEdited (QString const& url){
    ui_->OTPSeed->setText(url.toUpper());
}

void Configuration::impl::on_Field_Day_Exchange_editingFinished ()
{
  QString text = ui_->Field_Day_Exchange->text().toUpper();
  auto class_pos = text.indexOf (QRegularExpression {R"([A-H])"});
  if (class_pos >= 0 && text.size () >= class_pos + 2 && text.at (class_pos + 1) != QChar {' '})
    {
      text.insert (class_pos + 1, QChar {' '});
    }
  ui_->Field_Day_Exchange->setText (text);
}

void Configuration::impl::on_RTTY_Exchange_editingFinished ()
{
  ui_->RTTY_Exchange->setText (ui_->RTTY_Exchange->text ().toUpper ());
}

void Configuration::impl::on_Contest_Name_editingFinished ()
{
  ui_->Contest_Name->setText (ui_->Contest_Name->text ().toUpper ());
}

void Configuration::impl::on_cbSortAlphabetically_clicked (bool)
{
  sortAlphabetically_ = ui_->cbSortAlphabetically->isChecked();
}

void Configuration::impl::on_cbHideCARD_clicked (bool)
{
  hideCARD_ = ui_->cbHideCARD->isChecked();
}

void Configuration::impl::on_Blacklist1_editingFinished ()
{
  ui_->Blacklist1->setText (ui_->Blacklist1->text ().toUpper ());
}

void Configuration::impl::on_Blacklist2_editingFinished ()
{
  ui_->Blacklist2->setText (ui_->Blacklist2->text ().toUpper ());
}

void Configuration::impl::on_Blacklist3_editingFinished ()
{
  ui_->Blacklist3->setText (ui_->Blacklist3->text ().toUpper ());
}

void Configuration::impl::on_Blacklist4_editingFinished ()
{
  ui_->Blacklist4->setText (ui_->Blacklist4->text ().toUpper ());
}

void Configuration::impl::on_Blacklist5_editingFinished ()
{
  ui_->Blacklist5->setText (ui_->Blacklist5->text ().toUpper ());
}

void Configuration::impl::on_Blacklist6_editingFinished ()
{
  ui_->Blacklist6->setText (ui_->Blacklist6->text ().toUpper ());
}

void Configuration::impl::on_Blacklist7_editingFinished ()
{
  ui_->Blacklist7->setText (ui_->Blacklist7->text ().toUpper ());
}

void Configuration::impl::on_Blacklist8_editingFinished ()
{
  ui_->Blacklist8->setText (ui_->Blacklist8->text ().toUpper ());
}

void Configuration::impl::on_Blacklist9_editingFinished ()
{
  ui_->Blacklist9->setText (ui_->Blacklist9->text ().toUpper ());
}

void Configuration::impl::on_Blacklist10_editingFinished ()
{
  ui_->Blacklist10->setText (ui_->Blacklist10->text ().toUpper ());
}

void Configuration::impl::on_Blacklist11_editingFinished ()
{
  ui_->Blacklist11->setText (ui_->Blacklist11->text ().toUpper ());
}

void Configuration::impl::on_Blacklist12_editingFinished ()
{
  ui_->Blacklist12->setText (ui_->Blacklist12->text ().toUpper ());
}

void Configuration::impl::on_Whitelist1_editingFinished ()
{
  ui_->Whitelist1->setText (ui_->Whitelist1->text ().toUpper ());
}

void Configuration::impl::on_Whitelist2_editingFinished ()
{
  ui_->Whitelist2->setText (ui_->Whitelist2->text ().toUpper ());
}

void Configuration::impl::on_Whitelist3_editingFinished ()
{
  ui_->Whitelist3->setText (ui_->Whitelist3->text ().toUpper ());
}

void Configuration::impl::on_Whitelist4_editingFinished ()
{
  ui_->Whitelist4->setText (ui_->Whitelist4->text ().toUpper ());
}

void Configuration::impl::on_Whitelist5_editingFinished ()
{
  ui_->Whitelist5->setText (ui_->Whitelist5->text ().toUpper ());
}

void Configuration::impl::on_Whitelist6_editingFinished ()
{
  ui_->Whitelist6->setText (ui_->Whitelist6->text ().toUpper ());
}

void Configuration::impl::on_Whitelist7_editingFinished ()
{
  ui_->Whitelist7->setText (ui_->Whitelist7->text ().toUpper ());
}

void Configuration::impl::on_Whitelist8_editingFinished ()
{
  ui_->Whitelist8->setText (ui_->Whitelist8->text ().toUpper ());
}

void Configuration::impl::on_Whitelist9_editingFinished ()
{
  ui_->Whitelist9->setText (ui_->Whitelist9->text ().toUpper ());
}

void Configuration::impl::on_Whitelist10_editingFinished ()
{
  ui_->Whitelist10->setText (ui_->Whitelist10->text ().toUpper ());
}

void Configuration::impl::on_Whitelist11_editingFinished ()
{
  ui_->Whitelist11->setText (ui_->Whitelist11->text ().toUpper ());
}

void Configuration::impl::on_Whitelist12_editingFinished ()
{
  ui_->Whitelist12->setText (ui_->Whitelist12->text ().toUpper ());
}

void Configuration::impl::on_Pass1_editingFinished ()
{
  ui_->Pass1->setText (ui_->Pass1->text ().toUpper ());
}

void Configuration::impl::on_Pass2_editingFinished ()
{
  ui_->Pass2->setText (ui_->Pass2->text ().toUpper ());
}

void Configuration::impl::on_Pass3_editingFinished ()
{
  ui_->Pass3->setText (ui_->Pass3->text ().toUpper ());
}

void Configuration::impl::on_Pass4_editingFinished ()
{
  ui_->Pass4->setText (ui_->Pass4->text ().toUpper ());
}

void Configuration::impl::on_Pass5_editingFinished ()
{
  ui_->Pass5->setText (ui_->Pass5->text ().toUpper ());
}

void Configuration::impl::on_Pass6_editingFinished ()
{
  ui_->Pass6->setText (ui_->Pass6->text ().toUpper ());
}

void Configuration::impl::on_Pass7_editingFinished ()
{
  ui_->Pass7->setText (ui_->Pass7->text ().toUpper ());
}

void Configuration::impl::on_Pass8_editingFinished ()
{
  ui_->Pass8->setText (ui_->Pass8->text ().toUpper ());
}

void Configuration::impl::on_Pass9_editingFinished ()
{
  ui_->Pass9->setText (ui_->Pass9->text ().toUpper ());
}

void Configuration::impl::on_Pass10_editingFinished ()
{
  ui_->Pass10->setText (ui_->Pass10->text ().toUpper ());
}

void Configuration::impl::on_Pass11_editingFinished ()
{
  ui_->Pass11->setText (ui_->Pass11->text ().toUpper ());
}

void Configuration::impl::on_Pass12_editingFinished ()
{
  ui_->Pass12->setText (ui_->Pass12->text ().toUpper ());
}

void Configuration::impl::on_Territory1_editingFinished ()
{
  ui_->Territory1->setText (ui_->Territory1->text ());
}

void Configuration::impl::on_Territory2_editingFinished ()
{
  ui_->Territory2->setText (ui_->Territory2->text ());
}

void Configuration::impl::on_Territory3_editingFinished ()
{
  ui_->Territory3->setText (ui_->Territory3->text ());
}

void Configuration::impl::on_Territory4_editingFinished ()
{
  ui_->Territory4->setText (ui_->Territory4->text ());
}

void Configuration::impl::on_highlight_orange_callsigns_editingFinished ()
{
  ui_->highlight_orange_callsigns->setText (ui_->highlight_orange_callsigns->text ().toUpper ());
}

void Configuration::impl::on_highlight_blue_callsigns_editingFinished ()
{
  ui_->highlight_blue_callsigns->setText (ui_->highlight_blue_callsigns->text ().toUpper ());
}

void Configuration::impl::dismiss_rig_message ()
{
  if (!rig_message_) return;
  auto * previous = rig_message_.data ();
  rig_message_.clear ();
  previous->hide ();
  previous->deleteLater ();
}

MessageBox * Configuration::impl::make_rig_message (QString const& title, QString const& info, bool confirm)
{
  dismiss_rig_message ();
  auto * box = new MessageBox {confirm ? MessageBox::Question : MessageBox::Critical, title,
                              confirm ? MessageBox::Yes | MessageBox::No : MessageBox::StandardButtons {MessageBox::Ok}, this};
  box->setInformativeText (info);
  box->setAttribute (Qt::WA_DeleteOnClose);
  rig_message_ = box;
  return box;
}

bool Configuration::impl::have_rig (bool /*show_error*/)
{
  // The failure handler already notifies Settings or the main window.
  // Never open a second dialog on the hidden configuration widget.
  open_rig ();
  return rig_active_;
}

bool Configuration::impl::open_rig (bool force, QString * open_error)
{
  dismiss_rig_message ();
  auto result = false;

  auto const rig_data = gather_rig_data ();
  if (force || !rig_active_ || rig_data != saved_rig_params_)
    {
      try
        {
          if (is_tci_ && rig_active_ && tci_audio_) restart_tci_device_ = true;
          close_rig ();

          // create a new Transceiver object
          auto rig = transceiver_factory_.create (rig_data, transceiver_thread_);
          cached_rig_state_ = Transceiver::TransceiverState {};

          // hook up Configuration transceiver control signals to Transceiver slots
          //
          // these connections cross the thread boundary
          rig_connections_ << connect (this, &Configuration::impl::set_transceiver,
                                       rig.get (), &Transceiver::set);

          // hook up Transceiver signals to Configuration signals
          //
          // these connections cross the thread boundary
          rig_connections_ << connect (rig.get (), &Transceiver::resolution, this, [=] (int resolution) {
              rig_resolution_ = resolution;
            });
          rig_connections_ << connect (rig.get (), &Transceiver::tciframeswritten, this, &Configuration::impl::handle_transceiver_tciframeswritten);
          rig_connections_ << connect (rig.get (), &Transceiver::tci_mod_active, this, &Configuration::impl::handle_transceiver_tci_mod_active);
          rig_connections_ << connect (rig.get (), &Transceiver::update, this, &Configuration::impl::handle_transceiver_update);
          rig_connections_ << connect (rig.get (), &Transceiver::failure, this, &Configuration::impl::handle_transceiver_failure);

          // setup thread safe startup and close down semantics
          rig_connections_ << connect (this, &Configuration::impl::start_transceiver, rig.get (), &Transceiver::start);
          rig_connections_ << connect (this, &Configuration::impl::stop_transceiver, rig.get (), &Transceiver::stop);
          rig_connections_ << connect (this, &Configuration::impl::send_morse_to_rig, rig.get (), &Transceiver::send_morse);

          auto p = rig.release ();	// take ownership

          // schedule destruction on thread quit
          connect (transceiver_thread_, &QThread::finished, p, &QObject::deleteLater);

          // schedule eventual destruction for non-closing situations
          //
          // must   be   queued    connection   to   avoid   premature
          // self-immolation  since finished  signal  is  going to  be
          // emitted from  the object that  will get destroyed  in its
          // own  stop  slot  i.e.  a   same  thread  signal  to  slot
          // connection which by  default will be reduced  to a method
          // function call.
          connect (p, &Transceiver::finished, p, &Transceiver::deleteLater, Qt::QueuedConnection);

          ui_->test_CAT_push_button->setStyleSheet ({});
          ui_->test_CAT_push_button->setText("Test CAT");    //avt 2/10/26
          rig_active_ = true;
          LOG_TRACE ("emitting startup_transceiver");
          Q_EMIT start_transceiver (++transceiver_command_number_); // start rig on its thread
          if(is_tci_) rig_params_ = gather_rig_data ();
          result = true;
        }
      catch (std::exception const& e)
        {
          qDebug() << "Configuration::impl::open_rig failed with error " << e.what();
          if (open_error)
            {
              // The caller will present the error after the dialog transition.
              reset_failed_rig ();
              *open_error = QString::fromUtf8 (e.what ());
            }
          else
            handle_transceiver_failure (e.what ());
        }

      saved_rig_params_ = rig_data;
      rig_changed_ = true;
    }
  else
    {
      result = true;
    }
  return result;
}

void Configuration::impl::set_cached_mode ()
{
  MODE mode {Transceiver::UNK};
  if (transceiver_mode_override_ != Transceiver::UNK)
    {
      mode = transceiver_mode_override_;
    }
  else
    {
  // override cache mode with what we want to enforce which includes
  // UNK (unknown) where we want to leave the rig mode untouched
      switch (data_mode_)
        {
        case data_mode_USB: mode = Transceiver::USB; break;
        case data_mode_data: mode = Transceiver::DIG_U; break;
        default: break;
        }
    }

  cached_rig_state_.mode (mode);
}

void Configuration::impl::transceiver_frequency (Frequency f)
{
  cached_rig_state_.online (true); // we want the rig online
  set_cached_mode ();

  // apply any offset & calibration
  // we store the offset here for use in feedback from the rig, we
  // cannot absolutely determine if the offset should apply but by
  // simply picking an offset when the Rx frequency is set and
  // sticking to it we get sane behaviour
  current_offset_ = stations_.offset (f);
  cached_rig_state_.frequency (apply_calibration (f + current_offset_));

  // qDebug () << "Configuration::impl::transceiver_frequency: n:" << transceiver_command_number_ + 1 << "f:" << f;
  if (should_trace_transceiver_state (cached_rig_state_))
    {
      LOG_TRACE ("emitting set_transceiver: requested state:" << cached_rig_state_);
    }
  Q_EMIT set_transceiver (cached_rig_state_, ++transceiver_command_number_);
}

void Configuration::impl::transceiver_tx_frequency (Frequency f)
{
  Q_ASSERT (!f || split_mode ());
  if (split_mode ())
    {
      cached_rig_state_.online (true); // we want the rig online
      set_cached_mode ();
      cached_rig_state_.split (f);
      cached_rig_state_.tx_frequency (f);

      // lookup offset for tx and apply calibration
      if (f)
        {
          // apply and offset and calibration
          // we store the offset here for use in feedback from the
          // rig, we cannot absolutely determine if the offset should
          // apply but by simply picking an offset when the Rx
          // frequency is set and sticking to it we get sane behaviour
          current_tx_offset_ = stations_.offset (f);
          cached_rig_state_.tx_frequency (apply_calibration (f + current_tx_offset_));
        }

      // qDebug () << "Configuration::impl::transceiver_tx_frequency: n:" << transceiver_command_number_ + 1 << "f:" << f;
      if (should_trace_transceiver_state (cached_rig_state_))
        {
          LOG_TRACE ("emitting set_transceiver: requested state:" << cached_rig_state_);
        }
      Q_EMIT set_transceiver (cached_rig_state_, ++transceiver_command_number_);
    }
}

void Configuration::impl::transceiver_mode (MODE m)
{
  cached_rig_state_.online (true); // we want the rig online
  cached_rig_state_.mode (m);
  // qDebug () << "Configuration::impl::transceiver_mode: n:" << transceiver_command_number_ + 1 << "m:" << m;
  if (should_trace_transceiver_state (cached_rig_state_))
    {
      LOG_TRACE ("emitting set_transceiver: requested state:" << cached_rig_state_);
    }
  Q_EMIT set_transceiver (cached_rig_state_, ++transceiver_command_number_);
}

void Configuration::impl::set_transceiver_mode_override (MODE m)
{
  transceiver_mode_override_ = m;
  cached_rig_state_.online (true); // we want the rig online
  set_cached_mode ();
  if (should_trace_transceiver_state (cached_rig_state_))
    {
      LOG_TRACE ("emitting set_transceiver override: requested state:" << cached_rig_state_);
    }
  Q_EMIT set_transceiver (cached_rig_state_, ++transceiver_command_number_);
}

void Configuration::impl::transceiver_ptt (bool on)
{
  cached_rig_state_.online (true); // we want the rig online
  set_cached_mode ();
  cached_rig_state_.ptt (on);
  // qDebug () << "Configuration::impl::transceiver_ptt: n:" << transceiver_command_number_ + 1 << "on:" << on;
  if (should_trace_transceiver_state (cached_rig_state_))
    {
      LOG_TRACE ("emitting set_transceiver: requested state:" << cached_rig_state_);
    }
  Q_EMIT set_transceiver (cached_rig_state_, ++transceiver_command_number_);
}

void Configuration::impl::transceiver_send_morse (QString const& text, int wpm)
{
  cached_rig_state_.online (true);
  Q_EMIT send_morse_to_rig (text, wpm);   // -> Transceiver::send_morse (thread del rig)
}

void Configuration::impl::transceiver_audio (bool on)
{
  cached_rig_state_.online (true); // we want the rig online
  set_cached_mode ();
  if (cached_rig_state_.audio() != on)
  {
    cached_rig_state_.audio (on);
//    printf("%s(%0.1f) Configuration #:%d audio: %d\n",QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),transceiver_command_number_+1,on);
    Q_EMIT set_transceiver (cached_rig_state_, ++transceiver_command_number_);
  }
}

void Configuration::impl::transceiver_tune (bool on)
{
  cached_rig_state_.online (true); // we want the rig online
  set_cached_mode ();
  //cached_rig_state_.ptt (on);
  cached_rig_state_.tune (on);
  // qDebug () << "Configuration::impl::transceiver_ptt: n:" << transceiver_command_number_ + 1 << "on:" << on;
  if (should_trace_transceiver_state (cached_rig_state_))
    {
      LOG_TRACE ("emitting set_transceiver: requested state:" << cached_rig_state_);
    }
  Q_EMIT set_transceiver (cached_rig_state_, ++transceiver_command_number_);
}


void Configuration::impl::transceiver_period (double period)
{
  cached_rig_state_.online (true); // we want the rig online
  set_cached_mode ();
  if (cached_rig_state_.period() != period)
  {
//    printf("%s(%0.1f) Configuration #:%d period: %0.1f cached: %0.1f\n",QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),transceiver_command_number_+1,period,cached_rig_state_.period());
    cached_rig_state_.period (period);
    Q_EMIT set_transceiver (cached_rig_state_, ++transceiver_command_number_);
  }
}

void Configuration::impl::transceiver_blocksize (qint32 blocksize)
{
  cached_rig_state_.online (true); // we want the rig online
  set_cached_mode ();
  if (cached_rig_state_.blocksize() != blocksize)
  {
//    printf("%s(%0.1f) Configuration #:%d blocksize: %d cached:%d\n",QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),transceiver_command_number_+1,blocksize,cached_rig_state_.blocksize());
    cached_rig_state_.blocksize (blocksize);
    Q_EMIT set_transceiver (cached_rig_state_, ++transceiver_command_number_);
  }
}

void Configuration::impl::transceiver_spread (double spread)
{
  cached_rig_state_.online (true); // we want the rig online
  set_cached_mode ();
  if (cached_rig_state_.spread() != spread)
  {
//    printf("%s(%0.1f) Configuration #:%d spread: %0.1f cached: %0.1f\n",QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),transceiver_command_number_+1,spread,cached_rig_state_.spread());
    cached_rig_state_.spread (spread);
    Q_EMIT set_transceiver (cached_rig_state_, ++transceiver_command_number_);
  }
}

void Configuration::impl::transceiver_nsym (int nsym)
{
  cached_rig_state_.online (true); // we want the rig online
  set_cached_mode ();
  if (cached_rig_state_.nsym() != nsym)
  {
//    printf("%s(%0.1f) Configuration #:%d nsym: %d cached:%d\n",QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),transceiver_command_number_+1,nsym,cached_rig_state_.nsym());
    cached_rig_state_.nsym (nsym);
    Q_EMIT set_transceiver (cached_rig_state_, ++transceiver_command_number_);
  }
}

void Configuration::impl::transceiver_trfrequency (double trfrequency)
{
  cached_rig_state_.online (true); // we want the rig online
  set_cached_mode ();
  if (cached_rig_state_.trfrequency() != trfrequency)
  {
//    printf("%s(%0.1f) Configuration #:%d trfrequency: %0.1f cached: %0.1f\n",QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),transceiver_command_number_+1,trfrequency,cached_rig_state_.trfrequency());
    cached_rig_state_.trfrequency (trfrequency);
    Q_EMIT set_transceiver (cached_rig_state_, ++transceiver_command_number_);
  }
}

void Configuration::impl::transceiver_txvolume (double txvolume)
{
  cached_rig_state_.online (true); // we want the rig online
  set_cached_mode ();
  if (cached_rig_state_.txvolume() != txvolume)
  {
//    printf("%s(%0.1f) Configuration #:%d txvolume: %0.1f cached: %0.1f\n",QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),transceiver_command_number_+1,txvolume,cached_rig_state_.txvolume());
    cached_rig_state_.txvolume (txvolume);
    Q_EMIT set_transceiver (cached_rig_state_, ++transceiver_command_number_);
  }
}

void Configuration::impl::transceiver_volume (double volume)
{
  cached_rig_state_.online (true); // we want the rig online
  set_cached_mode ();
  if (cached_rig_state_.volume() != volume)
  {
    //printf("In Configuration::transceiver_volume, volume: %f cached: %f\n",volume,cached_rig_state_.volume());
    cached_rig_state_.volume (volume);
    Q_EMIT set_transceiver (cached_rig_state_, ++transceiver_command_number_);
  }
}

void Configuration::impl::transceiver_modulator_start (QString jtmode, unsigned symbolslength, double framespersymbol, double frequency, double tonespacing, bool synchronize, bool fastmode, double dbsnr, double trperiod)
{
  cached_rig_state_.online (true); // we want the rig online
  set_cached_mode ();
  if (!cached_rig_state_.tx_audio())
  {
    cached_rig_state_.tx_audio (true);
    cached_rig_state_.symbolslength (symbolslength);
    cached_rig_state_.framespersymbol (framespersymbol);
    cached_rig_state_.trfrequency (frequency);
    cached_rig_state_.tonespacing (tonespacing);
    cached_rig_state_.synchronize (synchronize);
    cached_rig_state_.dbsnr (dbsnr);
    cached_rig_state_.trperiod (trperiod);
    cached_rig_state_.jtmode(jtmode);
    cached_rig_state_.fastmode(fastmode);
    //    printf("%s(%0.1f) Configuration #:%d modulator_start: symbolslength=%d framespersymbol=%0.1f frequency=%0.1f tonespacing=%0.1f synchronize= %d dbsnr=%0.1f trperiod=%0.1f\n",QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),transceiver_command_number_+1,symbolslength,framespersymbol,frequency,tonespacing,synchronize,dbsnr,trperiod);
    Q_EMIT set_transceiver (cached_rig_state_, ++transceiver_command_number_);
  }
//  else printf("%s(%0.1f) Configuration modulator_start: WAS ALLREADY RUNNING\n",QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str());
}

void Configuration::impl::transceiver_modulator_stop (bool on)
{
  cached_rig_state_.online (true); // we want the rig online
  set_cached_mode ();
  if (cached_rig_state_.tx_audio())
  {
    cached_rig_state_.tx_audio (false);
    cached_rig_state_.quick (on);
//    printf("%s(%0.1f) Configuration #:%d modulator_stop: quick=%d\n",QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),transceiver_command_number_+1,on);
    Q_EMIT set_transceiver (cached_rig_state_, ++transceiver_command_number_);
  }
//  else printf("%s(%0.1f) Configuration modulator_stop: WAS NOT RUNNING\n",QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str());
}

void Configuration::impl::sync_transceiver (bool /*force_signal*/)
{
  // pass this on as cache must be ignored
  // Q_EMIT sync (force_signal);
}

void Configuration::impl::handle_transceiver_tciframeswritten (qint64 count)
{
  Q_EMIT self_->transceiver_TCIframesWritten (count);
}

void Configuration::impl::handle_transceiver_tci_mod_active (bool on)
{
  Q_EMIT self_->transceiver_TCImodActive (on);
}

void Configuration::impl::handle_leavingSettings ()
{
  Q_EMIT self_->leavingSettings (true);
}

void Configuration::impl::handle_transceiver_update (TransceiverState const& state,
                                                     unsigned sequence_number)
{
  LOG_TRACE ("#: " << sequence_number << ' ' << state);

  // only follow rig on some information, ignore other stuff
  cached_rig_state_.online (state.online ());
  cached_rig_state_.frequency (state.frequency ());
  if(!is_tci_) cached_rig_state_.mode (state.mode ());  //was not present in jtdx
  cached_rig_state_.split (state.split ());

  if (state.online ())
    {
      ui_->test_PTT_push_button->setChecked (state.ptt ());
      ui_->test_PTT_push_button->setText(state.ptt () ? "PTT test successful" : "Test PTT");       //avt 2/10/26

      if (isVisible ())
        {
          ui_->test_CAT_push_button->setStyleSheet ("QPushButton {background-color: green;}");
          ui_->test_CAT_push_button->setText("CAT test successful");    //avt 2/10/26

          auto const& rig = ui_->rig_combo_box->currentText ();
          auto ptt_method = static_cast<TransceiverFactory::PTTMethod> (ui_->PTT_method_button_group->checkedId ());
          auto CAT_PTT_enabled = transceiver_factory_.has_CAT_PTT (rig);
          ui_->test_PTT_push_button->setEnabled ((TransceiverFactory::PTT_method_CAT == ptt_method && CAT_PTT_enabled)
                                                 || TransceiverFactory::PTT_method_DTR == ptt_method
                                                 || TransceiverFactory::PTT_method_RTS == ptt_method);
        }
    }
  else
    {
      if (is_tci_) {
      	if (sequence_number == transceiver_command_number_)  close_rig (); 
      }
      else close_rig();
    }

  // pass on to clients if current command is processed
  if (sequence_number == transceiver_command_number_)
    {
      TransceiverState reported_state {state};
      // take off calibration & offset
      reported_state.frequency (remove_calibration (reported_state.frequency ()) - current_offset_);

      if (reported_state.tx_frequency ())
        {
          // take off calibration & offset
          reported_state.tx_frequency (remove_calibration (reported_state.tx_frequency ()) - current_tx_offset_);
        }

      Q_EMIT self_->transceiver_update (reported_state);
    }
}

void Configuration::impl::reset_failed_rig ()
{
  close_rig ();
  ui_->test_PTT_push_button->setChecked (false);
  ui_->test_PTT_push_button->setText ("Test PTT");
}

void Configuration::impl::handle_transceiver_failure (QString const& reason)
{
  LOG_ERROR ("handle_transceiver_failure: reason: " << reason);
  qDebug() << "Configuration::impl::handle_transceiver_failure called with reason: " << reason << "\n";
  reset_failed_rig ();

  if (isVisible ())
    {
      make_rig_message (tr ("Rig failure"), reason)->showNonModal ();
    }
  else
    {
      // pass on if our dialog isn't active
      Q_EMIT self_->transceiver_failure (reason);
    }
}

void Configuration::impl::close_rig ()
{
  ui_->test_PTT_push_button->setEnabled (false);

  // revert to no rig configured
  if (rig_active_)
    {
      ui_->test_CAT_push_button->setStyleSheet ("QPushButton {background-color: red;}");
      ui_->test_CAT_push_button->setText("Test CAT");    //avt 2/10/26
      LOG_TRACE ("emitting stop_transceiver");
      Q_EMIT stop_transceiver ();
      if (is_tci_) QThread::msleep (100);
      for (auto const& connection: rig_connections_)
        {
          disconnect (connection);
        }
      rig_connections_.clear ();
      rig_active_ = false;
    }
}

namespace
{
QList<QAudioDevice> available_audio_devices (QAudioDevice::Mode mode)
{
  return mode == QAudioDevice::Input ? QMediaDevices::audioInputs () : QMediaDevices::audioOutputs ();
}

QList<QVariant> supported_audio_channel_counts (QAudioDevice const& device)
{
  QList<QVariant> channel_counts;
  for (int channel_count = device.minimumChannelCount (); channel_count <= device.maximumChannelCount (); ++channel_count)
    {
      channel_counts.append (channel_count);
    }
  if (channel_counts.isEmpty ())
    {
      auto preferred_channels = device.preferredFormat ().channelCount ();
      if (preferred_channels > 0)
        {
          channel_counts.append (preferred_channels);
        }
    }
  return channel_counts;
}
}

// find the audio device that matches the specified name, also
// populate into the selection combo box with any devices we find in
// the search
QAudioDevice Configuration::impl::find_audio_device (QAudioDevice::Mode mode, QComboBox * combo_box
                                                     , QString const& device_name)
{
  if (device_name.size ())
    {
      Q_EMIT self_->enumerating_audio_devices ();
      auto const devices = available_audio_devices (mode);
      Q_FOREACH (auto const& p, devices)
        {
          if (p.description () == device_name)
            {
              auto channel_counts = supported_audio_channel_counts (p);
              combo_box->insertItem (0, device_name, QVariant::fromValue (audio_info_type {p, channel_counts}));
              combo_box->setCurrentIndex (0);
              return p;
            }
        }
      // insert a place holder for the not found device
      if(!tci_audio_) combo_box->insertItem (0, device_name + " (" + tr ("Not found", "audio device missing") + ")", QVariant::fromValue (audio_info_type {}));
      else {
          combo_box->insertItem (0, "TCI audio", QVariant::fromValue (audio_info_type {}));
      }
      combo_box->setCurrentIndex (0);
    }
  return {};
}

// load the available audio devices into the selection combo box
void Configuration::impl::load_audio_devices(QAudioDevice::Mode mode, QComboBox * combo_box, QAudioDevice * device)
{
    QString selected_device_name = combo_box->currentText(); // Get the currently selected item text
    combo_box->clear();

    Q_EMIT self_->enumerating_audio_devices();
    auto const devices = available_audio_devices(mode);

    printf ("rig_active_ is: %d and tci_audio_ is %d\n", rig_active_, tci_audio_);
    qDebug () << "qDebug says rig_active_ is: " << rig_active_ << '\n';
    qDebug () << "qDebug says tci_audio_ is: " << tci_audio_ << '\n';
    int current_index = -1;
    if (is_tci_ && tci_audio_) {
          QList<QVariant> channel_counts;
          channel_counts.append (1);
          combo_box->addItem ("TCI audio", channel_counts);
          current_index = 0;
          return;
    }

    // Use a vector to store device names and associated audio_info_type
    std::vector<std::pair<QString, audio_info_type>> device_items;

    Q_FOREACH(auto const& p, devices)
    {
#ifndef WIN32
        if (hideCARD_ && p.description().contains("CARD=")) {
            continue; // skip ALSA devices on Linux -- we never use them
        }
#endif
        auto channel_counts = supported_audio_channel_counts (p);

        audio_info_type info = qMakePair(p, channel_counts);
        device_items.emplace_back(p.description(), info);
    }

    // Sort the device items by device name
    if (sortAlphabetically_) {
      std::sort(device_items.begin(), device_items.end(), [](const std::pair<QString, audio_info_type>& a, const std::pair<QString, audio_info_type>& b) {
          return a.first.toLower() < b.first.toLower();
      });
    }

    // Add the sorted items back to the combo box
    for (int i = 0; i < static_cast<int>(device_items.size()); ++i)
    {
        const auto& item = device_items[i];
        combo_box->addItem(item.first, QVariant::fromValue(item.second));

        // Match the device name with the currently selected combo box item
        if (device->description() == item.first || selected_device_name == item.first)
        {
            current_index = i;
            combo_box->setCurrentIndex(current_index);
        }
    }
}


// load the available network interfaces into the selection combo box
void Configuration::impl::load_network_interfaces (CheckableItemComboBox * combo_box, QStringList current)
{
  combo_box->clear ();
  bool const default_to_all_multicast_interfaces =
      current.isEmpty () && is_multicast_address (QHostAddress {ui_->udp_server_line_edit->text ().trimmed ()});
  QStringList available_interface_names;
  for (auto const& net_if : QNetworkInterface::allInterfaces ())
    {
      auto flags = net_if.flags ();
      bool is_up = flags.testFlag (QNetworkInterface::IsUp);
      bool can_multicast = flags.testFlag (QNetworkInterface::CanMulticast);
      bool is_loopback = flags.testFlag (QNetworkInterface::IsLoopBack);
      bool selected = current.contains (net_if.name ());
      bool usable = (is_up && can_multicast) || is_loopback;

      // Keep selected interfaces visible even when they are temporarily
      // unavailable, so users do not lose their choice mid-session.
      if (usable || selected)
        {
          bool check_it = selected || (default_to_all_multicast_interfaces && usable);
          if (is_loopback)
            {
              loopback_interface_name_ = net_if.name ();
              if (!current.size ())
                {
                  check_it = default_to_all_multicast_interfaces || check_it;
                }
            }
          auto item = combo_box->addCheckItem (net_if.humanReadableName ()
                                               , net_if.name ()
                                               , check_it ? Qt::Checked : Qt::Unchecked);
          auto tip = QString {"name(index): %1(%2) - %3"}.arg (net_if.name ()).arg (net_if.index ())
                       .arg (is_up ? "Up" : "Down");
          tip += QString {"\nmulticast: %1"}.arg (can_multicast ? "yes" : "no");
          auto hw_addr = net_if.hardwareAddress ();
          if (hw_addr.size ())
            {
              tip += QString {"\nhw: %1"}.arg (net_if.hardwareAddress ());
            }
          auto aes = net_if.addressEntries ();
          if (aes.size ())
            {
              tip += "\naddresses:";
              for (auto const& ae : aes)
                {
                  tip += QString {"\n  ip: %1/%2"}.arg (ae.ip ().toString ()).arg (ae.prefixLength ());
                }
            }
          if (!usable)
            {
              item->setEnabled (false);
              tip += "\nstate: temporarily unavailable (kept because selected)";
            }
          item->setToolTip (tip);
          available_interface_names << net_if.name ();
        }
    }

  // Preserve stale selected entries if OS does not report them right now.
  for (auto const& if_name : current)
    {
      if (!available_interface_names.contains (if_name))
        {
          auto item = combo_box->addCheckItem (QString {"%1 (%2)"}.arg (if_name).arg (tr ("Not available"))
                                               , if_name
                                               , Qt::Checked);
          item->setEnabled (false);
          item->setToolTip (tr ("Interface not currently reported by OS; selection preserved."));
        }
    }
}

// get the select network interfaces from the selection combo box
void Configuration::impl::validate_network_interfaces (QString const& /*text*/)
{
  auto model = static_cast<QStandardItemModel *> (ui_->udp_interfaces_combo_box->model ());
  bool has_checked {false};
  int loopback_row {-1};
  for (int row = 0; row < model->rowCount (); ++row)
    {
      if (model->item (row)->data ().toString () == loopback_interface_name_)
        {
          loopback_row = row;
        }
      else if (Qt::Checked == model->item (row)->checkState ())
        {
          has_checked = true;
        }
    }
  if (loopback_row >= 0)
    {
      if (!has_checked)
        {
          model->item (loopback_row)->setCheckState (Qt::Checked);
        }
      model->item (loopback_row)->setEnabled (has_checked);
    }
}

// get the select network interfaces from the selection combo box
QStringList Configuration::impl::get_selected_network_interfaces (CheckableItemComboBox * combo_box)
{
  QStringList interfaces;
  auto model = static_cast<QStandardItemModel *> (combo_box->model ());
  for (int row = 0; row < model->rowCount (); ++row)
    {
      if (Qt::Checked == model->item (row)->checkState ())
        {
          interfaces << model->item (row)->data ().toString ();
        }
    }
  return interfaces;
}

// enable only the channels that are supported by the selected audio device
void Configuration::impl::update_audio_channels (QComboBox const * source_combo_box, int index, QComboBox * combo_box, bool allow_both)
{
  // disable all items
  for (int i (0); i < combo_box->count (); ++i)
    {
      combo_box->setItemData (i, combo_box_item_disabled, Qt::UserRole - 1);
    }

  Q_FOREACH (QVariant const& v
             , (source_combo_box->itemData (index).value<audio_info_type> ().second))
    {
      // enable valid options
      int n {v.toInt ()};
      if (2 == n)
        {
          combo_box->setItemData (AudioDevice::Left, combo_box_item_enabled, Qt::UserRole - 1);
          combo_box->setItemData (AudioDevice::Right, combo_box_item_enabled, Qt::UserRole - 1);
          if (allow_both)
            {
              combo_box->setItemData (AudioDevice::Both, combo_box_item_enabled, Qt::UserRole - 1);
            }
        }
      else if (1 == n)
        {
          combo_box->setItemData (AudioDevice::Mono, combo_box_item_enabled, Qt::UserRole - 1);
        }
    }

  auto is_enabled = [combo_box] (int channel_index)
    {
      return combo_box_item_disabled != combo_box->itemData (channel_index, Qt::UserRole - 1);
    };

  // If persisted settings point to an unsupported channel (e.g. "Both" on a
  // mono-only device), force a valid fallback so TX audio cannot stay silent.
  auto current_index = combo_box->currentIndex ();
  if (current_index < 0 || !is_enabled (current_index))
    {
      QList<int> preferred;
      if (allow_both)
        {
          preferred << AudioDevice::Both << AudioDevice::Mono << AudioDevice::Left << AudioDevice::Right;
        }
      else
        {
          preferred << AudioDevice::Mono << AudioDevice::Left << AudioDevice::Right;
        }

      for (auto const channel_index : preferred)
        {
          if (channel_index >= 0 && channel_index < combo_box->count () && is_enabled (channel_index))
            {
              combo_box->setCurrentIndex (channel_index);
              return;
            }
        }

      for (int i (0); i < combo_box->count (); ++i)
        {
          if (is_enabled (i))
            {
              combo_box->setCurrentIndex (i);
              return;
            }
        }
    }
}

void Configuration::impl::find_tab (QWidget * target)
{
  for (auto * parent = target->parentWidget (); parent; parent = parent->parentWidget ())
    {
      auto index = ui_->configuration_tabs->indexOf (parent);
      if (index != -1)
        {
          ui_->configuration_tabs->setCurrentIndex (index);
          break;
        }
    }
  target->setFocus ();
}

// load all the supported rig names into the selection combo box
void Configuration::impl::enumerate_rigs ()
{
  ui_->rig_combo_box->clear ();

  auto rigs = transceiver_factory_.supported_transceivers ();

  for (auto r = rigs.cbegin (); r != rigs.cend (); ++r)
    {
      if ("None" == r.key ())
        {
          // put None first
          ui_->rig_combo_box->insertItem (0, r.key (), r.value ().model_number_);
        }
      else
        {
          int i;
          for(i=1;i<ui_->rig_combo_box->count() && (r.key().toLower() > ui_->rig_combo_box->itemText(i).toLower());++i);
          if (i < ui_->rig_combo_box->count())  ui_->rig_combo_box->insertItem (i, r.key (), r.value ().model_number_);
          else ui_->rig_combo_box->addItem (r.key (), r.value ().model_number_);
        }
    }

  ui_->rig_combo_box->setCurrentText (rig_params_.rig_name);
}

void Configuration::impl::fill_port_combo_box(QComboBox* cb)
{
    auto current_text = cb->currentText();
    cb->clear();

    // Retrieve available ports and filter out ones with "NULL"
    QList<QSerialPortInfo> ports;
    foreach (const QSerialPortInfo &p, QSerialPortInfo::availablePorts())
    {
        if (!p.portName().contains("NULL")) // virtual serial port pairs
        {
            ports.append(p);
        }
    }

    // Sort ports by the numeric value of the port name, if possible
    std::sort(ports.begin(), ports.end(), [](const QSerialPortInfo& a, const QSerialPortInfo& b) {
        bool isANumeric = false;
        bool isBNumeric = false;
        int const aPortNumber = a.portName().mid(3).toInt(&isANumeric);
        int const bPortNumber = b.portName().mid(3).toInt(&isBNumeric);
        if (isANumeric && isBNumeric)
        {
            return aPortNumber < bPortNumber;
        }
        else if (isANumeric)
        {
            return true; // a comes before b
        }
        else if (isBNumeric)
        {
            return false; // b comes before a
        }
        else
        {
            return a.portName() < b.portName(); // Alphabetical order for non-numeric ports
        }
    });

    // Add sorted ports to the combo box
    for (const auto& p : ports)
    {
        // Remove possibly confusing Windows device path (OK because it gets added back by Hamlib)
        cb->addItem(p.systemLocation().remove(QRegularExpression{R"(^\\\\\.\\)"}));

        auto tip = QString{"%1 %2 %3"}.arg(p.manufacturer()).arg(p.serialNumber()).arg(p.description()).trimmed();
        if (tip.size())
        {
            cb->setItemData(cb->count() - 1, tip, Qt::ToolTipRole);
        }
    }

    cb->addItem("USB");
    cb->setItemData(cb->count() - 1, "Custom USB device", Qt::ToolTipRole);
    cb->setEditText(current_text);
}

auto Configuration::impl::apply_calibration (Frequency f) const -> Frequency
{
  if (frequency_calibration_disabled_) return f;
  return std::llround (calibration_.intercept
                       + (1. + calibration_.slope_ppm / 1.e6) * f);
}

auto Configuration::impl::remove_calibration (Frequency f) const -> Frequency
{
  if (frequency_calibration_disabled_) return f;
  return std::llround ((f - calibration_.intercept)
                       / (1. + calibration_.slope_ppm / 1.e6));
}

ENUM_QDATASTREAM_OPS_IMPL (Configuration, DataMode);
ENUM_QDATASTREAM_OPS_IMPL (Configuration, Type2MsgGen);

ENUM_CONVERSION_OPS_IMPL (Configuration, DataMode);
ENUM_CONVERSION_OPS_IMPL (Configuration, Type2MsgGen);
