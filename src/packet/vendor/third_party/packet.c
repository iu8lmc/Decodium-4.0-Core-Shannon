// GridTracker Copyright © 2026 GridTracker.org
// All rights reserved.
// See LICENSE for more information.

// The Packet decoder's demodulators in WebAssembly (AFSK, its tone banks, FSK and BPSK), built by tools/build_packet_wasm.js into
// src/renderer/lib/mmd/decoders/packet/packet.wasm: a standalone module, no imports, run by the decoder's worker (packetWorker.js), which
// keeps its JavaScript demodulators for when the module can't load. The same steps as those (packetAfsk, packetToneBank, packetFsk,
// packetBpskBank, packetClock, packetFskSink, packetBpskSink, packetHdlc), so the frames come out the same within float rounding (AFSK's
// and the tone banks': the same numbers, in doubles as the JavaScript's, its Float32Arrays floats here, in the same order). What it hands
// back is each frame HDLC found (between flags, its bit stuffing taken out, a whole number of bytes, long enough): the worker checks its
// CRC and reads it, as it does its own.
// The worker's calls:
//   pkt_init(rate)                 everything let go; the input's rate (samples a second)
//   pkt_add_afsk(baud, n, mc, ms, sc, ss)  an AFSK demodulator at the input's rate (packetAfsk), n samples a bit, its mark's and space's
//                                  oscillator steps (cos and sin of a sample's turn, worked out by the worker as packetAfsk does): its
//                                  number (-1: no room)
//   pkt_afsk_slicer(gain)          a slicer of the AFSK last added, mark less gain times space (-1: no room, and that AFSK let go)
//   pkt_tones_set(bank, baud, down, block, perBit, blockRate, follow)  that tone bank (0 or 1: packetToneBank, the worker's HF 300 baud
//                                  and AFSK 1200 through SSB) set up afresh, the others untouched: the input taken down by down, its tones
//                                  summed in blocks of block samples, perBit blocks a bit (blockRate a second), a pair's strength followed
//                                  by follow a block: bank (-1: no room)
//   pkt_tones_tone(bank, c, s)     a tone of the bank, its oscillator's step (as the worker works it out): its number (-1: no room)
//   pkt_tones_pair(bank, lo, hi)   a pair of its tones (their numbers), sliced lo less hi: its number (-1: no room)
//   pkt_tones_slicer(bank, gain)   a slicer of the pair last added, at that weighing (-1: no room)
//   pkt_tones_clear(bank)          the bank let go
//   pkt_add_fsk(baud)              an FSK slicer at that speed: its number (-1: no room)
//   pkt_banks_clear()              the BPSK banks and their channels let go (the FSK slicers kept)
//   pkt_add_bank(baud, down, n)    a BPSK bank: the input taken down by down (two running sums of down samples, every down-th kept), n
//                                  samples a symbol: its number (-1: no room)
//   pkt_add_chan(bank, hz)         a channel of the bank last added, on a carrier (Hz): its number (-1: no room)
//   pkt_input()                    where the samples go (PKT_MAX_IN at most a call: pkt_max_in)
//   pkt_process(n)                 n samples run through every demodulator (AFSK, the tone banks, FSK, BPSK, in that order, as the
//                                  worker runs its own): the bytes of frames found (at pkt_frames), each one 6 bytes: kind (0 an FSK
//                                  slicer's, 1 a BPSK channel's, 2 an AFSK's, 3 a tone bank's pair's), path (FSK, BPSK: 0 descrambled, 1
//                                  as it is; AFSK 0; a pair's: its bank), its number (2 bytes, least significant first: a pair's within
//                                  its bank), its length (2 bytes); a pair's then its strength as it was found (packetHfFound: 8 bytes,
//                                  a double); then the frame's bytes (its FCS's two last)

#include <math.h>
#include <stdint.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// (a tenth of a second of input at up to 327 kHz in one call: every demodulator runs a chunk through in the order the worker's own did,
// FSK and BPSK in turn on PKT_FSK_BPSK_PIECE samples at a time, as the worker's calls did when this was that many)
#define PKT_MAX_IN 32768
#define PKT_FSK_BPSK_PIECE 8192
#define PKT_FRAMES_BYTES 65536
#define PKT_MAX_FSK 8
#define PKT_FSK_MAX_N 256
#define PKT_MAX_BANKS 8
#define PKT_BANK_MAX_DOWN 64
#define PKT_MAX_CHANS 600
#define PKT_CHAN_MAX_N 32
// A frame's length in bytes, its FCS's two included (packetWorker.js PACKET_MIN_BYTES, PACKET_MAX_BYTES); HDLC keeps that many bits and
// 16 more (the flag's own seven taken in before it is seen)
#define PKT_MIN_BYTES 17
#define PKT_MAX_BYTES 340
#define PKT_HDLC_BITS (PKT_MAX_BYTES * 8 + 16)
// FSK's slicers (PACKET_FSK_MIDDLE_BITS, PACKET_FSK_PEAK_BITS): the first's middle averaged over 50 ms, at least this many bits; the
// second's peaks and troughs falling back toward the level over about this many
#define PKT_FSK_MIDDLE_BITS 240
#define PKT_FSK_PEAK_BITS 32
// AFSK (packetAfsk): its samples a bit at most, its slicers (PACKET_SPACE_GAINS) at most
#define PKT_MAX_AFSK 2
#define PKT_AFSK_MAX_N 1024
#define PKT_AFSK_SLICERS 8
// The tone banks (packetToneBank: the worker's HF 300 baud, packetHfBank, and AFSK 1200 through SSB, packetSsbBank), each built and let go
// on its own; a bank's tones (a grid from about 100 Hz to under half the rate it takes the input down to, under 24 kHz), pairs, slicers
// (three a pair, six near a lock), the samples it takes down by, its blocks a bit, at most
#define PKT_TONE_BANKS 2
#define PKT_BANK_TONES 256
#define PKT_BANK_PAIRS 256
#define PKT_BANK_SLICERS 1024
#define PKT_TONE_MAX_DOWN 64
#define PKT_TONE_MAX_BIT 32
// A tone bank's oscillators kept at unit size, its running sums summed again, every this many blocks (AFSK's: samples)
#define PKT_TONE_TURNS 1024
#define PKT_AFSK_TURNS 4096
// A frame's kinds (pkt_process: FSK's 0, BPSK's 1)
#define PKT_KIND_AFSK 2
#define PKT_KIND_PAIR 3

// A bit clock (packetClock): a phase from -0.5 to 0.5 a bit, each bit read where it wraps; a change of level pulls the phase toward 0
typedef struct
{
  double step, phase;
  int last;
} Clock;

// HDLC (packetHdlc): NRZI decoded, stuffed 0s dropped, flags and aborts; the bits kept packed, least significant first
typedef struct
{
  int prev, ones, count, inFrame;
  uint8_t b[PKT_HDLC_BITS / 8];
} Hdlc;

// An FSK slicer's bits as sliced (packetFskSink): descrambled into one HDLC, as they are into another
typedef struct
{
  uint32_t shift;
  Hdlc g3ruh, plain;
} FskSink;

// FSK (packetFsk): the input summed over a bit, sliced at its middle (a slow average), and again at the middle of its peaks and troughs
typedef struct
{
  int n, at;
  double sum, middle, slow, high, low, fall;
  float buf[PKT_FSK_MAX_N];
  Clock clock, clockPeaks;
  FskSink sink, sinkPeaks;
} Fsk;

typedef struct
{
  int down, n, first, count, at, phase, slot, turns;
  double fs, sa, sb, baud;
  float a[PKT_BANK_MAX_DOWN], b[PKT_BANK_MAX_DOWN];
} Bank;

typedef struct
{
  double c, s, re, im, si, sq;
  float bi[PKT_CHAN_MAX_N], bq[PKT_CHAN_MAX_N], zi[PKT_CHAN_MAX_N], zq[PKT_CHAN_MAX_N];
  Clock clock;
  uint32_t shift;
  int g3ruhLevel, plainLevel;
  Hdlc g3ruh, plain;
} Chan;

// A slicer of AFSK's or of a tone bank's pair: its weighing of the second tone, its clock, its HDLC (the bits as they are: NRZI)
typedef struct
{
  double gain;
  Clock clock;
  Hdlc hdlc;
} Slicer;

// AFSK (packetAfsk): mark (0) and space (1), each mixed down (an oscillator turned a step a sample) and summed over n samples (a bit),
// its strength the sum's size; mark less space at each slicer's weighing
typedef struct
{
  int n, at, turns, slicerCount;
  double step;
  double c[2], s[2], re[2], im[2], si[2], sq[2];
  float bi[2][PKT_AFSK_MAX_N], bq[2][PKT_AFSK_MAX_N];
  Slicer slicers[PKT_AFSK_SLICERS];
} Afsk;

// A pair of a tone bank's tones (their numbers), its slicers (first, count) and its strength followed
typedef struct
{
  int lo, hi, first, count;
  double energy;
} Pair;

// A tone bank (packetToneBank): the input taken down by down (two running sums, every down-th kept), each tone mixed down and summed in
// blocks of block samples, a tone's strength the size of its last bit's blocks summed (perBit of them, kept by slot: [slot][tone]); its
// tones side by side (each step tone by tone, so the compiler can run two at once)
typedef struct
{
  int used, down, block, perBit, at, phase, inBlock, slot, turns, toneCount, pairCount, slicerCount;
  double step, follow, sa, sb;
  float a[PKT_TONE_MAX_DOWN], b[PKT_TONE_MAX_DOWN];
  double c[PKT_BANK_TONES], s[PKT_BANK_TONES], re[PKT_BANK_TONES], im[PKT_BANK_TONES], ai[PKT_BANK_TONES], aq[PKT_BANK_TONES];
  double si[PKT_BANK_TONES], sq[PKT_BANK_TONES], size[PKT_BANK_TONES];
  float bi[PKT_TONE_MAX_BIT][PKT_BANK_TONES], bq[PKT_TONE_MAX_BIT][PKT_BANK_TONES];
  Pair pairs[PKT_BANK_PAIRS];
  Slicer slicers[PKT_BANK_SLICERS];
} ToneBank;

static float input[PKT_MAX_IN];
static uint8_t frames[PKT_FRAMES_BYTES];
static int framesLength;
static double rate = 48000;
static Afsk afsks[PKT_MAX_AFSK];
static int afskCount;
static ToneBank toneBanks[PKT_TONE_BANKS];
// The strength of the pair being sliced (a frame it finds is handed back with it)
static double pairEnergy;
static Fsk fsks[PKT_MAX_FSK];
static int fskCount;
static Bank banks[PKT_MAX_BANKS];
static int bankCount;
static Chan chans[PKT_MAX_CHANS];
static int chanCount;

float *pkt_input(void) { return input; }
uint8_t *pkt_frames(void) { return frames; }
int pkt_max_in(void) { return PKT_MAX_IN; }

static void frameOut(int kind, int path, int number, const uint8_t *b, int n)
{
  const int extra = kind == PKT_KIND_PAIR ? 8 : 0;
  if (framesLength + 6 + extra + n > PKT_FRAMES_BYTES) return;
  uint8_t *p = frames + framesLength;
  p[0] = (uint8_t)kind;
  p[1] = (uint8_t)path;
  p[2] = (uint8_t)(number & 255);
  p[3] = (uint8_t)(number >> 8);
  p[4] = (uint8_t)(n & 255);
  p[5] = (uint8_t)(n >> 8);
  if (extra) memcpy(p + 6, &pairEnergy, 8);
  memcpy(p + 6 + extra, b, n);
  framesLength += 6 + extra + n;
}

// One level in: a bit (no change a 1, a change a 0); five 1s then a 0 a stuffed 0, dropped; six 1s then a 0 a flag (what came before it,
// less the flag's own 0 and six 1s, a frame); seven 1s an abort
static void hdlcRun(Hdlc *h, int level, int kind, int path, int number)
{
  const int bit = level == h->prev ? 1 : 0;
  h->prev = level;
  if (bit)
  {
    if (++h->ones >= 7)
    {
      h->inFrame = 0;
      h->count = 0;
      return;
    }
  }
  else
  {
    if (h->ones == 5)
    {
      h->ones = 0;
      return;
    }
    if (h->ones == 6)
    {
      const int n = h->count - 7;
      if (h->inFrame && n >= PKT_MIN_BYTES * 8 && (n & 7) == 0) frameOut(kind, path, number, h->b, n >> 3);
      h->inFrame = 1;
      h->count = 0;
      h->ones = 0;
      return;
    }
    h->ones = 0;
  }
  if (!h->inFrame) return;
  if (h->count < PKT_HDLC_BITS)
  {
    const int k = h->count & 7;
    if (k == 0) h->b[h->count >> 3] = (uint8_t)bit;
    else h->b[h->count >> 3] |= (uint8_t)(bit << k);
    h->count++;
  }
  else
  {
    h->inFrame = 0;
    h->count = 0;
  }
}

// True when a bit is read (its value in *bit)
static inline int clockRun(Clock *c, double level, int *bit)
{
  const int now = level > 0 ? 1 : 0;
  if (now != c->last) c->phase *= 0.74;
  c->last = now;
  c->phase += c->step;
  if (c->phase >= 0.5)
  {
    c->phase -= 1;
    *bit = now;
    return 1;
  }
  return 0;
}

void pkt_init(double r)
{
  rate = r > 0 ? r : 48000;
  afskCount = 0;
  for (int k = 0; k < PKT_TONE_BANKS; k++) toneBanks[k].used = 0;
  fskCount = 0;
  bankCount = 0;
  chanCount = 0;
}

int pkt_add_afsk(double baud, int n, double mc, double ms, double sc, double ss)
{
  if (afskCount >= PKT_MAX_AFSK || n < 1 || n > PKT_AFSK_MAX_N) return -1;
  Afsk *a = &afsks[afskCount];
  memset(a, 0, sizeof(*a));
  a->n = n;
  a->step = baud / rate;
  a->c[0] = mc;
  a->s[0] = ms;
  a->c[1] = sc;
  a->s[1] = ss;
  a->re[0] = 1;
  a->re[1] = 1;
  return afskCount++;
}

int pkt_afsk_slicer(double gain)
{
  if (afskCount < 1) return -1;
  Afsk *a = &afsks[afskCount - 1];
  if (a->slicerCount >= PKT_AFSK_SLICERS)
  {
    afskCount--;
    return -1;
  }
  Slicer *s = &a->slicers[a->slicerCount];
  s->gain = gain;
  s->clock.step = a->step;
  return a->slicerCount++;
}

static ToneBank *toneBank(int bank)
{
  return bank >= 0 && bank < PKT_TONE_BANKS && toneBanks[bank].used ? &toneBanks[bank] : 0;
}

void pkt_tones_clear(int bank)
{
  if (bank >= 0 && bank < PKT_TONE_BANKS) toneBanks[bank].used = 0;
}

int pkt_tones_set(int bank, double baud, int down, int block, int perBit, double blockRate, double follow)
{
  if (bank < 0 || bank >= PKT_TONE_BANKS) return -1;
  ToneBank *k = &toneBanks[bank];
  memset(k, 0, sizeof(*k));
  if (down < 1 || down > PKT_TONE_MAX_DOWN || block < 1 || perBit < 1 || perBit > PKT_TONE_MAX_BIT) return -1;
  k->down = down;
  k->block = block;
  k->perBit = perBit;
  k->step = baud / blockRate;
  k->follow = follow;
  k->used = 1;
  return bank;
}

int pkt_tones_tone(int bank, double c, double s)
{
  ToneBank *k = toneBank(bank);
  if (!k || k->toneCount >= PKT_BANK_TONES) return -1;
  const int t = k->toneCount;
  k->c[t] = c;
  k->s[t] = s;
  k->re[t] = 1;
  return k->toneCount++;
}

int pkt_tones_pair(int bank, int lo, int hi)
{
  ToneBank *k = toneBank(bank);
  if (!k || k->pairCount >= PKT_BANK_PAIRS || lo < 0 || hi < 0 || lo >= k->toneCount || hi >= k->toneCount) return -1;
  Pair *p = &k->pairs[k->pairCount];
  p->lo = lo;
  p->hi = hi;
  p->first = k->slicerCount;
  return k->pairCount++;
}

int pkt_tones_slicer(int bank, double gain)
{
  ToneBank *k = toneBank(bank);
  if (!k || k->pairCount < 1 || k->slicerCount >= PKT_BANK_SLICERS) return -1;
  Slicer *s = &k->slicers[k->slicerCount];
  s->gain = gain;
  s->clock.step = k->step;
  k->pairs[k->pairCount - 1].count++;
  return k->slicerCount++;
}

void pkt_banks_clear(void)
{
  bankCount = 0;
  chanCount = 0;
}

int pkt_add_fsk(double baud)
{
  int n = (int)lround(rate / baud);
  if (n < 1) n = 1;
  if (fskCount >= PKT_MAX_FSK || n > PKT_FSK_MAX_N) return -1;
  Fsk *f = &fsks[fskCount];
  memset(f, 0, sizeof(*f));
  f->n = n;
  const double seconds = PKT_FSK_MIDDLE_BITS / baud;
  f->slow = 1 / (rate * (seconds > 0.05 ? seconds : 0.05));
  f->fall = 1.0 / (n * PKT_FSK_PEAK_BITS);
  f->clock.step = baud / rate;
  f->clockPeaks.step = baud / rate;
  return fskCount++;
}

int pkt_add_bank(double baud, int down, int n)
{
  if (bankCount >= PKT_MAX_BANKS || down < 1 || down > PKT_BANK_MAX_DOWN || n < 1 || n > PKT_CHAN_MAX_N) return -1;
  Bank *b = &banks[bankCount];
  memset(b, 0, sizeof(*b));
  b->down = down;
  b->n = n;
  b->fs = rate / down;
  b->baud = baud;
  b->first = chanCount;
  return bankCount++;
}

// A channel of the bank last added (packetBpskChannel): its oscillator turned a step each sample of the bank's rate
int pkt_add_chan(int bank, double hz)
{
  if (bank != bankCount - 1 || bank < 0 || chanCount >= PKT_MAX_CHANS) return -1;
  Bank *b = &banks[bank];
  Chan *c = &chans[chanCount];
  memset(c, 0, sizeof(*c));
  c->c = cos((2 * M_PI * hz) / b->fs);
  c->s = sin((2 * M_PI * hz) / b->fs);
  c->re = 1;
  c->clock.step = b->baud / b->fs;
  b->count++;
  return chanCount++;
}

// An FSK slicer's bit (packetFskSink): descrambled (it, less the bits 12 and 17 back) into one HDLC, as it is into another (paths: the
// first slicer's 0 and 1, the second's 2 and 3)
static inline void fskBit(FskSink *s, int number, int path, int bit)
{
  const int out = bit ^ (int)((s->shift >> 11) & 1) ^ (int)((s->shift >> 16) & 1);
  s->shift = ((s->shift << 1) | (uint32_t)bit) & 0x1ffff;
  hdlcRun(&s->g3ruh, out, 0, path, number);
  hdlcRun(&s->plain, bit, 0, path + 1, number);
}

// A BPSK channel's symbol (packetBpskSink; same: 1 where the phase stayed): the change descrambled (a change, less the changes 12 and 17
// back, is a change of the descrambled levels) into one HDLC, as it is into another
static inline void bpskSymbol(Chan *c, int number, int same)
{
  const int change = same ? 0 : 1;
  const int e = change ^ (int)((c->shift >> 11) & 1) ^ (int)((c->shift >> 16) & 1);
  c->shift = ((c->shift << 1) | (uint32_t)change) & 0x1ffff;
  c->g3ruhLevel ^= e;
  hdlcRun(&c->g3ruh, c->g3ruhLevel, 1, 0, number);
  c->plainLevel ^= change;
  hdlcRun(&c->plain, c->plainLevel, 1, 1, number);
}

// A sample at a bank's rate: each of its channels mixed down, summed over a symbol, taken against its sum a symbol before, sliced
static void bankSample(Bank *b, double v)
{
  const int slot = b->slot;
  for (int k = 0; k < b->count; k++)
  {
    Chan *c = &chans[b->first + k];
    const double re = c->re * c->c - c->im * c->s;
    c->im = c->re * c->s + c->im * c->c;
    c->re = re;
    const float i = (float)(v * c->re), q = (float)(v * c->im);
    c->si += i - c->bi[slot];
    c->sq += q - c->bq[slot];
    c->bi[slot] = i;
    c->bq[slot] = q;
    const double pi = c->zi[slot], pq = c->zq[slot];
    c->zi[slot] = (float)c->si;
    c->zq[slot] = (float)c->sq;
    int same;
    if (clockRun(&c->clock, c->si * pi + c->sq * pq, &same)) bpskSymbol(c, b->first + k, same);
  }
  b->slot = slot + 1 >= b->n ? 0 : slot + 1;
  // The oscillators kept at unit size, and the running sums summed again (rounding would let them drift)
  if (++b->turns >= 4096)
  {
    b->turns = 0;
    for (int k = 0; k < b->count; k++)
    {
      Chan *c = &chans[b->first + k];
      const double g = 1 / sqrt(c->re * c->re + c->im * c->im);
      c->re *= g;
      c->im *= g;
      double si = 0, sq = 0;
      for (int j = 0; j < b->n; j++)
      {
        si += c->bi[j];
        sq += c->bq[j];
      }
      c->si = si;
      c->sq = sq;
    }
  }
}

// AFSK's samples (packetAfsk's run): each tone mixed down and summed over a bit (in doubles, a bit's samples kept as floats), mark less
// space at each slicer's weighing into its clock and HDLC
static void afskRun(Afsk *a, int number, int n)
{
  for (int j = 0; j < n; j++)
  {
    const double v = input[j];
    const int at = a->at;
    double strength[2];
    for (int t = 0; t < 2; t++)
    {
      const double re = a->re[t] * a->c[t] - a->im[t] * a->s[t];
      a->im[t] = a->re[t] * a->s[t] + a->im[t] * a->c[t];
      a->re[t] = re;
      const double i = v * a->re[t], q = v * a->im[t];
      a->si[t] += i - a->bi[t][at];
      a->sq[t] += q - a->bq[t][at];
      a->bi[t][at] = (float)i;
      a->bq[t][at] = (float)q;
      strength[t] = sqrt(a->si[t] * a->si[t] + a->sq[t] * a->sq[t]);
    }
    for (int k = 0; k < a->slicerCount; k++)
    {
      Slicer *s = &a->slicers[k];
      int bit;
      if (clockRun(&s->clock, strength[0] - s->gain * strength[1], &bit)) hdlcRun(&s->hdlc, bit, PKT_KIND_AFSK, 0, number);
    }
    a->at = at + 1 >= a->n ? 0 : at + 1;
    // The oscillators kept at unit size, and the running sums summed again (rounding would let them drift)
    if (++a->turns >= PKT_AFSK_TURNS)
    {
      a->turns = 0;
      for (int t = 0; t < 2; t++)
      {
        const double g = 1 / sqrt(a->re[t] * a->re[t] + a->im[t] * a->im[t]);
        a->re[t] *= g;
        a->im[t] *= g;
        double si = 0, sq = 0;
        for (int i = 0; i < a->n; i++)
        {
          si += a->bi[t][i];
          sq += a->bq[t][i];
        }
        a->si[t] = si;
        a->sq[t] = sq;
      }
    }
  }
}

// A tone bank's samples (packetToneBank's run): the input taken down; at the bank's rate each tone mixed down into its block; a block
// each tone's last bit summed, its size, and each pair's strength followed and the pair sliced at each of its weighings (a frame found
// handed back with the pair's strength)
static void tonesRun(ToneBank *k, int bank, int n)
{
  const int tones = k->toneCount, down = k->down;
  for (int j = 0; j < n; j++)
  {
    const double x = input[j];
    k->sa += x - k->a[k->at];
    k->a[k->at] = input[j];
    const double va = k->sa / down;
    k->sb += va - k->b[k->at];
    k->b[k->at] = (float)va;
    k->at = k->at + 1 >= down ? 0 : k->at + 1;
    if (++k->phase < down) continue;
    k->phase = 0;
    // A sample at the bank's rate: each tone mixed down into its block
    const double v = k->sb / down;
    for (int t = 0; t < tones; t++)
    {
      const double re = k->re[t] * k->c[t] - k->im[t] * k->s[t];
      k->im[t] = k->re[t] * k->s[t] + k->im[t] * k->c[t];
      k->re[t] = re;
      k->ai[t] += v * k->re[t];
      k->aq[t] += v * k->im[t];
    }
    if (++k->inBlock < k->block) continue;
    k->inBlock = 0;
    // A block: each tone's last bit summed, its size; each pair sliced
    const int slot = k->slot;
    float *bi = k->bi[slot], *bq = k->bq[slot];
    for (int t = 0; t < tones; t++)
    {
      k->si[t] += k->ai[t] - bi[t];
      k->sq[t] += k->aq[t] - bq[t];
      bi[t] = (float)k->ai[t];
      bq[t] = (float)k->aq[t];
      k->ai[t] = 0;
      k->aq[t] = 0;
      k->size[t] = sqrt(k->si[t] * k->si[t] + k->sq[t] * k->sq[t]);
    }
    k->slot = slot + 1 >= k->perBit ? 0 : slot + 1;
    for (int q = 0; q < k->pairCount; q++)
    {
      Pair *p = &k->pairs[q];
      const double lo = k->size[p->lo], hi = k->size[p->hi];
      p->energy += (lo + hi - p->energy) * k->follow;
      pairEnergy = p->energy;
      for (int i = 0; i < p->count; i++)
      {
        Slicer *s = &k->slicers[p->first + i];
        int bit;
        if (clockRun(&s->clock, lo - s->gain * hi, &bit)) hdlcRun(&s->hdlc, bit, PKT_KIND_PAIR, bank, q);
      }
    }
    // The oscillators kept at unit size, and the running sums summed again (rounding would let them drift)
    if (++k->turns >= PKT_TONE_TURNS)
    {
      k->turns = 0;
      for (int t = 0; t < tones; t++)
      {
        const double g = 1 / sqrt(k->re[t] * k->re[t] + k->im[t] * k->im[t]);
        k->re[t] *= g;
        k->im[t] *= g;
        double si = 0, sq = 0;
        for (int i = 0; i < k->perBit; i++)
        {
          si += k->bi[i][t];
          sq += k->bq[i][t];
        }
        k->si[t] = si;
        k->sq[t] = sq;
      }
    }
  }
}

// The FSK slicers and the BPSK banks on the input from from to to
static void fskBpskRun(int from, int to)
{
  for (int f = 0; f < fskCount; f++)
  {
    Fsk *s = &fsks[f];
    for (int j = from; j < to; j++)
    {
      const float x = input[j];
      s->sum += x - s->buf[s->at];
      s->buf[s->at] = x;
      s->at = s->at + 1 >= s->n ? 0 : s->at + 1;
      const double v = s->sum / s->n;
      s->middle += (v - s->middle) * s->slow;
      int bit;
      if (clockRun(&s->clock, v - s->middle, &bit)) fskBit(&s->sink, f, 0, bit);
      // Again at the middle of its peaks and troughs (each held, falling back toward the level)
      s->high = v > s->high ? v : s->high + (v - s->high) * s->fall;
      s->low = v < s->low ? v : s->low + (v - s->low) * s->fall;
      if (clockRun(&s->clockPeaks, v - (s->high + s->low) / 2, &bit)) fskBit(&s->sinkPeaks, f, 2, bit);
    }
  }
  for (int k = 0; k < bankCount; k++)
  {
    Bank *b = &banks[k];
    for (int j = from; j < to; j++)
    {
      double v = input[j];
      if (b->down > 1)
      {
        b->sa += v - b->a[b->at];
        b->a[b->at] = (float)v;
        const double va = b->sa / b->down;
        b->sb += va - b->b[b->at];
        b->b[b->at] = (float)va;
        b->at = b->at + 1 >= b->down ? 0 : b->at + 1;
        if (++b->phase < b->down) continue;
        b->phase = 0;
        v = b->sb / b->down;
      }
      bankSample(b, v);
    }
  }
}

int pkt_process(int n)
{
  framesLength = 0;
  if (n > PKT_MAX_IN) n = PKT_MAX_IN;
  for (int k = 0; k < afskCount; k++) afskRun(&afsks[k], k, n);
  for (int k = 0; k < PKT_TONE_BANKS; k++)
  {
    if (toneBanks[k].used) tonesRun(&toneBanks[k], k, n);
  }
  // FSK and BPSK in turn on PKT_FSK_BPSK_PIECE samples at a time (the worker's calls of that many at most ran them so before AFSK came
  // here: their frames come out in the same order)
  for (int from = 0; from < n; from += PKT_FSK_BPSK_PIECE)
  {
    const int to = n - from > PKT_FSK_BPSK_PIECE ? from + PKT_FSK_BPSK_PIECE : n;
    fskBpskRun(from, to);
  }
  return framesLength;
}
