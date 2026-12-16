#ifndef DECODIUM_HASH_SEED_NEWEST_FIRST_HPP
#define DECODIUM_HASH_SEED_NEWEST_FIRST_HPP

// Lettura dei log per il refresh dei semi hash FT4.
//
// Il refresh mette in fila i nominativi dei file dal meno al piu' importante e
// ne tiene solo gli ultimi `keep`: i nominativi di un file meno importante
// restano solo se quelli dei file piu' importanti non bastano a riempire la
// fila. Leggendo nell'ordine, il limite di tempo del refresh scattava dopo i
// primi file, cioe' i meno importanti, e quelli piu' importanti (il log vivo,
// il mese corrente) non venivano letti affatto.
//
// read_newest_first legge dal file piu' importante e si ferma appena la fila
// e' piena: il risultato e' lo stesso della lettura di tutti i file, e quando
// scatta il limite di tempo restano fuori i file meno importanti.

#include <cstddef>
#include <vector>

namespace decodium
{
  namespace hash_seed
  {
    // `read (index, tokens)` legge il file `index` (0 = il meno importante) e
    // mette in `tokens` i suoi nominativi nell'ordine del file (bastano gli
    // ultimi `keep`); torna false se non l'ha letto. `stop (filesRead)` dice
    // se fermarsi (tempo, numero di file, chiusura). `Tokens` ha size().
    // Torna gli indici dei file letti, dal meno al piu' importante: rimettendo
    // in fila i loro nominativi in quest'ordine si ottiene la stessa fila
    // della lettura di tutti i file, se nessuno stop e' scattato prima.
    template <typename Tokens, typename Read, typename Stop>
    std::vector<int> read_newest_first (int fileCount, std::size_t keep,
                                        std::vector<Tokens>& perFile,
                                        Read read, Stop stop)
    {
      perFile.clear ();
      perFile.resize (fileCount > 0 ? static_cast<std::size_t> (fileCount) : 0u);
      std::vector<int> readIndices;
      std::size_t gathered = 0;
      for (int i = fileCount - 1; i >= 0; --i)
        {
          if (read (i, perFile[static_cast<std::size_t> (i)]))
            {
              readIndices.insert (readIndices.begin (), i);
              gathered += perFile[static_cast<std::size_t> (i)].size ();
            }
          if (gathered >= keep || stop (static_cast<int> (readIndices.size ())))
            {
              break;
            }
        }
      return readIndices;
    }
  }
}

#endif
