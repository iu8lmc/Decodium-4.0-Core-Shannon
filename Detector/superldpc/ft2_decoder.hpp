// ft2_decoder.hpp — l'unico header che serve includere per usare superldpc.
//
// Incapsula la catena completa: min-sum SIMD (AVX2 o NEON) su un batch di
// candidati, OSD sui non convergenti, CRC-14 e gate sulla distanza soft. Gestisce da solo il
// riempimento del batch, quindi si puo' chiamare con un numero qualsiasi di
// parole.
//
//     Code code = Code::load("data/ldpc_174_91.h.txt");
//     Ft2Decoder dec(code, Ft2Decoder::sensibile());
//     int ok = dec.decode_batch(llr, n, bits, flags);   // llr = [n][174] float
//
// llr: LLR di canale, positivo = bit 0, nello stesso formato del demodulatore.
// bits: [n][174] con i bit decisi. flags[i] = 1 se la parola i e' accettata:
// solo quelle vanno passate al livello superiore. I 77 bit di messaggio sono
// bits[i*174 .. i*174+76].
//
// I tre preset sono tarati su 20 000 parole per punto fra 0,5 e 3 dB
// (vedi README). A parita' di false decodifiche `sensibile` vale circa +0,7 dB
// rispetto alla configurazione OSD-2/span32 da cui il progetto era partito.
#pragma once
#include "minsum_avx2.hpp"
#include "osd_fast.hpp"
#include "gate.hpp"
#include <algorithm>
#include <cstring>
#include <functional>
#include <vector>

struct Ft2Config {
    int   batch     = 64;       // parole per chiamata al min-sum, multiplo di 16
    int history_window = 0;
    bool osd_channel_ties = false;
    int offset_ticks = 0;  // FT2 only, 8 ticks per LLR
    bool damping = false;
    int   extra_checks = 0;  // FT2 residual parity limit for BP continuation
    int   max_iter  = 30;       // iterazioni min-sum
    int   osd_order = 3;        // -1 = nessun OSD, 0..3
    int   span2     = 91;       // bit d'informazione esplorati a coppie
    int   span3     = 48;       // ... e a terne
    float nd_max    = 0.075f;   // gate anti-false-decode; 1.0 lo disattiva
    // Strato 2 (SUPERLDPC-AI-SPEC-001 §2): gate appreso al posto della sola
    // soglia su nd. 0 = solo nd_max (oggi, invariato). 1 = l'OSD accetta
    // candidati fino a nd <= gate_relax e la decisione finale la prende
    // gate_accept() sulle feature del candidato (gate.hpp).
    //
    // ATTENZIONE: gate_weights.hpp sono i pesi del pacchetto di ricerca
    // originale, addestrati PRIMA che il decoder passasse ad alpha 0,578,
    // ntau 13 e span2 64 (vedi il commento in cima a gate_weights.hpp). Il
    // meccanismo e' collaudato — a gate_mode=0 il comportamento resta
    // bit-identico — ma i pesi NON sono stati riaddestrati ne' rimisurati su
    // questo decoder. gate_mode=1 e' un banco di prova, non una soglia pronta.
    int   gate_mode  = 0;
    float gate_relax = 0.25f;
    // FT2 e FT8 hanno tabelle di pesi separate (gate_weights.hpp): questo
    // decoder e' condiviso fra i due modi (vedi decodium_bridge.cpp), quindi
    // va detto a gate_accept() quale tabella usare. Deciso una volta sola a
    // costruzione, come gli altri campi di questa struct.
    bool  gate_is_ft8 = false;
    // Raccolta dati per il riaddestramento (SUPERLDPC-AI-SPEC-001 §2b): se
    // impostato, viene chiamato per OGNI candidato che chiude (min-sum o
    // OSD), gate_mode permettendo, con le feature appena calcolate e i 174
    // bit del candidato -- accettato dal gate o no. Il chiamante (banco di
    // prova con messaggio noto) confronta la parola con la verita' e scrive
    // la riga del dataset; a callback nullo (default, produzione) costo zero
    // e comportamento invariato. Vedi Detector/superldpc/decodium_bridge.cpp.
    std::function<void(int, const GateFeatures&, const uint8_t*)> gate_dump_cb = nullptr;
    // Tipi di messaggio i3 ammessi dal controllo di plausibilita' dentro
    // l'OSD: 0 lo spegne. Vedi cpp/plausible.hpp.
    uint32_t tipi_ammessi = 0;
    // 77 bit di scrambling da togliere prima di quel controllo (FT2: rvec).
    // Nullo per FT8, che non mescola. Vedi OsdFast::descramble77.
    const uint8_t* descramble77 = nullptr;
    // Bit d'informazione ammessi nelle coppie; 0 = tutti. Vedi OsdFast.
    int pair_span   = 0;
    // Limite sui |LLR| in ingresso, in multipli della media della parola.
    // 0 = disattivato. Un LLR molto piu' grande della media e' quasi sempre un
    // artefatto (interferenza impulsiva) e non informazione: un solo LLR
    // "sicuro e sbagliato" avvelena tutti i check che lo toccano. La soglia e'
    // relativa alla parola, quindi resta invariante di scala come nd.
    float llr_clip  = 2.5f;
    // Ricerca a coppie mirata (vedi OsdFast::pair_search): trova le coppie di
    // bit che azzerano i bit di parita' piu' affidabili, invece di provarle
    // tutte. E' il meccanismo che rende efficace l'OSD di WSJT-X a ordine 1.
    bool  pair_search = false;
    int   ntau        = 14;
    // Fattore di normalizzazione del min-sum, in 1/65536. 49152 = 3/4, la
    // costante classica; 37888 = 0,578 e' quella misurata su QUESTO codice.
    // Vedi lab/README.md: 3/4 e' tarato per far convergere il min-sum, mentre
    // qui il min-sum prepara i posteriori per l'OSD, che e' un altro mestiere.
    unsigned alpha_w  = 49152;
    // OSD sul codice concatenato (174,77): le 14 righe della CRC entrano
    // nell'eliminazione di Gauss e ogni candidato e' una parola valida. Vedi
    // OsdFast::crc_in_base. Spento = ricerca su (174,91) e filtro CRC, come
    // prima, bit per bit.
    bool  osd_k77 = false;
    // Solo con osd_k77: i bit AP sono un vincolo della ricerca invece di
    // un'ipotesi soft. Vedi OsdFast::ap_vincolo.
    bool  ap_vincolo = false;
    // Gate a margine (gate.hpp, margin_accept), solo con osd_k77. 0 = spento:
    // decide nd_max, o il gate appreso se gate_mode e' acceso; e' una
    // configurazione DI MISURA, perche' quei due gate sono tarati sui candidati
    // della ricerca (174,91) e con bit AP lasciano passare circa il 9% delle
    // parole di solo rumore (README). 1 = l'OSD
    // accetta fino a nd <= margin_relax e decide margin_accept() su distanza,
    // margine dal concorrente e, se margin.w_logit non e' zero, logit del gate
    // appreso (che in quel caso viene calcolato anche a gate_mode spento).
    int   margin_gate  = 0;
    float margin_relax = 0.25f;
    MarginGate margin;
};

class Ft2Decoder {
public:
    // Magnitudine assegnata a un bit noto: il massimo che la quantizzazione
    // interna del min-sum rappresenta (LLR_MAX / LLR_FIX).
    static constexpr float kApMag = 2047.0f / 8.0f;

    // Solo min-sum: ~5 us/parola, nessuna falsa decodifica, meno sensibile.
    static Ft2Config veloce() {
        Ft2Config c; c.osd_order = -1; return c;
    }
    // OSD-2 su span 32: il compromesso classico, tipo WSJT-X.
    static Ft2Config conservativo() {
        Ft2Config c; c.osd_order = 2; c.span2 = 32; c.span3 = 0; c.nd_max = 0.085f; return c;
    }
    // OSD-3: piu' sensibile a parita' di false decodifiche, ~4x piu' lento del
    // conservativo. E' possibile solo perche' il test CRC di un candidato costa
    // uno XOR (vedi osd_fast.hpp) e perche' il gate tiene a freno le false.
    static Ft2Config sensibile() { return Ft2Config{}; }

    Ft2Decoder(const Code& code, const Ft2Config& cfg = Ft2Config{})
        : cfg_(cfg), N_(code.N), c_M_(code.M),
          ms_(code, cfg.batch, cfg.max_iter),
          osd_(code, cfg.osd_order, cfg.span2, cfg.span3),
          bits_((size_t)cfg.batch * code.N), ok_(cfg.batch), eligible_(cfg.batch), iters_(cfg.batch),
          buf_((size_t)cfg.batch * code.N), word_(code.N),
          free_counts_(cfg.batch), feature_order_(code.N) {
        osd_.channel_ties = cfg.osd_channel_ties;
        osd_.nd_max = cfg.nd_max;
        osd_.tipi_ammessi = cfg.tipi_ammessi;
        osd_.descramble77 = cfg.descramble77;
        osd_.pair_span = cfg.pair_span;
        osd_.pair_search = cfg.pair_search;
        osd_.ntau = cfg.ntau;
        osd_.crc_in_base = cfg.osd_k77;
        osd_.ap_vincolo = cfg.ap_vincolo;
        ms_.set_alpha(cfg.alpha_w);
        ms_.enable_history(cfg.history_window);
        if (cfg.damping) ms_.enable_damping();
        else if (cfg.offset_ticks > 0) ms_.set_offset(cfg.offset_ticks);
    }

    // Statistiche cumulate dall'ultima reset_stats().
    // `chiamate` e `corsie_usate`/`corsie_totali` dicono quanto e' pieno il
    // batch in aria: corsie_usate/corsie_totali e' la frazione di lavoro SIMD
    // che serve davvero. Prima del 10/9/2026 il resto veniva comunque
    // decodificato (copie della prima parola), adesso i gruppi vuoti si
    // saltano; il rapporto misura quanto vale il salto su questo traffico.
    struct Stats { long words = 0, by_bp = 0, by_osd = 0, osd_tried = 0, gate_rejected = 0,
                        chiamate = 0, corsie_usate = 0, corsie_totali = 0; };
    const Stats& stats() const { return st_; }
    void reset_stats() { st_ = Stats{}; }

    // Candidati sottoposti alla CRC-14 (con -DOSD_COUNT; senza, resta zero).
    // Diviso per le parole tentate da' i candidati per parola, cioe' il numero
    // da cui dipendono i nominativi fantasma: la CRC ne ammette uno ogni 16384.
    // E' strutturale e deterministico, quindi dice quello che il conteggio dei
    // fantasmi su una piscina di rumore gaussiano non riesce a dire.
    long long crc_tests() const { return osd_.n_crc; }
    void reset_crc_tests() { osd_.n_crc = 0; }

    // Posteriori del min-sum per la parola b dell'ultima decode_batch(), in
    // virgola fissa (dividere per kPosteriorFix per avere l'LLR). Servono alla
    // demodulazione iterativa (BICM-ID): l'estrinseca che torna al
    // demodulatore e' posteriore meno LLR di canale. Sola lettura, nessun
    // effetto sul decodificatore.
    static constexpr int kPosteriorFix = 8;   // MinSumV3::LLR_FIX
    const int16_t* posterior(int b) const { return ms_.posterior(b); }
    int unsatisfied_checks(int b) const { return ms_.unsat(b); }

    // apmask (opzionale): [n][174], 1 sui bit gia' noti per ipotesi a priori.
    // Gli LLR di quei bit devono gia' portare il valore noto, come fa FT2
    // (llr[i] = apmag * apbits[i]); qui vengono saturati al massimo
    // rappresentabile, cosi' il min-sum non li ribalta e l'OSD, che ordina per
    // affidabilita', li lascia in fondo al set d'informazione e non li flippa.
    //
    // Ritorna il numero di parole accettate. `nd`, se non nullo, riceve la
    // distanza soft normalizzata delle parole chiuse dall'OSD (0 per le altre).
    // Un'istanza per thread: lo stato interno (batch, matrice ridotta) e'
    // per-istanza e non c'e' niente di condiviso, quindi nessuna sincronizzazione.
    int decode_batch(const float* llr, int n, uint8_t* out, uint8_t* accepted,
                     float* nd = nullptr, const uint8_t* apmask = nullptr, unsigned lateAlpha = 0,
                     uint8_t* residual = nullptr) {
        const int B = cfg_.batch, N = N_;
        int total = 0;
        std::memset(accepted, 0, (size_t)n);
        if (nd) std::memset(nd, 0, (size_t)n * sizeof(float));
        // Solo se il gate e' attivo: altrimenti il costo di calcolarle (un
        // ordinamento su N per candidato chiuso) sarebbe un cambio silenzioso
        // di prestazioni a flag spento, non solo di comportamento.
        const bool margine = cfg_.osd_k77 && cfg_.margin_gate != 0;
        // Il gate a margine puo' usare il logit del gate appreso come termine
        // (MarginGate::w_logit): in quel caso le feature servono comunque.
        const bool feature = cfg_.gate_mode || (margine && cfg_.margin.w_logit != 0.0f);
        if (feature) feat_.assign((size_t)n, GateFeatures{});
        if (cfg_.osd_k77) mfeat_.assign((size_t)n, MarginFeatures{});

        for (int off = 0; off < n; off += B) {
            const int cnt = std::min(B, n - off);
            std::memcpy(buf_.data(), &llr[(size_t)off * N], (size_t)cnt * N * sizeof(float));
            // Count free bits once for clipping and the OSD distance gate.
            if (apmask || cfg_.llr_clip > 0) {
                for (int b = 0; b < cnt; ++b) {
                    const uint8_t* m = apmask ? &apmask[(size_t)(off + b) * N] : nullptr;
                    float* w = &buf_[(size_t)b * N];
                    float s = 0; int cnt_free = 0;
                    for (int v = 0; v < N; ++v) {
                        if (m && m[v]) w[v] = w[v] >= 0 ? kApMag : -kApMag;
                        else { s += w[v] < 0 ? -w[v] : w[v]; ++cnt_free; }
                    }
                    free_counts_[b] = cnt_free;
                    if (cfg_.llr_clip > 0 && cnt_free > 0) {
                        const float lim = cfg_.llr_clip * s / cnt_free;
                        for (int v = 0; v < N; ++v) {
                            if (m && m[v]) continue;                 // i bit AP restano al massimo
                            w[v] = w[v] > lim ? lim : (w[v] < -lim ? -lim : w[v]);
                        }
                    }
                }
            }
            // The SIMD kernel pads the final group after quantization.
            const int lanes = ms_.LANES;
            const int b_usati = std::min(B, ((cnt + lanes - 1) / lanes) * lanes);
            ++st_.chiamate;
            st_.corsie_usate += b_usati;
            st_.corsie_totali += B;

            ms_.decode(buf_.data(), bits_.data(), iters_.data(), ok_.data(), cnt, lateAlpha);

            for (int b = 0; b < cnt; ++b) {
                ++st_.words;
                const int i = off + b;
                uint8_t* dst = &out[(size_t)i * N];
                const uint8_t* dec = &bits_[(size_t)b * N];
                if (ok_[b] && crc14_ok(dec)) {          // chiusa dal min-sum
                    std::memcpy(dst, dec, (size_t)N);
                    accepted[i] = 1; ++st_.by_bp; ++total;
                    // Il gate vale solo per i candidati che l'OSD scava dal
                    // rumore: una parola chiusa dal min-sum ha gia' convergenza
                    // vera sul codice, non viene mai messa in discussione.
                    if (cfg_.gate_mode) {
                        const GateFeatures& g = fill_features(i, b, dec, 0.0f,
                                      apmask ? &apmask[(size_t)i * N] : nullptr, 0);
                        if (cfg_.gate_dump_cb) cfg_.gate_dump_cb(i, g, dec);
                    }
                    continue;
                }
                if (cfg_.osd_order < 0) continue;
                ++st_.osd_tried;
                // La soglia del gate si allarga quando ci sono bit noti: lo
                // spazio dei candidati compatibili si riduce di 2^K, quindi i
                // falsi positivi crollano, e allo stesso tempo l'AP fa
                // decodificare parole con piu' errori di canale, che hanno nd
                // piu' alto. Il fattore (N/N_liberi)^2 e' tarato su 0, 14, 29 e
                // 58 bit noti: predice il ginocchio della curva in tutti e
                // quattro i casi (vedi README).
                // Con il gate acceso l'OSD accetta fino a gate_relax (piu'
                // largo di nd_max): e' gate_accept() sulle feature, non piu'
                // la sola distanza soft, a decidere. Non costa candidati alla
                // CRC in piu': nd_max e' l'ultimo controllo dentro decode(),
                // dopo che la CRC ha gia' selezionato il candidato.
                const float base_nd = margine ? cfg_.margin_relax
                                    : (cfg_.gate_mode ? cfg_.gate_relax : cfg_.nd_max);
                // La soglia con bit AP e' base * r * r, in quest'ordine: in
                // float (base * r) * r e base * (r * r) differiscono di un ulp.
                int free_bits = N;
                float ap_r = 1.0f;
                if (apmask) {
                    free_bits = free_counts_[b];
                    ap_r = free_bits > 0 ? (float)N / (float)free_bits : 1.0f;
                    osd_.nd_max = base_nd * ap_r * ap_r;
                } else {
                    osd_.nd_max = base_nd;
                }
                float d = 0;
                if (osd_.decode(ms_.posterior(b), word_.data(), &buf_[(size_t)b * N], &d,
                                apmask ? &apmask[(size_t)i * N] : nullptr,
                                (ok_[b] || free_bits != N) ? nullptr : ms_.history(b),
                                B, cfg_.history_window)) {
                    if (cfg_.osd_k77) {
                        MarginFeatures& mf = mfeat_[(size_t)i];
                        mf.nd = d;
                        mf.nd2 = osd_.last_nd2();
                        mf.has2 = osd_.last_has_second();
                        mf.log2_tested = std::log2(1.0f + (float)osd_.last_tested());
                        mf.free_ratio = (float)free_bits / (float)N;
                        mf.valid = true;
                    }
                    // Senza concorrente (tutti i bit d'informazione noti per
                    // ipotesi AP: la parola possibile e' una sola) il margine
                    // non ha niente da dire, e decide la regola di prima.
                    const bool col_margine = margine && osd_.last_has_second();
                    if (margine && !col_margine
                        && d > (cfg_.gate_mode ? cfg_.gate_relax : cfg_.nd_max) * ap_r * ap_r) continue;
                    if (col_margine) {
                        float logit = 0.0f;
                        if (feature) {
                            const GateFeatures& g = fill_features(i, b, word_.data(), d,
                                                                  apmask ? &apmask[(size_t)i * N] : nullptr, 1);
                            if (cfg_.gate_mode && cfg_.gate_dump_cb) cfg_.gate_dump_cb(i, g, word_.data());
                            logit = gate_logit(g, cfg_.gate_is_ft8);
                        }
                        if (!margin_accept(mfeat_[(size_t)i], cfg_.margin, logit)) { ++st_.gate_rejected; continue; }
                    } else if (cfg_.gate_mode) {
                        const GateFeatures& g = fill_features(i, b, word_.data(), d,
                                                              apmask ? &apmask[(size_t)i * N] : nullptr, 1);
                        if (cfg_.gate_dump_cb) cfg_.gate_dump_cb(i, g, word_.data());
                        if (!gate_accept(g, cfg_.gate_is_ft8)) { ++st_.gate_rejected; continue; }
                    }
                    std::memcpy(dst, word_.data(), (size_t)N);
                    accepted[i] = 1; ++st_.by_osd; ++total;
                    if (nd) nd[i] = d;
                }
            }
            // Save each group's syndrome before the next SIMD batch overwrites it.
            if (residual)
                for (int b = 0; b < cnt; ++b)
                    residual[off + b] = static_cast<uint8_t>(ms_.unsat(b));
            // Resume failed lanes only, after OSD. Each decision depends
            // solely on this word, including in a partially occupied batch.
            if (cfg_.extra_checks && !lateAlpha) {
                bool retry = false;
                for (int b = 0; b < cnt; ++b) {
                    const int u = ms_.unsat(b);
                    eligible_[b] = !accepted[off + b] && u > 0 && u <= cfg_.extra_checks;
                    retry |= eligible_[b] != 0;
                }
                if (!retry) continue;
                ms_.resume(bits_.data(), iters_.data(), ok_.data(), cnt,
                           6, 49152u, eligible_.data());
                for (int b = 0; b < cnt; ++b) {
                    if (!eligible_[b] || !ok_[b]) continue;
                    const auto* dec = &bits_[(size_t)b * N];
                    if (!crc14_ok(dec)) continue;
                    const int i = off + b;
                    std::memcpy(&out[(size_t)i * N], dec, (size_t)N);
                    accepted[i] = 1;
                    ++st_.by_bp;
                    ++total;
                    if (cfg_.gate_mode) {
                        const auto& g = fill_features(i, b, dec, 0.0f,
                            apmask ? &apmask[(size_t)i * N] : nullptr, 0);
                        if (cfg_.gate_dump_cb) cfg_.gate_dump_cb(i, g, dec);
                    }
                }
            }
        }
        return total;
    }

    // Alias breve, per comodita' nei banchi di prova.
    int decode(const float* llr, int n, uint8_t* out, uint8_t* acc,
               float* nd = nullptr, const uint8_t* apmask = nullptr) {
        return decode_batch(llr, n, out, acc, nd, apmask);
    }

    // Check non soddisfatti dall'ultima chiamata al min-sum, per la parola b del
    // batch corrente. Utile in diagnostica; misurato come predittore del
    // successo dell'OSD, NON funziona (vedi README).
    int unsat(int b) const { return ms_.unsat(b); }

    // Read-only views for the caller that turns the posteriors of the last
    // decode_batch() into extrinsic information (BICM-ID): words per min-sum
    // call (posterior(b)/unsat(b) index the LAST call only) and the input
    // clip, so that what is subtracted is the LLR the min-sum really saw.
    bool can_retry_offset() const { return !cfg_.damping && !cfg_.offset_ticks && !cfg_.extra_checks; }
    int batch_size() const { return cfg_.batch; }
    float llr_clip() const { return cfg_.llr_clip; }

    // Feature del gate per la parola i dell'ultima decode_batch(), valide sia
    // per le accettate sia per quelle scartate dal gate (gate_mode=1). Servono
    // alla raccolta dati sul traffico vero per il riaddestramento (vedi il
    // commento in cima a gate_weights.hpp). Vuote (has_candidate()==false) se
    // il gate era spento o la parola non ha chiuso ne' via min-sum ne' via OSD.
    const GateFeatures& gate_features(int i) const { return feat_[(size_t)i]; }
    bool has_candidate(int i) const { return !feat_.empty() && feat_[(size_t)i].f[4] > 0.0f; }
    // Grandezze del gate a margine per la parola i dell'ultima decode_batch()
    // (solo con osd_k77): valid e' falso se l'OSD non ha prodotto un candidato.
    const MarginFeatures& margin_features(int i) const { return mfeat_[(size_t)i]; }

private:
    Ft2Config cfg_;
    int N_;
    int c_M_;
    MinSumV3 ms_;
    OsdFast  osd_;
    std::vector<uint8_t> bits_, ok_, eligible_;
    std::vector<int> iters_;
    std::vector<float> buf_;
    std::vector<uint8_t> word_;
    std::vector<int> free_counts_, feature_order_;
    std::vector<GateFeatures> feat_;
    std::vector<MarginFeatures> mfeat_;
    Stats st_;

    // Feature del candidato per il gate appreso (strato 2). Costo: un
    // ordinamento su N per lo split "meta' piu' affidabile", pagato solo
    // quando gate_mode e' attivo e solo sui candidati che hanno gia' chiuso
    // (min-sum o OSD), mai sul rumore scartato prima.
    const GateFeatures& fill_features(int i, int b, const uint8_t* word, float d,
                                      const uint8_t* m, int by_osd) {
        const int N = N_;
        GateFeatures& g = feat_[(size_t)i];
        const float* w = &buf_[(size_t)b * N];
        const int16_t* L = ms_.posterior(b);
        double sum_abs = 0; float min_abs = 1e30f; int nfree = 0;
        for (int v = 0; v < N; ++v) {
            if (m && m[v]) continue;
            const float a = w[v] < 0 ? -w[v] : w[v];
            sum_abs += a; if (a < min_abs) min_abs = a; ++nfree;
        }
        const float mean_abs = nfree ? (float)(sum_abs / nfree) : 0.0f;
        // ordinamento per |LLR|: "top" = meta' piu' affidabile
        auto& idx = feature_order_;
        for (int v = 0; v < N; ++v) idx[v] = v;
        std::sort(idx.begin(), idx.end(), [&](int a, int c) {
            const float x = w[a] < 0 ? -w[a] : w[a], y = w[c] < 0 ? -w[c] : w[c]; return x > y; });
        int nhard = 0, nhard_top = 0;
        for (int r = 0; r < N; ++r) {
            const int v = idx[r];
            if (m && m[v]) continue;
            const bool flip = word[v] != (uint8_t)(w[v] < 0);
            nhard += flip; if (r < N / 2) nhard_top += flip;
        }
        double sum16 = 0; for (int v = 0; v < N; ++v) sum16 += L[v] < 0 ? -L[v] : L[v];
        g.f[0] = d;
        g.f[1] = (float)nhard / N;
        g.f[2] = (float)nhard_top / N;
        g.f[3] = mean_abs > 0 ? min_abs / mean_abs : 0.0f;
        g.f[4] = mean_abs;
        g.f[5] = (float)iters_[b] / cfg_.max_iter;
        g.f[6] = (float)ms_.unsat(b) / c_M_;
        g.f[7] = (by_osd && sum16 > 0) ? (float)(osd_.last_score() / sum16) : 0.0f;
        g.f[8] = (float)nfree / N;
        g.f[9] = (float)by_osd;
        // Rango e passaggi CRC (gate.hpp, feature 10 e 11): in log2 perche'
        // vanno da 1 a decine di migliaia e la regressione e' lineare.
        g.f[10] = by_osd ? std::log2(1.0f + (float)osd_.last_rank()) : 0.0f;
        g.f[11] = by_osd ? std::log2(1.0f + (float)osd_.last_pass()) : 0.0f;
        return g;
    }
};
