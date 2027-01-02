# Decodium 4 FT2 1.0.1028

## English

### Waterfall and panadapter performance

- Optimised the direct GPU spectrum calculation by reusing Blackman–Harris windowed samples within each compute workgroup. The existing Qt graphics interface and rendering backends are retained.
- Reduced redundant full waterfall texture uploads when the underlying image, ring-buffer position and dimensions have not changed. Cursor and label updates can reuse the existing texture. Image changes, palette updates and scene-graph reconstruction still refresh it as needed.
- Added handling for texture creation failure and retained recovery when the scene graph or graphics resources are recreated.
- Added reproducible graphics and shader A/B tools, including checks for spectrum values, texture contents, waterfall history, palette, zoom, resizing, reset and renderer fallbacks. The receive profiling tool now supports legacy audio and explicit graphics configurations.

### Measurements and validation

- In isolated compute tests the median GPU time fell from 0.6562 to 0.4212 ms on Apple M4/Metal and from 1.9486 to 1.6326 ms on Intel HD 4000/Vulkan. These measurements do not represent the speed-up of the whole application.
- With the coloured texture fallback, full uploads decreased by about 70% on Metal and 73% on Linux Vulkan in the measured workloads. The average frame interval remained comparable. CPU time fell by approximately 15% in those measured sessions.
- The macOS legacy receiver decoded the same FT8 message in three virtual-audio slots with both Metal and the software fallback. Graphics A/B captures matched across the tested macOS and Linux paths.
- Windows Direct3D 11 and 12 WARP shader comparisons matched all 16,855 checked spectrum bins and the tested textures. Windows application comparisons matched 21 captures across WARP, the coloured texture fallback and Qt Software. WARP and Qt Software use software rendering. A test on a physical Windows GPU remains outstanding.
- The detailed methods, measurements and limitations are documented in `doc/PANADAPTER_WATERFALL_AB.md`.

### Build and distribution

- Improved Linux packaging compatibility by fetching the current Ubuntu libtiff5 package.
- Made the Windows Qt 6.11 build cache available on the default branch and refreshed it twice weekly to reduce unnecessary Qt source builds.

## Italiano

### Prestazioni di waterfall e panadapter

- Ottimizzato il calcolo diretto dello spettro sulla GPU riutilizzando i campioni pesati con la finestra Blackman–Harris all'interno di ogni gruppo di lavoro. L'interfaccia grafica Qt e i backend di rendering esistenti sono mantenuti.
- Ridotti i caricamenti completi della texture del waterfall quando immagine, posizione nel buffer circolare e dimensioni restano invariati. Gli aggiornamenti di cursori ed etichette possono riutilizzare la texture. Nuove immagini, cambi di palette e ricostruzioni della scena continuano ad aggiornarla quando necessario.
- Aggiunta la gestione del fallimento nella creazione della texture e mantenuto il recupero quando la scena grafica o le risorse vengono ricreate.
- Aggiunti strumenti A/B riproducibili per grafica e shader, con controlli su valori dello spettro, texture, storico del waterfall, palette, zoom, ridimensionamento, reset e percorsi di ripiego. Lo strumento di profilazione della ricezione supporta il backend legacy e configurazioni grafiche esplicite.

### Misure e verifiche

- Nei test isolati del calcolo, il tempo GPU mediano è sceso da 0,6562 a 0,4212 ms su Apple M4/Metal e da 1,9486 a 1,6326 ms su Intel HD 4000/Vulkan. Queste misure riguardano il calcolo e non quantificano la velocità dell'intera applicazione.
- Nel ripiego a texture colorata, i caricamenti completi sono diminuiti di circa il 70% su Metal e del 73% su Linux Vulkan nei carichi misurati. L'intervallo medio tra i frame è rimasto comparabile. Il tempo CPU è diminuito di circa il 15% nelle sessioni indicate.
- Il ricevitore legacy macOS ha decodificato lo stesso messaggio FT8 in tre slot tramite audio virtuale, sia con Metal sia con il ripiego software. Le catture grafiche A/B coincidono sui percorsi macOS e Linux verificati.
- I confronti dello shader Windows Direct3D 11 e 12 con WARP hanno prodotto gli stessi 16.855 bin dello spettro e le stesse texture verificate. I confronti dell'app Windows hanno prodotto 21 catture identiche tra WARP, ripiego a texture colorata e Qt Software. WARP e Qt Software usano il rendering software. Resta da eseguire una prova su GPU Windows fisica.
- Metodi, misure e limiti sono documentati in `doc/PANADAPTER_WATERFALL_AB.md`.

### Build e distribuzione

- Migliorata la compatibilità del pacchetto Linux scaricando il pacchetto Ubuntu libtiff5 corrente.
- Resa disponibile sul branch principale la cache Windows di Qt 6.11, con aggiornamento due volte alla settimana per ridurre le ricompilazioni di Qt dai sorgenti.
