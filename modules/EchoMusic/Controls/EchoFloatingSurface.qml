pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Effects
import EchoMusic.Theme

Item {
    id: floatingSurface
    EchoUiPart {
        id: publicSurface
        target: floatingSurface
        role: "panel.floating"
        key: floatingSurface.objectName
        active: floatingSurface.resourceActive
        properties: ["background", "radius"]
        baseValues: ({
                background: floatingSurface.themedColor,
                radius: floatingSurface.radius
            })
    }
    readonly property var material: Theme.store.extensionAppearance.material || ({})
    readonly property var surfaces: Theme.store.extensionAppearance.surface || ({})
    readonly property real recipeOpacity: surfaces[dialogShadow ? "dialog" : "floating"] === undefined ? 1 : surfaces[dialogShadow ? "dialog" : "floating"]
    readonly property color themedColor: Theme.withAlpha(color, color.a * recipeOpacity)
    readonly property color paintedColor: publicSurface.value("background", themedColor)
    readonly property real paintedRadius: publicSurface.value("radius", radius)
    property real radius: Theme.popoverRadius
    property color color: Theme.floating.elevated
    property bool dialogShadow: false
    property bool shadowEnabled: true
    property bool frostedEnabled: Theme.store.floatingFrosted
    property real blurSigma: material.blurSigma === undefined ? 24 : material.blurSigma
    property real backdropFillOpacity: material.backdropFillOpacity === undefined ? 0.82 : material.backdropFillOpacity
    // Skins and EchoPopupContentClip read width/color as the border contract,
    // so the alias keeps Rectangle border semantics (grouped assignments in
    // consuming documents resolve statically). The holder stays invisible;
    // the painted stroke is the pixel-snapped ring inside surfaceBody.
    Rectangle {
        id: outline
        visible: false
        border.width: 1
        border.color: Theme.floating.surfaceOutline
    }
    property alias border: outline.border
    readonly property bool resourceActive: visible && width > 0 && height > 0 && Window.window !== null && Window.window.visible && Window.window.visibility !== Window.Minimized
    // Software/OpenVG cannot render the QShader-based effect graph. Unknown
    // also uses the plain fill until GraphicsInfo knows this window's backend.
    readonly property bool shaderEffectsSupported: GraphicsInfo.shaderType === GraphicsInfo.RhiShader && GraphicsInfo.api !== GraphicsInfo.Null
    // The dialog material is shared by Dialog and Drawer, including their
    // dedicated settings/queue backgrounds. Other popovers retain their recipe.
    readonly property bool smoothCorners: dialogShadow && shaderEffectsSupported
    readonly property bool frosted: frostedEnabled && resourceActive && shaderEffectsSupported
    // Borderless frost already has an aligned composite layer. Draw its fill
    // with Qt geometry instead of uploading another panel-sized RGBA image.
    readonly property bool geometryFill: smoothCorners || (frosted && outline.border.width <= 0)
    readonly property bool hasBackdrop: frostLoader.body !== null && frostLoader.body.hasBackdrop
    antialiasing: true
    // Capture the local area plus the blur kernel, at quarter resolution.
    // Qt MultiEffect owns the blur implementation; no custom Gaussian passes.
    // The Loader owns the entire effect graph: hidden
    // surfaces and non-frosted hints must not retain samplers, shaders or textures.
    readonly property real blurPadding: blurSigma * 3
    // Isolate backdrop/fill/outline from the overlay's scene ordering. Keep
    // the effect graph and its capture together for the visible lifetime (Metal).
    // Shadows stay outside this capture so their blur is not cropped.
    Loader {
        id: rasterLoader
        anchors.fill: parent
        active: floatingSurface.dialogShadow && floatingSurface.frosted
        readonly property ModalRaster raster: item as ModalRaster
        sourceComponent: ModalRaster {}
    }
    // Replace the modal frost layer with an explicit Qt capture at the final
    // device grid. layer.textureSize alone cannot preserve the subpixel origin
    // of Qt's layer display quad. Other floating recipes retain their layer.
    component ModalRaster: Item {
        id: modalRaster
        objectName: "floatingSurfaceModalRaster"
        property EchoPopupAnchor geometry: EchoPopupAnchor {
            item: floatingSurface
            coordinateItem: floatingSurface.Window.window ? floatingSurface.Window.window.contentItem : null
        }
        readonly property real dpr: floatingSurface.Screen.devicePixelRatio
        readonly property real scaleX: geometry.available ? geometry.rect.width / floatingSurface.width : 1
        readonly property real scaleY: geometry.available ? geometry.rect.height / floatingSurface.height : 1
        readonly property real pixelLeft: Math.floor(geometry.rect.x * dpr + 0.000001)
        readonly property real pixelTop: Math.floor(geometry.rect.y * dpr + 0.000001)
        readonly property size pixels: Qt.size(Math.max(1, Math.ceil((geometry.rect.x + geometry.rect.width) * dpr - 0.000001) - pixelLeft), Math.max(1, Math.ceil((geometry.rect.y + geometry.rect.height) * dpr - 0.000001) - pixelTop))
        readonly property rect capture: Qt.rect((pixelLeft / dpr - geometry.rect.x) / scaleX, (pixelTop / dpr - geometry.rect.y) / scaleY, pixels.width / (scaleX * dpr), pixels.height / (scaleY * dpr))
        ShaderEffectSource {
            id: bodyCapture
            objectName: "floatingSurfaceModalCapture"
            sourceItem: surfaceBody
            sourceRect: modalRaster.capture
            textureSize: modalRaster.pixels
            hideSource: true
            visible: false
            smooth: false
        }
        MultiEffect {
            x: modalRaster.capture.x
            y: modalRaster.capture.y
            width: modalRaster.capture.width
            height: modalRaster.capture.height
            source: bodyCapture
            autoPaddingEnabled: false
        }
    }
    // The frosted layer resamples its display quad (layer.smooth), so a
    // fractional device origin smears the 1px stroke across neighboring rows
    // and columns until the border reads as detached from the panel. Snap the
    // layer's geometry to the device grid, mirroring the frame's snapped
    // child: the attached tracker stays on the uncorrected root, the
    // corrections land on surfaceBody, and the frost mask follows the same
    // box. The layer rounds its display quad outward to whole texels, so the
    // painted box may extend one device pixel past the snapped right/bottom
    // edge; fill and stroke live in one texture and grow with it coherently,
    // which keeps the border hugging the panel. Dialogs keep their logical
    // geometry (ModalRaster re-captures them at the device grid) and plain
    // surfaces keep the frame-internal snap.
    readonly property bool layerSnapped: frosted && !dialogShadow && EchoPixelSnap.enabled
    readonly property real layerSnapX: layerSnapped ? (Math.floor(EchoPixelSnap.scenePosition.x * EchoPixelSnap.devicePixelRatio) - EchoPixelSnap.scenePosition.x * EchoPixelSnap.devicePixelRatio) / EchoPixelSnap.densityX : 0
    readonly property real layerSnapY: layerSnapped ? (Math.floor(EchoPixelSnap.scenePosition.y * EchoPixelSnap.devicePixelRatio) - EchoPixelSnap.scenePosition.y * EchoPixelSnap.devicePixelRatio) / EchoPixelSnap.densityY : 0
    readonly property real layerSnapWidth: layerSnapped ? Math.max(0, Math.ceil(EchoPixelSnap.scenePosition.x * EchoPixelSnap.devicePixelRatio + width * EchoPixelSnap.densityX) - Math.floor(EchoPixelSnap.scenePosition.x * EchoPixelSnap.devicePixelRatio)) / EchoPixelSnap.densityX : width
    readonly property real layerSnapHeight: layerSnapped ? Math.max(0, Math.ceil(EchoPixelSnap.scenePosition.y * EchoPixelSnap.devicePixelRatio + height * EchoPixelSnap.densityY) - Math.floor(EchoPixelSnap.scenePosition.y * EchoPixelSnap.devicePixelRatio)) / EchoPixelSnap.densityY : height
    Item {
        id: surfaceBody
        objectName: "floatingSurfaceBody"
        x: floatingSurface.layerSnapX
        y: floatingSurface.layerSnapY
        width: floatingSurface.layerSnapWidth
        height: floatingSurface.layerSnapHeight
        layer.enabled: floatingSurface.frosted && !floatingSurface.dialogShadow
        // Popups scale with the application zoom. Nearest sampling of this
        // isolated layer turns an otherwise antialiased corner into steps.
        layer.smooth: true
        // Geometry snapping alone still leaves Qt's default layer texture at
        // logical size times window DPR. Match the final device box so the
        // full-density frame is not downsampled here and enlarged by UI zoom.
        layer.textureSize: floatingSurface.layerSnapped ? Qt.size(Math.max(1, Math.round(surfaceBody.width * floatingSurface.EchoPixelSnap.densityX)), Math.max(1, Math.round(surfaceBody.height * floatingSurface.EchoPixelSnap.densityY))) : Qt.size(0, 0)
        Loader {
            id: frostLoader
            anchors.fill: parent
            z: -0.6
            active: floatingSurface.frosted
            readonly property FrostedBody body: item as FrostedBody
            sourceComponent: FrostedBody {}
        }
        // Qt Rectangle replaces its fill with the border, unlike a CSS background
        // painted under the border box. The snapped surface below keeps fill and
        // stroke as separate layers for the same reason.
        Loader {
            anchors.fill: parent
            z: -0.5
            active: floatingSurface.geometryFill && floatingSurface.resourceActive
            sourceComponent: EchoRoundedRect {
                objectName: "floatingSurfaceRoundedFill"
                antialiasing: floatingSurface.antialiasing
                color: floatingSurface.hasBackdrop ? Theme.withAlpha(floatingSurface.paintedColor, floatingSurface.paintedColor.a * floatingSurface.backdropFillOpacity) : floatingSurface.paintedColor
                radius: floatingSurface.paintedRadius
            }
        }
        // Fill and stroke share one pixel-snapped surface, so a translucent
        // outline never exposes the window behind the popup edge. Two recipes
        // keep an independent unsnapped edge instead, and their stroke tracks
        // it (the outline's original pixelAligned: false behavior): the
        // smooth-corner dialogs fill outside this surface, and frosted panels
        // clip both fill and stroke to the frost mask, which tracks this
        // surface's snapped geometry, so a frame-level snap would double
        // correct. A floating surface is always top level, so it also keeps
        // the stroke on the snapped box edge: nothing clips it, and a
        // hairline fill rim outside the outline would read as an artifact
        // against the shadow.
        EchoDashedFrame {
            anchors.fill: parent
            z: -0.4
            radius: floatingSurface.paintedRadius
            solid: true
            thickness: outline.border.width
            strokeColor: outline.border.color
            strokeInside: false
            pixelAligned: !floatingSurface.smoothCorners && !floatingSurface.frosted
            fillColor: floatingSurface.geometryFill ? "transparent" : (floatingSurface.hasBackdrop ? Theme.withAlpha(floatingSurface.paintedColor, floatingSurface.paintedColor.a * floatingSurface.backdropFillOpacity) : floatingSurface.paintedColor)
        }
    }
    component FrostedBody: Item {
        id: frostedBody
        readonly property bool hasBackdrop: sampler.source !== null
        // Blur needs the surrounding kernel samples; its final mask and
        // composite only need the panel. Do not keep full-density padding.
        readonly property rect compositeRect: rasterLoader.raster ? rasterLoader.raster.capture : Qt.rect(0, 0, surfaceBody.width, surfaceBody.height)
        readonly property size compositePixels: rasterLoader.raster ? rasterLoader.raster.pixels : floatingSurface.layerSnapped ? surfaceBody.layer.textureSize : Qt.size(0, 0)
        EchoBackdropSampler {
            id: sampler
            surface: floatingSurface
            padding: floatingSurface.blurPadding
            enabled: floatingSurface.frosted
        }
        ShaderEffectSource {
            id: backdrop
            objectName: "floatingBackdropCapture"
            visible: false
            width: (surfaceBody.width + floatingSurface.blurPadding * 2) / 4
            height: (surfaceBody.height + floatingSurface.blurPadding * 2) / 4
            sourceItem: floatingSurface.hasBackdrop ? sampler.source : null
            sourceRect: sampler.sourceRect
            textureSize: Qt.size(Math.ceil(width), Math.ceil(height))
            smooth: true
            recursive: false
            live: true
        }
        Item {
            id: clipMask
            visible: false
            width: surfaceBody.width + floatingSurface.blurPadding * 2
            height: surfaceBody.height + floatingSurface.blurPadding * 2
            Rectangle {
                x: floatingSurface.blurPadding
                y: floatingSurface.blurPadding
                width: surfaceBody.width
                height: surfaceBody.height
                radius: floatingSurface.paintedRadius
                visible: !floatingSurface.smoothCorners
                color: "white"
                antialiasing: true
            }
            Loader {
                x: floatingSurface.blurPadding
                y: floatingSurface.blurPadding
                width: floatingSurface.width
                height: floatingSurface.height
                active: floatingSurface.smoothCorners && floatingSurface.frosted
                sourceComponent: EchoRoundedRect {
                    radius: floatingSurface.paintedRadius
                }
            }
        }
        ShaderEffectSource {
            id: maskTexture
            objectName: "floatingBackdropMask"
            visible: false
            width: clipMask.width
            height: clipMask.height
            sourceItem: floatingSurface.hasBackdrop && !pane.ready ? clipMask : null
            sourceRect: Qt.rect(floatingSurface.blurPadding + frostedBody.compositeRect.x, floatingSurface.blurPadding + frostedBody.compositeRect.y, frostedBody.compositeRect.width, frostedBody.compositeRect.height)
            textureSize: frostedBody.compositePixels
            smooth: true
        }
        Item {
            id: blurred
            objectName: "floatingBackdropBlur"
            visible: floatingSurface.hasBackdrop
            width: backdrop.width
            height: backdrop.height
            // A transparent shell leaves alpha in the captured scene. Resolve
            // the blurred result against its base before masking/compositing,
            // or source-over reveals the original sharp content underneath.
            // Reuse the cropped texture below; no extra capture or blur pass.
            Rectangle {
                anchors.fill: parent
                color: Theme.withAlpha(Theme.shell, 1)
            }
            MultiEffect {
                anchors.fill: parent
                source: floatingSurface.hasBackdrop ? backdrop : null
                blurEnabled: true
                blurMax: 32
                blur: Math.min(1, floatingSurface.blurSigma / 24)
                autoPaddingEnabled: false
            }
        }
        ShaderEffectSource {
            id: blurredTexture
            objectName: "floatingBackdropTexture"
            visible: false
            hideSource: true
            width: backdrop.width
            height: backdrop.height
            textureSize: Qt.size(Math.ceil(frostedBody.compositeRect.width / 4), Math.ceil(frostedBody.compositeRect.height / 4))
            sourceRect: Qt.rect((floatingSurface.blurPadding + frostedBody.compositeRect.x) / 4, (floatingSurface.blurPadding + frostedBody.compositeRect.y) / 4, frostedBody.compositeRect.width / 4, frostedBody.compositeRect.height / 4)
            sourceItem: floatingSurface.hasBackdrop ? blurred : null
            smooth: true
        }
        // Use the existing quarter-resolution, alpha-completed blur. The
        // glass replaces the final mask pass only while frost is enabled.
        Loader {
            id: pane
            active: floatingSurface.hasBackdrop && Theme.store.liquidGlass
            anchors.fill: parent
            readonly property bool ready: (item as EchoLiquidGlass)?.ready ?? false
            sourceComponent: EchoLiquidGlass {
                objectName: "floatingGlassLens"
                source: blurredTexture
                themed: true
                interactive: false
                radius: floatingSurface.paintedRadius
                tint: "transparent"
                fallbackColor: "transparent"
                blur: 0
                clarity: .5
                highlight: .22
            }
        }
        MultiEffect {
            x: frostedBody.compositeRect.x
            y: frostedBody.compositeRect.y
            width: frostedBody.compositeRect.width
            height: frostedBody.compositeRect.height
            visible: floatingSurface.hasBackdrop && !pane.ready
            source: visible ? blurredTexture : null
            blurEnabled: false
            saturation: 0.4
            maskEnabled: true
            maskSource: visible ? maskTexture : null
            // MultiEffect's default zero spread turns every nonzero AA sample
            // opaque, expanding the backdrop beyond the fill into a jagged rim.
            // Map the full coverage range instead of applying a binary cutout.
            maskThresholdMin: 0.5
            maskSpreadAtMin: 1
            autoPaddingEnabled: false
        }
    }
    Loader {
        anchors.fill: parent
        z: -1
        active: floatingSurface.resourceActive && floatingSurface.shadowEnabled && floatingSurface.shaderEffectsSupported
        sourceComponent: Item {
            EchoSurfaceShadow {
                anchors.fill: parent
                visible: floatingSurface.shadowEnabled
                surface: floatingSurface
                z: -1
                radius: floatingSurface.paintedRadius
                blur: floatingSurface.dialogShadow ? 72 : 38.4
                offset: Qt.vector2d(0, floatingSurface.dialogShadow ? 24 : 12)
                color: Qt.rgba(0, 0, 0, floatingSurface.dialogShadow ? Theme.dark ? 0.42 : 0.22 : Theme.dark ? 0.36 : 0.12)
            }
            EchoSurfaceShadow {
                anchors.fill: parent
                surface: floatingSurface
                z: -1
                radius: floatingSurface.paintedRadius
                visible: floatingSurface.shadowEnabled && !floatingSurface.dialogShadow
                blur: 7.2
                offset: Qt.vector2d(0, 2)
                color: Qt.rgba(0, 0, 0, Theme.dark ? 0.18 : 0.06)
            }
        }
    }
}
