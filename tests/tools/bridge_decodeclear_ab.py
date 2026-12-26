#!/usr/bin/env python3
"""A/B clear operations using real temporary files and substitute collaborators."""
import os,shlex,subprocess,tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
def run(*a,**kw):return subprocess.run(a,check=True,text=True,**kw)
def section(s,a,b=None):i=s.index(a);return s[i:s.index(b,i) if b else len(s)]
b=run('git','show','v1.0.737:src/bridge/DecodiumBridge.cpp',cwd=ROOT,stdout=subprocess.PIPE).stdout
old=section(b,'void DecodiumBridge::clearDecodeList()','void DecodiumBridge::clearRemoteActivityCache(')
new=section((ROOT/'src/bridge/DecodiumBridgeDecodeClear.cpp').read_text(),'void DecodiumBridge::clearDecodeList()','void DecodiumBridge::primeLegacyAllTxtCursor()').replace('decodiumBridgeDecodeClearLog(', 'bridgeLog(').replace('decodiumBridgeDecodeRxClearEntryKey(', 'decodeRxClearEntryKey(').replace('decodiumBridgeMirrorEntryKey(', 'decodeMirrorEntryKey(')
flags=shlex.split(run('pkg-config','--cflags','--libs','Qt6Core',stdout=subprocess.PIPE).stdout)
with tempfile.TemporaryDirectory(prefix='decodium-clear-ab-') as t:
 d=Path(t);h=(ROOT/'tests/bridge_refactor_decodeclear_harness.cpp').read_text();out=[]
 for code in (old,new):
  (d/'bridge_refactor_under_test.inc').write_text(code);(d/'test.cpp').write_text(h)
  run(*shlex.split(os.environ.get('CXX','c++')),'-std=c++17',str(d/'test.cpp'),*flags,'-o',str(d/'test'))
  out.append(run(str(d/'test'),stdout=subprocess.PIPE).stdout)
 common=lambda value:'\n'.join(line for line in value.splitlines() if not line.startswith('trim='))
 if common(out[0])!=common(out[1]):raise RuntimeError('clear outputs differ')
 trim=lambda value:next((line for line in value.splitlines() if line.startswith('trim=')), '')
 if trim(out[0])!='trim=41|99':raise RuntimeError('baseline trim state changed unexpectedly: '+trim(out[0]))
 if trim(out[1])!='trim=-1|0':raise RuntimeError('new clear path did not invalidate the RX trim cache: '+trim(out[1]))
 print('before',common(out[0]),trim(out[0]),sep='\n')
 print('after',common(out[1]),trim(out[1]),sep='\n')
