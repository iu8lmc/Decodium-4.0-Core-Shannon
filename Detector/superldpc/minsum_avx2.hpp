// minsum_avx2.hpp — stadio 1 con intrinsics AVX2 espliciti.
//
// Perche' non basta l'auto-vettorizzazione (che minsum.hpp e decoder.hpp si
// aspettavano): i kernel del min-sum contengono min1/min2/argmin e
// aggiornamenti condizionati che gcc 15 e clang 22 rifiutano entrambi con
// "unsupported control flow in loop". Misurato su Zen 3: 139 us/parola con
// gcc, 94 con clang, contro i ~17 attesi. Qui le stesse operazioni sono
// scritte a mano: min/abs/blend/xor su 16 int16 per registro YMM.
//
// Semantica IDENTICA a MinSumV2 (stessa quantizzazione, stesso alpha = 3/4,
// stesso layout L[v*B+b] e posterior[b*N+v]): cpp/verify.cpp la verifica bit
// per bit. In piu': early-exit per gruppo di 16 parole (roadmap #2).
#pragma once
#include "decoder.hpp"   // Code, MinSumV2, crc14_ok

#if defined(__ARM_NEON) || defined(__ARM_NEON__) || defined(_M_ARM64)

#include "minsum_neon.hpp"

#elif defined(__AVX2__)
#include <immintrin.h>

class MinSumV3 {
public:
    static constexpr int LLR_FIX = 8;
    static constexpr int LLR_MAX = 2047;
    static constexpr int LANES   = 16;          // int16 per registro YMM

    // batch DEVE essere multiplo di 16.
    MinSumV3(const Code& code, int batch, int max_iter)
        : c_(code), B_(batch), G_(batch / LANES), max_iter_(max_iter),
          L_((size_t)code.N * batch), Lout_((size_t)code.N * batch),
          R_((size_t)code.edges() * batch),
          done_(batch), gactive_(batch / LANES), unsat_(batch), saved_unsat_(batch) {
        if (batch % LANES) throw std::runtime_error("MinSumV3: batch deve essere multiplo di 16");
    }

    // Fattore di normalizzazione del min-sum, in unita' di 1/65536.
    // 49152 = 3/4, la costante storica di Chen-Fossorier: con quella il
    // comportamento e' bit-identico a prima. Deve essere PARI, perche' il
    // backend NEON lo dimezza per usare vqdmulhq_s16 e i due devono coincidere.
    void set_alpha(unsigned w) { alpha_w_ = (uint16_t)(w & ~1u); }
    unsigned alpha() const { return alpha_w_; }

    int batch() const { return B_; }
    int N() const { return c_.N; }
    const int16_t* posterior(int b) const { return &Lout_[(size_t)b * c_.N]; }

    // Check non soddisfatti dalla parola b all'ultima iterazione utile: 0 se e'
    // convergente. E' una misura di quanto lontano e' rimasto il min-sum, e
    // quindi di quanta speranza ha l'OSD (vedi cpp/triage_stats.cpp).
    int unsat(int b) const { return unsat_[b]; }

    // `occupate` = quante corsie portano lavoro vero. Chi chiama con meno
    // parole del batch riempiva le corsie in eccesso con una copia della
    // prima: il min-sum le decodificava sul serio, e su un batch da 64 con 6
    // parole vere erano tre gruppi di 16 su quattro spesi per niente. I gruppi
    // sono indipendenti (ogni load e store porta + g0), quindi saltare quelli
    // vuoti non cambia di un bit il risultato delle corsie vere.
    // -1 = comportamento storico, tutte le corsie.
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
                int occupate = -1, unsigned lateAlpha = 0) {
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
        for (int b = 0; b < B; ++b) { out_iters[b] = max_iter_; out_ok[b] = 0; }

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
        int gleft = first == 1 ? gusati : std::count(gactive_.begin(), gactive_.begin() + gusati, uint8_t{1});
        const unsigned initialAlpha = alpha();
        for (int it = first; it <= last && gleft > 0; ++it) {
            if (lateAlpha && it == 5) set_alpha(lateAlpha);
            if (lateAlpha && it == 9) set_alpha(initialAlpha);
            for (int g = 0; g < gusati; ++g) {
                if (!gactive_[g]) continue;
                const int g0 = g * LANES;
                for (int m = 0; m < M; ++m) {
                    const int e0 = c_.row_ptr[m], deg = c_.row_ptr[m + 1] - e0;
                    const int* cols = &c_.col_idx[e0];
                    if      (deg == 6) check<6, Damp, Offset>(cols, e0, g0);
                    else if (deg == 7) check<7, Damp, Offset>(cols, e0, g0);
                    else               check_gen<Damp, Offset>(cols, e0, g0, deg);
                }
                // Only unconverged lanes consume this sum. Overwrite on
                // the first sample of every window. 8 * 2047 fits int16.
                if (history_window_ && first == 1 && it > last - history_window_) {
                    const bool reset = it == last - history_window_ + 1;
                    for (int v = 0; v < N; ++v) {
                        const size_t j = (size_t)v * B + g0;
                        const auto x = ld(&L_[j]);
                        st(&history_[j], reset ? x : _mm256_add_epi16(ld(&history_[j]), x));
                    }
                }
                // sindrome dell'intero gruppo, vettorizzata. Oltre a sapere SE
                // la parola e' chiusa, si conta QUANTI check restano
                // insoddisfatti: par vale 0 o -1 per lane, quindi sottrarlo
                // accumula il conteggio. Costa una vpsubw per check ed e' il
                // criterio con cui si decide se vale la pena chiamare l'OSD.
                __m256i nbad = _mm256_setzero_si256();
                auto countFailures = [&](int first, int end) {
                  for (int m = first; m < end; ++m) {
                    __m256i par = _mm256_setzero_si256();
                    for (int e = c_.row_ptr[m]; e < c_.row_ptr[m + 1]; ++e)
                        par = _mm256_xor_si256(par, ld(&L_[(size_t)c_.col_idx[e] * B + g0]));
                    // XOR preserves the sign bit. Extract it once per row.
                    nbad = _mm256_sub_epi16(nbad, sign_mask(par));
                  }
                };
                // One failed check rules out convergence for this iteration.
                // Always finish the last syndrome for exact OSD/gate features.
                const int prefix = M < 16 ? M : 16;
                countFailures(0, prefix);
                if (it < last) {
                    const int lanes = active - g0 < LANES ? active - g0 : LANES;
                    const unsigned mask = UINT32_MAX >> (32 - 2 * lanes);
                    const unsigned possible = (unsigned)_mm256_movemask_epi8(
                        _mm256_cmpeq_epi16(nbad, _mm256_setzero_si256()));
                    if (!(possible & mask)) continue;
                }
                countFailures(prefix, M);
                st(&unsat_[g0], nbad);
                // 2 bit di maschera per ogni lane int16
                unsigned conv = (unsigned)_mm256_movemask_epi8(
                        _mm256_cmpeq_epi16(nbad, _mm256_setzero_si256()));
                bool all_done = true;
                for (int k = 0; k < LANES; ++k) {
                    const int b = g0 + k;
                    if (b >= active) break;
                    if (done_[b]) { unsat_[b] = 0; continue; }
                    if (conv & (1u << (2 * k))) {
                        done_[b] = 1; out_ok[b] = 1; out_iters[b] = it; snapshot(b);
                    } else all_done = false;
                }
                if (all_done) { gactive_[g] = 0; --gleft; }
            }
        }
        set_alpha(initialAlpha);
        for (int b = 0; b < active; ++b) {
            if (!done_[b]) snapshot(b);
            const int16_t* P = posterior(b);
            for (int v = 0; v < N; ++v) out_bits[(size_t)b * N + v] = (P[v] < 0);
        }
    }

private:
    static inline __m256i ld(const int16_t* p) { return _mm256_loadu_si256((const __m256i*)p); }
    static inline void st(int16_t* p, __m256i v) { _mm256_storeu_si256((__m256i*)p, v); }
    static inline __m256i sign_mask(__m256i x) { return _mm256_srai_epi16(x, 15); }  // 0 oppure -1

    // Un check node, 16 parole in parallelo. DEG noto -> q[] resta nei registri.
    // Two consecutive nonzero sign reversals halve the outgoing
    // magnitude (rounded toward zero). A zero breaks the streak.
    inline __m256i damp(__m256i r, size_t i) {
        const auto old = ld(&R_[i]);
        const auto zero = _mm256_setzero_si256();
        const auto opposite = sign_mask(_mm256_xor_si256(old, r));
        const auto flip = _mm256_andnot_si256(_mm256_or_si256(
            _mm256_cmpeq_epi16(old, zero), _mm256_cmpeq_epi16(r, zero)), opposite);
        const auto repeat = _mm256_and_si256(flip, ld(&flips_[i]));
        st(&flips_[i], flip);
        const auto half = _mm256_srai_epi16(_mm256_sub_epi16(r, sign_mask(r)), 1);
        return _mm256_or_si256(_mm256_and_si256(repeat, half), _mm256_andnot_si256(repeat, r));
    }

    template <int DEG, bool Damp, bool Offset>
    inline void check(const int* cols, int e0, int g0) {
        const __m256i VMAX = _mm256_set1_epi16(LLR_MAX), VMIN = _mm256_set1_epi16(-LLR_MAX);
        __m256i q[DEG];
        // INIT = LLR_MAX+1: irraggiungibile da |q| (<= LLR_MAX) come il 32767
        // dello scalare, ma moltiplicato per 3 non trabocca in int16.
        __m256i m1 = _mm256_set1_epi16(LLR_MAX + 1), m2 = m1;
        __m256i sgn = _mm256_setzero_si256();
        for (int j = 0; j < DEG; ++j) {
            __m256i x = _mm256_sub_epi16(ld(&L_[(size_t)cols[j] * B_ + g0]),
                                         ld(&R_[(size_t)(e0 + j) * B_ + g0]));
            x = _mm256_max_epi16(_mm256_min_epi16(x, VMAX), VMIN);
            q[j] = x;
            __m256i a   = _mm256_abs_epi16(x);
            // Se il minimo compare piu volte, m2 == m1 e ogni scelta
            // produce la stessa magnitudine. Non serve tracciare l'indice.
            m2 = _mm256_min_epi16(m2, _mm256_max_epi16(m1, a));
            m1 = _mm256_min_epi16(m1, a);
            sgn = _mm256_xor_si256(sgn, x);
        }
        // mulhi prende i 16 bit alti: (m * W) / 65536, senza traboccare e con
        // un'istruzione in meno di mullo+srai. W = 49152 e' esattamente 3/4.
        const __m256i AW = _mm256_set1_epi16((short)alpha_w_);
        __m256i n1 = _mm256_mulhi_epu16(m1, AW);
        __m256i n2 = _mm256_mulhi_epu16(m2, AW);
        // Hybrid normalized/offset Min-Sum. The second minimum measures
        // support beyond the weakest edge. Fade beta by one tick per LLR.
        if constexpr (Offset) {
            const auto beta = _mm256_subs_epu16(_mm256_set1_epi16(static_cast<short>(offset_)),
                                             _mm256_srli_epi16(m2, 3));
            n1 = _mm256_subs_epu16(n1, beta);
            n2 = _mm256_subs_epu16(n2, beta);
        }
        for (int j = 0; j < DEG; ++j) {
            __m256i eq  = _mm256_cmpeq_epi16(_mm256_abs_epi16(q[j]), m1);
            __m256i mag = _mm256_blendv_epi8(n1, n2, eq);
            __m256i s   = sign_mask(_mm256_xor_si256(sgn, q[j]));         // segno escluso self
            __m256i r   = _mm256_sub_epi16(_mm256_xor_si256(mag, s), s);  // s ? -mag : mag
            if constexpr (Damp) r = damp(r, (size_t)(e0 + j) * B_ + g0);
            st(&R_[(size_t)(e0 + j) * B_ + g0], r);
            __m256i y = _mm256_max_epi16(_mm256_min_epi16(_mm256_add_epi16(q[j], r), VMAX), VMIN);
            st(&L_[(size_t)cols[j] * B_ + g0], y);
        }
    }

    // Fallback per gradi diversi da 6 e 7 (LDPC(174,91) non li usa).
    template <bool Damp, bool Offset>
    inline void check_gen(const int* cols, int e0, int g0, int deg) {
        const __m256i VMAX = _mm256_set1_epi16(LLR_MAX), VMIN = _mm256_set1_epi16(-LLR_MAX);
        __m256i q[32];
        __m256i m1 = _mm256_set1_epi16(LLR_MAX + 1), m2 = m1;
        __m256i i1 = _mm256_set1_epi16(-1), sgn = _mm256_setzero_si256();
        for (int j = 0; j < deg; ++j) {
            __m256i x = _mm256_sub_epi16(ld(&L_[(size_t)cols[j] * B_ + g0]),
                                         ld(&R_[(size_t)(e0 + j) * B_ + g0]));
            x = _mm256_max_epi16(_mm256_min_epi16(x, VMAX), VMIN);
            q[j] = x;
            __m256i a   = _mm256_abs_epi16(x);
            __m256i lt1 = _mm256_cmpgt_epi16(m1, a);
            m2  = _mm256_blendv_epi8(_mm256_min_epi16(m2, a), m1, lt1);
            m1  = _mm256_min_epi16(m1, a);
            i1  = _mm256_blendv_epi8(i1, _mm256_set1_epi16((short)j), lt1);
            sgn = _mm256_xor_si256(sgn, sign_mask(x));
        }
        const __m256i AW = _mm256_set1_epi16((short)alpha_w_);
        __m256i n1 = _mm256_mulhi_epu16(m1, AW);
        __m256i n2 = _mm256_mulhi_epu16(m2, AW);
        // Hybrid normalized/offset Min-Sum. The second minimum measures
        // support beyond the weakest edge. Fade beta by one tick per LLR.
        if constexpr (Offset) {
            const auto beta = _mm256_subs_epu16(_mm256_set1_epi16(static_cast<short>(offset_)),
                                             _mm256_srli_epi16(m2, 3));
            n1 = _mm256_subs_epu16(n1, beta);
            n2 = _mm256_subs_epu16(n2, beta);
        }
        for (int j = 0; j < deg; ++j) {
            __m256i eq  = _mm256_cmpeq_epi16(i1, _mm256_set1_epi16((short)j));
            __m256i mag = _mm256_blendv_epi8(n1, n2, eq);
            __m256i s   = _mm256_xor_si256(sgn, sign_mask(q[j]));
            __m256i r   = _mm256_sub_epi16(_mm256_xor_si256(mag, s), s);
            if constexpr (Damp) r = damp(r, (size_t)(e0 + j) * B_ + g0);
            st(&R_[(size_t)(e0 + j) * B_ + g0], r);
            __m256i y = _mm256_max_epi16(_mm256_min_epi16(_mm256_add_epi16(q[j], r), VMAX), VMIN);
            st(&L_[(size_t)cols[j] * B_ + g0], y);
        }
    }

    void snapshot(int b) {
        for (int v = 0; v < c_.N; ++v) Lout_[(size_t)b * c_.N + v] = L_[(size_t)v * B_ + b];
    }

    const Code& c_;
    int B_, G_, max_iter_;
    std::vector<int16_t> L_, Lout_, R_;
    std::vector<uint8_t> done_, gactive_;
    int history_window_ = 0;
    std::vector<int16_t> history_;
    int offset_ = 0;
    std::vector<int16_t> flips_;
    std::vector<int16_t> unsat_, saved_unsat_;
    uint16_t alpha_w_ = 49152;      // 3/4 in 1/65536
};

#elif defined(SUPERLDPC_SSE2_KERNEL) && (defined(__SSE2__) || defined(_M_X64))

// Backend x86 senza AVX2 (decodium_bridge_sse2.cpp): stesso kernel a 8
// corsie XMM, bit-identico a quello AVX2.
#include "minsum_sse2.hpp"

#else   // niente SIMD: si ricade sulla versione portabile
using MinSumV3 = MinSumV2;
#endif
