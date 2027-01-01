// -*- Mode: C++ -*-
#ifndef FT4DECODEWORKER_HPP
#define FT4DECODEWORKER_HPP

#include <QObject>
#include <QByteArray>
#include <QStringList>
#include <QVector>
#include <atomic>
#include <cstdint>
#include <memory>

namespace decodium
{
namespace ft4
{

// Stops the asynchronous hash-seed worker before Qt application teardown.
void shutdownHashSeedWorker ();
// Suspend background log scanning on mode changes; the worker can resume.
void setHashSeedWorkEnabled (bool enabled);

struct DecodeRequest
{
  quint64 serial {0};
  QVector<short> audio;
  int nutc {0};
  int nqsoprogress {0};
  int nfqso {0};
  int nfa {0};
  int nfb {0};
  int ndepth {1};
  int threadCount {1};
  int lapcqonly {0};
  int ncontest {0};
  QByteArray mycall;
  QByteArray hiscall;
  qint64 dialHz {0};
  // Not an ordinary decode: search the slot decoded last once more, without the
  // signals already found, for at most this long.
  int secondSearchMs {0};
};

class FT4DecodeWorker final : public QObject
{
  Q_OBJECT

public:
  explicit FT4DecodeWorker (QObject * parent = nullptr);
  ~FT4DecodeWorker () override;

  void decode (DecodeRequest const& request);
  void markLatestDecodeSerial (quint64 serial);
  void beginShutdown ();

Q_SIGNALS:
  void decodeReady (quint64 serial, QStringList rows);
  void primeRecovery (QString utc, QString message, int snr, double dt, int hz, double quality, bool combined);

private:
  struct HeardSlot;
  void searchAgain (DecodeRequest const& request);

  std::unique_ptr<HeardSlot> m_heard;   // used only by the thread of the worker
  long long m_dialHz {0};
  std::atomic<quint64> m_latestDecodeSerial {0};
  std::atomic<std::uint64_t> m_cancelGeneration {0};
  std::atomic<bool> m_shuttingDown {false};
};

}
}

#endif
