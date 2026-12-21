// Offline spectral check of native FT2-Link bursts. Link with ft2link_core
// and double-precision FFTW3. Run burst_bandwidth [trials] [48000|12000].
// The amplitudes are taken before the sound device and RF chain.
#include "lib/ft2link/FT2LinkBurstAudio.hpp"
#include <fftw3.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace decodium::ft2link;
constexpr double carrier = 1500.;

struct Spectrum {
    double obw, narrow, wide;
};

Spectrum measure(std::vector<float> const& raw, int rate) {
    auto const pcm = prepareBurstAudioForTx(raw, rate);
    // Include the silent guards and do not taper the burst. Pad to multiples
    // of four seconds for a bin spacing of at most 0.25 Hz.
    int const block = 4 * rate;
    int const n = int((pcm.size() + block - 1) / block) * block;
    std::vector<double> x(n);
    double energy = 0.;
    for (std::size_t k = 0; k < pcm.size(); ++k) {
        if (!(std::abs(pcm[k]) <= 1.f)) throw std::runtime_error("invalid PCM");
        x[k] = std::round(pcm[k] * 32767.f) / 32767.;
        energy += x[k] * x[k];
    }

    std::unique_ptr<fftw_complex, decltype(&fftw_free)> bins(
        fftw_alloc_complex(n/2 + 1), fftw_free);
    if (!bins) throw std::bad_alloc();
    auto plan = fftw_plan_dft_r2c_1d(n, x.data(), bins.get(), FFTW_ESTIMATE);
    if (!plan) throw std::runtime_error("failed to initialise FFTW");
    fftw_execute(plan);
    fftw_destroy_plan(plan);

    // One-sided power, including DC and Nyquist once. Store a cumulative
    // integral at bin boundaries, then interpolate within boundary bins.
    double const df = double(rate) / n;
    std::vector<double> cdf(n/2 + 2);
    for (int k = 0; k <= n/2; ++k) {
        auto const& z = bins.get()[k];
        cdf[k+1] = cdf[k] + (z[0]*z[0] + z[1]*z[1]) * (k == 0 || k == n/2 ? 1 : 2);
    }
    double const total = cdf.back();
    if (!(energy > 0. && std::abs(total/(n*energy) - 1.) < 1e-8))
        throw std::runtime_error("spectral and PCM energy differ");
    auto quantile = [&](double q) {
        double const target = q*total;
        auto const k = std::lower_bound(cdf.begin(), cdf.end(), target) - cdf.begin() - 1;
        return df * (k - .5 + (target - cdf[k]) / (cdf[k+1] - cdf[k]));
    };
    auto below = [&](double hz) {
        double const index = hz/df + .5;
        auto const k = std::size_t(index);
        return cdf[k] + (index - k) * (cdf[k+1] - cdf[k]);
    };
    auto percent = [&](double width) {
        return 100. * (below(carrier + width/2.) - below(carrier - width/2.)) / total;
    };
    return {quantile(.995) - quantile(.005), percent(500.), percent(2300.)};
}

struct Summary {
    int count = 0;
    Spectrum sum{}, min{std::numeric_limits<double>::max(), 100., 100.}, max{};
    void add(Spectrum s) {
        ++count;
        sum.obw += s.obw;
        sum.narrow += s.narrow;
        sum.wide += s.wide;
        min.obw = std::min(min.obw, s.obw);
        min.narrow = std::min(min.narrow, s.narrow);
        min.wide = std::min(min.wide, s.wide);
        max.obw = std::max(max.obw, s.obw);
        max.narrow = std::max(max.narrow, s.narrow);
        max.wide = std::max(max.wide, s.wide);
    }
    void report(char const* name) const {
        std::printf("%s n=%d OBW99_Hz=%.2f [%.2f,%.2f] P500_pct=%.7f [%.7f,%.7f] "
                    "P2300_pct=%.7f [%.7f,%.7f]\n",
                    name, count, sum.obw/count, min.obw, max.obw,
                    sum.narrow/count, min.narrow, max.narrow,
                    sum.wide/count, min.wide, max.wide);
    }
};
} // namespace

int main(int argc, char** argv) {
    int const trials = argc > 1 ? std::stoi(argv[1]) : 24;
    int const rate = argc > 2 ? std::stoi(argv[2]) : 48000;
    if (trials <= 0 || trials > 65535 || (rate != 48000 && rate != 12000)) return 2;
    std::mt19937 rng(946193);
    BurstId src{}, dst{};
    if (!burstStationPair("K1ABC", "G3XYZ", &src, &dst)) return 1;
    Summary open, ack, narrow, wide, qam1024;
    std::printf("sample_rate=%d centre_Hz=1500 pcm_bits=16 seed=946193\n", rate);
    for (int trial = 0; trial < trials; ++trial) {
        // Exercise all three fast FEC lengths and grouped file transfers.
        constexpr std::array<int,4> lengths{200, 980, 4096, 64000};
        std::vector<std::uint8_t> data(lengths[trial % lengths.size()]);
        for (auto& b : data) b = static_cast<std::uint8_t>(rng());
        auto const session = static_cast<std::uint16_t>(rng());
        std::vector<Fec64Payload> confirmations;
        for (int mode : {13, 15, 16}) {
            bool const isWide = mode >= 14;
            BurstSender sender(session, src, dst, data, isWide, 5, trial, mode == 16);
            BurstReceiver receiver(src, dst, session);
            BurstAttempt a{};
            if (!sender.prepare(&a) || !a.opening || a.mode != 5) return 1;
            auto reply = receiver.accept(a.weakPacket);
            if (!reply.accepted || reply.ackLevel != 0 || !sender.confirm(reply.token, 35.)) return 1;
            if (!isWide) {
                open.add(measure(burstAttemptAudio(a, rate), rate));
                ack.add(measure(burstReplyAudio(reply, reply.ackLevel, rate), rate));
            }
            if (!sender.prepare(&a) || a.opening || a.mode != mode) return 1;
            reply = receiver.acceptSegments(a.segments, isWide);
            if (!reply.accepted || reply.ackLevel != 0 || !sender.confirm(reply.token, 35.)) return 1;
            auto const spectrum = measure(burstAttemptAudio(a, rate), rate);
            (mode == 16 ? qam1024 : isWide ? wide : narrow).add(spectrum);
            // All paths share the opening. Count identical data ACKs once.
            if (std::find(confirmations.begin(), confirmations.end(), reply.token) == confirmations.end()) {
                ack.add(measure(burstReplyAudio(reply, reply.ackLevel, rate), rate));
                confirmations.push_back(reply.token);
            }
            std::printf("trial=%d mode=%d bytes=%zu frames=%zu OBW99_Hz=%.2f "
                        "P500_pct=%.7f P2300_pct=%.7f\n", trial, a.mode, a.bytes, a.segments.size(),
                        spectrum.obw, spectrum.narrow, spectrum.wide);
        }
    }
    open.report("open_5");
    ack.report("ack_0");
    narrow.report("mode_13");
    wide.report("mode_15");
    qam1024.report("mode_16");
    return open.min.narrow >= 99. && ack.min.narrow >= 99. && narrow.min.narrow >= 99.
        && wide.min.wide >= 99. && qam1024.min.wide >= 99. ? 0 : 1;
}
