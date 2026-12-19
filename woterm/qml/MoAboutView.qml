import QtQuick 2.12
import QtQuick.Layouts 1.12
import QtQuick.Controls 2.5
import QtQuick.Controls.Material 2.12
import MoAbout 1.0

Popup {
    id: thiz
    dim: true
    modal: true
    visible: false
    padding: 10

    x: 10
    y: (quick.height - height) / 2
    width: quick.width - 20

    parent: Overlay.overlay
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent | Popup.CloseOnPressOutside

    MoAbout {
        id: about
    }

    background: Rectangle {
        color: quick.backgroundColor
        radius: 10
    }

    contentItem: Row {
        ColumnLayout{
            width: parent.width
            spacing: 5
            Label {
                Layout.fillWidth: true
                text: qsTr("About...")
                font.bold: true
                horizontalAlignment: Label.AlignHCenter
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: quick.seperatorColor
            }
            RowLayout{
                Layout.fillWidth: true
                Layout.topMargin: 10
                Layout.bottomMargin: 10
                Label {
                    text: qsTr("Thank you for your use!")
                }
            }
            RowLayout{
                Layout.fillWidth: true
                Label {
                    text: qsTr("Current version:")
                }
                Label{
                    Layout.fillWidth: true
                    padding: 5
                    wrapMode: Label.WrapAnywhere
                    verticalAlignment: Label.AlignVCenter
                    text: about.currentVersion
                }
            }

            RowLayout {
                Item {
                    Layout.leftMargin: 10
                    Layout.fillWidth: true
                }
                Button {
                    text: qsTr("GitHub Releases")
                    onClicked: Qt.openUrlExternally("https://github.com/sensor-one/wsterm/releases")
                }
                Button {
                    text: qsTr("Close")
                    onClicked: {
                        thiz.close()
                    }
                }
                Item {
                    Layout.rightMargin: 10
                    Layout.fillWidth: true
                }
            }
        }
    }
}
