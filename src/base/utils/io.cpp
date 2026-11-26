/*
 * Bittorrent Client using Qt and libtorrent.
 * Copyright (C) 2020  Mike Tzou (Chocobo1)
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

#include "io.h"

#include <QtSystemDetection>

#include <cerrno>
#include <filesystem>
#include <limits>
#include <system_error>
#include <utility>

#ifdef Q_OS_LINUX
#include <fcntl.h>
#include <unistd.h>
#endif

#include <libtorrent/bencode.hpp>
#include <libtorrent/entry.hpp>

#include <QCoreApplication>
#include <QByteArray>
#include <QFile>
#include <QFileDevice>
#include <QSaveFile>
#include <QString>
#include <QTemporaryFile>

#include "base/global.h"
#include "base/path.h"
#include "base/utils/fs.h"

namespace
{
    bool writeData(QFileDevice &file, const QByteArray &data)
    {
        return (file.write(data) == data.size());
    }

    bool writeData(QFileDevice &file, const lt::entry &data)
    {
        const int bencodedDataSize = lt::bencode(Utils::IO::FileDeviceOutputIterator {file}, data);
        return (file.size() == bencodedDataSize);
    }

#ifdef Q_OS_LINUX
    // A batch with fewer saves than this doesn't call syncfs(). syncfs() takes about as long as
    // one fdatasync() when the batch's files are all that is unwritten, but it also waits for
    // the other unwritten data of the filesystem.
    const qsizetype FILESYSTEM_SYNC_THRESHOLD = 16;
    // A batch with this many saves is flushed. That limits the space that the temporary files
    // take, and the number of saves that are lost if the program is killed.
    const qsizetype MAX_BATCH_SIZE = 4096;

    Path tempPathOf(const Path &path)
    {
        return (path + u".tmp");
    }

    template <typename SyncFunc>
    bool syncPath(const Path &path, const SyncFunc syncFunc)
    {
        const int fd = ::open(QFile::encodeName(path.data()).constData(), (O_RDONLY | O_CLOEXEC));
        if (fd < 0)
            return false;

        const bool isSynced = (syncFunc(fd) == 0);
        const int syncError = errno;
        ::close(fd);
        errno = syncError;
        return isSynced;
    }
#endif
}

Utils::IO::FileDeviceOutputIterator::FileDeviceOutputIterator(QFileDevice &device, const int bufferSize)
    : m_device {&device}
    , m_buffer {std::make_shared<QByteArray>()}
    , m_bufferSize {bufferSize}
{
    m_buffer->reserve(bufferSize);
}

Utils::IO::FileDeviceOutputIterator::~FileDeviceOutputIterator()
{
    if (m_buffer.use_count() == 1)
    {
        if (m_device->error() == QFileDevice::NoError)
            m_device->write(*m_buffer);
        m_buffer->clear();
    }
}

Utils::IO::FileDeviceOutputIterator &Utils::IO::FileDeviceOutputIterator::operator=(const char c)
{
    m_buffer->append(c);
    if (m_buffer->size() >= m_bufferSize)
    {
        if (m_device->error() == QFileDevice::NoError)
            m_device->write(*m_buffer);
        m_buffer->clear();
    }
    return *this;
}

nonstd::expected<QByteArray, Utils::IO::ReadError> Utils::IO::readFile(const Path &path, const qint64 maxSize, const QIODevice::OpenMode additionalMode)
{
    QFile file {path.data()};
    if (!file.open(QIODevice::ReadOnly | additionalMode))
    {
        const QString message = QCoreApplication::translate("Utils::IO", "File open error. File: \"%1\". Error: \"%2\"")
            .arg(file.fileName(), file.errorString());
        return nonstd::make_unexpected(ReadError {ReadError::NotExist, message});
    }

    const qint64 fileSize = file.size();
    if ((maxSize >= 0) && (fileSize > maxSize))
    {
        const QString message = QCoreApplication::translate("Utils::IO", "File size exceeds limit. File: \"%1\". File size: %2. Size limit: %3")
            .arg(file.fileName(), QString::number(fileSize), QString::number(maxSize));
        return nonstd::make_unexpected(ReadError {ReadError::ExceedSize, message});
    }
    if (!std::in_range<qsizetype>(fileSize))
    {
        const QString message = QCoreApplication::translate("Utils::IO", "File size exceeds data size limit. File: \"%1\". File size: %2. Array limit: %3")
            .arg(file.fileName(), QString::number(fileSize), QString::number(std::numeric_limits<qsizetype>::max()));
        return nonstd::make_unexpected(ReadError {ReadError::ExceedSize, message});
    }

    QByteArray ret {static_cast<qsizetype>(fileSize), Qt::Uninitialized};
    const qint64 actualSize = file.read(ret.data(), fileSize);

    if (actualSize < 0)
    {
        const QString message = QCoreApplication::translate("Utils::IO", "File read error. File: \"%1\". Error: \"%2\"")
            .arg(file.fileName(), file.errorString());
        return nonstd::make_unexpected(ReadError {ReadError::Failed, message});
    }

    if (actualSize < fileSize)
    {
        // `QIODevice::Text` will convert CRLF to LF on-the-fly and affects return value
        // of `qint64 QIODevice::read(char *data, qint64 maxSize)`
        if (additionalMode.testFlag(QIODevice::Text))
        {
            ret.truncate(actualSize);
        }
        else
        {
            const QString message = QCoreApplication::translate("Utils::IO", "Read size mismatch. File: \"%1\". Expected: %2. Actual: %3")
                .arg(file.fileName(), QString::number(fileSize), QString::number(actualSize));
            return nonstd::make_unexpected(ReadError {ReadError::SizeMismatch, message});
        }
    }

    return ret;
}

nonstd::expected<void, QString> Utils::IO::saveToFile(const Path &path, const QByteArray &data)
{
    if (const Path parentPath = path.parentPath(); !parentPath.isEmpty())
        Utils::Fs::mkpath(parentPath);
    QSaveFile file {path.data()};
    if (!file.open(QIODevice::WriteOnly) || !writeData(file, data) || !file.flush() || !file.commit())
        return nonstd::make_unexpected(file.errorString());
    return {};
}

nonstd::expected<void, QString> Utils::IO::saveToFile(const Path &path, const lt::entry &data)
{
    QSaveFile file {path.data()};
    if (!file.open(QIODevice::WriteOnly) || !writeData(file, data) || !file.flush() || !file.commit())
        return nonstd::make_unexpected(file.errorString());
    return {};
}

nonstd::expected<Path, QString> Utils::IO::saveToTempFile(const QByteArray &data)
{
    QTemporaryFile file {(Utils::Fs::tempPath() / Path(u"file_"_s)).data()};
    if (!file.open() || (file.write(data) != data.length()) || !file.flush())
        return nonstd::make_unexpected(file.errorString());

    file.setAutoRemove(false);
    return Path(file.fileName());
}

nonstd::expected<Path, QString> Utils::IO::saveToTempFile(const lt::entry &data)
{
    QTemporaryFile file {(Utils::Fs::tempPath() / Path(u"file_"_s)).data()};
    if (!file.open())
        return nonstd::make_unexpected(file.errorString());

    const int bencodedDataSize = lt::bencode(Utils::IO::FileDeviceOutputIterator {file}, data);
    if ((file.size() != bencodedDataSize) || !file.flush())
        return nonstd::make_unexpected(file.errorString());

    file.setAutoRemove(false);
    return Path(file.fileName());
}

Utils::IO::SaveBatch::~SaveBatch()
{
    flush();
}

nonstd::expected<void, QString> Utils::IO::SaveBatch::save(const Path &path, const QByteArray &data)
{
#ifdef Q_OS_LINUX
    // as saveToFile() does
    if (const Path parentPath = path.parentPath(); !parentPath.isEmpty())
        Utils::Fs::mkpath(parentPath);
#endif
    return doSave(path, data);
}

nonstd::expected<void, QString> Utils::IO::SaveBatch::save(const Path &path, const lt::entry &data)
{
    return doSave(path, data);
}

template <typename Data>
nonstd::expected<void, QString> Utils::IO::SaveBatch::doSave(const Path &path, const Data &data)
{
#ifdef Q_OS_LINUX
    // Only the last save of a path counts, and it writes the same temporary file
    if (const auto it = m_saveIndexes.constFind(path); it != m_saveIndexes.cend())
    {
        m_operations[*it].type = OperationType::None;
        m_saveIndexes.erase(it);
    }

    QFile file {tempPathOf(path).data()};
    bool isWritten = file.open(QIODevice::WriteOnly) && writeData(file, data) && file.flush();
    if (isWritten)
    {
        // As QSaveFile does, keep the permissions of the file that this one replaces
        if (const QFile::Permissions permissions = QFile::permissions(path.data()); permissions != QFile::Permissions())
            file.setPermissions(permissions);

        file.close();
        isWritten = (file.error() == QFileDevice::NoError);
    }

    if (!isWritten)
    {
        const QString error = file.errorString();
        file.remove();
        return nonstd::make_unexpected(error);
    }

    m_saveIndexes.insert(path, m_operations.size());
    m_operations.append({path, OperationType::Save});
    if (m_saveIndexes.size() >= MAX_BATCH_SIZE)
        flush();

    return {};
#else
    return saveToFile(path, data);
#endif
}

void Utils::IO::SaveBatch::remove(const Path &path)
{
#ifdef Q_OS_LINUX
    if (const auto it = m_saveIndexes.constFind(path); it != m_saveIndexes.cend())
    {
        m_operations[*it].type = OperationType::None;
        m_saveIndexes.erase(it);
    }

    // of the save that is no longer to be done, or of one that was never completed
    Utils::Fs::removeFile(tempPathOf(path));
    m_operations.append({path, OperationType::Remove});
#else
    Utils::Fs::removeFile(path);
#endif
}

QList<Utils::IO::SaveBatch::Error> Utils::IO::SaveBatch::commit()
{
    flush();
    return std::exchange(m_errors, {});
}

void Utils::IO::SaveBatch::flush()
{
#ifdef Q_OS_LINUX
    // syncfs() writes the data of all the saved files at once. It only makes the fdatasync()
    // of each file below fast: some filesystems (FUSE) and old kernels return from it without
    // error when the data isn't on disk. The saved files are nearly always in one filesystem.
    if (m_saveIndexes.size() >= FILESYSTEM_SYNC_THRESHOLD)
        syncPath(m_saveIndexes.constBegin().key().parentPath(), ::syncfs);

    for (const Operation &operation : asConst(m_operations))
    {
        if (operation.type == OperationType::Remove)
            Utils::Fs::removeFile(operation.path);

        if (operation.type != OperationType::Save)
            continue;

        // A file must not replace the previous one before its data is on disk: after a crash,
        // the file could otherwise be empty
        const Path tempPath = tempPathOf(operation.path);
        std::error_code error;
        if (!syncPath(tempPath, ::fdatasync))
            error = {errno, std::generic_category()};
        else
            std::filesystem::rename(tempPath.toStdFsPath(), operation.path.toStdFsPath(), error);

        if (error)
        {
            m_errors.append({operation.path, QString::fromLocal8Bit(error.message().c_str())});
            Utils::Fs::removeFile(tempPath);
        }
    }

    m_operations.clear();
    m_saveIndexes.clear();
#endif
}
