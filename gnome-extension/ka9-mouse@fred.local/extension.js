import GObject from 'gi://GObject';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import * as PopupMenu from 'resource:///org/gnome/shell/ui/popupMenu.js';
import * as QuickSettings from 'resource:///org/gnome/shell/ui/quickSettings.js';
import { Extension } from 'resource:///org/gnome/shell/extensions/extension.js';

const CFG_SERVICE_UUID = '7b3e0001-8c4a-4b1e-9d2f-4b9a8e1c0001';
const DEVICE_NAME = 'KA9 BLE Mouse';

function findConfiguratorBinary() {
    const candidates = [
        GLib.build_filenamev([GLib.get_home_dir(), '.local', 'bin', 'ka9-mouse-config']),
        '/usr/local/bin/ka9-mouse-config',
    ];
    for (const path of candidates) {
        if (GLib.file_test(path, GLib.FileTest.IS_EXECUTABLE))
            return path;
    }
    return GLib.find_program_in_path('ka9-mouse-config');
}

const Ka9MouseToggle = GObject.registerClass(
class Ka9MouseToggle extends QuickSettings.QuickMenuToggle {
    _init() {
        super._init({
            title: 'KA9 Mouse',
            subtitle: 'Checking...',
            iconName: 'input-mouse-symbolic',
            toggleMode: false,
        });

        this._devicePath = null;
        this._connected = false;
        this._address = '';

        this.menu.setHeader('input-mouse-symbolic', 'KA9 BLE Mouse', 'Bluetooth Optical Mouse');

        this._statusItem = new PopupMenu.PopupMenuItem('Status: Checking...', { reactive: false });
        this.menu.addMenuItem(this._statusItem);
        this.menu.addMenuItem(new PopupMenu.PopupSeparatorMenuItem());

        this._openItem = new PopupMenu.PopupMenuItem('Open KA9 Mouse Settings');
        this._openItem.connect('activate', () => this._launchConfigurator());
        this.menu.addMenuItem(this._openItem);

        this._connItem = new PopupMenu.PopupMenuItem('Connect');
        this._connItem.connect('activate', () => this._toggleBleConnection());
        this.menu.addMenuItem(this._connItem);

        this._refreshItem = new PopupMenu.PopupMenuItem('Refresh Status');
        this._refreshItem.connect('activate', () => this.refreshStatus());
        this.menu.addMenuItem(this._refreshItem);

        this.connect('clicked', () => this._launchConfigurator());

        this._dbusSignalId = Gio.DBus.system.signal_subscribe(
            'org.bluez',
            'org.freedesktop.DBus.Properties',
            'PropertiesChanged',
            null,
            'org.bluez.Device1',
            Gio.DBusSignalFlags.NONE,
            (_conn, _sender, path) => {
                if (!this._devicePath || path === this._devicePath)
                    this.refreshStatus();
            }
        );

        this._ifaceAddedId = Gio.DBus.system.signal_subscribe(
            'org.bluez',
            'org.freedesktop.DBus.ObjectManager',
            'InterfacesAdded',
            '/',
            null,
            Gio.DBusSignalFlags.NONE,
            () => this.refreshStatus()
        );

        this.refreshStatus();
    }

    _launchConfigurator() {
        Main.panel.closeQuickSettings();
        const bin = findConfiguratorBinary();
        if (bin) {
            try {
                Gio.Subprocess.new([bin], Gio.SubprocessFlags.NONE);
                return;
            } catch (_e) {
                // Fall back to desktop launcher
            }
        }
        const desktop = Gio.DesktopAppInfo.new('ka9-mouse-config.desktop');
        if (desktop)
            desktop.launch([], null);
    }

    _toggleBleConnection() {
        if (!this._devicePath)
            return;
        const method = this._connected ? 'Disconnect' : 'Connect';
        this.subtitle = this._connected ? 'Disconnecting...' : 'Connecting...';
        Gio.DBus.system.call(
            'org.bluez',
            this._devicePath,
            'org.bluez.Device1',
            method,
            null,
            null,
            Gio.DBusCallFlags.NONE,
            10000,
            null,
            (_conn, res) => {
                try {
                    Gio.DBus.system.call_finish(res);
                } catch (_e) {
                    // Status refresh will reflect actual state
                }
                this.refreshStatus();
            }
        );
    }

    refreshStatus() {
        Gio.DBus.system.call(
            'org.bluez',
            '/',
            'org.freedesktop.DBus.ObjectManager',
            'GetManagedObjects',
            null,
            new GLib.VariantType('(a{oa{sa{sv}}})'),
            Gio.DBusCallFlags.NONE,
            3000,
            null,
            (_conn, res) => {
                try {
                    const reply = Gio.DBus.system.call_finish(res);
                    const [objects] = reply.recursiveUnpack();
                    this._applyBluezObjects(objects);
                } catch (_e) {
                    this._setNotFound();
                }
            }
        );
    }

    _applyBluezObjects(objects) {
        let foundPath = null;
        let foundProps = null;

        for (const [path, ifaces] of Object.entries(objects)) {
            const dev = ifaces['org.bluez.Device1'];
            if (!dev)
                continue;
            const uuids = dev['UUIDs'] ?? [];
            const name = dev['Name'] ?? '';
            if (uuids.some((u) => u.toLowerCase() === CFG_SERVICE_UUID) || name === DEVICE_NAME) {
                foundPath = path;
                foundProps = dev;
                break;
            }
        }

        if (!foundPath || !foundProps) {
            this._setNotFound();
            return;
        }

        this._devicePath = foundPath;
        this._connected = Boolean(foundProps['Connected']);
        this._address = String(foundProps['Address'] ?? '');
        const devName = String(foundProps['Name'] ?? DEVICE_NAME);

        this.checked = this._connected;
        this.subtitle = this._connected ? `${devName} • Connected` : `${devName} • Disconnected`;
        this.menu.setHeader('input-mouse-symbolic', devName, this._address || 'Bluetooth Optical Mouse');
        this._statusItem.label.text = this._connected
            ? `Status: Connected (${this._address})`
            : `Status: Disconnected (${this._address})`;
        this._connItem.label.text = this._connected ? 'Disconnect' : 'Connect';
        this._connItem.reactive = true;
    }

    _setNotFound() {
        this._devicePath = null;
        this._connected = false;
        this._address = '';
        this.checked = false;
        this.subtitle = 'Not Paired';
        this._statusItem.label.text = 'Status: Not paired in BlueZ';
        this._connItem.label.text = 'Connect';
        this._connItem.reactive = false;
    }

    destroy() {
        if (this._dbusSignalId) {
            Gio.DBus.system.signal_unsubscribe(this._dbusSignalId);
            this._dbusSignalId = 0;
        }
        if (this._ifaceAddedId) {
            Gio.DBus.system.signal_unsubscribe(this._ifaceAddedId);
            this._ifaceAddedId = 0;
        }
        super.destroy();
    }
});

const Ka9MouseIndicator = GObject.registerClass(
class Ka9MouseIndicator extends QuickSettings.SystemIndicator {
    _init() {
        super._init();
        this._toggle = new Ka9MouseToggle();
        this.quickSettingsItems.push(this._toggle);
    }

    destroy() {
        this.quickSettingsItems.forEach((item) => item.destroy());
        super.destroy();
    }
});

export default class Ka9MouseExtension extends Extension {
    enable() {
        this._indicator = new Ka9MouseIndicator();
        Main.panel.statusArea.quickSettings.addExternalIndicator(this._indicator);
    }

    disable() {
        if (this._indicator) {
            this._indicator.destroy();
            this._indicator = null;
        }
    }
}
