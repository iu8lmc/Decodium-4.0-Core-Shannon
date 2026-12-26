# FT2-Link W2300, prove di sensibilità

Il confronto principale usa la stessa forma d'onda W2300 coerente in entrambe
le configurazioni. A usa la ricerca normale e B attiva Deep Search. In ULTRA
con 200 byte il guadagno alla soglia del 50% è di circa **1,9 dB**.
Le misure sono simulazioni audio su Mac Apple Silicon. Una sessione radio
richiede anche la negoziazione, la ricezione delle conferme e l'eventuale
ritrasmissione dei pacchetti persi.

[CSV completo della prova principale](ft2-link-w2300-snr.csv) · [Specifica e algoritmo](ft2-link-v0.1.md)

## Soglie in rumore bianco gaussiano

L'SNR è riferito a 2.500 Hz. Le soglie in dB indicano dove il ricevitore
ricostruisce il 50% o il 90% dei pacchetti, per interpolazione lineare tra
punti distanti 0,5 dB. La durata comprende un singolo burst DATA, esclusi i
tempi di guardia, l'ACK e la commutazione della radio.

| Modo TX | Byte | Durata (s) | A, 50% | B, 50% | B, 90% |
| --- | ---: | ---: | ---: | ---: | ---: |
| FAST | 200 | 0,668 | +4,6 | +3,8 | +4,4 |
| ROBUST | 200 | 0,892 | +2,7 | +2,0 | +2,5 |
| WEAK | 200 | 1,722 | −0,1 | −1,2 | −0,6 |
| DEEP | 200 | 3,360 | −2,4 | −4,0 | −3,4 |
| ULTRA | 200 | 6,615 | −3,8 | −5,7 | −4,0 |
| ULTRA | 24 | 1,628 | −4,2 | −5,7 | −4,1 |

Deep Search aggiunge la correlazione coerente del preambolo, la stima
affinata sui piloti e fino a dodici percorsi Viterbi alternativi con
controlli di integrità. Per usarla nell'app attivare **Deep Search** e
disattivare **Low CPU** su entrambe le stazioni. Il modo TX DEEP è uno dei
livelli di protezione che il protocollo può selezionare. La ricerca estesa
si applica a tutti i livelli. L'uso di ULTRA dipende anche dai tentativi
di ritrasmissione consentiti.

### ULTRA con 200 byte

| SNR (dB) | A, corretti su 200 | B, corretti su 200 |
| ---: | ---: | ---: |
| −3 | 167 | 197 |
| −4 | 85 | 179 |
| −5 | 6 | 146 |
| −5,5 | 2 | 113 |
| −6 | 0 | 73 |
| −7 | 0 | 15 |
| −7,5 | 0 | 0 |

A −5 dB il tempo mediano per tentativo è passato da 2,826 a 3,118 ms e il
95° percentile da 4,645 a 4,499 ms. Il budget impostato per la ricerca su
audio continuo è 40 ms per tentativo. I tempi dipendono dalla macchina.
Con 24 byte sono riuscite 3 ricezioni su 200 a −8 dB. Un successo isolato
a questi livelli offre poche garanzie di completare lo scambio.

## Metodo riproducibile

Il banco genera a 12 kHz un pacchetto con payload e sequenza variabili,
preceduto da 50–300 ms e seguito da 100 ms di rumore. Per ogni prova A e B
ricevono gli stessi campioni. La varianza del rumore per l'intera banda
0–6.000 Hz è `P_segnale × 6000 / (2500 × 10^(SNR_dB/10))`.
La potenza del segnale è la media sul solo burst. Sono stati eseguiti 200
tentativi per configurazione e punto, su 96 combinazioni di profilo,
lunghezza e SNR. Nei 38.400 tentativi non sono stati osservati pacchetti
accettati con dati errati. Il controllo a +60 dB è escluso dai conteggi.

```bash
cmake --build build --parallel 5 --target ft2link_bench
while read -r mode max min bytes; do
  for deep in 0 1; do
    ./build/tests/ft2link_bench 200 831726 "W2300 $mode" "$max" "$min" 0.5 40 "$bytes" 1 "$deep"
  done
done <<'PROFILES'
FAST 7 2 200
ROBUST 6 0 200
WEAK 4 -3 200
DEEP 2 -6 200
ULTRA 1 -9 200
ULTRA 0 -9 24
PROFILES
```

## Verifiche complementari

Queste serie separate usano segnali e semi diversi da quelli del CSV.

- Con uno scarto casuale fino a ±30 Hz e rumore bianco, in ULTRA a −5 dB
  sono passati 4/150 pacchetti con A e 93/150 con B.
- Con scarto fino a ±28 Hz, eco ritardata di 1,5 ms con ampiezza 0,23
  e fading sinusoidale a 0,36 Hz, in ULTRA a −5 dB si passa da 1/100
  a 43/100. Nelle 1.200 coppie DEEP e ULTRA da −2 a −7 dB, B ha
  conservato tutti i successi di A. Nessun pacchetto errato accettato.
- Su 1.000 finestre di soli 9 secondi di rumore ciascuna la ricerca estesa
  non ha accettato alcun frame. Il 95° percentile è stato 5,914 ms.
- Per gli ACK a tre copie a −5 dB, con Deep Search attiva e audio generato
  a 48 kHz e ricevuto a 12 kHz, la protezione ROBUST ha dato 0/100 e ULTRA
  98/100. La durata complessiva con le guardie sale da 0,890 a 3,185 s.
  L'adattatore adegua la protezione alla DATA ricevuta nella stessa sessione.
- Il test `liveW2300DeepSearchOnContinuousAudio` invia all'adattatore audio
  sintetico con 11 Hz di scarto. Verifica consegna unica del messaggio
  debole e generazione dell'ACK ULTRA soltanto nel caso B. È un caso di
  regressione scelto per distinguere i due percorsi.
- Rigenerando i WAV con le rispettive forme d'onda, il vecchio protocollo
  ha completato 31/38 replay e quello nuovo 38/38. Questa prova comprende
  anche il cambio dell'encoder. Per W2300 coerente servono due estremi
  aggiornati. In presenza di un peer precedente si può negoziare W500
  quando entrambi lo supportano.

### Variante di laboratorio SuperLDPC

Il confronto separato ha sostituito il codice convoluzionale K=7 dei dati
con blocchi SuperLDPC da 77 bit utili e OSD-3, mantenendo la ricerca estesa.
Stessa potenza media, stessi messaggi e semi, durate diverse. Con il seme
523174 e 400 tentativi per punto in ULTRA a −5 dB il K=7 ha ottenuto
271/400 e SuperLDPC 273/400. A −6 dB i risultati sono 158/400 e 162/400.
La differenza interpolata tra le soglie del 50% è inferiore a 0,02 dB,
troppo piccola per concludere che vi sia un vantaggio. A −5 dB il tempo
mediano di decodifica sale da 3,117 a 4,764 ms e il burst da 6,615 a
7,548 s. L'app mantiene il decoder K=7. Il prototipo SuperLDPC rimane
esterno alla build.
