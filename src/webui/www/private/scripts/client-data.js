/*
 * Bittorrent Client using Qt and libtorrent.
 * Copyright (C) 2025 Thomas Piccirello <thomas@piccirello.com>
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
window.qBittorrent.ClientData ??= (() => {
    const exports = () => {
        return new ClientData();
    };

    // this is exposed as a singleton
    class ClientData {
        /**
         * @type Map<string, any>
         */
        #cache = new Map();

        #keyPrefix = "qbt_";

        /**
         * Whether load() succeeded. Until it has, a write could only replace the stored data
         * with what this page assumed in its absence, so no data is sent.
         */
        #loaded = false;

        /**
         * The data of the write that hasn't been sent yet, or null when there is no such write
         * @type Record<string, any> | null
         */
        #unsentData = null;

        /**
         * The last write that was queued
         * @type Promise<void>
         */
        #lastWrite = Promise.resolve();

        #addKeyPrefix(data) {
            return Object.fromEntries(Object.entries(data).map(([key, value]) => ([`${this.#keyPrefix}${key}`, value])));
        }

        /**
         * @param {Record<string, any>} data
         */
        async #set(data) {
            data = this.#addKeyPrefix(data);
            await fetch("api/v2/clientdata/store", {
                    method: "POST",
                    body: new URLSearchParams({
                        data: JSON.stringify(data)
                    })
                })
                .then((response) => {
                    if (!response.ok)
                        throw new Error("Failed to store client data");
                });
        }

        /**
         * @param {string} key
         * @returns {any}
         */
        get(key) {
            return this.#cache.get(key);
        }

        async load() {
            const response = await fetch("api/v2/clientdata/load", {
                method: "GET",
                cache: "no-store"
            });
            if (!response.ok)
                throw new Error("Failed to load client data");

            for (const [key, value] of Object.entries(await response.json())) {
                if (key.startsWith(this.#keyPrefix))
                    this.#cache.set(key.substring(this.#keyPrefix.length), value);
            }
            this.#loaded = true;
        }

        /**
         * Puts the data in the cache right away, and stores it on the server.
         * The data of all the calls that are made before a write starts is sent in that one write,
         * and a write starts only after the previous one has settled,
         * so that the server gets the values in the order that they were set.
         * @param {Record<string, any>} data
         * @returns {Promise<void>} settles when the write of the data has settled
         */
        set(data) {
            for (const [key, value] of Object.entries(data))
                this.#cache.set(key, value);
            if (!this.#loaded)
                return Promise.reject(new Error("Client data wasn't loaded, so it isn't stored either"));

            if (this.#unsentData === null) {
                this.#unsentData = {};
                this.#lastWrite = this.#lastWrite
                    .catch(() => {})
                    .then(() => {
                        const unsentData = this.#unsentData;
                        this.#unsentData = null;
                        return this.#set(unsentData);
                    });
            }
            Object.assign(this.#unsentData, data);
            return this.#lastWrite;
        }
    }

    return exports();
})();
Object.freeze(window.qBittorrent.ClientData);
