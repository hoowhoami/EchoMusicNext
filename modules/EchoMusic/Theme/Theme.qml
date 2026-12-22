pragma ComponentBehavior: Bound
pragma Singleton
import QtQuick

QtObject {
    readonly property int titlebarHeight: 46
    readonly property int playerHeight: 88
    readonly property int playerGap: 8
    readonly property int playerInset: 6
    readonly property int playerExtent: playerHeight + playerGap + playerInset
    // Preserve EchoMusic's numeric weights and the complete application font.
    readonly property int regularWeight: 400
    readonly property int mediumWeight: 500
    readonly property int semiboldWeight: 600
    readonly property int strongWeight: 650
    readonly property int boldWeight: 700
    readonly property int extraBoldWeight: 800
    readonly property int blackWeight: 900
    readonly property real detailTabSpacing: 6
    readonly property real detailTabPixelSize: 16
    readonly property int detailTabWeight: boldWeight
    readonly property FontMetrics detailTabCountMetrics: FontMetrics {
        font: Theme.font(10, Theme.boldWeight)
    }
    // Capture font changes explicitly. FontMetrics.advanceWidth alone does
    // not register a binding dependency on the font.
    readonly property real detailTabCountWidth: measureTabCountWidth(detailTabCountMetrics.font)
    function measureTabCountWidth(countFont: font): real {
        let widest = 0;
        for (let digit = 0; digit < 10; ++digit)
            widest = Math.max(widest, detailTabCountMetrics.advanceWidth(String(digit)));
        return Math.ceil(4 * widest);
    }
    readonly property real detailTabIndicatorWidth: 16
    readonly property real detailTabIndicatorHeight: 3
    readonly property font bodyFont: store.applicationFont
    // 全局字号/字重：读取 store 属性使依赖注册进绑定，设置变更时全部
    // 字体绑定随 fontChanged 重新求值。
    function duration(seconds: int, padMinutes: bool): string {
        const time = Math.max(0, seconds);
        const hours = Math.floor(time / 3600);
        return (hours ? hours + ":" : "") + String(Math.floor(time / 60) % 60).padStart(hours || padMinutes ? 2 : 1, "0") + ":" + String(time % 60).padStart(2, "0");
    }
    function font(pixelSize: real, weight: int): font {
        return store.styledFont(bodyFont, pixelSize * store.globalFontSizeScale / 100, Math.min(1000, Math.max(1, weight + store.globalFontWeightOffset)), 0, false, false);
    }
    function spacedFont(pixelSize: real, weight: int, letterSpacing: real): font {
        return store.styledFont(bodyFont, pixelSize * store.globalFontSizeScale / 100, Math.min(1000, Math.max(1, weight + store.globalFontWeightOffset)), letterSpacing, false, false);
    }
    function decoratedFont(pixelSize: real, weight: int, letterSpacing: real, italic: bool, underline: bool): font {
        return store.styledFont(bodyFont, pixelSize * store.globalFontSizeScale / 100, Math.min(1000, Math.max(1, weight + store.globalFontWeightOffset)), letterSpacing, italic, underline);
    }
    function withAlpha(value: color, opacity: real): color {
        return Qt.rgba(value.r, value.g, value.b, opacity);
    }
    // CSS color-mix(in srgb): retain premultiplied alpha for transparent themes.
    function mix(base: color, tint: color, proportion: real): color {
        const t = Math.max(0, Math.min(1, proportion));
        const a = base.a * (1 - t);
        const b = tint.a * t;
        const alpha = a + b;
        return alpha > 0 ? Qt.rgba((base.r * a + tint.r * b) / alpha, (base.g * a + tint.g * b) / alpha, (base.b * a + tint.b * b) / alpha, alpha) : Qt.rgba(0, 0, 0, 0);
    }
    readonly property ThemeStore store: ThemeStore
    // A host palette frame is already eased. Local hover colors must not chase it
    // with another animation on every frame; normal feedback resumes afterwards.
    // Behaviors must also gate enabled on this duration: a zero-duration job
    // still starts Qt's clock and can reenter the binding via a host palette tick.
    readonly property int colorFeedbackDuration: store.colorTransitionActive ? 0 : fastDuration
    readonly property int colorTransitionDuration: store.motionEnabled ? store.colorTransitionDuration : 0
    readonly property bool dark: store.dark
    readonly property color shell: store.shell
    readonly property color sidebar: store.sidebar
    readonly property color main: store.main
    readonly property color player: store.player
    readonly property color card: store.card
    readonly property color elevated: store.elevated
    readonly property int panelOpacity: store.panelOpacity
    readonly property color panelColor: store.panelColor
    readonly property color panelBackdrop: store.panelBackdrop
    readonly property color floatingText: store.floatingText
    readonly property color floatingSecondaryText: store.floatingSecondaryText
    readonly property color floatingCard: store.floatingCard
    readonly property color floatingBorder: store.floatingBorder
    readonly property color floatingAccentText: store.floatingAccentText
    readonly property ThemeColors colors: ThemeColors {
        tone: Theme.store.tone
        text: Theme.text
        secondaryText: Theme.secondaryText
        elevated: Theme.elevated
        card: Theme.card
        border: Theme.border
        accent: Theme.accent
        accentText: Theme.accentText
    }
    readonly property ThemeColors floating: ThemeColors {
        tone: Theme.store.floatingTone
        text: Theme.floatingText
        secondaryText: Theme.floatingSecondaryText
        elevated: Theme.store.floatingBackground
        card: Theme.floatingCard
        border: Theme.floatingBorder
        accent: Theme.store.floatingAccent
        accentText: Theme.floatingAccentText
    }
    readonly property color text: store.text
    readonly property color secondaryText: store.secondaryText
    readonly property color iconMain: Theme.withAlpha(text, 0.8)
    readonly property color iconSecondary: Theme.withAlpha(text, 0.6)
    readonly property color border: store.border
    readonly property color rowHover: Theme.withAlpha(store.tone, 0.05)
    readonly property color hotCard: Theme.withAlpha(text, 0.03)
    readonly property color fieldFocus: Theme.withAlpha(store.tone, 0.07)
    readonly property color subtleBorder: Theme.withAlpha(border, 0.72)
    readonly property color hover: store.controlHover
    readonly property color mutedSurface: store.mutedSurface
    readonly property color selected: store.selectedSurface
    readonly property color secondaryAccent: "#5ac8fa"
    readonly property color accent: store.accent
    // Qt 6.12 treats an on-prefixed binding name as a handler in this singleton.
    // Keep the readable token on a normal property; ThemeStore remains its owner.
    readonly property color accentForeground: store.onAccent
    readonly property color accentText: store.accentText
    readonly property int sidebarNavigationHeight: 39
    readonly property int sidebarRailHeight: 44
    readonly property int sidebarSectionHeight: 28
    readonly property int sidebarOuterInset: 16
    readonly property int sidebarRowPadding: 9
    readonly property int sidebarLeadingWidth: 28
    readonly property int sidebarLeadingGap: 9
    readonly property int sidebarTextColumn: sidebarOuterInset + sidebarRowPadding + sidebarLeadingWidth + sidebarLeadingGap
    readonly property int sidebarActionInset: sidebarOuterInset + sidebarRowPadding
    // Shared compact options in recommendation and sidebar layout editors.
    readonly property int layoutOptionHeight: 42
    readonly property int layoutOptionIconSize: 18
    readonly property int layoutOptionActionSize: 28
    readonly property int layoutOptionFontSize: 13
    readonly property int layoutOptionInset: 10
    readonly property int layoutOptionSpacing: 8
    readonly property int layoutOptionGap: 6
    // Shared outer gutter for standard content routes, independent of card padding.
    readonly property int pageHorizontalInset: 24
    // Use semantic radii for detail, control, card and dialog surfaces.
    // These values are independent of generic framework size names.
    // A single resolved material drives both built-in and plugin themes.
    // A missing parameter keeps the surface's own optical depth or blur.
    readonly property var glassMaterial: store.liquidGlass ? store.extensionAppearance.material : ({})
    readonly property color glassHoverTint: dark ? Qt.rgba(1, 1, 1, .10) : Qt.rgba(0, 0, 0, .04)
    readonly property color glassButtonFill: dark ? Qt.rgba(1, 1, 1, .115) : Qt.rgba(.96, .96, .96, .5)
    readonly property real defaultGlassElasticity: 0.6
    readonly property real glassElasticity: store.liquidGlass && store.motionEnabled ? (glassMaterial.elasticity ?? defaultGlassElasticity) : 0
    readonly property int glassPressDuration: store.motionEnabled ? 150 : 0
    readonly property int controlRadius: 6
    readonly property int itemRadius: 6
    readonly property int cardRadius: 10
    readonly property int mediaRadius: 6
    function buttonRadius(width: real, height: real): real {
        return store.liquidGlass ? Math.max(0, Math.min(width, height) / 2) : controlRadius;
    }
    readonly property int popoverRadius: 10
    readonly property int dialogRadius: 12
    readonly property int shellRadius: store.liquidGlass ? 26 : 10
    readonly property int detailRadius: 4
    readonly property int microRadius: 2
    readonly property int fastDuration: store.motionEnabled ? 120 : 0
    readonly property int normalDuration: store.motionEnabled ? 180 : 0
    readonly property int pageDuration: store.motionEnabled ? 220 : 0
    readonly property int coverPressDuration: store.motionEnabled ? 300 : 0
    readonly property int coverReleaseDuration: store.motionEnabled ? 320 : 0
    readonly property int panelDuration: store.motionEnabled ? 240 : 0
    readonly property int fmReturnDuration: store.motionEnabled ? 420 : 0
    readonly property var easeFmReturn: [0.33, 1, 0.68, 1, 1, 1]
    readonly property int fmDiscDuration: store.motionEnabled ? 480 : 0
    readonly property var easeFmDisc: [0.42, 0, 0.58, 1, 1, 1]
    readonly property int rollingNumberDuration: store.motionEnabled ? 900 : 0
    readonly property int exitDuration: store.motionEnabled ? 140 : 0
    readonly property int contentSwapDuration: store.motionEnabled ? 150 : 0
    readonly property int taskbarLyricRollDuration: store.motionEnabled ? 420 : 0
    readonly property int mediaFadeDuration: store.motionEnabled ? 400 : 0
    readonly property int songInsertDuration: store.motionEnabled ? 280 : 0
    readonly property int songRemoveDuration: store.motionEnabled ? 250 : 0
    readonly property int searchExpandDuration: store.motionEnabled ? 250 : 0
    readonly property int searchCollapseDuration: store.motionEnabled ? 200 : 0
    readonly property int loginDuration: store.motionEnabled ? 600 : 0
    readonly property int loginBannerDuration: store.motionEnabled ? 700 : 0
    readonly property int loginPulseDuration: 2600
    readonly property int sidebarDuration: store.motionEnabled ? 200 : 0
    readonly property int sidebarResizeDuration: store.motionEnabled ? 320 : 0
    // A linear clock with eased intervals avoids applying the easing twice
    // when the sidebar's vertical and horizontal phases overlap.
    function sidebarPhase(value: real, start: real, end: real): real {
        const t = Math.max(0, Math.min(1, (value - start) / (end - start)));
        return t * t * (3 - 2 * t);
    }
    readonly property int noticeFadeDuration: store.motionEnabled ? 200 : 0
    readonly property int staggerDelay: store.motionEnabled ? 32 : 0
    // BezierSpline accepts control points followed by the terminal point.
    readonly property var easeDefault: [0.25, 0.1, 0.25, 1, 1, 1]
    readonly property var easeEnter: [0.16, 1, 0.3, 1, 1, 1]
    readonly property var easeStandard: [0.2, 0, 0, 1, 1, 1]
    readonly property var easeExit: [0.4, 0, 1, 1, 1, 1]
    readonly property var easeSongInsert: [0.33, 0, 0.2, 1, 1, 1]
    readonly property var easeSongRemove: [0.4, 0, 0.2, 1, 1, 1]
    readonly property var easeCoverPressure: [0.25, 0.46, 0.45, 0.94, 1, 1]
    readonly property var easeEmphasized: [0.22, 1, 0.36, 1, 1, 1]
    readonly property var easeGlassTrail: [0.38, 0, 0.42, 1.045, 0.72, 1.045, 0.82, 1.045, 0.86, 1, 1, 1]
    readonly property var easeLogin: [0.2, 0.8, 0.2, 1, 1, 1]
    // EchoMusic's NumberFlow 0.6.2 default CSS linear() spring samples.
    // Evaluate directly: Qt 6.12's native BezierSpline has only ten segment slots.
    readonly property var rollingNumberCurve: [0, .005, .019, .039, .066, .096, .129, .165, .202, .24, .278, .316, .354, .39, .426, .461, .494, .526, .557, .586, .614, .64, .665, .689, .711, .731, .751, .769, .786, .802, .817, .831, .844, .856, .867, .877, .887, .896, .904, .912, .919, .925, .931, .937, .942, .947, .951, .955, .959, .962, .965, .968, .971, .973, .976, .978, .98, .981, .983, .984, .986, .987, .988, .989, .99, .991, .992, .992, .993, .994, .994, .995, .995, .996, .996, .9963, .9967, .9969, .9972, .9975, .9977, .9979, .9981, .9982, .9984, .9985, .9987, .9988, .9989, 1]
    function rollingNumberProgress(phase: real): real {
        const position = Math.max(0, Math.min(1, phase)) * (rollingNumberCurve.length - 1);
        const index = Math.min(rollingNumberCurve.length - 2, Math.floor(position));
        return rollingNumberCurve[index] + (rollingNumberCurve[index + 1] - rollingNumberCurve[index]) * (position - index);
    }
}
