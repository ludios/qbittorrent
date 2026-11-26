/*
 * Bittorrent Client using Qt and libtorrent.
 * Copyright (C) 2015-2022  Vladimir Golovnev <glassez@yandex.ru>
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

#include "resumedatastorage.h"

#include <utility>

#include <QList>
#include <QMetaObject>
#include <QMutexLocker>
#include <QThread>

const int TORRENTIDLIST_TYPEID = qRegisterMetaType<QList<BitTorrent::TorrentID>>();

BitTorrent::ResumeDataStorage::ResumeDataStorage(const Path &path, QObject *parent)
    : QObject(parent)
    , m_path {path}
{
}

Path BitTorrent::ResumeDataStorage::path() const
{
    return m_path;
}

void BitTorrent::ResumeDataStorage::loadAll()
{
    Q_ASSERT(!m_loadingThread);

    m_loadedResumeData.reserve(1024);

    m_loadingThread = QThread::create([this, stopToken = m_loadingStopSource.get_token()]()
    {
        doLoadAll(stopToken);
    });
    m_loadingThread->setObjectName("ResumeDataStorage::loadAll loadingThread");
    m_loadingThread->setParent(this);
    m_loadingThread->start();
}

void BitTorrent::ResumeDataStorage::stopLoading()
{
    if (!m_loadingThread)
        return;

    m_loadingStopSource.request_stop();
    m_loadingThread->wait();
}

QList<BitTorrent::LoadedResumeData> BitTorrent::ResumeDataStorage::fetchLoadedResumeData() const
{
    const QMutexLocker locker {&m_loadedResumeDataMutex};

    // QList::clear() would leave it with room for as many elements as it had,
    // which this storage would keep for as long as it exists
    return std::exchange(m_loadedResumeData, {});
}

void BitTorrent::ResumeDataStorage::onResumeDataLoaded(const TorrentID &torrentID, LoadResumeDataResult loadResumeDataResult) const
{
    bool wasEmpty = false;
    {
        const QMutexLocker locker {&m_loadedResumeDataMutex};
        wasEmpty = m_loadedResumeData.isEmpty();
        m_loadedResumeData.append({.torrentID = torrentID, .result = std::move(loadResumeDataResult)});
    }

    // fetchLoadedResumeData() takes the whole list, so rather than queueing an event for
    // each torrent, emit the signal only when appending to an empty list
    if (wasEmpty)
        emit const_cast<ResumeDataStorage *>(this)->resumeDataLoaded();
}
