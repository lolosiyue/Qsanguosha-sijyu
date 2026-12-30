import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "."

// form is the hosting page: it provides compact, values, set() and reveal().
CardComboBox {
    id: choice
    required property var form
    required property string key
    required property var options
    property string hint: ""
    Layout.preferredWidth: form.compact ? -1 : HomeTheme.settingsChoiceWidth
    Layout.fillWidth: form.compact
    implicitHeight: form.compact ? HomeTheme.compactTouch : HomeTheme.cardControlHeight
    font.pixelSize: HomeTheme.settingsFontSize
    textRole: "label"
    valueRole: "value"
    model: options
    currentIndex: {
        var current = form.values[key]
        for (var i = 0; i < options.length; ++i) {
            if (options[i].value === current)
                return i
        }
        return 0
    }
    onActivated: form.set(key, currentValue)
    onActiveFocusChanged: if (activeFocus) form.reveal(choice)

    // Beside the control on desktop (the row is empty to the right) and below it in compact
    // layouts, so the hint never covers a neighbouring setting; hidden while the list is open.
    ToolTip {
        id: hintTip
        parent: choice
        x: choice.form.compact ? 0 : choice.width + 8
        y: choice.form.compact ? choice.height + 4 : (choice.height - hintTip.height) / 2
        delay: 500
        text: choice.hint
        visible: choice.hint !== "" && choice.hovered && !choice.popup.visible
    }
}
