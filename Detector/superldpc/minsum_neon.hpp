// minsum_neon.hpp — stadio min-sum vettorizzato ARM NEON.
//
// Mantiene la stessa semantica bit-per-bit di MinSumV2 e del backend AVX2,
// elaborando otto LLR int16 per registro NEON da 128 bit. AArch64 rende
// Advanced SIMD parte dell'architettura, ma il dispatcher verifica comunque
// la capacita' runtime del sistema prima di entrare nella translation unit.
#pragma once

#include "decoder.hpp"

#if defined(_MSC_VER) && defined(_M_ARM64)
#  include <arm64_neon.h>
#else
#  include <arm_neon.h>
#endif

class MinSumV3 {
public:
    static constexpr int LLR_FIX = 8;
    static constexpr int LLR_MAX = 2047;
    static constexpr int LANES = 8;

    MinSumV3(const Code& code, int batch, int max_iter)
        : c_(code), B_(batch), G_(batch / LANES), max_iter_(max_iter),
          L_((size_t)code.N * batch), Lout_((size_t)code.N * batch),
          R_((size_t)code.edges() * batch), done_(batch),
          gactive_(batch / LANES), unsat_(batch), saved_unsat_(batch)
    {
        if (batch % LANES)
            throw std::runtime_error("MinSumV3 NEON: batch deve essere multiplo di 8");
    }

    // Vedi minsum_avx2.hpp: stessa semantica, stesso risultato bit per bit.
    // vqdmulhq_s16(m, W/2) = (2*m*(W/2)) >> 16 = (m*W) >> 16 per W pari.
    void set_alpha(unsigned w) { alpha_h_ = (int16_t)((w & ~1u) >> 1); }
    unsigned alpha() const { return (unsigned)alpha_h_ << 1; }

    int batch() const { return B_; }
    int N() const { return c_.N; }
    const int16_t* posterior(int b) const { return &Lout_[(size_t)b * c_.N]; }
    int unsat(int b) const { return unsat_[b]; }

    // `occupate`: quante corsie portano lavoro vero, -1 per tutte. Vedi la
    // nota in minsum_avx2.hpp: i gruppi sono indipendenti, saltare quelli
    // vuoti non cambia il risultato delle corsie vere. Qui i gruppi sono da 8.
    void enable_history(int window) {
        if ((window == 4 || window == 8) && max_iter_ >= window) {
            history_window_ = window;
            history_.resize(L_.size());
        }
    }
    const int16_t* history(int b) const {
        return history_window_ ? history_.data() + b : nullptr;
    }
    void set_offset(int beta) { offset_ = beta; }
    void enable_damping() { flips_.resize(R_.size()); }

    void decode(const float* llr, uint8_t* out_bits, int* out_iters, uint8_t* out_ok,
                int occupate = -1, unsigned lateAlpha = 0)
    {
        const int N = c_.N, B = B_;
        const int gusati = (occupate < 0 || occupate >= B)
                               ? G_
                               : std::max(1, (occupate + LANES - 1) / LANES);
        const int busati = gusati * LANES;
        const int active = occupate < 0 ? B : std::min(occupate, B);
        for (int v = 0; v < N; ++v) {
            int16_t* Lv = &L_[(size_t)v * B];
            for (int b = 0; b < active; ++b) {
                float x = llr[(size_t)b * N + v] * LLR_FIX;
                x = std::max(-(float)LLR_MAX, std::min((float)LLR_MAX, x));
                Lv[b] = (int16_t)std::lrint(x);
            }
            // Padding has no output. Avoid copying and quantizing dummy words.
            std::fill(Lv + active, Lv + busati, int16_t{0});
        }
        std::fill(R_.begin(), R_.end(), (int16_t)0);
        std::fill(done_.begin(), done_.end(), (uint8_t)0);
        std::fill(gactive_.begin(), gactive_.end(), (uint8_t)1);
        for (int b = 0; b < B; ++b) {
            out_iters[b] = max_iter_;
            out_ok[b] = 0;
        }

        if (!flips_.empty()) std::fill(flips_.begin(), flips_.end(), int16_t{0});
        if (offset_) iterate<false, true>(out_bits, out_iters, out_ok, active, 1, max_iter_, lateAlpha);
        else if (flips_.empty()) iterate<false, false>(out_bits, out_iters, out_ok, active, 1, max_iter_, lateAlpha);
        else iterate<true, false>(out_bits, out_iters, out_ok, active, 1, max_iter_, lateAlpha);
    }

    // Continue the preceding batch without re-quantizing L or clearing R.
    // Ineligible lanes must never affect the stopping rule or the output.
    void resume(uint8_t* bits, int* iters, uint8_t* ok, int active, int extra, unsigned weight,
                const uint8_t* eligible) {
        std::fill(gactive_.begin(), gactive_.end(), uint8_t{0});
        for (int b = 0; b < active; ++b) {
            if (eligible[b]) gactive_[b / LANES] = 1;
            else done_[b] = 1;
        }
        const unsigned saved = alpha();
        // Syndrome stores cover every SIMD lane, even frozen ones.
        std::copy_n(unsat_.begin(), active, saved_unsat_.begin());
        set_alpha(weight);
        if (offset_) iterate<false, true>(bits, iters, ok, active, max_iter_ + 1, max_iter_ + extra, 0);
        else if (flips_.empty()) iterate<false, false>(bits, iters, ok, active, max_iter_ + 1, max_iter_ + extra, 0);
        else iterate<true, false>(bits, iters, ok, active, max_iter_ + 1, max_iter_ + extra, 0);
        set_alpha(saved);
        for (int b = 0; b < active; ++b)
            if (!eligible[b]) unsat_[b] = saved_unsat_[b];
    }

private:
    template <bool Damp, bool Offset>
    void iterate(uint8_t* out_bits, int* out_iters, uint8_t* out_ok,
                 int active, int first, int last, unsigned lateAlpha) {
        const int N = c_.N, M = c_.M, B = B_;
        const int gusati = (active + LANES - 1) / LANES;
        int groupsLeft = first == 1 ? gusati : std::count(gactive_.begin(), gactive_.begin() + gusati, uint8_t{1});
        const unsigned initialAlpha = alpha();
        for (int iteration = first; iteration <= last && groupsLeft > 0; ++iteration) {
            if (lateAlpha && iteration == 5) set_alpha(lateAlpha);
            if (lateAlpha && iteration == 9) set_alpha(initialAlpha);
            for (int group = 0; group < gusati; ++group) {
                if (!gactive_[group]) continue;
                const int firstLane = group * LANES;
                for (int checkIndex = 0; checkIndex < M; ++checkIndex) {
                    const int edge0 = c_.row_ptr[checkIndex];
                    const int degree = c_.row_ptr[checkIndex + 1] - edge0;
                    const int* columns = &c_.col_idx[edge0];
                    if (degree == 6)
                        check<6, Damp, Offset>(columns, edge0, firstLane);
                    else if (degree == 7)
                        check<7, Damp, Offset>(columns, edge0, firstLane);
                    else
                        checkGeneric<Damp, Offset>(columns, edge0, firstLane, degree);
                }
                // Only unconverged lanes consume this sum. Overwrite on
                // the first sample of every window. 8 * 2047 fits int16.
                if (history_window_ && first == 1 && iteration > last - history_window_) {
                    const bool reset = iteration == last - history_window_ + 1;
                    for (int v = 0; v < N; ++v) {
                        const size_t j = (size_t)v * B + firstLane;
                        const auto x = load(&L_[j]);
                        store(&history_[j], reset ? x : vaddq_s16(load(&history_[j]), x));
                    }
                }

                int16x8_t bad = vdupq_n_s16(0);
                int16x8_t badCount = vdupq_n_s16(0);
                for (int checkIndex = 0; checkIndex < M; ++checkIndex) {
                    int16x8_t parity = vdupq_n_s16(0);
                    for (int edge = c_.row_ptr[checkIndex];
                         edge < c_.row_ptr[checkIndex + 1]; ++edge) {
                        parity = veorq_s16(
                            parity,
                            signMask(load(&L_[(size_t)c_.col_idx[edge] * B + firstLane])));
                    }
                    bad = vorrq_s16(bad, parity);
                    badCount = vsubq_s16(badCount, parity);
                }
                store(&unsat_[firstLane], badCount);

                int16_t badLanes[LANES];
                store(badLanes, bad);
                bool allDone = true;
                for (int lane = 0; lane < LANES; ++lane) {
                    const int word = firstLane + lane;
                    if (word >= active) break;
                    if (done_[word]) {
                        unsat_[word] = 0;
                        continue;
                    }
                    if (badLanes[lane] == 0) {
                        done_[word] = 1;
                        out_ok[word] = 1;
                        out_iters[word] = iteration;
                        snapshot(word);
                    } else {
                        allDone = false;
                    }
                }
                if (allDone) {
                    gactive_[group] = 0;
                    --groupsLeft;
                }
            }
        }

        set_alpha(initialAlpha);
        for (int word = 0; word < active; ++word) {
            if (!done_[word]) snapshot(word);
            const int16_t* posteriorValues = posterior(word);
            for (int variable = 0; variable < N; ++variable)
                out_bits[(size_t)word * N + variable] = posteriorValues[variable] < 0;
        }
    }

private:
    static inline int16x8_t load(const int16_t* values) { return vld1q_s16(values); }
    static inline void store(int16_t* values, int16x8_t vector) { vst1q_s16(values, vector); }
    static inline int16x8_t signMask(int16x8_t value) { return vshrq_n_s16(value, 15); }

    // Two consecutive nonzero sign reversals halve the outgoing
    // magnitude (rounded toward zero). A zero breaks the streak.
    inline int16x8_t damp(int16x8_t r, size_t i) {
        const auto old = load(&R_[i]);
        const auto zero = vdupq_n_s16(0);
        const auto opposite = veorq_s16(signMask(old), signMask(r));
        const auto flip = vbicq_s16(opposite, vreinterpretq_s16_u16(
            vorrq_u16(vceqq_s16(old, zero), vceqq_s16(r, zero))));
        const auto repeat = vandq_s16(flip, load(&flips_[i]));
        store(&flips_[i], flip);
        const auto half = vshrq_n_s16(vsubq_s16(r, signMask(r)), 1);
        return vbslq_s16(vreinterpretq_u16_s16(repeat), half, r);
    }

    template <int Degree, bool Damp, bool Offset>
    inline void check(const int* columns, int edge0, int firstLane)
    {
        const int16x8_t maximum = vdupq_n_s16(LLR_MAX);
        const int16x8_t minimum = vdupq_n_s16(-LLR_MAX);
        int16x8_t extrinsic[Degree];
        int16x8_t min1 = vdupq_n_s16(LLR_MAX + 1);
        int16x8_t min2 = min1;
        int16x8_t minIndex = vdupq_n_s16(-1);
        int16x8_t signs = vdupq_n_s16(0);

        for (int edge = 0; edge < Degree; ++edge) {
            int16x8_t value = vsubq_s16(
                load(&L_[(size_t)columns[edge] * B_ + firstLane]),
                load(&R_[(size_t)(edge0 + edge) * B_ + firstLane]));
            value = vmaxq_s16(vminq_s16(value, maximum), minimum);
            extrinsic[edge] = value;

            int16x8_t magnitude = vabsq_s16(value);
            uint16x8_t lessThanMin1 = vcltq_s16(magnitude, min1);
            min2 = vbslq_s16(lessThanMin1, min1, vminq_s16(min2, magnitude));
            min1 = vminq_s16(min1, magnitude);
            minIndex = vbslq_s16(lessThanMin1,
                                  vdupq_n_s16((int16_t)edge), minIndex);
            signs = veorq_s16(signs, signMask(value));
        }

        int16x8_t normalisedMin1 = vqdmulhq_n_s16(min1, alpha_h_);
        int16x8_t normalisedMin2 = vqdmulhq_n_s16(min2, alpha_h_);
        // Hybrid normalized/offset Min-Sum. The second minimum measures
        // support beyond the weakest edge. Fade beta by one tick per LLR.
        if constexpr (Offset) {
            const auto beta = vmaxq_s16(vdupq_n_s16(0),
                vsubq_s16(vdupq_n_s16(offset_), vshrq_n_s16(min2, 3)));
            normalisedMin1 = vmaxq_s16(vdupq_n_s16(0), vsubq_s16(normalisedMin1, beta));
            normalisedMin2 = vmaxq_s16(vdupq_n_s16(0), vsubq_s16(normalisedMin2, beta));
        }
        for (int edge = 0; edge < Degree; ++edge) {
            uint16x8_t isMinimum = vceqq_s16(minIndex, vdupq_n_s16((int16_t)edge));
            int16x8_t magnitude = vbslq_s16(isMinimum, normalisedMin2, normalisedMin1);
            int16x8_t sign = veorq_s16(signs, signMask(extrinsic[edge]));
            int16x8_t response = vsubq_s16(veorq_s16(magnitude, sign), sign);
            if constexpr (Damp) response = damp(response, (size_t)(edge0 + edge) * B_ + firstLane);
            store(&R_[(size_t)(edge0 + edge) * B_ + firstLane], response);
            int16x8_t posteriorValue = vaddq_s16(extrinsic[edge], response);
            posteriorValue = vmaxq_s16(vminq_s16(posteriorValue, maximum), minimum);
            store(&L_[(size_t)columns[edge] * B_ + firstLane], posteriorValue);
        }
    }

    template <bool Damp, bool Offset>
    inline void checkGeneric(const int* columns, int edge0, int firstLane, int degree)
    {
        const int16x8_t maximum = vdupq_n_s16(LLR_MAX);
        const int16x8_t minimum = vdupq_n_s16(-LLR_MAX);
        int16x8_t extrinsic[32];
        int16x8_t min1 = vdupq_n_s16(LLR_MAX + 1);
        int16x8_t min2 = min1;
        int16x8_t minIndex = vdupq_n_s16(-1);
        int16x8_t signs = vdupq_n_s16(0);

        for (int edge = 0; edge < degree; ++edge) {
            int16x8_t value = vsubq_s16(
                load(&L_[(size_t)columns[edge] * B_ + firstLane]),
                load(&R_[(size_t)(edge0 + edge) * B_ + firstLane]));
            value = vmaxq_s16(vminq_s16(value, maximum), minimum);
            extrinsic[edge] = value;
            int16x8_t magnitude = vabsq_s16(value);
            uint16x8_t lessThanMin1 = vcltq_s16(magnitude, min1);
            min2 = vbslq_s16(lessThanMin1, min1, vminq_s16(min2, magnitude));
            min1 = vminq_s16(min1, magnitude);
            minIndex = vbslq_s16(lessThanMin1,
                                  vdupq_n_s16((int16_t)edge), minIndex);
            signs = veorq_s16(signs, signMask(value));
        }

        int16x8_t normalisedMin1 = vqdmulhq_n_s16(min1, alpha_h_);
        int16x8_t normalisedMin2 = vqdmulhq_n_s16(min2, alpha_h_);
        // Hybrid normalized/offset Min-Sum. The second minimum measures
        // support beyond the weakest edge. Fade beta by one tick per LLR.
        if constexpr (Offset) {
            const auto beta = vmaxq_s16(vdupq_n_s16(0),
                vsubq_s16(vdupq_n_s16(offset_), vshrq_n_s16(min2, 3)));
            normalisedMin1 = vmaxq_s16(vdupq_n_s16(0), vsubq_s16(normalisedMin1, beta));
            normalisedMin2 = vmaxq_s16(vdupq_n_s16(0), vsubq_s16(normalisedMin2, beta));
        }
        for (int edge = 0; edge < degree; ++edge) {
            uint16x8_t isMinimum = vceqq_s16(minIndex, vdupq_n_s16((int16_t)edge));
            int16x8_t magnitude = vbslq_s16(isMinimum, normalisedMin2, normalisedMin1);
            int16x8_t sign = veorq_s16(signs, signMask(extrinsic[edge]));
            int16x8_t response = vsubq_s16(veorq_s16(magnitude, sign), sign);
            if constexpr (Damp) response = damp(response, (size_t)(edge0 + edge) * B_ + firstLane);
            store(&R_[(size_t)(edge0 + edge) * B_ + firstLane], response);
            int16x8_t posteriorValue = vaddq_s16(extrinsic[edge], response);
            posteriorValue = vmaxq_s16(vminq_s16(posteriorValue, maximum), minimum);
            store(&L_[(size_t)columns[edge] * B_ + firstLane], posteriorValue);
        }
    }

    void snapshot(int word)
    {
        for (int variable = 0; variable < c_.N; ++variable)
            Lout_[(size_t)word * c_.N + variable] = L_[(size_t)variable * B_ + word];
    }

    const Code& c_;
    int B_;
    int G_;
    int max_iter_;
    std::vector<int16_t> L_;
    std::vector<int16_t> Lout_;
    std::vector<int16_t> R_;
    std::vector<uint8_t> done_;
    std::vector<uint8_t> gactive_;
    int history_window_ = 0;
    std::vector<int16_t> history_;
    int offset_ = 0;
    std::vector<int16_t> flips_;
    std::vector<int16_t> unsat_, saved_unsat_;
    int16_t alpha_h_ = 24576;       // 49152/2, cioe' 3/4
};
