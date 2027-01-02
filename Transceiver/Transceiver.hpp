#ifndef TRANSCEIVER_HPP__
#define TRANSCEIVER_HPP__

#include <iosfwd>
#include <functional>
#include <utility>

#include <boost/log/trivial.hpp>
#include <boost/log/sources/severity_channel_logger.hpp>

#include <QObject>
#include <QVariantMap>
#include <QVector>

#include "qt_helpers.hpp"
#include "Radio.hpp"

class QString;

//
// Abstract Transceiver Interface
//
//  This is  the minimal  generic interface  to a  rig as  required by
//  wsjtx.
//
// Responsibilities
//
//  Provides a  Qt slot  to set  the frequency, mode  and PTT  of some
//  transceiver. This is a Qt slot so  that it may be invoked across a
//  thread boundary.
//
//  Provides a synchronisation Qt slot  which should be implemented in
//  sub-classes in such a way that  normal operation of the rig is not
//  disturbed.  This  is  intended  to   be  use  to  poll  rig  state
//  periodically and changing  VFO to read the other  VFO frequency or
//  mode for  example should  not be  done since  the operator  may be
//  tuning the VFO at the time and would be surprised by an unprompted
//  VFO change.
//
//  Provides a control interface using Qt  slots to start and stop the
//  rig control and PTT connections.
//
//  These  are Qt  slots rather  than the  constructor and  destructor
//  because   it   is   expected   that   the   concrete   Transceiver
//  implementations will run in a  separate thread from where they are
//  constructed.
//
//  Qt signals are defined to notify clients of asynchronous rig state
//  changes and failures.  These can and are expected  to cross thread
//  boundaries.
//
//  A  signal   finished()  is   defined  that   concrete  Transceiver
//  implementations must emit when they are ripe for destruction. This
//  is  intended to  be  used  by clients  that  move the  Transceiver
//  instance to  a thread  and need  to use  QObject::deleteLater() to
//  safely dispose of the Transceiver instance. Implementations should
//  expect Qt  slot calls  after emitting  finished, it  is up  to the
//  implementation whether these slot invocations are ignored.
//
class Transceiver
  : public QObject
{
  Q_OBJECT

public:
  using Frequency = Radio::Frequency;
  using logger_type = boost::log::sources::severity_channel_logger_mt<boost::log::trivial::severity_level>;

protected:
  Transceiver (logger_type *, QObject * parent);
  logger_type& logger () const {return *logger_;}

public:
  virtual ~Transceiver () {}

  enum MODE {UNK, CW, CW_R, USB, LSB, FSK, FSK_R, DIG_U, DIG_L, AM, FM, DIG_FM};
  Q_ENUM (MODE)

  //
  // Aggregation of all of the rig and PTT state accessible via this
  // interface.
  //
  class TransceiverState
  {
  public:
    TransceiverState ()
      : online_ {false}
      , rx_frequency_ {0}
      , tx_frequency_ {0}
      , mode_ {UNK}
      , split_ {Split::unknown}
      , ptt_ {false}
      , audio_ {false}
      , tx_audio_ {false}
      , tune_ {false}
      , quick_ {false}
      , period_ {120.0}
      , blocksize_ {3456}
      , symbolslength_ {79}
      ,	framespersymbol_ {1920.0}
      ,	trfrequency_ {1500.0}
      ,	tonespacing_ {-3.0}
      ,	synchronize_ {true}
      ,	dbsnr_ {99.}
      ,	trperiod_ {60.0}
      ,	spread_ {0.0}
      ,	nsym_ {79}
      , volume_ {0}
      , txvolume_(0)
      , level_ {0}
      , power_ {0}
      , swr_ {0}
      , alc_ {0}
      , alc_valid_ {false}
      , level_valid_ {false}
      , vd_ {0}
      , vd_valid_ {false}
      , id_ {0}
      , id_valid_ {false}
      , pa_temp_ {0}
      , pa_temp_valid_ {false}
      , comp_ {0}
      , comp_valid_ {false}
      , rfpower_ {0}
      , rfpower_valid_ {false}
      , jtmode_ {"FT8"}  //w3sz tci
      , fastmode_ {false}  //w3sz tci
    {
    }

    bool online () const {return online_;}
    Frequency frequency () const {return rx_frequency_;}
    Frequency tx_frequency () const {return tx_frequency_;}
    bool split () const {return Split::on == split_;}
    MODE mode () const {return mode_;}
    bool ptt () const {return ptt_;}
    bool audio () const {return audio_;}
    bool tx_audio () const {return tx_audio_;}
    bool tune () const {return tune_;}
    bool quick () const {return quick_;}
    double period () const {return period_;}
    qint32 blocksize () const {return blocksize_;}
    unsigned symbolslength () const {return symbolslength_;}    
    double framespersymbol () const {return framespersymbol_;}
    double trfrequency () const {return trfrequency_;}
    double tonespacing () const {return tonespacing_;}
    bool synchronize () const {return synchronize_;}
    double dbsnr () const {return dbsnr_;}
    double trperiod () const {return trperiod_;}
    double spread () const {return spread_;}
    int nsym () const {return nsym_;}
    qreal volume () const {return volume_;}
    qreal txvolume () const {return txvolume_;}
    int level () const {return level_;}
    unsigned int power () const {return power_;}
    unsigned int swr () const {return swr_;}
    unsigned int alc () const {return alc_;}
    bool alc_valid () const {return alc_valid_;}
    // 1.0.581 — strumenti del finale. Ognuno con il suo "valido": una radio che
    // non ha il sensore non deve far comparire uno zero, che su una tensione di
    // alimentazione vorrebbe dire alimentatore spento.
    unsigned int vd () const {return vd_;}                 // centesimi di volt
    bool vd_valid () const {return vd_valid_;}
    unsigned int id () const {return id_;}                 // centesimi di ampere
    bool id_valid () const {return id_valid_;}
    int pa_temp () const {return pa_temp_;}                // decimi di grado
    bool pa_temp_valid () const {return pa_temp_valid_;}
    unsigned int comp () const {return comp_;}             // decimi di dB
    bool comp_valid () const {return comp_valid_;}
    unsigned int rfpower () const {return rfpower_;}       // millesimi di frazione
    bool rfpower_valid () const {return rfpower_valid_;}
    // Un S-meter mai letto vale 0, che sulla scala di Hamlib e' S9: senza
    // questa bandiera un rig che l'S-meter non ce l'ha sembrerebbe ricevere
    // un segnale pieno.
    bool level_valid () const {return level_valid_;}
    QString jtmode () const {return jtmode_;}  //w3sz tci
    bool fastmode () const {return fastmode_;}  //w3sz tci

    void online (bool state) {online_ = state;}
    void frequency (Frequency f) {rx_frequency_ = f;}
    void tx_frequency (Frequency f) {tx_frequency_ = f;}
    void split (bool state) {split_ = state ? Split::on : Split::off;}
    void mode (MODE m) {mode_ = m;}
    void ptt (bool state) {ptt_ = state;}
    // One-shot command metadata. Fake It copies this with the request, but
    // it is never part of the actual rig state or state comparisons.
    void guard_ptt_on (std::function<bool ()> valid) {ptt_guard_ = std::move (valid);}
    bool ptt_on_allowed () const {return !ptt_guard_ || ptt_guard_ ();}
    void audio (bool state) {audio_ = state;}
    void tx_audio (bool state) {tx_audio_ = state;}
    void tune (bool state) {tune_ = state;}
    void quick (bool state) {quick_ = state;}
    void period (double period) {period_ = period;}
    void blocksize (qint32 blocksize) {blocksize_ = blocksize;}
    void symbolslength (unsigned symbolslength) {symbolslength_ = symbolslength;}
    void framespersymbol (double framespersymbol) {framespersymbol_ = framespersymbol;}
    void trfrequency (double trfrequency) {trfrequency_ = trfrequency;}
    void tonespacing (double tonespacing) {tonespacing_ = tonespacing;}
    void synchronize (bool synchronize) {synchronize_ = synchronize;}
    void dbsnr (double dbsnr) {dbsnr_ = dbsnr;}
    void trperiod (double trperiod) {trperiod_ = trperiod;}
    void spread (double spread) {spread_ = spread;}
    void nsym (int nsym) {nsym_ = nsym;}
    void volume (qreal volume) {volume_ = volume;}
    void txvolume (qreal txvolume) {txvolume_ = txvolume;}
    void level (int strength) {level_ = strength; level_valid_ = true;}
    void level_invalid () {level_ = 0; level_valid_ = false;}
    void power (unsigned int mwpower) {power_ = mwpower;}
    void swr (unsigned int mswr) {swr_ = mswr;}
    void alc (unsigned int malc) {alc_ = malc;}
    void alc_valid (bool valid) {alc_valid_ = valid;}
    void vd (unsigned int hundredths) {vd_ = hundredths; vd_valid_ = true;}
    void vd_invalid () {vd_ = 0; vd_valid_ = false;}
    void id (unsigned int hundredths) {id_ = hundredths; id_valid_ = true;}
    void id_invalid () {id_ = 0; id_valid_ = false;}
    void pa_temp (int tenths) {pa_temp_ = tenths; pa_temp_valid_ = true;}
    void pa_temp_invalid () {pa_temp_ = 0; pa_temp_valid_ = false;}
    void comp (unsigned int tenths) {comp_ = tenths; comp_valid_ = true;}
    void comp_invalid () {comp_ = 0; comp_valid_ = false;}
    void rfpower (unsigned int thousandths) {rfpower_ = thousandths; rfpower_valid_ = true;}
    void rfpower_invalid () {rfpower_ = 0; rfpower_valid_ = false;}
    void jtmode(QString jtmode) {jtmode_ = jtmode;}  //w3sz tci
    void fastmode(bool fastmode) {fastmode_ = fastmode;}  //w3sz tci

  private:
    bool online_;
    Frequency rx_frequency_;
    Frequency tx_frequency_;    // 0 means use Rx
    MODE mode_;
    enum class Split {unknown, off, on} split_;
    bool ptt_;
    std::function<bool ()> ptt_guard_;
    bool audio_;
    bool tx_audio_;
    bool tune_;
    bool quick_;
    double period_;
    qint32 blocksize_;
    unsigned symbolslength_;
    double framespersymbol_;
    double trfrequency_;
    double tonespacing_;
    bool synchronize_;
    double dbsnr_;
    double trperiod_;
    double spread_;
    int nsym_;
    qreal volume_;
    qreal txvolume_;
    int level_;
    unsigned int power_;
    unsigned int swr_;
    unsigned int alc_;  // 1.0.323 — ALC meter 0..100 (TX)
    bool alc_valid_ {false};
    bool level_valid_ {false};
    unsigned int vd_ {0};       // 1.0.581 — tensione di finale, centesimi di V
    bool vd_valid_ {false};
    unsigned int id_ {0};       // corrente di finale, centesimi di A
    bool id_valid_ {false};
    int pa_temp_ {0};           // temperatura del finale, decimi di grado
    bool pa_temp_valid_ {false};
    unsigned int comp_ {0};     // compressione, decimi di dB
    bool comp_valid_ {false};
    unsigned int rfpower_ {0};  // manopola della potenza, millesimi di frazione
    bool rfpower_valid_ {false};
    QString jtmode_;  //w3sz tci
    bool fastmode_;  //w3sz tci

    // Don't forget to update the debug print and != operator if you
    // add more members here

    friend QDebug operator << (QDebug, TransceiverState const&);
    friend bool operator != (TransceiverState const&, TransceiverState const&);
    friend std::ostream& operator << (std::ostream&, Transceiver::TransceiverState const&);
  };

  //
  // The following  slots and signals are  expected to all run  in the
  // same thread which  is not necessarily the main GUI  thread. It is
  // up  to  the client  of  the  Transceiver  class to  organise  the
  // allocation to a thread and the lifetime of the object instances.
  //

  // Apply  state changes  to the  rig. The  sequence_number parameter
  // will  be included  in  any status  updates  generated after  this
  // transaction  is processed.  The sequence  number may  be used  to
  // ignore any status  updates until the results  of this transaction
  // have been processed thus avoiding any unwanted "ping-pong" due to
  // signals crossing in transit.
  Q_SLOT virtual void set (Transceiver::TransceiverState const&,
                           unsigned sequence_number) noexcept = 0;

  // Application CW leaves both VFOs and hardware split under operator control.
  // This is a runtime policy on the CAT thread, independent of the rig's mode.
  virtual void set_cw_mode_active (bool active) noexcept {cw_mode_active_ = active;}
  bool cw_mode_active () const noexcept {return cw_mode_active_;}

  // Connect and disconnect.
  Q_SLOT virtual void start (unsigned sequence_number) noexcept = 0;
  Q_SLOT virtual void stop () noexcept = 0;

  // Optional CAT capabilities belong to the generic interface rather than to
  // a concrete Hamlib implementation.  Decorators such as Fake It must not
  // hide controls that the wrapped backend supports.
  virtual bool supports_morse () const noexcept {return false;}
  virtual int morse_text_limit () const noexcept {return 0;}
  virtual bool uses_icom_morse_joins () const noexcept {return false;}
  virtual int morse_speed (bool /*write*/, int& /*wpm*/) {return -11;}
  virtual int stop_morse_checked () noexcept {return -11;}
  virtual QString send_morse_checked (QString const&, int)
  {
    return QStringLiteral ("The radio CAT CW keyer is unavailable");
  }

  virtual bool supports_atu_control () const noexcept {return false;}
  virtual bool request_atu_tune (QString * error)
  {
    if (error) *error = QStringLiteral ("ATU control is unavailable for this CAT backend");
    return false;
  }
  virtual bool request_atu_off (QString * error)
  {
    if (error) *error = QStringLiteral ("ATU control is unavailable for this CAT backend");
    return false;
  }
  virtual bool read_atu_state (bool * enabled, QString * error)
  {
    if (enabled) *enabled = false;
    if (error) *error = QStringLiteral ("ATU state is unavailable for this CAT backend");
    return false;
  }

  virtual bool supports_power_control () const noexcept {return false;}
  virtual bool request_power_on (QString * error)
  {
    if (error) *error = QStringLiteral ("Power control is unavailable for this CAT backend");
    return false;
  }
  virtual bool request_power_off (QString * error)
  {
    if (error) *error = QStringLiteral ("Power control is unavailable for this CAT backend");
    return false;
  }

  // Trasmissione CW: invia 'text' al keyer della radio a 'wpm' parole/min.
  // Default no-op: i transceiver che non supportano il keying CAT lo ignorano.
  Q_SLOT virtual void send_morse (QString const& /*text*/, int /*wpm*/) noexcept {}
  Q_SLOT virtual void stop_morse () noexcept {}

  //
  virtual QVariantMap voice_controls(QString const&, double, bool) { return {{"error", QStringLiteral("Voice CAT controls unavailable for this backend")}}; }

  // asynchronous status updates
  //

  // 0 - 1Hz
  // 1 - 10Hz rounded
  // -1 - 10Hz truncated
  // 2 - 100Hz rounded
  // -2 - 100Hz truncated
  Q_SIGNAL void resolution (int);

  // rig audio data transfer w3sz tci
  Q_SIGNAL void tciframeswritten (qint64);
  Q_SIGNAL void tciPcmSamplesReady (QVector<short> const& samples);

  // rig audio data transfer  w3sz tci
  Q_SIGNAL void tci_mod_active (bool);

  // rig state changed
  Q_SIGNAL void update (Transceiver::TransceiverState const&,
                        unsigned sequence_number) const;
  // something went wrong - not recoverable, start new instance
  Q_SIGNAL void failure (QString const& reason) const;

  // Ready to be destroyed.
  Q_SIGNAL void finished () const;

private:
  bool cw_mode_active_ {false};
  logger_type mutable * logger_;
};

Q_DECLARE_METATYPE (Transceiver::TransceiverState);

#if !defined (QT_NO_DEBUG_STREAM)
QDebug operator << (QDebug, Transceiver::TransceiverState const&);
#endif

std::ostream& operator << (std::ostream&, Transceiver::MODE);
std::ostream& operator << (std::ostream&, Transceiver::TransceiverState const&);

ENUM_QDATASTREAM_OPS_DECL (Transceiver, MODE);
ENUM_CONVERSION_OPS_DECL (Transceiver, MODE);

bool operator != (Transceiver::TransceiverState const&, Transceiver::TransceiverState const&);
bool operator == (Transceiver::TransceiverState const&, Transceiver::TransceiverState const&);

#endif
