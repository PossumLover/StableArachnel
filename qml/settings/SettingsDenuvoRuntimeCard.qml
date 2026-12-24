import QtQuick
import QtQuick.Layouts

import Arachnel.Core 1.0
import Qcm.Material as MD

MD.ElevationRectangle {
    id: root

    readonly property var runtime: Core.artitux
    readonly property bool available: !!runtime.available
    readonly property bool hasChecks: (runtime.checks ?? []).length > 0
    readonly property bool isLinux: Qt.platform.os === "linux"

    implicitHeight: body.implicitHeight + 2 * MD.Token.spacing.large
    radius: MD.Token.shape.corner.large
    color: MD.Token.color.surface_container
    elevation: MD.Token.elevation.level0

    function statusColor(status) {
        if (status === "ok")
            return MD.Token.color.primary
        if (status === "FAIL")
            return MD.Token.color.error
        return MD.Token.color.on_surface_variant
    }

    Component.onCompleted: {
        if (isLinux && runtime)
            runtime.refresh()
    }

    ColumnLayout {
        id: body
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: MD.Token.spacing.large
        spacing: MD.Token.spacing.medium

        MD.Label {
            Layout.fillWidth: true
            text: qsTr("Denuvo compatibility (Artitux)")
            typescale: MD.Token.typescale.title_small
        }

        MD.Label {
            Layout.fillWidth: true
            text: qsTr("Artitux runs a Proton game with the CPU profile and process data that Denuvo and Artifact-protected releases expect. It is a separate open-source runtime (AGPL-3.0) that Sprout starts as a command prefix. Games marked DRM in the catalog run through it when this is on, or when a game overrides it in its settings.")
            color: MD.Token.color.on_surface_variant
            typescale: MD.Token.typescale.body_small
            wrapMode: Text.WordWrap
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: MD.Token.spacing.medium

            MD.Label {
                Layout.fillWidth: true
                text: qsTr("Use Artitux by default for games marked DRM")
                typescale: MD.Token.typescale.body_large
                wrapMode: Text.WordWrap
            }

            MD.Switch {
                Accessible.name: qsTr("Use Artitux by default for games marked DRM")
                checked: Core.settings.artituxEnabled
                onToggled: Core.settings.artituxEnabled = checked
            }
        }

        MD.Label {
            Layout.fillWidth: true
            visible: !!runtime.statusText.length
            text: runtime.statusText ?? ""
            color: (runtime.ready || runtime.busy) ? MD.Token.color.primary
                                                   : MD.Token.color.on_surface_variant
            typescale: MD.Token.typescale.body_small
            wrapMode: Text.WordWrap
        }

        MD.Label {
            Layout.fillWidth: true
            visible: !runtime.busy && !!runtime.errorText.length
            text: runtime.errorText ?? ""
            color: MD.Token.color.error
            typescale: MD.Token.typescale.body_small
            wrapMode: Text.WrapAnywhere
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: MD.Token.spacing.small
            visible: !runtime.busy

            MD.Button {
                visible: !root.available
                text: qsTr("Install Artitux %1").arg(runtime.targetVersion ?? "")
                icon.name: MD.Token.icon.download
                onClicked: runtime.installOrUpdate()
            }

            MD.Button {
                visible: root.available
                text: qsTr("Check requirements")
                icon.name: MD.Token.icon.fact_check
                onClicked: runtime.refresh()
            }

            MD.Button {
                visible: root.available
                mdState.type: MD.Enum.BtOutlined
                text: qsTr("Reinstall / update")
                onClicked: runtime.installOrUpdate()
            }

            MD.Button {
                visible: !root.available
                mdState.type: MD.Enum.BtOutlined
                text: qsTr("Check again")
                onClicked: runtime.refresh()
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: MD.Token.spacing.small
            visible: !!runtime.busy

            MD.Label {
                Layout.fillWidth: true
                text: qsTr("Working. You can keep using Sprout; this can take a while for the sysroot.")
                color: MD.Token.color.on_surface_variant
                typescale: MD.Token.typescale.body_small
                wrapMode: Text.WordWrap
            }

            MD.Button {
                visible: !(runtime.action ?? "").startsWith("kmod-")
                mdState.type: MD.Enum.BtText
                text: qsTr("Cancel")
                onClicked: runtime.cancel()
            }
        }

        MD.Label {
            Layout.fillWidth: true
            visible: root.available && !!runtime.version.length
            text: qsTr("Installed: Artitux %1 · %2").arg(runtime.version ?? "", runtime.wrapperPath ?? "")
            color: MD.Token.color.on_surface_variant
            typescale: MD.Token.typescale.body_small
            wrapMode: Text.WrapAnywhere
        }

        MD.Label {
            Layout.fillWidth: true
            visible: root.available && !runtime.checked && !runtime.busy && !root.hasChecks
            text: qsTr("Press Check requirements to test this machine. UMIP, CPUID faulting and XCR0 (VBS 2.0) may need the Artitux kernel module; see the setup guide.")
            color: MD.Token.color.on_surface_variant
            typescale: MD.Token.typescale.body_small
            wrapMode: Text.WordWrap
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: MD.Token.spacing.extra_small
            visible: root.hasChecks

            Repeater {
                model: runtime.checks ?? []

                RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: MD.Token.spacing.small

                    MD.Label {
                        Layout.preferredWidth: 96
                        text: modelData.name ?? ""
                        typescale: MD.Token.typescale.label_large
                    }

                    MD.Label {
                        Layout.preferredWidth: 64
                        text: modelData.status ?? ""
                        color: root.statusColor(modelData.status ?? "")
                        typescale: MD.Token.typescale.label_large
                    }

                    MD.Label {
                        Layout.fillWidth: true
                        text: modelData.detail ?? ""
                        color: MD.Token.color.on_surface_variant
                        typescale: MD.Token.typescale.body_small
                        wrapMode: Text.WrapAnywhere
                    }
                }
            }
        }

        MD.Label {
            Layout.fillWidth: true
            visible: root.available && runtime.checked && !runtime.ready
            text: qsTr("Some requirements need attention before Artitux can run games on this machine. VBS 2.0 releases may also need the kernel module and the generic sysroot on CachyOS AVX-512 builds.")
            color: MD.Token.color.error
            typescale: MD.Token.typescale.body_small
            wrapMode: Text.WordWrap
        }

        MD.Label {
            Layout.fillWidth: true
            visible: root.available && runtime.checked && runtime.ready && runtime.sysrootRecommended
            text: qsTr("VBS 2.0 games on this system need the private sysroot because the host libraries require AVX-512. Generate it once, and again after an NVIDIA driver update.")
            color: MD.Token.color.on_surface_variant
            typescale: MD.Token.typescale.body_small
            wrapMode: Text.WordWrap
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: MD.Token.spacing.small
            visible: root.available

            MD.Button {
                mdState.type: MD.Enum.BtOutlined
                enabled: !runtime.busy
                text: qsTr("Generate sysroot")
                onClicked: runtime.generateSysroot()
            }

            MD.Button {
                mdState.type: MD.Enum.BtText
                text: qsTr("Open Artitux setup guide")
                onClicked: Core.openExternalUrl("https://github.com/Lumice/artitux#requirements")
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: MD.Token.spacing.small

            MD.Label {
                Layout.fillWidth: true
                text: qsTr("Kernel module (UMIP / CPUID faulting / XCR0)")
                typescale: MD.Token.typescale.body_large
                wrapMode: Text.WordWrap
            }

            MD.Label {
                text: {
                    const state = runtime.kernelModuleState ?? "missing"
                    if (state === "loaded")
                        return qsTr("Loaded")
                    if (state === "installed")
                        return qsTr("Installed (not loaded)")
                    return qsTr("Not installed")
                }
                color: (runtime.kernelModuleState ?? "missing") === "missing"
                       ? MD.Token.color.on_surface_variant : MD.Token.color.primary
                typescale: MD.Token.typescale.label_large
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: MD.Token.spacing.small

            MD.Button {
                visible: (runtime.kernelModuleState ?? "missing") === "missing"
                enabled: !runtime.busy
                text: qsTr("Install kernel module")
                icon.name: MD.Token.icon.download
                onClicked: runtime.installKernelModule()
            }

            MD.Button {
                visible: (runtime.kernelModuleState ?? "missing") !== "missing"
                enabled: !runtime.busy
                mdState.type: MD.Enum.BtOutlined
                text: qsTr("Reinstall kernel module")
                onClicked: runtime.installKernelModule()
            }

            MD.Button {
                visible: (runtime.kernelModuleState ?? "missing") !== "missing"
                enabled: !runtime.busy
                mdState.type: MD.Enum.BtOutlined
                text: qsTr("Remove kernel module")
                onClicked: runtime.removeKernelModule()
            }
        }

        MD.Label {
            Layout.fillWidth: true
            text: qsTr("Installing the module downloads the pinned Artitux sources (verified by SHA-256), asks for administrator authorization with pkexec, builds it with DKMS for the current kernel and enables it at boot. It needs an x86_64 kernel with headers and DKMS. On Secure Boot systems, sign the module (MOK) or the kernel will refuse to load it.")
            color: MD.Token.color.on_surface_variant
            typescale: MD.Token.typescale.body_small
            wrapMode: Text.WordWrap
        }
    }
}
