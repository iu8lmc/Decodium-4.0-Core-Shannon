#!/usr/bin/env python3
"""Compare decode model construction and signal wiring in isolated apps."""
import json, os, secrets, shutil, socket, subprocess, tempfile, shlex
from pathlib import Path
r=Path(__file__).resolve().parents[2]; main=r/'src/bridge/DecodiumBridgeConstructor.cpp'; mod=r/'src/bridge/DecodiumBridgeDecodeModelInit.cpp'; sstv=r/'src/bridge/DecodiumBridgeSstv.cpp'; qml=r/'build/qml/decodium/Main.qml'
m,n,s,q=(p.read_text() for p in (main,mod,sstv,qml)); fixture=(r/'tests/bridge_refactor_fixtures/decode_model_init_before.inc').read_text()
anchor='QVariantMap DecodiumBridge::logSstvQso(const QVariantMap& values)\n{'; assert s.count(anchor)==1
inj='''
#if DECODIUM_HAS_SSTV
 {Q_UNUSED(values);int display=0;auto conn=connect(this,&DecodiumBridge::displayFrequencyChanged,this,[&display](){++display;});emit frequencyChanged();emit txFrequencyChanged();emit transmittingChanged();emit tuningChanged();emit modeChanged();disconnect(conn);m_clearedRxDecodeKeys.insert(QStringLiteral("synthetic"));emit dxCallChanged();bool dxCleared=m_clearedRxDecodeKeys.isEmpty();m_clearedRxDecodeKeys.insert(QStringLiteral("synthetic"));emit callsignChanged();bool callCleared=m_clearedRxDecodeKeys.isEmpty();bool models=m_bandActivityModel&&m_fullSpectrumModel&&m_rxDecodeModel&&m_bandActivityModel->objectName()==QStringLiteral("bandActivity")&&(m_fullSpectrumModel==m_bandActivityModel||m_fullSpectrumModel->objectName()==QStringLiteral("fullSpectrum"))&&m_rxDecodeModel->objectName()==QStringLiteral("signalRx");bool ok=display==5&&dxCleared&&callCleared&&models;return {{"wasShutdown",!ok},{"shutdown",ok},{"display",display},{"dxCleared",dxCleared},{"callCleared",callCleared},{"models",models},{"cat",m_catConnected},{"tx",m_transmitting}};}
#endif
'''

probe='''\n Timer {interval:9000;running:true;repeat:false;onTriggered:{bridge.setSetting("ShutdownSynthetic", "persisted");console.log('[DISPLAY-FREQ-LAB] '+JSON.stringify(bridge.logSstvQso({})));Qt.quit();}}\n'''

def relink_without_keychain():
 # A test-only executable avoids interactive system keychain prompts. The
 # application and its production security settings remain unchanged.
 build=r/'build'; d=build/'CMakeFiles/decodium_qml.dir'
 flags=dict(line.strip().split(' = ',1) for line in (d/'flags.make').read_text().splitlines() if ' = ' in line)
 source=(r/'src/security/SecureSettings.cpp').read_text(); signature='bool available () const override\n    {'
 assert source.count(signature)==1
 generated=build/'decode-model-test-settings.cpp'; generated.write_text(source.replace(signature,signature+' return false;'))
 obj=build/'decode-model-test-settings.o'; binary=build/'decodium-model-probe'
 cmd=['c++']+sum([shlex.split(flags[key]) for key in ('CXX_DEFINES','CXX_INCLUDES','CXX_FLAGS')],[])+['-include','wsjtx_config.h','-I'+str(r/'src/security'),'-c',str(generated),'-o',str(obj)]
 subprocess.run(cmd,cwd=build,check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
 cmd=shlex.split((d/'link.txt').read_text());cmd[cmd.index('-o')+1]=str(binary);cmd.insert(cmd.index('libwsjt_qt.a'),str(obj))
 subprocess.run(cmd,cwd=build,check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
 subprocess.run(['codesign','--force','-s','-',str(binary)],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
 return binary

rigs=[]; results=[]
try:
 sstv.write_text(s.replace('#include "DecodiumBridge.h"','#include "DecodiumBridge.h"\n#include <QBuffer>\n#include "DecodeListModel.h"',1).replace(anchor,anchor+inj,1))
 for label in ('before','after'):
  if label=='before':
   point='    initialiseDecodeModels();\n'; assert m.count(point)==1
   declarations='#include "DecodiumBridgeDecodeUiFlags.h"\n#include "DecodeListModel.h"\n#include <utility>\n'
   main.write_text(m.replace('#include "DecodiumBridge.h"', '#include "DecodiumBridge.h"\n'+declarations,1).replace(point,fixture,1));mod.write_text(n)
  else:main.write_text(m);mod.write_text(n)
  build=subprocess.run(['cmake','--build','build','--target','decodium_qml','-j','2'],cwd=r,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
  if build.returncode:raise RuntimeError(build.stdout[-12000:])
  test_binary=relink_without_keychain()
  qml.write_text(q.replace('GlassApplicationWindow {','GlassApplicationWindow {'+probe,1));rig='DecodeModelInit'+secrets.token_hex(5);rigs.append(rig)
  with tempfile.TemporaryDirectory(prefix='decodium-display-frequency-') as tmp:
   env=os.environ.copy();env.update(DECODIUM_LAB_SETTINGS_DIR=tmp,DECODIUM_DISABLE_QML_CACHE='1',QT_QPA_PLATFORM='offscreen',QT_QPA_PLATFORM_PLUGIN_PATH='/opt/homebrew/share/qt/plugins/platforms',QT_QUICK_BACKEND='software')
   sockets=[]
   for port in (2237,2239):
    sock=socket.socket(socket.AF_INET,socket.SOCK_DGRAM);sock.bind(('127.0.0.1',port));sockets.append(sock)
   policy='(version 1)(allow default)(deny network*)(allow network-inbound (local ip "localhost:*"))(allow network-outbound (remote ip "localhost:2237"))(allow network-outbound (remote ip "localhost:2239"))'
   cmd=['sandbox-exec','-p',policy,str(test_binary),'--test-mode','--rig-name',rig,'--lab-no-cat','--lab-no-monitor','--lab-quit-ms','25000']
   result=subprocess.run(cmd,cwd=r,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=45)
   rows=[line.split('[DISPLAY-FREQ-LAB] ',1)[1] for line in result.stdout.splitlines() if '[DISPLAY-FREQ-LAB] ' in line]
   if result.returncode or len(rows)!=1:raise RuntimeError(result.stdout[-8000:])
   val=json.loads(rows[0]);assert not val['wasShutdown'] and val['shutdown'] and not val['cat'] and not val['tx'],val
   readProbe="\n Timer {interval:9000;running:true;repeat:false;onTriggered:{console.log('[SHUTDOWN-READ] '+String(bridge.getSetting('ShutdownSynthetic','missing')));Qt.quit();}}\n"
   qml.write_text(q.replace('GlassApplicationWindow {','GlassApplicationWindow {'+readProbe,1))
   reopened=subprocess.run(cmd,cwd=r,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=45)
   persisted=[line.split('[SHUTDOWN-READ] ',1)[1] for line in reopened.stdout.splitlines() if '[SHUTDOWN-READ] ' in line]
   if reopened.returncode or persisted!=['persisted']:raise RuntimeError('persistence readback failed: '+reopened.stdout[-8000:])
   val['readback']=persisted[0];results.append(val);print(label,json.dumps(val,sort_keys=True),flush=True)
 assert results[0]==results[1]
finally:
 for p,content in ((main,m),(mod,n),(sstv,s),(qml,q)):p.write_text(content)
 for rig in rigs:
  for parent in (Path.home()/'.qttest/Library/Application Support/IU8LMC',Path.home()/'.qttest/Library/Caches/IU8LMC'):
   p=parent/('Decodium - '+rig+' - test')
   if p.is_dir():shutil.rmtree(p)
 subprocess.run(['cmake','--build','build','--target','decodium_qml','-j','2'],cwd=r,check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
