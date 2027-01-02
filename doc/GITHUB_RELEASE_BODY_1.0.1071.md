## English

Decodium 4.0 1.0.1071 makes better use of the FT8 messages that arrive late and checks that a FlexRadio really stops transmitting.

- **FT8, late answer (#158)**: when the answer of the station being worked is read after our transmission has started, it now prepares the right message for the next turn. Before, it was shown and then ignored, and the old message was sent once more. The transmission already on the air does not change.
- **FT8, slow decodes (#159)**: the rows found by the long searches appear as they are found instead of all together at the end. On 24 recorded periods they came 1.3 seconds sooner in the deep search and 5.8 seconds sooner in the last one (medians). The total time of the search is the same.
- **FT8, double rows**: a message read clearly takes the place of the same message shown with the question mark.
- **FlexRadio (native connection)**: one second after the end of a transmission Decodium checks that the radio has left transmit. If it has not, the command is repeated up to three times; then a warning suggests checking MOX, VOX, TUNE and the other programs. Another program that is transmitting is not interrupted.
- **Downloads and Decolink**: a repeated or redirected download is no longer lost track of, and an operation of the Decolink audio compression that the language does not guarantee has been corrected.
- **Tests**: many automatic checks no longer depend on the speed of the computer. The SSTV checks pass on Windows, macOS and Linux.

The changes to FT8 and to the FlexRadio were tried with recordings, automatic tests and a simulated radio, not on the air yet: reports are welcome. If a FlexRadio stays in transmit, please send the file `decodium-flex.log`, which now records every attempt.

## Italiano

Decodium 4.0 1.0.1071 sfrutta meglio i messaggi FT8 che arrivano in ritardo e controlla che una FlexRadio smetta davvero di trasmettere.

- **FT8, risposta tardiva (#158)**: quando la risposta della stazione con cui siamo in collegamento viene letta dopo l'inizio della nostra trasmissione, ora prepara il messaggio giusto per il turno successivo. Prima veniva mostrata e poi ignorata, e il vecchio messaggio partiva un'altra volta. La trasmissione già in corso non cambia.
- **FT8, decodifiche lente (#159)**: le righe trovate dalle ricerche lunghe compaiono man mano, invece che tutte insieme alla fine. Su 24 periodi registrati sono arrivate 1,3 secondi prima nella ricerca profonda e 5,8 secondi prima nell'ultima (mediane). La durata totale della ricerca è la stessa.
- **FT8, righe doppie**: un messaggio letto con chiarezza prende il posto dello stesso messaggio mostrato con il punto interrogativo.
- **FlexRadio (collegamento nativo)**: un secondo dopo la fine di una trasmissione Decodium controlla che la radio sia uscita dalla trasmissione. Se non lo è, ripete il comando fino a tre volte; poi un avviso suggerisce di controllare MOX, VOX, TUNE e gli altri programmi. Un altro programma che sta trasmettendo non viene interrotto.
- **Scaricamenti e Decolink**: uno scaricamento ripetuto o reindirizzato non viene più perso di vista, ed è stata corretta un'operazione della compressione audio di Decolink che il linguaggio non garantisce.
- **Test**: molti controlli automatici non dipendono più dalla velocità del computer. I controlli SSTV passano su Windows, macOS e Linux.

Le modifiche a FT8 e FlexRadio sono state provate con registrazioni, test automatici e una radio simulata, non ancora in aria: le segnalazioni sono benvenute. Se una FlexRadio resta in trasmissione, inviateci il file `decodium-flex.log`, che ora registra ogni tentativo.
