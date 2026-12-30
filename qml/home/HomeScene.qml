import QtQuick
import QtQuick.Controls
import QtQuick.Effects
import QtQuick.Layouts
import QtQuick.Window
import QSanguosha.HomeFx 1.0
import "."

Item {
    id: root

    focus: true

    Keys.onPressed: function(event) {
        if (event.accepted)
            return
        if (HomeTheme.tvMode && (event.key === Qt.Key_PageUp || event.key === Qt.Key_PageDown)) {
            root.cycleTvTab(event.key === Qt.Key_PageDown ? 1 : -1)
            event.accepted = true
            return
        }
        if (HomeTheme.tvMode && root.subPageOpen
                && (event.key === Qt.Key_Escape || event.key === Qt.Key_Backspace)) {
            if (!root.isEditableTextFocused()) {
                homeController.openHome()
                event.accepted = true
            }
            return
        }
        if (root.subPageOpen)
            return
        switch (event.key) {
        case Qt.Key_1:
            homeController.quickJoin();
            event.accepted = true;
            break;
        case Qt.Key_2:
            homeController.joinGame();
            event.accepted = true;
            break;
        case Qt.Key_3:
            homeController.startServer();
            event.accepted = true;
            break;
        }
    }

    Shortcut {
        enabled: HomeTheme.tvMode
        autoRepeat: false
        sequence: "PgUp"
        onActivated: root.cycleTvTab(-1)
    }
    Shortcut {
        enabled: HomeTheme.tvMode
        autoRepeat: false
        sequence: "PgDown"
        onActivated: root.cycleTvTab(1)
    }

    property string visualMode: homeController ? homeController.visualMode : "normal"
    property real uiScale: 1.0
    // The expedition's field manual reflows at the window's real reading width.
    readonly property bool compact: (Config.responsiveUiEnabled || root.roguelikeOpen || root.careerOpen)
                                    && (width < 900 || height > width)
    readonly property var navBar: compact ? compactShell : bottomBar
    onCompactChanged: Qt.callLater(restoreHomeKeyboard)
    readonly property bool generalsOpen: homeController.currentPage === "generals"
    readonly property bool cardsOpen: homeController.currentPage === "cards"
    readonly property bool settingsOpen: homeController.currentPage === "settings"
    readonly property bool replaysOpen: homeController.currentPage === "replays"
    readonly property bool worksOpen: homeController.currentPage === "works"
    readonly property bool serverOpen: homeController.currentPage === "server"
    readonly property bool roguelikeOpen: homeController.currentPage === "roguelike"
    readonly property bool careerOpen: homeController.currentPage === "career"
    readonly property bool authorOpen: homeController.currentPage === "author"
    readonly property bool subPageOpen: generalsOpen || cardsOpen || settingsOpen || replaysOpen || worksOpen
                                        || serverOpen || roguelikeOpen || careerOpen || authorOpen
    property bool generalsMounted: false
    property bool cardsMounted: false
    // Card a general's skill text linked to before CardScene finished loading.
    property string pendingCardName: ""
    property bool settingsMounted: false
    property bool replaysMounted: false
    property bool worksMounted: false
    property bool serverMounted: false
    property bool roguelikeMounted: false
    property bool authorMounted: false
    property bool tvKeepTabFocus: false
    property double tvTabCycleAt: 0
    readonly property bool generalPageBusy: {
        if (!generalsOpen)
            return false
        return generalPage.status !== Loader.Ready || generalPage.item === null
    }
    readonly property bool cardPageBusy: {
        if (!cardsOpen)
            return false
        return cardPage.status !== Loader.Ready || cardPage.item === null
    }
    readonly property bool authorPageBusy: {
        if (!authorOpen)
            return false
        return authorPage.status !== Loader.Ready || authorPage.item === null
    }
    readonly property bool cardsReadyForSmoke: cardsOpen && cardPage.status === Loader.Ready
                                                && cardPage.item !== null
                                                && cardPage.item.readyForSmoke
    readonly property int cardsModelCount: cardPage.item ? cardPage.item.modelCount : 0
    readonly property int cardsDetailCardId: cardPage.item ? cardPage.item.detailCardId : -1

    onGeneralsOpenChanged: {
        if (generalsOpen)
            generalsMounted = true
    }

    onCardsOpenChanged: {
        if (cardsOpen)
            cardsMounted = true
    }

    onReplaysOpenChanged: {
        if (replaysOpen)
            replaysMounted = true
    }

    onWorksOpenChanged: {
        if (worksOpen)
            worksMounted = true
    }
    onRoguelikeOpenChanged: {
        if (roguelikeOpen)
            roguelikeMounted = true
    }
    onAuthorOpenChanged: {
        if (authorOpen)
            authorMounted = true
    }

    // The server page reads Config on every entry; a loaded page is reused.
    onServerOpenChanged: {
        if (!serverOpen)
            return
        if (serverPage.item)
            serverPage.item.reload()
        serverMounted = true
    }

    // The settings page and legacy dialog share SettingsSession: edits start on entry and revert if left unsaved.
    onSettingsOpenChanged: {
        if (settingsOpen) {
            settingsMounted = true
            settingsSession.begin()
        } else {
            settingsSession.revert()
        }
    }

    // Popups and tooltips use the window Overlay, so apply the same filter outside contentHost.
    // Hide the overlay layer when it has no popups to avoid an extra composition pass.
    readonly property Item popupOverlay: Overlay.overlay
    onPopupOverlayChanged: attachPopupOverlayEffect()
    function attachPopupOverlayEffect() {
        if (!popupOverlay)
            return
        popupOverlay.layer.effect = overlayVisualEffect
        popupOverlay.layer.enabled = Qt.binding(function() { return root.visualMode !== "normal" })
    }
    Component {
        id: overlayVisualEffect
        MultiEffect {
            autoPaddingEnabled: false
            saturation: root.visualMode === "grayscale" ? -1.0 : 0.0
            contrast: root.visualMode === "highcontrast" ? 0.35 : 0.0
        }
    }

    Item {
        id: contentHost
        anchors.fill: parent
        anchors.leftMargin: root.SafeArea.margins.left
        anchors.topMargin: root.SafeArea.margins.top
        anchors.rightMargin: root.SafeArea.margins.right
        anchors.bottomMargin: root.SafeArea.margins.bottom
        clip: true
        // Apply the grayscale/high-contrast filter offscreen only when needed; Qt 6 saturation -1.0 removes color.
        layer.enabled: root.visualMode !== "normal"
        layer.effect: MultiEffect {
            autoPaddingEnabled: false
            saturation: root.visualMode === "grayscale" ? -1.0 : 0.0
            contrast: root.visualMode === "highcontrast" ? 0.35 : 0.0
        }

        HomeBackground {
            id: backgroundLayer
            anchors.fill: parent
        }

        // 1920x1080 design canvas fitted into the window. UIScale shrinks the canvas so
        // the layout reflows at the larger size; 1280x720 is the smallest canvas it fits.
        Item {
            id: uiCanvas
            visible: !root.compact

            anchors.centerIn: parent

            readonly property real zoom: Math.min(root.uiScale, 1.5)
            width: 1920 / zoom
            height: 1080 / zoom

            scale: Math.min(contentHost.width / width, contentHost.height / height)

            // Character artwork fills the height, enlarged and lowered behind the bottom dock.
            CharacterLayer {
                id: characterLayer

                visible: !root.subPageOpen

                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.horizontalCenterOffset: -parent.width * 0.15

                width: Math.min(parent.width * 0.5, 1300)
            }

            // Only the bottom dock is constrained to the centered safe area.
            Item {
                id: safeArea

                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.horizontalCenter: parent.horizontalCenter

                width: Math.min(parent.width, 1760)

                HomeBottomBar {
                    id: bottomBar

                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 12

                    width: Math.min(1440, parent.width)
                    height: 136
                    opacity: 0

                    transform: Translate {
                        id: bottomEnter
                        y: 180
                    }

                    onHomeClicked: homeController.openHome()
                    onGeneralsClicked: homeController.openGenerals()
                    onCardsClicked: homeController.openCards()
                    onReplaysClicked: homeController.openReplays()
                    onAuthorClicked: homeController.openAuthorContent()
                    onSettingsClicked: homeController.openSettings()
                }
            }

            // Top-left player info: avatar and name, matching Quick Join.
            HomePlayerInfo {
                id: playerInfo

                visible: !root.subPageOpen

                anchors.left: parent.left
                anchors.top: parent.top
                anchors.leftMargin: 32
                anchors.topMargin: 24
                opacity: 0

                transform: Translate {
                    id: playerEnter
                    x: -180
                }
            }

            // Place the logo above the three main buttons on the right.
            Image {
                id: logo

                visible: !root.subPageOpen

                anchors.right: actionPanel.right
                anchors.bottom: actionPanel.top
                anchors.rightMargin: 4
                anchors.bottomMargin: 20

                width: Math.min(parent.width * 0.12, 220)
                height: width * 0.58

                source: homeController.logoImage
                fillMode: Image.PreserveAspectFit
                mipmap: false
                opacity: 0

                transform: Translate {
                    id: logoEnter
                    y: -20
                }

                // Builds without the logo artwork show the game title instead.
                Text {
                    anchors.fill: parent
                    visible: logo.status !== Image.Ready
                    text: qsTranslate("MainWindow", "Sanguosha")
                    color: "#ffffff"
                    style: Text.Outline
                    styleColor: "#1565c0"
                    font.bold: true
                    font.pixelSize: 40
                    fontSizeMode: Text.Fit
                    minimumPixelSize: 12
                    horizontalAlignment: Text.AlignRight
                    verticalAlignment: Text.AlignVCenter
                }
            }

            MainActionPanel {
                id: actionPanel

                visible: !root.subPageOpen

                anchors.right: sideBar.left
                anchors.rightMargin: 28
                anchors.verticalCenter: parent.verticalCenter
                anchors.verticalCenterOffset: -25

                width: Math.max(implicitWidth, Math.min(520, parent.width * 0.3))
                opacity: 0

                transform: Translate {
                    id: actionEnter
                    x: 250
                }

                onQuickJoinClicked: homeController.quickJoin()
                onJoinGameClicked: homeController.joinGame()
                onStartServerClicked: homeController.startServer()
                onScenarioWorksClicked: homeController.openScenarioWorks()
                onRoguelikeClicked: homeController.openRoguelike()
                onCareerClicked: homeController.openCareer()
            }

            HomeSideBar {
                id: sideBar

                visible: !root.subPageOpen

                anchors.right: parent.right
                anchors.rightMargin: 16
                anchors.verticalCenter: parent.verticalCenter
                opacity: 0

                transform: Translate {
                    id: sideEnter
                    x: 150
                }

                layoutBtn.safeInsets: root.SafeArea.margins

                onSettingsClicked: homeController.openSettings()
                onAboutClicked: homeController.openAbout()
                onUpdateClicked: homeController.checkUpdates()
            }

            Loader {
                id: generalPage
                parent: root.compact ? compactShell.pageHost : uiCanvas

                anchors.fill: parent
                // Sheared panel edges overhang their box; the compact host clips at its edges.
                anchors.leftMargin: root.compact ? HomeTheme.compactGap : 0
                anchors.rightMargin: root.compact ? HomeTheme.compactGap : 0
                anchors.bottomMargin: root.compact ? 0 : 148
                z: 40
                asynchronous: true
                active: root.generalsMounted
                source: "GeneralScene.qml"
                visible: root.generalsOpen && !root.generalPageBusy
                onStatusChanged: {
                    if (status === Loader.Ready && generalPage.item) {
                        if (root.generalsOpen) {
                            root.applyGeneralsNavGraph()
                            if (!root.tvKeepTabFocus)
                                generalPage.item.takeKeyboard()
                        }
                    }
                }
            }

            Binding {
                target: generalPage.item
                property: "compact"
                value: root.compact
                when: generalPage.item !== null
            }

            Connections {
                target: generalPage.item
                ignoreUnknownSignals: true
                function onNavigationEndpointChanged() {
                    if (root.generalsOpen) Qt.callLater(root.applyGeneralsNavGraph)
                }
                function onCardLinkActivated(objectName) {
                    // CardScene may still be loading; it picks the card up when ready.
                    if (cardPage.item)
                        cardPage.item.showCard(objectName)
                    else
                        root.pendingCardName = objectName
                    homeController.openCards()
                }
            }

            // Show the panel skeleton during Loader compilation, then reveal GeneralScene and load portraits across frames.
            Item {
                id: generalPageSkeleton
                anchors.fill: generalPage
                z: 41
                visible: root.generalsOpen && root.generalPageBusy

                Column {
                    anchors.fill: parent
                    anchors.leftMargin: HomeTheme.generalPageHMargin
                    anchors.rightMargin: HomeTheme.generalPageHMargin
                    anchors.topMargin: HomeTheme.generalPageTopMargin
                    anchors.bottomMargin: HomeTheme.generalPageBottomMargin
                    spacing: HomeTheme.generalPanelGap

                    BASlantedPanel {
                        width: parent.width
                        height: HomeTheme.generalHeaderHeight
                        slant: -0.08
                        cornerRadius: 10
                        shadowBlur: 0
                        shadowOffset: 0
                        topColor: HomeTheme.baDockTop
                        bottomColor: HomeTheme.baDockBottom
                        borderColor: HomeTheme.baDockBorder
                        shadowColor: HomeTheme.baDockShadow

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 28
                            anchors.rightMargin: 28
                            anchors.bottomMargin: 8
                            spacing: 18

                            Text {
                                text: homeController.qtTranslate("GeneralOverview", "General Overview")
                                color: HomeTheme.btnSecondaryText
                                font.pixelSize: 28
                                font.bold: true
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                Layout.maximumWidth: 480
                                Layout.preferredHeight: 48
                                radius: 24
                                color: HomeTheme.btnSecondary
                                border.color: HomeTheme.btnSecondaryBorder
                            }

                            Rectangle {
                                Layout.preferredWidth: 220
                                Layout.preferredHeight: 48
                                radius: 24
                                color: HomeTheme.btnSecondary
                                border.color: HomeTheme.btnSecondaryBorder
                            }

                            Rectangle {
                                Layout.preferredWidth: 140
                                Layout.preferredHeight: 48
                                radius: 8
                                color: HomeTheme.btnSecondary
                                border.color: HomeTheme.btnSecondaryBorder
                            }

                            Text {
                                text: "0"
                                color: HomeTheme.btnSecondaryText
                                font.pixelSize: 22
                                font.bold: true
                            }
                        }
                    }

                    Row {
                        width: parent.width
                        height: parent.height - HomeTheme.generalHeaderHeight - HomeTheme.generalPanelGap
                        spacing: HomeTheme.generalPanelGap

                        BASlantedPanel {
                            width: HomeTheme.generalPackageNavWidth
                            height: parent.height
                            slant: 0
                            cornerRadius: 10
                            shadowBlur: 0
                            shadowOffset: 0
                            topColor: HomeTheme.baDockTop
                            bottomColor: HomeTheme.baDockBottom
                            borderColor: HomeTheme.baDockBorder
                            shadowColor: HomeTheme.baDockShadow

                            Column {
                                anchors.fill: parent
                                anchors.margins: 10
                                spacing: 4
                                Repeater {
                                    model: 8
                                    SkeletonBlock {
                                        width: Math.round((HomeTheme.generalPackageNavWidth - 30) * 0.45)
                                        height: 44
                                        radius: 8
                                    }
                                }
                            }
                        }

                        BASlantedPanel {
                            id: skListPanel
                            width: Math.round((parent.width - HomeTheme.generalPanelGap) * HomeTheme.generalListShare)
                            height: parent.height
                            slant: 0
                            cornerRadius: 10
                            shadowBlur: 0
                            shadowOffset: 0
                            topColor: HomeTheme.baDockTop
                            bottomColor: HomeTheme.baDockBottom
                            borderColor: HomeTheme.baDockBorder
                            shadowColor: HomeTheme.baDockShadow

                            Item {
                                id: skGrid
                                anchors.fill: parent
                                anchors.margins: HomeTheme.generalGridMargin
                                // Read the saved column count before revealing the page to prevent the grid from shifting.
                                readonly property int savedCols: homeController.generalGridColumns()
                                readonly property bool tableMode: HomeTheme.resolvedGridColumns(width, savedCols)
                                                                  >= HomeTheme.generalGridMaxColumns
                                property int cellW: HomeTheme.generalCellWidth(width, savedCols)
                                property int cellH: HomeTheme.generalCellHeight(width, savedCols)
                                property int cols: HomeTheme.generalCellColumns(width, savedCols)

                                Column {
                                    visible: skGrid.tableMode
                                    anchors.fill: parent
                                    spacing: 4
                                    Repeater {
                                        model: skGrid.tableMode ? 12 : 0
                                        SkeletonBlock {
                                            width: skGrid.width
                                            height: HomeTheme.generalTableRowHeight
                                            radius: 4
                                        }
                                    }
                                }

                                Grid {
                                    visible: !skGrid.tableMode
                                    anchors.fill: parent
                                    columns: skGrid.cols

                                    Repeater {
                                        model: skGrid.tableMode ? 0 : skGrid.cols * 3
                                        Item {
                                            width: skGrid.cellW
                                            height: skGrid.cellH
                                            SkeletonBlock {
                                                anchors.fill: parent
                                                anchors.margins: HomeTheme.generalCellInset
                                                radius: 8
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        BASlantedPanel {
                            width: parent.width - HomeTheme.generalPackageNavWidth - skListPanel.width
                                   - HomeTheme.generalPanelGap * 2
                            height: parent.height
                            slant: 0
                            cornerRadius: 10
                            shadowBlur: 0
                            shadowOffset: 0
                            topColor: HomeTheme.baDockTop
                            bottomColor: HomeTheme.baDockBottom
                            borderColor: HomeTheme.baDockBorder
                            clip: true

                            Row {
                                anchors.fill: parent
                                anchors.margins: 14
                                spacing: 12

                                SkeletonBlock {
                                    width: Math.round(parent.width * 0.33)
                                    height: Math.min(parent.height - 28, Math.round(parent.width * 0.33 * 1.45))
                                    radius: 10
                                }

                                Column {
                                    width: parent.width - parent.children[0].width - 12
                                    spacing: 8

                                    SkeletonBlock { width: 140; height: 16 }
                                    SkeletonBlock { width: 220; height: 32 }
                                    Row {
                                        spacing: 10
                                        Repeater {
                                            model: 5
                                            SkeletonBlock { width: 22; height: 22; radius: 4 }
                                        }
                                    }
                                    Row {
                                        spacing: 8
                                        Repeater {
                                            model: 3
                                            SkeletonBlock { width: 88; height: 24; radius: 4 }
                                        }
                                    }
                                    Row {
                                        spacing: 8
                                        SkeletonBlock { width: 88; height: 36; radius: 8 }
                                        SkeletonBlock { width: 88; height: 36; radius: 8 }
                                    }
                                    SkeletonBlock { width: parent.width; height: 14 }
                                    SkeletonBlock { width: parent.width * 0.88; height: 14 }
                                    SkeletonBlock { width: parent.width * 0.62; height: 14 }
                                }
                            }
                        }
                    }
                }
            }

            Loader {
                id: cardPage
                parent: root.compact ? compactShell.pageHost : uiCanvas

                anchors.fill: parent
                // Sheared panel edges overhang their box; the compact host clips at its edges.
                anchors.leftMargin: root.compact ? HomeTheme.compactGap : 0
                anchors.rightMargin: root.compact ? HomeTheme.compactGap : 0
                anchors.bottomMargin: root.compact ? 0 : 148
                z: 40
                asynchronous: true
                active: root.cardsMounted
                source: "CardScene.qml"
                visible: root.cardsOpen && !root.cardPageBusy
                onStatusChanged: {
                    if (status === Loader.Ready && cardPage.item) {
                        if (root.pendingCardName.length > 0) {
                            cardPage.item.showCard(root.pendingCardName)
                            root.pendingCardName = ""
                        }
                        if (root.cardsOpen) {
                            root.applyCardsNavGraph()
                            if (!root.tvKeepTabFocus)
                                cardPage.item.takeKeyboard()
                        }
                    }
                }
            }

            Binding {
                target: cardPage.item
                property: "compact"
                value: root.compact
                when: cardPage.item !== null
            }

            Connections {
                target: cardPage.item
                ignoreUnknownSignals: true
                function onNavigationEndpointChanged() {
                    if (root.cardsOpen)
                        Qt.callLater(root.applyCardsNavGraph)
                }
            }

            Loader {
                id: settingsPage
                parent: root.compact ? compactShell.pageHost : uiCanvas

                anchors.fill: parent
                // Sheared panel edges overhang their box; the compact host clips at its edges.
                anchors.leftMargin: root.compact ? HomeTheme.compactGap : 0
                anchors.rightMargin: root.compact ? HomeTheme.compactGap : 0
                anchors.bottomMargin: root.compact ? 0 : 148
                z: 40
                active: root.settingsMounted
                source: "SettingsScene.qml"
                visible: root.settingsOpen
                onLoaded: {
                    if (root.settingsOpen) {
                        root.applySettingsNavGraph()
                        if (!root.tvKeepTabFocus)
                            settingsPage.item.takeKeyboard()
                    }
                }
            }

            Binding {
                target: settingsPage.item
                property: "compact"
                value: root.compact
                when: settingsPage.item !== null
            }

            Connections {
                target: settingsPage.item
                ignoreUnknownSignals: true
                function onNavigationEndpointChanged() {
                    if (root.settingsOpen)
                        Qt.callLater(root.applySettingsNavGraph)
                }
            }

            Loader {
                id: replaysPage
                parent: root.compact ? compactShell.pageHost : uiCanvas

                anchors.fill: parent
                // Sheared panel edges overhang their box; the compact host clips at its edges.
                anchors.leftMargin: root.compact ? HomeTheme.compactGap : 0
                anchors.rightMargin: root.compact ? HomeTheme.compactGap : 0
                anchors.bottomMargin: root.compact ? 0 : 148
                z: 40
                active: root.replaysMounted
                source: "RecordScene.qml"
                visible: root.replaysOpen
                onLoaded: {
                    if (root.replaysOpen) {
                        root.applyReplaysNavGraph()
                        if (!root.tvKeepTabFocus)
                            replaysPage.item.takeKeyboard()
                    }
                }
            }

            Binding {
                target: replaysPage.item
                property: "compact"
                value: root.compact
                when: replaysPage.item !== null
            }

            Connections {
                target: replaysPage.item
                ignoreUnknownSignals: true
                function onNavigationEndpointChanged() {
                    if (root.replaysOpen)
                        Qt.callLater(root.applyReplaysNavGraph)
                }
            }

            Loader {
                id: roguelikePage
                parent: root.compact ? compactShell.pageHost : uiCanvas
                anchors.fill: parent
                anchors.leftMargin: root.compact ? HomeTheme.compactGap : 0
                anchors.rightMargin: root.compact ? HomeTheme.compactGap : 0
                anchors.bottomMargin: root.compact ? 0 : 148
                z: 40
                active: root.roguelikeMounted
                source: "RoguelikeScene.qml"
                visible: root.roguelikeOpen
                onLoaded: {
                    if (root.roguelikeOpen) {
                        root.applyRoguelikeNavGraph()
                        roguelikePage.item.takeKeyboard()
                    }
                }
            }

            Loader {
                id: careerPage
                parent: root.compact ? compactShell.pageHost : uiCanvas
                anchors.fill: parent
                anchors.margins: root.compact ? HomeTheme.compactGap : 20
                anchors.bottomMargin: root.compact ? 0 : 148
                z: 40
                active: root.careerOpen
                source: "CareerScene.qml"
                visible: root.careerOpen
                onLoaded: item.takeKeyboard()
            }
            Binding {
                target: roguelikePage.item
                property: "compact"
                value: root.compact
                when: roguelikePage.item !== null
            }
            Connections {
                target: roguelikePage.item
                ignoreUnknownSignals: true
                function onNavigationEndpointChanged() {
                    if (root.roguelikeOpen)
                        Qt.callLater(root.applyRoguelikeNavGraph)
                }
            }

            Loader {
                id: worksPage
                parent: root.compact ? compactShell.pageHost : uiCanvas

                anchors.fill: parent
                // Sheared panel edges overhang their box; the compact host clips at its edges.
                anchors.leftMargin: root.compact ? HomeTheme.compactGap : 0
                anchors.rightMargin: root.compact ? HomeTheme.compactGap : 0
                anchors.bottomMargin: root.compact ? 0 : 148
                z: 40
                active: root.worksMounted
                source: "ScenarioWorksScene.qml"
                visible: root.worksOpen
                onLoaded: {
                    if (root.worksOpen) {
                        root.applyWorksNavGraph()
                        worksPage.item.takeKeyboard()
                    }
                }
            }

            Binding {
                target: worksPage.item
                property: "compact"
                value: root.compact
                when: worksPage.item !== null
            }

            Connections {
                target: worksPage.item
                ignoreUnknownSignals: true
                function onNavigationEndpointChanged() {
                    if (root.worksOpen)
                        Qt.callLater(root.applyWorksNavGraph)
                }
            }

            Loader {
                id: serverPage
                parent: root.compact ? compactShell.pageHost : uiCanvas

                anchors.fill: parent
                // Sheared panel edges overhang their box; the compact host clips at its edges.
                anchors.leftMargin: root.compact ? HomeTheme.compactGap : 0
                anchors.rightMargin: root.compact ? HomeTheme.compactGap : 0
                anchors.bottomMargin: root.compact ? 0 : 148
                z: 40
                active: root.serverMounted
                source: "ServerScene.qml"
                visible: root.serverOpen
                onLoaded: {
                    serverPage.item.reload()
                    if (root.serverOpen) {
                        root.applyServerNavGraph()
                        serverPage.item.takeKeyboard()
                    }
                }
            }

            Binding {
                target: serverPage.item
                property: "compact"
                value: root.compact
                when: serverPage.item !== null
            }

            Connections {
                target: serverPage.item
                ignoreUnknownSignals: true
                function onNavigationEndpointChanged() {
                    if (root.serverOpen)
                        Qt.callLater(root.applyServerNavGraph)
                }
            }

            // Author content: mounted on first visit only, so extensions are never scanned at boot.
            Loader {
                id: authorPage
                parent: root.compact ? compactShell.pageHost : uiCanvas

                anchors.fill: parent
                // Sheared panel edges overhang their box; the compact host clips at its edges.
                anchors.leftMargin: root.compact ? HomeTheme.compactGap : 0
                anchors.rightMargin: root.compact ? HomeTheme.compactGap : 0
                anchors.bottomMargin: root.compact ? 0 : 148
                z: 40
                asynchronous: true
                active: root.authorMounted
                source: "AuthorContentScene.qml"
                visible: root.authorOpen && !root.authorPageBusy
                onStatusChanged: {
                    if (status === Loader.Ready && authorPage.item && root.authorOpen) {
                        root.applyAuthorNavGraph()
                        if (!root.tvKeepTabFocus)
                            authorPage.item.takeKeyboard()
                    }
                }
            }

            Binding {
                target: authorPage.item
                property: "compact"
                value: root.compact
                when: authorPage.item !== null
            }

            Connections {
                target: authorPage.item
                ignoreUnknownSignals: true
                function onNavigationEndpointChanged() {
                    if (root.authorOpen)
                        Qt.callLater(root.applyAuthorNavGraph)
                }
            }

            // Desktop placeholder while the asynchronous author page compiles; compact shows "Now loading...".
            Item {
                // Anchored to the canvas: in compact mode authorPage moves into the compact shell.
                anchors.fill: parent
                anchors.bottomMargin: 148
                z: 41
                visible: root.authorOpen && root.authorPageBusy && !root.compact

                Column {
                    anchors.fill: parent
                    anchors.leftMargin: HomeTheme.cardPageHMargin
                    anchors.rightMargin: HomeTheme.cardPageHMargin
                    anchors.topMargin: HomeTheme.cardPageTopMargin
                    anchors.bottomMargin: HomeTheme.cardPageBottomMargin
                    spacing: HomeTheme.cardPanelGap

                    SkeletonBlock {
                        width: parent.width
                        height: HomeTheme.cardHeaderHeight
                        radius: HomeTheme.cardPanelRadius
                    }

                    Row {
                        width: parent.width
                        height: parent.height - HomeTheme.cardHeaderHeight - HomeTheme.cardPanelGap
                        spacing: HomeTheme.cardPanelGap

                        SkeletonBlock {
                            width: Math.round(parent.width * HomeTheme.authorListShare)
                            height: parent.height
                            radius: HomeTheme.cardPanelRadius
                        }
                        SkeletonBlock {
                            width: parent.width - Math.round(parent.width * HomeTheme.authorListShare)
                                   - HomeTheme.cardPanelGap
                            height: parent.height
                            radius: HomeTheme.cardPanelRadius
                        }
                    }
                }
            }

            Item {
                anchors.fill: cardPage
                z: 41
                visible: root.cardsOpen && root.cardPageBusy

                Column {
                    anchors.fill: parent
                    anchors.leftMargin: HomeTheme.cardPageHMargin
                    anchors.rightMargin: HomeTheme.cardPageHMargin
                    anchors.topMargin: HomeTheme.cardPageTopMargin
                    anchors.bottomMargin: HomeTheme.cardPageBottomMargin
                    spacing: HomeTheme.cardPanelGap

                    BASlantedPanel {
                        width: parent.width
                        height: HomeTheme.cardHeaderHeight
                        slant: -0.05
                        cornerRadius: HomeTheme.cardPanelRadius
                        shadowBlur: 0
                        shadowOffset: 0
                        topColor: HomeTheme.cardPanelTop
                        bottomColor: HomeTheme.cardPanelBottom
                        borderColor: HomeTheme.cardPanelBorder

                        Row {
                            anchors.fill: parent
                            anchors.margins: HomeTheme.cardSkeletonHeaderPadding
                            spacing: HomeTheme.cardPanelGap
                            SkeletonBlock {
                                width: HomeTheme.cardHeaderButtonWidth
                                height: HomeTheme.cardActionButtonExtent
                                radius: HomeTheme.cardControlRadius
                            }
                            Column {
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: HomeTheme.cardDetailMetaGap
                                SkeletonBlock {
                                    width: HomeTheme.cardSkeletonTitleWidth
                                    height: HomeTheme.cardSkeletonTitleHeight
                                }
                                SkeletonBlock {
                                    width: HomeTheme.cardSkeletonSubtitleWidth
                                    height: HomeTheme.cardSkeletonSubtitleHeight
                                }
                            }
                        }
                    }

                    Row {
                        width: parent.width
                        height: parent.height - HomeTheme.cardHeaderHeight - HomeTheme.cardPanelGap
                        spacing: HomeTheme.cardPanelGap

                        SkeletonBlock {
                            width: HomeTheme.cardFilterWidth
                            height: parent.height
                            radius: HomeTheme.cardPanelRadius
                        }

                        Item {
                            width: parent.width - HomeTheme.cardFilterWidth - HomeTheme.cardDetailWidth
                                   - HomeTheme.cardPanelGap * 2
                            height: parent.height

                            Grid {
                                id: cardSkeletonGrid
                                anchors.fill: parent
                                anchors.margins: HomeTheme.cardGridGap
                                columns: 4
                                rows: 3
                                property real tileWidth: width / columns
                                property real tileHeight: height / rows
                                Repeater {
                                    model: 12
                                    Item {
                                        width: cardSkeletonGrid.tileWidth
                                        height: cardSkeletonGrid.tileHeight
                                        SkeletonBlock {
                                            anchors.fill: parent
                                            anchors.margins: HomeTheme.cardGridGap / 2
                                            radius: HomeTheme.cardPanelRadius
                                        }
                                    }
                                }
                            }
                        }

                        SkeletonBlock {
                            width: HomeTheme.cardDetailWidth
                            height: parent.height
                            radius: HomeTheme.cardPanelRadius
                        }
                    }
                }
            }
        }
    }

    HomeCompactShell {
        id: compactShell
        parent: contentHost
        // UIScale lays the shell out narrower and enlarges it; 320 is the narrowest width it fits.
        readonly property real availableWidth: contentHost.width - HomeTheme.compactMargin * 2
        readonly property real zoom: Math.min(root.uiScale, Math.max(1.0, availableWidth / 320))
        x: HomeTheme.compactMargin
        y: HomeTheme.compactMargin
        width: availableWidth / zoom
        height: (contentHost.height - HomeTheme.compactMargin) / zoom
        scale: zoom
        transformOrigin: Item.TopLeft
        visible: root.compact
        subPageOpen: root.subPageOpen
        pageLoading: root.generalPageBusy || root.cardPageBusy || root.authorPageBusy
    }

    HomePointerFx {
        anchors.fill: parent
        z: 200
        enabled: false
    }

    // Keyboard navigation links between the controls on each panel.
    function applyHomeNavGraph() {
        if (root.compact) return
        actionPanel.quickJoinBtn.KeyNavigation.right = sideBar.settingsBtn
        actionPanel.joinGameBtn.KeyNavigation.right = sideBar.aboutBtn
        actionPanel.startServerBtn.KeyNavigation.right = sideBar.updateBtn
        sideBar.settingsBtn.KeyNavigation.left = actionPanel.quickJoinBtn
        sideBar.aboutBtn.KeyNavigation.left = actionPanel.joinGameBtn
        sideBar.updateBtn.KeyNavigation.left = actionPanel.startServerBtn

        actionPanel.quickJoinBtn.KeyNavigation.down = actionPanel.joinGameBtn
        actionPanel.joinGameBtn.KeyNavigation.down = actionPanel.startServerBtn
        var afterCareer = actionPanel.growthBtn.visible ? actionPanel.growthBtn : bottomBar.replaysBtn
        var afterWorks = actionPanel.careerBtn.visible ? actionPanel.careerBtn : afterCareer
        var afterServer = actionPanel.worksBtn.visible ? actionPanel.worksBtn : afterWorks
        actionPanel.startServerBtn.KeyNavigation.down = actionPanel.roguelikeBtn.visible ? actionPanel.roguelikeBtn : afterServer
        actionPanel.roguelikeBtn.KeyNavigation.up = actionPanel.startServerBtn
        actionPanel.roguelikeBtn.KeyNavigation.down = afterServer
        actionPanel.roguelikeBtn.KeyNavigation.right = sideBar.layoutBtn
        actionPanel.worksBtn.KeyNavigation.up = actionPanel.roguelikeBtn.visible ? actionPanel.roguelikeBtn : actionPanel.startServerBtn
        actionPanel.worksBtn.KeyNavigation.down = afterWorks
        actionPanel.careerBtn.KeyNavigation.up = actionPanel.worksBtn.visible ? actionPanel.worksBtn
            : actionPanel.roguelikeBtn.visible ? actionPanel.roguelikeBtn : actionPanel.startServerBtn
        actionPanel.careerBtn.KeyNavigation.down = afterCareer
        actionPanel.careerBtn.KeyNavigation.right = sideBar.layoutBtn
        actionPanel.growthBtn.KeyNavigation.up = actionPanel.growthBtn.KeyNavigation.backtab
        actionPanel.growthBtn.KeyNavigation.down = bottomBar.replaysBtn
        actionPanel.growthBtn.KeyNavigation.right = sideBar.layoutBtn
        actionPanel.startServerBtn.KeyNavigation.up = actionPanel.joinGameBtn
        actionPanel.joinGameBtn.KeyNavigation.up = actionPanel.quickJoinBtn
        actionPanel.quickJoinBtn.KeyNavigation.up = bottomBar.homeBtn

        sideBar.layoutBtn.KeyNavigation.left = actionPanel.worksBtn.visible ? actionPanel.worksBtn : actionPanel.startServerBtn

        sideBar.settingsBtn.KeyNavigation.down = sideBar.aboutBtn
        sideBar.aboutBtn.KeyNavigation.down = sideBar.updateBtn
        sideBar.updateBtn.KeyNavigation.down = sideBar.layoutBtn
        sideBar.layoutBtn.KeyNavigation.down = sideBar.settingsBtn
        sideBar.layoutBtn.KeyNavigation.up = sideBar.updateBtn
        sideBar.updateBtn.KeyNavigation.up = sideBar.aboutBtn
        sideBar.aboutBtn.KeyNavigation.up = sideBar.settingsBtn
        sideBar.settingsBtn.KeyNavigation.up = sideBar.layoutBtn

        // Close the visible dock tabs into one ring; the author tab joins it only where it is shown.
        var dockTabs = bottomBar.visibleButtons()
        for (var t = 0; t < dockTabs.length; ++t) {
            var nextTab = dockTabs[(t + 1) % dockTabs.length]
            var prevTab = dockTabs[(t - 1 + dockTabs.length) % dockTabs.length]
            dockTabs[t].KeyNavigation.right = nextTab
            dockTabs[t].KeyNavigation.left = prevTab
            dockTabs[t].KeyNavigation.tab = nextTab
            dockTabs[t].KeyNavigation.backtab = prevTab
        }

        bottomBar.homeBtn.KeyNavigation.up = actionPanel.quickJoinBtn
        bottomBar.generalsBtn.KeyNavigation.up = actionPanel.joinGameBtn
        bottomBar.cardsBtn.KeyNavigation.up = actionPanel.startServerBtn
        bottomBar.replaysBtn.KeyNavigation.up = actionPanel.quickJoinBtn
        bottomBar.authorBtn.KeyNavigation.up = actionPanel.startServerBtn
        bottomBar.settingsBtn.KeyNavigation.up = actionPanel.joinGameBtn
    }

    function applyGeneralsNavGraph() {
        var g = generalPage.item
        if (!g)
            return
        if (root.compact) {
            applyCompactCatalogNav(g.navigationEntry, g.navigationExit)
            return
        }
        g.banBtn.KeyNavigation.tab = root.navBar.generalsBtn
        g.searchField.KeyNavigation.backtab = root.navBar.settingsBtn
        root.navBar.homeBtn.KeyNavigation.up = g.searchField
        root.navBar.generalsBtn.KeyNavigation.up = g.searchField
        root.navBar.cardsBtn.KeyNavigation.up = g.searchField
        root.navBar.replaysBtn.KeyNavigation.up = g.searchField
        root.navBar.authorBtn.KeyNavigation.up = g.searchField
        root.navBar.settingsBtn.KeyNavigation.up = g.searchField
        root.navBar.settingsBtn.KeyNavigation.tab = g.searchField
        root.navBar.homeBtn.KeyNavigation.backtab = g.banBtn
    }

    function applyCardsNavGraph() {
        var c = cardPage.item
        if (!c)
            return
        if (root.compact) {
            applyCompactCatalogNav(c.navigationEntry, c.lastControl)
            return
        }
        c.backButton.KeyNavigation.tab = c.sortControl
        c.backButton.KeyNavigation.backtab = root.navBar.settingsBtn
        c.sortControl.KeyNavigation.tab = c.themeButton
        c.sortControl.KeyNavigation.backtab = c.backButton
        c.themeButton.KeyNavigation.tab = c.reloadButton
        c.themeButton.KeyNavigation.backtab = c.sortControl
        c.reloadButton.KeyNavigation.tab = c.searchField
        c.reloadButton.KeyNavigation.backtab = c.themeButton
        c.searchField.KeyNavigation.backtab = c.reloadButton
        c.lastControl.KeyNavigation.tab = root.navBar.cardsBtn
        c.lastControl.KeyNavigation.down = root.navBar.cardsBtn
        root.navBar.homeBtn.KeyNavigation.up = c.searchField
        root.navBar.generalsBtn.KeyNavigation.up = c.searchField
        root.navBar.cardsBtn.KeyNavigation.up = c.lastControl
        root.navBar.replaysBtn.KeyNavigation.up = c.searchField
        root.navBar.authorBtn.KeyNavigation.up = c.searchField
        root.navBar.settingsBtn.KeyNavigation.up = c.searchField
        root.navBar.settingsBtn.KeyNavigation.tab = c.backButton
        root.navBar.cardsBtn.KeyNavigation.backtab = c.lastControl
    }

    function applySettingsNavGraph() {
        var s = settingsPage.item
        if (s)
            applyCompactCatalogNav(s.navigationEntry, s.lastControl)
    }

    function applyReplaysNavGraph() {
        var r = replaysPage.item
        if (r)
            applyCompactCatalogNav(r.navigationEntry, r.lastControl)
    }

    function applyWorksNavGraph() {
        var w = worksPage.item
        if (w)
            applyCompactCatalogNav(w.navigationEntry, w.lastControl)
    }
    function applyRoguelikeNavGraph() {
        var g = roguelikePage.item
        if (g)
            applyCompactCatalogNav(g.navigationEntry, g.lastControl)
    }

    function applyServerNavGraph() {
        var s = serverPage.item
        if (s)
            applyCompactCatalogNav(s.navigationEntry, s.lastControl)
    }

    function applyAuthorNavGraph() {
        var a = authorPage.item
        if (a)
            applyCompactCatalogNav(a.navigationEntry, a.lastControl)
    }

    function restoreHomeKeyboard() {
        if (root.careerOpen && careerPage.item) {
            careerPage.item.takeKeyboard()
            return
        }
        if (root.compact) {
            if (root.generalsOpen) applyGeneralsNavGraph()
            else if (root.cardsOpen) applyCardsNavGraph()
            else if (root.settingsOpen) applySettingsNavGraph()
            else if (root.replaysOpen) applyReplaysNavGraph()
            else if (root.worksOpen) applyWorksNavGraph()
            else if (root.roguelikeOpen) applyRoguelikeNavGraph()
            else if (root.serverOpen) applyServerNavGraph()
            else if (root.authorOpen) applyAuthorNavGraph()
            if (HomeTheme.tvMode && compactShell.quickJoinBtn && !root.subPageOpen)
                compactShell.quickJoinBtn.forceActiveFocus()
            else
                root.navBar.homeBtn.forceActiveFocus()
            return
        }
        applyHomeNavGraph()
        if (actionPanel.visible)
            actionPanel.quickJoinBtn.forceActiveFocus()
        else
            root.navBar.homeBtn.forceActiveFocus()
    }

    function isEditableTextFocused() {
        var win = Window.window
        var item = win ? win.activeFocusItem : null
        while (item) {
            if (item instanceof TextInput || item instanceof TextEdit)
                return true
            item = item.parent
        }
        return false
    }

    // Tab index as in HomeBottomBar.currentIndex: 0 home ... 4 author content, 5 settings.
    function currentTvTabIndex() {
        var idx = root.navBar.currentIndex
        if (root.navBar.visibleIndices().indexOf(idx) >= 0)
            return idx
        if (root.generalsOpen)
            return 1
        if (root.cardsOpen)
            return 2
        if (root.replaysOpen)
            return 3
        if (root.authorOpen)
            return 4
        if (root.settingsOpen)
            return 5
        return 0
    }

    function cycleTvTab(delta) {
        // A modal popup on the author page keeps the page underneath in place.
        if (root.authorOpen && authorPage.item && authorPage.item.modalOpen)
            return
        var now = Date.now()
        if (now - root.tvTabCycleAt < 80)
            return
        root.tvTabCycleAt = now
        var bar = root.navBar
        var buttons = bar.visibleButtons()
        var indices = bar.visibleIndices()
        var at = Math.max(0, indices.indexOf(currentTvTabIndex()))
        var slot = (at + delta + buttons.length) % buttons.length
        var next = indices[slot]
        var btn = buttons[slot]
        root.tvKeepTabFocus = true
        bar.currentIndex = next
        switch (next) {
        case 1:
            homeController.openGenerals()
            break
        case 2:
            homeController.openCards()
            break
        case 3:
            homeController.openReplays()
            break
        case 4:
            homeController.openAuthorContent()
            break
        case 5:
            homeController.openSettings()
            break
        default:
            homeController.openHome()
            break
        }
        Qt.callLater(function() {
            if (btn)
                btn.forceActiveFocus()
            root.tvKeepTabFocus = false
        })
    }

    function applyCompactCatalogNav(entry, endpoint) {
        if (!entry || !endpoint) return
        entry.KeyNavigation.backtab = root.navBar.settingsBtn
        endpoint.KeyNavigation.tab = root.navBar.homeBtn
        root.navBar.homeBtn.KeyNavigation.backtab = endpoint
        root.navBar.settingsBtn.KeyNavigation.tab = entry
        var buttons = root.navBar.visibleButtons()
        for (var i = 0; i < buttons.length; ++i) buttons[i].KeyNavigation.up = entry
        // Setting up implicitly points entry's down back at the bar, which traps Down in a two-item loop.
        entry.KeyNavigation.down = entry.nextItemInFocusChain(true)
    }

    // Load after the home page settles; the 800 ms delay avoids competing with entrance animation and image decoding.
    Item {
        id: generalArtPrefetch
        x: -4000
        y: -4000
        width: 1
        height: 1
        opacity: 0
        enabled: false
        z: -1

        readonly property int gridInnerWidth: {
            var colW = uiCanvas.width - HomeTheme.generalPageHMargin * 2
            var listW = Math.round((colW - HomeTheme.generalPanelGap)
                                   * HomeTheme.generalListShare)
            return Math.max(1, listW - HomeTheme.generalGridMargin * 2)
        }
        readonly property int cols: {
            var saved = homeController.generalGridColumns()
            var v = saved > 0 ? saved : HomeTheme.generalGridMinColumns
            return Math.max(HomeTheme.generalGridMinColumns,
                            Math.min(v, HomeTheme.generalGridMaxColumns - 1))
        }
        readonly property int cellW: HomeTheme.generalCellWidth(gridInnerWidth, cols)
        readonly property int cellH: HomeTheme.generalCellHeight(gridInnerWidth, cols)
        readonly property int artW: Math.max(1, cellW - HomeTheme.generalCellInset * 2)
        readonly property int artH: Math.max(1, cellH - HomeTheme.generalCellInset * 2)
        property int mounted: 0
        property int target: 0

        Repeater {
            model: generalArtPrefetch.mounted
            Image {
                width: generalArtPrefetch.artW
                height: generalArtPrefetch.artH
                asynchronous: true
                cache: true
                sourceSize.width: Math.ceil(width)
                sourceSize.height: Math.ceil(height)
                source: homeController.prefetchArtUrl(index)
            }
        }
    }

    Timer {
        id: generalPrefetchStart
        interval: 800
        repeat: false
        onTriggered: root.startGeneralPrefetch()
    }

    Timer {
        id: generalPrefetchTick
        interval: 32
        repeat: true
        onTriggered: {
            if (generalArtPrefetch.mounted >= generalArtPrefetch.target) {
                stop()
                return
            }
            generalArtPrefetch.mounted += 1
        }
    }

    // While the boot splash shows and this window is still invisible, open each catalog page
    // until its first page has loaded and drawn, so the first real visit does not stall.
    property int bootStep: 0
    property double bootStepStart: 0
    property double bootReadyAt: 0

    Timer {
        id: bootWarmup
        interval: 16
        repeat: true
        onTriggered: root.advanceBootWarmup()
    }

    function startBootWarmup() {
        if (!homeController.bootSplashActive)
            return
        bootStep = 0
        bootStepStart = Date.now()
        bootReadyAt = 0
        homeController.openGenerals()
        bootWarmup.start()
    }

    function bootPageReady() {
        switch (bootStep) {
        case 0:
            return generalPage.item !== null && !generalPage.item.catalogPending
                    && generalPage.item.detailsReady
        case 1:
            return root.cardsReadyForSmoke
        default:
            if (!serverPage.item || serverPage.item.packagesLoading)
                return false
            // The package tab draws once all its checkboxes are in.
            serverPage.item.section = 1
            return true
        }
    }

    function advanceBootWarmup() {
        var now = Date.now()
        // Nobody sees this window yet, so the package list can be fed in longer slices.
        if (bootStep === 2 && serverPage.item && serverPage.item.packagesLoading)
            serverPage.item.buildPackages(now + 48)
        // A page that never reports ready (an empty catalog) moves on after 8 s.
        if (!bootPageReady() && now - bootStepStart < 8000) {
            bootReadyAt = 0
            return
        }
        // Give the ready page time to draw and decode its first images.
        if (bootReadyAt === 0)
            bootReadyAt = now
        if (now - bootReadyAt < 250)
            return
        ++bootStep
        bootStepStart = now
        bootReadyAt = 0
        homeController.reportBootProgress(bootStep / 3)
        if (bootStep === 1) {
            homeController.openCards()
        } else if (bootStep === 2) {
            homeController.startServer()
        } else {
            bootWarmup.stop()
            homeController.openHome()
            homeController.reportBootPagesReady()
        }
    }

    function startGeneralPrefetch() {
        homeController.warmGeneralCatalog()
        var n = homeController.generalModel ? homeController.generalModel.count : 0
        generalArtPrefetch.target = Math.min(16, n)
        if (generalArtPrefetch.target > 0) {
            generalArtPrefetch.mounted = 1
            if (generalArtPrefetch.target > 1)
                generalPrefetchTick.start()
        }
        generalsMounted = true
    }

    Component.onCompleted: {
        // A reload can land while the settings page is current; resume its edit.
        if (settingsOpen) {
            settingsMounted = true
            settingsSession.begin()
        }
        if (worksOpen)
            worksMounted = true
        if (serverOpen)
            serverMounted = true
        if (roguelikeOpen)
            roguelikeMounted = true
        if (authorOpen)
            authorMounted = true
        applyHomeNavGraph()
        attachPopupOverlayEffect()
        if (HomeTheme.tvMode)
            Qt.callLater(root.restoreHomeKeyboard)
        else
            actionPanel.quickJoinBtn.forceActiveFocus()
        // The window is shown and sized after this scene is created.
        if (homeController.bootSplashActive)
            Qt.callLater(startBootWarmup)
        else
            enterAnim.start()
        generalPrefetchStart.start()
    }

    Connections {
        target: homeController
        // The splash is fading out; a warm-up it cut short ends on the home page.
        function onBootSplashActiveChanged() {
            if (homeController.bootSplashActive)
                return
            if (bootWarmup.running) {
                bootWarmup.stop()
                homeController.openHome()
            }
            enterAnim.start()
        }
        function onCurrentPageChanged() {
            if (!root.tvKeepTabFocus) {
                bottomBar.currentIndex = root.generalsOpen ? 1 : root.cardsOpen ? 2
                                         : root.replaysOpen ? 3 : root.authorOpen ? 4
                                         : root.settingsOpen ? 5 : 0
            }
            if (root.generalsOpen) {
                if (generalPage.item) {
                    root.applyGeneralsNavGraph()
                    if (!root.tvKeepTabFocus)
                        generalPage.item.takeKeyboard()
                }
            } else if (root.cardsOpen) {
                if (cardPage.item) {
                    root.applyCardsNavGraph()
                    if (!root.tvKeepTabFocus)
                        cardPage.item.takeKeyboard()
                }
            } else if (root.settingsOpen) {
                if (settingsPage.item) {
                    root.applySettingsNavGraph()
                    if (!root.tvKeepTabFocus)
                        settingsPage.item.takeKeyboard()
                }
            } else if (root.replaysOpen) {
                if (replaysPage.item) {
                    root.applyReplaysNavGraph()
                    if (!root.tvKeepTabFocus)
                        replaysPage.item.takeKeyboard()
                }
            } else if (root.worksOpen) {
                if (worksPage.item) {
                    root.applyWorksNavGraph()
                    if (!root.tvKeepTabFocus)
                        worksPage.item.takeKeyboard()
                }
            } else if (root.roguelikeOpen) {
                if (roguelikePage.item) {
                    root.applyRoguelikeNavGraph()
                    if (!root.tvKeepTabFocus)
                        roguelikePage.item.takeKeyboard()
                }
            } else if (root.serverOpen) {
                if (serverPage.item) {
                    root.applyServerNavGraph()
                    if (!root.tvKeepTabFocus)
                        serverPage.item.takeKeyboard()
                }
            } else if (root.authorOpen) {
                if (authorPage.item) {
                    root.applyAuthorNavGraph()
                    if (!root.tvKeepTabFocus)
                        authorPage.item.takeKeyboard()
                }
            } else if (!root.tvKeepTabFocus) {
                Qt.callLater(root.restoreHomeKeyboard)
            }
        }
    }

    ParallelAnimation {
        id: enterAnim

        NumberAnimation {
            target: bottomEnter
            property: "y"
            to: 0
            duration: 320
            easing.type: Easing.OutCubic
        }
        NumberAnimation {
            target: bottomBar
            property: "opacity"
            to: 1
            duration: 200
            easing.type: Easing.OutCubic
        }

        NumberAnimation {
            target: actionEnter
            property: "x"
            to: 0
            duration: 300
            easing.type: Easing.OutCubic
        }
        NumberAnimation {
            target: actionPanel
            property: "opacity"
            to: 1
            duration: 200
            easing.type: Easing.OutCubic
        }

        NumberAnimation {
            target: sideEnter
            property: "x"
            to: 0
            duration: 260
            easing.type: Easing.OutCubic
        }
        NumberAnimation {
            target: sideBar
            property: "opacity"
            to: 1
            duration: 180
            easing.type: Easing.OutCubic
        }

        NumberAnimation {
            target: playerEnter
            property: "x"
            to: 0
            duration: 280
            easing.type: Easing.OutCubic
        }
        NumberAnimation {
            target: playerInfo
            property: "opacity"
            to: 1
            duration: 200
            easing.type: Easing.OutCubic
        }

        NumberAnimation {
            target: logoEnter
            property: "y"
            to: 0
            duration: 300
            easing.type: Easing.OutCubic
        }
        NumberAnimation {
            target: logo
            property: "opacity"
            to: 1
            duration: 220
            easing.type: Easing.OutCubic
        }
    }
}
