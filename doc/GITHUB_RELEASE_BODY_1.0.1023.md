# Decodium 4 FT2 1.0.1023

## English (UK)

Release 1.0.1023 is the iu8lmc fork build of 1.0.1022 with a dedicated control
panel for FlexRadio, for whoever drives a FlexRadio from Decodium.

- **FlexRadio controls window:** the controls of the radio through the
  SmartSDR API, on the same connection as the audio and without SmartSDR CAT.
  It appears only with a FlexRadio connected: main menu **FlexRadio -
  controls...**, a click on the FLEX entry of the status bar when the radio is
  in use, or the **Controls...** button of the connection window.
  - **Transmit:** RF power and tune power; live forward and reflected power,
    SWR, ALC, PA temperature and supply voltage; antenna tuner (tune, bypass,
    status); compander and speech processor (best off for digital modes), DAX
    TX gain, transmit profile and transmit antenna; Decodium's TUNE button.
  - **Receive:** S meter, mode, RX antenna, tuning step, filter (two sliders
    and the usual presets), AGC mode, threshold and off level; NB, WNB, NR,
    ANF, APF and squelch with their levels; RIT and XIT.
  - **Audio and radio:** slice level and mute, DAX RX gain, line out and
    headphones; model, firmware, serial number and address.
- **How it behaves:** a new value shows at once; if the radio refuses the
  command the previous value comes back and the reason is written in the
  panel. A dragged slider sends the last value, at most every 40 ms, and the
  radio's echo does not pull it back while it moves. What is changed from
  SmartSDR shows in the panel.
- **Not verified on a real radio yet:** the command syntax comes from the
  SmartSDR API documentation; the values of the antenna tuner status and the
  scale of the volt, temperature and SWR meters are not documented there, so
  the panel reads them from the range the radio declares and shows the raw
  text of a status it does not know. The log of the dialogue with the radio
  (`decodium-flex*.log`) says which commands a radio refused. The newest noise
  reductions (NRL, NRS, ANFL, RNN), panadapter and waterfall controls, TNF,
  CWX and memories are not in the panel.
- Everything in 1.0.1022 is included. The previously reported Hound/SuperFox
  RR73 issue remains open.

## Italiano

La release 1.0.1023 è la build del fork iu8lmc della 1.0.1022 con un pannello
di controllo dedicato al FlexRadio, per chi gestisce un FlexRadio da Decodium.

- **Finestra dei controlli FlexRadio:** i controlli della radio tramite l'API
  SmartSDR, sulla stessa connessione dell'audio e senza SmartSDR CAT. Compare
  solo con un FlexRadio collegato: menu principale **FlexRadio -
  controlli...**, un clic sulla voce FLEX della barra di stato quando la radio
  è in uso, oppure il pulsante **Controlli...** della finestra del
  collegamento.
  - **Trasmissione:** potenza RF e potenza di tune; potenza diretta e
    riflessa, SWR, ALC, temperatura del PA e tensione di alimentazione dal
    vivo; accordatore d'antenna (accorda, bypass, stato); compander e
    processore vocale (meglio spenti per i modi digitali), guadagno DAX TX,
    profilo e antenna di trasmissione; il pulsante TUNE di Decodium.
  - **Ricezione:** S-meter, modo, antenna RX, passo di sintonia, filtro (due
    cursori e i valori usuali), AGC (modo, soglia, livello spento); NB, WNB,
    NR, ANF, APF e squelch con i loro livelli; RIT e XIT.
  - **Audio e radio:** livello e mute della slice, guadagno DAX RX, uscita
    linea e cuffia; modello, firmware, numero di serie e indirizzo.
- **Come si comporta:** il valore nuovo si vede subito; se la radio rifiuta il
  comando torna il valore di prima e il motivo è scritto nel pannello. Un
  cursore trascinato manda l'ultimo valore, al massimo ogni 40 ms, e l'eco
  della radio non lo riporta indietro mentre lo muovi. Quello che si cambia da
  SmartSDR si vede nel pannello.
- **Non ancora verificato su una radio vera:** la sintassi dei comandi viene
  dalla documentazione dell'API SmartSDR; i valori dello stato
  dell'accordatore e la scala dei meter di volt, temperatura e SWR non vi sono
  documentati, quindi il pannello li legge dall'intervallo che la radio
  dichiara e mostra il testo grezzo di uno stato che non conosce. Il registro
  del dialogo con la radio (`decodium-flex*.log`) dice quali comandi una radio
  ha rifiutato. Le riduzioni di rumore più recenti (NRL, NRS, ANFL, RNN), i
  controlli di panadapter e waterfall, TNF, CWX e le memorie non sono nel
  pannello.
- Tutto ciò che c'è nella 1.0.1022 è incluso. Il problema Hound/SuperFox RR73
  precedentemente segnalato rimane aperto.
