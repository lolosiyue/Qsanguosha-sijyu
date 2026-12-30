import QtQuick
import QtQuick.Layouts
import "."

// Tinted notice strip on the author content page. tone is "info", "warning" or "danger";
// every tone carries its own text, so the strip stays readable in the grayscale visual mode.
Rectangle {
    id: banner

    property string tone: "info"
    property string title: ""
    property alias text: body.text

    readonly property color accent: tone === "danger" ? HomeTheme.cardDanger
                                    : tone === "warning" ? HomeTheme.cardWarning
                                                         : HomeTheme.cardInteractive

    Layout.fillWidth: true
    implicitHeight: content.implicitHeight + HomeTheme.authorBannerPadding * 2
    radius: HomeTheme.cardControlRadius
    color: tone === "danger" ? HomeTheme.authorBannerDangerFill
         : tone === "warning" ? HomeTheme.authorBannerWarningFill
                              : HomeTheme.authorBannerInfoFill
    border.width: HomeTheme.cardBorderWidth
    border.color: banner.accent

    Accessible.role: Accessible.StaticText
    Accessible.name: banner.title !== "" ? banner.title + " " + body.text : body.text

    Rectangle {
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: HomeTheme.authorBannerAccentWidth
        radius: HomeTheme.cardTileAccentRadius
        color: banner.accent
    }

    ColumnLayout {
        id: content
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: HomeTheme.authorBannerAccentWidth + HomeTheme.authorBannerPadding
        anchors.rightMargin: HomeTheme.authorBannerPadding
        spacing: HomeTheme.cardHeaderTitleGap

        Text {
            Layout.fillWidth: true
            visible: banner.title !== ""
            text: banner.title
            color: banner.accent
            font.pixelSize: HomeTheme.cardBodyFontSize
            font.bold: true
            wrapMode: Text.Wrap
        }

        Text {
            id: body
            Layout.fillWidth: true
            visible: text !== ""
            color: HomeTheme.cardTextPrimary
            font.pixelSize: HomeTheme.cardBodyFontSize
            wrapMode: Text.Wrap
        }
    }
}
