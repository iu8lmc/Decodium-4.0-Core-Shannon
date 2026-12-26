// Compile this file against each version of ft2link_core for a paired report.
// The shorter ACK is used on every intermediate and high-rate transfer.
#include "lib/ft2link/FT2LinkAck.hpp"
#include "lib/ft2link/FT2LinkWeakAudio.hpp"
#include <algorithm>
#include <cmath>
#include <complex>
#include <iomanip>
#include <iostream>
#include <random>
#include <vector>

using namespace decodium::ft2link;

int main()
{
    constexpr double pi = 3.14159265358979323846;
    constexpr int level = 0;
    constexpr int phases = 10; // 12 kHz PCM -> 1200 Hz complex envelope
    constexpr int trials = 4;
    constexpr int samples = phases * trials;
    constexpr std::size_t preRoll = 1500;
    std::mt19937 rng(48152);
    std::normal_distribution<double> gauss;
    int failures = 0;
    std::cout << "snr_db,offset_hz,detected,total,mean_db,mae_db,max_error_db,at_least_27_db\n"
              << std::fixed << std::setprecision(3);
    for (double snr : {8., 16., 22., 25., 30.}) {
        for (double offset : {0., -1.372, 2.891}) {
            double sum = 0., absolute = 0., worst = 0.;
            int detected = 0, top = 0;
            for (int trial = 0; trial < trials; ++trial) {
                Fec64Payload key{};
                for (auto& x : key) x = static_cast<std::uint8_t>(rng());
                auto wave = weakEnvelopeToAudio(acknowledgementWave(key, level), 12000);
                double power = 0.;
                for (auto& x : wave) {
                    x *= 0.4f;
                    power += x * x;
                }
                // SNR is relative to noise in 2500 Hz, calibrated over the
                // active ACK only. Preroll and tail are excluded.
                double sigma = std::sqrt(power / wave.size() * 6000. / 2500.
                                         * std::pow(10., -snr / 10.));
                for (int phase = 0; phase < phases; ++phase) {
                    std::vector<float> audio(wave.size() + 2 * preRoll);
                    for (auto& x : audio) x = static_cast<float>(sigma * gauss(rng));
                    for (std::size_t i = 0; i < wave.size(); ++i)
                        audio[preRoll + phase + i] += wave[i];
                    for (auto& x : audio)
                        x = std::round(std::max(-1.f, std::min(x, 32767.f/32768.f)) * 32768.f) / 32768.f;
                    auto base = weakAudioBaseband(audio);
                    // Offset the complex receiver oscillator after PCM filtering,
                    // independently of the decimation phase being measured.
                    for (std::size_t i = 0; i < base.size(); ++i)
                        base[i] *= std::polar(1., 2 * pi * offset * i / 1200.);
                    AckDetection result{};
                    if (!acknowledgementDetect(base, 300, key, level, 700., &result)
                        || !std::isfinite(result.snrDb)) continue;
                    ++detected;
                    sum += result.snrDb;
                    double error = std::abs(result.snrDb - snr);
                    absolute += error;
                    worst = std::max(worst, error);
                    top += result.snrDb >= 27.;
                }
            }
            double divisor = std::max(1, detected);
            std::cout << snr << ',' << offset << ',' << detected << ',' << samples << ','
                      << sum/divisor << ',' << absolute/divisor << ',' << worst << ','
                      << top << std::endl;
            if (detected != samples || absolute/divisor > 1.5 || worst > 3.
                || (snr == 30. && top != samples) || (snr <= 22. && top != 0))
                ++failures;
        }
    }
    return failures != 0;
}
