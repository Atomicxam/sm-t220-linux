import Gio from 'gi://Gio';
import GObject from 'gi://GObject';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';
import {QuickToggle, SystemIndicator} from 'resource:///org/gnome/shell/ui/quickSettings.js';

const Toggle = GObject.registerClass(class Toggle extends QuickToggle {
    constructor() {
        super({title: 'GPS', iconName: 'find-location-symbolic', toggleMode: true});
        this._settings = new Gio.Settings({schema_id: 'org.gnome.system.location'});
        this._settings.bind('enabled', this, 'checked', Gio.SettingsBindFlags.DEFAULT);
    }
});

export default class GpsExtension extends Extension {
    enable() {
        this._ind = new SystemIndicator();
        this._ind.quickSettingsItems.push(new Toggle());
        Main.panel.statusArea.quickSettings.addExternalIndicator(this._ind);
    }

    disable() {
        this._ind.quickSettingsItems.forEach(i => i.destroy());
        this._ind.destroy();
        this._ind = null;
    }
}
