#!/usr/bin/env python3
"""Exercise bulk ADIF selection in both log panels with an isolated test log."""
import json,os,secrets,shutil,subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]; qml=root/'build/qml/decodium/Main.qml'; original=qml.read_text(); rig='LogBulk'+secrets.token_hex(4)
with tempfile.TemporaryDirectory(prefix='decodium-log-bulk-') as tmp:
 source=Path(tmp)/'input.adi'; out=Path(tmp)/'selected.adi'; source.write_text('Synthetic ADIF\n<EOH>\n'+''.join(f'<CALL:6>K1{i:04d} <QSO_DATE:8>20261201 <TIME_ON:6>{i//3600:02d}{(i//60)%60:02d}{i%60:02d} <BAND:3>{"20M" if i<70 else "40M"} <MODE:3>FT8 <EOR>\n' for i in range(130)))
 probe='''
 property var bulkA: null; property var bulkB: null; property string bulkPath:""; property int bulkStep:0; property int bulkTicks:0
 Timer { interval:500; running:true; repeat:true; onTriggered:{
  if(bulkStep===0) { if(++bulkTicks<12)return; var name="Synthetic__RIG__"; if(!bridge.createLogbook(name,false)){console.log("[BULK] FAIL create");stop();return;} var profiles=bridge.logbookProfiles();for(var i=0;i<profiles.length;i++) if(profiles[i].name===name)bulkPath=profiles[i].path; if(bulkPath.indexOf("/.qttest/")<0 || !bridge.importAdif(__SOURCE__)){console.log("[BULK] FAIL setup");stop();return;}bridge.warmLogCacheAsync();bulkStep=1;bulkTicks=0;return; }
  if(bulkStep===1) {var all=bridge.searchQsos("","","","","");if(all.length!==130 && ++bulkTicks<50)return;if(all.length!==130){console.log("[BULK] FAIL count="+all.length);stop();return;}var a=Qt.createComponent("components/LogWindow.qml");var b=Qt.createComponent("components/LogWindowContent.qml");if(a.status!==Component.Ready||b.status!==Component.Ready){console.log("[BULK] FAIL component "+a.errorString()+" "+b.errorString());stop();return;}bulkA=a.createObject(mainWindow.contentItem);bulkB=b.createObject(mainWindow.contentItem,{width:900,height:600});bulkA.refreshLog();bulkB.refreshLog();bulkStep=2;return;}
  if(bulkStep===2) {var failures=[];for(var p=0;p<2;p++){var panel=p?bulkB:bulkA;var stats=bridge.refreshQsoListModel(panel.qsoList,"","20M","");if(stats.totalQsos!==70) failures.push("filter-"+p+"-"+stats.totalQsos);var oldRows=bridge.searchQsos("","20M","","","");panel.exportSelection=({});for(var j=0;j<oldRows.length;j++)panel.toggleExportRow(oldRows[j]);var manual=Object.keys(panel.exportSelection).sort().join(",");panel.selectFilteredForExport();if(manual!==Object.keys(panel.exportSelection).sort().join(","))failures.push("ab-"+p);if(panel.exportSelectionCount!==70)failures.push("select-"+p+"-"+panel.exportSelectionCount);var rows=Object.keys(panel.exportSelection).map(function(k){return panel.exportSelection[k]});var stale=rows.slice();stale[0]=Object.assign({},rows[0],{exportFingerprint:"invalid"});if(bridge.exportSelectedToAdif(__OUTPUT__,stale))failures.push("stale-"+p);if(bridge.exportSelectedToAdif(bulkPath,rows))failures.push("overwrite-"+p);if(!bridge.exportSelectedToAdif(__OUTPUT__,rows))failures.push("export-"+p);bridge.refreshQsoListModel(panel.qsoList,"","","");panel.selectFilteredForExport();if(panel.exportSelectionCount!==130)failures.push("all-"+p+"-"+panel.exportSelectionCount);}
  console.log("[BULK] "+(failures.length?"FAIL "+failures.join(","):"PASS filtered=70 all=130 panels=2"));bridge.deleteLogbook(bulkPath,true);stop();Qt.quit(); }
 }}
 '''.replace('__RIG__',rig).replace('__SOURCE__',json.dumps(str(source))).replace('__OUTPUT__',json.dumps(str(out)))
 try:
  assert original.count('GlassApplicationWindow {')==1
  qml.write_text(original.replace('GlassApplicationWindow {','GlassApplicationWindow {'+probe,1))
  env=os.environ.copy();env.update(DECODIUM_LAB_SETTINGS_DIR=tmp,DECODIUM_DISABLE_QML_CACHE='1',DECODIUM_FORCE_STANDALONE_UDP='1',QT_QPA_PLATFORM='offscreen',QT_QUICK_BACKEND='software')
  cmd=[str(root/'build/decodium'),'--test-mode','--rig-name',rig,'--lab-no-cat','--lab-no-monitor','--lab-quit-ms','60000']
  result=subprocess.run(['sandbox-exec','-p','(version 1)(allow default)(deny network*)']+cmd,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=80)
  for line in result.stdout.splitlines():
   if '[BULK]' in line:print(line)
  if result.returncode or '[BULK] PASS' not in result.stdout: print(result.stdout[-7000:]);raise SystemExit(1)
  data=out.read_text().upper(); assert data.count('<EOR>')==70,(data.count('<EOR>')); assert 'K10069' in data and 'K10070' not in data
  print('ADIF exported 70 exact filtered records')
 finally:
  qml.write_text(original)
  for base in (Path.home()/'.qttest/Library/Application Support/IU8LMC',Path.home()/'.qttest/Library/Caches/IU8LMC'):
   p=base/('Decodium - '+rig+' - test')
   if p.is_dir():shutil.rmtree(p)
