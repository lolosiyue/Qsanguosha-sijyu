import QtQuick
import QtQuick.Controls
import QtQuick.Controls.impl as ControlsImpl
import "."

AbstractButton {
    id: control

    property url iconSource: ""
    // The line icons are drawn in a pale stroke; tint them to the label colour so they stay
    // visible on the light panel (high contrast pushes the pale stroke to white). Set to
    // "transparent" for icons that carry their own colours (sun/moon).
    property color iconColor: HomeTheme.baNavy
    // Narrow rails put a short caption under the icon instead of beside it.
    property bool stacked: false
    property bool highContrast: homeController && homeController.visualMode === "highcontrast"

    // Width that shows the whole label; the slanted panel needs side room.
    readonly property real labelFitWidth: label.implicitWidth + 32 + (iconImage.visible ? iconImage.width + 8 : 0)

    // Grow past the default for TV-scaled labels.
    implicitWidth: control.text.length > 0 ? Math.max(124, labelFitWidth) : 72
    implicitHeight: 56

    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    Keys.onShortcutOverride: function(event) {
        if (event.key === Qt.Key_Space)
            event.accepted = true
    }

    Accessible.role: Accessible.Button
    Accessible.name: control.text
    Accessible.description: control.text

    scale: control.down ? 0.90 : 1.0

    transform: Translate {
        x: control.hovered && !control.down ? 4 : 0

        Behavior on x {
            NumberAnimation {
                duration: 140
                easing.type: Easing.OutCubic
            }
        }
    }

    Behavior on scale {
        NumberAnimation {
            duration: 90
            easing.type: Easing.OutCubic
        }
    }

    background: Item {
        Rectangle {
            anchors.fill: parent
            anchors.margins: -4

            radius: 10
            color: "transparent"

            border.width: control.highContrast ? 3 : 2
            border.color: control.activeFocus
                          ? (control.highContrast ? HomeTheme.focusBorderHigh : HomeTheme.baFocusRing)
                          : "transparent"

            visible: control.activeFocus
        }

        BASlantedPanel {
            anchors.fill: parent

            slant: -0.10
            cornerRadius: 8
            shadowBlur: 8
            shadowOffset: 4
            borderWidth: control.activeFocus ? 2 : 1

            topColor: control.hovered ? HomeTheme.baWhite : HomeTheme.baToolTop
            bottomColor: HomeTheme.baToolBottom
            borderColor: HomeTheme.baDockBorder
            shadowColor: HomeTheme.baDockShadow
        }
    }

    contentItem: Item {
        Grid {
            anchors.centerIn: parent
            columns: control.stacked ? 1 : 2
            spacing: control.stacked ? 3 : 8
            horizontalItemAlignment: Grid.AlignHCenter
            verticalItemAlignment: Grid.AlignVCenter

            ControlsImpl.IconImage {
                id: iconImage

                width: control.text.length > 0 ? 22 : 26
                height: width
                sourceSize: Qt.size(width, height)

                source: control.iconSource
                color: control.iconColor
                fillMode: Image.PreserveAspectFit
                mipmap: false
                // Test the button's url, not IconImage.source: that shadowed property makes
                // this binding read false even after the icon has loaded.
                visible: control.iconSource.toString() !== "" && status !== Image.Error
            }

            Text {
                id: label
                visible: control.text.length > 0
                // Layouts that pin a narrower width elide instead of spilling past the panel.
                width: control.stacked ? Math.min(implicitWidth, control.width - 6)
                                       : Math.min(implicitWidth, control.width - 24 - (iconImage.visible ? iconImage.width + 8 : 0))
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter

                text: control.text
                color: HomeTheme.baNavy
                font.pixelSize: control.stacked ? HomeTheme.toolButtonStackedFontSize
                                : control.highContrast ? HomeTheme.toolButtonHighContrastFontSize
                                                       : HomeTheme.toolButtonFontSize
                font.weight: control.highContrast || control.stacked ? Font.Bold : Font.Medium
            }
        }
    }
}
