import QtQuick
import QtTest
import "../qml/decodium/components"
Item {
 width: 710; height: 540
 PrimeDashboard {
  id: panel; width: 686
  ink:"white";muted:"gray";accent:"cyan";surface:"black";positive:"green"
  property var sample: ({tries:12,actions:3,added:2,uniqueCount:1,ms:2,osd:6,stalled:2,support:1,other:0,extraTries:9,extraHits:2})
  stats: ({visibleCount:40,frames:5,mean:-12,minimum:-20,extra:2,base:38,rows:[sample,sample,sample,sample,sample]})
 }
 TestCase {
  name:"PrimeDashboard"; when:windowShown
  function test_metrics(){
   compare(panel.cell(2,2),"3 decodifiche")
   compare(panel.cell(3,3),"2")
   verify(panel.rejectionSummary(2).includes("Stop auto 9"))
   compare(panel.secondary(0),"2/9")
   verify(panel.rejectionSummary(3).includes("OSD/CRC 6"))
   verify(panel.rejectionSummary(2).endsWith("decodifica 1"))
   verify(panel.implicitHeight>0 && panel.implicitHeight<340)
   console.log("height",panel.implicitHeight)
  }
 }
}
