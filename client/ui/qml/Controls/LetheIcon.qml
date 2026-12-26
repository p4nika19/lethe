import QtQuick
import Theme

Item {
    id: root
    property string name: "overview"
    property int size: 16
    property color color: LetheTheme.textSecondary
    property real strokeWidth: 1.6

    implicitWidth: size
    implicitHeight: size

    function svgPathFor(iconName) {
        switch (iconName) {
        case "overview":
            return "M3 3h7v7H3zM14 3h7v7h-7zM3 14h7v7H3zM14 14h7v7h-7z"
        case "tunnels":
            return "M4 6h16M4 12h16M4 18h10M18 15l3 3-3 3"
        case "obfuscation":
            return "M3 12h3l2-6 4 12 3-8 2 2h4"
        case "split":
            return "M16 3h5v5M4 20L21 3M21 16v5h-5M15 15l6 6M4 4l5 5"
        case "diagnostics":
            return "M12 2a10 10 0 1 0 10 10M12 6v6l4 2M18 2v4h4"
        case "logs":
            return "M4 5h16M4 10h12M4 15h16M4 20h9"
        case "settings":
            return "M4 7h16M8 7a2 2 0 1 0 0 .01M4 17h16M16 17a2 2 0 1 0 0 .01"
        case "plus":
            return "M12 5v14M5 12h14"
        case "copy":
            return "M9 9h10v10H9zM5 15H4V5h10v1"
        case "qr":
            return "M4 4h6v6H4zM14 4h6v6h-6zM4 14h6v6H4zM14 14h3v3h-3zM19 14v6M14 19h5"
        case "shield":
            return "M12 3l7 3v6c0 4.5-3 7.8-7 9-4-1.2-7-4.5-7-9V6l7-3z"
        case "key":
            return "M7 15a4 4 0 1 1 3.5-2h9.5v3h-3v2h-3v-2h-3.5A4 4 0 0 1 7 15z"
        case "refresh":
            return "M20 12a8 8 0 1 1-2.3-5.7L20 9M20 4v5h-5"
        case "sun":
            return "M12 7a5 5 0 1 0 0 10 5 5 0 0 0 0-10zM12 2v2M12 20v2M4.9 4.9l1.4 1.4M17.7 17.7l1.4 1.4M2 12h2M20 12h2M4.9 19.1l1.4-1.4M17.7 6.3l1.4-1.4"
        case "moon":
            return "M19 14.5A7.5 7.5 0 0 1 9.5 5a7.5 7.5 0 1 0 9.5 9.5z"
        case "star":
            return "M12 3l2.8 5.7 6.2.9-4.5 4.4 1.1 6.2L12 17.3 6.4 20.2l1.1-6.2L3 9.6l6.2-.9L12 3z"
        case "trash":
            return "M4 7h16M9 7V4h6v3M6 7l1 13h10l1-13M10 11v6M14 11v6"
        case "search":
            return "M11 4a7 7 0 1 0 0 14 7 7 0 0 0 0-14zM20 20l-4-4"
        case "download":
            return "M12 4v12M7 11l5 5 5-5M4 20h16"
        case "upload":
            return "M12 16V4M7 9l5-5 5 5M4 20h16"
        case "check":
            return "M5 12l5 5L20 7"
        case "alert":
            return "M12 3L2 20h20L12 3zM12 9v5M12 17h.01"
        case "lock":
            return "M6 11h12v9H6zM8 11V8a4 4 0 0 1 8 0v3"
        case "close":
            return "M6 6l12 12M18 6L6 18"
        case "sliders":
            return "M4 6h16M4 12h16M4 18h16M9 4v4M15 10v4M11 16v4"
        case "pause":
            return "M7 5h3v14H7zM14 5h3v14h-3z"
        case "play":
            return "M7 5l12 7-12 7z"
        case "eye":
            return "M2 12s4-7 10-7 10 7 10 7-4 7-10 7S2 12 2 12zM12 9a3 3 0 1 0 0 6 3 3 0 0 0 0-6z"
        case "eye-off":
            return "M3 3l18 18M10.6 10.6a3 3 0 0 0 4.2 4.2M9.9 5.2A10.4 10.4 0 0 1 12 5c6 0 10 7 10 7a17 17 0 0 1-4.1 4.9M6.6 6.6C3.9 8.5 2 12 2 12s4 7 10 7c1.6 0 3.1-.4 4.4-1.1"
        default:
            return "M4 12h16"
        }
    }

    function encodeColor(c) {
        const s = String(c)
        return s.replace("#", "%23")
    }

    // Crisp HiDPI SVG texture — obeys ancestor clip: true on every Qt 6 scenegraph backend
    Image {
        anchors.fill: parent
        source: "data:image/svg+xml;utf8,"
            + "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' "
            + "stroke='" + root.encodeColor(root.color) + "' "
            + "stroke-width='" + (root.strokeWidth * (24.0 / Math.max(12, root.size))).toFixed(2) + "' "
            + "stroke-linecap='round' stroke-linejoin='round'>"
            + "<path d='" + root.svgPathFor(root.name) + "'/></svg>"
        sourceSize.width: Math.max(16, Math.round(root.size * 2))
        sourceSize.height: Math.max(16, Math.round(root.size * 2))
        fillMode: Image.PreserveAspectFit
        smooth: true
        mipmap: true
    }
}
