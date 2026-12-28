#include "Detector/Ft8DeskPool.hpp"

#include <QCoreApplication>
#include <QSemaphore>

#include <array>
#include <atomic>
#include <thread>

namespace
{
using decodium::ft8::Ft8DeskPool;
using decodium::ft8::deskPoolLane;

void require (bool ok, char const* message)
{
  if (!ok) qFatal ("FT8 desktop pool: %s", message);
}

void checkReuse (Ft8DeskPool& pool)
{
  // Thread IDs can be recycled. A per-thread token detects replacement.
  static std::atomic<int> nextToken {0};
  std::array<int, 4> tokens {};
  for (int width : {4, 1, 2, 3, 4})
    {
      QSemaphore gate;
      std::atomic<int> arrived {0};
      pool.run (width, width, [&] (int) {
        int const lane = deskPoolLane ();
        require (lane >= 0 && lane < width, "lane outside requested team");
        // Force one job per lane even on a single-core runner.
        if (++arrived == width) gate.release (width);
        require (gate.tryAcquire (1, 5000), "incomplete team");
        static thread_local int const token = ++nextToken;
        if (!tokens[lane]) tokens[lane] = token;
        require (tokens[lane] == token, "worker replaced after resizing");

        int nested = 0;
        pool.run (4, 3, [&] (int) {
          require (deskPoolLane () == lane, "nested work changed scratch lane");
          ++nested;
        });
        require (nested == 3, "missing nested work");
      });
      require (arrived == width, "missing lane");
    }
}

void checkPipeline (Ft8DeskPool& pool)
{
  std::array<int, 16> results {};
  QSemaphore later;
  Ft8DeskPool::Pipeline jobs;
  jobs.start (pool, 4, 16, [&] (int i) {
    // At least one later job must complete its write before job zero.
    if (!i) require (later.tryAcquire (1, 5000), "no parallel progress");
    results[i] = i + 1;
    if (i) later.release ();
  });
  for (int i = 0; i < 16; ++i)
    require (jobs.take (i) && results[i] == i + 1, "wrong ordered result");
  jobs.stop ();

  // With one lane only the consumed prefix can have run.
  int calls = 0;
  jobs.start (pool, 1, 16, [&] (int) { ++calls; });
  require (jobs.take (0) && jobs.take (0), "repeated take failed");
  jobs.stop ();
  require (calls == 1 && !jobs.take (1), "cancelled suffix escaped");

  // Stop must drain outstanding callbacks before storage can be reused.
  std::atomic<int> running {0};
  for (int pass = 0; pass < 32; ++pass)
    {
      jobs.start (pool, 4, 16, [&] (int) {
        ++running;
        std::this_thread::yield ();
        --running;
      });
      require (jobs.take (0), "restart after cancellation failed");
      jobs.stop ();
      require (running == 0, "callback still active after stop");
    }
}

void checkConcurrency (Ft8DeskPool& pool)
{
  auto stress = [&] {
    for (int pass = 0; pass < 64; ++pass)
      {
        std::array<std::atomic<int>, 37> visits;
        for (auto& v : visits) v.store (0);
        pool.run (1 + pass % 4, 37, [&] (int i) {
          require (i >= 0 && i < 37, "bad job index");
          ++visits[i];
        });
        for (auto& v : visits) require (v == 1, "missing or duplicate job");
      }
  };

  // Hold a lease while another caller runs. Waiting for the first caller
  // would deadlock. The second caller must be able to finish inline.
  Ft8DeskPool::Pipeline owner;
  owner.start (pool, 4, 8, [] (int) {});
  std::thread other (stress);
  other.join ();
  owner.stop ();

  std::thread peer (stress);
  stress ();
  peer.join ();
}
}

int main (int argc, char** argv)
{
  QCoreApplication app (argc, argv);
  Ft8DeskPool pool;
  checkReuse (pool);
  checkPipeline (pool);
  checkConcurrency (pool);
  return 0;
}
