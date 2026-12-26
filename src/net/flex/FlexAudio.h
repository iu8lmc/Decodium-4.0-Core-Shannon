// FlexRadio nativo: l'audio fra i 24 kHz della radio e i 12 kHz di Decodium.
//
// L'audio DAX di un FlexRadio sta a 24 kHz (float stereo, o int16 mono nella
// banda ridotta); il decodificatore e la forma d'onda di Decodium stanno a
// 12 kHz. Uno su due, con un passa-basso davanti, porta giu'; uno zero fra due
// campioni e lo stesso passa-basso, col guadagno raddoppiato, porta su.
//
// Il filtro: seno cardinale finestrato (Kaiser, beta 8), 63 prese, taglio a
// 5,6 kHz. FT8, FT4 e FT2 stanno sotto i 4 kHz; quello che sta sopra i 6,4 kHz
// ricadrebbe nella banda utile a 12 kHz e il filtro lo attenua di oltre 70 dB.
#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace decodium::flex {

class HalfBandFir {
public:
    static constexpr int kTaps = 63;

    static const std::array<float, kTaps>& coefficients()
    {
        static const std::array<float, kTaps> taps = [] {
            std::array<float, kTaps> h {};
            constexpr double kPi = 3.14159265358979323846;
            constexpr double kCutoff = 5600.0 / 24000.0;   // cicli per campione a 24 kHz
            constexpr double kBeta = 8.0;
            const auto besselI0 = [](double x) {
                double sum = 1.0, term = 1.0;
                for (int k = 1; k < 40; ++k) {
                    term *= (x / (2.0 * k)) * (x / (2.0 * k));
                    sum += term;
                }
                return sum;
            };
            const double i0Beta = besselI0(kBeta);
            double total = 0.0;
            const int mid = kTaps / 2;
            for (int n = 0; n < kTaps; ++n) {
                const int m = n - mid;
                const double sinc = m == 0 ? 2.0 * kCutoff
                                           : std::sin(2.0 * kPi * kCutoff * m) / (kPi * m);
                const double r = static_cast<double>(m) / mid;
                const double window = besselI0(kBeta * std::sqrt(std::max(0.0, 1.0 - r * r))) / i0Beta;
                h[static_cast<size_t>(n)] = static_cast<float>(sinc * window);
                total += sinc * window;
            }
            for (float& v : h)
                v = static_cast<float>(v / total);   // guadagno 1 in continua
            return h;
        }();
        return taps;
    }
};

// 24 kHz -> 12 kHz, con memoria fra un blocco e l'altro.
class Decimator2 {
public:
    void reset()
    {
        m_history.assign(HalfBandFir::kTaps - 1, 0.0f);
        m_phase = 0;
    }

    // Aggiunge a `out` i campioni a 12 kHz di questo blocco.
    void process(const float* in, size_t count, std::vector<float>& out)
    {
        if (m_history.size() != HalfBandFir::kTaps - 1)
            reset();
        const auto& h = HalfBandFir::coefficients();
        m_buffer.resize(m_history.size() + count);
        std::copy(m_history.begin(), m_history.end(), m_buffer.begin());
        std::copy(in, in + count, m_buffer.begin() + static_cast<std::ptrdiff_t>(m_history.size()));
        const size_t taps = HalfBandFir::kTaps;
        for (size_t i = m_phase; i + taps <= m_buffer.size(); i += 2) {
            float acc = 0.0f;
            for (size_t k = 0; k < taps; ++k)
                acc += h[k] * m_buffer[i + k];
            out.push_back(acc);
            m_phase = i + 2;
        }
        // Il prossimo blocco riparte dagli ultimi kTaps-1 campioni.
        const size_t keepFrom = m_buffer.size() - (taps - 1);
        m_phase = m_phase >= keepFrom ? m_phase - keepFrom : 0;
        m_history.assign(m_buffer.begin() + static_cast<std::ptrdiff_t>(keepFrom), m_buffer.end());
    }

private:
    std::vector<float> m_history;
    std::vector<float> m_buffer;
    size_t m_phase {0};
};

// 12 kHz -> 24 kHz.
class Interpolator2 {
public:
    void reset() { m_history.assign(HalfBandFir::kTaps / 2, 0.0f); }

    void process(const float* in, size_t count, std::vector<float>& out)
    {
        constexpr size_t kHistory = HalfBandFir::kTaps / 2;
        if (m_history.size() != kHistory)
            reset();
        const auto& h = HalfBandFir::coefficients();
        m_buffer.resize(kHistory + count);
        std::copy(m_history.begin(), m_history.end(), m_buffer.begin());
        std::copy(in, in + count, m_buffer.begin() + static_cast<std::ptrdiff_t>(kHistory));
        // Fra due campioni d'ingresso ce ne sono due d'uscita: le prese pari
        // vanno a uno, le dispari all'altro (il filtro a zeri inseriti, senza
        // moltiplicare gli zeri).
        for (size_t n = 0; n < count; ++n) {
            const size_t newest = kHistory + n;   // indice dell'ingresso piu' recente
            for (int phase = 0; phase < 2; ++phase) {
                float acc = 0.0f;
                for (int k = phase; k < HalfBandFir::kTaps; k += 2) {
                    const size_t back = static_cast<size_t>(k / 2);
                    if (back > newest)
                        break;
                    acc += h[static_cast<size_t>(k)] * m_buffer[newest - back];
                }
                out.push_back(2.0f * acc);
            }
        }
        m_history.assign(m_buffer.end() - static_cast<std::ptrdiff_t>(kHistory), m_buffer.end());
    }

private:
    std::vector<float> m_history;
    std::vector<float> m_buffer;
};

} // namespace decodium::flex
