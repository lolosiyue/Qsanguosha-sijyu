import QtQuick

// The logo artwork inks 「三國殺」 in near-black, which sinks into dark backdrops.
// With halo on, a light glow traced around the glyphs keeps it readable while the
// artwork itself stays untouched. Canvas paints the glow because MultiEffect does
// not render on the software scene graph that Android and the compact home use.
Image {
    id: root

    property bool halo: false
    property color haloColor: "#EEF6FB"

    fillMode: Image.PreserveAspectFit

    Canvas {
        id: glow

        readonly property real spread: Math.max(2, root.paintedHeight * 0.06)
        readonly property real pad: Math.ceil(spread * 3)
        readonly property real imageX: {
            if (root.horizontalAlignment === Image.AlignLeft)
                return 0
            if (root.horizontalAlignment === Image.AlignRight)
                return root.width - root.paintedWidth
            return (root.width - root.paintedWidth) / 2
        }
        readonly property real imageY: {
            if (root.verticalAlignment === Image.AlignTop)
                return 0
            if (root.verticalAlignment === Image.AlignBottom)
                return root.height - root.paintedHeight
            return (root.height - root.paintedHeight) / 2
        }

        // Negative z puts the glow beneath the logo pixels.
        z: -1
        visible: root.halo && root.status === Image.Ready
        x: imageX - pad
        y: imageY - pad
        width: root.paintedWidth + pad * 2
        height: root.paintedHeight + pad * 2

        function reload() {
            if (!visible || String(root.source) === "")
                return
            if (isImageLoaded(root.source))
                requestPaint()
            else
                loadImage(root.source)
        }

        onVisibleChanged: reload()
        onWidthChanged: reload()
        onHeightChanged: reload()
        onImageLoaded: requestPaint()

        onPaint: {
            var ctx = getContext("2d")
            ctx.reset()
            if (!isImageLoaded(root.source) || root.paintedWidth <= 0)
                return
            ctx.shadowColor = root.haloColor
            ctx.shadowOffsetX = 0
            ctx.shadowOffsetY = 0
            // A tight pass outlines each stroke; the wider passes give it body.
            var blurs = [spread * 0.5, spread, spread, spread * 2]
            for (var i = 0; i < blurs.length; ++i) {
                ctx.shadowBlur = blurs[i]
                ctx.drawImage(root.source, pad, pad, root.paintedWidth, root.paintedHeight)
            }
        }
    }

    Connections {
        target: root
        function onHaloColorChanged() { glow.requestPaint() }
        function onSourceChanged() { glow.reload() }
    }
}
