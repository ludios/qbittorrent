/*
 * Bittorrent Client using Qt and libtorrent.
 * Copyright (C) 2015-2026  Vladimir Golovnev <glassez@yandex.ru>
 * Copyright (C) 2006  Christophe Dumez <chris@qbittorrent.org>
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

#include "guiaddtorrentmanager.h"

#include <QMessageBox>
#include <QScreen>

#include "base/bittorrent/session.h"
#include "base/bittorrent/torrentdescriptor.h"
#include "base/logger.h"
#include "base/net/downloadmanager.h"
#include "base/preferences.h"
#include "base/torrentfileguard.h"
#include "addnewtorrentdialog.h"
#include "interfaces/iguiapplication.h"
#include "mainwindow.h"
#include "raisedmessagebox.h"

namespace
{
    const int MAX_ADD_NEW_TORRENT_DIALOGS = 20;

    void adjustDialogGeometry(QWidget *dialog, const QWidget *parentWindow)
    {
        // It is preferable to place the dialog in the center of the parent window.
        // However, if it goes beyond the current screen, then move it so that it fits there
        // (or, if the dialog is larger than the current screen, at least make sure that
        // the upper/left coordinates of the dialog are inside it).

        QRect dialogGeometry = dialog->geometry();

        dialogGeometry.moveCenter(parentWindow->geometry().center());

        const QRect screenGeometry = parentWindow->screen()->availableGeometry();

        QPoint delta = screenGeometry.bottomRight() - dialogGeometry.bottomRight();
        if (delta.x() > 0)
            delta.setX(0);
        if (delta.y() > 0)
            delta.setY(0);
        dialogGeometry.translate(delta);

        const QPoint frameOffset {10, 40};
        delta = screenGeometry.topLeft() - dialogGeometry.topLeft() + frameOffset;
        if (delta.x() < 0)
            delta.setX(0);
        if (delta.y() < 0)
            delta.setY(0);
        dialogGeometry.translate(delta);

        dialog->setGeometry(dialogGeometry);
    }
}

GUIAddTorrentManager::GUIAddTorrentManager(IGUIApplication *app, BitTorrent::Session *session, QObject *parent)
    : GUIApplicationComponent(app, session, parent)
{
    connect(btSession(), &BitTorrent::Session::metadataDownloaded, this, &GUIAddTorrentManager::onMetadataDownloaded);
}

GUIAddTorrentManager::~GUIAddTorrentManager()
{
    // Rejecting a dialog releases the guard of its torrent file and removes the dialog from `m_dialogs`
    const QList<AddNewTorrentDialog *> dialogs = m_dialogs.values();
    for (AddNewTorrentDialog *dialog : dialogs)
    {
        dialog->reject();
        // `dialog` should be deleted here in order to avoid accessing
        // already deleted core components when deleting later
        delete dialog;
    }
}

void GUIAddTorrentManager::addTorrents(const QStringList &sources, const BitTorrent::AddTorrentParams &params, const AddTorrentOption option)
{
    if ((option == AddTorrentOption::SkipDialog)
            || ((option == AddTorrentOption::Default) && !Preferences::instance()->isAddNewTorrentDialogEnabled()))
    {
        for (const QString &source : sources)
            addTorrent(source, params);
        return;
    }

    // A torrent that is being downloaded from a URL may get a dialog once it is downloaded
    if ((m_dialogs.size() + m_downloadedTorrents.size() + m_admittedSourcesCount + sources.size()) > MAX_ADD_NEW_TORRENT_DIALOGS)
    {
        refuseTorrents(sources);
        return;
    }

    // processTorrent() may run an event loop (it asks about a torrent that is already present),
    // in which addTorrents() can be called again, so that call has to count the rest of `sources`
    m_admittedSourcesCount += sources.size();
    for (const QString &source : sources)
    {
        --m_admittedSourcesCount;
        addTorrentWithDialog(source, params);
    }
}

void GUIAddTorrentManager::addTorrentWithDialog(const QString &source, const BitTorrent::AddTorrentParams &params)
{
    // `source`: .torrent file path,  magnet URI or URL

    if (source.isEmpty())
        return;

    const auto *pref = Preferences::instance();

    if (Net::DownloadManager::hasSupportedScheme(source))
    {
        if (m_downloadedTorrents.contains(source))
            return;

        LogMsg(tr("Downloading torrent... Source: \"%1\"").arg(source));
        // Launch downloader
        Net::DownloadManager::instance()->download(Net::DownloadRequest(source).limit(pref->getTorrentFileSizeLimit())
                , pref->useProxyForGeneralPurposes(), this, &GUIAddTorrentManager::onDownloadFinished);
        m_downloadedTorrents[source] = params;

        return;
    }

    if (const auto parseResult = BitTorrent::TorrentDescriptor::parse(source))
    {
        processTorrent(source, parseResult.value(), params);
        return;
    }
    else if (source.startsWith(u"magnet:", Qt::CaseInsensitive))
    {
        handleAddTorrentFailed(source, parseResult.error());
        return;
    }

    const Path decodedPath {source.startsWith(u"file://", Qt::CaseInsensitive)
            ? QUrl::fromEncoded(source.toLocal8Bit()).toLocalFile() : source};
    if (const auto loadResult = BitTorrent::TorrentDescriptor::loadFromFile(decodedPath))
    {
        processTorrent(source, loadResult.value(), params, decodedPath);
    }
    else
    {
        handleAddTorrentFailed(decodedPath.toString(), loadResult.error());
    }
}

void GUIAddTorrentManager::refuseTorrents(const QStringList &sources)
{
    for (const QString &source : sources)
    {
        LogMsg(tr("Didn't add torrent, because too many \"Add new torrent\" dialogs would be open. Source: \"%1\"")
                .arg(source), Log::WARNING);
    }

    // One message box says how many torrents were refused since it was opened,
    // because the torrents may come one by one (e.g. each from its own command line)
    m_refusedTorrentsCount += sources.size();
    if (!m_refusedTorrentsMessageBox)
    {
        m_refusedTorrentsMessageBox = new QMessageBox(QMessageBox::Warning, tr("Torrents not added"), {}
                , QMessageBox::Ok, app()->mainWindow());
        m_refusedTorrentsMessageBox->setAttribute(Qt::WA_DeleteOnClose);
        // Not modal, so that the dialogs that are open can still be used and closed
        m_refusedTorrentsMessageBox->setModal(false);
        connect(m_refusedTorrentsMessageBox, &QDialog::finished, this, [this]
        {
            // The closed message box is deleted only later
            m_refusedTorrentsMessageBox.clear();
            m_refusedTorrentsCount = 0;
        });
    }

    m_refusedTorrentsMessageBox->setText(tr("qBittorrent opens at most %1 \"Add new torrent\" dialogs at a time."
            " Torrents that were not added because of that: %2. The execution log lists them.")
            .arg(MAX_ADD_NEW_TORRENT_DIALOGS).arg(m_refusedTorrentsCount));
    m_refusedTorrentsMessageBox->show();
    m_refusedTorrentsMessageBox->activateWindow();
    m_refusedTorrentsMessageBox->raise();
}

void GUIAddTorrentManager::onDownloadFinished(const Net::DownloadResult &result)
{
    const QString &source = result.url;
    const BitTorrent::AddTorrentParams addTorrentParams = m_downloadedTorrents.take(source);

    switch (result.status)
    {
    case Net::DownloadStatus::Success:
        if (const auto loadResult = BitTorrent::TorrentDescriptor::load(result.data))
            processTorrent(source, loadResult.value(), addTorrentParams);
        else
            handleAddTorrentFailed(source, loadResult.error());
        break;
    case Net::DownloadStatus::RedirectedToMagnet:
        if (const auto parseResult = BitTorrent::TorrentDescriptor::parse(result.magnetURI))
            processTorrent(source, parseResult.value(), addTorrentParams);
        else
            handleAddTorrentFailed(source, parseResult.error());
        break;
    default:
        handleAddTorrentFailed(source, result.errorString);
    }
}

void GUIAddTorrentManager::onMetadataDownloaded(const BitTorrent::TorrentInfo &metadata)
{
    Q_ASSERT(metadata.isValid());
    if (!metadata.isValid()) [[unlikely]]
        return;

    for (const auto &[infoHash, dialog] : asConst(m_dialogs).asKeyValueRange())
    {
        if (metadata.matchesInfoHash(infoHash))
            dialog->updateMetadata(metadata);
    }
}

void GUIAddTorrentManager::processTorrent(const QString &source, const BitTorrent::TorrentDescriptor &torrentDescr
        , const BitTorrent::AddTorrentParams &params, const Path &torrentFilePath)
{
    const bool hasMetadata = torrentDescr.info().has_value();
    const BitTorrent::InfoHash infoHash = torrentDescr.infoHash();

    if (AddNewTorrentDialog *dialog = m_dialogs.value(infoHash))
    {
        // The torrent file is left alone, since the dialog decides only about the file of its own source
        // (and a second guard of that source would replace the dialog's guard, which may delete the file then)
        if (hasMetadata)
            dialog->updateMetadata(*torrentDescr.info());

        dialog->setWindowState(dialog->windowState() & ~Qt::WindowMinimized);
        dialog->show();
        dialog->activateWindow();
        dialog->raise();
        return;
    }

    // Prevent showing the dialog if download is already present
    if (BitTorrent::Torrent *torrent = btSession()->findTorrent(infoHash))
    {
        // Deletes a torrent file on return, if set to delete the files of torrents that aren't added
        TorrentFileGuard torrentFileGuard {torrentFilePath};

        if (Preferences::instance()->confirmMergeTrackers())
        {
            if (hasMetadata)
            {
                // Trying to set metadata to existing torrent in case if it has none
                torrent->setMetadata(*torrentDescr.info());
            }

            const bool isPrivate = torrent->isPrivate() || (hasMetadata && torrentDescr.info()->isPrivate());
            const QString dialogCaption = tr("Torrent is already present");
            if (isPrivate)
            {
                // We cannot merge trackers for private torrent but we still notify user
                // about duplicate torrent if confirmation dialog is enabled.
                RaisedMessageBox::warning(app()->mainWindow(), dialogCaption
                        , tr("Trackers cannot be merged because it is a private torrent."));
            }
            else
            {
                const bool mergeTrackers = btSession()->isMergeTrackersEnabled();
                const QMessageBox::StandardButton btn = RaisedMessageBox::question(app()->mainWindow(), dialogCaption
                        , tr("Torrent '%1' is already in the transfer list. Do you want to merge trackers from new source?").arg(torrent->name())
                        , (QMessageBox::Yes | QMessageBox::No), (mergeTrackers ? QMessageBox::Yes : QMessageBox::No));
                // While the question was shown, the torrent may have been removed,
                // or its metadata may have arrived and made it private
                torrent = btSession()->findTorrent(infoHash);
                if ((btn == QMessageBox::Yes) && torrent && !torrent->isPrivate())
                {
                    torrent->addTrackers(torrentDescr.trackers());
                    torrent->addUrlSeeds(torrentDescr.urlSeeds());
                }
            }
        }
        else
        {
            handleDuplicateTorrent(source, torrentDescr, torrent);
        }

        // A message box runs an event loop, in which the torrent may have been removed. Then the file is kept,
        // as the user may still want to add it (and may have opened it again in a dialog already).
        if (!btSession()->findTorrent(infoHash))
            torrentFileGuard.setAutoRemove(false);

        return;
    }

    if (!hasMetadata)
        btSession()->downloadMetadata(torrentDescr);

#ifdef Q_OS_MACOS
    const bool attached = false;
#else
    const bool attached = Preferences::instance()->isAddNewTorrentDialogAttached();
#endif

    // By not setting a parent to the "AddNewTorrentDialog", all those dialogs
    // will be displayed on top and will not overlap with the main window.
    auto *dlg = new AddNewTorrentDialog(torrentDescr, params, (attached ? app()->mainWindow() : nullptr));
    // Qt::Window is required to avoid showing only two dialog on top (see #12852).
    // Also improves the general convenience of adding multiple torrents.
    if (!attached)
        dlg->setWindowFlags(Qt::Window);

    dlg->setAttribute(Qt::WA_DeleteOnClose);
    m_dialogs[infoHash] = dlg;
    if (!torrentFilePath.isEmpty())
        setTorrentFileGuard(source, std::make_shared<TorrentFileGuard>(torrentFilePath));
    connect(dlg, &AddNewTorrentDialog::torrentAccepted, this
            , [this, source, dlg](const BitTorrent::TorrentDescriptor &torrentDescr, const BitTorrent::AddTorrentParams &addTorrentParams)
    {
        if (dlg->isDoNotDeleteTorrentChecked())
        {
            if (auto torrentFileGuard = releaseTorrentFileGuard(source))
                torrentFileGuard->setAutoRemove(false);
        }

        // The guard is released when the session has added the torrent (or failed to), or now if it refuses it
        if (!addTorrentToSession(source, torrentDescr, addTorrentParams))
            releaseTorrentFileGuard(source);
    });
    connect(dlg, &AddNewTorrentDialog::torrentRejected, this, [this, source, dlg]
    {
        auto torrentFileGuard = releaseTorrentFileGuard(source);
        if (torrentFileGuard && dlg->isDoNotDeleteTorrentChecked())
            torrentFileGuard->setAutoRemove(false);
    });
    connect(dlg, &QDialog::finished, this, [this, infoHash]
    {
        m_dialogs.remove(infoHash);
    });

    adjustDialogGeometry(dlg, app()->mainWindow());
    dlg->show();
}
