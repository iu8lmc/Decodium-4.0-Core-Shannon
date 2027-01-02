#!/usr/bin/env python3
"""Compare existing direct-TX behaviour and verify failure notifications."""
from pathlib import Path
p = Path(__file__).with_name('bridge_directaudiotx_ab.py')
s = p.read_text().replace('assert old==new', '')
s = s.replace('QStringList events;void bridgeLog', 'int outcomeCount=0;QStringList events;void bridgeLog')
s = s.replace('void ft2LinkTxOutcome(QVariantMap,bool){}', 'void ft2LinkTxOutcome(QVariantMap,bool ok){if(!ok)++outcomeCount;}')
s = s.replace('show("ft-ok",b);}', 'show("ft-ok",b);std::cout<<"OUTCOMES:"<<outcomeCount<<"\\n";}')
s = s.replace('assert out[0]==out[1];v=out[0]', 'assert out[0].endswith("OUTCOMES:0\\n");assert out[1].endswith("OUTCOMES:5\\n");assert out[0].rsplit("OUTCOMES:",1)[0]==out[1].rsplit("OUTCOMES:",1)[0];v=out[0]')
exec(compile(s,str(p),'exec'), {'__file__':str(p),'__name__':'__main__'})
print('All five rejected direct-TX requests reported failure')
