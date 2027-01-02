// FtxApStorico.hpp — elenco a scorrimento delle stazioni sentite di recente,
// per usarle come ipotesi a priori.
//
// PERCHE'. L'a priori vale molto: fissare 29 bit del messaggio porta la soglia
// giu' di 1,33 dB (misurato, lab/cpp/apriori.cpp), e un'ipotesi SBAGLIATA a
// quel livello viene accettata 0-1 volte su 20000, cioe' e' sicura. Oggi pero'
// il decoder ha una sola fonte di ipotesi: i nominativi del QSO in corso. Le
// decine di stazioni che ha sentito negli ultimi minuti non le usa.
//
// COSA DICE IL TRAFFICO VERO (60 000 decodifiche FT8 dal registro,
// lab/tools/pool_ipotesi.py e gli script accanto):
//
//   * nell'83% delle decodifiche il MITTENTE era gia' stato sentito entro
//     +-5 Hz nei dieci cicli precedenti. Il destinatario solo nel 40%, e da
//     solo aggiunge il 2%: l'ipotesi giusta e' "chi trasmette e' X", cioe' i
//     bit 29-57, non "e' chiamato X".
//
//   * la finestra in frequenza puo' essere STRETTA. Da +-5 a +-50 Hz la resa
//     passa da 85,8% a 86,8%, ma le ipotesi per candidato da 2,9 a 9,5: le
//     stazioni stanno ferme, e allargare compra rumore e costo, non copertura.
//
//   * bastano poche ipotesi, prendendo le piu' recenti: K=1 copre il 42,5%,
//     K=2 il 70,2%, K=3 il 77,3%, K=5 l'82,1%. Oltre K=3 il guadagno per
//     ipotesi crolla, e ogni ipotesi in piu' e' una chiamata al decoder in
//     piu' PER CANDIDATO -- cioe' esposizione alla CRC-14, che e' la valuta
//     con cui in questo progetto si pagano i nominativi fantasma.
//
// Da qui i valori predefiniti: +-5 Hz, dieci slot di memoria, al massimo tre
// ipotesi. Sono tarati sul traffico, non scelti a occhio.
//
// L'ETA' SI MISURA IN TEMPO. Fino al 31/12/2026 i mittenti la contavano in
// chiamate del decodificatore, e ne ricordavano dieci: nell'applicazione, uno
// slot (in FT8 una decina di chiamate per slot, nel registro da 4 a 15; in FT2
// una ogni 100 ms). La trasmissione precedente di una stazione, due slot prima,
// di solito non c'era gia' piu', e le ipotesi erano quelle appena lette.
#pragma once

#include <cstddef>

namespace decodium::apstorico
{

// Un nominativo sta in 13 caratteri piu' il terminatore, come nel resto della
// catena (pack77 usa c13).
constexpr int kLunghezzaCall = 14;

// Il modo che ha prodotto il messaggio. L'archivio e' uno solo per tutto il
// processo, ma FT8 e FT2 NON devono leggersi a vicenda: un messaggio FT8 non
// sara' mai presente nell'audio di uno slot FT2, quindi come ipotesi e' un
// tentativo che non puo' andare a buon fine e in compenso espone alla CRC.
constexpr int kModoFt8 = 0;
constexpr int kModoFt2 = 1;

// L'ora di un modo, in millisecondi del giorno: la dice chi decodifica, prima
// di ogni chiamata. Per FT8 e' quella dello slot, per FT2 quella della fine
// della finestra. Tutto cio' che si registra prende quest'ora.
void imposta_ora (long long ms, int modo);
long long ora (int modo);

// Registra un MITTENTE sentito a una certa frequenza. Chiamarla piu' volte con
// lo stesso nominativo e' normale e voluto -- serve a sapere quale sia il piu'
// recente.
void registra (float freq_hz, char const* nominativo, int modo = kModoFt8);

// I mittenti che a quest'ora possono trasmettere di nuovo entro +-hz, dal piu'
// recente al piu' vecchio, senza ripetizioni: quelli sentiti nei cinque turni
// precedenti, in FT8 solo dalla parte giusta (pari o dispari), tolti quelli
// gia' letti qui in questo turno. Ritorna quanti ne ha scritti in `out`, al
// massimo `max`.
//
// out deve essere un array [max][kLunghezzaCall].
int vicini (float freq_hz, float hz, int max, char (*out)[kLunghezzaCall],
            int modo = kModoFt8);

// Estrae il MITTENTE da un messaggio decodificato e lo registra.
//
// Il mittente e' il secondo campo ("IU8LMC K1ABC R-10" -> K1ABC), tranne che
// nelle chiamate dirette a un'area, dove il secondo campo e' un qualificatore
// e non un nominativo ("CQ DX DL9XYZ JO62" -> DL9XYZ). Qui si prova il secondo
// e, se non regge come nominativo, il terzo: chi costruisce i bit rifiuta
// comunque tutto cio' che non e' codificabile in forma standard, quindi un
// errore di lettura costa un'ipotesi saltata e non un'ipotesi SBAGLIATA.
void registra_da_messaggio (float freq_hz, char const* messaggio, int modo = kModoFt8);

// Le frequenze a cui un MITTENTE puo' trasmettere di nuovo (come `vicini`),
// distinte entro `hz`, dalla piu' recente. Serve a FT2 per forzare un candidato
// dove una stazione e' attesa: il banco del 16/9 ha mostrato che le decodifiche
// perse le perde l'aggancio, non il decodificatore.
int frequenze_mittenti (float hz, float* out, int max_out, int modo = kModoFt8);

// ---------------------------------------------------------------------------
// IL MESSAGGIO INTERO, non solo il mittente.
//
// In FT8 una stazione che chiama ripete gli STESSI 77 bit finche' non le
// risponde qualcuno. Se e' stata sentita, il decodificatore non deve indovinare
// niente: deve VERIFICARE un'ipotesi precisa. E' la differenza fra 29 bit noti
// (1,33 dB) e 77 (5,92 dB), misurati entrambi in lab/cpp/apriori.cpp.
//
// Misurato su 120 000 decodifiche FT8 dal registro:
//
//   messaggio identico DUE slot indietro, entro +-5 Hz : 48,8%
//   ipotesi per candidato                              : 1,02
//
// Due slot e non uno: in FT8 le stazioni si alternano fra slot pari e dispari,
// e a un solo slot di distanza la ripetizione scende al 2,9%. E' la differenza
// fra una funzione che serve e una che non serve, e si vede solo guardando la
// parita'.
//
// Un'ipotesi sola per candidato, contro le tre del mittente: il costo in
// esposizione alla CRC-14 cala di venti volte, perche' l'ipotesi esiste solo
// dove una stazione e' stata davvero sentita.
constexpr long long kDueSlotMinMs = 25000;   // 30 s +- 5, cioe' due slot FT8
constexpr long long kDueSlotMaxMs = 35000;

// Registra i 77 bit di un messaggio decodificato, con la sua frequenza.
void registra_messaggio (float freq_hz, signed char const* bits77, int modo = kModoFt8);

// I 77 bit di un messaggio sentito a questa frequenza fra min_ms e max_ms fa.
// Ritorna 1 se ne ha trovato uno e ha riempito out77, 0 altrimenti. Se ce ne
// fosse piu' d'uno prende il piu' recente.
int trova_messaggio (float freq_hz, float hz, long long min_ms, long long max_ms,
                     signed char* out77, int modo = kModoFt8);

// Quanti messaggi sono in memoria, per diagnostica.
int quanti_messaggi ();

// Le frequenze (distinte entro 1 Hz) dei messaggi sentiti fra min_ms e max_ms
// fa, al massimo max_out, dal piu' recente. Serve a FT2 per FORZARE un
// candidato dove una stazione e' attesa: sotto la soglia del sincronismo il
// candidato vero non entra in lista, e senza candidato l'ipotesi a 77 bit non
// viene mai provata.
int frequenze_messaggi (long long min_ms, long long max_ms, float* out, int max_out,
                        int modo = kModoFt8);

// Svuota l'elenco. Serve ai banchi di prova, per rendere le misure ripetibili,
// e a un cambio di banda, dopo il quale le stazioni sentite prima non dicono
// piu' niente su quali frequenze siano occupate.
void azzera ();

// Quante voci sono in memoria. Solo per diagnostica.
int quante ();

}  // namespace decodium::apstorico
