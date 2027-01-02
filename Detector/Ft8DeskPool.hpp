#pragma once

#include "DecodeWorkerScheduling.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace decodium::ft8
{
namespace desk_pool_detail
{
inline thread_local int currentLane = -1;
}

inline int deskPoolLane () noexcept
{
  return std::max (0, desk_pool_detail::currentLane);
}

// One foreground lane plus persistent helpers. Scratch belongs to the
// calling operation, never to the pool. Reentrant calls run inline on the
// same lane. Independent callers can safely share a pool.
class Ft8DeskPool
{
  // Borrow the callback until end(). Busy or nested invocations finish
  // inline instead of blocking another owner or oversubscribing helpers.
  class Batch
  {
  public:
    Batch () = default;
    Batch (Batch const&) = delete;
    Batch& operator= (Batch const&) = delete;
    ~Batch () { end (); }

    template<class F>
    void begin (Ft8DeskPool& pool, int requested, F& task)
    {
      if (desk_pool_detail::currentLane >= 0) return;
      if (requested > 1)
        {
          lease_ = std::unique_lock<std::mutex> (pool.batchMutex_, std::try_to_lock);
          if (lease_.owns_lock ())
            {
              std::unique_lock<std::mutex> lock (pool.mutex_);
              pool.configure (requested);
              pool.task_ = &task;
              pool.invoke_ = [] (void* ptr, int lane) noexcept {
                (*static_cast<F*> (ptr)) (lane);
              };
              pool.pending_ = pool.active_;
              ++pool.generation_;
              pool_ = &pool;
              lock.unlock ();
              pool.work_.notify_all ();
            }
        }
      caller_ = true;
      desk_pool_detail::currentLane = 0;
    }

    void end () noexcept
    {
      if (!caller_) return;
      if (pool_)
        {
          std::unique_lock<std::mutex> lock (pool_->mutex_);
          pool_->done_.wait (lock, [&] { return pool_->pending_ == 0; });
          pool_->task_ = nullptr;
          pool_ = nullptr;
          lock.unlock ();
          lease_.unlock ();
        }
      desk_pool_detail::currentLane = -1;
      caller_ = false;
    }

  private:
    Ft8DeskPool* pool_ {};
    std::unique_lock<std::mutex> lease_;
    bool caller_ {};
  };

public:
  static constexpr int maxThreads = 4;
  Ft8DeskPool () = default;
  Ft8DeskPool (Ft8DeskPool const&) = delete;
  Ft8DeskPool& operator= (Ft8DeskPool const&) = delete;

  ~Ft8DeskPool ()
  {
    {
      std::lock_guard<std::mutex> lock (mutex_);
      stopping_ = true;
    }
    work_.notify_all ();
    for (int i = 0; i < created_; ++i) workers_[i]->wait ();
  }

  // Workers claim a single candidate at a time. Join before returning.
  template<class F>
  void run (int threads, int count, F&& fn)
  {
    if (count < 1) return;
    std::atomic<unsigned> next {0};
    std::array<std::exception_ptr, maxThreads> errors {};
    auto const total = static_cast<unsigned> (count);
    auto execute = [&] (int lane) noexcept {
      try
        {
          for (;;)
            {
              auto const i = next.fetch_add (1, std::memory_order_relaxed);
              if (i >= total) break;
              fn (static_cast<int> (i));
            }
        }
      catch (...)
        {
          errors[lane] = std::current_exception ();
          next.store (total, std::memory_order_relaxed);
        }
    };
    Batch batch;
    batch.begin (*this, std::min (threads, count), execute);
    execute (deskPoolLane ());
    batch.end ();
    for (auto const& error : errors)
      if (error) std::rethrow_exception (error);
  }

  // One owner starts, consumes and stops the pipeline on the same thread.
  // Reserve job zero for that owner. Workers prepare later indices while
  // the owner validates earlier ones. stop() drains in-flight callbacks,
  // so their captures must remain alive through stop() or destruction.
  class Pipeline
  {
  public:
    static constexpr int capacity = 4 * maxThreads * 2; // Four waves, two captures per candidate.
    Pipeline () = default;
    Pipeline (Pipeline const&) = delete;
    Pipeline& operator= (Pipeline const&) = delete;
    ~Pipeline () { stop (); }

    template<class F>
    void start (Ft8DeskPool& pool, int threads, int count, F&& fn)
    {
      stop ();
      if (count < 1) return;
      if (count > capacity) throw std::length_error ("Too many FT8 pipeline jobs");
      fn_ = std::forward<F> (fn);
      next_.store (1, std::memory_order_relaxed);
      std::fill_n (ready_.begin (), count, false);
      std::fill_n (errors_.begin (), count, std::exception_ptr {});
      count_ = count;
      batch_.begin (pool, std::min (threads, count), *this);
    }

    bool take (int index)
    {
      if (index < 0 || index >= count_) return false;
      std::unique_lock<std::mutex> lock (mutex_);
      if (index == 0 && !ready_[0])
        {
          lock.unlock ();
          execute (0);
          lock.lock ();
        }
      while (!ready_[index])
        {
          lock.unlock ();
          bool const worked = help ();
          lock.lock ();
          if (!worked)
            done_.wait (lock, [&] { return ready_[index]; });
        }
      if (errors_[index]) std::rethrow_exception (errors_[index]);
      return true;
    }

    void stop () noexcept
    {
      if (!count_) return;
      next_.store (count_, std::memory_order_relaxed);
      batch_.end ();
      count_ = 0;
      fn_ = {};
    }

  private:
    friend class Batch;
    void operator() (int) noexcept { while (help ()) {} }

    bool help () noexcept
    {
      int const index = next_.fetch_add (1, std::memory_order_relaxed);
      if (index >= count_) return false;
      execute (index);
      return true;
    }

    void execute (int index) noexcept
    {
      try { fn_ (index); }
      catch (...) { errors_[index] = std::current_exception (); }
      std::lock_guard<std::mutex> lock (mutex_);
      ready_[index] = true;
      done_.notify_one ();
    }

    Batch batch_;
    std::mutex mutex_;
    std::condition_variable done_;
    std::function<void (int)> fn_;
    std::array<bool, capacity> ready_ {};
    std::array<std::exception_ptr, capacity> errors_ {};
    std::atomic<int> next_ {0};
    int count_ {};
  };

private:
  // QThread lets us match the decoder stack on every supported desktop.
  // In particular, std::thread on macOS defaults to a much smaller stack.
  class Worker final : public QThread
  {
  public:
    Worker (Ft8DeskPool& pool, int lane, std::uint64_t generation)
      : pool_ (pool), lane_ (lane), seen_ (generation)
    {
#if defined(Q_OS_LINUX)
      setStackSize (16 * 1024 * 1024);
#else
      setStackSize (8 * 1024 * 1024);
#endif
    }

    void run () override
    {
      decodium::decode::applyCurrentDecodeWorkerPriority ();
      desk_pool_detail::currentLane = lane_;
      std::unique_lock<std::mutex> lock (pool_.mutex_);
      for (;;)
        {
          pool_.work_.wait (lock, [&] { return pool_.stopping_ || seen_ != pool_.generation_; });
          if (pool_.stopping_) return;
          seen_ = pool_.generation_;
          if (lane_ > pool_.active_) continue;
          auto* task = pool_.task_;
          auto const invoke = pool_.invoke_;
          lock.unlock ();
          invoke (task, lane_);
          lock.lock ();
          if (--pool_.pending_ == 0) pool_.done_.notify_one ();
        }
    }

  private:
    Ft8DeskPool& pool_;
    int lane_;
    std::uint64_t seen_;
  };

  void configure (int requested)
  {
    requested = std::clamp (requested, 1, maxThreads);
    while (created_ < requested - 1)
      {
        try
          {
            auto worker = std::make_unique<Worker> (*this, created_ + 1, generation_);
            worker->start ();
            if (!worker->isRunning ()) break;
            workers_[created_++] = std::move (worker);
          }
        catch (...)
          {
            // A constrained host can finish with the lanes already running.
            break;
          }
      }
    active_ = std::min (created_, requested - 1);
  }

  std::array<std::unique_ptr<Worker>, maxThreads - 1> workers_;
  std::mutex batchMutex_, mutex_;
  std::condition_variable work_, done_;
  std::uint64_t generation_ {};
  int created_ {}, active_ {}, pending_ {};
  bool stopping_ {};
  void* task_ {};
  void (*invoke_) (void*, int) noexcept {};
};

inline Ft8DeskPool& deskPool ()
{
  static Ft8DeskPool instance;
  return instance;
}
}
