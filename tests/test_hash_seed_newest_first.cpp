// Refresh dei semi FT4 (Detector/HashSeedNewestFirst.hpp): leggendo dal file
// piu' importante e fermandosi a fila piena si deve ottenere la stessa fila
// della lettura di tutti i file, dal meno al piu' importante.
#include "Detector/HashSeedNewestFirst.hpp"

#include <QRandomGenerator>
#include <QtTest>

#include <deque>
#include <vector>

namespace
{
  using Tokens = std::vector<int>;

  // La fila del refresh: tiene gli ultimi `keep` elementi.
  std::deque<int> lastOf (std::vector<Tokens> const& files, std::vector<int> const& order,
                          std::size_t keep)
  {
    std::deque<int> queue;
    for (int const index : order)
      {
        for (int const token : files[static_cast<std::size_t> (index)])
          {
            queue.push_back (token);
            if (queue.size () > keep)
              {
                queue.pop_front ();
              }
          }
      }
    return queue;
  }

  std::vector<int> allIndices (int count)
  {
    std::vector<int> order;
    for (int i = 0; i < count; ++i)
      {
        order.push_back (i);
      }
    return order;
  }
}

class TestHashSeedNewestFirst : public QObject
{
  Q_OBJECT

private:
  std::vector<int> run (std::vector<Tokens> const& files, std::size_t keep,
                        std::vector<Tokens>& perFile, std::vector<int>* readOrder = nullptr,
                        int maxFiles = 1000, std::vector<bool> const& readable = {})
  {
    return decodium::hash_seed::read_newest_first (
        static_cast<int> (files.size ()), keep, perFile,
        [&] (int index, Tokens& tokens) {
          if (readOrder)
            {
              readOrder->push_back (index);
            }
          if (!readable.empty () && !readable[static_cast<std::size_t> (index)])
            {
              return false;
            }
          tokens = files[static_cast<std::size_t> (index)];
          return true;
        },
        [maxFiles] (int filesRead) { return filesRead >= maxFiles; });
  }

private slots:
  void sameQueueAsReadingEveryFile ()
  {
    QRandomGenerator rng {20261127};
    int token = 0;
    for (int round = 0; round < 2000; ++round)
      {
        int const fileCount = rng.bounded (0, 8);
        std::size_t const keep = static_cast<std::size_t> (rng.bounded (1, 60));
        std::vector<Tokens> files (static_cast<std::size_t> (fileCount));
        for (auto& file : files)
          {
            int const size = rng.bounded (0, 40);
            for (int i = 0; i < size; ++i)
              {
                file.push_back (++token);
              }
          }
        std::vector<Tokens> perFile;
        std::vector<int> const read = run (files, keep, perFile);
        QCOMPARE (lastOf (perFile, read, keep), lastOf (files, allIndices (fileCount), keep));
      }
  }

  void stopsAsSoonAsTheQueueIsFull ()
  {
    std::vector<Tokens> const files {{1, 2, 3}, {4, 5}, {6, 7, 8, 9}, {10, 11}};
    std::vector<Tokens> perFile;
    std::vector<int> order;
    std::vector<int> const read = run (files, 5, perFile, &order);
    QCOMPARE (order, (std::vector<int> {3, 2}));
    QCOMPARE (read, (std::vector<int> {2, 3}));
    QCOMPARE (lastOf (perFile, read, 5), (std::deque<int> {7, 8, 9, 10, 11}));
  }

  void aStopLeavesOutTheLeastImportantFiles ()
  {
    // Il limite di tempo dopo due file: restano fuori i primi della lista.
    std::vector<Tokens> const files {{1}, {2}, {3}, {4}};
    std::vector<Tokens> perFile;
    std::vector<int> const read = run (files, 100, perFile, nullptr, 2);
    QCOMPARE (read, (std::vector<int> {2, 3}));
  }

  void unreadableFilesAreSkipped ()
  {
    std::vector<Tokens> const files {{1, 2}, {3, 4}, {5, 6}};
    std::vector<Tokens> perFile;
    std::vector<int> const read = run (files, 3, perFile, nullptr, 1000, {true, true, false});
    QCOMPARE (read, (std::vector<int> {0, 1}));
    QCOMPARE (lastOf (perFile, read, 3), (std::deque<int> {2, 3, 4}));
  }

  void noFiles ()
  {
    std::vector<Tokens> perFile {{1}};
    QVERIFY (run ({}, 5, perFile).empty ());
    QVERIFY (perFile.empty ());
  }
};

QTEST_APPLESS_MAIN (TestHashSeedNewestFirst)
#include "test_hash_seed_newest_first.moc"
