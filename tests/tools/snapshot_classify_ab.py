#!/usr/bin/env python3
"""Compare actual snapshot classification blocks against the 1.0.1035 base."""
import argparse
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
REF = 'bef46fb950bcaf0d98252d0f2a851368ecf3872a'

def section(source, begin, end):
    start = source.index(begin)
    return source[start:source.index(end, start)]

def make_program(source):
    key = section(source, 'static QString decodeUiPredicateCacheKey(', 'static bool decodeUiEntryPassesBandFilters(')
    classify = section(source, '    auto classifySource = ', '    bool const needsBandSource =')
    return r'''#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHash>
#include <QVariantMap>
#include <QVector>
#include <cstdio>
#include <sys/resource.h>
static QString decodiumBridgeMirrorEntryKey(QVariantMap const& e) { return e.value("message").toString(); }
struct DecodeUiClassifiedSource { QVariantList entries; QVector<quint8> ghostRejected; QVector<quint8> rxMembership; };
''' + key + r'''
class Harness {
public:
 bool m_hideGhostDecodes=false;
 QHash<QString,bool> m_decodeUiGhostCache,m_decodeUiRxMembershipCache;
 bool looksLikeGhostDecode(QVariantMap const& e) { return e.value("ghost").toBool(); }
 bool entryBelongsToCurrentQso(QVariantMap const& e, bool) { return e.value("member").toBool(); }
 DecodeUiClassifiedSource classify(QVariantList const& input, bool needsRxMembership) {
  QString const rxStateKey=QStringLiteral("W1XYZ|K1ABC|partner");
''' + classify + r'''
  return classifySource(input);
 }
};
int main(int argc,char**argv){
 QCoreApplication app(argc,argv); QVariantList input;
 for(int i=0;i<350;i++) { QVariantMap e{{"message",QString("CQ K%1ABC FN31").arg(i)}, {"mode","FT8"}, {"db",QString::number(i%30)}, {"freq",QString::number(400+i)}, {"ghost",i%7==0}, {"member",i%5==0}}; input.append(e); }
 QVariantMap special{{"message",QString::fromUtf8("CQ K1ABC | ☃")},{"mode",QString::fromUtf8("FT8 é")},{"freq",1500},{"quality",QString(QChar(0xd800))},{"aptype",QString(QChar(0))},{"isTx",true},{"isB4",true}};
 input.append(special);
 if(qEnvironmentVariableIsSet("DECODIUM_CLASSIFY_KEYS_DUMP")){for(auto const& value:input){QString key=decodeUiPredicateCacheKey(value.toMap());QByteArray bytes(reinterpret_cast<char const*>(key.utf16()),key.size()*int(sizeof(char16_t)));std::printf("%s\n",bytes.toHex().constData());}return 0;}
 quint64 checksum=0; for(auto const& value:input){QString key=decodeUiPredicateCacheKey(value.toMap());checksum=checksum*131+quint64(key.size());for(QChar c:key)checksum=checksum*131+c.unicode();}
 for(int mode=0;mode<4;mode++){Harness h;h.m_hideGhostDecodes=mode&1;auto out=h.classify(input,mode&2);if(out.entries!=input||out.ghostRejected.size()!=input.size()||out.rxMembership.size()!=input.size())return 2;for(int i=0;i<input.size();i++){bool ghost=(mode&1)&&input[i].toMap().value("ghost").toBool();bool member=(mode&2)&&!ghost&&input[i].toMap().value("member").toBool();if(out.ghostRejected[i]!=ghost||out.rxMembership[i]!=member)return 3;checksum=checksum*131+out.ghostRejected[i]+3*out.rxMembership[i];}}
 Harness h;h.m_hideGhostDecodes=qEnvironmentVariableIsSet("DECODIUM_CLASSIFY_BENCH_GHOST");QElapsedTimer t;t.start();for(int i=0;i<2000;i++){auto out=h.classify(input,false);checksum+=out.ghostRejected.size()+out.rxMembership.size();}auto elapsed=t.nsecsElapsed();rusage u{};getrusage(RUSAGE_SELF,&u);std::printf("checksum=%llu elapsed_ms=%.3f rss=%lld\n",(unsigned long long)checksum,elapsed/1e6,(long long)u.ru_maxrss);
}
'''

def main():
    p=argparse.ArgumentParser();p.add_argument('--baseline',default=REF);p.add_argument('--repeats',type=int,default=3);args=p.parse_args()
    name='src/bridge/DecodiumBridgeDecodeUiSnapshot.cpp'
    old=subprocess.check_output(['git','show',args.baseline+':'+name],cwd=ROOT,text=True)
    new=(ROOT/name).read_text()
    flags=shlex.split(subprocess.check_output(['pkg-config','--cflags','--libs','Qt6Core'],text=True))
    with tempfile.TemporaryDirectory(prefix='decodium-classify-ab-') as tmp:
        d=Path(tmp);executables=[]
        for label,source in [('before',old),('after',new)]:
            cpp=d/(label+'.cpp');cpp.write_text(make_program(source));exe=d/label
            subprocess.run([os.environ.get('CXX','c++'),'-O3','-std=c++17',str(cpp),*flags,'-o',str(exe)],check=True)
            executables.append(exe)
        dump_env=dict(os.environ, DECODIUM_CLASSIFY_KEYS_DUMP='1')
        dumps=[subprocess.check_output([exe],env=dump_env) for exe in executables]
        if dumps[0]!=dumps[1]: raise RuntimeError('Predicate key bytes differ')
        print('predicate key UTF-16 bytes: identical',flush=True)
        checksums=set()
        for i in range(args.repeats):
            for index in ([0,1] if i%2==0 else [1,0]):
                output=subprocess.check_output([executables[index]],text=True).strip();checksums.add(output.split()[0]);print(('before','after')[index],output,flush=True)
        if len(checksums)!=1: raise RuntimeError('Classification results differ')

if __name__=='__main__':main()
