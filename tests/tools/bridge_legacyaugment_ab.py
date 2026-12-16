#!/usr/bin/env python3
import os,shlex,subprocess,tempfile
from pathlib import Path
R=Path(__file__).resolve().parents[2]
def run(*a,**kw):return subprocess.run(a,check=True,text=True,**kw)
def sec(s,a):i=s.index(a);j=s.index('\n}',i);return s[i:j+2]+'\n'
def section(ref):
 return sec(ref,'QVariantList DecodiumBridge::augmentLegacyMirrorWithAllTxt(').replace('decodiumBridgeDecodeFlowLog(', 'bridgeLog(').replace('decodiumBridgeMirrorEntryKey(', 'decodeMirrorEntryKey(').replace('decodiumBridgeNormalizeRemoteActivityTime(', 'normalizeUtcDisplayToken(')
a=section(run('git','show','bef46fb950bcaf0d98252d0f2a851368ecf3872a:src/bridge/DecodiumBridgeLegacyAugment.cpp',cwd=R,stdout=subprocess.PIPE).stdout)
b=section((R/'src/bridge/DecodiumBridgeLegacyAugment.cpp').read_text())
flags=shlex.split(run('pkg-config','--cflags','--libs','Qt6Core',stdout=subprocess.PIPE).stdout)
with tempfile.TemporaryDirectory(prefix='decodium-legacyaugment-ab-') as tmp:
 d=Path(tmp);(d/'test.cpp').write_text((R/'tests/bridge_refactor_legacyaugment_harness.cpp').read_text());out=[]
 for code in (a,b):
  (d/'bridge_refactor_under_test.inc').write_text(code);run(*shlex.split(os.environ.get('CXX','c++')),'-std=c++17','-I'+str(R/'src/bridge'),str(d/'test.cpp'),str(R/'src/bridge/LegacyDecodeText.cpp'),str(R/'src/bridge/DecodeMessageNormalization.cpp'),*flags,'-o',str(d/'test'));out.append(run(str(d/'test'),stdout=subprocess.PIPE).stdout)
 for name in ('DecodiumBridge.h','DecodeUserFilterConfig.h'):(d/name).write_text('#pragma once\n')
 (d/'production.cpp').write_text((R/'src/bridge/DecodiumBridgeLegacyAugment.cpp').read_text())
 actual=(R/'tests/bridge_refactor_legacyaugment_harness.cpp').read_text().replace('QString stripDecodeApAnnotation(QString s,QString* p){return decodium::decode_message::stripDecodeApAnnotation(s,p);}','').replace('#include "bridge_refactor_under_test.inc"','void decodiumBridgeDecodeFlowLog(const QString& s){bridgeLog(s);} QString decodiumBridgeMirrorEntryKey(const QVariantMap& m){return decodeMirrorEntryKey(m);} QString decodiumBridgeNormalizeRemoteActivityTime(QString s){return normalizeUtcDisplayToken(s);}\n#include "production.cpp"')
 (d/'test.cpp').write_text(actual);run(*shlex.split(os.environ.get('CXX','c++')),'-std=c++17','-I'+str(d),'-I'+str(R/'src/bridge'),str(d/'test.cpp'),str(R/'src/bridge/LegacyDecodeText.cpp'),str(R/'src/bridge/DecodeMessageNormalization.cpp'),*flags,'-o',str(d/'test'));out.append(run(str(d/'test'),stdout=subprocess.PIPE).stdout)
 if out[0]!=out[1] or out[0]!=out[2] or out[0].splitlines()!=['increment|0|1|1|CQ K1ABC FN42','truncate|1|1','rx|0','upgrade|1|120030','filtered|1|CQ K1ABC FN42','msk|1|120045','ap|2|CQ K1ABC FN42|1|2|3|3','ghost-state|2|2|-25','other-mode|1']:raise RuntimeError('unexpected '+repr(out))
 print(out[0],end='')

# Repeat against the production stateful SNR-confirmation portion of the
# ghost filter, with the remaining bridge services isolated by the harness.
ghost_source=(R/'src/bridge/DecodiumBridgeGhostFilter.cpp').read_text()
ghost_start=ghost_source.index('bool DecodiumBridge::looksLikeGhostDecode(')
ghost_end=ghost_source.index('    // NOMINATIVO STRUTTURALMENTE IMPOSSIBILE.',ghost_start)
ghost=ghost_source[ghost_start:ghost_end]+'    return false;\n}\n'
ghost=ghost.replace('{\n', '{\n    ++ghostCalls;\n', 1)
h=(R/'tests/bridge_refactor_legacyaugment_harness.cpp').read_text()
fake='bool looksLikeGhostDecode(const QVariantMap& e)const{++ghostCalls;QString message=e.value("message").toString();bool ok=false;int db=e.value("db").toString().toInt(&ok);QString call=message.section(\' \',1,1);if(ok&&db>=-20)trustedGhostCalls.insert(call);return ok&&db<=-23&&!trustedGhostCalls.contains(call);}'
assert h.count(fake)==1
h=h.replace(fake,'bool looksLikeGhostDecode(QVariantMap const&) const;')
h=h.replace('#include "bridge_refactor_under_test.inc"','bool decodiumBridgeIsStreamingKeyboardMode(QString const&) { return false; }\n'+ghost+'\n#include "bridge_refactor_under_test.inc"')
with tempfile.TemporaryDirectory(prefix='decodium-real-ghost-ab-') as tmp:
 d=Path(tmp);(d/'test.cpp').write_text(h);results=[]
 for code in (a,b):
  (d/'bridge_refactor_under_test.inc').write_text(code)
  run(*shlex.split(os.environ.get('CXX','c++')),'-std=c++17','-I'+str(R/'src/bridge'),str(d/'test.cpp'),str(R/'src/bridge/LegacyDecodeText.cpp'),str(R/'src/bridge/DecodeMessageNormalization.cpp'),*flags,'-o',str(d/'test'))
  results.append(run(str(d/'test'),stdout=subprocess.PIPE).stdout)
 if results[0]!=results[1] or 'ghost-state|2|2|-25' not in results[0]:raise RuntimeError('real ghost confirmation differs: '+repr(results))
 # Verify the scenario catches the earlier unsafe early return.
 bad=b.replace('if (!m_hideGhostDecodes && exactIndexByKey.contains(exactKey))', 'if (exactIndexByKey.contains(exactKey))', 1)
 late='''        // The ghost filter keeps state across rows, so it must run before
        // duplicate suppression whenever enabled.
        if (exactIndexByKey.contains(exactKey)) {
            continue;
        }

'''
 assert bad.count(late)==1;bad=bad.replace(late,'',1)
 (d/'bridge_refactor_under_test.inc').write_text(bad)
 run(*shlex.split(os.environ.get('CXX','c++')),'-std=c++17','-I'+str(R/'src/bridge'),str(d/'test.cpp'),str(R/'src/bridge/LegacyDecodeText.cpp'),str(R/'src/bridge/DecodeMessageNormalization.cpp'),*flags,'-o',str(d/'test'))
 regression=run(str(d/'test'),stdout=subprocess.PIPE).stdout
 if 'ghost-state|1|1|\n' not in regression:raise RuntimeError('The unsafe variant was not detected: '+regression)
 print('actual stateful ghost SNR confirmation: A/B match; unsafe variant loses weak row')
