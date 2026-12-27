#ifdef NDEBUG
#undef NDEBUG
#endif
#include "src/app/PrimeHistoryModel.hpp"
#include <QCoreApplication>
#include <cassert>

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  using namespace prime_monitor;
  Session s;
  HistoryModel model;
  auto* filtered=model.filtered();
  auto value=[&](const char* name) {
    return filtered->index(0,0).data(model.roleNames().key(name));
  };

  // Same slot, distinct contributions. Corrections are not new decodes.
  s.observe(15, "CQ K1ABC FN42", tag(Sic)|tag(Lens), false);
  s.record(15, Sic, "CQ K1ABC FN42", -21, 0.1f, 1500, .8f);
  s.record(15, Lens, "CQ K1ABC FN42", -21, 0.1f, 1500, .8f);
  s.record(15, Snr, "CQ K1ABC FN42", -22, 0.1f, 1500, .8f, -21);
  s.record(15, Snr, "CQ K1ABC FN42", -22, 0.1f, 1500, .8f, -22);
  s.record(15, Cooler, "CQ W9XYZ EN50", -20, 0.5f, 1622, -1.f);
  s.record(236000, Cooler, "bad time", -20, 0, 1000, 1);
  model.collect(s);
  model.collect(s);
  assert(filtered->rowCount()==4 && s.snapshot().visible==0);
  assert(value("technology")=="PrimeCooler" && value("score").toFloat()<0);
  filtered->setFilterFixedString("PrimeSNR");
  assert(filtered->rowCount()==1 && value("slotUtc")=="00:00:15");
  assert(value("decodedText")=="CQ K1ABC FN42" && value("audioHz").toInt()==1500);
  assert(value("previousDb").toInt()==-21 && value("signalDb").toInt()==-22);
  assert(value("rxState").toInt()==int(Reception::Unmatched));

  // Late UI delivery and a later base pass must update existing rows.
  s.displayed("00:00:15","CQ  K1ABC FN42",-22);
  model.collect(s);
  assert(s.snapshot().extra==1 && s.snapshot().attributed[Snr]==0);
  for (const char* filter : {"PrimeSIC","PrimeLens","PrimeSNR"}) {
    filtered->setFilterFixedString(filter);
    assert(filtered->rowCount()==1 && value("rxState").toInt()==int(Reception::Recovered));
  }
  s.observe(15, "CQ K1ABC FN42", 0, true);
  model.collect(s);
  assert(value("rxState").toInt()==int(Reception::Base) && s.snapshot().extra==0);
  s.displayed("00:00:30","CQ TEST",-17);
  for (int mode : {2,4,8}) {
    s.record(30, Sync, "CQ TEST", -17, 0, 1250, .7f, 0, mode, true);
    s.record(30, Sync, "CQ TEST", -17, 0, 1258, .7f, 0, mode, true);
  }
  s.record(30, Sync, "CQ TEST", -17, 0, 1260, .7f);
  model.collect(s);
  filtered->setFilterFixedString("PrimeSync");
  assert(filtered->rowCount()==4 && filtered->index(1,0).data(model.roleNames().key("isCombined")).toBool());
  assert(model.countForMode(8)==6 && model.countForMode(4)==1 && model.countForMode(2)==1);
  filtered->setFilterFixedString("");
  assert(filtered->rowCount()==8);
  for (int i=0; i<historyLimit+10; ++i) s.record(45, Sic, "CQ TEST", -17, 0, i, 1);
  model.collect(s);
  assert(filtered->rowCount()==historyLimit && value("audioHz").toInt()==historyLimit+9);
  assert(model.countForMode(8)==historyLimit && model.countForMode(2)==0);
}
