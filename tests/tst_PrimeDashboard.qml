import QtQuick
import QtTest
import "../qml/decodium/components"
Item {
 width: 710; height: 540
 PrimeDashboard {
  id: panel; width: 686
  selectedTechnology: history.selectedTechnology
  onTechnologyRequested: technology => history.selectTechnology(technology)
  ink:"white";muted:"gray";accent:"cyan";surface:"black";positive:"green"
  property var sample: ({tries:12,actions:3,added:2,uniqueCount:1,ms:2,osd:6,stalled:2,support:1,other:0,extraTries:9,extraHits:2})
  stats: ({visibleCount:40,frames:5,mean:-12,minimum:-20,extra:2,base:38,rows:[sample,sample,sample,sample,sample]})
 }
 ListModel {
  id: rows
  property string filter: ""
  function setFilterFixedString(name) { filter = name }
  ListElement {
   slotUtc: "23:18:45"; technology: "PrimeSNR"; ftMode: 8; isCombined: false
   decodedText: "EP2AES G4ZAM IO91"; previousDb: -16; signalDb: -17
   offsetSec: -0.37; audioHz: 2840; score: 0.827; rxState: 2
  }
 }
 PrimeHistory {
  id: history
  width: 710; height: 190; y: 350
  historyModel: rows
  technologies: panel.names
  monoFamily: Qt.platform.os === "osx" ? "Menlo" : Qt.platform.os === "windows" ? "Consolas" : "monospace"
  ink: panel.ink; muted: panel.muted; accent: panel.accent; surface: panel.surface
  positive: panel.positive; header: "navy"; warning: "orange"
 }
 TestCase {
  name:"PrimeDashboard"; when:windowShown
  function test_historyNumbers(){
   tryCompare(history, "count", 1)
   const expected = {0:"23:18:45", 3:"-16 → -17", 4:"-0.37", 5:"2840", 6:"0.827"}
   for (let column of Object.keys(expected)) {
    let cell = findChild(history, "primeHistoryCell" + column)
    verify(cell !== null, "Missing cell " + column)
    compare(cell.text, expected[column])
    compare(cell.font.family, history.monoFamily)
    verify(!cell.truncated && cell.contentWidth <= cell.width - cell.leftPadding - cell.rightPadding, cell.text)
   }
  }
  function test_historyFilters(){
   compare(history.selectedTechnology, "")
   for (let name of panel.names.concat([""])) {
    let button = findChild(history, "historyFilter" + name)
    verify(button && button.visible)
    verify(button.x >= 0 && button.x + button.width <= history.width)
    mouseClick(button)
    compare(panel.selectedTechnology, name)
    compare(rows.filter, name)
   }
   panel.technologyRequested("PrimeSIC")
   compare(rows.filter, "PrimeSIC")
   mouseClick(findChild(history, "historyFilter"))
   compare(rows.filter, "")
  }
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
