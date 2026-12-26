pragma Singleton
import QtQuick

QtObject {
    id: theme

    property bool dark: true
    property string fontSans: "sans-serif"
    readonly property string fontMono: "monospace"

    // Neutral instrument palette — zero neon gradients, zero blue-cast slop
    readonly property color bgCanvas:      dark ? "#111214" : "#F5F5F2"
    readonly property color bgSidebar:     dark ? "#16171A" : "#ECECE8"
    readonly property color bgSurface:     dark ? "#1B1C20" : "#FFFFFF"
    readonly property color bgElevated:    dark ? "#222429" : "#F0F0EC"
    readonly property color bgHover:       dark ? "#272930" : "#E7E7E2"
    readonly property color bgInput:       dark ? "#141518" : "#FAFAFA"
    readonly property color bgSelected:    dark ? "#25272E" : "#E5E5DF"
    readonly property color bgScrim:       dark ? "#B80A0B0D" : "#8018191B"

    readonly property color borderSubtle:  dark ? "#25272D" : "#E0E0DA"
    readonly property color borderStrong:  dark ? "#383B45" : "#C6C6BE"
    readonly property color borderFocus:   dark ? "#8B92A3" : "#4E525C"

    // WCAG 2.1 AA-calibrated text hierarchy
    readonly property color textPrimary:   dark ? "#EFEFF2" : "#17181B"
    readonly property color textSecondary: dark ? "#A4A8B3" : "#4D5059"
    readonly property color textMuted:     dark ? "#858996" : "#60646F"

    // Primary tactile button (monochrome chalk / ink)
    readonly property color actionPrimaryBg:      dark ? "#E8E9EC" : "#18191C"
    readonly property color actionPrimaryHover:   dark ? "#FFFFFF" : "#2D2F36"
    readonly property color actionPrimaryText:    dark ? "#111214" : "#F7F7F5"

    // Semantic signals ONLY (WCAG AA contrast on both dark & light surfaces)
    readonly property color signalOk:          dark ? "#38B27D" : "#1B744E"
    readonly property color signalOkHover:     dark ? "#43C28B" : "#166242"
    readonly property color signalOkText:      dark ? "#0B1912" : "#FFFFFF"
    readonly property color signalOkBg:        dark ? "#142A21" : "#E3F2EB"
    readonly property color signalOkBorder:    dark ? "#285C45" : "#A2D4BC"

    readonly property color signalWarn:        dark ? "#D99B3B" : "#8E580A"
    readonly property color signalWarnBg:      dark ? "#2A2215" : "#F8EFE0"
    readonly property color signalWarnBorder:  dark ? "#5F4924" : "#DEC191"

    readonly property color signalErr:         dark ? "#E36060" : "#B63636"
    readonly property color signalErrHoverBg:  dark ? "#B83B3B" : "#9B2929"
    readonly property color signalErrHoverText: "#FFFFFF"
    readonly property color signalErrBg:       dark ? "#2B1718" : "#FAE8E8"
    readonly property color signalErrBorder:   dark ? "#642D2E" : "#E3ACAC"

    readonly property color toggleKnobOn:      "#FFFFFF"
    readonly property color qrPaperBg:         "#FFFFFF"

    readonly property color txTrace:           dark ? "#858D9D" : "#666C79"
    readonly property color rxFill:            dark ? "#2038B27D" : "#1C1B744E"

    // Radii & spacing
    readonly property int radiusSm: 4
    readonly property int radiusMd: 6
    readonly property int radiusLg: 8
}
