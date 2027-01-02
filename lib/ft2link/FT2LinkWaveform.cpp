#include "lib/ft2link/FT2LinkWaveform.hpp"

#include "lib/ft2link/FT2LinkPhysical.hpp"

#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <utility>

namespace decodium
{
namespace ft2link
{
namespace
{
constexpr double kPi {3.141592653589793238462643383279502884};
constexpr std::size_t kLengthSymbols {8};
constexpr std::size_t kW2300Subcarriers {4};
constexpr std::uint8_t kNarrowPacketMagic0 {'N'};
constexpr std::uint8_t kNarrowPacketMagic1 {'2'};
constexpr std::uint8_t kNarrowPacketVersion {1};

struct ToneBasis
{
  std::vector<std::vector<double> > i;
  std::vector<std::vector<double> > q;
};

struct SubcarrierBasis
{
  std::vector<std::vector<double> > i;
  std::vector<std::vector<double> > q;
};

struct SymbolDecision
{
  std::uint8_t symbol {0};
  double bestPower {0.0};
  double secondPower {0.0};
};

struct DecodeCandidate
{
  bool ok {false};
  std::vector<std::uint8_t> packet;
  W500DecodeMetrics metrics;
};

struct W2300SymbolState
{
  double i[kW2300Subcarriers] {0.0, 0.0, 0.0, 0.0};
  double q[kW2300Subcarriers] {0.0, 0.0, 0.0, 0.0};
};

struct W2300DecodeCandidate
{
  bool ok {false};
  std::vector<std::uint8_t> packet;
  W2300DecodeMetrics metrics;
};

struct W2300DecodeSearchResult
{
  W2300DecodeCandidate candidate;
  Frame frame;
  bool hasFrame {false};
};

struct NarrowToneBasis
{
  std::vector<std::vector<double> > i;
  std::vector<std::vector<double> > q;
};

struct NarrowSymbolDecision
{
  std::uint8_t bit {0};
  double bestPower {0.0};
  double secondPower {0.0};
};

struct NarrowDecodeCandidate
{
  bool ok {false};
  Frame frame;
  NarrowDecodeMetrics metrics;
};

struct NarrowCenterEstimate
{
  bool ok {false};
  double centerFrequencyHz {0.0};
  double score {0.0};
  double secondScore {0.0};
};

std::vector<std::uint8_t> const& preambleSymbols ()
{
  static std::vector<std::uint8_t> const symbols {
    0, 3, 0, 3, 0, 3, 0, 3,
    3, 0, 3, 0, 3, 0, 3, 0
  };
  return symbols;
}

std::vector<std::uint8_t> const& syncSymbols ()
{
  static std::vector<std::uint8_t> const symbols {0, 1, 3, 2, 3, 1, 0, 2};
  return symbols;
}

std::vector<std::uint8_t> const& narrowPreambleBytes ()
{
  static std::vector<std::uint8_t> const bytes {
    0x55u, 0x55u, 0x55u, 0x55u, 0x33u, 0xccu
  };
  return bytes;
}

std::vector<std::uint8_t> const& narrowSyncBytes ()
{
  static std::vector<std::uint8_t> const bytes {0xd4u, 0x7au, 0xb2u};
  return bytes;
}

void setError (std::string* error, char const* message)
{
  if (error)
    {
      *error = message;
    }
}

double narrowToneFrequency (std::uint8_t bit,
                            NarrowWaveformConfig const& config);

int samplesPerSymbol (W500WaveformConfig const& config)
{
  if (config.sampleRate <= 0.0 || config.symbolRate <= 0.0)
    {
      return 0;
    }
  double const exact = config.sampleRate / config.symbolRate;
  int const rounded = static_cast<int> (std::lround (exact));
  if (rounded <= 0 || std::fabs (exact - double (rounded)) > 1.0e-6)
    {
      return 0;
    }
  return rounded;
}

int samplesPerSymbol (W2300WaveformConfig const& config)
{
  if (config.sampleRate <= 0.0 || config.symbolRate <= 0.0)
    {
      return 0;
    }
  double const exact = config.sampleRate / config.symbolRate;
  int const rounded = static_cast<int> (std::lround (exact));
  if (rounded <= 0 || std::fabs (exact - double (rounded)) > 1.0e-6)
    {
      return 0;
    }
  return rounded;
}

int samplesPerSymbol (NarrowWaveformConfig const& config)
{
  if (config.sampleRate <= 0.0 || config.symbolRate <= 0.0)
    {
      return 0;
    }
  double const exact = config.sampleRate / config.symbolRate;
  int const rounded = static_cast<int> (std::lround (exact));
  if (rounded <= 0 || std::fabs (exact - double (rounded)) > 1.0e-6)
    {
      return 0;
    }
  return rounded;
}

bool validateConfig (W500WaveformConfig const& config, std::string* error)
{
  if (samplesPerSymbol (config) <= 0)
    {
      setError (error, "W500 sample rate must be an integer multiple of symbol rate");
      return false;
    }
  if (config.toneSpacingHz <= 0.0 || config.centerFrequencyHz <= 0.0)
    {
      setError (error, "invalid W500 tone configuration");
      return false;
    }
  if (config.gain <= 0.0 || config.gain > 1.0)
    {
      setError (error, "W500 gain must be in the range (0, 1]");
      return false;
    }
  double const lowest = config.centerFrequencyHz - 1.5 * config.toneSpacingHz;
  double const highest = config.centerFrequencyHz + 1.5 * config.toneSpacingHz;
  if (lowest <= 0.0 || highest >= config.sampleRate * 0.5)
    {
      setError (error, "W500 tones must fit below Nyquist");
      return false;
    }
  return true;
}

bool validateConfig (W2300WaveformConfig const& config, std::string* error)
{
  if (samplesPerSymbol (config) <= 0)
    {
      setError (error, "W2300 sample rate must be an integer multiple of symbol rate");
      return false;
    }
  if (config.subcarrierSpacingHz <= 0.0 || config.centerFrequencyHz <= 0.0)
    {
      setError (error, "invalid W2300 subcarrier configuration");
      return false;
    }
  if (config.gain <= 0.0 || config.gain > 1.0)
    {
      setError (error, "W2300 gain must be in the range (0, 1]");
      return false;
    }
  double const lowest = config.centerFrequencyHz - 1.5 * config.subcarrierSpacingHz;
  double const highest = config.centerFrequencyHz + 1.5 * config.subcarrierSpacingHz;
  if (lowest <= 0.0 || highest >= config.sampleRate * 0.5)
    {
      setError (error, "W2300 subcarriers must fit below Nyquist");
      return false;
    }
  return true;
}

bool validateConfig (NarrowWaveformConfig const& config, std::string* error)
{
  if (samplesPerSymbol (config) <= 0)
    {
      setError (error, "NARROW sample rate must be an integer multiple of symbol rate");
      return false;
    }
  if (config.toneSpacingHz <= 0.0 || config.centerFrequencyHz <= 0.0)
    {
      setError (error, "invalid NARROW tone configuration");
      return false;
    }
  if (config.gain <= 0.0 || config.gain > 1.0)
    {
      setError (error, "NARROW gain must be in the range (0, 1]");
      return false;
    }
  if (config.bitRepetition < 1 || (config.bitRepetition % 2) == 0)
    {
      setError (error, "NARROW bit repetition must be a positive odd number");
      return false;
    }
  double const lowest = config.centerFrequencyHz - 0.5 * config.toneSpacingHz;
  double const highest = config.centerFrequencyHz + 0.5 * config.toneSpacingHz;
  if (lowest <= 0.0 || highest >= config.sampleRate * 0.5)
    {
      setError (error, "NARROW tones must fit below Nyquist");
      return false;
    }
  return true;
}

double toneEnergy (std::vector<float> const& wave,
                   std::size_t start,
                   std::size_t count,
                   double sampleRate,
                   double frequencyHz)
{
  if (count == 0u || sampleRate <= 0.0 || frequencyHz <= 0.0)
    {
      return 0.0;
    }

  double const omega = 2.0 * kPi * frequencyHz / sampleRate;
  double const cosStep = std::cos (omega);
  double const sinStep = std::sin (omega);
  double cosPhase = 1.0;
  double sinPhase = 0.0;
  double iAcc = 0.0;
  double qAcc = 0.0;
  for (std::size_t i = 0; i < count; ++i)
    {
      double const sample = static_cast<double> (wave[start + i]);
      iAcc += sample * cosPhase;
      qAcc -= sample * sinPhase;

      double const nextCos = cosPhase * cosStep - sinPhase * sinStep;
      double const nextSin = sinPhase * cosStep + cosPhase * sinStep;
      cosPhase = nextCos;
      sinPhase = nextSin;
    }

  return (iAcc * iAcc + qAcc * qAcc) / static_cast<double> (count);
}

NarrowCenterEstimate estimateNarrowCenter (
    std::vector<float> const& wave,
    NarrowWaveformConfig const& config)
{
  NarrowCenterEstimate estimate;
  if (wave.empty () || config.sampleRate <= 0.0 || config.toneSpacingHz <= 0.0)
    {
      return estimate;
    }

  // Use a bounded acquisition window so live RX does not turn a long busy
  // channel into an unbounded coarse scan.  Eight seconds covers the current
  // NARROW control bursts while keeping the estimator cheap enough for the
  // worker thread.
  std::size_t const maxSamples = std::max<std::size_t> (
      1u, static_cast<std::size_t> (std::lround (config.sampleRate * 8.0)));
  std::size_t const count = std::min (wave.size (), maxSamples);
  std::size_t const start = wave.size () - count;

  auto observeCenter = [&] (double centerHz) {
    NarrowWaveformConfig candidate = config;
    candidate.centerFrequencyHz = centerHz;
    std::string ignored;
    if (!validateConfig (candidate, &ignored))
      {
        return;
      }

    double const score =
        toneEnergy (wave, start, count, config.sampleRate,
                    narrowToneFrequency (0u, candidate))
        + toneEnergy (wave, start, count, config.sampleRate,
                      narrowToneFrequency (1u, candidate));
    if (score > estimate.score)
      {
        estimate.secondScore = estimate.score;
        estimate.score = score;
        estimate.centerFrequencyHz = centerHz;
        estimate.ok = true;
      }
    else if (score > estimate.secondScore)
      {
        estimate.secondScore = score;
      }
  };

  observeCenter (config.centerFrequencyHz);
  for (double centerHz = 400.0; centerHz <= 2600.0; centerHz += 25.0)
    {
      observeCenter (centerHz);
    }
  return estimate;
}

std::uint8_t dibitToTone (std::uint8_t dibit)
{
  static std::uint8_t const map[4] {0, 1, 3, 2};
  return map[dibit & 0x03u];
}

std::uint8_t toneToDibit (std::uint8_t tone)
{
  static std::uint8_t const map[4] {0, 1, 3, 2};
  return map[tone & 0x03u];
}

void appendLengthSymbols (std::vector<std::uint8_t>& symbols, std::uint16_t length)
{
  for (int shift = 14; shift >= 0; shift -= 2)
    {
      symbols.push_back (dibitToTone (static_cast<std::uint8_t> ((length >> shift) & 0x03u)));
    }
}

void appendByteSymbols (std::vector<std::uint8_t>& symbols, std::uint8_t byte)
{
  for (int shift = 6; shift >= 0; shift -= 2)
    {
      symbols.push_back (dibitToTone (static_cast<std::uint8_t> ((byte >> shift) & 0x03u)));
    }
}

std::uint16_t readLength (std::vector<std::uint8_t> const& symbols, std::size_t offset)
{
  std::uint16_t value = 0;
  for (std::size_t i = 0; i < kLengthSymbols; ++i)
    {
      value = static_cast<std::uint16_t> ((value << 2) | toneToDibit (symbols[offset + i]));
    }
  return value;
}

std::uint8_t readByte (std::vector<std::uint8_t> const& symbols, std::size_t offset)
{
  std::uint8_t value = 0;
  for (std::size_t i = 0; i < 4; ++i)
    {
      value = static_cast<std::uint8_t> ((value << 2) | toneToDibit (symbols[offset + i]));
    }
  return value;
}

int w2300ModeRepetitionFactor (W2300RateMode mode)
{
  switch (mode)
    {
    case W2300RateMode::Fast: return 1;
    case W2300RateMode::Robust: return 1;
    case W2300RateMode::Weak: return 2;
    case W2300RateMode::Deep: return 4;
    case W2300RateMode::Ultra: return 8;
    default: return 0;
    }
}

unsigned parityW2300 (std::uint8_t value)
{
  value ^= static_cast<std::uint8_t> (value >> 4u);
  value ^= static_cast<std::uint8_t> (value >> 2u);
  value ^= static_cast<std::uint8_t> (value >> 1u);
  return value & 1u;
}

// W2300 mother code: terminated K=7, rate 1/2, generators 171 and 133
// (octal). The four trailing alignment bits never enter the trellis.
std::vector<std::uint8_t> encodeW2300Convolutional (
    std::vector<std::uint8_t> const& packet)
{
  if (packet.empty ())
    {
      return {};
    }
  std::size_t const inputBits = packet.size () * 8u;
  std::size_t const codedBits = 2u * (inputBits + 6u);
  std::vector<std::uint8_t> coded ((codedBits + 7u) / 8u, 0u);
  std::size_t bitIndex = 0u;
  std::uint8_t state = 0u;
  auto appendBit = [&] (unsigned bit) {
    if (bit != 0u)
      {
        coded[bitIndex / 8u] = static_cast<std::uint8_t> (
            coded[bitIndex / 8u] | (1u << (7u - bitIndex % 8u)));
      }
    ++bitIndex;
  };
  auto encodeBit = [&] (unsigned inputBit) {
    std::uint8_t const reg = static_cast<std::uint8_t> (
        ((static_cast<unsigned> (state) << 1u) | inputBit) & 0x7fu);
    state = static_cast<std::uint8_t> (reg & 0x3fu);
    appendBit (parityW2300 (static_cast<std::uint8_t> (reg & 0x79u)));
    appendBit (parityW2300 (static_cast<std::uint8_t> (reg & 0x5bu)));
  };

  for (std::uint8_t byte : packet)
    {
      for (int bit = 7; bit >= 0; --bit)
        {
          encodeBit ((byte >> bit) & 1u);
        }
    }
  for (int tail = 0; tail < 6; ++tail)
    {
      encodeBit (0u);
    }
  return coded;
}

bool decodeW2300Convolutional (std::vector<double> const& codedMetrics,
                              std::vector<std::uint8_t>* packet,
                              Frame* checkedFrame = nullptr,
                              std::chrono::steady_clock::time_point deadline =
                                  std::chrono::steady_clock::time_point::max ())
{
  if (!packet || codedMetrics.empty () || codedMetrics.size () % 8u != 0u)
    {
      return false;
    }
  std::size_t const codedBytes = codedMetrics.size () / 8u;
  if (codedBytes < 4u || ((codedBytes - 2u) & 1u) != 0u)
    {
      return false;
    }
  // Encoder emits 2*(inputBits+6) bits, then four zero alignment bits.
  std::size_t const codedBits = codedMetrics.size () - 4u;
  std::size_t const trellisSteps = codedBits / 2u;
  if (trellisSteps < 6u || (trellisSteps - 6u) % 8u != 0u)
    {
      return false;
    }
  std::size_t const inputBits = trellisSteps - 6u;
  constexpr std::size_t kStates = 64u;
  constexpr double kImpossible = -1.0e300;
  std::array<double, kStates> current;
  std::array<double, kStates> next;
  current.fill (kImpossible);
  current[0] = 0.0;
  // Each pair of predecessor states differs only in the high bit.
  // Both generators include that bit, so the two branch scores are
  // opposites. Store just the winning high bit for each destination.
  static auto const branches = [] {
    std::array<unsigned, kStates> table {};
    for (unsigned reg = 0; reg < kStates; ++reg)
      table[reg] = 2u * parityW2300 (reg & 0x79u) + parityW2300 (reg & 0x5bu);
    return table;
  } ();
  // Store competing path costs only for the last, CRC-aided pass. A
  // maximum W2300 frame needs about 504 KiB of temporary storage here.
  std::vector<float> margins;
  if (checkedFrame)
    margins.resize (trellisSteps * kStates);
  std::vector<std::uint64_t> previous (trellisSteps);
  for (std::size_t step = 0u; step < trellisSteps; ++step)
    {
      double const a = codedMetrics[step * 2u];
      double const b = codedMetrics[step * 2u + 1u];
      double const scores[] {a + b, a - b, b - a, -a - b};
      std::uint64_t winners = 0;
      for (std::size_t dest = 0; dest < kStates; ++dest)
        {
          double const branch = scores[branches[dest]];
          double const low = current[dest >> 1u] + branch;
          double const high = current[(dest >> 1u) + 32u] - branch;
          next[dest] = std::max (low, high);
          if (checkedFrame)
            margins[step * kStates + dest] = static_cast<float> (std::abs (low - high));
          winners |= std::uint64_t (high > low) << dest;
        }
      previous[step] = winners;
      current = next;
    }

  if (current[0] <= kImpossible * 0.5)
    {
      return false;
    }
  // Try the best path first, then at most twelve alternative paths,
  // each taking the runner-up predecessor at one low-margin merge.
  // The six initial shifts have only one reachable predecessor.
  using Merge = std::pair<float, std::size_t>;
  std::vector<Merge> choices;
  if (checkedFrame)
    choices.reserve (inputBits);
  auto traceback = [&] (std::size_t alternate) {
    std::size_t state = 0u; // six zero tail bits terminate at state zero
    packet->assign (inputBits / 8u, 0u);
    for (std::size_t step = trellisSteps; step-- > 0u;)
      {
        if (checkedFrame && alternate == trellisSteps && step >= 6u)
          choices.emplace_back (margins[step * kStates + state], step);
        if (step < inputBits && (state & 1u))
          (*packet)[step / 8u] |= static_cast<std::uint8_t> (1u << (7u - step % 8u));
        auto const high = ((previous[step] >> state) & 1u) ^ (step == alternate);
        state = (state >> 1u) | (high << 5u);
      }
    return state == 0u && (!checkedFrame
        || decodePhysicalPacket (Profile::Wide2300, *packet, checkedFrame));
  };
  if (traceback (trellisSteps))
    return true;
  auto const count = std::min<std::size_t> (12u, choices.size ());
  std::partial_sort (choices.begin (), choices.begin () + count, choices.end ());
  for (std::size_t i = 0; i < count; ++i)
    {
      if (std::chrono::steady_clock::now () >= deadline)
        break;
      if (traceback (choices[i].second))
        return true;
    }
  return false;
}

// The W2300 sync word identifies coherent QPSK. The header includes
// the rate, a 16-bit byte count and CRC16, protected by the mother code.
constexpr std::array<std::uint8_t, 24> kWideSync {{
  0x69, 0x1e, 0x8b, 0xc5, 0x77, 0xaa, 0x0d, 0xf0,
  0x52, 0xe9, 0x84, 0x3f, 0xb5, 0x1b, 0x70, 0xc2,
  0x46, 0x9d, 0xfa, 0x24, 0x38, 0x87, 0x5b, 0xae
}};
constexpr std::size_t kWideHeader = 12u;
constexpr std::size_t kWidePilot = kWideSync.size () + kWideHeader;
constexpr std::size_t kWideBlock = 16u;
constexpr std::uint8_t kPilotSymbol = 0x1b;

struct BurstHeader
{
  std::size_t bytes {0};
  W2300RateMode mode {W2300RateMode::Fast};
};

std::size_t headerCopies (W2300RateMode mode)
{
  return std::size_t (mode) + 1u;
}

std::size_t codedRows (BurstHeader h)
{
  if (h.mode != W2300RateMode::Fast)
    return 2u * h.bytes + 2u;
  // Rate 2/3: for each pair of input bits transmit A0 B0 A1.
  // Keep the 12 termination bits, then pad to the next whole symbol.
  return (12u * h.bytes + 12u + 7u) / 8u;
}

std::size_t burstSymbols (BurstHeader h)
{
  auto const rows = codedRows (h);
  return kWideSync.size () + headerCopies (h.mode) * (kWideHeader + 1u)
      + (rows + (rows + kWideBlock - 1u) / kWideBlock) * w2300ModeRepetitionFactor (h.mode);
}

// Transpose the coded bits across symbols and rotate their carrier positions.
// Adjacent trellis bits visit different carriers, and a short fade erases
// widely separated bits instead of a run of complete trellis branches.
std::size_t codedBitIndex (std::size_t row, std::size_t bit, std::size_t rows,
                             BurstHeader h, int copy)
{
  std::size_t const index = ((bit + 3u * row + 2u * copy) % 8u) * rows + row;
  return h.mode == W2300RateMode::Fast
      ? index + std::min (index / 3u, h.bytes * 4u) : index;
}

std::vector<std::uint8_t> coherentSymbols (std::vector<std::uint8_t> const& packet, W2300RateMode mode)
{
  BurstHeader const h {packet.size (), mode};
  std::vector<std::uint8_t> header {
    static_cast<std::uint8_t> (0xd0u + static_cast<unsigned> (mode)),
    static_cast<std::uint8_t> (packet.size () >> 8u),
    static_cast<std::uint8_t> (packet.size ())
  };
  auto const check = crc16Ccitt (header);
  header.push_back (static_cast<std::uint8_t> (check >> 8u));
  header.push_back (static_cast<std::uint8_t> (check));
  auto const protectedHeader = encodeW2300Convolutional (header);
  auto const coded = encodeW2300Convolutional (packet);
  std::size_t const rows = codedRows (h);
  std::vector<std::uint8_t> symbols (kWideSync.begin (), kWideSync.end ());
  symbols.reserve (burstSymbols (h));
  for (std::size_t i = 0; i < headerCopies (mode); ++i)
    {
      symbols.insert (symbols.end (), protectedHeader.begin (), protectedHeader.end ());
      symbols.push_back (kPilotSymbol);
    }
  for (int copy = 0; copy < w2300ModeRepetitionFactor (mode); ++copy)
    for (std::size_t row = 0; row < rows; ++row)
      {
        std::uint8_t symbol = 0;
        for (std::size_t bit = 0; bit < 8u; ++bit)
          {
            auto const k = codedBitIndex (row, bit, rows, h, copy);
            symbol |= ((coded[k / 8u] >> (7u - k % 8u)) & 1u) << (7u - bit);
          }
        symbols.push_back (symbol);
        if ((row + 1u) % kWideBlock == 0u || row + 1u == rows)
          symbols.push_back (kPilotSymbol);
      }
  return symbols;
}

BurstHeader decodeBurstHeader (std::vector<double> const& metrics)
{
  std::vector<std::uint8_t> header;
  if (!decodeW2300Convolutional (metrics, &header) || header.size () != 5u
      || header[0] < 0xd0 || header[0] > 0xd4
      || crc16Ccitt ({header[0], header[1], header[2]}) != ((header[3] << 8) | header[4]))
    return {};
  return {(std::size_t (header[1]) << 8u) | header[2],
          static_cast<W2300RateMode> (header[0] - 0xd0)};
}

// Header and payload combining are identical for the symbol API and audio.
// Each readBlock consumes n data symbols followed by their closing pilot.
template<typename ReadBlock>
bool readBurst (std::size_t available, ReadBlock readBlock, BurstHeader& h,
                std::vector<std::uint8_t>* packet, Frame* checkedFrame = nullptr,
                std::chrono::steady_clock::time_point deadline =
                    std::chrono::steady_clock::time_point::max ())
{
  std::size_t start = kWideSync.size ();
  std::vector<double> header (8u * kWideHeader, 0.0);
  std::array<double, 8u * kWideBlock> metrics {};
  static_assert (kWideHeader <= kWideBlock, "header must fit a block");
  for (std::size_t i = 0; i < headerCopies (W2300RateMode::Ultra); ++i)
    {
      if (start + kWideHeader >= available)
        return false;
      readBlock (start, kWideHeader, metrics.data ());
      for (std::size_t b = 0; b < header.size (); ++b)
        header[b] += metrics[b];
      start += kWideHeader + 1u;
      if (!h.bytes)
        h = decodeBurstHeader (header);
      if (h.bytes && i + 1u >= headerCopies (h.mode))
        break;
    }
  if (!h.bytes || burstSymbols (h) > available
      || start != kWideSync.size () + headerCopies (h.mode) * (kWideHeader + 1u))
    return false;
  auto const rows = codedRows (h);
  std::vector<double> soft ((2u * h.bytes + 2u) * 8u, 0.0);
  for (int copy = 0; copy < w2300ModeRepetitionFactor (h.mode); ++copy)
    for (std::size_t base = 0; base < rows; base += kWideBlock)
      {
        std::size_t const n = std::min (kWideBlock, rows - base);
        readBlock (start, n, metrics.data ());
        for (std::size_t i = 0; i < n; ++i)
          for (std::size_t b = 0; b < 8u; ++b)
            soft[codedBitIndex (base + i, b, rows, h, copy)] += metrics[i * 8u + b];
        start += n + 1u;
      }
  return decodeW2300Convolutional (soft, packet, checkedFrame, deadline);
}

bool coherentSymbolsToPacket (std::vector<std::uint8_t> const& symbols,
                          std::vector<std::uint8_t>* packet)
{
  BurstHeader h;
  return readBurst (symbols.size (), [&] (std::size_t start, std::size_t n, double* out) {
    for (std::size_t i = 0; i < n; ++i)
      for (std::size_t b = 0; b < 8u; ++b)
        out[8u * i + b] = (symbols[start + i] & (0x80u >> b)) ? -1.0 : 1.0;
  }, h, packet);
}

double toneFrequency (std::uint8_t symbol, W500WaveformConfig const& config)
{
  return config.centerFrequencyHz + (double (symbol & 0x03u) - 1.5) * config.toneSpacingHz;
}

double subcarrierFrequency (std::size_t carrier, W2300WaveformConfig const& config)
{
  return config.centerFrequencyHz
      + (double (carrier) - 1.5) * config.subcarrierSpacingHz;
}

double narrowToneFrequency (std::uint8_t bit, NarrowWaveformConfig const& config)
{
  return config.centerFrequencyHz
      + ((bit & 0x01u) != 0u ? 0.5 : -0.5) * config.toneSpacingHz;
}

double clamp01 (double value)
{
  return std::max (0.0, std::min (1.0, value));
}

ToneBasis makeToneBasis (int nsps, W500WaveformConfig const& config)
{
  ToneBasis basis;
  basis.i.resize (4);
  basis.q.resize (4);
  for (std::uint8_t symbol = 0; symbol < 4; ++symbol)
    {
      basis.i[symbol].resize (static_cast<std::size_t> (nsps));
      basis.q[symbol].resize (static_cast<std::size_t> (nsps));
      double const omega = 2.0 * kPi * toneFrequency (symbol, config) / config.sampleRate;
      for (int sample = 0; sample < nsps; ++sample)
        {
          double const phase = omega * double (sample);
          basis.i[symbol][static_cast<std::size_t> (sample)] = std::cos (phase);
          basis.q[symbol][static_cast<std::size_t> (sample)] = -std::sin (phase);
        }
    }
  return basis;
}

SubcarrierBasis makeSubcarrierBasis (int nsps, W2300WaveformConfig const& config)
{
  SubcarrierBasis basis;
  basis.i.resize (kW2300Subcarriers);
  basis.q.resize (kW2300Subcarriers);
  for (std::size_t carrier = 0; carrier < kW2300Subcarriers; ++carrier)
    {
      basis.i[carrier].resize (static_cast<std::size_t> (nsps));
      basis.q[carrier].resize (static_cast<std::size_t> (nsps));
      double const omega = 2.0 * kPi * subcarrierFrequency (carrier, config) / config.sampleRate;
      for (int sample = 0; sample < nsps; ++sample)
        {
          double const phase = omega * double (sample);
          basis.i[carrier][static_cast<std::size_t> (sample)] = std::sin (phase);
          basis.q[carrier][static_cast<std::size_t> (sample)] = std::cos (phase);
        }
    }
  return basis;
}

NarrowToneBasis makeNarrowToneBasis (int nsps, NarrowWaveformConfig const& config)
{
  NarrowToneBasis basis;
  basis.i.resize (2);
  basis.q.resize (2);
  for (std::uint8_t bit = 0; bit < 2; ++bit)
    {
      basis.i[bit].resize (static_cast<std::size_t> (nsps));
      basis.q[bit].resize (static_cast<std::size_t> (nsps));
      double const omega = 2.0 * kPi * narrowToneFrequency (bit, config)
          / config.sampleRate;
      for (int sample = 0; sample < nsps; ++sample)
        {
          double const phase = omega * double (sample);
          basis.i[bit][static_cast<std::size_t> (sample)] = std::cos (phase);
          basis.q[bit][static_cast<std::size_t> (sample)] = -std::sin (phase);
        }
    }
  return basis;
}

double edgeEnvelope (std::size_t sample, std::size_t totalSamples, int rampSamples)
{
  if (rampSamples <= 0 || totalSamples == 0)
    {
      return 1.0;
    }
  if (sample < static_cast<std::size_t> (rampSamples))
    {
      return 0.5 * (1.0 - std::cos (kPi * double (sample) / double (rampSamples)));
    }
  std::size_t const tailStart = totalSamples > static_cast<std::size_t> (rampSamples)
      ? totalSamples - static_cast<std::size_t> (rampSamples)
      : 0;
  if (sample >= tailStart)
    {
      return 0.5 * (1.0 + std::cos (kPi * double (sample - tailStart) / double (rampSamples)));
    }
  return 1.0;
}

SymbolDecision detectSymbol (std::vector<float> const& wave,
                             std::size_t start,
                             int nsps,
                             ToneBasis const& basis)
{
  double bestPower = -1.0;
  double secondPower = -1.0;
  std::uint8_t bestSymbol = 0;
  for (std::uint8_t symbol = 0; symbol < 4; ++symbol)
    {
      double iAcc = 0.0;
      double qAcc = 0.0;
      for (int i = 0; i < nsps; ++i)
        {
          double const sample = wave[start + static_cast<std::size_t> (i)];
          iAcc += sample * basis.i[symbol][static_cast<std::size_t> (i)];
          qAcc += sample * basis.q[symbol][static_cast<std::size_t> (i)];
        }
      double const power = iAcc * iAcc + qAcc * qAcc;
      if (power > bestPower)
        {
          secondPower = bestPower;
          bestPower = power;
          bestSymbol = symbol;
        }
      else if (power > secondPower)
        {
          secondPower = power;
        }
    }
  SymbolDecision decision;
  decision.symbol = bestSymbol;
  decision.bestPower = bestPower;
  decision.secondPower = std::max (0.0, secondPower);
  return decision;
}

std::vector<SymbolDecision> detectSymbols (std::vector<float> const& wave,
                                           std::size_t sampleOffset,
                                           int nsps,
                                           ToneBasis const& basis)
{
  std::size_t const symbolCount = (wave.size () - sampleOffset) / static_cast<std::size_t> (nsps);
  std::vector<SymbolDecision> decisions;
  decisions.reserve (symbolCount);
  for (std::size_t sym = 0; sym < symbolCount; ++sym)
    {
      decisions.push_back (detectSymbol (wave,
                                         sampleOffset + sym * static_cast<std::size_t> (nsps),
                                         nsps,
                                         basis));
    }
  return decisions;
}

std::vector<std::uint8_t> decisionSymbols (std::vector<SymbolDecision> const& decisions)
{
  std::vector<std::uint8_t> symbols;
  symbols.reserve (decisions.size ());
  for (SymbolDecision const& decision : decisions)
    {
      symbols.push_back (decision.symbol);
    }
  return symbols;
}

double symbolDecisionQuality (SymbolDecision const& decision)
{
  if (decision.bestPower <= 0.0)
    {
      return 0.0;
    }
  return clamp01 ((decision.bestPower - decision.secondPower) / decision.bestPower);
}

double averageDecisionQuality (std::vector<SymbolDecision> const& decisions,
                               std::size_t start,
                               std::size_t count)
{
  if (count == 0 || decisions.size () < start + count)
    {
      return 0.0;
    }
  double sum = 0.0;
  for (std::size_t i = 0; i < count; ++i)
    {
      sum += symbolDecisionQuality (decisions[start + i]);
    }
  return sum / double (count);
}

bool startsWithSymbols (std::vector<std::uint8_t> const& symbols,
                        std::size_t offset,
                        std::vector<std::uint8_t> const& expected)
{
  if (symbols.size () < offset + expected.size ())
    {
      return false;
    }
  for (std::size_t i = 0; i < expected.size (); ++i)
    {
      if (symbols[offset + i] != expected[i])
        {
          return false;
        }
    }
  return true;
}

// Soft preamble acquisition: count bit-level Hamming distance between the
// decided symbol stream and the expected training pattern. The old exact
// preamble+sync match made one wrong training bit kill acquisition before the
// physical/logical CRCs could reject false positives.
DecodeCandidate extractPacketFromDecisions (std::vector<SymbolDecision> const& decisions,
                                            std::size_t samplePhase,
                                            int nsps,
                                            std::string* error)
{
  DecodeCandidate best;
  std::vector<std::uint8_t> const symbols = decisionSymbols (decisions);
  std::size_t const headerSymbols = preambleSymbols ().size () + syncSymbols ().size () + kLengthSymbols;
  if (symbols.size () < headerSymbols)
    {
      return best;
    }

  for (std::size_t start = 0; start + headerSymbols <= symbols.size (); ++start)
    {
      if (!startsWithSymbols (symbols, start, preambleSymbols ())
          || !startsWithSymbols (symbols, start + preambleSymbols ().size (), syncSymbols ()))
        {
          continue;
        }

      std::uint16_t const length = readLength (symbols, start + preambleSymbols ().size ()
                                               + syncSymbols ().size ());
      std::size_t const requiredSymbols = headerSymbols + static_cast<std::size_t> (length) * 4u;
      if (start + requiredSymbols > symbols.size ())
        {
          continue;
        }

      std::vector<std::uint8_t> burstSymbols (
          symbols.begin () + static_cast<std::vector<std::uint8_t>::difference_type> (start),
          symbols.begin () + static_cast<std::vector<std::uint8_t>::difference_type> (start + requiredSymbols));
      std::vector<std::uint8_t> packet;
      if (w500SymbolsToPacket (burstSymbols, &packet, error))
        {
          DecodeCandidate candidate;
          candidate.ok = true;
          candidate.packet = packet;
          candidate.metrics.sampleOffset = samplePhase + start * static_cast<std::size_t> (nsps);
          candidate.metrics.symbolOffset = start;
          candidate.metrics.symbolCount = requiredSymbols;
          candidate.metrics.packetBytes = packet.size ();
          candidate.metrics.quality = averageDecisionQuality (decisions, start, requiredSymbols);
          if (!best.ok || candidate.metrics.quality > best.metrics.quality)
            {
              best = candidate;
            }
        }
    }
  return best;
}

double knownSymbolQuality (std::vector<float> const& wave,
                           std::size_t sampleOffset,
                           std::vector<std::uint8_t> const& expectedSymbols,
                           int nsps,
                           ToneBasis const& basis)
{
  if (expectedSymbols.empty ()
      || wave.size () < sampleOffset + expectedSymbols.size () * static_cast<std::size_t> (nsps))
    {
      return 0.0;
    }

  double sum = 0.0;
  for (std::size_t sym = 0; sym < expectedSymbols.size (); ++sym)
    {
      SymbolDecision const decision = detectSymbol (wave,
          sampleOffset + sym * static_cast<std::size_t> (nsps),
          nsps,
          basis);
      double const perSymbol = decision.symbol == expectedSymbols[sym]
          ? symbolDecisionQuality (decision)
          : 0.0;
      sum += perSymbol;
    }
  return sum / double (expectedSymbols.size ());
}

void estimateFrequencyMetrics (std::vector<float> const& wave,
                               std::vector<std::uint8_t> const& packet,
                               W500WaveformConfig const& config,
                               int nsps,
                               W500DecodeMetrics* metrics)
{
  if (!metrics)
    {
      return;
    }

  std::string ignored;
  std::vector<std::uint8_t> const expectedSymbols = w500PacketToSymbols (packet, &ignored);
  double bestQuality = metrics->quality;
  double bestOffset = 0.0;
  for (int offsetHz = -16; offsetHz <= 16; offsetHz += 2)
    {
      W500WaveformConfig candidateConfig = config;
      candidateConfig.centerFrequencyHz += double (offsetHz);
      std::string error;
      if (!validateConfig (candidateConfig, &error))
        {
          continue;
        }
      ToneBasis const basis = makeToneBasis (nsps, candidateConfig);
      double const quality = knownSymbolQuality (wave, metrics->sampleOffset, expectedSymbols, nsps, basis);
      if (quality > bestQuality)
        {
          bestQuality = quality;
          bestOffset = double (offsetHz);
        }
    }
  metrics->quality = bestQuality;
  metrics->estimatedFrequencyOffsetHz = bestOffset;
  metrics->estimatedCenterFrequencyHz = config.centerFrequencyHz + bestOffset;
}

double phaseDeltaForDibit (std::uint8_t dibit)
{
  switch (dibit & 0x03u)
    {
    case 0u: return 0.0;
    case 1u: return kPi * 0.5;
    case 2u: return -kPi * 0.5;
    default: return kPi;
    }
}

double wrapPi (double value)
{
  while (value <= -kPi)
    {
      value += 2.0 * kPi;
    }
  while (value > kPi)
    {
      value -= 2.0 * kPi;
    }
  return value;
}

W2300SymbolState detectW2300SymbolState (std::vector<float> const& wave,
                                         std::size_t start,
                                         int nsps,
                                         SubcarrierBasis const& basis)
{
  W2300SymbolState state;
  if (nsps <= 0
      || start >= wave.size ()
      || wave.size () - start < static_cast<std::size_t> (nsps)
      || basis.i.size () < kW2300Subcarriers
      || basis.q.size () < kW2300Subcarriers)
    {
      return state;
    }
  for (std::size_t carrier = 0; carrier < kW2300Subcarriers; ++carrier)
    {
      if (basis.i[carrier].size () < static_cast<std::size_t> (nsps)
          || basis.q[carrier].size () < static_cast<std::size_t> (nsps))
        {
          return W2300SymbolState {};
        }
      double iAcc = 0.0;
      double qAcc = 0.0;
      for (int i = 0; i < nsps; ++i)
        {
          double const sample = wave[start + static_cast<std::size_t> (i)];
          iAcc += sample * basis.i[carrier][static_cast<std::size_t> (i)];
          qAcc += sample * basis.q[carrier][static_cast<std::size_t> (i)];
        }
      state.i[carrier] = iAcc;
      state.q[carrier] = qAcc;
    }
  return state;
}

std::vector<W2300SymbolState> detectW2300SymbolStates (std::vector<float> const& wave,
                                                       std::size_t sampleOffset,
                                                       int nsps,
                                                       SubcarrierBasis const& basis,
                                                       std::chrono::steady_clock::time_point deadline)
{
  if (nsps <= 0 || sampleOffset >= wave.size ())
    {
      return {};
    }
  std::size_t const symbolCount = (wave.size () - sampleOffset) / static_cast<std::size_t> (nsps);
  std::vector<W2300SymbolState> states;
  states.reserve (symbolCount);
  for (std::size_t sym = 0; sym < symbolCount; ++sym)
    {
      if (sym % 1024u == 0u && std::chrono::steady_clock::now () >= deadline)
        return {};
      states.push_back (detectW2300SymbolState (
          wave,
          sampleOffset + sym * static_cast<std::size_t> (nsps),
          nsps,
          basis));
    }
  return states;
}

using Phasor = std::complex<double>;
using Carriers = std::array<Phasor, kW2300Subcarriers>;

Phasor referencePhase (std::uint8_t symbol, std::size_t carrier)
{
  static constexpr Phasor points[] {{1, 0}, {0, 1}, {0, -1}, {-1, 0}};
  return points[(symbol >> (6u - 2u * carrier)) & 3u];
}

struct Alignment
{
  std::size_t offset {0};
  double omega {0.0};
  double score {0.0};
  Carriers channel {};
};

// Correlate known phase changes, invariant to channel phase and common
// frequency offset. Scan a few sample phases before refining in sample units.
std::vector<std::size_t> syncStarts (std::vector<float> const& wave,
                                     int nsps, SubcarrierBasis const& basis,
                                     Carriers const& advance, bool deep,
                                     std::chrono::steady_clock::time_point deadline)
{
  std::array<Carriers, kWideSync.size () - 1u> pattern {};
  for (std::size_t i = 0; i < pattern.size (); ++i)
    for (std::size_t c = 0; c < kW2300Subcarriers; ++c)
      pattern[i][c] = referencePhase (kWideSync[i], c)
          * std::conj (referencePhase (kWideSync[i + 1u], c) * advance[c]);

  // The differential test tolerates large frequency errors. A second,
  // short coherent integration is more sensitive near the tuned frequency.
  // Combine energies, not phases, between groups of eight symbols.
  constexpr std::size_t group = 8u;
  static_assert (kWideSync.size () % group == 0u);
  std::array<Carriers, kWideSync.size ()> refs {};
  if (deep)
    for (std::size_t c = 0; c < kW2300Subcarriers; ++c)
      {
        Phasor rot (1, 0);
        for (std::size_t i = 0; i < refs.size (); ++i)
          {
            refs[i][c] = std::conj (referencePhase (kWideSync[i], c) * rot);
            rot *= advance[c];
          }
      }

  std::vector<std::size_t> starts;
  for (int p = 0; p < nsps; p += std::max (1, nsps / 4))
    {
      if (std::chrono::steady_clock::now () >= deadline)
        break;
      auto const states = detectW2300SymbolStates (wave, p, nsps, basis, deadline);
      std::vector<Carriers> diffs (states.size ());
      std::vector<double> power (states.size () + 1u);
      for (std::size_t i = 0; i < states.size (); ++i)
        {
          double energy = 0.0;
          for (std::size_t c = 0; c < kW2300Subcarriers; ++c)
            {
              Phasor const z (states[i].i[c], states[i].q[c]);
              energy += std::norm (z);
              if (i)
                diffs[i - 1u][c] = z * Phasor (states[i - 1u].i[c], -states[i - 1u].q[c]);
            }
          power[i + 1u] = power[i] + energy;
        }
      for (std::size_t s = 0; s + kWidePilot < states.size (); ++s)
        {
          if (s % 512u == 0u && std::chrono::steady_clock::now () >= deadline)
            return {};
          double const energy = power[s + kWideSync.size ()] - power[s];
          if (energy <= 1e-16)
            continue;
          Phasor sum {};
          for (std::size_t i = 0; i < pattern.size (); ++i)
            for (std::size_t c = 0; c < kW2300Subcarriers; ++c)
              sum += diffs[s + i][c] * pattern[i][c];
          if (std::norm (sum) > 0.225 * 0.225 * energy * energy)
            starts.push_back (p + s * nsps);
          else if (deep)
            {
              double match = 0.0;
              for (std::size_t base = 0; base < refs.size (); base += group)
                {
                  Phasor v {};
                  for (std::size_t i = base; i < base + group; ++i)
                    for (std::size_t c = 0; c < kW2300Subcarriers; ++c)
                      v += Phasor (states[s + i].i[c], states[s + i].q[c]) * refs[i][c];
                  match += std::norm (v);
                }
              if (match > 0.110 * group * kW2300Subcarriers * energy)
                starts.push_back (p + s * nsps);
            }
        }
    }
  std::sort (starts.begin (), starts.end ());
  return starts;
}

Alignment alignBurst (std::vector<float> const& wave, std::size_t start, int nsps,
                         SubcarrierBasis const& basis, Carriers const& advance)
{
  std::array<Carriers, kWideSync.size ()> training {};
  double energy = 0.0;
  for (std::size_t i = 0; i < training.size (); ++i)
    {
      auto const state = detectW2300SymbolState (wave, start + i * nsps, nsps, basis);
      for (std::size_t c = 0; c < kW2300Subcarriers; ++c)
        {
          training[i][c] = Phasor (state.i[c], state.q[c])
              * std::conj (referencePhase (kWideSync[i], c));
          energy += std::norm (training[i][c]);
        }
    }
  Alignment a;
  a.offset = start;
  if (energy <= 1e-16)
    return a;
  // Successively longer baselines unwrap the frequency estimate without
  // a grid search. Preserve a separate complex response for each carrier.
  for (int lag : {1, 4, 12})
    {
      Phasor sum {};
      for (std::size_t c = 0; c < kW2300Subcarriers; ++c)
        {
          Phasor corr {};
          for (std::size_t i = lag; i < training.size (); ++i)
            corr += training[i][c] * std::conj (training[i - lag][c]);
          sum += corr * std::conj (std::pow (advance[c], lag));
        }
      a.omega += std::arg (sum * std::polar (1.0, -lag * a.omega)) / lag;
    }
  for (std::size_t c = 0; c < kW2300Subcarriers; ++c)
    {
      Phasor const step = std::conj (advance[c]) * std::polar (1.0, -a.omega);
      Phasor rot (1, 0);
      for (auto const& symbol : training)
        {
          a.channel[c] += symbol[c] * rot;
          rot *= step;
        }
      a.score += std::norm (a.channel[c]) / (energy * training.size ());
      a.channel[c] /= double (training.size ());
    }
  return a;
}

// Before the header can be read, use adjacent copies to refine common
// frequency. Unknown header symbols cancel. Stop at a decorrelated block.
bool refineFromHeader (std::vector<float> const& wave, int nsps, SubcarrierBasis const& basis,
                       Carriers const& advance, Alignment& a)
{
  constexpr std::size_t span = kWideHeader + 1u;
  std::array<Carriers, span> last {};
  Phasor corr {};
  double power = 0.0;
  auto const available = (wave.size () - a.offset) / nsps;
  for (std::size_t block = 0; block < headerCopies (W2300RateMode::Ultra); ++block)
    {
      if (kWideSync.size () + (block + 1u) * span > available)
        break;
      Phasor blockCorr {};
      double pwr = 0.0;
      for (std::size_t i = 0; i < span; ++i)
        {
          auto const k = kWideSync.size () + block * span + i;
          auto const z = detectW2300SymbolState (wave, a.offset + k * nsps, nsps, basis);
          for (std::size_t c = 0; c < kW2300Subcarriers; ++c)
            {
              auto const v = Phasor (z.i[c], z.q[c]) * std::polar (1.0, -double (k) * std::arg (advance[c]));
              blockCorr += v * std::conj (last[i][c]);
              pwr += std::norm (v);
              last[i][c] = v;
            }
        }
      if (block && std::abs (blockCorr) < 0.10 * pwr)
        break;
      corr += blockCorr;
      if (block)
        power += pwr;
    }
  if (power <= 0.0 || std::abs (corr) <= 0.14 * power)
    return false;
  a.omega += std::arg (corr * std::polar (1.0, -double (span) * a.omega)) / span;
  a.channel = {};
  for (std::size_t i = 0; i < kWideSync.size (); ++i)
    {
      auto const z = detectW2300SymbolState (wave, a.offset + i * nsps, nsps, basis);
      for (std::size_t c = 0; c < kW2300Subcarriers; ++c)
        a.channel[c] += Phasor (z.i[c], z.q[c]) * std::conj (referencePhase (kWideSync[i], c))
            * std::polar (1.0, -double (i) * (std::arg (advance[c]) + a.omega))
            / double (kWideSync.size ());
    }
  return true;
}

// The verified header determines all pilot positions. Unwrap the residual
// frequency on successively longer baselines, then estimate each channel
// from the pilots instead of relying on the noisy preamble alone.
bool refineFromPilots (std::vector<float> const& wave, int nsps, SubcarrierBasis const& basis,
                       Carriers const& advance, BurstHeader h, Alignment& a)
{
  struct Pilot
  {
    std::size_t symbol;
    Carriers z;
    Phasor sum;
  };
  auto const rows = codedRows (h);
  std::vector<Pilot> pilots;
  std::size_t k = kWideSync.size () + headerCopies (h.mode) * (kWideHeader + 1u);
  for (int copy = 0; copy < w2300ModeRepetitionFactor (h.mode); ++copy)
    for (std::size_t base = 0; base < rows; base += kWideBlock)
      {
        k += std::min (kWideBlock, rows - base);
        auto const state = detectW2300SymbolState (wave, a.offset + k * nsps, nsps, basis);
        Pilot pilot {k, {}, {}};
        for (std::size_t c = 0; c < kW2300Subcarriers; ++c)
          {
            auto const omega = a.omega + std::arg (advance[c]);
            pilot.z[c] = Phasor (state.i[c], state.q[c]) * std::conj (referencePhase (kPilotSymbol, c))
                * std::polar (1.0, -double (k) * omega);
            pilot.sum += pilot.z[c] * std::conj (a.channel[c]);
          }
        pilots.push_back (pilot);
        ++k;
      }
  if (pilots.size () < 3u)
    return false;
  double residual = 0.0;
  for (std::size_t lag = 1u; lag * 2u < pilots.size (); lag *= 2u)
    {
      Phasor sum {};
      for (std::size_t i = lag; i < pilots.size (); ++i)
        sum += pilots[i].sum * std::conj (pilots[i - lag].sum)
            * std::polar (1.0, -residual * (pilots[i].symbol - pilots[i - lag].symbol));
      residual += std::arg (sum) / ((kWideBlock + 1u) * lag);
    }
  a.omega += residual;
  a.channel = {};
  for (auto const& pilot : pilots)
    {
      auto const rot = std::polar (1.0 / pilots.size (), -residual * pilot.symbol);
      for (std::size_t c = 0; c < kW2300Subcarriers; ++c)
        a.channel[c] += pilot.z[c] * rot;
    }
  return true;
}

bool decodeAlignedBurst (std::vector<float> const& wave, Alignment a,
                        int nsps, SubcarrierBasis const& basis, Carriers const& advance,
                        W2300WaveformConfig const& config, bool requireFrame,
                        std::chrono::steady_clock::time_point deadline, W2300DecodeSearchResult* result)
{
  std::array<double, kW2300Subcarriers> omega {};
  for (std::size_t c = 0; c < kW2300Subcarriers; ++c)
    omega[c] = a.omega + std::arg (advance[c]);
  auto carriers = [&] (std::size_t i) {
    auto const state = detectW2300SymbolState (wave, a.offset + i * nsps, nsps, basis);
    Carriers values;
    for (std::size_t c = 0; c < kW2300Subcarriers; ++c)
      values[c] = Phasor (state.i[c], state.q[c]) * std::conj (a.channel[c])
          * std::polar (1.0, -double (i) * omega[c]);
    return values;
  };
  auto pilotPhase = [&] (std::size_t i) {
    auto const values = carriers (i);
    Phasor sum {};
    for (std::size_t c = 0; c < kW2300Subcarriers; ++c)
      sum += values[c] * std::conj (referencePhase (kPilotSymbol, c));
    return std::arg (sum);
  };

  // With the Gray mapping 1, +j, -j, -1, the signed distances to the
  // two decision axes are I+Q and I-Q. Keep both through deinterleaving.
  auto demodulate = [&] (std::size_t i, double phase, double* metrics) {
    auto const values = carriers (i);
    Phasor const rot = std::polar (1.0, -phase);
    for (std::size_t c = 0; c < kW2300Subcarriers; ++c)
      {
        Phasor const z = values[c] * rot;
        metrics[c * 2u] = z.real () + z.imag ();
        metrics[c * 2u + 1u] = z.real () - z.imag ();
      }
  };
  double phase = 0.0;
  double anchor = (kWideSync.size () - 1) * 0.5;
  double slope = 0.0;
  auto readBlock = [&] (std::size_t start, std::size_t n, double* out) {
    double const span = start + n - anchor;
    double const prediction = phase + slope * span;
    double const innovation = wrapPi (pilotPhase (start + n) - prediction);
    double const next = prediction + 0.72 * innovation;
    double const increment = (next - phase) / span;
    for (std::size_t i = 0; i < n; ++i)
      demodulate (start + i, phase + increment * (start + i - anchor), out + 8u * i);
    slope += 0.26 * innovation / span;
    anchor = double (start + n);
    phase = wrapPi (next);
  };
  W2300DecodeSearchResult decoded;
  auto& candidate = decoded.candidate;
  BurstHeader h;
  if (!readBurst ((wave.size () - a.offset) / nsps, readBlock, h, &candidate.packet))
    return false;
  if (requireFrame && !decodePhysicalPacket (Profile::Wide2300, candidate.packet, &decoded.frame))
    {
      if (!config.deepSearch || h.bytes > profilePayloadCapacity (Profile::Wide2300) + 27u
          || std::chrono::steady_clock::now () >= deadline
          || !refineFromPilots (wave, nsps, basis, advance, h, a))
        return false;
      for (std::size_t c = 0; c < kW2300Subcarriers; ++c)
        omega[c] = a.omega + std::arg (advance[c]);
      auto coherent = [&] (std::size_t start, std::size_t n, double* out) {
        for (std::size_t i = 0; i < n; ++i)
          demodulate (start + i, 0.0, out + 8u * i);
      };
      // Keep the original CRC-validated header and the same frame checks.
      if (!readBurst ((wave.size () - a.offset) / nsps, coherent, h,
                      &candidate.packet, &decoded.frame, deadline))
        return false;
    }
  decoded.hasFrame = requireFrame;
  candidate.ok = true;
  auto& m = candidate.metrics;
  m.sampleOffset = a.offset;
  m.symbolOffset = a.offset / nsps;
  m.symbolCount = burstSymbols (h);
  m.packetBytes = h.bytes;
  m.rateMode = h.mode;
  m.repetitionFactor = w2300ModeRepetitionFactor (h.mode);
  m.quality = a.score;
  m.estimatedFrequencyOffsetHz = a.omega * config.symbolRate / (2.0 * kPi);
  m.estimatedCenterFrequencyHz = config.centerFrequencyHz + m.estimatedFrequencyOffsetHz;
  m.rawBitRate = config.symbolRate * 8.0;
  m.payloadBitRate = h.mode == W2300RateMode::Fast ? m.rawBitRate * 2.0 / 3.0
      : m.rawBitRate / (2.0 * m.repetitionFactor);
  *result = std::move (decoded);
  return true;
}

bool findCoherentBurst (std::vector<float> const& wave, int nsps,
                    W2300WaveformConfig const& config, bool requireFrame,
                    std::chrono::steady_clock::time_point deadline,
                    W2300DecodeSearchResult* result)
{
  auto const basis = makeSubcarrierBasis (nsps, config);
  Carriers advance;
  for (std::size_t c = 0; c < kW2300Subcarriers; ++c)
    advance[c] = std::polar (1.0, 2.0 * kPi * subcarrierFrequency (c, config) / config.symbolRate);
  auto const starts = syncStarts (wave, nsps, basis, advance, config.deepSearch, deadline);
  std::size_t const step = std::max (1, nsps / 4);
  // Finish all sample phases of the earliest candidate first. Returning
  // a stronger, later packet would discard the earlier samples in the FIFO.
  for (std::size_t pos = 0; pos < starts.size ();)
    {
      auto const first = starts[pos++];
      while (pos < starts.size () && starts[pos] <= first + std::size_t (nsps))
        ++pos;
      std::vector<Alignment> peaks;
      auto const end = std::min (starts[pos - 1] + step, wave.size () - (kWidePilot + 1u) * nsps);
      for (std::size_t s = first > step ? first - step : 0u; s <= end; ++s)
        {
          if (std::chrono::steady_clock::now () >= deadline)
            return false;
          auto const a = alignBurst (wave, s, nsps, basis, advance);
          if (a.score >= (config.deepSearch ? 0.167 : 0.205))
            peaks.push_back (a);
        }
      std::sort (peaks.begin (), peaks.end (), [] (auto const& a, auto const& b) {
        return a.score > b.score;
      });
      for (auto const& peak : peaks)
        {
          if (std::chrono::steady_clock::now () >= deadline)
            return false;
          if (decodeAlignedBurst (wave, peak, nsps, basis, advance, config, requireFrame, deadline, result))
            return true;
          if (config.deepSearch && peak.score >= 0.19 && std::chrono::steady_clock::now () < deadline)
            {
              Alignment refined = peak;
              if (refineFromHeader (wave, nsps, basis, advance, refined)
                  && decodeAlignedBurst (wave, refined, nsps, basis, advance, config, requireFrame, deadline, result))
                return true;
            }
        }
    }
  return false;
}

std::vector<std::uint8_t> narrowPacketFromFrame (Frame const& frame,
                                                 std::string* error)
{
  std::vector<std::uint8_t> const wire = serializeFrame (frame);
  if (wire.empty ())
    {
      setError (error, "NARROW frame serialization failed");
      return {};
    }
  if (wire.size () > 255u)
    {
      setError (error, "NARROW serialized frame is too large");
      return {};
    }

  std::vector<std::uint8_t> packet;
  packet.reserve (4u + wire.size () + 2u);
  packet.push_back (kNarrowPacketMagic0);
  packet.push_back (kNarrowPacketMagic1);
  packet.push_back (kNarrowPacketVersion);
  packet.push_back (static_cast<std::uint8_t> (wire.size ()));
  packet.insert (packet.end (), wire.begin (), wire.end ());
  std::uint16_t const crc = crc16Ccitt (packet);
  packet.push_back (static_cast<std::uint8_t> ((crc >> 8) & 0xffu));
  packet.push_back (static_cast<std::uint8_t> (crc & 0xffu));
  return packet;
}

bool narrowPacketToFrame (std::vector<std::uint8_t> const& packet,
                          Frame* frame,
                          std::string* error)
{
  if (!frame)
    {
      setError (error, "missing NARROW frame output");
      return false;
    }
  if (packet.size () < 6u)
    {
      setError (error, "NARROW packet is too short");
      return false;
    }
  if (packet[0] != kNarrowPacketMagic0 || packet[1] != kNarrowPacketMagic1)
    {
      setError (error, "invalid NARROW packet magic");
      return false;
    }
  if (packet[2] != kNarrowPacketVersion)
    {
      setError (error, "unsupported NARROW packet version");
      return false;
    }
  std::size_t const wireBytes = packet[3];
  if (packet.size () != 4u + wireBytes + 2u)
    {
      setError (error, "NARROW packet length mismatch");
      return false;
    }

  std::vector<std::uint8_t> crcInput (
      packet.begin (),
      packet.end () - static_cast<std::vector<std::uint8_t>::difference_type> (2));
  std::uint16_t const expected = crc16Ccitt (crcInput);
  std::uint16_t const actual = static_cast<std::uint16_t> (
      (static_cast<std::uint16_t> (packet[packet.size () - 2u]) << 8)
      | static_cast<std::uint16_t> (packet[packet.size () - 1u]));
  if (expected != actual)
    {
      setError (error, "NARROW packet CRC mismatch");
      return false;
    }

  std::vector<std::uint8_t> wire (
      packet.begin () + 4,
      packet.begin () + static_cast<std::vector<std::uint8_t>::difference_type> (4u + wireBytes));
  return parseFrame (wire, frame, error);
}

std::vector<std::uint8_t> narrowBurstBytesFromPacket (
    std::vector<std::uint8_t> const& packet)
{
  std::vector<std::uint8_t> bytes;
  bytes.reserve (narrowPreambleBytes ().size () + narrowSyncBytes ().size ()
                 + packet.size ());
  bytes.insert (bytes.end (), narrowPreambleBytes ().begin (),
                narrowPreambleBytes ().end ());
  bytes.insert (bytes.end (), narrowSyncBytes ().begin (),
                narrowSyncBytes ().end ());
  bytes.insert (bytes.end (), packet.begin (), packet.end ());
  return bytes;
}

std::vector<std::uint8_t> narrowRepeatedBitsFromBytes (
    std::vector<std::uint8_t> const& bytes,
    int repetition)
{
  std::vector<std::uint8_t> bits;
  bits.reserve (bytes.size () * 8u * static_cast<std::size_t> (repetition));
  for (std::uint8_t byte : bytes)
    {
      for (int bit = 7; bit >= 0; --bit)
        {
          std::uint8_t const value = static_cast<std::uint8_t> ((byte >> bit) & 0x01u);
          for (int copy = 0; copy < repetition; ++copy)
            {
              bits.push_back (value);
            }
        }
    }
  return bits;
}

NarrowSymbolDecision detectNarrowSymbol (std::vector<float> const& wave,
                                         std::size_t start,
                                         int nsps,
                                         NarrowToneBasis const& basis)
{
  double bestPower = -1.0;
  double secondPower = -1.0;
  std::uint8_t bestBit = 0;
  for (std::uint8_t bit = 0; bit < 2; ++bit)
    {
      double iAcc = 0.0;
      double qAcc = 0.0;
      for (int i = 0; i < nsps; ++i)
        {
          double const sample = wave[start + static_cast<std::size_t> (i)];
          iAcc += sample * basis.i[bit][static_cast<std::size_t> (i)];
          qAcc += sample * basis.q[bit][static_cast<std::size_t> (i)];
        }
      double const power = iAcc * iAcc + qAcc * qAcc;
      if (power > bestPower)
        {
          secondPower = bestPower;
          bestPower = power;
          bestBit = bit;
        }
      else if (power > secondPower)
        {
          secondPower = power;
        }
    }

  NarrowSymbolDecision decision;
  decision.bit = bestBit;
  decision.bestPower = bestPower;
  decision.secondPower = std::max (0.0, secondPower);
  return decision;
}

std::vector<NarrowSymbolDecision> detectNarrowSymbols (
    std::vector<float> const& wave,
    std::size_t sampleOffset,
    int nsps,
    NarrowToneBasis const& basis)
{
  std::size_t const symbolCount = (wave.size () - sampleOffset)
      / static_cast<std::size_t> (nsps);
  std::vector<NarrowSymbolDecision> decisions;
  decisions.reserve (symbolCount);
  for (std::size_t sym = 0; sym < symbolCount; ++sym)
    {
      decisions.push_back (detectNarrowSymbol (
          wave,
          sampleOffset + sym * static_cast<std::size_t> (nsps),
          nsps,
          basis));
    }
  return decisions;
}

double narrowDecisionQuality (NarrowSymbolDecision const& decision)
{
  if (decision.bestPower <= 0.0)
    {
      return 0.0;
    }
  return clamp01 ((decision.bestPower - decision.secondPower) / decision.bestPower);
}

double averageNarrowDecisionQuality (
    std::vector<NarrowSymbolDecision> const& decisions,
    std::size_t start,
    std::size_t count)
{
  if (count == 0 || decisions.size () < start + count)
    {
      return 0.0;
    }
  double sum = 0.0;
  for (std::size_t i = 0; i < count; ++i)
    {
      sum += narrowDecisionQuality (decisions[start + i]);
    }
  return sum / double (count);
}

std::vector<std::uint8_t> narrowMajorityBits (
    std::vector<NarrowSymbolDecision> const& decisions,
    int repetition)
{
  std::vector<std::uint8_t> bits;
  if (repetition <= 0)
    {
      return bits;
    }
  std::size_t const bitCount = decisions.size ()
      / static_cast<std::size_t> (repetition);
  bits.reserve (bitCount);
  for (std::size_t bit = 0; bit < bitCount; ++bit)
    {
      int ones = 0;
      std::size_t const start = bit * static_cast<std::size_t> (repetition);
      for (int copy = 0; copy < repetition; ++copy)
        {
          ones += decisions[start + static_cast<std::size_t> (copy)].bit != 0u ? 1 : 0;
        }
      bits.push_back (ones > repetition / 2 ? 1u : 0u);
    }
  return bits;
}

std::vector<std::uint8_t> narrowBytesFromBits (
    std::vector<std::uint8_t> const& bits)
{
  std::vector<std::uint8_t> bytes;
  bytes.reserve (bits.size () / 8u);
  for (std::size_t offset = 0; offset + 8u <= bits.size (); offset += 8u)
    {
      std::uint8_t value = 0;
      for (std::size_t bit = 0; bit < 8u; ++bit)
        {
          value = static_cast<std::uint8_t> (
              (value << 1) | (bits[offset + bit] & 0x01u));
        }
      bytes.push_back (value);
    }
  return bytes;
}

std::vector<std::uint8_t> narrowBytesFromBitsAt (
    std::vector<std::uint8_t> const& bits,
    std::size_t bitOffset,
    std::size_t byteCount)
{
  std::vector<std::uint8_t> bytes;
  if (bits.size () < bitOffset + byteCount * 8u)
    {
      return bytes;
    }

  bytes.reserve (byteCount);
  for (std::size_t byte = 0; byte < byteCount; ++byte)
    {
      std::uint8_t value = 0;
      std::size_t const base = bitOffset + byte * 8u;
      for (std::size_t bit = 0; bit < 8u; ++bit)
        {
          value = static_cast<std::uint8_t> (
              (value << 1) | (bits[base + bit] & 0x01u));
        }
      bytes.push_back (value);
    }
  return bytes;
}

std::size_t byteBitErrors (std::vector<std::uint8_t> const& bytes,
                           std::size_t offset,
                           std::vector<std::uint8_t> const& expected,
                           std::size_t abortAbove)
{
  if (bytes.size () < offset + expected.size ())
    {
      return abortAbove + 1u;
    }

  std::size_t errors = 0;
  for (std::size_t i = 0; i < expected.size (); ++i)
    {
      std::uint8_t diff = static_cast<std::uint8_t> (
          bytes[offset + i] ^ expected[i]);
      while (diff != 0u)
        {
          errors += static_cast<std::size_t> (diff & 0x01u);
          diff = static_cast<std::uint8_t> (diff >> 1);
        }
      if (errors > abortAbove)
        {
          return errors;
        }
    }
  return errors;
}

constexpr std::size_t kMaxTrainingBitErrors = 8u;

bool narrowTrainingMatchesSoft (std::vector<std::uint8_t> const& bytes,
                                std::size_t startByte)
{
  // Keep NARROW acquisition tolerant of small edge/ramp corruption while still
  // relying on the packet magic and CRC below to reject false locks.
  std::size_t const preambleErrors = byteBitErrors (
      bytes, startByte, narrowPreambleBytes (), kMaxTrainingBitErrors);
  if (preambleErrors > kMaxTrainingBitErrors)
    {
      return false;
    }
  std::size_t const syncErrors = byteBitErrors (
      bytes,
      startByte + narrowPreambleBytes ().size (),
      narrowSyncBytes (),
      kMaxTrainingBitErrors - preambleErrors);
  return preambleErrors + syncErrors <= kMaxTrainingBitErrors;
}

// During a long data transfer the control receiver usually sees no training
// sequence. Reuse the two tone sums between adjacent sample phases to reject
// those windows cheaply. Always run the original detector for a plausible
// phase, including its quality measurement, sync, packet and CRC checks.
void narrowTrainingPhases (std::vector<float> const& wave, int nsps,
                           NarrowToneBasis const& basis, int repetition,
                           std::vector<std::uint8_t>& decisions,
                           std::vector<std::uint8_t>& possible)
{
  auto const width = static_cast<std::size_t> (nsps);
  auto const count = wave.size () - width + 1;
  auto const repeat = static_cast<std::size_t> (repetition);
  possible.assign (width, 1);
  if (width < 2 || width > 512 || repeat > 9 || narrowPreambleBytes ().size () != 6
      || narrowSyncBytes ().size () < 2) return;
  using Complex = std::complex<double>;
  Complex step[2], tail[2], sum[2];
  for (int bit = 0; bit < 2; ++bit)
    {
      step[bit] = {basis.i[bit][1], -basis.q[bit][1]};
      tail[bit] = {basis.i[bit].back (), basis.q[bit].back ()};
    }
  decisions.resize (count);
  double peak = 0.;
  for (float sample : wave)
    {
      if (!std::isfinite (sample)) return;
      peak = std::max (peak, std::abs (double (sample)));
    }
  // Bound round-off by restarting both sums at least every 1024 shifts.
  // Re-evaluate close decisions with the direct dot products.
  double const tolerance = 1.e-9 * peak * peak * width * width;
  std::size_t nonzero = 0;
  for (std::size_t s = 0; s < count; ++s)
    {
      if (s % 1024 == 0)
        {
          sum[0] = sum[1] = 0.;
          nonzero = 0;
          for (std::size_t i = 0; i < width; ++i)
            {
              nonzero += wave[s+i] != 0.f;
              for (int bit = 0; bit < 2; ++bit)
                sum[bit] += double (wave[s+i]) * Complex (basis.i[bit][i], basis.q[bit][i]);
            }
        }
      else
        {
          double const old = wave[s-1], next = wave[s+width-1];
          nonzero -= old != 0.;
          nonzero += next != 0.;
          for (int bit = 0; bit < 2; ++bit)
            sum[bit] = (sum[bit] - old) * step[bit] + next * tail[bit];
        }
      double const difference = std::norm (sum[1]) - std::norm (sum[0]);
      decisions[s] = !nonzero ? 0 : std::abs (difference) > tolerance
          ? static_cast<std::uint8_t> (difference > 0.)
          : detectNarrowSymbol (wave, s, nsps, basis).bit;
    }

  // A match of the full 72 training bits with <= 8 errors must also meet
  // that limit on the first 64. Check every vote offset and bit alignment.
  std::uint64_t prefix = 0;
  for (int i = 0; i < 8; ++i)
    prefix = (prefix << 8) | (i < 6 ? narrowPreambleBytes ()[i] : narrowSyncBytes ()[i-6]);
  for (std::size_t phase = 0; phase < width; ++phase)
    {
      possible[phase] = 0;
      for (std::size_t r = 0; r < repeat && !possible[phase]; ++r)
        {
          std::uint64_t bits = 0;
          std::size_t seen = 0;
          for (std::size_t s = phase + r * width; s + (repeat-1)*width < count; s += repeat*width)
            {
              std::size_t ones = 0;
              for (std::size_t i = 0; i < repeat; ++i) ones += decisions[s+i*width];
              bits = (bits << 1) | (ones > repeat/2);
              if (++seen >= 64 && std::bitset<64> (bits ^ prefix).count () <= kMaxTrainingBitErrors)
                {
                  possible[phase] = 1;
                  break;
                }
            }
        }
    }
}

NarrowDecodeCandidate extractNarrowFrameFromDecisions (
    std::vector<NarrowSymbolDecision> const& decisions,
    std::size_t samplePhase,
    int nsps,
    int repetition,
    std::string* error)
{
  NarrowDecodeCandidate best;
  if (repetition <= 0)
    {
      return best;
    }
  std::size_t const prefixBytes = narrowPreambleBytes ().size ()
      + narrowSyncBytes ().size ();
  std::size_t const minimumBytes = prefixBytes + 6u;

  // iu8lmc fix P1 (trovato dal banco soglia-dB): il burst puo' iniziare a
  // QUALSIASI simbolo dello stream RX, ma la votazione a gruppi (repetition)
  // e l'impacchettamento bit->byte partivano sempre dall'indice 0: il
  // preambolo diventava visibile nello stream di byte SOLO se il burst era
  // allineato a multipli di repetition*8 simboli — di fatto solo offset 0
  // (waveform pristine dei test). On-air, con storia/rumore nel buffer prima
  // del burst, il preambolo non veniva MAI trovato ("NARROW burst not found").
  // Fix: prova TUTTI gli allineamenti (repetition fasi di voto x 8 fasi bit);
  // il costo extra e' solo lo scan dei byte, il DSP dei simboli e' invariato.
  for (int repOffset = 0; repOffset < repetition; ++repOffset)
    {
      if (static_cast<std::size_t> (repOffset) >= decisions.size ())
        {
          break;
        }
      std::vector<NarrowSymbolDecision> const shiftedDecisions (
          decisions.begin () + repOffset, decisions.end ());
      std::vector<std::uint8_t> const allBits =
          narrowMajorityBits (shiftedDecisions, repetition);
      for (std::size_t bitOffset = 0;
           bitOffset < 8u && bitOffset < allBits.size (); ++bitOffset)
        {
          std::vector<std::uint8_t> const bits (
              allBits.begin ()
                  + static_cast<std::vector<std::uint8_t>::difference_type> (
                      bitOffset),
              allBits.end ());
          std::vector<std::uint8_t> const bytes = narrowBytesFromBits (bits);
          if (bytes.size () < minimumBytes)
            {
              continue;
            }

          for (std::size_t startByte = 0;
               startByte + minimumBytes <= bytes.size (); ++startByte)
            {
              if (!narrowTrainingMatchesSoft (bytes, startByte))
                {
                  continue;
                }

              std::size_t const packetOffset = startByte + prefixBytes;
              std::size_t const burstStartBit = startByte * 8u;
              std::size_t const nominalPacketBitStart = packetOffset * 8u;
              for (int packetBitAdjust = -4; packetBitAdjust <= 4;
                   ++packetBitAdjust)
                {
                  if (packetBitAdjust < 0
                      && nominalPacketBitStart
                          < static_cast<std::size_t> (-packetBitAdjust))
                    {
                      continue;
                    }
                  std::size_t const packetBitStart =
                      packetBitAdjust < 0
                      ? nominalPacketBitStart
                            - static_cast<std::size_t> (-packetBitAdjust)
                      : nominalPacketBitStart
                            + static_cast<std::size_t> (packetBitAdjust);
                  if (packetBitStart <= burstStartBit)
                    {
                      continue;
                    }
                  std::vector<std::uint8_t> const header =
                      narrowBytesFromBitsAt (bits, packetBitStart, 4u);
                  if (header.size () < 4u
                      || header[0] != kNarrowPacketMagic0
                      || header[1] != kNarrowPacketMagic1)
                    {
                      continue;
                    }
                  std::size_t const packetBytes =
                      4u + static_cast<std::size_t> (header[3]) + 2u;
                  if (packetBytes < 6u
                      || bits.size () < packetBitStart + packetBytes * 8u)
                    {
                      continue;
                    }

                  std::vector<std::uint8_t> packet =
                      narrowBytesFromBitsAt (bits, packetBitStart, packetBytes);
                  Frame frame;
                  if (narrowPacketToFrame (packet, &frame, error))
                    {
                      // Offset assoluto in simboli dello stream ORIGINALE:
                      // fase di voto + fase bit + byte, convertiti in simboli.
                      std::size_t const startSymbol =
                          static_cast<std::size_t> (repOffset)
                          + (bitOffset + burstStartBit)
                                * static_cast<std::size_t> (repetition);
                      std::size_t const endBit =
                          packetBitStart + packetBytes * 8u;
                      NarrowDecodeCandidate candidate;
                      candidate.ok = true;
                      candidate.frame = frame;
                      candidate.metrics.sampleOffset = samplePhase
                          + startSymbol * static_cast<std::size_t> (nsps);
                      candidate.metrics.symbolOffset = startSymbol;
                      candidate.metrics.symbolCount = (endBit - burstStartBit)
                          * static_cast<std::size_t> (repetition);
                      candidate.metrics.packetBytes = packet.size ();
                      candidate.metrics.quality = averageNarrowDecisionQuality (
                          decisions, candidate.metrics.symbolOffset,
                          candidate.metrics.symbolCount);
                      candidate.metrics.bitRepetition = repetition;
                      if (!best.ok
                          || candidate.metrics.quality > best.metrics.quality)
                        {
                          best = candidate;
                        }
                    }
                }
            }
        }
    }
  return best;
}
}

std::vector<std::uint8_t> w500PacketToSymbols (std::vector<std::uint8_t> const& packet,
                                               std::string* error)
{
  if (packet.empty ())
    {
      setError (error, "W500 packet is empty");
      return {};
    }
  if (packet.size () > 0xffffu)
    {
      setError (error, "W500 packet is too large");
      return {};
    }

  std::vector<std::uint8_t> symbols;
  symbols.reserve (preambleSymbols ().size () + syncSymbols ().size ()
                   + kLengthSymbols + packet.size () * 4u);
  symbols.insert (symbols.end (), preambleSymbols ().begin (), preambleSymbols ().end ());
  symbols.insert (symbols.end (), syncSymbols ().begin (), syncSymbols ().end ());
  appendLengthSymbols (symbols, static_cast<std::uint16_t> (packet.size ()));
  for (std::uint8_t byte : packet)
    {
      appendByteSymbols (symbols, byte);
    }
  return symbols;
}

bool w500SymbolsToPacket (std::vector<std::uint8_t> const& symbols,
                          std::vector<std::uint8_t>* packet,
                          std::string* error)
{
  if (!packet)
    {
      setError (error, "missing W500 packet output");
      return false;
    }

  std::size_t const payloadOffset = preambleSymbols ().size () + syncSymbols ().size () + kLengthSymbols;
  if (symbols.size () < payloadOffset)
    {
      setError (error, "W500 symbol stream is too short");
      return false;
    }
  if (!startsWithSymbols (symbols, 0, preambleSymbols ())
      || !startsWithSymbols (symbols, preambleSymbols ().size (), syncSymbols ()))
    {
      setError (error, "W500 preamble or sync mismatch");
      return false;
    }

  std::uint16_t const length = readLength (symbols, preambleSymbols ().size () + syncSymbols ().size ());
  std::size_t const requiredSymbols = payloadOffset + static_cast<std::size_t> (length) * 4u;
  if (symbols.size () < requiredSymbols)
    {
      setError (error, "W500 symbol stream is truncated");
      return false;
    }

  packet->clear ();
  packet->reserve (length);
  for (std::size_t i = 0; i < length; ++i)
    {
      packet->push_back (readByte (symbols, payloadOffset + i * 4u));
    }
  return true;
}

std::vector<float> generateW500Waveform (std::vector<std::uint8_t> const& packet,
                                         W500WaveformConfig const& config,
                                         std::string* error)
{
  if (!validateConfig (config, error))
    {
      return {};
    }

  std::vector<std::uint8_t> const symbols = w500PacketToSymbols (packet, error);
  if (symbols.empty ())
    {
      return {};
    }

  int const nsps = samplesPerSymbol (config);
  std::vector<float> wave (symbols.size () * static_cast<std::size_t> (nsps), 0.0f);
  double phase = 0.0;
  int const rampSamples = nsps / 2;
  for (std::size_t sym = 0; sym < symbols.size (); ++sym)
    {
      double const step = 2.0 * kPi * toneFrequency (symbols[sym], config) / config.sampleRate;
      for (int i = 0; i < nsps; ++i)
        {
          std::size_t const index = sym * static_cast<std::size_t> (nsps)
              + static_cast<std::size_t> (i);
          double const env = edgeEnvelope (index, wave.size (), rampSamples);
          wave[index] = static_cast<float> (config.gain * env * std::sin (phase));
          phase += step;
          if (phase > 2.0 * kPi)
            {
              phase = std::fmod (phase, 2.0 * kPi);
            }
        }
    }
  return wave;
}

bool decodeW500Waveform (std::vector<float> const& wave,
                         std::vector<std::uint8_t>* packet,
                         W500WaveformConfig const& config,
                         std::string* error)
{
  return decodeW500WaveformWithMetrics (wave, packet, nullptr, config, error);
}

bool decodeW500WaveformWithMetrics (std::vector<float> const& wave,
                                    std::vector<std::uint8_t>* packet,
                                    W500DecodeMetrics* metrics,
                                    W500WaveformConfig const& config,
                                    std::string* error)
{
  if (!validateConfig (config, error))
    {
      return false;
    }
  int const nsps = samplesPerSymbol (config);
  if (wave.size () < (preambleSymbols ().size () + syncSymbols ().size () + kLengthSymbols)
      * static_cast<std::size_t> (nsps))
    {
      setError (error, "W500 waveform is too short");
      return false;
    }

  DecodeCandidate best;

  auto searchWithConfig = [&] (W500WaveformConfig const& searchConfig) {
    ToneBasis const basis = makeToneBasis (nsps, searchConfig);
    for (std::size_t phase = 0; phase < static_cast<std::size_t> (nsps); ++phase)
      {
        if (wave.size () - phase < (preambleSymbols ().size () + syncSymbols ().size () + kLengthSymbols)
            * static_cast<std::size_t> (nsps))
          {
            break;
          }
        std::vector<SymbolDecision> const decisions = detectSymbols (wave, phase, nsps, basis);
        DecodeCandidate candidate = extractPacketFromDecisions (decisions, phase, nsps, error);
        if (candidate.ok && (!best.ok || candidate.metrics.quality > best.metrics.quality))
          {
            candidate.metrics.estimatedFrequencyOffsetHz = searchConfig.centerFrequencyHz
                - config.centerFrequencyHz;
            candidate.metrics.estimatedCenterFrequencyHz = searchConfig.centerFrequencyHz;
            best = candidate;
          }
      }
  };

  searchWithConfig (config);
  if (!best.ok)
    {
      for (double offset : {4.0, -4.0, 8.0, -8.0, 12.0, -12.0, 16.0, -16.0, 20.0, -20.0, 24.0, -24.0})
        {
          W500WaveformConfig searchConfig = config;
          searchConfig.centerFrequencyHz += offset;
          std::string configError;
          if (!validateConfig (searchConfig, &configError))
            {
              continue;
            }
          searchWithConfig (searchConfig);
          if (best.ok)
            {
              break;
            }
        }
    }

  if (best.ok)
    {
      estimateFrequencyMetrics (wave, best.packet, config, nsps, &best.metrics);
      if (packet)
        {
          *packet = best.packet;
        }
      if (metrics)
        {
          *metrics = best.metrics;
        }
      return true;
    }

  setError (error, "W500 burst not found");
  return false;
}

std::vector<float> generateW500FrameWaveform (Frame const& frame,
                                              W500WaveformConfig const& config,
                                              std::string* error)
{
  if (frame.profile != Profile::Wide500)
    {
      setError (error, "W500 waveform requires a W500 frame");
      return {};
    }
  std::vector<std::uint8_t> packet = encodePhysicalPacket (frame, error);
  if (packet.empty ())
    {
      return {};
    }
  return generateW500Waveform (packet, config, error);
}

bool decodeW500FrameWaveform (std::vector<float> const& wave,
                              Frame* frame,
                              W500WaveformConfig const& config,
                              std::string* error)
{
  return decodeW500FrameWaveformWithMetrics (wave, frame, nullptr, config, error);
}

bool decodeW500FrameWaveformWithMetrics (std::vector<float> const& wave,
                                         Frame* frame,
                                         W500DecodeMetrics* metrics,
                                         W500WaveformConfig const& config,
                                         std::string* error)
{
  std::vector<std::uint8_t> packet;
  if (!decodeW500WaveformWithMetrics (wave, &packet, metrics, config, error))
    {
      return false;
    }
  return decodePhysicalPacket (Profile::Wide500, packet, frame, error);
}

std::vector<float> generateNarrowFrameWaveform (
    Frame const& frame,
    NarrowWaveformConfig const& config,
    std::string* error)
{
  if (frame.profile != Profile::Narrow)
    {
      setError (error, "NARROW waveform requires a NARROW frame");
      return {};
    }
  if (!validateConfig (config, error))
    {
      return {};
    }

  std::vector<std::uint8_t> const packet = narrowPacketFromFrame (frame, error);
  if (packet.empty ())
    {
      return {};
    }
  std::vector<std::uint8_t> const burstBytes = narrowBurstBytesFromPacket (packet);
  std::vector<std::uint8_t> const bits = narrowRepeatedBitsFromBytes (
      burstBytes, config.bitRepetition);
  if (bits.empty ())
    {
      setError (error, "NARROW waveform has no symbols");
      return {};
    }

  int const nsps = samplesPerSymbol (config);
  std::vector<float> wave (
      bits.size () * static_cast<std::size_t> (nsps), 0.0f);
  int const rampSamples = nsps / 2;
  double phase = 0.0;
  for (std::size_t sym = 0; sym < bits.size (); ++sym)
    {
      double const omega = 2.0 * kPi * narrowToneFrequency (bits[sym], config)
          / config.sampleRate;
      for (int i = 0; i < nsps; ++i)
        {
          std::size_t const index = sym * static_cast<std::size_t> (nsps)
              + static_cast<std::size_t> (i);
          double const env = edgeEnvelope (index, wave.size (), rampSamples);
          wave[index] = static_cast<float> (env * config.gain * std::sin (phase));
          phase += omega;
          if (phase > 2.0 * kPi)
            {
              phase -= 2.0 * kPi;
            }
        }
    }
  return wave;
}

bool decodeNarrowFrameWaveform (
    std::vector<float> const& wave,
    Frame* frame,
    NarrowWaveformConfig const& config,
    std::string* error)
{
  return decodeNarrowFrameWaveformWithMetrics (
      wave, frame, nullptr, config, error);
}

bool decodeNarrowFrameWaveformWithMetrics (
    std::vector<float> const& wave,
    Frame* frame,
    NarrowDecodeMetrics* metrics,
    NarrowWaveformConfig const& config,
    std::string* error)
{
  if (!frame)
    {
      setError (error, "missing NARROW frame output");
      return false;
    }
  if (!validateConfig (config, error))
    {
      return false;
    }

  int const nsps = samplesPerSymbol (config);
  std::size_t const minimumBytes = narrowPreambleBytes ().size ()
      + narrowSyncBytes ().size () + 6u;
  std::size_t const minimumSamples = minimumBytes * 8u
      * static_cast<std::size_t> (config.bitRepetition)
      * static_cast<std::size_t> (nsps);
  if (wave.size () < minimumSamples)
    {
      setError (error, "NARROW waveform is too short");
      return false;
    }

  NarrowDecodeCandidate best;
  std::vector<std::uint8_t> scratch, possible;
  auto searchWithConfig = [&] (NarrowWaveformConfig const& searchConfig) {
    NarrowToneBasis const basis = makeNarrowToneBasis (nsps, searchConfig);
    // Keep the first pass at the requested centre unchanged. Most valid
    // control frames need no frequency search.
    bool const offsetSearch = searchConfig.centerFrequencyHz != config.centerFrequencyHz;
    if (offsetSearch)
      narrowTrainingPhases (wave, nsps, basis, searchConfig.bitRepetition, scratch, possible);
    // NARROW control frames must survive arbitrary audio-device and decimator
    // phase.  A coarse 4-sample step was fast but missed clean BlackHole/USB
    // loopback bursts whose symbol boundary fell between probed phases.
    std::size_t const phaseStep = 1u;
    for (std::size_t phase = 0; phase < static_cast<std::size_t> (nsps);
         phase += phaseStep)
      {
        if (wave.size () - phase < minimumSamples)
          {
            break;
          }
        if (offsetSearch && !possible[phase]) continue;
        std::vector<NarrowSymbolDecision> const decisions =
            detectNarrowSymbols (wave, phase, nsps, basis);
        NarrowDecodeCandidate candidate = extractNarrowFrameFromDecisions (
            decisions, phase, nsps, searchConfig.bitRepetition, error);
        if (candidate.ok && (!best.ok || candidate.metrics.quality > best.metrics.quality))
          {
            candidate.metrics.estimatedFrequencyOffsetHz =
                searchConfig.centerFrequencyHz - config.centerFrequencyHz;
            candidate.metrics.estimatedCenterFrequencyHz =
                searchConfig.centerFrequencyHz;
            best = candidate;
          }
      }
  };

  searchWithConfig (config);
  if (!best.ok)
    {
      for (double offset : {10.0, -10.0, 20.0, -20.0, 30.0, -30.0, 40.0, -40.0, 50.0, -50.0})
        {
          NarrowWaveformConfig searchConfig = config;
          searchConfig.centerFrequencyHz += offset;
          std::string configError;
          if (!validateConfig (searchConfig, &configError))
            {
              continue;
            }
          searchWithConfig (searchConfig);
          if (best.ok)
            {
              break;
            }
        }
    }
  NarrowCenterEstimate centerEstimate;
  bool haveCenterEstimate = false;
  if (!best.ok)
    {
      centerEstimate = estimateNarrowCenter (wave, config);
      haveCenterEstimate = centerEstimate.ok;
      if (centerEstimate.ok
          && std::fabs (centerEstimate.centerFrequencyHz
                        - config.centerFrequencyHz) > 55.0
          && centerEstimate.score > 0.0)
        {
          for (double offset : {0.0, 25.0, -25.0, 50.0, -50.0, 75.0, -75.0})
            {
              NarrowWaveformConfig searchConfig = config;
              searchConfig.centerFrequencyHz =
                  centerEstimate.centerFrequencyHz + offset;
              std::string configError;
              if (!validateConfig (searchConfig, &configError))
                {
                  continue;
                }
              searchWithConfig (searchConfig);
              if (best.ok)
                {
                  break;
                }
            }
        }
    }

  if (!best.ok)
    {
      if (haveCenterEstimate)
        {
          char detail[192];
          std::snprintf (
              detail, sizeof detail,
              "NARROW burst not found centerEst=%.1fHz offset=%.1fHz score=%.3g second=%.3g samples=%zu",
              centerEstimate.centerFrequencyHz,
              centerEstimate.centerFrequencyHz - config.centerFrequencyHz,
              centerEstimate.score,
              centerEstimate.secondScore,
              wave.size ());
          setError (error, detail);
        }
      else
        {
          setError (error, "NARROW burst not found");
        }
      return false;
    }

  best.metrics.rawBitRate = config.symbolRate;
  best.metrics.payloadBitRate =
      config.symbolRate / double (std::max (1, best.metrics.bitRepetition));
  *frame = best.frame;
  if (metrics)
    {
      *metrics = best.metrics;
    }
  return true;
}

std::vector<std::uint8_t> w2300PacketToSymbols (std::vector<std::uint8_t> const& packet,
                                                std::string* error)
{
  return w2300PacketToSymbols (packet, W2300RateMode::Fast, error);
}

std::vector<std::uint8_t> w2300PacketToSymbols (std::vector<std::uint8_t> const& packet,
                                                W2300RateMode mode,
                                                std::string* error)
{
  if (packet.empty ())
    {
      setError (error, "W2300 packet is empty");
      return {};
    }
  int const repetitionFactor = w2300ModeRepetitionFactor (mode);
  if (repetitionFactor <= 0)
    {
      setError (error, "unsupported W2300 rate mode");
      return {};
    }

  if (packet.size () > 0xffffu)
    {
      setError (error, "W2300 packet is too large");
      return {};
    }
  return coherentSymbols (packet, mode);
}

bool w2300SymbolsToPacket (std::vector<std::uint8_t> const& symbols,
                           std::vector<std::uint8_t>* packet,
                           std::string* error)
{
  if (!packet)
    {
      setError (error, "missing W2300 packet output");
      return false;
    }

  if (symbols.size () >= kWideSync.size ()
      && std::equal (kWideSync.begin (), kWideSync.end (), symbols.begin ()))
    {
      if (coherentSymbolsToPacket (symbols, packet))
        return true;
      setError (error, "invalid or incomplete W2300 burst");
      return false;
    }
  setError (error, "W2300 sync not found");
  return false;
}

char const* w2300RateModeName (W2300RateMode mode)
{
  switch (mode)
    {
    case W2300RateMode::Fast: return "FAST";
    case W2300RateMode::Robust: return "ROBUST";
    case W2300RateMode::Weak: return "WEAK";
    case W2300RateMode::Deep: return "DEEP";
    case W2300RateMode::Ultra: return "ULTRA";
    default: return "UNKNOWN";
    }
}

int w2300RateModeRepetitionFactor (W2300RateMode mode)
{
  return w2300ModeRepetitionFactor (mode);
}

W2300RateMode recommendedW2300RateMode (W2300DecodeMetrics const& metrics,
                                        unsigned retryCount)
{
  if (retryCount > 3u)
    {
      return W2300RateMode::Ultra;
    }
  if (retryCount > 2u)
    {
      return W2300RateMode::Deep;
    }
  if (retryCount > 1u)
    {
      return W2300RateMode::Weak;
    }
  if (retryCount > 0u)
    {
      return W2300RateMode::Robust;
    }
  if (metrics.quality < 0.18 || std::fabs (metrics.estimatedFrequencyOffsetHz) >= 70.0)
    {
      return W2300RateMode::Ultra;
    }
  if (metrics.quality < 0.25 || std::fabs (metrics.estimatedFrequencyOffsetHz) >= 55.0)
    {
      return W2300RateMode::Deep;
    }
  if (metrics.quality < 0.35 || std::fabs (metrics.estimatedFrequencyOffsetHz) >= 40.0)
    {
      return W2300RateMode::Weak;
    }
  if (metrics.quality < 0.55 || std::fabs (metrics.estimatedFrequencyOffsetHz) >= 20.0)
    {
      return W2300RateMode::Robust;
    }
  if (metrics.quality > 0.70 && std::fabs (metrics.estimatedFrequencyOffsetHz) < 15.0)
    {
      return W2300RateMode::Fast;
    }
  return metrics.rateMode;
}

W2300RateController::W2300RateController (W2300RateMode initialMode)
  : m_currentMode {initialMode}
{
}

W2300RateMode W2300RateController::currentMode () const
{
  return m_currentMode;
}

void W2300RateController::reset (W2300RateMode mode)
{
  m_currentMode = mode;
}

void W2300RateController::observe (W2300DecodeMetrics const& metrics,
                                   unsigned retryCount)
{
  m_currentMode = recommendedW2300RateMode (metrics, retryCount);
}

W2300WaveformConfig W2300RateController::configForAttempt (
    int attemptCount,
    W2300WaveformConfig const& base) const
{
  W2300WaveformConfig config = base;
  config.rateMode = attemptCount > 4
      ? W2300RateMode::Ultra
      : (attemptCount > 3
      ? W2300RateMode::Deep
      : (attemptCount > 2
      ? W2300RateMode::Weak
      : (attemptCount > 1 ? W2300RateMode::Robust : m_currentMode)));
  return config;
}

std::vector<float> generateW2300Waveform (std::vector<std::uint8_t> const& packet,
                                          W2300WaveformConfig const& config,
                                          std::string* error)
{
  if (!validateConfig (config, error))
    {
      return {};
    }

  std::vector<std::uint8_t> const symbols = w2300PacketToSymbols (packet, config.rateMode, error);
  if (symbols.empty ())
    {
      return {};
    }

  int const nsps = samplesPerSymbol (config);
  std::size_t const waveformSymbols = symbols.size ();
  std::vector<float> wave (waveformSymbols * static_cast<std::size_t> (nsps), 0.0f);
  double phaseOffset[kW2300Subcarriers] {0.0, 0.0, 0.0, 0.0};
  double const carrierGain = config.gain / double (kW2300Subcarriers);
  int const rampSamples = nsps / 2;

  for (std::size_t sym = 0; sym < waveformSymbols; ++sym)
    {
      for (std::size_t carrier = 0; carrier < kW2300Subcarriers; ++carrier)
        {
          int const shift = static_cast<int> ((kW2300Subcarriers - 1u - carrier) * 2u);
          phaseOffset[carrier] = phaseDeltaForDibit (symbols[sym] >> shift);
        }

      for (int i = 0; i < nsps; ++i)
        {
          std::size_t const index = sym * static_cast<std::size_t> (nsps)
              + static_cast<std::size_t> (i);
          double sample = 0.0;
          for (std::size_t carrier = 0; carrier < kW2300Subcarriers; ++carrier)
            {
              double const phase = 2.0 * kPi * subcarrierFrequency (carrier, config)
                  * double (index) / config.sampleRate + phaseOffset[carrier];
              sample += carrierGain * std::sin (phase);
            }
          double const env = edgeEnvelope (index, wave.size (), rampSamples);
          wave[index] = static_cast<float> (env * sample);
        }
    }

  return wave;
}

bool decodeW2300Waveform (std::vector<float> const& wave,
                          std::vector<std::uint8_t>* packet,
                          W2300WaveformConfig const& config,
                          std::string* error)
{
  return decodeW2300WaveformWithMetrics (wave, packet, nullptr, config, error);
}

bool findW2300DecodeCandidate (std::vector<float> const& wave,
                               W2300WaveformConfig const& config,
                               bool requirePhysicalFrame,
                               W2300DecodeSearchResult* result,
                               std::string* error)
{
  if (!result)
    {
      setError (error, "missing W2300 decode result output");
      return false;
    }
  *result = W2300DecodeSearchResult {};

  if (!validateConfig (config, error))
    {
      return false;
    }
  int const nsps = samplesPerSymbol (config);
  if (wave.size () < (kWidePilot + 1u) * static_cast<std::size_t> (nsps))
    {
      setError (error, "W2300 waveform is too short");
      return false;
    }
  auto const deadline = config.maxDecodeMillis > 0
      ? std::chrono::steady_clock::now () + std::chrono::milliseconds {config.maxDecodeMillis}
      : std::chrono::steady_clock::time_point::max ();
  if (findCoherentBurst (wave, nsps, config, requirePhysicalFrame, deadline, result))
    return true;
  setError (error, std::chrono::steady_clock::now () >= deadline
            ? "W2300 decode timed out" : "no complete W2300 burst");
  return false;
}

bool decodeW2300WaveformWithMetrics (std::vector<float> const& wave,
                                     std::vector<std::uint8_t>* packet,
                                     W2300DecodeMetrics* metrics,
                                     W2300WaveformConfig const& config,
                                     std::string* error)
{
  W2300DecodeSearchResult result;
  if (!findW2300DecodeCandidate (wave, config, false, &result, error))
    {
      return false;
    }
  if (packet)
    {
      *packet = result.candidate.packet;
    }
  if (metrics)
    {
      *metrics = result.candidate.metrics;
    }
  return true;
}

std::vector<float> generateW2300FrameWaveform (Frame const& frame,
                                               W2300WaveformConfig const& config,
                                               std::string* error)
{
  if (frame.profile != Profile::Wide2300)
    {
      setError (error, "W2300 waveform requires a W2300 frame");
      return {};
    }
  std::vector<std::uint8_t> packet = encodePhysicalPacket (frame, error);
  if (packet.empty ())
    {
      return {};
    }
  return generateW2300Waveform (packet, config, error);
}

bool decodeW2300FrameWaveform (std::vector<float> const& wave,
                               Frame* frame,
                               W2300WaveformConfig const& config,
                               std::string* error)
{
  return decodeW2300FrameWaveformWithMetrics (wave, frame, nullptr, config, error);
}

bool decodeW2300FrameWaveformWithMetrics (std::vector<float> const& wave,
                                          Frame* frame,
                                          W2300DecodeMetrics* metrics,
                                          W2300WaveformConfig const& config,
                                          std::string* error)
{
  W2300DecodeSearchResult result;
  if (!findW2300DecodeCandidate (wave, config, true, &result, error))
    {
      return false;
    }
  if (frame)
    {
      *frame = result.frame;
    }
  if (metrics)
    {
      *metrics = result.candidate.metrics;
    }
  return result.hasFrame;
}

}
}
