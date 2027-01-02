#pragma once

#include "Transceiver/Transceiver.hpp"
#include <QMutex>
#include <QMutexLocker>
#include <QTimer>
#include <atomic>
#include <functional>
#include <memory>

// The manager writes requested state on the GUI thread. The watchdog reads
// the latest request on the CAT worker, never the older PTT-ON snapshot.
class CatPttWatchdogState
{
public:
    void update(Transceiver::TransceiverState const& state)
    {
        QMutexLocker lock(&mutex_);
        latest_ = state;
    }

    bool takeOff(std::atomic<quint64>& generation, quint64 ticket,
                 Transceiver::TransceiverState& state)
    {
        QMutexLocker lock(&mutex_);
        quint64 expected = ticket;
        if (!generation.compare_exchange_strong(expected, ticket + 1)) return false;
        forcedOff_.store(true, std::memory_order_release);
        state = latest_;
        state.ptt(false);
        return true;
    }

    bool forcedOff() const { return forcedOff_.load(std::memory_order_acquire); }
    void beginPtt(std::atomic<quint64>& generation)
    {
        QMutexLocker lock(&mutex_);
        ++generation;
        forcedOff_.store(false, std::memory_order_release);
    }

private:
    QMutex mutex_;
    Transceiver::TransceiverState latest_;
    std::atomic<bool> forcedOff_ {false};
};

inline void scheduleCatPttWatchdog(
    QObject* context, int waitMs,
    std::shared_ptr<CatPttWatchdogState> const& snapshot,
    std::shared_ptr<std::atomic<quint64>> const& generation,
    quint64 ticket,
    std::function<void(Transceiver::TransceiverState)> release)
{
    QTimer::singleShot(waitMs, Qt::PreciseTimer, context, [snapshot, generation, ticket, release = std::move(release)] {
        Transceiver::TransceiverState off;
        if (snapshot->takeOff(*generation, ticket, off)) release(std::move(off));
    });
}
