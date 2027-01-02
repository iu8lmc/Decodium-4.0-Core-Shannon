// Build the saved detector and this candidate with the same compiler flags.
// clang++ -O3 -std=c++17 -I. -DacknowledgementDetect=referenceDetect -DacknowledgementWave=referenceWave -c /path/to/old/FT2LinkAck.cpp -o /tmp/ref-ack.o
// clang++ -O3 -std=c++17 -I. tools/ft2link_weak_lab/ack_detector_ab.cpp lib/ft2link/FT2LinkAck.cpp /tmp/ref-ack.o -o /tmp/ack-ab
// /tmp/ack-ab 20
// Add --strict-snr when comparing builds with the same SNR estimator.
#include "lib/ft2link/FT2LinkAck.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <random>
#include <string_view>

namespace decodium { namespace ft2link {
bool referenceDetect(std::vector<std::complex<double>> const&, std::size_t,
                     Fec64Payload const&, int, double, AckDetection*);
std::vector<double> referenceWave(Fec64Payload const&, int);
}}

using namespace decodium::ft2link;

int main(int argc, char** argv)
{
    constexpr double pi = 3.14159265358979323846;
    std::mt19937 rng(48152);
    std::normal_distribution<double> gauss;
    int const trials = argc > 1 ? std::max(1, std::atoi(argv[1])) : 16;
    bool const strictSnr = argc > 2 && std::string_view(argv[2]) == "--strict-snr";
    double const snrs[]{-11,-14,-17,-20,-22,-24};
    double totalA = 0, totalB = 0;
    int matched = 0, negative = 0, falsePositive = 0, detected = 0;
    std::cout << "level,scans,matched,detected,negatives,false_positive,ms_A,ms_B,speedup\n"
              << std::fixed << std::setprecision(3);
    for (int level = 0; level < 6; ++level) {
        double msA = 0, msB = 0;
        int hits = 0, bad = 0, scans = 0;
        for (int t = 0; t < trials; ++t) {
            Fec64Payload token{};
            for (auto& x : token) x = static_cast<std::uint8_t>(rng());
            auto other = token;
            other[(level + t) % token.size()] ^= 1;
            auto wave = referenceWave(token, level);
            if (wave != acknowledgementWave(token, level)) return 1;
            std::size_t const limit = t % 4 == 2 ? 120 : 1200;
            std::size_t const start = t % 4 == 0 ? 0 : t % 4 == 1 ? limit : rng() % limit;
            double const hz = t % 4 == 0 ? -3.5 : t % 4 == 1 ? 3.5 : (rng() % 7001) * .001 - 3.5;
            double const snr = snrs[level] + (t % 4 == 2 ? -4. : t % 4 == 3 ? 28. : 0.);
            double const sigma = std::sqrt(1200./(2*2500.)*std::pow(10.,-snr/10.));
            double const bandwidth = t % 3 == 0 ? 1200. : 700.;
            std::vector<std::complex<double>> noise(wave.size()+limit);
            for (auto& v : noise) v = sigma * std::complex<double>{gauss(rng),gauss(rng)};
            auto signal = noise, tone = noise, unrelated = noise;
            auto wrong = referenceWave(other, level);
            for (std::size_t i = 0; i < wave.size(); ++i) {
                auto phase = std::polar(1.,.75+2*pi*hz*i/1200.);
                signal[start+i] += std::sqrt(5.)*wave[i]*phase;
                unrelated[start+i] += 100.*wrong[i]*phase;
            }
            for (std::size_t i = 0; i < noise.size(); ++i)
                tone[i] += std::polar(100.,2*pi*23.*i/1200.);
            auto compare = [&](auto const& x, auto const& expected, bool positive) {
                auto timed = [&](auto detector, double& ms, AckDetection& d) {
                    auto then = std::chrono::steady_clock::now();
                    bool ok = detector(x, limit, expected, level, bandwidth, &d);
                    ms += std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - then).count();
                    return ok;
                };
                AckDetection a{}, b{};
                bool okA, okB;
                if (scans % 2) {
                    okA = timed(referenceDetect, msA, a);
                    okB = timed(acknowledgementDetect, msB, b);
                } else {
                    okB = timed(acknowledgementDetect, msB, b);
                    okA = timed(referenceDetect, msA, a);
                }
                if (okA != okB || a.start != b.start || a.frequencyHz != b.frequencyHz
                    || a.score != b.score || !std::isfinite(b.snrDb)
                    || (strictSnr && a.snrDb != b.snrDb)) {
                    std::cerr << "Mismatch at level " << level << ", trial " << t
                              << ", scan " << scans << '\n';
                    std::exit(2);
                }
                if (positive) hits += okB;
                else bad += okB;
                ++scans;
            };
            compare(signal, token, true);
            compare(signal, other, false);
            compare(noise, token, false);
            compare(unrelated, token, false);
            compare(tone, token, false);
        }
        std::cout << level << ',' << scans << ',' << scans << ',' << hits << ','
                  << 4*trials << ',' << bad << ',' << msA/scans << ',' << msB/scans
                  << ',' << msA/msB << std::endl;
        totalA += msA;
        totalB += msB;
        matched += scans;
        detected += hits;
        negative += 4*trials;
        falsePositive += bad;
    }
    std::cout << "all," << matched << ',' << matched << ',' << detected << ','
              << negative << ',' << falsePositive << ',' << totalA/matched << ','
              << totalB/matched << ',' << totalA/totalB << '\n';
}
