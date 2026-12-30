import QtQuick
import "."

Item {
    id: root

    property alias homeBtn: homeBtn
    property alias generalsBtn: generalsBtn
    property alias cardsBtn: cardsBtn
    property alias replaysBtn: replaysBtn
    property alias authorBtn: authorBtn
    property alias settingsBtn: settingsBtn

    // Tab indices: 0 home, 1 generals, 2 cards, 3 replays, 4 author content, 5 settings.
    property int currentIndex: 0
    property bool compact: false
    readonly property bool authorShown: homeController.authorContentAvailable === true
    readonly property int visibleCount: authorShown ? 6 : 5
    readonly property real buttonWidth: compact ? (width - 16) / visibleCount : 160

    signal homeClicked()
    signal generalsClicked()
    signal cardsClicked()
    signal replaysClicked()
    signal authorClicked()
    signal settingsClicked()

    // Visible tab buttons in index order; the author tab is absent where the platform lacks it.
    function visibleButtons() {
        return authorShown ? [homeBtn, generalsBtn, cardsBtn, replaysBtn, authorBtn, settingsBtn]
                           : [homeBtn, generalsBtn, cardsBtn, replaysBtn, settingsBtn]
    }

    // Tab index (as in currentIndex) of each entry in visibleButtons().
    function visibleIndices() {
        return authorShown ? [0, 1, 2, 3, 4, 5] : [0, 1, 2, 3, 5]
    }

    implicitWidth: 1440
    implicitHeight: 136
    clip: false

    BASlantedPanel {
        id: dockPlate

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom

        height: 82

        slant: -0.17
        cornerRadius: 10
        shadowBlur: 12
        shadowOffset: 5
        borderWidth: 1

        topColor: HomeTheme.baDockTop
        bottomColor: HomeTheme.baDockBottom
        borderColor: HomeTheme.baDockBorder
        shadowColor: HomeTheme.baDockShadow

        accentVisible: true
        accentColor: HomeTheme.baSky
        accentHeight: 2
    }

    Row {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.bottomMargin: HomeTheme.tvMode ? 24 : 4

        spacing: root.compact ? 0 : 28

        HomeNavButton {
            id: homeBtn

            width: root.buttonWidth
            compact: root.compact
            height: parent.height

            text: qsTranslate("HomeScene", "Home")
            iconSource: "qrc:/QSanguosha/Home/icons/home.svg"
            characterSource: homeController.navButtonImage("home")

            active: root.currentIndex === 0

            onClicked: {
                root.currentIndex = 0
                root.homeClicked()
            }

            KeyNavigation.tab: generalsBtn
            KeyNavigation.backtab: settingsBtn
        }

        HomeNavButton {
            id: generalsBtn

            width: root.buttonWidth
            compact: root.compact
            height: parent.height

            text: qsTranslate("HomeScene", "Generals")
            iconSource: "qrc:/QSanguosha/Home/icons/generals.svg"
            characterSource: homeController.navButtonImage("generals")

            active: root.currentIndex === 1

            onClicked: {
                root.currentIndex = 1
                root.generalsClicked()
            }

            KeyNavigation.tab: cardsBtn
            KeyNavigation.backtab: homeBtn
        }

        HomeNavButton {
            id: cardsBtn

            width: root.buttonWidth
            compact: root.compact
            height: parent.height

            text: qsTranslate("HomeScene", "Cards")
            iconSource: "qrc:/QSanguosha/Home/icons/cards.svg"
            characterSource: homeController.navButtonImage("cards")

            active: root.currentIndex === 2

            onClicked: {
                root.currentIndex = 2
                root.cardsClicked()
            }

            KeyNavigation.tab: replaysBtn
            KeyNavigation.backtab: generalsBtn
        }

        HomeNavButton {
            id: replaysBtn

            width: root.buttonWidth
            compact: root.compact
            height: parent.height

            text: qsTranslate("HomeScene", "Replays")
            iconSource: "qrc:/QSanguosha/Home/icons/replays.svg"
            characterSource: homeController.navButtonImage("replays")

            active: root.currentIndex === 3

            onClicked: {
                root.currentIndex = 3
                root.replaysClicked()
            }

            KeyNavigation.tab: root.authorShown ? authorBtn : settingsBtn
            KeyNavigation.backtab: cardsBtn
        }

        HomeNavButton {
            id: authorBtn

            visible: root.authorShown
            width: root.buttonWidth
            compact: root.compact
            height: parent.height

            text: qsTranslate("HomeScene", "Author Content")
            iconSource: "qrc:/QSanguosha/Home/icons/cards.svg"
            characterSource: homeController.navButtonImage("author")

            active: root.currentIndex === 4

            onClicked: {
                root.currentIndex = 4
                root.authorClicked()
            }

            KeyNavigation.tab: settingsBtn
            KeyNavigation.backtab: replaysBtn
        }

        HomeNavButton {
            id: settingsBtn

            width: root.buttonWidth
            compact: root.compact
            height: parent.height

            text: qsTranslate("HomeScene", "Settings")
            iconSource: "qrc:/QSanguosha/Home/icons/settings.svg"
            characterSource: homeController.navButtonImage("settings")

            active: root.currentIndex === 5

            onClicked: {
                root.currentIndex = 5
                root.settingsClicked()
            }

            KeyNavigation.tab: homeBtn
            KeyNavigation.backtab: root.authorShown ? authorBtn : replaysBtn
        }
    }
}
