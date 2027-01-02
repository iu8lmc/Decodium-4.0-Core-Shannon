#ifndef DECODIUM_QT_WORKER_THREAD_HPP
#define DECODIUM_QT_WORKER_THREAD_HPP

#include <QThread>

#include <exception>
#include <functional>
#include <memory>
#include <system_error>
#include <utility>

namespace decodium
{

// Drop-in for std::thread where the code running on it touches Qt.
//
// With an emulated-TLS Qt (the MSYS2 mingw64 packages) a std::thread that both
// uses Qt and owns a thread_local with a destructor crashes when it ends: the
// thread's TLS block is freed first, then Qt6Core reads its thread data from it
// and dereferences null. A QThread clears that data by itself before ending.
class QtWorkerThread final
{
public:
  QtWorkerThread () = default;

  explicit QtWorkerThread (std::function<void ()> body)
    : m_thread {QThread::create (std::move (body))}
  {
    m_thread->start ();
    if (!m_thread->isRunning () && !m_thread->isFinished ())
      {
        m_thread.reset ();
        throw std::system_error (std::make_error_code (std::errc::resource_unavailable_try_again));
      }
  }

  QtWorkerThread (QtWorkerThread&&) noexcept = default;

  QtWorkerThread& operator= (QtWorkerThread&& other) noexcept
  {
    // As with std::thread, replacing a running thread is a programming error.
    if (m_thread) std::terminate ();
    m_thread = std::move (other.m_thread);
    return *this;
  }

  ~QtWorkerThread ()
  {
    if (m_thread) std::terminate ();
  }

  bool joinable () const { return static_cast<bool> (m_thread); }
  bool isCurrentThread () const { return m_thread && QThread::currentThread () == m_thread.get (); }

  void join ()
  {
    m_thread->wait ();
    m_thread.reset ();
  }

private:
  std::unique_ptr<QThread> m_thread;
};

}

#endif
