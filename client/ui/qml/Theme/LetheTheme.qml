pragma Singleton
import QtQuick

QtObject {
    id: theme

    property bool dark: true

    // Neutral instrument palette — zero neon gradients, zero blue-cast slop
    readonly property color bgCanvas:      dark ? "#111214" : "#F5F5F2"
    readonly property color bgSidebar:     dark ? "#16171A" : "#ECECE8"
    readonly property color bgSurface:     dark ? "#1B1C20" : "#FFFFFF"
    readonly property color bgElevated:    dark ? "#222429" : "#F0F0EC"
    readonly property color bgHover:       dark ? "#272930" : "#E7E7E2"
    readonly property color bgInput:       dark ? "#141518" : "#FAFAFA"
    readonly property color bgSelected:    dark ? "#25272E" : "#E5E5DF"
    readonly property color bgScrim:       dark ? "#B80A0B0D" : "#8018191B"

    readonly property color borderSubtle:  dark ? "#25272D" : "#E3E3DE"
    readonly property color borderStrong:  dark ? "#353841" : "#CDCDC6"
    readonly property color borderFocus:   dark ? "#7C8292" : "#555861"

    readonly property color textPrimary:   dark ? "#EDEDEF" : "#17181B"
    readonly property color textSecondary: dark ? "#989BA4" : "#555861"
    readonly property color textMuted:     dark ? "#646770" : "#868992"

    // Primary tactile button (monochrome chalk / ink)
    readonly property color actionPrimaryBg:      dark ? "#E8E9EC" : "#18191C"
    readonly property color actionPrimaryHover:   dark ? "#FFFFFF" : "#2D2F36"
    readonly property color actionPrimaryText:    dark ? "#111214" : "#F7F7F5"

    // Semantic signals ONLY
    readonly property color signalOk:       dark ? "#2E9E6E" : "#1E7C54"
    readonly property color signalOkBg:     dark ? "#152B22" : "#E4F3EC"
    readonly property color signalOkBorder: dark ? "#245440" : "#AEDAC6"

    readonly property color signalWarn:       dark ? "#C98A2E" : "#A66A12"
    readonly property color signalWarnBg:     dark ? "#2A2215" : "#F8EFE0"
    readonly property color signalWarnBorder: dark ? "#574322" : "#E4CAA0"

    readonly property color signalErr:       dark ? "#CC4B4B" : "#B63636"
    readonly property color signalErrBg:     dark ? "#2B1718" : "#FAE8E8"
    readonly property color signalErrBorder: dark ? "#5A2829" : "#E5B4B4"

    readonly property color txTrace:         dark ? "#7E8594" : "#6D7380"
    readonly property color rxFill:          dark ? "#1E2E9E6E" : "#1C1E7C54"

    // Typography (single Fontconfig generic names so Qt 6 always resolves true monospace & sans)
    readonly property string fontSans: "sans-serif"
    readonly property string fontMono: "monospace"

    // Radii & spacing
    readonly property int radiusSm: 4
    readonly property int radiusMd: 6
    readonly property int radiusLg: 8
}
