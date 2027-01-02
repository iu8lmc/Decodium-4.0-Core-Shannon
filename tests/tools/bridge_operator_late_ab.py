#!/usr/bin/env python3
"""Exercise production manual-click token and eligibility, with mocked I/O."""
from pathlib import Path
import shlex, subprocess, tempfile
root=Path(__file__).resolve().parents[2]
s=(root/'src/bridge/DecodiumBridgeDecodeClick.cpp').read_text()
a=s.index('void DecodiumBridge::consumeOperatorFt8LateRequest()')
b=s.index('void DecodiumBridge::engageDxClusterSpot(',a)
methods=s[a:b]
a=s.index('    if (m_operatorDecodeDoubleClickInProgress && m_mode == QStringLiteral("FT8")')
b=s.index('    // Abilita TX:',a)
marker=s[a:b]
enable=(root/'src/bridge/DecodiumBridgeTxEnable.cpp').read_text()
slot=(root/'src/bridge/DecodiumBridgeTxSlot.cpp').read_text()
assert 'if (!v) {\n        consumeOperatorFt8LateRequest();' in enable
assert 'if (m_txPeriod != v) {\n        consumeOperatorFt8LateRequest();' in slot
program=r'''
#include <QCoreApplication>
#include <QScopedValueRollback>
#include <QString>
#include <QVariant>
#include <cassert>
#include <iostream>
// The production convention maps 1 to even, 0 to odd.
bool decodiumBridgeTxPeriodIsEven(int p){return p==1;}
class DecodiumTransceiverManager {}; class DecodiumLegacyBackend {}; class DecodiumOmniRigManager {};
bool supported=true,vox=false,suppressed=false;
bool decodiumBridgeSharedCatSupportsPttDeadline(DecodiumTransceiverManager*,QString const&,DecodiumLegacyBackend*){return supported;}
bool decodiumBridgeSharedCatUsesVox(QObject const*,DecodiumTransceiverManager*,QString const&,DecodiumOmniRigManager*){return vox;}
bool decodiumBridgeCatSuppressedForTx(){return suppressed;}
class DecodiumBridge : public QObject {
public:
 bool m_operatorDecodeDoubleClickInProgress=false,m_manualTxHold=false;
 bool good=true, legacy=true, multi=false;
 qint64 now=30000,m_operatorFt8LateSlot=-1;
 QString m_mode="FT8",m_dxCall="K1ABC", msg="K1ABC 9H1SR JM75",m_operatorFt8LateMessage,m_operatorFt8LateCall;
 int m_operatorFt8LateTx=0,m_currentTx=1,m_txPeriod=1;
 DecodiumTransceiverManager* m_hamlibCat=nullptr; DecodiumLegacyBackend* m_legacyBackend=nullptr;
 DecodiumOmniRigManager* m_omniRigCat=nullptr; QString m_catBackend="hamlib";
 qint64 correctedUtcEpochMs()const{return now;}
 bool shouldUseBridgeAudioForLegacyDigitalTx()const{return legacy;}
 bool multiStreamActive()const{return multi;}
 int effectivePeriodMsForMode(QString const&)const{return 15000;}
 QString buildCurrentTxMessage()const{return msg;}
 void consumeOperatorFt8LateRequest();
 bool isOperatorFt8LateCurrentRequest()const;
 void processOperatorDecodeDoubleClick(QString const&,QString const&,QString const&,int);
 void processDecodeDoubleClick(QString const&,QString const&,QString const&,int);
 void setTxEnabled(bool v){if(!v)consumeOperatorFt8LateRequest();}
 void setTxPeriod(int v){v=v!=0;if(m_txPeriod!=v){consumeOperatorFt8LateRequest();m_txPeriod=v;}}
};
@METHODS@
void DecodiumBridge::processDecodeDoubleClick(QString const&,QString const&,QString const&,int){
 if(!m_operatorDecodeDoubleClickInProgress)consumeOperatorFt8LateRequest();
 if(!good)return;
 @MARKER@
}
int main(int argc,char**argv){QCoreApplication app(argc,argv);DecodiumBridge b;
 auto gui=[&]{b.processOperatorDecodeDoubleClick("x","x","x",1234);};
 auto automatic=[&]{b.processDecodeDoubleClick("x","x","x",1234);};
 automatic();assert(!b.isOperatorFt8LateCurrentRequest());
 gui();assert(b.isOperatorFt8LateCurrentRequest());
 b.now=37500;assert(b.isOperatorFt8LateCurrentRequest());
 b.now=45000;assert(!b.isOperatorFt8LateCurrentRequest());
 b.now=30000;b.consumeOperatorFt8LateRequest();b.m_txPeriod=0;gui();assert(!b.isOperatorFt8LateCurrentRequest());
 b.m_txPeriod=1;b.good=false;gui();assert(!b.isOperatorFt8LateCurrentRequest());
 b.good=true;gui();assert(b.isOperatorFt8LateCurrentRequest());b.msg="CHANGED";assert(!b.isOperatorFt8LateCurrentRequest());
 b.msg="K1ABC 9H1SR JM75";gui();b.m_dxCall="OTHER";assert(!b.isOperatorFt8LateCurrentRequest());
 b.m_dxCall="K1ABC";gui();b.m_currentTx=2;assert(!b.isOperatorFt8LateCurrentRequest());
 b.m_currentTx=1;gui();b.m_manualTxHold=true;assert(!b.isOperatorFt8LateCurrentRequest());
 b.m_manualTxHold=false;gui();b.m_mode="FT4";assert(!b.isOperatorFt8LateCurrentRequest());
 b.m_mode="FT8";gui();automatic();assert(!b.isOperatorFt8LateCurrentRequest());
 gui();b.consumeOperatorFt8LateRequest();assert(!b.isOperatorFt8LateCurrentRequest());
 b.legacy=false;gui();assert(!b.isOperatorFt8LateCurrentRequest());b.legacy=true;b.multi=true;gui();assert(!b.isOperatorFt8LateCurrentRequest());
 b.multi=false;gui();b.setTxEnabled(false);b.setTxEnabled(true);assert(!b.isOperatorFt8LateCurrentRequest());
 gui();b.setTxPeriod(0);b.setTxPeriod(1);assert(!b.isOperatorFt8LateCurrentRequest());
 supported=false;gui();assert(!b.isOperatorFt8LateCurrentRequest());supported=true;
 vox=true;gui();assert(!b.isOperatorFt8LateCurrentRequest());vox=false;
 suppressed=true;gui();assert(!b.isOperatorFt8LateCurrentRequest());suppressed=false;
 std::cout<<"PASS GUI-only token; invalid input, mode, parity, slot rollover, message, partner, selection, halt, auto and consume guards\\n";
}
'''.replace('@METHODS@',methods).replace('@MARKER@',marker)
flags=shlex.split(subprocess.check_output(['pkg-config','--cflags','--libs','Qt6Core'],text=True))
with tempfile.TemporaryDirectory(prefix='decodium-click-token-') as tmp:
 p=Path(tmp);(p/'test.cpp').write_text(program)
 subprocess.run(['c++','-std=c++17',str(p/'test.cpp'),*flags,'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
