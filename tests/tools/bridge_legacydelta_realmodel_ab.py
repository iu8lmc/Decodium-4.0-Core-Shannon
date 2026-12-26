#!/usr/bin/env python3
"""Compare extracted legacy deltas against the real Qt DecodeListModel."""
import os,shlex,subprocess,tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
def run(*a,**kw):return subprocess.run(a,check=True,text=True,**kw)
def sec(s,a,b=None):i=s.index(a);return s[i:s.index(b,i) if b else len(s)]
b=run('git','show','bef46fb950bcaf0d98252d0f2a851368ecf3872a:src/bridge/DecodiumBridgeLegacyDecodeDelta.cpp',cwd=ROOT,stdout=subprocess.PIPE).stdout
old=sec(b,'static QVariantMap decodeDeltaBoundaryEntry(')
new=sec((ROOT/'src/bridge/DecodiumBridgeLegacyDecodeDelta.cpp').read_text(),'static QVariantMap decodeDeltaBoundaryEntry(')
h=(ROOT/'tests/bridge_refactor_legacydelta_harness.cpp').read_text();a=h.index('class DecodeListModel {');z=h.index('class DecodiumBridge',a);h=h[:a]+'#include "DecodeListModel.h"\n#include "DecodiumLogging.hpp"\nvoid DecodiumLogging::diag(DiagCategory,const QString&) {}\n'+h[z:]
h=h.replace('band.rows={row("120000","old")};full.rows=band.rows;rx.rows=band.rows;', 'band.setEntries({row("120000","old")});full.setEntries({row("120000","old")});rx.setEntries({row("120000","old")});')
h=h.replace('if(!b.applyLegacyBandModelDelta({row("120015","new")})||band.count()!=3', 'if(!b.applyLegacyBandModelDelta({row("120015","new")}))return 20;pump(80);if(band.count()!=3')
h=h.replace('if(!b.applyLegacyRxModelDelta({row("120015","rx")})||rx.count()!=3', 'if(!b.applyLegacyRxModelDelta({row("120015","rx")}))return 21;pump(80);if(rx.count()!=3')
h=h.replace('band.rows={row("120030","old")};full.rows=band.rows;', 'band.setEntries({row("120030","old")});full.setEntries({row("120030","old")});')
flags=shlex.split(run('pkg-config','--cflags','--libs','Qt6Core',stdout=subprocess.PIPE).stdout)
moc=run('qtpaths','--query','QT_INSTALL_LIBEXECS',stdout=subprocess.PIPE).stdout.strip()+'/moc'
with tempfile.TemporaryDirectory(prefix='decodium-realmodel-ab-') as t:
 d=Path(t);out=[];run(moc,str(ROOT/'src/models/DecodeListModel.h'),'-o',str(d/'moc_model.cpp'))
 for code in (old,new):
  (d/'bridge_refactor_under_test.inc').write_text(code);(d/'test.cpp').write_text(h)
  run(*shlex.split(os.environ.get('CXX','c++')),'-std=c++17','-I'+str(ROOT/'src/models'),'-I'+str(ROOT/'src/bridge'),str(d/'test.cpp'),str(ROOT/'src/models/DecodeListModel.cpp'),str(d/'moc_model.cpp'),*flags,'-o',str(d/'test'))
  out.append(run(str(d/'test'),stdout=subprocess.PIPE).stdout)
 if out[0]!=out[1]:raise RuntimeError('real model output differs')
 print('real DecodeListModel: '+out[1],end='')
 shared=h.split('int main(',1)[0]+r'''
 int main(int argc,char**argv){QCoreApplication app(argc,argv);DecodiumBridge b;DecodeListModel band,rx;
 b.m_bandActivityModel=&band;b.m_fullSpectrumModel=&band;b.m_rxDecodeModel=&rx;
 band.setEntries({row("120000","old")});
 if(!b.applyLegacyBandModelDelta({row("120015","new")}))return 1;
 pump(180);
 if(band.count()!=3||band.entry(0).value("message")!="old"||!band.entry(1).value("isSeparator").toBool()||band.entry(2).value("message")!="new")return 2;
 if(!b.m_pendingLegacyFullSpectrumDelta.isEmpty()||b.m_legacyFullSpectrumDeltaTimer)return 3;
 b.m_decodeNewestFirst=true;band.setEntries({row("120030","old")});
 if(!b.applyLegacyBandModelDelta({row("120015","previous")}))return 4;pump(180);
 if(band.count()!=3||band.entry(0).value("message")!="previous"||!band.entry(1).value("isSeparator").toBool())return 5;
 std::cout<<"shared model ordering and no duplicate queue: OK\n";}
 '''
 (d/'bridge_refactor_under_test.inc').write_text(new);(d/'test.cpp').write_text(shared)
 run(*shlex.split(os.environ.get('CXX','c++')),'-std=c++17','-I'+str(ROOT/'src/models'),'-I'+str(ROOT/'src/bridge'),str(d/'test.cpp'),str(ROOT/'src/models/DecodeListModel.cpp'),str(d/'moc_model.cpp'),*flags,'-o',str(d/'test'))
 print(run(str(d/'test'),stdout=subprocess.PIPE).stdout,end='')
