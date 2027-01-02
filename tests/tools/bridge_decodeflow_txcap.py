#!/usr/bin/env python3
"""Exercise production Signal RX trimming with TX-only and mixed histories."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
source = (root / 'src/bridge/DecodiumBridgeDecodeFlow.cpp').read_text()
source = source[source.index('void DecodiumBridge::setSmoothDecodeFlow(bool v)'):]
for old, new in [
    ('decodiumBridgeMirrorEntryKey(', 'decodeMirrorEntryKey('),
    ('decodiumBridgeDecodeRxClearEntryKeyFromMirror(', 'decodeRxClearEntryKeyFromMirror('),
    ('decodiumBridgeDecodeRxClearEntryKey(', 'decodeRxClearEntryKey('),
    ('decodiumBridgeNormalizeDecodeEntries(', 'normalizeDecodeEntriesForDisplay('),
    ('decodiumBridgeCoalesceRxPaneTxRows(', 'coalesceRxPaneTxRows('),
    ('decodiumBridgeDecodeFlowLog(', 'bridgeLog('),
]:
    source = source.replace(old, new)
base = (root / 'tests/bridge_refactor_decodeflow_harness.cpp').read_text().split('int main(', 1)[0]
main = r'''
int main(int argc, char **argv) {
 QCoreApplication app(argc, argv);
 for (int initialRx : {0, 40, 191}) {
  DecodiumBridge b; QObject model; b.m_rxDecodeModel = &model;
  for (int i=0; i<initialRx; ++i) b.m_rxDecodeList.append(row(100000+i));
  int maxTx=0, trims=0;
  for (int i=0; i<5000; ++i) {
   int before=b.modelRebuilds; b.m_rxDecodeList.append(row(i,true)); b.trimDecodeListsIfNeeded();
   if (b.modelRebuilds>before) ++trims;
   int rx=0, tx=0, last=-1, first=-1;
   for (auto const& value : b.m_rxDecodeList) {
    auto e=value.toMap(); int n=e.value("message").toString().toInt();
    if (!e.value("isTx").toBool()) { if(n!=100000+rx++) return 2; }
    else { if(first<0) first=n; if(n<=last) return 3; last=n; ++tx; }
   }
   maxTx=qMax(maxTx,tx);
   if(rx!=initialRx || tx>=192 || (tx && last!=i) || (tx && first!=i-tx+1)) return 4;
  }
  if(trims<20 || b.m_clearedRxDecodeKeys.size()!=0 || b.persisted!=0) return 5;
  std::cout << "initialRX=" << initialRx << " txMax=" << maxTx << " retained="
            << b.m_rxDecodeList.size()-initialRx << " trims=" << trims << "\n";
 }
 // An RX threshold still removes old RX and keeps recent TX as before.
 DecodiumBridge b; for(int i=0;i<192;++i) b.m_rxDecodeList.append(row(i));
 for(int i=0;i<40;++i) b.m_rxDecodeList.append(row(1000+i,true));
 b.trimDecodeListsIfNeeded();
 if(b.m_rxDecodeList.size()!=160 || b.m_clearedRxDecodeKeys.size()!=64) return 6;
 std::cout << "RX threshold retains 128 RX and 32 TX\n";
}
'''
flags = shlex.split(subprocess.check_output(['pkg-config', '--cflags', '--libs', 'Qt6Core'], text=True))
with tempfile.TemporaryDirectory(prefix='decodium-tx-cap-') as tmp:
    work = Path(tmp)
    (work / 'bridge_refactor_under_test.inc').write_text(source)
    (work / 'test.cpp').write_text(base + main)
    subprocess.run([*shlex.split(os.environ.get('CXX', 'c++')), '-std=c++17',
                    str(work / 'test.cpp'), *flags, '-o', str(work / 'test')], check=True)
    subprocess.run([str(work / 'test')], check=True)
