#include "ThreadObject.hpp"
#include "PrimeProfile.hpp"
#include "Detector/PrimeMonitor.hpp"
#include <algorithm>
#include "preview10.hpp"
#include <atomic>
namespace decodium::ft8_coherent {
static std::atomic<unsigned> coolerUses {0};
unsigned coolerActivity () { return coolerUses.load (std::memory_order_relaxed); }
}
#include <cstdio>
#include <string_view>
#include <cstdlib>
#include "Detector/FtxFt8Coherent.hpp"
#include "Detector/FtxFastMath.hpp"
#include "PrimeAdaptive.hpp"
#include "PrimeSic.hpp"
#include "Detector/superldpc/osd_fast.hpp"

#include <algorithm>
#include <cmath>

extern "C" {
void ftx_ldpc174_91_tables_c (int*, int*, int*, int*);
int ftx_encode174_91_message77_c (signed char const*, signed char*);
}

namespace decodium::ft8_coherent
{
namespace
{
using C = std::complex<float>;
using Spectrum = std::array<C, 8>;
using Frame = std::array<Spectrum, 79>;
using Scores = std::array<std::array<float, 8>, 58>;
using Llr = std::array<float, 174>;
constexpr float tau = 6.283185307179586f;
constexpr float period = 0.16f;
constexpr int gray[8] = {0, 1, 3, 2, 5, 6, 4, 7};
constexpr int data_symbol (int i) { return i < 29 ? i + 7 : i + 14; }

C carrier (float radians)
{
  return {std::cos (radians), std::sin (radians)};
}

using Basis = std::array<std::array<C, 32>, 8>;
Basis const& basis ()
{
  static Basis const table = [] {
    Basis dft;
    for (int t = 0; t < 8; ++t)
      for (int j = 0; j < 32; ++j) dft[t][j] = carrier (-tau * (t * j % 32) / 32);
    return dft;
  }();
  return table;
}

C correlate (C const* samples, int t)
{
  C z {};
  auto const& ref = basis ()[t];
  for (int j = 0; j < 32; ++j) z += samples[j] * ref[j];
  return z;
}

// The integer modulation index makes the phase at symbol boundaries
// independent of all preceding data. Search for the timing that maximises
// coherence *within* each block before resolving the inter-block ambiguity.
int align (C const* samples, int count, int initial)
{
  int best = initial;
  float high = 0.0f;
  for (int start = std::max (0, initial - 3);
       start <= std::min (initial + 3, count - 79 * 32); ++start)
    {
      float power = 0.0f;
      for (int g = 0; g < 3; ++g)
        {
          C sum {};
          for (int k = 0; k < 7; ++k)
            sum += correlate (samples + start + (g * 36 + k) * 32, costas[k]);
          power += std::norm (sum);
        }
      if (power > high) { best = start; high = power; }
    }
  return best;
}

// A phase model through the three Costas centres. With x=(symbol-39)/36
// one turn on either side corresponds to a frequency alias of 1/5.76 Hz.
// A timing error rotates each tone by a different angle.
struct Track
{
  float a, b, c, delay;
  float phase (float x) const { return a + x * (b + c * x); }
};

using Vector = std::array<float, 4>;
struct Fit
{
  float a[4][5] {};

  void add (Vector const& h, C z)
  {
    for (int i = 0; i < 4; ++i)
      {
        for (int j = 0; j < 4; ++j) a[i][j] += h[i] * h[j] * z.real ();
        a[i][4] += h[i] * z.imag ();
      }
  }

  void update (Track& track)
  {
    for (int k = 0; k < 4; ++k)
      {
        if (!(a[k][k] > 0.001f)) return;
        float const inv = 1.0f / a[k][k];
        for (int j = k + 1; j <= 4; ++j) a[k][j] *= inv;
        for (int i = 0; i < 4; ++i)
          if (i != k)
            for (int j = k + 1; j <= 4; ++j) a[i][j] -= a[i][k] * a[k][j];
      }
    track.a += std::clamp (a[0][4], -0.5f, 0.5f);
    track.b += std::clamp (a[1][4], -0.5f, 0.5f);
    track.c += std::clamp (a[2][4], -0.8f, 0.8f);
    track.delay = std::clamp (track.delay + a[3][4], -0.35f, 0.35f);
  }
};

// Log likelihood with the unknown 8-FSK symbols integrated out. In the
// optional re-fit each data tone has its posterior probability as weight.
float evaluate (Frame const& frame, float beta, Track const& track, Scores* scores, Fit* fit)
{
  Spectrum dt;
  for (int t = 0; t < 8; ++t) dt[t] = carrier (-(t - 3) * track.delay);
  float logp = 0.0f;
  int i = 0;
  for (int k = 0; k < 79; ++k)
    {
      float const x = (k - 39) / 36.0f;
      C const rot = carrier (-track.phase (x));
      if (k % 36 < 7)
        {
          int const t = costas[k % 36];
          C const z = frame[k][t] * rot * dt[t];
          logp += beta * z.real ();
          if (fit) fit->add ({1, x, x*x, float (t - 3)}, z);
        }
      else
        {
          Spectrum obs;
          float maximum = -1.e30f;
          float prob[8];
          for (int t = 0; t < 8; ++t)
            {
              obs[t] = frame[k][t] * rot * dt[t];
              maximum = std::max (maximum, beta * obs[t].real ());
            }
          float sum = 0.0f;
          for (int t = 0; t < 8; ++t)
            {
              prob[t] = ftx_expf (beta * obs[t].real () - maximum);
              sum += prob[t];
            }
          logp += maximum + std::log (sum * 0.125f);
          if (fit)
            for (int t = 0; t < 8; ++t)
              fit->add ({1, x, x*x, float (t - 3)}, obs[t] * (prob[t] / sum));
          if (scores)
            for (int v = 0; v < 8; ++v)
              (*scores)[i][v] = std::max (prob[gray[v]], 1.e-12f);
          ++i;
        }
    }
  return logp;
}

// Log-domain sum-product, with L = log(P(0)/P(1)) internally. Phi is
// its own inverse. Below 1/128 the small-argument expansion avoids the
// singularity of the first interpolation cell. Saturate messages at 16.
float phi (float x)
{
  constexpr int steps = 512;
  static auto const table = [] {
    std::array<float, 16 * steps + 1> values {};
    for (size_t i = 1; i < values.size (); ++i)
      values[i] = static_cast<float> (-std::log (std::tanh (double (i) / (2 * steps))));
    return values;
  }();
  if (!(x < 16)) return table.back ();
  if (x < 1.f / 128) return -std::log (std::max (x * 0.5f, 1.12535175e-7f));
  float const p = x * steps;
  int const i = static_cast<int> (p);
  return table[i] + (p - i) * (table[i+1] - table[i]);
}

struct Graph
{
  std::array<int, 83> degree {};
  std::array<int, 83 * 7> bit {};
  Code code;

  Graph ()
  {
    ftx_ldpc174_91_tables_c (nullptr, bit.data (), degree.data (), nullptr);
    code.M = 83;
    code.N = 174;
    code.row_ptr.push_back (0);
    for (int check = 0; check < code.M; ++check)
      {
        for (int e = 0; e < degree[check]; ++e)
          {
            int& column = bit[7 * check + e];
            --column; // the Fortran-compatible parity tables are one-based
            code.col_idx.push_back (column);
          }
        code.row_ptr.push_back (static_cast<int> (code.col_idx.size ()));
      }
  }
};

// One 8-state factor per data symbol, linked directly to three variables
// in the (174,91) graph. Each outgoing bit message uses the evidence from
// the OTHER two bits only. The channel factor is replaced, never added
// repeatedly, as the parity checks update the posterior.
void demap (Scores const& scores, Llr& channel, Llr& post)
{
  for (int i = 0; i < 58; ++i)
    {
      float prior[3][2];
      for (int b = 0; b < 3; ++b)
        {
          int const j = 3*i + b;
          float const ext = std::clamp (post[j] - channel[j], -16.f, 16.f);
          prior[b][0] = ftx_expf (std::min (ext, 0.f));
          prior[b][1] = ftx_expf (std::min (-ext, 0.f));
        }
      float marginal[3][2] {};
      for (int v = 0; v < 8; ++v)
        {
          int const x = v >> 2, y = (v >> 1) & 1, z = v & 1;
          float const p = scores[i][v];
          marginal[0][x] += p * prior[1][y] * prior[2][z];
          marginal[1][y] += p * prior[0][x] * prior[2][z];
          marginal[2][z] += p * prior[0][x] * prior[1][y];
        }
      for (int b = 0; b < 3; ++b)
        {
          int const j = 3*i + b;
          float const next = std::clamp (std::log (marginal[b][0] / marginal[b][1]), -16.f, 16.f);
          post[j] += next - channel[j];
          channel[j] = next;
        }
    }
}

// Use the original observations, before LDPC feedback, to reject a word
// that disagrees with the audio. The sum is the log likelihood ratio
// against a uniform choice of tones. Require support in BOTH payloads;
// neither a Costas peak nor one clean half can validate the message.
bool supported (Scores const& scores, Llr const& initial, Decode& result)
{
  float evidence[2] {};
  for (int i = 0; i < 58; ++i)
    {
      auto const* bit = result.word.data () + 3*i;
      int const v = 4*bit[0] + 2*bit[1] + bit[2];
      float total = 0.0f;
      for (float p : scores[i]) total += p;
      evidence[i / 29] += std::log (8 * scores[i][v] / total);
    }
  // 77 unconstrained bits cost 77 ln 2 = 53.37 nats. The extra margin
  // is empirical, not a false-alarm probability for a fitted carrier.
  if (!(evidence[0] >= 22 && evidence[1] >= 22 && evidence[0] + evidence[1] >= 64))
    return false;

  float power = 0.0f;
  result.hard_errors = 0;
  result.distance = 0.0f;
  for (int i = 0; i < 174; ++i)
    {
      power += initial[i] * initial[i];
      if (result.word[i] != (initial[i] < 0))
        {
          ++result.hard_errors;
          result.distance += std::abs (initial[i]);
        }
    }
  if (result.hard_errors > 36 || !(power > 0.0f)) return false;
  result.distance *= 2.83f * std::sqrt (174.0f / power);
  return true;
}

struct V5Trace {
  float hz,start;
  bool fading=false;
  const char* status="input";
  int stage=0, sync=-1, best[3]={84,84,84};
  float power=-1;
  bool stop(const char* reason){status=reason;return false;}
  bool lens=false, cooler=false;
  ~V5Trace(){
    auto record=[&](prime_monitor::Tech tech){
      auto& diag=prime_monitor::diagnostic[tech];
      std::string_view reason(status);
      if(reason=="accepted") ++prime_monitor::meters[tech].actions;
      // Lens shares the secondary counters with the other monitor rows.
      else if(tech==prime_monitor::Lens && reason=="auto_skip") ++diag.extraTries;
      else if(reason=="stalled") ++diag.stalled;
      else if(reason=="osd_failed" || reason=="osd_reencode") ++diag.osd;
      else if(reason=="bp_support" || reason=="osd_support") ++diag.support;
      else ++diag.other;
    };
    if(lens) record(prime_monitor::Lens);
    if(cooler) record(prime_monitor::Cooler);
  }
};
bool joint_decode (Scores const& scores, Decode& result, Cancel cancel, Scores const* local=nullptr, V5Trace* tr=nullptr)
{
  static Graph const graph;
  std::array<float, 83 * 7> feedback {};
  Llr post {}, channel {}, initial {}, reliability {};
  bool const cooling=local!=nullptr;
  bool const temper=cooling && tr && tr->fading;
  int const rounds = cooling ? 24 : 16;
  int stale=0;
  Scores tempered {};
  std::array<float,58> entropy {};
  if(cooling)
    for(int i=0;i<58;++i) {
      float total=0;
      for(float v:scores[i]) total+=v;
      if(!(total>0)) return false;
      for(float v:scores[i]) if(v>0) entropy[i]-=(v/total)*std::log(v/total)/std::log(8.f);
    }
  for (int iteration = 0; iteration < rounds; ++iteration)
    {
      if ((iteration & 7) == 0 && cancel && cancel ()) return false;
      if (temper && iteration == 0 && !tr->cooler) {
        tr->cooler=true;
        coolerUses.fetch_add (1, std::memory_order_relaxed);
      }
      if(temper && iteration<12) {
        if(iteration%4==0)
          for(int i=0;i<58;++i) {
            float exponent=1.f/(1.f+(3-iteration/4)*0.42f*entropy[i]);
            for(int j=0;j<8;++j) tempered[i][j]=std::pow((*local)[i][j],exponent);
          }
        if(iteration==0) { Llr blank {}; demap(scores,initial,blank); }
        demap(tempered,channel,post);
      } else demap(cooling ? *local : scores,channel,post);
      if(iteration==0 && !temper) {
        if(cooling){ Llr blank {}; demap(scores,initial,blank); }
        else initial=channel;
      }
      for (int check = 0; check < 83; ++check)
        {
          int const n = graph.degree[check], offset = 7 * check;
          float values[7], terms[7];
          float total = 0.0f;
          bool parity = false;
          for (int e = 0; e < n; ++e)
            {
              int const edge = offset + e;
              float const v = post[graph.bit[edge]] - feedback[edge];
              values[e] = v;
              terms[e] = phi (std::abs (v));
              total += terms[e];
              parity ^= v < 0;
            }
          for (int e = 0; e < n; ++e)
            {
              int const edge = offset + e;
              float const magnitude = phi (total - terms[e]);
              float const raw = parity != (values[e] < 0) ? -magnitude : magnitude;
              feedback[edge] += 0.85f * (raw - feedback[edge]);
              post[graph.bit[edge]] = values[e] + feedback[edge];
            }
        }
      // Keep the channel and parity contributions balanced when the
      // messages oscillate. OSD will use the mean across the sweeps.
      for (int j = 0; j < 174; ++j) reliability[j] += post[j] + channel[j];
      int unsatisfied = 0;
      for (int check = 0; check < 83; ++check)
        {
          bool parity = false;
          for (int e = 0; e < graph.degree[check]; ++e)
            parity ^= post[graph.bit[7 * check + e]] < 0;
          unsatisfied += parity;
        }
      if(tr) tr->best[tr->stage-1]=std::min(tr->best[tr->stage-1],unsatisfied);
      if(cooling && tr && unsatisfied){
        stale=unsatisfied>=tr->best[2]+4 ? stale+1 : 0;
        // Keep promising second-pass candidates eligible for full OSD.
        if(iteration>=15 && stale>=4 && tr->best[1]>15 && tr->best[2]>15
           && !prime_profile::option("V7_FULL", nullptr)){
          return tr->stop("stalled");
        }
      }
      if (unsatisfied) continue;

      std::array<signed char, 174> encoded {};
      for (int i = 0; i < 174; ++i) result.word[i] = post[i] < 0;
      if (!ftx_encode174_91_message77_c (result.word.data (), encoded.data ())
          || encoded != result.word) continue;
      if(tr){tr->status="bp_support";} return supported (scores, initial, result);
    }

  if (cancel && cancel ()) return false;
  // Same (174,91) ordered-statistics decoder as the SIMD path. CRC is
  // independent of the reliability ordering. Do not fold it into the basis.
  DECODIUM_THREAD_OBJECT (OsdFast, osd, (graph.code, 3, 91, 64));
  std::array<int16_t, 174> quantized {};
  std::array<uint8_t, 174> bits {};
  for (int j = 0; j < 174; ++j)
    {
      float const llr = reliability[j] * (64.0f / (2 * rounds));
      quantized[j] = static_cast<int16_t> (std::lround (std::clamp (llr, -2047.f, 2047.f)));
    }
  if(tr) tr->status="osd_failed";
  if (!osd.decode (quantized.data (), bits.data (), initial.data ())) return false;
  std::copy (bits.begin (), bits.end (), result.word.begin ());
  std::array<signed char, 174> encoded {};
  if(tr) tr->status="osd_reencode";
  if(!ftx_encode174_91_message77_c(result.word.data(),encoded.data()) || encoded!=result.word) return false;
  if(tr) tr->status="osd_support";
  return supported(scores,initial,result);
}

void estimate (Frame const& frame, float beta, C const* pilots, Track& track, Scores& scores)
{
  float const a = std::arg (pilots[1]);
  float const left = std::arg (pilots[0] * std::conj (pilots[1]));
  float const right = std::arg (pilots[2] * std::conj (pilots[1]));
  float best = -1.e30f;

  for (int i = -2; i <= 2; ++i)
    for (int j = -2; j <= 2; ++j)
      {
        float const b = 0.5f * (right - left + tau * (j - i));
        float const c = 0.5f * (right + left + tau * (j + i));
        if (std::abs (c) > 6.0f) continue;
        Track const h {a, b, c, 0.0f};
        // Weak curvature prior to avoid choosing a whole extra turn
        // through a pair of otherwise equally likely phase tracks.
        float const score = evaluate (frame, beta, h, nullptr, nullptr) - 0.35f * c * c;
        if (score > best) { track = h; best = score; }
      }
  for (int i = 0; i < 4; ++i)
    {
      Fit fit;
      evaluate (frame, beta, track, nullptr, &fit);
      fit.update (track);
    }
  evaluate (frame, beta, track, &scores, nullptr);
}

// Estimate phase and noise separately. A sign reversal, independent gains
// and local oscillator phase changes between transmissions are normal.
bool observe (Spectra const& raw, Scores& scores)
{
  Frame frame;
  float noise = 0;
  C pilots[3] {};
  for (int k = 0; k < 79; ++k)
    for (int t = 0; t < 8; ++t) {
      auto z = raw[8*k+t];
      if (!std::isfinite(std::norm(z))) return false;
      frame[k][t] = z;
      if (k % 36 >= 7) continue;
      if (t == costas[k % 36]) pilots[k/36] += z;
      else noise += std::norm(z);
    }
  noise /= 147.f;
  if (!(noise > 0) || !std::isfinite(noise)) return false;
  float const amplitude2 = (std::norm(pilots[0])+std::norm(pilots[1])+std::norm(pilots[2]))
                            / (147 * noise) - 1.f / 7;
  if (!(amplitude2 >= .55f) || !std::isfinite(amplitude2)) return false;
  float const scale = 1.f/std::sqrt(noise);
  for (auto& symbol : frame)
    for (auto& z : symbol) {
      z *= scale;
      if (!(std::norm(z) < 1.e12f)) return false;
    }
  Track track {};
  estimate(frame, 2.f*std::clamp(std::sqrt(amplitude2), 1.f, 2.5f), pilots, track, scores);
  return true;
}

// The same calls can be followed by different reports. Demand support
// for the decoded word independently in both data blocks of each slot.
bool confirms (Scores const& scores, Decode const& hit)
{
  float evidence[2] {};
  for (int i = 0; i < 58; ++i) {
    auto bit = hit.word.data() + 3*i;
    int const v = 4*bit[0]+2*bit[1]+bit[2];
    float sum = 0;
    for (auto p : scores[i]) sum += p;
    evidence[i/29] += std::log(8*scores[i][v]/sum);
  }
  return evidence[0] >= 12 && evidence[1] >= 12 && evidence[0]+evidence[1] >= 36;
}

bool decode_impl (C const* samples, int count, Peak const& peak, Decode& result,
                  Scores& scores, Cancel cancel, bool retry=false, bool* ready=nullptr, bool selective=false, bool notch=false)
{
  V5Trace trace{peak.frequency,peak.start};
  trace.lens=retry;
  if ((cancel && cancel ()) || !samples || count < 79 * 32 || !std::isfinite (peak.frequency)
      || !(peak.start >= -0.02f && peak.start < 2.4f)) return trace.stop("input");
  int const start = align (samples, count, static_cast<int> (std::lround (200 * peak.start)));
  if (start < 0 || start + 79 * 32 > count) return trace.stop("alignment");

  Frame frame;
  float noise = 0.0f;
  C pilots[3] {};
  result.sync_hits = 0;
  for (int k = 0; k < 79; ++k)
    {
      int const pilot = k % 36 < 7 ? costas[k % 36] : -1;
      float strongest = 0.0f;
      for (int t = 0; t < 8; ++t)
        {
          C const z = correlate (samples + start + k * 32, t);
          frame[k][t] = z;
          result.magnitudes[k*8 + t] = std::abs (z);
          if (t == pilot) pilots[k / 36] += z;
          else if (pilot >= 0)
            {
              noise += std::norm (z);
              strongest = std::max (strongest, std::norm (z));
            }
        }
      if (pilot >= 0 && std::norm (frame[k][pilot]) > strongest) ++result.sync_hits;
    }
  noise /= 147.0f;
  trace.sync=result.sync_hits;
  if (!(noise > 0) || !std::isfinite (noise) || result.sync_hits < 6) return trace.stop("noise_or_sync");
  float const amplitude2 = (std::norm (pilots[0]) + std::norm (pilots[1]) + std::norm (pilots[2]))
                            / (147 * noise) - 1.f / 7;
  if(auto* pool=decodium::prime8::active10; !retry && pool && amplitude2>=.55f && result.sync_hits>=7 && pool->count<16){
    auto& o=pool->peaks[pool->count++];
    o.hz=peak.frequency;
    o.dt=start/200.f-.5f;
    o.sync=result.sync_hits;
    for(int k=0;k<79;++k) for(int t=0;t<8;++t) o.spectra[k*8+t]=frame[k][t];
  }
  trace.power=amplitude2;
  if(!std::isfinite(amplitude2)) return trace.stop("invalid_power");
  if(amplitude2<1.f){
    if(!prime_profile::option("COOL_EARLY") || amplitude2<0.55f || result.sync_hits<7) return trace.stop("power_or_sync");
    int consistent=0;
    for(auto z:pilots) consistent+=std::norm(z)>7.f*noise*3.5f;
    if(consistent<2) return trace.stop("pilot_consistency");
  }
  float const inverse = 1.f / std::sqrt (noise);
  for (auto& spectrum : frame)
    for (auto& z : spectrum)
      {
        z *= inverse;
        if (!(std::norm (z) < 1.e12f)) return trace.stop("invalid_sample");
      }
  float const beta = 2.0f * std::clamp (std::sqrt (amplitude2), 1.2f, 2.5f);


  if (ready || retry) {
    std::array<float,79> floor79{}, third{};
    int broadband = 0;
    float peakBroadband = 0.f;
    for(int k=0;k<79;k++){
      std::array<float,8> e{};
      for(int t=0;t<8;t++) e[t]=std::norm(frame[k][t]);
      std::sort(e.begin(),e.end());
      third[k] = e[2];
      floor79[k]=(e[3]+e[4])*.5f;
    }

    int changed=0; float strongestRatio=0;
    for(int k=0;k<79;++k) if(k%36>=7){
      // Exclude the tested symbol and keep windows inside the frame.
      std::array<float,4> levels{};
      int i=0;
      for(int width : {7,11,13,17}){
        int first=std::clamp(k-width/2,0,79-width);
        std::array<float,16> ref{};
        int n=0;
        for(int p=first;p<first+width;++p)
          if(p!=k) ref[n++]=floor79[p];
        std::sort(ref.begin(),ref.begin()+n);
        levels[i++]=0.5f*(ref[n/2-1]+ref[n/2]);
      }
      std::sort(levels.begin(),levels.end());
      float limit=1.5f*(levels[1]+levels[2]);
      if(floor79[k]>limit && limit>0){
        strongestRatio=std::max(strongestRatio,floor79[k]/limit);
        // V5 requires excess energy in at least six of the eight tone bins.
        // Narrow interferers alone should not trigger another LDPC pass.
        if (selective && third[k] > limit) {
          ++broadband;
          peakBroadband = std::max(peakBroadband, third[k] / limit);
        }
        if (retry) {
          float const gain = (selective && third[k] > limit ? 0.5f : 1.f)
                             * (limit / floor79[k]);
          for (auto& z : frame[k]) z *= gain;
        }
        ++changed;
      }
    }
    // After ordinary decoding, test persistent narrow interference on data
    // symbols only. Require support on adjacent symbols, never mask pilots.
    const bool lens6=prime_profile::flag("DECODIUM_LENS6");
    if(lens6 && selective && (ready || notch)){
      int affectedSymbols=0;
      // The eligibility pass only reads the frame. Use a snapshot for clipping
      // so each decision sees the same adjacent symbols.
      Frame snapshot;
      if(notch) snapshot=frame;
      const auto& raw=notch ? snapshot : frame;
      for(int k=1;k<78;++k){
        if(k%36<7) continue;
        bool affected=false;
        for(int t=0;t<8;++t){
          const float p=std::norm(raw[k][t]);
          const float limit=std::max(12.f,12.f*floor79[k]);
          if(p<=limit || std::norm(raw[k-1][t])<8.f || std::norm(raw[k+1][t])<8.f) continue;
          if(notch) frame[k][t]*=std::sqrt(4.f/p);
          affected=true;
        }
        if(affected) ++affectedSymbols;
        if(ready && affectedSymbols>=2) break;
      }
      if(ready && affectedSymbols>=2 && result.sync_hits>=8 && amplitude2>=1.f) *ready=true;
    }
    if (ready) {
      *ready = *ready || (selective ? ((broadband >= 2 && strongestRatio >= 2.f) || peakBroadband >= 4.f)
                         : (changed >= 2 && strongestRatio >= 2.f));
    }
  }
  Track track {};
  estimate (frame, beta, pilots, track, scores);
  trace.stage=1; trace.status="incomplete"; if (!joint_decode (scores, result, cancel,nullptr,&trace))
    {
      if (cancel && cancel ()) return trace.stop("cancel");
      // Local phase wander. A data symbol cannot vote for its own phase:
      // use the soft tone means of its neighbours and the known pilots.
      auto const original=frame;
      std::array<C, 79> residual {};
      for (int k = 0, i = 0; k < 79; ++k)
        {
          if (k % 36 < 7)
            {
              int const t = costas[k % 36];
              residual[k] = frame[k][t] * carrier (-(t - 3) * track.delay);
            }
          else
            {
              float total = 0.0f;
              for (int v = 0; v < 8; ++v)
                {
                  int const t = gray[v];
                  residual[k] += frame[k][t] * carrier (-(t - 3) * track.delay) * scores[i][v];
                  total += scores[i][v];
                }
              residual[k] /= total;
              ++i;
            }
          residual[k] *= carrier (-track.phase ((k - 39) / 36.f));
        }
      for (int k = 0; k < 79; ++k)
        {
          C sum {};
          for (int n = std::max (0, k - 7); n <= std::min (78, k + 7); ++n)
            if (n != k) sum += residual[n] * float (8 - std::abs (k - n));
          C const rot = carrier (-0.85f * std::clamp (std::arg (sum), -0.75f, 0.75f));
          for (C& z : frame[k]) z *= rot;
        }
      evaluate (frame, beta, track, &scores, nullptr);
      trace.stage=2; trace.status="incomplete"; if (!joint_decode (scores, result, cancel,nullptr,&trace)) {
        if(!prime_profile::option("PRIME_COOLING") || (cancel && cancel())) return trace.stop("disabled_or_cancel");
                Scores local {};

        // Dispersion of block energy above the normalized eight-tone noise floor.
        float sumPower=0, sumSquared=0;
        for(int b=0;b<8;++b){
          int lo=b*79/8, hi=(b+1)*79/8;
          float energy=0;
          for(int k=lo;k<hi;++k)
            for(C z:original[k]) energy+=std::norm(z);
          float p=std::max(0.f,energy/(hi-lo)-8.f);
          sumPower+=p;
          sumSquared+=p*p;
        }
        trace.fading=8*sumSquared>1.45f*sumPower*sumPower;
        // Auto mode reserves the third pass for credible sync and a near miss.
        auto const automatic = prime_profile::option("DECODIUM_COOLER_AUTO");
        if (automatic && automatic[0]=='1' && !automatic[1] &&
            (result.sync_hits < 7 || std::min(trace.best[0],trace.best[1]) > (trace.fading ? 24 : 15)))
          return trace.stop("auto_skip");
        if(!trace.fading){
        // Independent random-walk models for the in-phase and quadrature
        // channel components. Store predictions before observing symbol k.
        std::array<C,79> weighted {};
        std::array<float,79> precision {};
        for(int dir : {1,-1}) {
          C gain {0.5f*beta,0.f};
          float variance=2.f;
          for(int n=0;n<79;++n) {
            int k=dir==1?n:78-n;
            variance+=0.075f;
            weighted[k]+=gain/variance;
            precision[k]+=1.f/variance;
            bool pilot=k%36<7;
            float observationNoise=pilot?0.5f:1.6f;
            C obs=residual[k];
            // Soft tone selection biases the projection up in a fade.
            if(!pilot) obs-=C{0.65f,0.f};
            float K=variance/(variance+observationNoise);
            gain+=K*(obs-gain);
            variance*=1.f-K;
          }
        }

        for(int k=0,i=0;k<79;++k) {
          if(k%36<7) continue;
          C gain=weighted[k]/precision[k];
          float phase=std::clamp(std::arg(gain),-1.f,1.f);
          float strength=std::clamp(2.f*std::abs(gain),0.25f,6.f);
          C rot=carrier(-track.phase((k-39)/36.f)-phase);
          float top=-1.e30f;
          for(int v=0;v<8;++v) {
            int t=gray[v];
            float ll=strength*(original[k][t]*rot*carrier(-(t-3)*track.delay)).real();
            local[i][v]=ll;
            top=std::max(top,ll);
          }
          for(float& ll:local[i]) ll=std::max(1.e-12f,ftx_expf(ll-top));
          ++i;
        }
        } else local=scores;
        trace.stage=3; trace.status="incomplete";
        bool ok;
        if(trace.fading) {
          prime_monitor::Timer timer(prime_monitor::Cooler);
          ok=joint_decode(scores,result,cancel,&local,&trace);
          // A bounded second attempt for fading near misses. Reduce the
          // influence of unreliable symbols without changing support checks.
          const bool cooler2=prime_profile::flag("DECODIUM_COOLER2");
          // Do not rerun a converged word rejected by the signal evidence test.
          const std::string_view reason=trace.status;
          if(!ok && cooler2 && (reason=="osd_failed" || reason=="osd_reencode") &&
             trace.best[2]<=14 && result.sync_hits>=8 && !(cancel && cancel())){
            auto& diag=prime_monitor::diagnostic[prime_monitor::Cooler];
            const auto weights=prime_adaptive::weights<79,8>([&](int i){return std::norm(original[i/8][i%8]);});
            int affected=0;
            for(int i=0;i<58;++i) affected+=weights[data_symbol(i)]<0.8f;
            if(affected<2) return false;
            ++diag.extraTries;
            for(int i=0;i<58;++i)
              for(float& p:local[i]) p=std::pow(std::max(p,1.e-12f),weights[data_symbol(i)]);
            trace.status="incomplete";
            ok=joint_decode(scores,result,cancel,&local,&trace);
            if(ok) ++diag.extraHits;
          }
          result.coolerRecovered=ok;
        } else ok=joint_decode(scores,result,cancel,&local,&trace);
        if(!ok) return false;
      }
    }
  result.frequency = std::round (peak.frequency * 16) / 16 + track.b / (tau * 36 * period);
  result.start = start / 200.f - track.delay * period / tau;
  trace.status="accepted";
  return true;
}
}

bool decodeAdaptive (Spectra const& current, Decode& result)
{
  Scores scores;
  if (!observe (current, scores)) return false;
  auto w = prime_adaptive::weights<79,8> ([&] (int i) { return std::norm (current[i]); });
  for (int i = 0; i < 58; ++i)
    for (auto& p : scores[i])
      p = std::pow (std::max (p, 1.e-12f), w[data_symbol (i)]);
  if (!joint_decode (scores, result, nullptr) || !confirms (scores, result)) return false;
  for (size_t i = 0; i < current.size (); ++i)
    result.magnitudes[i] = std::abs (current[i])*1000.f;
  return true;
}

bool decodeTriple (Spectra const& first, Spectra const& second, Spectra const& current, Decode& result)
{
  if (first==second || first==current || second==current) return false;
  Scores a,b,c,joint;
  if (!observe(first,a) || !observe(second,b) || !observe(current,c)) return false;
  for (int k=0;k<58;++k)
    for (int t=0;t<8;++t)
      joint[k][t]=std::max(1.e-12f,a[k][t]*b[k][t]*c[k][t]);
  Decode candidate{};
  if (!joint_decode(joint,candidate,nullptr) || !confirms(a,candidate) ||
      !confirms(b,candidate) || !confirms(c,candidate)) return false;
  for (size_t i=0;i<current.size();++i)
    candidate.magnitudes[i]=std::abs(current[i])*1000.f;
  result=candidate;
  return true;
}

bool decodePair (Spectra const& previous, Spectra const& current, Decode& result)
{
  if (previous == current) return false;
  Scores a, b, joint;
  if (!observe(previous, a) || !observe(current, b)) return false;
  for (int k = 0; k < 58; ++k)
    for (int t = 0; t < 8; ++t)
      joint[k][t] = std::max(1.e-12f, a[k][t]*b[k][t]);
  if (!joint_decode(joint, result, nullptr) || !confirms(a, result) || !confirms(b, result))
    return false;
  for (size_t i = 0; i < current.size(); ++i)
    result.magnitudes[i] = std::abs(current[i])*1000.f;
  return true;
}

bool decode (C const* samples, int count, Peak const& peak, Decode& result, Cancel cancel)
{
  Scores scores;
  result.coolerRecovered = false;
  result.lens79_retry = false;
  auto const mode = prime_profile::option("DECODIUM_PRIMELENS79", "5");
  bool ready=false;
  bool const selective = mode && mode[0]=='5' && !mode[1];
  bool const enabled = selective || (mode && mode[0]=='4' && !mode[1]);
  if (decode_impl(samples,count,peak,result,scores,cancel,false,
                  enabled ? &ready : nullptr, selective)) return true;
  if(!ready || (cancel && cancel())) return false;
  result.lens79_retry = true;
  prime_monitor::Timer timer(prime_monitor::Lens);
  Decode extra{};
  Scores rescored{};
  const bool notch=prime_profile::flag("DECODIUM_LENS6") && selective;
  if(!decode_impl(samples,count,peak,extra,rescored,cancel,true,nullptr,selective,notch)) return false;
  result=extra;
  result.lens79_retry = true;
  return true;
}

bool contradicted (C const* samples, int count, Peak const& peak,
                   std::array<int, 79> const& tones, Cancel cancel)
{
  Decode alternative;
  Scores scores;
  if (!decode_impl (samples, count, peak, alternative, scores, cancel)
      || std::abs (alternative.frequency - peak.frequency) > 0.6f
      || std::abs (alternative.start - peak.start) > 0.02f) return false;

  // Compare only differing symbols at the same time and frequency. Both
  // hypotheses see the same phase fit and the same pre-LDPC observations.
  float margin = 0.0f;
  for (int i = 0; i < 58; ++i)
    {
      int const tone = tones[data_symbol (i)];
      if (tone < 0 || tone > 7) return false;
      auto const* bit = alternative.word.data () + 3*i;
      int const v = 4*bit[0] + 2*bit[1] + bit[2];
      if (gray[v] == tone) continue;
      int const original = static_cast<int> (std::find (gray, gray + 8, tone) - gray);
      margin += std::log (scores[i][v] / scores[i][original]);
    }
  return margin > 12.0f;
}
}
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif
prime_monitor::Tick prime_monitor::cpuUs(bool process)
{
#ifdef _WIN32
  FILETIME start,end,kernel,user;
  bool ok = process ? GetProcessTimes(GetCurrentProcess(),&start,&end,&kernel,&user)
                    : GetThreadTimes(GetCurrentThread(),&start,&end,&kernel,&user);
  if (!ok) return 0;
  auto ticks=[](FILETIME t) { return (Tick(t.dwHighDateTime)<<32)+t.dwLowDateTime; };
  return (ticks(kernel)+ticks(user))/10;
#elif defined(CLOCK_THREAD_CPUTIME_ID) && defined(CLOCK_PROCESS_CPUTIME_ID)
  timespec t{};
  clock_gettime(process ? CLOCK_PROCESS_CPUTIME_ID : CLOCK_THREAD_CPUTIME_ID,&t);
  return t.tv_sec*1000000LL+t.tv_nsec/1000;
#else
  return 0;
#endif
}
