import QtQuick

Item {
    id: panel

    property alias quickJoinBtn: quickJoinBtn
    property alias joinGameBtn: joinGameBtn
    property alias startServerBtn: startServerBtn
    property alias worksBtn: worksBtn
    property alias roguelikeBtn: roguelikeBtn
    property alias careerBtn: careerBtn
    property alias growthBtn: growthBtn
    property bool compact: false
    property bool primaryOnLeft: false

    readonly property real tileWidth: width * 0.44
    readonly property real primaryX: primaryOnLeft ? 0 : width - tileWidth
    readonly property real secondaryX: primaryOnLeft ? width - tileWidth : 0

    readonly property bool worksShown: homeController.scenarioWorksAvailable
    readonly property bool roguelikeShown: homeController.roguelikeAvailable === true
    readonly property bool careerShown: homeController.scenarioWorksAvailable === true
    readonly property bool growthShown: homeController.scenarioWorksAvailable === true
    // Compact: the expedition takes the empty primary-column slot; when Scenario Works
    // already holds it, the expedition becomes a full-width strip above the tiles.
    readonly property bool roguelikeStrip: compact && roguelikeShown && worksShown
    readonly property real careerShift: compact && (careerShown || growthShown) ? 64 : 0
    readonly property real compactShift: (roguelikeStrip ? 64 : 0) + careerShift
    readonly property real desktopHeight: roguelikeShown && worksShown ? 414 : (roguelikeShown || worksShown ? 340 : 264)

    // A run in progress is surfaced on the entrance so it can be resumed from Home.
    readonly property var roguelikeState: (typeof roguelikeRun !== "undefined" && roguelikeRun)
                                          ? roguelikeRun.state : null
    readonly property string roguelikeProgress: {
        var s = panel.roguelikeState
        if (!s)
            return ""
        var p = s.phase
        if (p === "hero" || p === "route" || p === "battle" || p === "reward")
            return qsTranslate("HomeScene", "Battle %1/3").arg(Math.max(1, Math.min(3, Number(s.stage) || 1)))
        return ""
    }

    signal quickJoinClicked()
    signal joinGameClicked()
    signal startServerClicked()
    signal scenarioWorksClicked()
    signal roguelikeClicked()
    signal careerClicked()

    implicitWidth: 470
    implicitHeight: compact
                    ? 184 + compactShift
                    : desktopHeight + (careerShown ? 74 : 0) + (growthShown ? 74 : 0)

    HomeMainButton {
        id: quickJoinBtn
        x: panel.compact ? panel.primaryX : 0
        y: panel.compact ? 96 + panel.compactShift : 0
        width: panel.compact ? panel.tileWidth : 470
        height: panel.compact ? 88 : 80
        compact: panel.compact
        tile: panel.compact
        primary: true
        leadingText: homeController.currentGameModeName
        text: qsTranslate("HomeScene", "Quick Join")
        iconSource: "qrc:/QSanguosha/Home/icons/quick-join.svg"
        onClicked: panel.quickJoinClicked()
        KeyNavigation.tab: joinGameBtn
        KeyNavigation.backtab: growthBtn.visible ? growthBtn : careerBtn.visible ? careerBtn
                             : worksBtn.visible ? worksBtn : roguelikeBtn.visible ? roguelikeBtn : startServerBtn
    }

    HomeMainButton {
        id: joinGameBtn
        x: panel.compact ? panel.secondaryX : 18
        y: panel.compact ? panel.compactShift : 96
        width: panel.compact ? panel.tileWidth : 440
        height: panel.compact ? 84 : 76
        compact: panel.compact
        tile: panel.compact
        text: qsTranslate("HomeScene", "Join Game")
        iconSource: "qrc:/QSanguosha/Home/icons/join-game.svg"
        onClicked: panel.joinGameClicked()
        KeyNavigation.tab: startServerBtn
        KeyNavigation.backtab: quickJoinBtn
    }

    HomeMainButton {
        id: startServerBtn
        x: panel.compact ? panel.secondaryX : 36
        y: panel.compact ? 100 + panel.compactShift : 188
        width: panel.compact ? panel.tileWidth : 410
        height: panel.compact ? 84 : 76
        compact: panel.compact
        tile: panel.compact
        text: qsTranslate("HomeScene", "Start Server")
        iconSource: "qrc:/QSanguosha/Home/icons/server.svg"
        onClicked: panel.startServerClicked()
        KeyNavigation.tab: roguelikeBtn.visible ? roguelikeBtn
                                                : (worksBtn.visible ? worksBtn : careerBtn.visible ? careerBtn
                                                   : growthBtn.visible ? growthBtn : quickJoinBtn)
        KeyNavigation.backtab: joinGameBtn
    }

    HomeMainButton {
        id: roguelikeBtn
        visible: panel.roguelikeShown
        x: panel.compact ? (panel.roguelikeStrip ? 0 : panel.primaryX) : 54
        y: panel.compact ? panel.careerShift : 278
        width: panel.compact ? (panel.roguelikeStrip ? panel.width : panel.tileWidth) : 392
        height: panel.compact ? (panel.roguelikeStrip ? 56 : 84) : 62
        compact: panel.compact
        tile: panel.compact && !panel.roguelikeStrip
        leadingText: panel.roguelikeProgress
        text: qsTranslate("HomeScene", "Roguelike Expedition")
        iconSource: "qrc:/QSanguosha/Home/icons/cards.svg"
        Accessible.description: panel.roguelikeProgress.length > 0 ? panel.roguelikeProgress : text
        onClicked: panel.roguelikeClicked()
        KeyNavigation.tab: worksBtn.visible ? worksBtn : careerBtn.visible ? careerBtn
                         : growthBtn.visible ? growthBtn : quickJoinBtn
        KeyNavigation.backtab: startServerBtn
    }

    HomeMainButton {
        id: worksBtn
        visible: panel.worksShown
        x: panel.compact ? panel.primaryX : (panel.roguelikeShown ? 72 : 54)
        y: panel.compact ? panel.compactShift : (panel.roguelikeShown ? 352 : 278)
        width: panel.compact ? panel.tileWidth : (panel.roguelikeShown ? 374 : 392)
        height: panel.compact ? 84 : 62
        compact: panel.compact
        tile: panel.compact
        text: qsTranslate("HomeScene", "Scenario Works")
        iconSource: "qrc:/QSanguosha/Home/icons/cards.svg"
        onClicked: panel.scenarioWorksClicked()
        KeyNavigation.tab: careerBtn.visible ? careerBtn : growthBtn.visible ? growthBtn : quickJoinBtn
        KeyNavigation.backtab: roguelikeBtn.visible ? roguelikeBtn : startServerBtn
    }

    HomeMainButton {
        id: careerBtn
        objectName: "careerEntryButton"
        visible: panel.careerShown
        x: panel.compact ? (panel.growthShown ? panel.secondaryX : 0) : 54
        y: panel.compact ? 0 : panel.desktopHeight + 12
        width: panel.compact ? (panel.growthShown ? panel.tileWidth : panel.width) : 392
        height: panel.compact ? 56 : 62
        compact: panel.compact
        text: qsTranslate("CareerScene", "Career in Xuzhou")
        iconSource: "qrc:/QSanguosha/Home/icons/cards.svg"
        onClicked: panel.careerClicked()
        KeyNavigation.tab: growthBtn.visible ? growthBtn : quickJoinBtn
        KeyNavigation.backtab: worksBtn.visible ? worksBtn : roguelikeBtn.visible ? roguelikeBtn : startServerBtn
    }

    HomeMainButton {
        id: growthBtn
        objectName: "characterGrowthEntryButton"
        visible: panel.growthShown
        x: panel.compact ? (panel.careerShown ? panel.primaryX : 0) : 54
        y: panel.compact ? 0 : panel.desktopHeight + (panel.careerShown ? 86 : 12)
        width: panel.compact ? (panel.careerShown ? panel.tileWidth : panel.width) : 392
        height: panel.compact ? 56 : 62
        compact: panel.compact
        text: qsTranslate("MainWindow", "Character Growth")
        iconSource: "qrc:/QSanguosha/Home/icons/cards.svg"
        onClicked: homeController.openCharacterGrowth()
        KeyNavigation.tab: quickJoinBtn
        KeyNavigation.backtab: careerBtn.visible ? careerBtn : worksBtn.visible ? worksBtn
                                               : roguelikeBtn.visible ? roguelikeBtn : startServerBtn
    }
}
