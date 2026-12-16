// Frequency recovery helpers. Licensing details are in THIRD_PARTY_NOTICES.md.
#ifndef DECODIUM_FTX_FREQUENCY_RECOVERY_HPP
#define DECODIUM_FTX_FREQUENCY_RECOVERY_HPP
#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <functional>
#include <vector>
namespace FtxFrequencyRecovery
{
typedef std::complex<double> cplx;
static const double kTwoPi = 6.283185307179586476925286766559;

/* ---------------- DSP helpers (from MadModem, GPLv3) ---------------- */
inline std::vector<double> WindowedSincLowpass(int tapCount,double cutoffHz,double sampleRate)
{
    if ((tapCount & 1) == 0) ++tapCount;
    tapCount = std::max(9,tapCount);
    const int half = tapCount/2;
    const double fc = std::max(1.0,std::min(cutoffHz,sampleRate*0.49))/sampleRate;
    std::vector<double> taps((size_t)tapCount,0.0);
    double sum = 0.0;
    for (int i = -half; i <= half; ++i)
    {
        const double sinc = (i == 0) ? (2.0*fc) : (std::sin(kTwoPi*fc*(double)i)/((kTwoPi*0.5)*(double)i));
        const double w = 0.54+0.46*std::cos((kTwoPi*0.5)*(double)i/(double)(half+1));
        taps[(size_t)(i+half)] = sinc*w;
        sum += sinc*w;
    }
    if (std::fabs(sum) < 1.0e-12) sum = 1.0;
    for (size_t i = 0; i < taps.size(); ++i) taps[i] /= sum;
    return taps;
}
// Mix to baseband around mixHz, low-pass, decimate (12 kHz real input).
inline bool ComplexBaseband(const double *x,int n,int outputCount,int decimation,double mixHz,
                            const std::vector<double> &taps,std::vector<cplx> &out)
{
    if (outputCount <= 0 || decimation <= 0 || taps.empty()) return false;
    const int half = (int)taps.size()/2;
    out.assign((size_t)outputCount,cplx(0.0,0.0));
    const double omega = -kTwoPi*mixHz/12000.0;
    std::vector<cplx> mixedTaps(taps.size());
    for (int k = -half; k <= half; ++k)
        mixedTaps[(size_t)(k+half)] = taps[(size_t)(k+half)]*cplx(std::cos(omega*k),std::sin(omega*k));
    cplx osc(1.0,0.0);
    const cplx step(std::cos(omega*decimation),std::sin(omega*decimation));
    bool any = false;
    for (int m = 0; m < outputCount; ++m)
    {
        const int centre = m*decimation;
        cplx sum(0.0,0.0);
        for (int k = -half; k <= half; ++k)
        {
            const int idx = centre+k;
            if (idx >= 0 && idx < n)
            {
                sum += x[idx]*mixedTaps[(size_t)(k+half)];
                any = true;
            }
        }
        out[(size_t)m] = sum*osc;
        osc *= step;
        if ((m & 255) == 255)
        {
            const double mag = std::abs(osc);
            if (mag > 0.0) osc /= mag;
        }
    }
    return any;
}
inline void Fft(std::vector<cplx> &a,bool inverse)// radix-2, size power of two
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i],a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const double ang = kTwoPi/(double)len*(inverse ? 1.0 : -1.0);
        const cplx wl(std::cos(ang),std::sin(ang));
        for (size_t i = 0; i < n; i += len)
        {
            cplx w(1.0,0.0);
            for (size_t j = 0; j < len/2; ++j)
            {
                const cplx u = a[i+j], v = a[i+j+len/2]*w;
                a[i+j] = u+v;
                a[i+j+len/2] = u-v;
                w *= wl;
            }
        }
    }
    if (inverse) for (size_t i = 0; i < n; ++i) a[i] /= (double)n;
}

/* ---------------- search ---------------- */
struct Hypothesis
{
    double start;    // s from the buffer start (signal start)
    double frequency;// Hz of tone 0 at the middle of the transmission
    double slope;    // Hz/s
    double score;
};
struct ModeGeometry
{
    bool ft4;
    int symbols, samplesPerSymbol, tones, blockCount, blockLength;
    int positions[4];
    int patterns[4][7];
    double symbolSec, duration, spacing;
};
inline ModeGeometry Geometry(bool ft4)
{
    ModeGeometry g;
    g.ft4 = ft4;
    g.symbols = ft4 ? 103 : 79;
    g.samplesPerSymbol = ft4 ? 576 : 1920;
    g.tones = ft4 ? 4 : 8;
    g.blockCount = ft4 ? 4 : 3;
    g.blockLength = ft4 ? 4 : 7;
    const int pos[4] = {0, ft4 ? 33 : 36, ft4 ? 66 : 72, 99};
    const int costas[7] = {3,1,4,0,6,5,2};
    const int s4[4][4] = {{0,1,3,2},{1,0,2,3},{2,3,1,0},{3,2,0,1}};
    for (int b = 0; b < 4; ++b)
    {
        g.positions[b] = pos[b];
        for (int k = 0; k < 7; ++k) g.patterns[b][k] = ft4 ? (k < 4 ? s4[b][k] : 0) : costas[k];
    }
    g.symbolSec = g.samplesPerSymbol/12000.0;
    g.duration = g.symbols*g.symbolSec;
    g.spacing = 1.0/g.symbolSec;
    return g;
}
/* Returns the hypotheses, best first (at most 12). x = 12 kHz audio of the period
 * (sample 0 = period start), marker = search centre (Hz), maxRate = Hz/s.
 * budgetMs limits the time (MadModem: 280 ms FT8, 220 ms FT4). */
inline std::vector<Hypothesis> Search(const double *x,int n,bool ft4,double marker,double maxRate,double budgetMs, const std::function<bool()> &cancel = {})
{
    std::vector<Hypothesis> best;
    const ModeGeometry g = Geometry(ft4);
    if (n < (ft4 ? 72000 : 162000) || (cancel && cancel())) return best;
    typedef std::chrono::steady_clock Clock;
    const Clock::time_point begin = Clock::now();
    auto elapsedMs = [&]() { return std::chrono::duration<double,std::milli>(Clock::now()-begin).count(); };

    const int decimation = 12;
    const double rate = 1000.0;
    const double mixHz = marker+(g.tones-1)*g.spacing*0.5;
    static const std::vector<double> taps = WindowedSincLowpass(321,330.0,12000.0);
    std::vector<cplx> bb;
    if (!ComplexBaseband(x,n,n/decimation,decimation,mixHz,taps,bb)) return best;

    const double fStep = g.spacing/4.0;
    const double fLow = marker-35.0-maxRate*g.duration*0.5;
    const int fCount = (int)std::ceil((70.0+maxRate*g.duration)/fStep)+1;
    const int symbolN = g.samplesPerSymbol/decimation;
    const double startStep = ft4 ? 0.024 : 0.04;
    const double startLow = ft4 ? 0.0 : 0.10;
    const int startCount = ft4 ? 35 : 26;
    const int slopeSteps = (int)std::ceil(maxRate/(ft4 ? 0.5 : 0.25));
    const int syncCount = g.blockCount*g.blockLength;

    auto retain = [&](const Hypothesis &h)
    {
        for (size_t i = 0; i < best.size(); ++i)
        {
            Hypothesis &old = best[i];
            if (std::fabs(old.start-h.start) < 0.075 && std::fabs(old.frequency-h.frequency) < g.spacing*0.6 &&
                    std::fabs(old.slope-h.slope) < (ft4 ? 1.0 : 0.5))
            {
                if (h.score > old.score) old = h;
                return;
            }
        }
        best.push_back(h);
        std::sort(best.begin(),best.end(),[](const Hypothesis &a,const Hypothesis &b) { return a.score > b.score; });
        if (best.size() > 12) best.resize(12);
    };
    // timings nearest to the nominal start (0.5 s) first
    std::vector<int> order((size_t)startCount);
    for (int i = 0; i < startCount; ++i) order[(size_t)i] = i;
    std::stable_sort(order.begin(),order.end(),[&](int a,int b)
    {
        return std::fabs(startLow+a*startStep-0.5) < std::fabs(startLow+b*startStep-0.5);
    });
    std::vector<double> grid((size_t)syncCount*(size_t)fCount);
    const int midBins = (int)std::ceil(50.0/fStep);
    for (size_t oi = 0; oi < order.size(); ++oi)
    {
        if ((cancel && cancel()) || elapsedMs() > budgetMs*0.85) break;
        const int ti = order[oi];
        const double start = startLow+ti*startStep;
        // cpuTiming(): normalized energy of every sync tone at every frequency
        for (int b = 0; b < g.blockCount; ++b)
        {
            for (int k = 0; k < g.blockLength; ++k)
            {
                const int s = b*g.blockLength+k;
                const int first = (int)std::lround((start+(g.positions[b]+k)*g.symbolSec)*rate);
                for (int fi = 0; fi < fCount; ++fi)
                {
                    double value = -1e9;
                    if (first >= 0 && (size_t)(first+symbolN) <= bb.size())
                    {
                        const double omega = -kTwoPi*(fLow+fi*fStep+g.patterns[b][k]*g.spacing-mixHz)/rate;
                        const cplx step(std::cos(omega),std::sin(omega));
                        cplx osc(1.0,0.0), sum(0.0,0.0);
                        double power = 0.0;
                        for (int j = 0; j < symbolN; ++j)
                        {
                            const cplx v = bb[(size_t)(first+j)];
                            sum += v*osc;
                            power += std::norm(v);
                            osc *= step;
                        }
                        value = std::log1p(std::norm(sum)/(power+1e-18));
                    }
                    grid[(size_t)s*(size_t)fCount+(size_t)fi] = value;
                }
            }
        }
        auto symbolScore = [&](int b,int k,double frequency) -> double
        {
            const double bin = (frequency-fLow)/fStep;
            const int i = (int)std::floor(bin);
            if (i < 0 || i+1 >= fCount) return -1e9;
            const double fr = bin-i;
            const size_t row = (size_t)(b*g.blockLength+k)*(size_t)fCount;
            return grid[row+(size_t)i]*(1.0-fr)+grid[row+(size_t)i+1]*fr;
        };
        for (int fi = 0; fi <= midBins; ++fi)
        {
            const double midHz = marker-25.0+fi*50.0/midBins;
            double zeroScore = 0.0;
            for (int b = 0; b < g.blockCount; ++b)
                for (int k = 0; k < g.blockLength; ++k) zeroScore += symbolScore(b,k,midHz);
            zeroScore /= (double)syncCount;
            for (int di = -slopeSteps; di <= slopeSteps; ++di)
            {
                const double slope = di*maxRate/slopeSteps;
                if (std::fabs(slope)*g.duration < g.spacing*0.35) continue;// no real slope: the normal decoder sees it
                double score = 0.0, weakest = 1e9;
                for (int b = 0; b < g.blockCount; ++b)
                {
                    double value = 0.0;
                    for (int k = 0; k < g.blockLength; ++k)
                    {
                        const double t = (g.positions[b]+k+0.5)*g.symbolSec-g.duration*0.5;
                        value += symbolScore(b,k,midHz+slope*t);
                    }
                    value /= (double)g.blockLength;
                    score += value;
                    weakest = std::min(weakest,value);
                }
                score /= (double)g.blockCount;
                if (score < (ft4 ? 1.0 : 1.15) || weakest < 0.80 || score < zeroScore+0.04) continue;
                Hypothesis h = {start,midHz,slope,score};
                retain(h);
            }
        }
    }
    return best;
}

/* ---------------- phase correction ---------------- */
/* Analytic copy of x (FFT once, reused for every hypothesis). */
inline void Analytic(const double *x,int n,std::vector<cplx> &a)
{
    size_t nfft = 1;
    while (nfft < (size_t)n) nfft <<= 1;
    a.assign(nfft,cplx(0.0,0.0));
    for (int i = 0; i < n; ++i) a[(size_t)i] = x[i];
    Fft(a,false);
    for (size_t i = 1; i < nfft/2; ++i) a[i] *= 2.0;
    for (size_t i = nfft/2+1; i < nfft; ++i) a[i] = cplx(0.0,0.0);
    Fft(a,true);
}
/* out = real( analytic * exp(-j*pi*slope*t^2) ), t from the middle of the
 * transmission: a linear slope becomes a constant frequency. */
inline void CorrectPhase(const std::vector<cplx> &a,int n,const Hypothesis &h,bool ft4,double *out)
{
    const ModeGeometry g = Geometry(ft4);
    const double ref = h.start+g.duration*0.5;
    for (int i = 0; i < n; ++i)
    {
        const double t = i/12000.0-ref;
        const double ph = -0.5*kTwoPi*h.slope*t*t;
        out[i] = (a[(size_t)i]*cplx(std::cos(ph),std::sin(ph))).real();
    }
}
}
#endif
