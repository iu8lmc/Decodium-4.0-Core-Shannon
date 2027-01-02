// -*- Mode: C++ -*-
#ifndef FTX_SHORT_FADING_HPP
#define FTX_SHORT_FADING_HPP

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>

extern "C"
{
  int ftx_short_fading_align_c (std::complex<float> const* samples, int count, int start,
                                std::complex<float>* cs, float* power, float* info);
  float ftx_short_fading_glance_c (std::complex<float> const* samples, int count, int start);
  int ftx_short_fading_metrics_c (std::complex<float> const* cs, float const* power, float scale, float const* la,
                                  float* llr, float* info);
  float ftx_short_fading_information_c (std::complex<float> const* cs, float const* power,
                                        signed char const* codeword, float unknown);
  float ftx_short_fading_sync_c (std::complex<float> const* cs, float const* power, float unknown);
  void ftx_ft2_rvec_c (signed char* out77);
  int ftx_encode174_91_message77_c (signed char const* message77, signed char* codeword_out);
  void superldpc_set_ft8_mode_c (int on);
  void superldpc_decode174_91_c (float const* llr, int Keff, int maxosd, int norder, signed char const* apmask,
                                 signed char* message91, signed char* cw, int* ntype, int* nharderror, float* dmin);
  int superldpc_extrinsic174_91_v2_c (float const* llr, int norder, int word, int flags, float clamp,
                                      float* extrinsic);
}

namespace decodium
{
namespace ftx
{

// One candidate of FT4 or FT2 through the fading tracker (FtxBitmetrics.cpp) and the corrector.
//
// The two take turns: the tracker gives the odds of every bit, the corrector gives back what the
// code says of them, and the symbols it is sure of hold the phase for the others. It is an extra
// attempt for the candidates that the ordinary passes leave undecoded, not a replacement: it finds
// words well below their threshold, some of them wrong, so the caller must ask each word how much
// of the signal it explains.
//
// The corrector is superldpc, in the mode that searches on (174,77). That mode expects the bits of
// FT8, which are not scrambled: the scrambling of FT4 and FT2 is a codeword too, so it comes off by
// turning the sign of the odds where that codeword has a 1.
class ShortFading
{
public:
  struct Word
  {
    std::array<signed char, 77> message {};     // not scrambled
    std::array<signed char, 174> codeword {};   // as transmitted
    float information {0.0f};                   // nats, see ftx_short_fading_information_c
    int flipped {0};                            // bits of the channel that the corrector changed
  };

  // Whether a whole frame seems to start exactly here, for a fifth of the cost of the bit metrics:
  // it tells most of the noise from the stations before any decoder tries them.
  static bool likely (std::complex<float> const* samples, int count, int start)
  {
    return ftx_short_fading_glance_c (samples, count, start) >= kGlance;
  }

  // samples: `count` samples of complex baseband, 32 per symbol, tone 0 at 0 Hz; the first of the
  // 103 symbols starts near `start`. False when there is nothing worth decoding: noise, or a station
  // seen some symbols or a tone away from its place, where every symbol is clear but the pilots.
  bool lock (std::complex<float> const* samples, int count, int start)
  {
    float info[3] {};
    m_sync = 0.0f;
    m_quality.fill (0.0f);
    m_ready = ftx_short_fading_align_c (samples, count, start, m_spectra.data (), m_power.data (), info) != 0
              && ftx_short_fading_metrics_c (m_spectra.data (), m_power.data (), kScale, nullptr,
                                             m_first.data (), m_quality.data ()) != 0
              && m_quality[0] >= kMinInformation;
    if (m_ready)
      {
        m_sync = ftx_short_fading_sync_c (m_spectra.data (), m_power.data (), m_quality[1]);
        m_ready = m_sync >= kMinSync;
      }
    m_esn0 = info[0];
    m_delay = info[1];
    m_likelihood = info[2];
    return m_ready;
  }
  float esn0 () const { return m_esn0; }
  float delay () const { return m_delay; }                 // samples from `start` to the first symbol
  float likelihood () const { return m_likelihood; }       // nats against noise alone, steady carrier
  float sync_information () const { return m_sync; }       // nats that the pilots earn over unknown tones
  float bit_information () const { return m_quality[0]; }  // mean, 0..1
  // Of any word at this place, nats.
  float information (std::array<signed char, 174> const& codeword) const
  {
    if (!m_ready) return 0.0f;
    return ftx_short_fading_information_c (m_spectra.data (), m_power.data (), codeword.data (), m_quality[1]);
  }

  // How much better (nats) the bits that a caller supposes fit the metrics than unknown ones do,
  // each bit on its own: enough to choose the few suppositions worth a decode out of many.
  float agreement (signed char const* known) const
  {
    if (!m_ready) return 0.0f;
    auto const& scrambling = scrambling_codeword ();
    float sum = 0.0f;
    for (size_t i = 0; i < 77; ++i)
      if (known[i] >= 0)
        {
          float const odds = m_first[i] / kScale;     // of a 1, as transmitted
          sum += 0.693147f - std::log1p (std::exp (known[i] != scrambling[i] ? -odds : odds));
        }
    return sum;
  }

  // known: the bits of the message that the caller supposes, -1 where it does not, or nullptr.
  // accept (Word const&): whether to keep a word; if not, the rounds go on.
  template<class Accept>
  bool decode (signed char const* known, Accept&& accept)
  {
    if (!m_ready) return false;
    auto const& scrambling = scrambling_codeword ();
    std::array<float, 174> odds {}, llr = m_first;
    std::array<signed char, 174> mask {};
    if (known)
      {
        for (size_t i = 0; i < 77; ++i)
          if (known[i] >= 0)
            {
              mask[i] = 1;
              odds[i] = known[i] != scrambling[i] ? kSure : -kSure;
            }
        float info[2];
        if (!ftx_short_fading_metrics_c (m_spectra.data (), m_power.data (), kScale, odds.data (), llr.data (), info))
          return false;
      }
    for (int round = 0;; ++round)
      {
        float loudest = 0.0f;
        for (float v : llr) loudest = std::max (loudest, std::fabs (v));
        for (size_t i = 0; i < llr.size (); ++i)
          {
            if (mask[i]) llr[i] = known[i] ? 1.01f * loudest : -1.01f * loudest;
            else if (scrambling[i]) llr[i] = -llr[i];
          }
        std::array<signed char, 91> message {};
        Word word;
        int type = 0;
        float distance = 0.0f;
        superldpc_set_ft8_mode_c (kSearch77);
        superldpc_decode174_91_c (llr.data (), 91, 2, 2, mask.data (), message.data (), word.codeword.data (), &type,
                                  &word.flipped, &distance);
        superldpc_set_ft8_mode_c (0);
        if (type != 0 && word.flipped >= 0)
          {
            for (size_t i = 0; i < word.codeword.size (); ++i)
              word.codeword[i] = (word.codeword[i] != 0) != (scrambling[i] != 0);
            std::copy_n (message.begin (), word.message.size (), word.message.begin ());
            word.information = information (word.codeword);
            if (accept (static_cast<Word const&> (word))) return true;
          }
        if (round == kRounds) return false;
        std::array<float, 174> back {};
        // Word 0: the posteriors of the call above, which did not find it or found a wrong one.
        superldpc_set_ft8_mode_c (kSearch77);
        int const status = superldpc_extrinsic174_91_v2_c (llr.data (), 2, 0, 0, kFeedback, back.data ());
        superldpc_set_ft8_mode_c (0);
        if (status < 0) return false;
        for (size_t i = 0; i < odds.size (); ++i)
          if (!mask[i]) odds[i] = scrambling[i] ? -back[i] : back[i];
        float info[2];
        if (!ftx_short_fading_metrics_c (m_spectra.data (), m_power.data (), kScale, odds.data (), llr.data (), info))
          return false;
      }
  }

  // Nats that a word earns outside the bits first..last-1 of its message. What a caller supposed
  // may be in the signal for another reason: it is the rest that must speak for the word then.
  float information_outside (Word const& word, size_t first, size_t last) const
  {
    if (!m_ready) return 0.0f;
    std::array<float, 174> odds {}, unused {};
    for (size_t i = first; i < last && i < odds.size (); ++i) odds[i] = word.codeword[i] ? kSure : -kSure;
    float info[2] {};
    if (!ftx_short_fading_metrics_c (m_spectra.data (), m_power.data (), kScale, odds.data (), unused.data (), info))
      return 0.0f;
    return word.information - (info[1] - m_quality[1]);
  }

private:
  static constexpr int kSearch77 = 2;             // mode of the corrector; FT2 expects to find 0
  static constexpr int kRounds = 5;               // after the first
  static constexpr float kScale = 2.0f;           // the odds are natural; min-sum likes them doubled
  static constexpr float kFeedback = 2.0f;        // largest extrinsic log odds
  static constexpr float kSure = 16.0f;           // log odds of a supposed bit
  static constexpr float kGlance = 10.0f;         // nats; stations stand above 30 as a rule
  static constexpr float kMinInformation = 0.30f; // bits per bit; noise stays below in 999 candidates of 1000
  static constexpr float kMinSync = 2.0f;         // nats; the right place earns more than 10 as a rule

  static std::array<signed char, 174> const& scrambling_codeword ()
  {
    static std::array<signed char, 174> const codeword = [] {
      std::array<signed char, 77> bits {};
      std::array<signed char, 174> result {};
      ftx_ft2_rvec_c (bits.data ());
      ftx_encode174_91_message77_c (bits.data (), result.data ());
      return result;
    } ();
    return codeword;
  }

  std::array<std::complex<float>, 412> m_spectra {};
  std::array<float, 6> m_power {};
  std::array<float, 174> m_first {};              // metrics with nothing supposed
  std::array<float, 2> m_quality {};              // information per bit and log-likelihood that go with them
  float m_esn0 {0.0f};
  float m_delay {0.0f};
  float m_likelihood {0.0f};
  float m_sync {0.0f};
  bool m_ready {false};
};

}
}

#endif
