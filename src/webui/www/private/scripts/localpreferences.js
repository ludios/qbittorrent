/*
 * Bittorrent Client using Qt and libtorrent.
 * Copyright (C) 2025  Mike Tzou (Chocobo1)
 * Copyright (C) 2019  Thomas Piccirello <thomas@piccirello.com>
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 *
 * In addition, as a special exception, the copyright holders give permission to
 * link this program with the OpenSSL project's "OpenSSL" library (or with
 * modified versions of it that use the same license as the "OpenSSL" library),
 * and distribute the linked executables. You must obey the GNU General Public
 * License in all respects for all of the code used other than "OpenSSL".  If you
 * modify file(s), you may extend this exception to your version of the file(s),
 * but you are not obligated to do so. If you do not wish to do so, delete this
 * exception statement from your version.
 */

"use strict";

window.qBittorrent ??= {};
window.qBittorrent.LocalPreferences ??= (() => {
    const exports = () => {
        return {
            LocalPreferences: LocalPreferences
        };
    };

    // The WebUI's preferences that have string values, as they had when localStorage kept them.
    // They are kept on the server through ClientData, so that every browser gets the same ones.
    class LocalPreferences {
        #clientData = window.qBittorrent.ClientData ?? window.parent.qBittorrent.ClientData;

        get(key, defaultValue = null) {
            return this.#clientData.get(key) ?? defaultValue;
        }

        // Rendering sets many preferences to the values that they already have (such as each category's collapsed state).
        // Sending such a value could only overwrite what another browser stored since, so it isn't sent.

        set(key, value) {
            value = String(value);
            if (this.#clientData.get(key) !== value) {
                this.#clientData.set({
                    [key]: value
                }).catch(console.error);
            }
        }

        remove(key) {
            if ((this.#clientData.get(key) ?? null) !== null) {
                this.#clientData.set({
                    [key]: null
                }).catch(console.error);
            }
        }
    }

    return exports();
})();
Object.freeze(window.qBittorrent.LocalPreferences);
