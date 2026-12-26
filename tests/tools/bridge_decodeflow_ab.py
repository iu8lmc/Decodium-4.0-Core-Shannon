#!/usr/bin/env python3
"""Compare bounded decode list and smooth-flow behaviour with Qt containers."""
import os,shlex,subprocess,tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
def run(*a,**kw):return subprocess.run(a,check=True,text=True,**kw)
def sec(s,a,b=None):i=s.index(a);return s[i:s.index(b,i) if b else len(s)]
b=run('git','show','bef46fb950bcaf0d98252d0f2a851368ecf3872a:src/bridge/DecodiumBridgeDecodeFlow.cpp',cwd=ROOT,stdout=subprocess.PIPE).stdout
old=sec(b,'void DecodiumBridge::setSmoothDecodeFlow(bool v)')
new=sec((ROOT/'src/bridge/DecodiumBridgeDecodeFlow.cpp').read_text(),'void DecodiumBridge::setSmoothDecodeFlow(bool v)')
for x,y in [('decodiumBridgeMirrorEntryKey(', 'decodeMirrorEntryKey('),('decodiumBridgeDecodeRxClearEntryKeyFromMirror(', 'decodeRxClearEntryKeyFromMirror('),('decodiumBridgeDecodeRxClearEntryKey(', 'decodeRxClearEntryKey('),('decodiumBridgeNormalizeDecodeEntries(', 'normalizeDecodeEntriesForDisplay('),('decodiumBridgeCoalesceRxPaneTxRows(', 'coalesceRxPaneTxRows('),('decodiumBridgeDecodeFlowLog(', 'bridgeLog(')]:
 old=old.replace(x,y);new=new.replace(x,y)
flags=shlex.split(run('pkg-config','--cflags','--libs','Qt6Core',stdout=subprocess.PIPE).stdout)
with tempfile.TemporaryDirectory(prefix='decodium-flow-ab-') as t:
 d=Path(t);h=(ROOT/'tests/bridge_refactor_decodeflow_harness.cpp').read_text();out=[]
 for code in (old,new):
  (d/'bridge_refactor_under_test.inc').write_text(code);(d/'test.cpp').write_text(h)
  run(*shlex.split(os.environ.get('CXX','c++')),'-std=c++17',str(d/'test.cpp'),*flags,'-o',str(d/'test'))
  out.append(run(str(d/'test'),stdout=subprocess.PIPE).stdout)
 if out[0]!=out[1]:raise RuntimeError('decode flow outputs differ')
 print(out[1],end='')
 # Ordinary RX-heavy traffic must remain identical. TX-heavy traffic now has
 # an intentional bound and is covered by bridge_decodeflow_txcap.py.
 h=(ROOT/'tests/bridge_refactor_decodeflow_harness.cpp').read_text().split('int main(',1)[0]+r'''
 int main(int argc,char**argv){QCoreApplication app(argc,argv);DecodiumBridge b;
 for(int i=0;i<2000;++i){
  if(i==730){b.m_rxDecodeList.clear();b.m_rxTrimCount=-1;b.m_rxTrimCountedSize=0;}
  if(i==1200){b.m_rxDecodeList={row(100),row(101,true)};b.m_rxTrimCount=-1;b.m_rxTrimCountedSize=0;}
  b.m_rxDecodeList.append(row(i,(i%7)==0));b.trimDecodeListsIfNeeded();
  std::cout<<i<<":";for(auto const&v:b.m_rxDecodeList){auto x=v.toMap();std::cout<<x.value("message").toString().toStdString()<<","<<x.value("isTx").toBool()<<";";}std::cout<<"\n";
 }}
 '''
 (d/'test.cpp').write_text(h)
 stress=[]
 for code in (old,new):
  (d/'bridge_refactor_under_test.inc').write_text(code)
  run(*shlex.split(os.environ.get('CXX','c++')),'-std=c++17',str(d/'test.cpp'),*flags,'-o',str(d/'test'))
  stress.append(run(str(d/'test'),stdout=subprocess.PIPE).stdout)
 if stress[0]!=stress[1]:raise RuntimeError('incremental RX/TX history differs')
 print('incremental RX/TX history A/B: 2000 steps passed')
 h='#include <QCryptographicHash>\n#include <QDataStream>\n'+(ROOT/'tests/bridge_refactor_decodeflow_harness.cpp').read_text().split('int main(',1)[0]+r'''
 int main(int argc,char**argv){QCoreApplication app(argc,argv);DecodiumBridge b;QObject model;b.m_rxDecodeModel=&model;
 QCryptographicHash digest(QCryptographicHash::Sha256);int snapshots=0,prunes=0;
 for(int i=0;i<8000;++i){
  if(i && i%1777==0){b.m_rxDecodeList.clear();b.m_rxTrimCount=-1;b.m_rxTrimCountedSize=0;}
  if(i && i%2131==0){b.m_rxDecodeList={row(i+100000),row(i+200000,true)};b.m_rxTrimCount=-1;b.m_rxTrimCountedSize=0;}
  int const count=1+(i%11==0?2:0);
  for(int j=0;j<count;++j){int const n=i*3+j;b.m_decodeList.append(row(n));b.m_rxDecodeList.append(row(n,(n%5)==0));}
  int const before=b.modelRebuilds;b.trimDecodeListsIfNeeded();if(b.modelRebuilds>before)++prunes;
  if(i%47==0||b.modelRebuilds>before||i==7999){
   QByteArray bytes;QDataStream out(&bytes,QIODevice::WriteOnly);
   QStringList band=b.m_legacyPrunedBandMirrorKeys.values();band.sort();
   QStringList cleared=b.m_clearedRxDecodeKeys.values();cleared.sort();
   QStringList mirror=b.m_legacyClearedRxMirrorKeys.values();mirror.sort();
   out<<i<<b.m_decodeList<<b.m_rxDecodeList<<band<<cleared<<mirror<<b.modelRebuilds;
   digest.addData(bytes);++snapshots;
  }
 }
 if(prunes<20){std::cerr<<"insufficient RX pruning: "<<prunes<<"\n";return 3;}
 std::cout<<"RX prune stress snapshots="<<snapshots<<" prunes="<<prunes<<" sha256="<<digest.result().toHex().constData()<<"\n";
 }
 '''
 (d/'test.cpp').write_text(h)
 stress=[]
 for code in (old,new):
  (d/'bridge_refactor_under_test.inc').write_text(code)
  run(*shlex.split(os.environ.get('CXX','c++')),'-std=c++17',str(d/'test.cpp'),*flags,'-o',str(d/'test'))
  stress.append(run(str(d/'test'),stdout=subprocess.PIPE).stdout)
 if stress[0]!=stress[1]:raise RuntimeError('repeated RX/TX pruning differs')
 print(stress[1],end='')

 # Exercise the actual key builders, including the timestamp suffix used
 # when an RX entry has no display time. Normalization of the resulting list
 # remains a test double; the keys and pruning loop are production code.
 mirror=(ROOT/'src/bridge/DecodiumBridgeDecodeMirrorKeys.cpp').read_text()
 (d/'realkeys.inc').write_text(sec(mirror,'static QString decodeMirrorEntryKey',
                                   'static QVariantList decodeEntriesNotInPrevious'))
 base=(ROOT/'tests/bridge_refactor_decodeflow_harness.cpp').read_text().split('int main(',1)[0]
 base='\n'.join(line for line in base.splitlines()
                if not line.startswith('static void bridgeLog(')
                and not line.startswith('static QString decodeRxClearEntryKeyFromMirror('))
 base=base.replace('struct MainThreadTraceScope',r'''
 using decodium::decode_message::canonicalDecodeMessage;
 QString decodiumBridgeNormalizedVisualTxTimeToken(const QString&,const QString&);
 #include "realkeys.inc"
 static void bridgeLog(const QString&){}
 static void normalizeDecodeEntriesForDisplay(QVariantList&,int,const QString&){}
 static void coalesceRxPaneTxRows(QVariantList&,const QString&){}
 struct MainThreadTraceScope''')
 h='#include <QCryptographicHash>\n#include <QDataStream>\n#include "DecodeMessageNormalization.h"\n'+base+r'''
 int main(int argc,char**argv){QCoreApplication app(argc,argv);DecodiumBridge b;QObject model;b.m_rxDecodeModel=&model;
 QCryptographicHash digest(QCryptographicHash::Sha256);int snapshots=0,prunes=0;
 for(int i=0;i<4000;++i){
  if(i && i%1601==0){b.m_rxDecodeList.clear();b.m_rxTrimCount=-1;b.m_rxTrimCountedSize=0;}
  auto entry=row(i,(i%5)==0);entry["mode"]="FT8";entry["freq"]=QString::number(200+i%2500);
  entry["time"]=(i%13==0&&!entry.value("isTx").toBool())?QString():QStringLiteral("120001");
  entry["timestamp"]=qulonglong(1797400000+i);b.m_rxDecodeList.append(entry);b.m_decodeList.append(entry);
  int const before=b.modelRebuilds;b.trimDecodeListsIfNeeded();if(b.modelRebuilds>before)++prunes;
  if(i%79==0||b.modelRebuilds>before||i==3999){
   QByteArray bytes;QDataStream out(&bytes,QIODevice::WriteOnly);
   QStringList band=b.m_legacyPrunedBandMirrorKeys.values();band.sort();
   QStringList cleared=b.m_clearedRxDecodeKeys.values();cleared.sort();
   QStringList mirrorKeys=b.m_legacyClearedRxMirrorKeys.values();mirrorKeys.sort();
   out<<i<<b.m_decodeList<<b.m_rxDecodeList<<band<<cleared<<mirrorKeys<<b.modelRebuilds;
   digest.addData(bytes);++snapshots;
  }
 }
 if(prunes<20){std::cerr<<"insufficient RX pruning: "<<prunes<<"\n";return 3;}
 std::cout<<"real-key RX stress snapshots="<<snapshots<<" prunes="<<prunes<<" sha256="<<digest.result().toHex().constData()<<"\n";
 }
 '''
 (d/'test.cpp').write_text(h)
 stress=[]
 sources=[ROOT/'src/bridge/DecodeMessageNormalization.cpp',ROOT/'src/bridge/DecodeUtcTime.cpp',
          ROOT/'src/bridge/DecodiumBridgeVisualTxCoalesce.cpp']
 for code in (old,new):
  (d/'bridge_refactor_under_test.inc').write_text(code)
  run(*shlex.split(os.environ.get('CXX','c++')),'-std=c++17','-I'+str(ROOT/'src/bridge'),
      str(d/'test.cpp'),*(str(path) for path in sources),*flags,'-o',str(d/'test'))
  stress.append(run(str(d/'test'),stdout=subprocess.PIPE).stdout)
 if stress[0]!=stress[1]:raise RuntimeError('real-key RX/TX pruning differs')
 print(stress[1],end='')
