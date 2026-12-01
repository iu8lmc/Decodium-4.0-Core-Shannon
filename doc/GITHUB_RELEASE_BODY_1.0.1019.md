# Decodium 4 FT2 1.0.1019

## English (UK)

Release 1.0.1019 is the iu8lmc fork build of 1.0.1018 with two fixes to the
Settings window.

- **Settings window can be resized again:** the Setup dialog is a modal popup
  as large as its window; it covered the resize handles at the window edges
  and discarded the mouse events outside itself, so the window could not be
  resized. A size saved when the window was small (for example 1107 × 560,
  where the Radio page is wider than the window and its right part cannot be
  reached) stayed forever. The handles now sit inside the popup: drag an edge
  or a corner to resize.
- **FlexRadio in the Radio tab:** a **FlexRadio** button now sits next to
  Hamlib, TCI, OmniRig and Cat4OM in the Backend row. It is not a CAT backend
  but a network radio, so it is lit while the FlexRadio is in use and a click
  opens the FlexRadio window, where the radio is chosen. A line under the row
  shows the link status and any warning while a FlexRadio is connected or in
  use.
- The Backend buttons wrap onto a second line instead of running past the
  right edge of the page.
- Everything in 1.0.1018 is included. The previously reported Hound/SuperFox
  RR73 issue remains open.

## Italiano

La release 1.0.1019 è la build del fork iu8lmc della 1.0.1018 con due
correzioni alla finestra delle Impostazioni.

- **La finestra delle Impostazioni si ridimensiona di nuovo:** il dialogo
  Setup è un popup modale grande quanto la sua finestra; copriva le maniglie
  di ridimensionamento sui bordi e scartava il mouse fuori da sé, quindi la
  finestra non si poteva ridimensionare. Una misura salvata quando la finestra
  era piccola (per esempio 1107 × 560, dove la pagina Radio è più larga della
  finestra e la sua parte destra non si raggiunge) restava per sempre. Ora le
  maniglie stanno dentro il popup: trascina un bordo o un angolo per
  ridimensionare.
- **FlexRadio nella scheda Radio:** un pulsante **FlexRadio** affianca ora
  Hamlib, TCI, OmniRig e Cat4OM nella riga Backend. Non è un backend CAT ma
  una radio in rete: è acceso quando il FlexRadio è in uso e un clic apre la
  finestra FlexRadio, dove si sceglie la radio. Una riga sotto i pulsanti
  mostra lo stato del collegamento e gli eventuali avvisi mentre un FlexRadio
  è collegato o in uso.
- I pulsanti del Backend vanno a capo su una seconda riga invece di uscire dal
  bordo destro della pagina.
- Tutto ciò che c'è nella 1.0.1018 è incluso. Il problema Hound/SuperFox RR73
  precedentemente segnalato rimane aperto.
