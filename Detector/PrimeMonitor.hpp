#pragma once
#include <array>
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <algorithm>
namespace prime_monitor {
enum Tech { Sync, Sic, Lens, Cooler, Snr, Count };
using Tick = long long;
Tick cpuUs(bool process = false);
struct Meter {
  std::atomic<Tick> tries{0}, actions{0}, added{0}, cpu{0};
};
inline Meter meters[Count];
struct Diagnostic {
  std::atomic<Tick> stalled{0}, osd{0}, support{0}, other{0}, extraTries{0}, extraHits{0};
};
inline Diagnostic diagnostic[Count];
struct Timer {
  Tech tech;
  Tick start;
  explicit Timer(Tech t): tech(t), start(cpuUs()) {}
  ~Timer() { meters[tech].cpu += std::max<Tick>(0,cpuUs()-start); }
};
struct Totals {
  Tick frames{}, visible{}, base{}, extra{}, sum{};
  int minimum{100};
  std::array<Tick,Count> attributed{};
};
// Keep the most recent events, including results not matched in the RX list.
// Several technologies can contribute to one message in the same slot.
constexpr int historyLimit = 5000;
enum class Reception { Unmatched, Base, Recovered };
using Receipt = std::shared_ptr<std::atomic<Reception>>;
struct HistoryEntry {
  int utc;
  Tech tech;
  std::string text;
  int snr;
  float dt;
  int hz;
  float quality;
  int previousSnr;
  int mode;
  bool combined;
  Receipt receipt;
};
struct Message {
  unsigned mask{};
  bool base{},shown{};
  Receipt receipt;
  Reception reception() const {
    return !shown ? Reception::Unmatched : base ? Reception::Base : Reception::Recovered;
  }
};
struct Frame {
  int utc;
  std::unordered_map<std::string,Message> messages;
};
// Reconcile late deliveries and repeated passes, retaining only recent slot keys.
class Session {
  std::mutex guard;
  std::deque<Frame> recent;
  std::deque<HistoryEntry> pending;
  Totals totals;
  static bool validUtc(int utc) {
    return utc>=0 && utc<=235959 && utc%100<60 && utc/100%100<60;
  }
  static std::string key(std::string text) {
    text.erase(std::remove_if(text.begin(),text.end(),[](unsigned char c){return c<=32;}),text.end());
    return text;
  }
  Frame& frame(int utc) {
    for(auto& f:recent) if(f.utc==utc) return f;
    if(recent.size()>=64) recent.pop_front();
    recent.push_back({utc,{}});
    ++totals.frames;
    return recent.back();
  }
  void attribute(Message const& m,int sign) {
    if(!m.shown) return;
    if(m.base) totals.base+=sign;
    else if(m.mask) {
      totals.extra+=sign;
      for(int i=0;i<Count;++i) if(m.mask&(1u<<i)) totals.attributed[i]+=sign;
    }
  }
public:
  void record(int utc, Tech tech, std::string text, int snr, float dt, int hz, float quality,
              int previousSnr=0, int mode=8, bool combined=false) {
    if (!validUtc(utc) || tech<Sync || tech>=Count || (tech==Snr && snr==previousSnr)) return;
    if (mode!=8 && (tech!=Sync || (mode!=2 && mode!=4))) return;
    auto const id = key(text);
    if (id.empty()) return;
    std::lock_guard<std::mutex> lock(guard);
    Receipt receipt;
    if (mode==8) {
      auto& msg=frame(utc).messages[id];
      // A late RX or baseline observation must also update already published rows.
      if (!msg.receipt) msg.receipt=std::make_shared<std::atomic<Reception>>(msg.reception());
      receipt=msg.receipt;
    }
    if (pending.size()>=historyLimit) pending.pop_front();
    pending.push_back({utc,tech,std::move(text),snr,dt,hz,quality,previousSnr,mode,combined,receipt});
  }
  std::deque<HistoryEntry> takeHistory() {
    std::deque<HistoryEntry> result;
    std::lock_guard<std::mutex> lock(guard);
    result.swap(pending);
    return result;
  }
  void observe(int utc,std::string text,unsigned mask,bool base,bool shown=false,int snr=0) {
    if(!validUtc(utc)) return;
    text=key(std::move(text));
    if(text.empty()) return;
    std::lock_guard<std::mutex> lock(guard);
    auto& m=frame(utc).messages[text];
    attribute(m,-1);
    m.mask|=mask;
    m.base|=base;
    if(shown && !m.shown) {
      ++totals.visible;
      totals.sum+=snr;
      totals.minimum=std::min(totals.minimum,snr);
      m.shown=true;
    }
    attribute(m,1);
    if(m.receipt) m.receipt->store(m.reception());
  }
  void displayed(std::string utc,std::string const& msg,int snr) {
    int t=0,n=0;
    for(char c:utc) if(c>='0' && c<='9'){t=t*10+c-'0';if(++n==6)break;}
    if(n==6) observe(t,msg,0,false,true,snr);
  }
  Totals snapshot() {
    std::lock_guard<std::mutex> lock(guard);
    return totals;
  }
};
inline Session session;
inline unsigned tag(Tech t){return 1u<<t;}
}
