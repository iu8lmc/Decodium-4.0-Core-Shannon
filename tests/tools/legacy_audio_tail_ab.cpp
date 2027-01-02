// Companion to legacy_audio_tail_ab.py. No sound device, timers or radio.
#include "Detector/Detector.hpp"
#include "Detector/LegacyDspIoHelpers.hpp"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <algorithm>
#include <cstdio>
#include <vector>

dec_data_t dec_data;
#ifdef TRACKED_AUDIO_TAIL
#include "Detector/LegacyAudioTail.hpp"
decodium::legacy::LegacyAudioTail decodium::legacy::mainAudioTail {dec_data};
#endif

int main (int argc, char **argv)
{
  QCoreApplication app {argc, argv};
  if (argc != 4) return 1;
  QFile pcm {argv[1]}, snapshots {argv[2]};
  int const factor = QByteArray {argv[3]}.toInt ();
  if ((factor != 1 && factor != 4) || !pcm.open (QIODevice::ReadOnly)
      || !snapshots.open (QIODevice::WriteOnly)) return 2;
  constexpr int block = 3456, slot = 15 * RX_SAMPLE_RATE;
  Detector detector (RX_SAMPLE_RATE * factor, 86400.0, factor);
  if (!detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono, 1)) return 3;
  detector.setBlockSize (block);
  QCryptographicHash digest {QCryptographicHash::Sha256};
  auto add = [&] (auto const& x) {
    digest.addData (QByteArrayView {reinterpret_cast<char const*> (&x), sizeof x});
  };
  float spectrum[NSMAX] {}, level {}, bw {}, peak {};
  int hs {}, pts {}, events {};
  QObject::connect (&detector, &Detector::audioSamplesReady, [&] (QByteArray const& audio) {
    digest.addData (audio);
  });
  QObject::connect (&detector, &Detector::framesWritten, [&] (qint64 k) {
    ++events;
    decodium::legacy::symspec_update (&dec_data, k, 6912, 0, false, 0, &level,
                                      spectrum, &bw, &hs, &pts, &peak
#ifdef TRACKED_AUDIO_TAIL
                                      , &decodium::legacy::mainAudioTail
#endif
    );
    add (level); add (bw); add (peak); add (hs); add (pts); add (spectrum);
    if (k == block)
      {
        add (dec_data.d2);
        if (std::any_of (std::begin (dec_data.d2) + k, std::end (dec_data.d2),
                         [] (short x) { return x != 0; })) qFatal ("Stale audio after reset");
      }
    // Exactly the window consumed by decodium-rx's FT8 mode.
    if (k == 50 * block)
      {
        auto const bytes = 2 * k;
        if (snapshots.write (reinterpret_cast<char const*> (dec_data.d2), bytes) != bytes)
          qFatal ("Cannot write FT8 snapshot");
      }
  });
  std::vector<short> input (slot * factor), samples (slot);
  while (!pcm.atEnd ())
    {
      if (pcm.read (reinterpret_cast<char*> (samples.data ()), slot * 2) != slot * 2
          || !detector.reset ()) return 4;
      // Exercise the real 48 kHz decimator with a synthetic zero-order hold.
      for (int i = 0; i < slot; ++i)
        std::fill_n (input.data () + factor * i, factor, samples[i]);
      int const start = events;
      for (int pos = 0; pos < slot * factor; )
        {
          int const n = std::min (slot * factor - pos, 1 + (pos * 193 + 5239) % 7371);
          if (detector.write (reinterpret_cast<char const*> (input.data () + pos), 2 * n)
              != 2 * n) return 5;
          pos += n;
        }
      if (events - start != slot / block) return 6;
      add (dec_data.d2); add (dec_data.ss); add (dec_data.savg);
    }
  std::printf ("events=%d sha256=%s\n", events, digest.result ().toHex ().constData ());
}
