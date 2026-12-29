#include "TransceiverBase.hpp"

#include <exception>

#include <QString>
#include <QTimer>
#include <QThread>
#include <QDebug>
#include <QCoreApplication>

#include "moc_TransceiverBase.cpp"

namespace
{
  auto const unexpected = TransceiverBase::tr ("Unexpected rig error");

  bool frequency_matches (Transceiver::Frequency lhs, Transceiver::Frequency rhs)
  {
    return lhs && rhs && lhs == rhs;
  }

  void sleep_non_gui_thread (unsigned long ms)
  {
    auto * app = QCoreApplication::instance ();
    if (app && QThread::currentThread () == app->thread ())
      {
        return;
      }
    QThread::msleep (ms);
  }
}

void TransceiverBase::start (unsigned sequence_number) noexcept
{
  CAT_TRACE ("#: " << sequence_number);

  QString message;
  try
    {
      last_sequence_number_ = sequence_number;
      may_update u {this, true};
      shutdown ();
      startup ();
    }
  catch (std::exception const& e)
    {
      CAT_TRACE ("#: " << sequence_number << " what: " << e.what ());
      message = e.what ();
    }
  catch (...)
    {
      CAT_TRACE ("#: " << sequence_number);
      message = unexpected;
    }
  if (!message.isEmpty ())
    {
      offline (message);
    }
}

void TransceiverBase::set_cw_mode_active (bool active) noexcept
{
  Transceiver::set_cw_mode_active (active);
  if (active)
    {
      // Relinquish a previous digital split without issuing a split-off
      // command, including during shutdown. Keep the rig's measured state.
      requested_.tx_frequency (0);
      requested_.split (false);
    }
}

void TransceiverBase::set (TransceiverState const& s,
                           unsigned sequence_number) noexcept
{
  CAT_TRACE ("#: " << s);
  if (sequence_number < last_sequence_number_)
    {
      CAT_WARNING ("dropping stale transceiver state #:" << sequence_number
                   << "last:" << last_sequence_number_);
      return;
    }

  // Do not consume the requested state while a connected back end has
  // explicitly said that the radio cannot yet accept ordinary CAT commands
  // (for example a rig in standby just before its Power On command settles).
  // The caller retains the latest desired state and can submit it again once
  // the back end reports that writes are available.
  if (s.online () && requested_.online () && !do_state_commands_available ())
    {
      last_sequence_number_ = sequence_number;
      CAT_TRACE ("deferring state commands while rig is temporarily unavailable");
      return;
    }

  try
    {
      do_txvolume (s.txvolume ());
    }
  catch (std::exception const& e)
    {
      CAT_WARNING ("setting tx attenuation failed:" << e.what ());
    }
  catch (...)
    {
      CAT_WARNING ("setting tx attenuation failed: unexpected exception");
    }

  try
    {
      do_volume (s.volume ());
    }
  catch (std::exception const& e)
    {
      CAT_WARNING ("setting rx attenuation failed:" << e.what ());
    }
  catch (...)
    {
      CAT_WARNING ("setting rx attenuation failed: unexpected exception");
    }

  QString message;
  try
    {
      last_sequence_number_ = sequence_number;
      may_update u {this, true};
      bool was_online {requested_.online ()};
      if (!s.online () && was_online)
        {
          shutdown ();
        }
      else if (s.online () && !was_online)
        {
          shutdown ();
          startup ();
        }
      if (requested_.online ())
        {
          if (s.ptt () && !s.ptt_on_allowed ()) return;
          bool audio_cmd {false};
          if (requested_.blocksize() != s.blocksize()) {
            do_blocksize (s.blocksize());
            audio_cmd = true;
            requested_.blocksize (s.blocksize ());
          }
          if (requested_.period() != s.period()) {
            do_period (s.period());
            audio_cmd = true;
            requested_.period (s.period ());
          }
          if (requested_.spread() != s.spread()) {
            do_spread (s.spread());
            audio_cmd = true;
            requested_.spread (s.spread ());
          }
          if (requested_.nsym() != s.nsym()) {
            do_nsym (s.nsym());
            audio_cmd = true;
            requested_.nsym (s.nsym ());
          }
          if (requested_.trfrequency() != s.trfrequency()) {
            do_trfrequency (s.trfrequency());
            audio_cmd = true;
            requested_.trfrequency (s.trfrequency ());
          }
          if (requested_.audio() != s.audio()) {
            do_audio (s.audio());
            audio_cmd = true;
            requested_.audio (s.audio ());
          }
          if (requested_.tx_audio() != s.tx_audio()) {
            if (s.tx_audio()) {
              do_modulator_start(s.jtmode(), s.symbolslength (), s.framespersymbol (), s.trfrequency (), s.tonespacing (), s.synchronize (),s.fastmode(), s.dbsnr (), s.trperiod ());
              requested_.symbolslength(s.symbolslength ());
              requested_.framespersymbol(s.framespersymbol ());
              requested_.trfrequency(s.trfrequency ());
              requested_.tonespacing(s.tonespacing ());
              requested_.synchronize(s.synchronize ());
              requested_.dbsnr(s.dbsnr ());
              requested_.trperiod(s.trperiod ());
            } else {
              do_modulator_stop(s.quick ());
              requested_.quick (s.quick ());
            }
            audio_cmd = true;

            requested_.tx_audio (s.tx_audio ());
          }

          if (requested_.tune() != s.tune()) {
            do_tune (s.tune());
            audio_cmd = true;
            requested_.tune (s.tune ());
          }
          if (!audio_cmd) {
            bool ptt_on {false};
            bool ptt_off {false};
            if (s.ptt () != requested_.ptt ())
              {
                ptt_on = s.ptt ();
                ptt_off = !s.ptt ();
              }
            if (ptt_off)
              {
                do_ptt (false);
                do_post_ptt (false);
                if (!requested_.audio()) sleep_non_gui_thread (100); // some rigs cannot process CAT
                                       // commands while switching from
                                       // Tx to Rx
              }

          bool const rx_frequency_requested =
              s.frequency ()
              && s.frequency () != requested_.frequency ()
              && !frequency_matches (s.frequency (), actual_.frequency ());
          bool const rx_mode_requested =
              s.mode () != UNK
              && s.mode () != requested_.mode ()
              && s.mode () != actual_.mode ();
          // The rig already sits on the requested RX frequency: only align the
          // bookkeeping.  This must not end the if/else chain below, otherwise a
          // TX (split) request with an unchanged RX frequency is never sent while
          // the PTT request that follows it still is.
          if (s.frequency () && frequency_matches (s.frequency (), actual_.frequency ()))
            {
              requested_.frequency (actual_.frequency ());
              if (s.mode () != UNK && s.mode () == actual_.mode ())
                {
                  requested_.mode (actual_.mode ());
                }
            }
          if (s.frequency ()    // ignore bogus zero frequencies
              && rx_frequency_requested) // QSY, possibly with mode change
            {
                requested_.frequency (s.frequency ());
                requested_.mode (s.mode ());
              do_frequency (s.frequency (), s.mode (), ptt_off);
              do_post_frequency (s.frequency (), s.mode ());

              // record what actually changed
              requested_.frequency (actual_.frequency ());
              requested_.mode (actual_.mode ());
            }
            else if (rx_mode_requested)
            {
              requested_.mode (s.mode ());
              do_mode (s.mode ());
              do_post_mode (s.mode ());
              requested_.mode (actual_.mode ());
            }
            else if (!cw_mode_active ()
                     && (!s.tx_frequency ()
                         || (s.tx_frequency () > 10000 // ignore bogus startup values
                             && s.tx_frequency () < std::numeric_limits<Frequency>::max () - 10000)))
            {
              if ((s.tx_frequency () != requested_.tx_frequency () // and QSY
                   || (s.mode () != UNK && s.mode () != requested_.mode ())) // or mode change
                  // || s.split () != requested_.split ())) // or split change
                   || (s.tx_frequency () && ptt_on)) // or about to tx split
                {
                  requested_.tx_frequency (s.tx_frequency ());
                  requested_.split (s.tx_frequency () != 0);
                  do_tx_frequency (s.tx_frequency (), s.mode (), ptt_on);
                  do_post_tx_frequency (s.tx_frequency (), s.mode ());

                  // record what actually changed
                  requested_.tx_frequency (actual_.tx_frequency ());
                  requested_.split (actual_.split ());
                }
            }
          if (ptt_on)
            {
              // A QSY (including Fake It) can block after the worker
              // dequeues ON. Recheck cancellation at the actual key edge.
              if (!s.ptt_on_allowed ()) return;
              do_ptt (true);
              do_post_ptt (true);
              sleep_non_gui_thread (100); // some rigs cannot process CAT
                                     // commands while switching from
                                     // Rx to Tx
            }

          // record what actually changed
            if (ptt_on || ptt_off) requested_.ptt (actual_.ptt ());
        }
    }
	}
  catch (std::exception const& e)
    {
      CAT_TRACE ("#: " << sequence_number << " what: " << e.what ());
      message = e.what ();
    }
  catch (...)
    {
      CAT_WARNING ("#: " << sequence_number << " unexpected exception in TransceiverBase::set");
      message = unexpected;
    }
  if (!message.isEmpty ())
    {
      offline (message);
    }
}

void TransceiverBase::startup ()
{
  CAT_TRACE ("startup\n");
  QString message;
  try
    {
      actual_.online (true);
      requested_.online (true);
      auto res = do_start ();
      do_post_start ();
      Q_EMIT resolution (res);
    }
  catch (std::exception const& e)
    {
      CAT_WARNING ("startup failed:" << e.what ());
      message = e.what ();
    }
  catch (...)
    {
      CAT_WARNING ("startup failed: unexpected exception");
      message = unexpected;
    }
  if (!message.isEmpty ())
    {
      offline (message);
    }
}

void TransceiverBase::shutdown ()
{
  CAT_TRACE ("shutdown\n");
  may_update u {this};
  if (requested_.online ())
    {
      try
        {
          // try and ensure PTT isn't left set
          do_ptt (false);
          do_post_ptt (false);
          if (requested_.split ())
            {
              // try and reset split mode
              do_tx_frequency (0, UNK, true);
              do_post_tx_frequency (0, UNK);
              update_split(false); //w3sz tci
            }
        }
      catch (std::exception const& e)
        {
          CAT_WARNING ("shutdown cleanup failed:" << e.what ());
        }
      catch (...)
        {
          CAT_WARNING ("shutdown cleanup failed: unexpected exception");
        }
    }
  do_stop();
  do_post_stop ();
  actual_ = TransceiverState {};
  requested_ = TransceiverState {};
}

void TransceiverBase::stop () noexcept
{
  CAT_TRACE ("stop");
  QString message;
  try
    {
      shutdown ();
    }
  catch (std::exception const& e)
    {
      CAT_WARNING ("stop failed:" << e.what ());
      message = e.what ();
    }
  catch (...)
    {
      CAT_WARNING ("stop unexpected exception");
      message = unexpected;
    }
  if (!message.isEmpty ())
    {
      offline (message);
    }
  else
    {
      Q_EMIT finished ();
    }
}

void TransceiverBase::update_rx_frequency (Frequency rx)
{
  CAT_TRACE ("frequency: " << rx);
  if (rx)
    {
      actual_.frequency (rx);
      requested_.frequency (rx);    // track rig changes
    }
}

void TransceiverBase::update_other_frequency (Frequency tx)
{
  CAT_TRACE ("frequency: " << tx);
  actual_.tx_frequency (tx);
}

void TransceiverBase::update_split (bool state)
{
  CAT_TRACE ("state: " << state);
  actual_.split (state);
}

void TransceiverBase::update_mode (MODE m)
{
  CAT_TRACE ("mode: " << m);
  actual_.mode (m);
  requested_.mode (m);    // track rig changes
}

void TransceiverBase::update_PTT (bool state)
{
  CAT_TRACE ("state: " << state);
  // An OFF may time out with requested_ still at TX. When late
  // hardware feedback finally confirms RX, the next key-up must be
  // dispatched as a new edge, never acknowledged from cached state.
  if (!state && actual_.ptt ()) requested_.ptt (false);
  actual_.ptt (state);
}

void TransceiverBase::update_level (int l)
{
    CAT_TRACE ("level: " << l);
    actual_.level (l);
    //  requested_.level (l);    // track rig changes
}

void TransceiverBase::update_power (unsigned int p)
{
  CAT_TRACE ("power: " << p);
  actual_.power (p);
}

void TransceiverBase::update_swr (unsigned int p)
{
  CAT_TRACE ("swr: " << p);
  actual_.swr (p);
}

void TransceiverBase::update_alc (unsigned int p, bool valid)
{
  CAT_TRACE ("alc: " << p << " valid=" << valid);
  actual_.alc (p);
  actual_.alc_valid (valid);
}

// 1.0.581 — strumenti del finale. Una lettura non riuscita azzera anche il
// valore, non solo il flag: cosi' un consumatore distratto che guardasse il
// numero senza guardare il "valido" vede uno zero evidente invece dell'ultima
// misura buona, che sembrerebbe attuale e non lo e' piu'.
void TransceiverBase::update_vd (unsigned int hundredth_volts, bool valid)
{
  CAT_TRACE ("vd: " << hundredth_volts << " valid=" << valid);
  if (valid) actual_.vd (hundredth_volts); else actual_.vd_invalid ();
}

void TransceiverBase::update_id (unsigned int hundredth_amps, bool valid)
{
  CAT_TRACE ("id: " << hundredth_amps << " valid=" << valid);
  if (valid) actual_.id (hundredth_amps); else actual_.id_invalid ();
}

void TransceiverBase::update_pa_temp (int tenth_celsius, bool valid)
{
  CAT_TRACE ("pa temp: " << tenth_celsius << " valid=" << valid);
  if (valid) actual_.pa_temp (tenth_celsius); else actual_.pa_temp_invalid ();
}

void TransceiverBase::update_comp (unsigned int tenth_db, bool valid)
{
  CAT_TRACE ("comp: " << tenth_db << " valid=" << valid);
  if (valid) actual_.comp (tenth_db); else actual_.comp_invalid ();
}

void TransceiverBase::update_rfpower (unsigned int thousandths, bool valid)
{
  CAT_TRACE ("rfpower: " << thousandths << " valid=" << valid);
  if (valid) actual_.rfpower (thousandths); else actual_.rfpower_invalid ();
}

void TransceiverBase::update_complete (bool force_signal)
{
  CAT_TRACE ("force signal: " << force_signal) << '\n';
  if ((do_pre_update () && actual_ != last_) || force_signal)
    {
      Q_EMIT update (actual_, last_sequence_number_);
      last_ = actual_;
    }
}

void TransceiverBase::offline (QString const& reason)
{
  CAT_TRACE ("reason: " << reason << '\n');
  Q_EMIT failure (reason);
  try
    {
      shutdown ();
    }
  catch (...)
    {
      CAT_WARNING ("offline cleanup failed for reason:" << reason << " with unexpected exception");
    }
}
