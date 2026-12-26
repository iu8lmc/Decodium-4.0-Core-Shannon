# Decodium 4 FT2 1.0.1022

## English (UK)

Release 1.0.1022 is the iu8lmc fork build of 1.0.1021 with a fix to the
transmission through the native FlexRadio connection, found in a fourth test on
a real FLEX-8600 (the transmission looked "nervous", with a lot of movement,
while the same radio through TCI was clean).

- **Even transmit stream:** a DAX packet lasts 5.33 ms. The thread that sends
  them waited 2 ms on a standard wait, which on Windows lasts about 15.6 ms
  (the system timer resolution, which a program can no longer rely on since
  Windows 10 2004 when its window is not in the foreground). Measured on a test
  radio, one interval in five lasted more than 15 ms and the other packets
  went out in bursts, so the radio received 16 ms bursts instead of an even
  stream. The thread now waits on a high resolution timer in steps of 1 ms and
  runs one step above normal priority (with the decoder threads at full load a
  normal thread could stay still for 100 ms). Intervals over 15 ms in the same
  measurement: from 228 out of 1107 to 1 (the last short packet of the
  transmission).
- **The log tells how each transmission went:** at the end of every
  transmission the FlexRadio log (`decodium-flex*.log`) gets a line with the
  packets sent, the peak of the audio, the longest interval between two
  packets and when it happened, the number of pauses over 15 ms, the late ticks
  and the DAX TX gain. If a transmission still looks wrong, that line says
  whether the stream was even and at what level the audio left.
- Everything in 1.0.1021 is included. The previously reported Hound/SuperFox
  RR73 issue remains open.

## Italiano

La release 1.0.1022 è la build del fork iu8lmc della 1.0.1021 con una
correzione alla trasmissione dal collegamento nativo con i FlexRadio, trovata
in una quarta prova su una FLEX-8600 vera (la trasmissione risultava
"nervosa", con molti movimenti, mentre la stessa radio via TCI era pulita).

- **Flusso di trasmissione regolare:** un pacchetto DAX dura 5,33 ms. Il
  thread che li manda aspettava 2 ms con un'attesa normale, che su Windows
  dura in pratica 15,6 ms (la risoluzione del timer di sistema, su cui un
  programma non può più contare da Windows 10 2004 quando la sua finestra non
  è in primo piano). Misurato su una radio di prova, un intervallo su cinque
  durava più di 15 ms e gli altri pacchetti partivano in raffica: la radio
  riceveva raffiche da 16 ms invece di un flusso regolare. Ora il thread
  aspetta su un timer ad alta risoluzione a passi di 1 ms e gira un gradino
  sopra la priorità normale (con i thread del decoder a pieno carico un thread
  normale poteva restare fermo anche 100 ms). Intervalli oltre 15 ms nella
  stessa misura: da 228 su 1107 a 1 (l'ultimo pacchetto corto della
  trasmissione).
- **Il registro racconta come è andata ogni trasmissione:** a fine di ogni
  trasmissione il registro FlexRadio (`decodium-flex*.log`) riporta una riga
  con i pacchetti mandati, il picco dell'audio, l'intervallo massimo fra due
  pacchetti e quando è avvenuto, le pause oltre 15 ms, i giri in ritardo e il
  guadagno DAX TX. Se una trasmissione risulta ancora sbagliata, quella riga
  dice se il flusso era regolare e a che livello è partito l'audio.
- Tutto ciò che c'è nella 1.0.1021 è incluso. Il problema Hound/SuperFox RR73
  precedentemente segnalato rimane aperto.
