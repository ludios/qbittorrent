/*
 * Bittorrent Client using Qt and libtorrent.
 * Copyright (C) 2023  Mike Tzou (Chocobo1)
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

#include <libtorrent/entry.hpp>

#include <QtSystemDetection>
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QObject>
#include <QStringList>
#include <QTemporaryDir>
#include <QTest>

#include "base/global.h"
#include "base/path.h"
#include "base/utils/io.h"

class TestUtilsIO final : public QObject
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(TestUtilsIO)

public:
    TestUtilsIO() = default;

private slots:
    void testReadFile() const
    {
        const Path testFolder = Path(QString::fromUtf8(__FILE__)).parentPath() / Path(u"testdata"_s);

        const Path size10File = testFolder / Path(u"size10.txt"_s);
        const QByteArray size10Data = QByteArrayLiteral("123456789\n");

        {
            const auto readResult = Utils::IO::readFile(size10File, 0);
            QCOMPARE(readResult.has_value(), false);
            QCOMPARE(readResult.error().status, Utils::IO::ReadError::ExceedSize);
            QCOMPARE(readResult.error().message.isEmpty(), false);
        }
        {
            const auto readResult = Utils::IO::readFile(size10File, 9);
            QCOMPARE(readResult.has_value(), false);
            QCOMPARE(readResult.error().status, Utils::IO::ReadError::ExceedSize);
            QCOMPARE(readResult.error().message.isEmpty(), false);
        }
        {
            const auto readResult = Utils::IO::readFile(size10File, 10);
            QCOMPARE(readResult.has_value(), true);
            QCOMPARE(readResult.value(), size10Data);
        }
        {
            const auto readResult = Utils::IO::readFile(size10File, 11);
            QCOMPARE(readResult.has_value(), true);
            QCOMPARE(readResult.value(), size10Data);
        }
        {
            const auto readResult = Utils::IO::readFile(size10File, -1);
            QCOMPARE(readResult.has_value(), true);
            QCOMPARE(readResult.value(), size10Data);
        }

        {
            const Path crlfFile = testFolder / Path(u"crlf.txt"_s);
            const auto readResult = Utils::IO::readFile(crlfFile, -1, QIODevice::Text);
            QCOMPARE(readResult.has_value(), true);
            QCOMPARE(readResult.value(), "\n\n");
        }

        {
            const Path nonExistFile = testFolder / Path(u".non_existent_file_1234"_s);
            const auto readResult = Utils::IO::readFile(nonExistFile, 1);
            QCOMPARE(readResult.has_value(), false);
            QCOMPARE(readResult.error().status, Utils::IO::ReadError::NotExist);
            QCOMPARE(readResult.error().message.isEmpty(), false);
        }

#ifdef Q_OS_UNIX
        {
            const auto readResult = Utils::IO::readFile(Path(u"/dev/null"_s), 10);
            QCOMPARE(readResult.has_value(), true);
            QCOMPARE(readResult.value().length(), 0);
        }
        {
            const auto readResult = Utils::IO::readFile(Path(u"/dev/null"_s), -1);
            QCOMPARE(readResult.has_value(), true);
            QCOMPARE(readResult.value().length(), 0);
        }

        {
            const auto readResult = Utils::IO::readFile(Path(u"/dev/zero"_s), 10);
            QCOMPARE(readResult.has_value(), true);
            QCOMPARE(readResult.value().length(), 0);
        }
        {
            const auto readResult = Utils::IO::readFile(Path(u"/dev/zero"_s), -1);
            QCOMPARE(readResult.has_value(), true);
            QCOMPARE(readResult.value().length(), 0);
        }
#endif
    }

    void testSaveBatch() const
    {
        const QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const Path dir {tempDir.path()};

        const auto contentOf = [&dir](const QString &name) -> QByteArray
        {
            const auto readResult = Utils::IO::readFile((dir / Path(name)), -1);
            return readResult ? readResult.value() : QByteArrayLiteral("<unreadable>");
        };
        const auto fileNames = [&tempDir]() -> QStringList
        {
            return QDir(tempDir.path()).entryList(QDir::Files, QDir::Name);
        };

        Utils::IO::SaveBatch batch;

        // a saved file has its data, and no other file is left behind
        QVERIFY(batch.save((dir / Path(u"a"_s)), QByteArrayLiteral("1")));
        QVERIFY(batch.save((dir / Path(u"b"_s)), lt::entry(lt::entry::dictionary_type {{"key", lt::entry(7)}})));
        QVERIFY(batch.commit().isEmpty());
        QCOMPARE(contentOf(u"a"_s), QByteArrayLiteral("1"));
        QCOMPARE(contentOf(u"b"_s), QByteArrayLiteral("d3:keyi7ee"));
        QCOMPARE(fileNames(), QStringList({u"a"_s, u"b"_s}));

        // a file can be committed more than once, and saved twice in one batch
        QVERIFY(batch.save((dir / Path(u"a"_s)), QByteArrayLiteral("2")));
        QVERIFY(batch.save((dir / Path(u"a"_s)), QByteArrayLiteral("3")));
        QVERIFY(batch.commit().isEmpty());
        QCOMPARE(contentOf(u"a"_s), QByteArrayLiteral("3"));

        // saves and removals of one file are done in the order in which they were requested
        QVERIFY(batch.save((dir / Path(u"a"_s)), QByteArrayLiteral("4")));
        batch.remove(dir / Path(u"a"_s));
        batch.remove(dir / Path(u"b"_s));
        QVERIFY(batch.save((dir / Path(u"b"_s)), QByteArrayLiteral("5")));
        batch.remove(dir / Path(u"missing"_s));
        QVERIFY(batch.commit().isEmpty());
        QCOMPARE(contentOf(u"b"_s), QByteArrayLiteral("5"));
        QCOMPARE(fileNames(), QStringList({u"b"_s}));

        // a batch can have many files
        QStringList manyNames;
        for (int i = 1000; i < 6000; ++i)
        {
            const QString name = QString::number(i);
            manyNames.append(name);
            QVERIFY(batch.save((dir / Path(name)), name.toLatin1()));
        }
        batch.remove(dir / Path(u"b"_s));
        QVERIFY(batch.commit().isEmpty());
        QCOMPARE(fileNames(), manyNames);
        for (const QString &name : asConst(manyNames))
            QCOMPARE(contentOf(name), name.toLatin1());

        // a file that can't be written is an error, and doesn't keep the others from being saved
        QVERIFY(!batch.save((dir / Path(u"missing/c"_s)), lt::entry(1)));
        QVERIFY(batch.save((dir / Path(u"c"_s)), QByteArrayLiteral("6")));
        QVERIFY(batch.commit().isEmpty());
        QCOMPARE(contentOf(u"c"_s), QByteArrayLiteral("6"));
        QCOMPARE(fileNames(), (manyNames + QStringList({u"c"_s})));

        // a batch that is destroyed completes its saves and removals
        {
            Utils::IO::SaveBatch otherBatch;
            QVERIFY(otherBatch.save((dir / Path(u"d"_s)), QByteArrayLiteral("7")));
            otherBatch.remove(dir / Path(u"c"_s));
        }
        QCOMPARE(contentOf(u"d"_s), QByteArrayLiteral("7"));
        QCOMPARE(fileNames(), (manyNames + QStringList({u"d"_s})));

#ifdef Q_OS_UNIX
        // a file keeps the permissions of the file that it replaces
        const QString dPath = (dir / Path(u"d"_s)).data();
        const QFile::Permissions permissions = (QFile::ReadOwner | QFile::WriteOwner);
        QVERIFY(QFile::setPermissions(dPath, permissions));
        QVERIFY(batch.save((dir / Path(u"d"_s)), QByteArrayLiteral("8")));
        QVERIFY(batch.commit().isEmpty());
        QCOMPARE(contentOf(u"d"_s), QByteArrayLiteral("8"));
        QCOMPARE((QFile::permissions(dPath) & ~(QFile::ReadUser | QFile::WriteUser)), permissions);
#endif
    }
};

QTEST_APPLESS_MAIN(TestUtilsIO)
#include "testutilsio.moc"
