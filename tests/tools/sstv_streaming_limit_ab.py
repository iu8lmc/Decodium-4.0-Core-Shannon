#!/usr/bin/env python3
"""Check SSTV workspace transitions and restored streaming limits without radio hardware."""
from pathlib import Path
import shlex
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=(root/'src/bridge/DecodiumBridgeSstvWorkspace.cpp').read_text()
body=source[source.index('bool DecodiumBridge::enterSstvWorkspace()'):]
needle='bool const streaming = decodiumBridgeIsStreamingKeyboardMode(m_mode);'
assert body.count(needle)==1
prior=body.replace(needle,'''bool const streaming = m_mode == QStringLiteral("RTTY") || m_mode == QStringLiteral("JTTY")
            || m_mode == QStringLiteral("SSB") || m_mode == QStringLiteral("CW");''')
flags=shlex.split(subprocess.check_output(['pkg-config','--cflags','--libs','Qt6Core'],text=True))
harness=r'''
#include <QCoreApplication>
#include <QDebug>
#include <QTimer>
#include <QStringList>
#include <QTextStream>
#define DECODIUM_HAS_SSTV 1
bool decodiumBridgeIsStreamingKeyboardMode(QString const& mode) {QString m=mode.trimmed();return m.compare("RTTY",Qt::CaseInsensitive)==0||m.compare("JTTY",Qt::CaseInsensitive)==0||m.compare("SSB",Qt::CaseInsensitive)==0||m.compare("CW",Qt::CaseInsensitive)==0;}
struct Sink {int limit=-1; void setStreamingHistoryLimit(int n){limit=n;}};
struct Legacy {QStringList bandActivityLines()const{return {"old"};} QStringList rxFrequencyLines()const{return {"old"};} void clearBandActivity(){} void clearRxFrequency(){} int bandActivityRevision()const{return 3;} int rxFrequencyRevision()const{return 4;}};
class DecodiumBridge {public:
 bool m_sstvWorkspaceActive=false,m_monitoring=true,m_monitorRequested=true,m_sstvWorkspaceRestoreMonitoring=false,m_shuttingDown=false,m_transmitting=false,m_tuning=false;
 Sink* m_audioSink=nullptr;QTimer* m_decodeReleaseTimer=nullptr;QStringList m_pendingDecodeReleaseQueue;QString m_mode="FT8";Legacy* m_legacyBackend=nullptr;int m_legacyBandActivityRevision=0,m_legacyRxFrequencyRevision=0;QStringList calls;
 void setMonitoring(bool v){m_monitoring=v;m_monitorRequested=v;calls<<(v?"on":"off");} void clearDecodeWindowsForModeChange(QString,QString){calls<<"clear";}void resetFtxDecodeWorkersForModeChange(QString,QString){calls<<"reset";}void resetRxPeriodAccumulation(bool){calls<<"period";}void primeLegacyAllTxtCursor(){calls<<"prime";}
 bool enterSstvWorkspace();void leaveSstvWorkspace();};
#include "workspace.inc"
int main(int argc,char**argv){QCoreApplication app(argc,argv);for(QString mode:QStringList{"FT8","FT4","FT2","RTTY","JTTY","CW","SSB"}){Sink s;Legacy l;DecodiumBridge b;b.m_audioSink=&s;b.m_legacyBackend=&l;b.m_mode=mode;bool entered=b.enterSstvWorkspace();int during=s.limit;b.leaveSstvWorkspace();int expected=(mode=="RTTY"||mode=="JTTY"||mode=="CW"||mode=="SSB")?48000:0;bool ok=entered&&during==48000&&s.limit==expected&&b.m_monitoring&&!b.m_sstvWorkspaceActive;QTextStream(stdout)<<mode<<" "<<during<<" "<<s.limit<<" "<<ok<<Qt::endl;if(!ok)return 1;}return 0;}
'''
with tempfile.TemporaryDirectory(prefix='sstv-limit-ab-') as tmp:
 p=Path(tmp);(p/'main.cpp').write_text(harness);out=[]
 for name,text in [('before',prior),('after',body)]:
  (p/'workspace.inc').write_text(text);exe=p/name
  subprocess.run(['c++','-std=c++17','-I'+str(p),str(p/'main.cpp'),*flags,'-o',str(exe)],check=True)
  r=subprocess.run([str(exe)],text=True,capture_output=True,check=True);print(name,r.stdout.strip(),flush=True);out.append(r.stdout)
 assert out[0]==out[1]
