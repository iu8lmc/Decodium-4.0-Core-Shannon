#!/usr/bin/env python3
"""Compare direct audio history with the 1.0.1035 baseline (or a supplied ref)."""
import subprocess,tempfile,shlex,sys
from pathlib import Path
root=Path(__file__).resolve().parents[2]
baseline=sys.argv[1] if len(sys.argv)>1 else "bef46fb950bcaf0d98252d0f2a851368ecf3872a"
flags=shlex.split(subprocess.check_output(['pkg-config','--cflags','--libs','Qt6Core'],text=True))
template='''#include <QVector>\n#include <QMutex>\n#include <QMutexLocker>\n#include <QString>\n#include <cstdio>\n#include "src/bridge/StreamingAudioHistory.h"\n#define DECODIUM_HAS_SSTV 1\nbool decodiumBridgeIsStreamingKeyboardMode(const QString &m) { return m == "CW"; }\nstruct Harness { QMutex m_audioBufferMutex; QVector<short> m_audioBuffer; int m_lastWaterfallAudioBufferSize=0; QString m_mode; bool m_sstvWorkspaceActive=false; void append(const QVector<short>& samples) %s };\nint main(){for(int variant=0;variant<6;variant++){Harness h;const char* modes[]={"CW","RTTY","JTTY","SSB","FT8","FT8"};h.m_mode=modes[variant];h.m_sstvWorkspaceActive=variant==4; QVector<short> all; for(int b=0;b<180;b++){QVector<short>x(1200); for(int i=0;i<1200;i++)x[i]=short((b*149+i*31)%%60001-30000); all+=x; int previousSize=h.m_audioBuffer.size(); int previousPosition=h.m_lastWaterfallAudioBufferSize; h.append(x); int removed=previousSize+x.size()-h.m_audioBuffer.size(); if(h.m_audioBuffer != all.last(h.m_audioBuffer.size()) || h.m_lastWaterfallAudioBufferSize != qMax(0, previousPosition-removed))return 3; h.m_lastWaterfallAudioBufferSize=h.m_audioBuffer.size();} quint64 hash=0; for(short s:all) hash=hash*1099511628211ULL+quint16(s); printf("%%d %%d %%llu %%d\\n",variant,int(h.m_audioBuffer.size()),(unsigned long long)hash,int(all.size()));}}\n'''
mode_source=(root/'src/bridge/DecodiumBridgeApplicationModes.cpp').read_text()
mode_start=mode_source.index('static bool isStreamingKeyboardMode(')
mode_end=mode_source.index('// JTTY e CW tengono',mode_start)
mode_code=mode_source[mode_start:mode_end]+'\nbool decodiumBridgeIsStreamingKeyboardMode(QString const& m) { return isStreamingKeyboardMode(m); }\n'
template=template.replace('bool decodiumBridgeIsStreamingKeyboardMode(const QString &m) { return m == "CW"; }',mode_code)
for filename in ('src/bridge/DecodiumBridgeRtlSdrSamples.cpp','src/bridge/DecodiumBridgeTciAudio.cpp'):
 old=subprocess.check_output(['git','show',baseline+':'+filename],cwd=root,text=True);new=(root/filename).read_text()
 def extract(s):
  i=s.index('        QMutexLocker locker(&m_audioBufferMutex);',s.index('void DecodiumBridge::onRtlSdrPcmSamplesReady' if 'RtlSdr' in filename else 'void DecodiumBridge::onTciPcmSamplesReady'))
  start=s.rfind('    {',0,i); end=s.index('\n    }',i)+6
  return s[start:end]
 out=[]
 with tempfile.TemporaryDirectory() as d:
  for name,src in (('base',old),('candidate',new)):
   cpp=Path(d)/'case.cpp';cpp.write_text(template%extract(src));exe=Path(d)/'case'
   subprocess.run(['c++','-std=c++17','-O2','-I',str(root),str(cpp),'-o',str(exe),*flags],check=True)
   output=subprocess.check_output([exe],text=True).splitlines();print(filename,name,output);out.append([x.split() for x in output])
 for a,b in zip(*out):
  assert a[0]==b[0] and a[2:]==b[2:]
  assert int(a[1])==216000
  if int(b[0]) < 5:
   assert int(b[1]) <= 96000
  else:
   assert int(b[1]) == 216000
print('direct source blocks: recent history, slot buffer and input stream match')

# Exercise actual producer blocks across mode changes. Compare all samples
# produced during each slotted phase, even when preceding history was trimmed.
transition_main=r'''
int main() {
    Harness h;
    quint64 phaseHash=0;
    int slottedSamples=0;
    for (int phase=0; phase<8; ++phase) {
        bool const slotted=(phase%2)==1;
        h.m_mode=slotted ? (phase%4==1 ? "FT8" : "FT2") : "RTTY";
        h.m_sstvWorkspaceActive=false;
        QVector<short> expected;
        for (int b=0;b<110;++b) {
            QVector<short> block(1200);
            for(int i=0;i<1200;++i) block[i]=short((phase*193+b*149+i*31)%60001-30000);
            if(slotted) expected += block;
            h.append(block);
            h.m_lastWaterfallAudioBufferSize=h.m_audioBuffer.size();
        }
        if(slotted) {
            if(h.m_audioBuffer.size()<expected.size() || h.m_audioBuffer.last(expected.size())!=expected) return 7;
            for(short sample:expected) phaseHash=phaseHash*1099511628211ULL+quint16(sample);
            slottedSamples+=expected.size();
        }
    }
    printf("%d %llu\n",slottedSamples,(unsigned long long)phaseHash);
}
'''
for filename in ('src/bridge/DecodiumBridgeRtlSdrSamples.cpp','src/bridge/DecodiumBridgeTciAudio.cpp'):
 old=subprocess.check_output(['git','show',baseline+':'+filename],cwd=root,text=True)
 new=(root/filename).read_text()
 outputs=[]
 with tempfile.TemporaryDirectory() as d:
  for name,src in (('base',old),('candidate',new)):
   cpp=Path(d)/'transition.cpp'
   cpp.write_text((template.split('int main(){',1)[0] % extract(src))+transition_main)
   exe=Path(d)/'transition'
   subprocess.run(['c++','-std=c++17','-O2','-I',str(root),str(cpp),'-o',str(exe),*flags],check=True)
   outputs.append(subprocess.check_output([exe],text=True).strip())
 assert outputs[0]==outputs[1],(filename,outputs)
 print(filename,'transition A/B:',outputs[0])
