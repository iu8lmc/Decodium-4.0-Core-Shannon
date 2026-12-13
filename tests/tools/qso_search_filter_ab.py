#!/usr/bin/env python3
"""Compare original and current QSO filtering on the same synthetic cache."""
import os
import shlex
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
path = 'src/bridge/DecodiumBridgeQsoCache.cpp'
original = subprocess.check_output(['git','show','v1.0.1032:'+path],cwd=root,text=True)
current = (root/path).read_text()
prefix = (root/'tests/bridge_refactor_qso_cache_harness.cpp').read_text().split('int main(',1)[0]
prefix = prefix.replace('#include <iostream>', '#include <iostream>\n#include <QCryptographicHash>\n#include <QJsonDocument>')
main = r'''
#include "DecodiumLogging.hpp"
void DecodiumLogging::diag(DiagCategory, const QString&) {}
int main(int argc,char**argv) {
 QCoreApplication app(argc,argv); QTemporaryDir dir; DecodiumBridge b;
 b.path=dir.filePath("log.adi"); QFile file(b.path); if(!file.open(QIODevice::WriteOnly))return 2; file.write("x");file.close();
 QFileInfo info(b.path); b.m_qsoSearchCacheReady=true; b.m_qsoSearchCachePath=b.path;
 b.m_qsoSearchCacheModified=info.lastModified(); b.m_qsoSearchCacheSize=info.size();
 QStringList calls={"k1abc"," IU8LMC ","Å1xyz","", "W9zzz"};
 QStringList grids={"FN42"," jn70 ","", "AA00"};
 QStringList bands={"20m","40M","", " 15m "};
 QStringList modes={"FT8"," ft4 ","FT2",""};
 QStringList dates={"2026-11-07 12:00","2025-01-02 08:30","", "bad-date"};
 for(int i=0;i<6000;++i) {
    auto call=calls[i%5].trimmed().toUpper();
    auto grid=grids[(i/5)%4].trimmed().toUpper();
    auto band=bands[(i/20)%4].trimmed().toUpper();
    auto mode=modes[(i/80)%4].trimmed().toUpper();
    auto date=dates[(i/320)%4];
    auto comment=QString(i%3==0?"Alpha beta":"other");
#ifdef QSO_LEGACY_ROWS
    b.m_qsoSearchCacheRows.append(QVariantMap{
        {"exportIndex",i},{"call",call},{"grid",grid},{"band",band},
        {"mode",mode},{"dateTime",date},{"comment",comment}});
#else
    QsoLogRow row;
    row.exportIndex=i; row.call=call; row.grid=grid; row.band=band;
    row.mode=mode; row.dateTime=date; row.comment=comment;
    b.m_qsoSearchCacheRows.append(row);
#endif
 }
 QStringList needles={"","abc","ß","alpha","20m","2026","fn42","none"};
 QStringList bandFilters={"","20m","40M"," 15m "};
 QStringList modeFilters={"","ft8","FT4","FT2"};
 QStringList froms={"","2026-01-01","abc","20/25/01/02"};
 QStringList tos={"","2026-11-07","@@","2025.12.31"};
 QCryptographicHash hash(QCryptographicHash::Sha256); int cases=0; qint64 total=0;
 QElapsedTimer timer; timer.start();
 for(const auto& needle:needles) for(const auto& band:bandFilters)
  for(const auto& mode:modeFilters) for(int d=0;d<4;++d) {
   QVariantList rows=b.searchQsos(needle,band,mode,froms[d],tos[(d+cases)%4]);
   for (auto const& row : std::as_const(rows)) {
     hash.addData(QByteArray::number(row.toMap().value("exportIndex").toInt()));
     hash.addData(QByteArray(","));
   }
   hash.addData(QByteArray::number(rows.size())); total+=rows.size(); ++cases;
  }
 std::cout << cases << " " << total << " " << hash.result().toHex().constData() << "\n";
 std::cerr << "elapsed_ms=" << timer.elapsed() << "\n";
}
'''
with tempfile.TemporaryDirectory(prefix='decodium-qso-filter-') as tmp:
    tmpdir=Path(tmp)
    harness=tmpdir/'harness.cpp';harness.write_text(prefix+main)
    flags=shlex.split(subprocess.check_output(['pkg-config','--cflags','--libs','Qt6Core'],text=True))
    bridge=root/'src/bridge'
    legacy_header=tmpdir/'DecodiumBridgeQsoCacheInternal.h'
    legacy_header.write_bytes(subprocess.check_output(
        ['git','show','v1.0.1032:src/bridge/DecodiumBridgeQsoCacheInternal.h'],cwd=root))
    outputs=[]
    for name, source in [('old',original),('current',current)]:
        body=source[source.index('int         DecodiumBridge::qsoCount()'):]
        body=body.replace('decodiumBridgeCountAdifRecords(', 'countAdifRecordsLightweight(').replace('decodiumBridgeLogbookLog(', 'bridgeLog(')
        (tmpdir/'bridge_refactor_qso_cache.inc').write_text(body)
        exe=tmpdir/name
        extra=['-DQSO_LEGACY_ROWS']
        if name=='current':
            legacy_header.unlink()
            extra=[bridge/'DecodiumQsoSnapshot.cpp',bridge/'AdifDocumentInternal.cpp',
                   bridge/'AdifExportSanitizer.cpp',root/'src/core/helper_functions.cpp']
        subprocess.run([*shlex.split(os.environ.get('CXX','c++')), '-O2','-std=c++17',
                        '-I'+str(tmpdir),'-I'+str(bridge),'-I'+str(root/'src/core'),
                        str(harness),*extra,*flags,'-o',str(exe)],check=True)
    for name in ('old','current','current','old'):
        result=subprocess.run([str(tmpdir/name)],text=True,capture_output=True,check=True)
        outputs.append(result.stdout)
        print(name,result.stdout.strip(),result.stderr.strip(),flush=True)
    if len(set(outputs))!=1: raise RuntimeError('filtered output differs')
