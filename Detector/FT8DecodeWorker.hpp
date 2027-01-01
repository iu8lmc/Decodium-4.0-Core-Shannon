// -*- Mode: C++ -*-
#ifndef FT8DECODEWORKER_HPP
#define FT8DECODEWORKER_HPP

#include <QObject>
#include <QByteArray>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVector>
#include <atomic>
#include <optional>

#include "Decoder/decodedtext.h"

namespace decodium::prime8 { class RetryHelper; }

namespace decodium
{
namespace ft8
{

// Stops the asynchronous hash-seed worker before Qt application teardown.
// The worker uses Qt containers and regular expressions and must not outlive
// the Qt runtime.
void shutdownHashSeedWorker ();
// Suspend background log scanning on mode changes; the worker can resume.
void setHashSeedWorkEnabled (bool enabled);

// Live MyCall hypotheses need recent message TX, not an armed Auto TX,
// tuning, or a stale selected partner. File decoding keeps explicit AP use.
inline bool allowMyCallAp (bool decodingFile, bool transmittingMessage,
                           qint64 lastMessageTxMs, qint64 nowMs)
{
  return decodingFile || transmittingMessage
      || (lastMessageTxMs > 0 && nowMs >= lastMessageTxMs
          && nowMs - lastMessageTxMs < 180000);
}

// Shared by the native and embedded FT8 request producers. A queued
// snapshot retains its original generation even after a mode switch.
inline std::atomic<quint64> primeSession {1};

struct DecodeRequest
{
  quint64 serial {0};
  QVector<short> audio;
  int nqsoprogress {0};
  int nfqso {0};
  int nftx {0};
  int nutc {0};
  int nfa {0};
  int nfb {0};
  int nzhsym {50};
  int ndepth {1};
  int threadCount {1};
  float emedelay {0.0f};
  int ncontest {0};
  bool superFoxEnabled {false};
  int superFoxTolHz {50};
  int nagain {0};
  int lft8apon {0};
  bool apMyCallEnabled {true}; // Offline callers retain explicit AP; live producers snapshot TX eligibility.
  int lmultift8 {0};
  int lapcqonly {0};
  int napwid {50};
  int ldiskdat {0};
  int ncandthin {30};
  int nft8Cycles {1};
  int nft8RxFreqSensitivity {1};
  int maxDecodeMs {0};
  int availableSamples {0};
  bool hasFreshAudio {true};
  bool lowThresholds {false};
  bool subpass {false};
  // Search the slot decoded last once more, without the signals already found:
  // alone, or before the harvest when `subpass` is set too.
  bool secondSearch {false};
  bool supplemental {false};
  bool osdFollowup {false};
  bool cpuPressureLimited {false};
  bool coherentAvgEnabled {false};
  bool neuralSyncEnabled {false};
  bool turboFeedbackEnabled {false};
  QByteArray mycall;
  QByteArray hiscall;
  QByteArray hisgrid;
  qint64 primeDialHz {0};
  qint64 primeSlot {-1}; // Absolute 15-second UTC index, live FT8 only.
  quint64 primeGeneration {primeSession.load ()};
};

// Immutable transport produced by the DSP worker.  Keep the raw legacy row
// for the existing renderer, but expose the fields needed by the UI
// dispatcher so they are not parsed again on the main thread.
struct DecodedEntry
{
  QString row;
  QString message;
  std::optional<DecodedText> decodedText0;
  std::optional<DecodedText> decodedText;
  int snr {0};
  float dt {0.0f};
  int audioFrequency {0};
  int apType {0};
  float quality {0.0f};
  bool addressedToMe {false};
  bool fromActivePartner {false};
  bool qsoExchange {false};

  bool isUiPriority () const
  {
    return addressedToMe || (fromActivePartner && qsoExchange);
  }
};

class FT8DecodeWorker final : public QObject
{
  Q_OBJECT

public:
  explicit FT8DecodeWorker (QObject * parent = nullptr);

  void decode (DecodeRequest const& request);
  void markLatestDecodeSerial (quint64 serial);
  void resetDecoderState ();
  void cancelCurrentDecode ();
  void beginShutdown ();

Q_SIGNALS:
  void primePass(QString utc, int attempts, int elapsedMs, QString outcome);
  void primeRecovery(QString utc, QString message, int snr, double dt, int hz, double quality, bool combined);
  void primeLateRecovery(QString utc, QString message, int snr, double dt, int hz, double quality, qint64 dialHz);
  // A row of a long search as soon as it is found, from any thread: decodeReady gives it again.
  void earlyRow (quint64 serial, QString row);
  void decodeReady (quint64 serial, QStringList rows);
  void decodedEntriesReady (quint64 serial, QVector<decodium::ft8::DecodedEntry> entries);
  void neuralSyncHit (double score);
  void turboIterations (int itersUsed);

private:
  prime8::RetryHelper* m_primeHelper {nullptr}; // QObject child, created on the decoder thread
  std::atomic<quint64> m_latestDecodeSerial {0};
  long long m_dialHz {0};   // of the last decode; used only by the thread of the worker
  std::atomic<bool> m_shuttingDown {false};
};

}
}

Q_DECLARE_METATYPE (decodium::ft8::DecodedEntry)
Q_DECLARE_METATYPE (QVector<decodium::ft8::DecodedEntry>)

#endif
