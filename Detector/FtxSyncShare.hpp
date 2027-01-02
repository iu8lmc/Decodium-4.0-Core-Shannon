// -*- Mode: C++ -*-
#ifndef FTX_SYNC_SHARE_HPP
#define FTX_SYNC_SHARE_HPP

#include <algorithm>
#include <array>
#include <complex>
#include <cstddef>
#include <cstdlib>

extern "C" void ftx_sync2d_scan_share_c (std::complex<float> const* cd0, int np, int ibmin, int ibmax, int ibstp,
                                         std::complex<float> const* ctwk, int itwk, float* sync_best, int* ibest,
                                         float const* energy, float* share);

namespace decodium
{
namespace ftx
{

// WHERE A FADING STATION BEGINS.
//
// The search for the sync takes the place where its four groups of symbols are loudest. When the
// path fades on them, the data symbols of the same station are louder and pass for a sync
// somewhere else: even a strong station is lost. What fading does not change is how much of the
// energy at each group is the group itself: added over the four, 4 for a clean signal.
//
// The coarse scans that the decoder does anyway fill the map, from sample First to Last; only a
// fine search around the best place is added.
template <int Samples, int First, int Last>
class SyncShares
{
public:
  struct Place
  {
    int start {0};
    int hz {0};
    float share {0.f};
  };

  void begin (std::complex<float> const* audio)
  {
    m_audio = audio;
    m_count = 0;
    double sum = 0.;
    for (std::size_t i = 0; i < Samples; ++i)
      {
        sum += std::norm (audio[i]);
        m_energy[i + 1] = static_cast<float> (sum);
      }
  }

  float const* energy () const { return m_energy.data (); }

  // Where the coarse scan at this frequency writes, from this start on.
  float* at (int hz, int start)
  {
    return m_map[static_cast<std::size_t> ((hz + kReach) / kHzStep)].data () + (start - First) / kStep;
  }

  // The least share that is worth an attempt.
  static constexpr float kWorthTrying = 0.80f;

  // A decode has been tried here.
  void tried (int start, int hz)
  {
    if (m_count < m_tried.size ()) m_tried[m_count++] = {start, hz, 0.f};
  }

  // The best place not tried yet, none if its share is 0. `tweaks`: one per Hz from -16.
  template <typename Tweaks>
  Place best (int last, Tweaks const& tweaks) const
  {
    std::size_t const places = static_cast<std::size_t> ((last - First) / kStep + 1);
    std::array<bool, kPlaces> done {};
    // Each round but the last one ends at a different tried place.
    for (std::size_t round = 0; round <= m_count; ++round)
      {
        Place coarse;
        for (std::size_t f = 0; f < m_map.size (); ++f)
          for (std::size_t i = 0; i < places; ++i)
            if (!done[i] && m_map[f][i] > coarse.share)
              coarse = {First + kStep * static_cast<int> (i), kHzStep * static_cast<int> (f) - kReach, m_map[f][i]};
        Place fine = coarse;
        for (int hz = std::max (-16, coarse.hz - 4); hz <= std::min (16, coarse.hz + 4); ++hz)
          {
            std::array<float, 11> share {};
            float sync = 0.f;
            int start = 0;
            ftx_sync2d_scan_share_c (m_audio, Samples, coarse.start - 5, coarse.start + 5, 1,
                                     tweaks[static_cast<std::size_t> (hz + 16)].data (), 1, &sync, &start,
                                     m_energy.data (), share.data ());
            for (std::size_t i = 0; i < share.size (); ++i)
              if (share[i] > fine.share) fine = {coarse.start - 5 + static_cast<int> (i), hz, share[i]};
          }
        if (std::none_of (m_tried.begin (), m_tried.begin () + m_count, [&] (Place const& p) {
              return std::abs (p.start - fine.start) <= 2 && std::abs (p.hz - fine.hz) <= 1; }))
          return fine;
        for (std::size_t i = 0; i < places; ++i)
          if (std::abs (First + kStep * static_cast<int> (i) - coarse.start) <= 16) done[i] = true;
      }
    return {};
  }

private:
  // The grid of the coarse search: samples, Hz and the most Hz on either side.
  static constexpr int kStep = 4;
  static constexpr int kHzStep = 3;
  static constexpr int kReach = 12;
  static constexpr std::size_t kPlaces = (Last - First) / kStep + 1;

  std::complex<float> const* m_audio {nullptr};
  std::array<float, Samples + 1> m_energy {};
  std::array<std::array<float, kPlaces>, 2 * kReach / kHzStep + 1> m_map {};
  std::array<Place, 4> m_tried {};
  std::size_t m_count {0};
};

}
}

#endif
