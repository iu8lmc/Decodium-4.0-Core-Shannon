## English

Decodium 4.0 1.0.1068 builds on 1.0.1067 with improvements to radio control, transmission timing, decoding and the user interface.

- **Signal RX** now has a configurable column menu in both the docked and detached panels. Columns can be shown, hidden, reordered and resized, preferences are saved, and the newest decodes can be placed at the top. Distance and azimuth remain visible in narrow panels. Direct replies with a valid locator now display the sender's distance and bearing.
- **CAT control** improves automatic serial configuration and radio detection, including default line settings, connection diagnostics and a clearer suggestion to check that the radio is powered on. Connection and sharing operations have been made more responsive, with non-blocking notifications.
- **FT8 transmission timing** allows a late start within the current slot, using the audio corresponding to the remaining time and respecting the slot boundary.
- **Fox combined replies** identify the transmitting station correctly when one transmission contains an RR73 and a report to two different recipients. Double-click selection follows the transmitting station.
- **CW** includes decoder and control improvements for tone readings and transmission handling.
- **Logging** reduces repetitive SNR diagnostic output.
- **Packaging** uses one macOS DMG per architecture and no longer publishes separate checksum text files for the Linux and macOS packages.
- Additional regression coverage checks CAT handling, timing, CW, message parsing, Signal RX columns and locator geometry.

Distance and bearing require valid station and received locators. Hardware behaviour depends on the radio and its configuration.

## Italiano

Decodium 4.0 1.0.1068 aggiorna la versione 1.0.1067 con miglioramenti al controllo radio, ai tempi di trasmissione, alla decodifica e all'interfaccia.

- **Signal RX** dispone del menu di configurazione delle colonne nel pannello integrato e nella finestra separata. Le colonne possono essere mostrate, nascoste, riordinate e ridimensionate. Le preferenze vengono salvate ed è possibile visualizzare le decodifiche più recenti in alto. Distanza e azimut restano visibili anche nei pannelli stretti. Le risposte dirette con locatore valido mostrano distanza e direzione del mittente.
- **Controllo CAT** migliora la configurazione seriale automatica e il rilevamento della radio, comprese le impostazioni predefinite delle linee, la diagnostica e il suggerimento di verificare che la radio sia accesa. Le operazioni di connessione e condivisione sono più reattive, con avvisi non bloccanti.
- **Tempi di trasmissione FT8** consentono una partenza tardiva nello slot corrente, utilizzando l'audio corrispondente al tempo restante e rispettando il limite dello slot.
- **Risposte combinate Fox** identificano correttamente la stazione che trasmette quando un unico messaggio contiene RR73 e un rapporto per due destinatari. Il doppio clic seleziona la stazione trasmittente.
- **CW** comprende miglioramenti al decodificatore e al controllo della lettura del tono e della trasmissione.
- **Log** riduce i messaggi diagnostici SNR ripetitivi.
- **Pacchetti** prevedono un solo DMG macOS per architettura e non pubblicano più file di testo separati per i checksum dei pacchetti Linux e macOS.
- Sono stati aggiunti controlli di regressione per CAT, temporizzazione, CW, interpretazione dei messaggi, colonne Signal RX e calcolo delle distanze.

Distanza e azimut richiedono locatori validi per la stazione locale e quella ricevuta. Il comportamento dell'hardware dipende dalla radio e dalla sua configurazione.
