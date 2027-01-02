pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Shapes

// All glyphs share a 24-unit view box, independent of OS font coverage.
Item {
    id: icon
    required property string name
    property color ink: "#55d9f9"
    implicitWidth: 18
    implicitHeight: implicitWidth
    Accessible.ignored: true

    Shape {
        anchors.centerIn: parent
        width: 24
        height: 24
        scale: Math.min(icon.width, icon.height) / 24
        ShapePath {
            strokeColor: icon.ink
            fillColor: "transparent"
            strokeWidth: 1.8
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg {
                path: {
                    switch (icon.name) {
                    case "wave": return "M2 10v4 M6 6v12 M10 2v20 M14 8v8 M18 5v14 M22 10v4"
                    case "chat": return "M5 3h14q3 0 3 3v9q0 3-3 3H9l-6 4V6q0-3 2-3Z M7 9h10 M7 13h6"
                    case "mail": return "M4 5h16q2 0 2 2v10q0 2-2 2H4q-2 0-2-2V7q0-2 2-2Z M3 7l9 6 9-6"
                    case "file": return "M7 3h7l5 5v13H5V3Z M14 3v6h5 M9 13h6 M9 17h4"
                    case "form": return "M8 5H4v16h16V5h-4 M8 3h8v4H8Z M8 12h8 M8 16h6"
                    case "bbs": return "M3 4h18v13H3Z M8 21h8 M12 17v4 M7 8h10 M7 12h6"
                    case "rx": return "M12 2v13 M7 10l5 5 5-5 M3 15v5h18v-5"
                    case "send": return "M2 10 22 2 14 22 11 13Z M11 13 22 2"
                    case "broadcast": return "M6 4Q-2 11 6 18 M18 4Q26 11 18 18 M9 7Q5 11 9 15 M15 7Q19 11 15 15 M12 13a2 2 0 1 1 0-4 2 2 0 1 1 0 4 M12 14v7"
                    case "log": return "M5 3h14v18H5Z M9 3v18 M12 8h4 M12 12h3 M3 7h3 M3 12h3 M3 17h3"
                    case "tools": return "M3 3h7v7H3Z M14 3h7v7h-7Z M3 14h7v7H3Z M14 14h7v7h-7Z"
                    case "stats": return "M3 21V4 M3 21h19 M8 16v-6 M13 16V4 M18 16V8"
                    case "controls": return "M3 6h4 M11 6h10 M3 12h10 M17 12h4 M3 18h4 M11 18h10 M7 4h4v4H7Z M13 10h4v4h-4Z M7 16h4v4H7Z"
                    case "path": return "M7 6a2 2 0 1 1-4 0 2 2 0 1 1 4 0 M17 18a2 2 0 1 1 4 0 2 2 0 1 1-4 0 M7 6h9a3 3 0 1 1 0 6H8a3 3 0 1 0 0 6h9"
                    case "person": return "M16 7a4 4 0 1 1-8 0 4 4 0 1 1 8 0 M4 21q0-7 8-7t8 7Z"
                    case "station": return "M16 7a4 4 0 1 1-8 0 4 4 0 1 1 8 0 M5 21q0-7 7-7t7 7 M4 11Q0 7 4 3 M20 11Q24 7 20 3"
                    case "time": return "M3 5v5h5 M3 10a9 9 0 1 1 1 7 M12 7v5l4 2"
                    case "add": return "M4 12h16 M12 4v16"
                    case "close": return "M5 5l14 14 M5 19 19 5"
                    case "full": return "M3 9V3h6 M15 3h6v6 M21 15v6h-6 M9 21H3v-6"
                    case "restore": return "M3 9h6V3 M15 3v6h6 M21 15h-6v6 M9 21v-6H3"
                    case "pop": return "M10 5H3v16h16v-7 M14 3h7v7 M21 3 11 13"
                    case "dock": return "M10 5H3v16h16v-7 M11 6v7h7 M21 3 11 13"
                    case "stop": return "M5 5h14v14H5Z"
                    case "block": return "M21 12a9 9 0 1 1-18 0 9 9 0 1 1 18 0 M6 6l12 12"
                    case "db": return "M3 6a9 3 0 1 1 18 0 9 3 0 1 1-18 0 M3 6v12a9 3 0 0 0 18 0V6 M3 12a9 3 0 0 0 18 0"
                    case "sat": return "M4 8l12 12A9 9 0 0 1 4 8Z M9 15l4-4 M14 3q7 0 7 7 M14 7q3 0 3 3 M6 18l-3 3h12"
                    case "link": return "M10 8l3-3a4.25 4.25 0 0 1 6 6l-3 3 M14 16l-3 3a4.25 4.25 0 0 1-6-6l3-3 M8 16l8-8"
                    default: return ""
                    }
                }
            }
        }
    }
}
