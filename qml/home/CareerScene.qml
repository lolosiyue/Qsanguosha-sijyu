pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "."

FocusScope {
    id: root
    objectName: "careerScene"

    readonly property var career: typeof careerRun !== "undefined" ? careerRun : null
    readonly property var campaign: career ? career.state : ({})
    readonly property bool compact: width < 820
    property int inspectedCity: campaign.location ?? 0
    readonly property var city: campaign.cities ? campaign.cities[inspectedCity] : null
    readonly property var localCity: campaign.cities ? campaign.cities[campaign.location] : null
    readonly property var residents: campaign.people || []
    property int selectedResidentId: -1
    readonly property int selectedResidentIndex: Math.max(0, residents.findIndex(person => person.id === selectedResidentId))
    readonly property var selectedResident: residents[selectedResidentIndex] ?? null
    readonly property var escort: campaign.escort || ({})
    readonly property bool paused: campaign.pendingBattle === true && !campaign.activeBattle && !campaign.retryResult

    function takeKeyboard() {
        back.forceActiveFocus()
    }
    function runAction(option) {
        career.takeAction(option.action, option.target)
    }
    function factionColor(faction) {
        switch (faction) {
        case 1: return "#43a37c"
        case 2: return "#b98b4c"
        case 3: return "#b56173"
        case 4: return "#4a8cc5"
        default: return HomeTheme.cardTextMuted
        }
    }
    function reveal(item) {
        const flick = scroll.contentItem as Flickable
        const viewport = flick.height
        const top = item.mapToItem(content, 0, 0).y
        if (top < flick.contentY)
            flick.contentY = Math.max(0, top - 5)
        else if (top + item.height > flick.contentY + viewport)
            flick.contentY = Math.min(flick.contentHeight - viewport, top + item.height - viewport + 5)
    }

    Keys.onEscapePressed: homeController.openHome()
    onCampaignChanged: {
        if (!city)
            inspectedCity = campaign.location ?? 0
    }

    component Body: Text {
        Layout.fillWidth: true
        visible: text.length > 0
        color: HomeTheme.cardTextSecondary
        font.pixelSize: HomeTheme.cardBodyFontSize
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
    }
    component Heading: Body {
        color: HomeTheme.cardTextPrimary
        font.pixelSize: HomeTheme.cardSectionTitleFontSize
        font.bold: true
    }
    component ActionButton: CardActionButton {
        id: action
        compact: root.compact
        Layout.alignment: Qt.AlignLeft
        onActiveFocusChanged: if (activeFocus && root.visible && action !== back) root.reveal(action)
    }
    component ActionList: ColumnLayout {
        id: buttons
        property var actions: []
        spacing: 5
        Repeater {
            model: buttons.actions || []
            ActionButton {
                required property var modelData
                text: modelData.label
                enabled: modelData.enabled
                onClicked: root.runAction(modelData)
            }
        }
    }
    component CityTab: TabButton {
        id: tab
        focusPolicy: Qt.StrongFocus
        onActiveFocusChanged: if (activeFocus && root.visible) root.reveal(tab)
        contentItem: Text {
            text: tab.text
            color: tab.checked ? HomeTheme.cardTextPrimary : HomeTheme.cardTextSecondary
            font.pixelSize: HomeTheme.cardBodyFontSize
            font.bold: tab.checked
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        background: Rectangle {
            implicitHeight: HomeTheme.compactTouch
            color: tab.checked ? HomeTheme.cardPanelBottom : HomeTheme.cardPanelTop
            border.color: tab.activeFocus ? HomeTheme.baFocusRing : HomeTheme.cardPanelBorder
            border.width: tab.activeFocus ? 2 : 1
            radius: 6
        }
    }

    Rectangle {
        anchors.fill: parent
        color: HomeTheme.cardPanelTop
        border.color: HomeTheme.cardPanelBorder
        radius: HomeTheme.cardPanelRadius
    }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: root.compact ? 12 : 22
        spacing: 12
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            BAToolButton {
                id: back
                text: qsTr("Back")
                implicitWidth: root.compact ? 76 : 110
                implicitHeight: root.compact ? 44 : 50
                onClicked: homeController.openHome()
            }
            Heading {
                text: qsTr("Career in Xuzhou")
                font.pixelSize: root.compact ? 19 : HomeTheme.cardTitleFontSize
            }
            Body {
                Layout.fillWidth: false
                text: root.campaign.date ?? ""
            }
        }
        Body {
            text: root.campaign.error ?? ""
            color: HomeTheme.cardTextPrimary
            font.bold: true
        }

        ScrollView {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

            ColumnLayout {
                id: content
                width: scroll.availableWidth
                spacing: 14

                ColumnLayout {
                    visible: !root.campaign.started
                    Layout.fillWidth: true
                    Heading { text: qsTr("Choose a general") }
                    Repeater {
                        model: root.campaign.heroes || []
                        ActionButton {
                            required property var modelData
                            text: modelData.name
                            enabled: root.campaign.playable === true
                            onClicked: {
                                root.career.begin(modelData.id)
                                root.inspectedCity = root.campaign.location ?? 0
                            }
                        }
                    }
                }

                ColumnLayout {
                    visible: root.campaign.started === true
                    Layout.fillWidth: true
                    spacing: 8
                    Body {
                        text: root.campaign.role ? qsTr("%1 · %2").arg(root.campaign.hero).arg(root.campaign.role) : ""
                        font.bold: true
                    }
                    Body {
                        text: root.campaign.started ? qsTr("%1 · %2 under your command · %3 on loan")
                            .arg(root.campaign.faction).arg(root.campaign.direct).arg(root.campaign.borrowed) : ""
                    }
                    Body {
                        text: root.campaign.companions && root.campaign.companions.length
                            ? qsTr("Travelling with %1").arg(root.campaign.companions.join(" · ")) : ""
                    }
                    Body { text: root.campaign.order ?? "" }
                    Body {
                        text: !root.paused ? "" : root.campaign.pendingTitle
                            ? qsTr("%1 is paused. You can restart from the opening position.").arg(root.campaign.pendingTitle)
                            : qsTr("Battle at %1 is paused. You can restart it from its opening position.").arg(root.campaign.pendingCity)
                    }
                    ActionButton {
                        visible: root.paused
                        enabled: root.campaign.playable === true
                        text: qsTr("Resume battle")
                        onClicked: root.career.resumeBattle()
                    }
                    ActionButton {
                        visible: root.paused
                        enabled: root.campaign.playable === true
                        text: qsTr("Return to planning")
                        onClicked: root.career.cancelBattle()
                    }
                    ActionButton {
                        visible: root.campaign.retryResult === true
                        text: qsTr("Retry saving progress")
                        onClicked: root.career.retryBattleResult()
                    }
                }

                Rectangle {
                    visible: root.campaign.started === true
                    Layout.fillWidth: true
                    implicitHeight: localContent.implicitHeight + 24
                    color: HomeTheme.cardPanelInner
                    border.color: HomeTheme.cardPanelBorder
                    radius: 10

                    ColumnLayout {
                        id: localContent
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 8

                        Heading {
                            text: root.localCity ? qsTr("At %1").arg(root.localCity.name) : ""
                        }
                        Body { text: root.campaign.reserveCard ?? "" }
                        TabBar {
                            id: cityTabs
                            objectName: "careerCityTabs"
                            Layout.fillWidth: true
                            background: Item {}
                            CityTab {
                                objectName: "careerCityAffairsTab"
                                text: qsTr("City affairs")
                            }
                            CityTab {
                                objectName: "careerTavernTab"
                                text: qsTr("Tavern")
                            }
                            CityTab {
                                objectName: "careerGeneralsTab"
                                text: qsTr("Generals")
                            }
                        }
                        ActionList {
                            visible: cityTabs.currentIndex === 0
                            actions: root.campaign.actions
                        }
                        ColumnLayout {
                            visible: cityTabs.currentIndex === 1
                            Layout.fillWidth: true
                            spacing: 6
                            Body {
                                text: root.escort.result ? qsTr("Last commission: %1").arg(root.escort.result) : ""
                            }
                            Heading { text: root.escort.available || root.escort.active ? qsTr("Grain escort") : "" }
                            Body {
                                text: root.escort.active
                                    ? qsTr("%1 → %2 · %3 periods left")
                                        .arg(root.escort.origin).arg(root.escort.destination).arg(root.escort.remaining)
                                    : root.escort.available
                                        ? qsTr("%1 → %2 · Deadline: %3 periods from acceptance")
                                            .arg(root.escort.origin).arg(root.escort.destination).arg(root.escort.remaining)
                                        : qsTr("There are no commissions here.")
                            }
                            Body {
                                text: root.escort.available || root.escort.active ? root.escort.reward : ""
                            }
                            Body { text: root.escort.available || root.escort.active ? root.escort.objective : "" }
                            Body {
                                text: root.escort.active && root.localCity && root.localCity.name !== root.escort.destination
                                    ? qsTr("Use the strategic map to travel to %1.").arg(root.escort.destination) : ""
                            }
                            ActionButton {
                                objectName: "careerAcceptEscortButton"
                                visible: root.escort.available === true && !root.escort.active
                                enabled: root.escort.canAccept === true
                                text: qsTr("Accept commission")
                                onClicked: root.career.acceptEscort()
                            }
                            ActionButton {
                                objectName: "careerLaunchEscortButton"
                                visible: root.escort.active === true && !!root.localCity && root.localCity.name === root.escort.destination
                                enabled: root.escort.canStart === true
                                text: qsTr("Protect the grain convoy")
                                onClicked: root.career.launchEscort()
                            }
                        }
                        ColumnLayout {
                            visible: cityTabs.currentIndex === 2
                            Layout.fillWidth: true
                            spacing: 6
                            Body {
                                text: root.residents.length ? "" : qsTr("No other generals are in this city.")
                            }
                            CardComboBox {
                                id: residentChoice
                                objectName: "careerGeneralChoice"
                                visible: root.residents.length > 0
                                Layout.fillWidth: true
                                Layout.maximumWidth: 340
                                model: root.residents
                                textRole: "name"
                                currentIndex: root.residents.length > 0 ? root.selectedResidentIndex : -1
                                accessibleLabel: qsTr("General in this city")
                                focusPolicy: Qt.StrongFocus
                                onActivated: index => root.selectedResidentId = root.residents[index].id
                                onActiveFocusChanged: if (activeFocus && root.visible) root.reveal(residentChoice)
                            }
                            Body {
                                text: root.selectedResident ? qsTr("%1 · %2 · Friendship %3")
                                    .arg(root.selectedResident.name).arg(root.selectedResident.faction)
                                    .arg(root.selectedResident.friendship) : ""
                            }
                            ActionList { actions: root.selectedResident ? root.selectedResident.actions : [] }
                            Body { text: root.selectedResident ? root.campaign.duelObjective ?? "" : "" }
                            Body {
                                text: root.selectedResident
                                    ? qsTr("Play Jink in response to a Slash to cancel its effect.") : ""
                            }
                            ActionButton {
                                objectName: "careerDuelButton"
                                visible: !!root.selectedResident
                                enabled: root.selectedResident?.canDuel === true
                                text: root.selectedResident ? qsTr("Spar with %1").arg(root.selectedResident.name) : ""
                                onClicked: root.career.duel(root.selectedResident.id)
                            }
                        }
                    }
                }

                GridLayout {
                    visible: root.campaign.started === true
                    Layout.fillWidth: true
                    columns: root.compact ? 1 : 2
                    columnSpacing: 26
                    rowSpacing: 14

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.alignment: Qt.AlignTop
                        Layout.preferredWidth: root.compact ? root.width : root.width * 0.62
                        spacing: 10
                        Heading { text: qsTr("Strategic map") }

                        Rectangle {
                            id: map
                            Layout.fillWidth: true
                            Layout.preferredHeight: root.compact ? 274 : 410
                            color: HomeTheme.cardPanelInner
                            radius: 10
                            border.color: HomeTheme.cardPanelBorder

                            readonly property var cities: root.campaign.cities || []
                            readonly property color roadColor: HomeTheme.cardTextMuted
                            readonly property real markerWidth: Math.min(root.compact ? 100 : 160, width * 0.29)
                            readonly property real markerHeight: root.compact ? 56 : 66
                            function pointX(index) {
                                var positions = [17, 50, 50, 83, 83, 17]
                                return (root.compact ? positions[index] : cities[index].x) * width / 100
                            }
                            function pointY(index) {
                                var positions = [24, 17, 49, 17, 79, 79]
                                return (root.compact ? positions[index] : cities[index].y) * height / 100
                            }
                            onCitiesChanged: roads.requestPaint()
                            onRoadColorChanged: roads.requestPaint()

                            // Terrain backdrop only: cities and roads stay UI-drawn so their layout
                            // can differ between desktop and compact. The 3 px inset keeps the
                            // square image inside the 10 px rounded border.
                            Image {
                                anchors.fill: parent
                                anchors.margins: 3
                                source: homeController.homeArtImage("xuzhou-map")
                                visible: source.toString().length > 0
                                fillMode: Image.PreserveAspectCrop
                                asynchronous: true
                                opacity: HomeTheme.isDark ? 0.3 : 0.6
                            }

                            Canvas {
                                id: roads
                                anchors.fill: parent
                                onWidthChanged: requestPaint()
                                onHeightChanged: requestPaint()
                                onPaint: {
                                    var painter = getContext("2d")
                                    painter.clearRect(0, 0, width, height)
                                    painter.strokeStyle = map.roadColor
                                    painter.lineWidth = 1.5
                                    for (var origin of map.cities) {
                                        for (var destination of origin.roads) {
                                            painter.beginPath()
                                            painter.moveTo(map.pointX(origin.id), map.pointY(origin.id))
                                            painter.lineTo(map.pointX(destination), map.pointY(destination))
                                            painter.stroke()
                                        }
                                    }
                                }
                            }
                            Repeater {
                                model: map.cities
                                AbstractButton {
                                    id: marker
                                    required property var modelData
                                    objectName: "careerCity" + modelData.id
                                    x: map.pointX(modelData.id) - width / 2
                                    y: map.pointY(modelData.id) - height / 2
                                    width: map.markerWidth
                                    height: map.markerHeight
                                    padding: 5
                                    focusPolicy: Qt.StrongFocus
                                    text: modelData.name
                                    Accessible.description: qsTr("%1, %2 troops").arg(modelData.owner).arg(modelData.garrison)
                                    onClicked: root.inspectedCity = modelData.id
                                    onActiveFocusChanged: if (activeFocus) root.reveal(marker)
                                    background: Rectangle {
                                        color: marker.modelData.id === root.inspectedCity ? HomeTheme.cardPanelBottom : HomeTheme.cardPanelTop
                                        border.color: marker.activeFocus ? HomeTheme.baFocusRing : root.factionColor(marker.modelData.faction)
                                        border.width: marker.activeFocus || marker.modelData.id === root.campaign.location ? 3 : 1
                                        radius: 7
                                    }
                                    contentItem: Column {
                                        spacing: 3
                                        Text {
                                            width: parent.width
                                            text: marker.modelData.name
                                            color: HomeTheme.cardTextPrimary
                                            font.bold: true
                                            font.pixelSize: root.compact ? 14 : 19
                                            horizontalAlignment: Text.AlignHCenter
                                            elide: Text.ElideRight
                                        }
                                        Text {
                                            width: parent.width
                                            text: marker.modelData.id === root.campaign.location
                                                ? qsTr("Here · %1").arg(marker.modelData.garrison)
                                                : (marker.modelData.siege ? qsTr("Siege · %1").arg(marker.modelData.garrison)
                                                    : qsTr("%1 · %2").arg(marker.modelData.owner).arg(marker.modelData.garrison))
                                            color: HomeTheme.cardTextSecondary
                                            font.pixelSize: root.compact ? 11 : 14
                                            horizontalAlignment: Text.AlignHCenter
                                            elide: Text.ElideRight
                                        }
                                    }
                                }
                            }
                        }

                        Heading { text: root.city ? root.city.name : "" }
                        Body {
                            text: root.city ? qsTr("%1 · Garrison %2").arg(root.city.owner).arg(root.city.garrison) : ""
                        }
                        Body {
                            text: root.city && root.city.residents.length
                                ? qsTr("Present: %1").arg(root.city.residents.join(" · ")) : ""
                        }
                        ActionButton {
                            objectName: "careerMoveButton"
                            visible: !!root.city && root.inspectedCity !== root.campaign.location
                            enabled: !!root.city && root.city.canMove
                            text: root.city ? qsTr("Travel to %1").arg(root.city.name) : ""
                            onClicked: root.career.takeAction(root.city.moveAction, root.city.id)
                        }
                        ActionList { actions: root.city ? root.city.orders : [] }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.alignment: Qt.AlignTop
                        Layout.preferredWidth: root.compact ? root.width : root.width * 0.34
                        spacing: 12

                        Heading { text: root.campaign.battles && root.campaign.battles.length ? qsTr("Conflicts") : "" }
                        Repeater {
                            model: root.campaign.battles || []
                            ColumnLayout {
                                id: conflict
                                required property var modelData
                                Layout.fillWidth: true
                                spacing: 5
                                Heading { text: conflict.modelData.city }
                                Body {
                                    text: qsTr("%1 · Commander %2 · %3 troops · %4 periods left")
                                        .arg(conflict.modelData.attacker).arg(conflict.modelData.enemy)
                                        .arg(conflict.modelData.strength).arg(conflict.modelData.remaining)
                                }
                                Body {
                                    text: conflict.modelData.showGuard
                                        ? qsTr("%1 asks for aid. Keep them alive for three turns or defeat the enemy commander.")
                                            .arg(conflict.modelData.friend) : ""
                                }
                                Body {
                                    text: conflict.modelData.showPlans
                                        ? qsTr("Breaking the siege requires %1 troops and defeating the enemy commander within eight turns.")
                                            .arg(conflict.modelData.required) : ""
                                }
                                ActionButton {
                                    objectName: "careerGuardButton"
                                    visible: conflict.modelData.showGuard
                                    enabled: conflict.modelData.canGuard
                                    text: qsTr("Protect and evacuate")
                                    onClicked: root.career.fight(conflict.modelData.id, conflict.modelData.guardPlan)
                                }
                                ActionButton {
                                    objectName: "careerStrikeButton"
                                    visible: conflict.modelData.showPlans
                                    enabled: conflict.modelData.canStrike
                                    text: qsTr("Break the siege")
                                    onClicked: root.career.fight(conflict.modelData.id, conflict.modelData.strikePlan)
                                }
                                Body {
                                    text: conflict.modelData.showCommand ? conflict.modelData.commandObjective : ""
                                }
                                ActionButton {
                                    objectName: "careerCommandButton"
                                    visible: conflict.modelData.showCommand === true
                                    enabled: conflict.modelData.canCommand === true
                                    text: qsTr("Lead the assault")
                                    onClicked: root.career.fight(conflict.modelData.id, conflict.modelData.commandPlan)
                                }
                            }
                        }

                        Heading { text: root.campaign.loans && root.campaign.loans.length ? qsTr("Troop loans") : "" }
                        Repeater {
                            model: root.campaign.loans || []
                            Body {
                                required property string modelData
                                text: modelData
                            }
                        }

                        Heading { text: root.campaign.events && root.campaign.events.length ? qsTr("Chronicle") : "" }
                        Repeater {
                            model: root.campaign.events || []
                            Body {
                                required property var modelData
                                text: qsTr("%1 · %2").arg(modelData.date).arg(modelData.text)
                            }
                        }
                    }
                }
            }
        }
    }
}
