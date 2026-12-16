import subprocess,tempfile,os,shutil
from pathlib import Path
r=Path(__file__).resolve().parents[2];s=(r/'qml/decodium/Main.qml').read_text()
def fun(name):
 i=s.index('    function '+name+'(');start=s.index('{',i);n=1;j=start+1
 while n:
  if s[j]=='{':n+=1
  elif s[j]=='}':n-=1
  j+=1
 return s[i:j]
qml='''import QtQuick
QtObject {
 id: mainWindow
 property int decodeColorRevision: 0
 property var modelData: ({isTx:true, isMyCall:false, tone:"one"})
 property string baseHighlightHex: mainWindow.decodeHighlightHex(modelData)
 property string highlightHex: mainWindow.decodeRowHighlightHex(modelData,baseHighlightHex)
 property string passiveHex: mainWindow.decodePassiveHighlightTextColor(modelData,baseHighlightHex)
 property QtObject bridge: QtObject { function decodeHighlightBg(e) { return e.tone === "one" ? (mainWindow.decodeColorRevision ? "#abcdef" : "#123456") : "#fedcba" } }
 %s
 %s
 %s
 Component.onCompleted: {
  if(baseHighlightHex!=="#123456" || highlightHex!=="#123456" || passiveHex!=="") {console.error("initial",baseHighlightHex,highlightHex,passiveHex);Qt.exit(1);return}
  decodeColorRevision=1
  Qt.callLater(function() {
   if(baseHighlightHex!=="#abcdef" || highlightHex!=="#abcdef") {console.error("revision",baseHighlightHex,highlightHex);Qt.exit(2);return}
   modelData=({isTx:false,isMyCall:false,tone:"two"})
   Qt.callLater(function() {
    if(baseHighlightHex!=="#fedcba" || highlightHex!=="" || passiveHex!=="#fedcba") {console.error("reuse",baseHighlightHex,highlightHex,passiveHex);Qt.exit(3);return}
    console.log("QML-COLOR-REACTIVITY revision and delegate reuse passed");Qt.quit()
   })
  })
 }
}'''%(fun('decodeHighlightHex'),fun('decodeRowHighlightHex'),fun('decodePassiveHighlightTextColor'))
with tempfile.TemporaryDirectory() as d:
 p=Path(d)/'test.qml';p.write_text(qml);result=subprocess.run([shutil.which('qml') or 'qml',str(p)],env=dict(os.environ,QT_QPA_PLATFORM='offscreen'),text=True,capture_output=True,timeout=30);print(result.stdout+result.stderr,end='');assert result.returncode==0
