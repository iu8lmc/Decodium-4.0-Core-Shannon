#include "PrimeProfile.hpp"
#include <algorithm>
#include "preview11.hpp"
#include "PrimeMonitor.hpp"
#include "Ft8PrimeCombine.hpp"
#include <QProcess>
#include <QSharedMemory>
#include <QUuid>
#include <QScopedValueRollback>
#include <cstring>
#include <cstdio>

namespace decodium::prime8 {
extern "C" void legacy_pack77_reset_context_c();

static int processPacket(const QString& key, History10& history, int* triple=nullptr)
{
  QSharedMemory memory(key);
  if (!memory.attach() || memory.size()<qsizetype(sizeof(Packet11))) return 2;
  auto packet=std::make_unique<Packet11>();
  std::memcpy(packet.get(),memory.constData(),sizeof(Packet11));
  prime_profile::mode.store(packet->profile);
  if (packet->knownCount<0 || packet->knownCount>200 || packet->extra.count<0 || packet->extra.count>16 || packet->count<0 || packet->count>int(packet->attempts.size()) || packet->residualCount<0 || packet->residualCount>int(packet->residualAttempts.size()) || packet->recovered) return 3;
  // The only signal history is a bounded set of blind spectra. Never reuse
  // decoded calls, fresh-slot flags or a pack77 context from another capture.
  ftx_ft8_stage4_reset_c();
  legacy_pack77_reset_context_c();
  std::vector<float> audio(packet->audio.begin(),packet->audio.end());
  ftx_ft8_stage4_set_decode_options_c(0,0,2,2,100);
  ftx_ft8_stage4_set_ldpc_max_iter_c(50);
  ftx_ft8_stage4_set_ldpc_osd_c(3,4);
  QScopedValueRollback<bool> usePrime (adaptive, true);
  Window current;
  current.slot = packet->slot;
  current.dialHz = packet->dialHz;
  current.session = packet->session;
  bool const collect = current.slot >= 0 && current.dialHz > 0;
  if (collect) {
    for (size_t i = 0; i < current.samples.size(); ++i)
      current.samples[i] = packet->audio[12000 + i*2303];
    current.misses.reserve(packet->count);
  }
  for (int i = 0; i < packet->count; ++i) {
    auto const& c = packet->attempts[i].values;
    if (!(c[0]>=0 && c[0]<=5000 && std::abs(c[1])<10 && std::isfinite(c[2]))) return 4;
  }
  static const Batch batch = [] {
    auto selected = syncBatch();
    if (qEnvironmentVariable("DECODIUM_FT8_PRIME_BATCH") == QStringLiteral("0"))
      selected = {1, nullptr, "scalar"};
    if (qEnvironmentVariableIsSet("DECODIUM_FT8_PRIME_TRACE"))
      std::fprintf(stderr, "PrimeSync backend=%s candidates=%d\n", selected.name, selected.width);
    return selected;
  }();
  QScopedValueRollback<Packet11*> check(checking11,
      prime_profile::flag("DECODIUM_SKIP11") ? packet.get() : nullptr);
  if(packet->count) retryCandidates(*packet, audio.data(), collect ? &current : nullptr, batch);
  // Finish all ordinary attempts before looking at the previous turn.
  // Never feed combined words into the decoder's hash tables for this slot.
  if (collect) {
    auto& previous = history.regular[current.slot % 2];
    if (current.follows(previous)) {
      int budget = packet->boost ? 24 : 8;
      for (const auto& now : current.misses) {
        if (!budget || packet->recovered >= packet->count) break;
        if (std::any_of(packet->hits.begin(), packet->hits.begin()+packet->recovered,
              [&](const Hit& hit) { return std::abs(hit.frequency-now.hz) < 3.f; })) continue;
        for (const auto& old : previous.misses) {
          if (!nearby(old, now)) continue;
          --budget;
          Hit hit;
          if (combine(old, now, hit)) {
            packet->hits[packet->recovered++] = hit;
            break;
          }
          if (!budget) break;
        }
      }
    }
    diversity10(*packet,current,history);
    if (prime_profile::flag("DECODIUM_PRIME_TRIPLE")) {
      auto& older=history.older[current.slot%2];
      int budget=12;
      const int before=packet->recovered;
      auto tryThree=[&](const Window& first,const Window& second,const Window& last) {
        if (!last.follows(second) || !second.follows(first) || last.samples==first.samples) return;
        for (auto const& now:last.misses) {
          if (!budget || packet->recovered>=int(packet->hits.size())) break;
          if (std::any_of(packet->hits.begin(),packet->hits.begin()+packet->recovered,
               [&](const Hit& h){return std::abs(h.frequency-now.hz)<3.f;})) continue;
          bool found=false;
          for (auto const& mid:second.misses) {
            if (!nearby(mid,now)) continue;
            for (auto const& old:first.misses) {
              if (!nearby(old,now) || !nearby(old,mid)) continue;
              --budget;
              Hit hit{};
              if (combineTriple(old,mid,now,hit)) {
                packet->hits[packet->recovered++]=hit;
                found=true;
                break;
              }
              if (!budget) break;
            }
            if (found || !budget) break;
          }
        }
      };
      tryThree(older,previous,current);
      if (current.slot>=4 && budget)
        tryThree(history.coherent[(current.slot-4)%6],history.coherent[(current.slot-2)%6],
                 history.coherent[current.slot%6]);
      if(triple){ triple[0]=12-budget; triple[1]=packet->recovered-before; }
      if (qEnvironmentVariableIsSet("DECODIUM_TRIPLE_TRACE"))
        std::fprintf(stderr,"PrimeTriple attempts=%d added=%d\n",12-budget,packet->recovered-before);
      older=std::move(previous);
    }
    previous = std::move(current);
  } else {
    history = {};
  }
  if(packet->residualCount) {
    auto pass=std::make_unique<Packet>();
    pass->noise=packet->noise;
    pass->count=packet->residualCount;
    for(int i=0;i<pass->count;++i){
      auto const& m=packet->residualAttempts[i];
      auto const& c=m.values;
      if(!(c[0]>=0 && c[0]<=5000 && std::abs(c[1])<10 && std::isfinite(c[2]))) return 4;
      pass->attempts[i]=m;
    }
    retryCandidates(*pass,packet->residual.data(),nullptr,batch);
    for(int i=0;i<pass->recovered && packet->recovered<int(packet->hits.size());++i)
      packet->hits[packet->recovered++]=pass->hits[i];
  }
  std::memcpy(memory.data(), packet.get(), sizeof(Packet11));
  return 0;
}

int isolatedMain(int argc, char** argv)
{
  QCoreApplication app(argc,argv);
  if (argc != 3) return 1;
  History10 history;
  if (std::strcmp(argv[2], "--serve") != 0)
    return processPacket(QString::fromLatin1(argv[2]), history); // One-shot callers.

  // One line per job, in order. The audio never travels through the pipe.
  char line[64];
  while (std::fgets(line, sizeof(line), stdin)) {
    QByteArray const key = QByteArray(line).trimmed();
    if (key.size() != 32 || QByteArray::fromHex(key).toHex() != key) return 5;
    QElapsedTimer dsp;
    dsp.start();
    auto const cpuStart=prime_monitor::cpuUs(true);
    int triple[2]{};
    int const rc = processPacket(QString::fromLatin1(key), history,triple);
    std::printf("PRIME %s %d %lld %d %d %lld\n", key.constData(), rc, static_cast<long long>(dsp.elapsed()), triple[0], triple[1], prime_monitor::cpuUs(true)-cpuStart);
    std::fflush(stdout);
  }
  return 0;
}

struct RetryJob {
  QSharedMemory memory {QUuid::createUuid().toString(QUuid::Id128)};
  QElapsedTimer timer;
  QString utc;
  qint64 dialHz {};
  quint64 generation {};
  QSet<QByteArray> seen;
  int lo {}, hi {}, attempts {}, dspMs {};
  bool done {}, late {};
  std::vector<Hit> added;
};

// Lives on the decoder's event loop. The synchronous part is bounded by the
// current FT8 request. After that only the shared snapshot belongs to the job,
// never the decoder's output arrays, cancellation token or runtime lock.
class RetryHelper final : public QObject {
public:
  explicit RetryHelper(ft8::FT8DecodeWorker* owner) : QObject(owner), m_worker(owner), m_child(this) {
    connect(&m_child, &QProcess::readyReadStandardOutput, this, [this] { drain(); });
    connect(&m_child, &QProcess::readyReadStandardError, this, [this] {
      m_error = m_child.readAllStandardError().right(200);
    });
    connect(&m_child, &QProcess::finished, this, [this] {
      drain();
      failPending();
    });
    connect(&m_child, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
      if (error == QProcess::FailedToStart) failPending();
    });
  }

  ~RetryHelper() override {
    m_child.disconnect(this);
    m_child.closeWriteChannel();
    if (m_child.state() != QProcess::NotRunning && !m_child.waitForFinished(100)) {
      m_child.kill();
      m_child.waitForFinished(500);
    }
  }

  void warm() {
    if (m_child.state() != QProcess::NotRunning) return;
    m_error.clear();
    m_child.start(QCoreApplication::applicationFilePath(),
                  {QStringLiteral("--ft8-prime-retry"), QStringLiteral("--serve")});
  }

  void run(const std::shared_ptr<RetryJob>& job, const Packet11& packet, int waitMs) {
    // Limit memory if the system is stalled. Never evict a submitted job.
    if (m_queue.size() >= 4) {
      qWarning() << "[FT8 PrimeSync] backlog full" << job->utc;
      Q_EMIT m_worker->primePass(job->utc, 0, 0, QStringLiteral("busy"));
      return;
    }
    if (!job->memory.create(sizeof(Packet11))) {
      qWarning() << "[FT8 PrimeSync]" << job->memory.errorString();
      finish(*job, false);
      return;
    }
    std::memcpy(job->memory.data(), &packet, sizeof(Packet11));
    warm();
    if (m_child.state() == QProcess::NotRunning ||
        m_child.write(job->memory.key().toLatin1() + '\n') < 0) {
      finish(*job, false);
      return;
    }
    m_queue.push_back(job);
    while (!job->done && !ftx_ft8_stage4_cancelled_c()) {
      int const remaining = waitMs - int(job->timer.elapsed());
      if (remaining <= 0) break;
      // QProcess emits readyRead synchronously here as well as asynchronously
      // when the worker goes back to its event loop.
      m_child.waitForReadyRead(std::min(10, remaining));
    }
    if (!job->done) {
      job->late = true;
      Q_EMIT m_worker->primePass(job->utc, job->attempts, int(job->timer.elapsed()), QStringLiteral("pending"));
      qInfo() << "[FT8 PrimeSync] pending" << job->utc << "wait_ms" << job->timer.elapsed();
    }
  }

private:
  void drain() {
    while (m_child.canReadLine()) {
      auto const fields = m_child.readLine().trimmed().split(' ');
      if ((fields.size() != 4 && fields.size() != 5 && fields.size() != 7) || fields[0] != "PRIME" || m_queue.empty()) continue;
      auto job = m_queue.front();
      if (fields[1] != job->memory.key().toLatin1()) continue;
      m_queue.pop_front();
      job->dspMs = fields[3].toInt();
      if(fields.size()>=5) prime_monitor::meters[prime_monitor::Sync].cpu+=fields.last().toLongLong();
      if(fields.size()==7 && fields[2]=="0"){
        auto& d=prime_monitor::diagnostic[prime_monitor::Sync];
        d.extraTries+=fields[4].toInt();
        d.extraHits+=fields[5].toInt();
      }
      finish(*job, fields[2] == "0");
    }
  }

  void failPending() {
    while (!m_queue.empty()) {
      auto job = m_queue.front();
      m_queue.pop_front();
      finish(*job, false);
    }
  }

  void finish(RetryJob& job, bool ok) {
    job.done = true;
    int const elapsed = int(job.timer.elapsed());
    auto packet = std::make_unique<Packet11>();
    if (ok && job.memory.isAttached())
      std::memcpy(packet.get(), job.memory.constData(), sizeof(Packet11));
    if (!ok || packet->count + packet->residualCount != job.attempts ||
        packet->recovered < 0 || packet->recovered > int(packet->hits.size())) {
      qWarning() << "[FT8 PrimeSync] child failure" << job.utc << m_error << m_child.errorString();
      Q_EMIT m_worker->primePass(job.utc, 0, elapsed, QStringLiteral("failed"));
      return;
    }
    for (int i = 0; i < packet->recovered; ++i) {
      auto const& hit = packet->hits[i];
      if (hit.combined && job.generation != ft8::primeSession.load()) continue;
      if (!(hit.frequency >= job.lo && hit.frequency <= job.hi &&
            std::isfinite(hit.dt) && std::isfinite(hit.quality))) continue;
      auto const msg = QByteArray(hit.message.data(), 37).trimmed();
      if (msg.isEmpty() || job.seen.contains(msg)) continue;
      job.seen.insert(msg);
      job.added.push_back(hit);
    }
    if (qEnvironmentVariableIsSet("DECODIUM_FT8_PRIME_TRACE"))
      std::fprintf(stderr, "PrimeSync attempts=%d returned=%d added=%d ms=%d\n",
                   job.attempts, packet->recovered, int(job.added.size()), elapsed);
    qInfo() << "[FT8 PrimeSync] attempts" << job.attempts << "added" << int(job.added.size()) << "skipped" << packet->skipped
            << "ms" << elapsed << "dsp_ms" << job.dspMs << "utc" << job.utc << "late" << job.late;
    Q_EMIT m_worker->primePass(job.utc, job.attempts, elapsed, QStringLiteral("completed"));
    auto& meter=prime_monitor::meters[prime_monitor::Sync];
    meter.tries+=job.attempts;
    ++meter.actions;
    meter.added+=int(job.added.size());
    if (job.added.empty()) return;

    auto const dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                     + QStringLiteral("/PrimeLive");
    QDir().mkpath(dir);
    auto const now = QDateTime::currentDateTimeUtc();
    QFile log(dir + QLatin1Char('/') + now.toString(QStringLiteral("yyyy-MM-dd")) + QStringLiteral(".jsonl"));
    bool const logging = log.open(QIODevice::Append | QIODevice::Text);
    for (auto const& hit : job.added) {
      QString const message = QString::fromLatin1(hit.message.data(), 37).trimmed();
      prime_monitor::session.observe(job.utc.toInt(), message.toStdString(),
          prime_monitor::tag(prime_monitor::Sync),false);
      Q_EMIT m_worker->primeRecovery(job.utc, message, hit.snr, hit.dt, qRound(hit.frequency), hit.quality, hit.combined);
      if (job.late)
        Q_EMIT m_worker->primeLateRecovery(job.utc, message, hit.snr, hit.dt, qRound(hit.frequency),
                                          hit.quality, job.dialHz);
      else if (hit.combined) {
        // Let decodeReady and decodedEntriesReady publish ordinary rows
        // before the list-only update, even on a fast machine.
        QMetaObject::invokeMethod(m_worker, [worker = m_worker, utc = job.utc, message, hit,
                                           dial = job.dialHz, generation = job.generation] {
          if (generation == ft8::primeSession.load())
            Q_EMIT worker->primeLateRecovery(utc, message, hit.snr, hit.dt, qRound(hit.frequency),
                                             hit.quality, dial);
        }, Qt::QueuedConnection);
      }
      if (logging) {
        QJsonObject const event {
          {QStringLiteral("observed_utc"), now.toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss+00:00"))},
          {QStringLiteral("slot_utc"), job.utc}, {QStringLiteral("late"), job.late},
          {QStringLiteral("dial_hz"), job.dialHz}, {QStringLiteral("combined"), hit.combined},
          {QStringLiteral("type"), QStringLiteral("recovered")}, {QStringLiteral("message"), message},
          {QStringLiteral("freq_hz"), hit.frequency}, {QStringLiteral("snr"), hit.snr},
          {QStringLiteral("dt"), hit.dt}, {QStringLiteral("quality"), hit.quality}
        };
        log.write(QJsonDocument(event).toJson(QJsonDocument::Compact) + '\n');
      }
    }
  }

  ft8::FT8DecodeWorker* m_worker;
  QProcess m_child;
  QByteArray m_error;
  std::deque<std::shared_ptr<RetryJob>> m_queue;
};

static void recover(RetryHelper& helper, ft8::FT8DecodeWorker& worker, const QString& utc,
                    const ft8::DecodeRequest& request, Queue& queue, const short* audio, int lo, int hi, int budget,
                    int& count, int* snrs, float* dts, float* freqs, int* naps, float* quals,
                    signed char* bits, char* texts, int capacity)
{
  if (queue.misses.empty() && (!active10 || !active10->count)) {
    Q_EMIT worker.primePass(utc, 0, 0, QStringLiteral("empty"));
    return;
  }
  auto job = std::make_shared<RetryJob>();
  job->timer.start();
  job->utc = utc;
  job->dialHz = request.primeDialHz;
  job->generation = request.primeGeneration;
  job->lo = lo;
  job->hi = hi;
  auto packet = std::make_unique<Packet11>();
  std::copy_n(audio,packet->audio.size(),packet->audio.begin());
  packet->noise=queue.noise;
  for(int j=0;j<count;++j) packet->remember(freqs[j],dts[j],bits+77*j);
  if (!request.ldiskdat && request.primeSlot >= 0 && job->generation == ft8::primeSession.load()
      && (prime_profile::mode.load() == prime_profile::Advanced || qEnvironmentVariable("DECODIUM_FT8_PRIME_COMBINE") != QStringLiteral("0"))) {
    packet->slot = request.primeSlot;
    packet->dialHz = request.primeDialHz;
    packet->session = job->generation;
    if(active10) packet->extra=*active10;
  }
  packet->profile = prime_profile::mode.load();
  packet->boost=prime_profile::flag("DECODIUM_PRIME_BOOST");
  packet->selectMisses(queue,lo,hi,[&](float hz,float radius){
    return std::any_of(freqs,freqs+count,[&](float f){return std::abs(f-hz)<radius;});
  },prime_profile::flag("DECODIUM_PRIME_RANK"));
  if (!packet->count && !packet->residualCount && !packet->extra.count) {
    Q_EMIT worker.primePass(utc, 0, int(job->timer.elapsed()), QStringLiteral("empty"));
    return;
  }
  job->attempts = packet->count + packet->residualCount;
  for (int j = 0; j < count; ++j)
    job->seen.insert(QByteArray(texts + 37*j, 37).trimmed());
  helper.run(job, *packet, budget);
  // Only on-time hits participate in the ordinary decoder/auto-sequencer.
  for (auto const& hit : job->added) {
    if (hit.combined) continue; // Display only, even when the helper finished on time.
    if (count >= capacity) break;
    std::copy_n(hit.message.data(),37,texts+37*count);
    std::copy_n(hit.bits.data(),77,bits+77*count);
    snrs[count]=hit.snr;
    dts[count]=hit.dt;
    freqs[count]=hit.frequency;
    naps[count]=0;
    quals[count]=hit.quality;
    ++count;
  }
}
}
