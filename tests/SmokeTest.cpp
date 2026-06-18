#include "util/FileUtil.h"
#include "util/ZipUtil.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>

#include <algorithm>
#include <atomic>
#include <iostream>

namespace {

bool writePatternFile(const QString& path, char seed, int totalBytes)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }

    QByteArray chunk(8192, seed);
    int remaining = totalBytes;
    while (remaining > 0) {
        const int current = std::min(remaining, chunk.size());
        if (file.write(chunk.constData(), current) != current) {
            return false;
        }
        remaining -= current;
        ++seed;
        chunk.fill(seed);
    }
    return true;
}

QByteArray fileSha256(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }

    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) {
        return {};
    }
    return hash.result().toHex();
}

bool check(bool condition, const QString& message)
{
    if (!condition) {
        std::cerr << message.toStdString() << std::endl;
        return false;
    }
    return true;
}

bool containsArchiveEntry(
    const QVector<FileUtil::FileEntry>& entries,
    const QString& archiveName,
    bool isDirectory = false)
{
    return std::any_of(entries.cbegin(), entries.cend(), [&](const FileUtil::FileEntry& entry) {
        return entry.archiveName == archiveName && entry.isDirectory == isDirectory;
    });
}

}  // namespace

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);

    const QString rootDir = QDir::cleanPath(QDir::current().filePath(QStringLiteral("smoke_runtime")));
    const QString sourceDir = QDir(rootDir).filePath(QStringLiteral("input"));
    const QString archiveDir = QDir(rootDir).filePath(QStringLiteral("archives"));
    const QString extractDir = QDir(rootDir).filePath(QStringLiteral("output"));

    QDir(rootDir).removeRecursively();
    QDir().mkpath(sourceDir);
    QDir().mkpath(archiveDir);
    QDir().mkpath(extractDir);
    QDir().mkpath(QDir(sourceDir).filePath(QStringLiteral("empty_folder")));
    QDir().mkpath(QDir(sourceDir).filePath(QStringLiteral("nested/empty_leaf")));

    const struct {
        const char* relativePath;
        char seed;
        int bytes;
    } testFiles[] = {
        {"alpha.bin", 'A', 700 * 1024},
        {"nested/beta.bin", 'B', 650 * 1024},
        {"nested/deeper/gamma.bin", 'C', 300 * 1024},
    };

    for (const auto& testFile : testFiles) {
        const QString path = QDir(sourceDir).filePath(QString::fromLatin1(testFile.relativePath));
        QDir().mkpath(QFileInfo(path).absolutePath());
        if (!check(writePatternFile(path, testFile.seed, testFile.bytes),
                QStringLiteral("Failed to create test file: %1").arg(QDir::toNativeSeparators(path)))) {
            return 1;
        }
    }

    QString errorMessage;
    const QVector<FileUtil::FileEntry> files = FileUtil::listDirectFiles(sourceDir, &errorMessage);
    if (!check(errorMessage.isEmpty(), errorMessage)) {
        return 1;
    }
    if (!check(containsArchiveEntry(files, QStringLiteral("alpha.bin")),
            QStringLiteral("Missing root file entry."))) {
        return 1;
    }
    if (!check(containsArchiveEntry(files, QStringLiteral("nested/"), true),
            QStringLiteral("Missing nested directory entry."))) {
        return 1;
    }
    if (!check(containsArchiveEntry(files, QStringLiteral("nested/deeper/gamma.bin")),
            QStringLiteral("Missing deep file entry."))) {
        return 1;
    }
    if (!check(containsArchiveEntry(files, QStringLiteral("empty_folder/"), true),
            QStringLiteral("Missing empty directory entry."))) {
        return 1;
    }

    const QVector<FileUtil::ArchivePart> parts = FileUtil::splitIntoParts(
        files,
        1024 * 1024,
        archiveDir,
        QStringLiteral("sample"));
    if (!check(parts.size() == 2, QStringLiteral("Expected 2 split archives."))) {
        return 1;
    }

    std::atomic_bool cancelRequested {false};
    for (const FileUtil::ArchivePart& part : parts) {
        QString archiveError;
        const bool ok = ZipUtil::compressArchive(
            part.archivePath,
            sourceDir,
            part.files,
            ZipUtil::CompressionMode::Fast,
            QString(),
            cancelRequested,
            [](qint64, const QString&) {},
            &archiveError);
        if (!check(ok, archiveError)) {
            return 1;
        }
        if (!check(QFileInfo::exists(part.archivePath),
                QStringLiteral("Archive was not created: %1").arg(QDir::toNativeSeparators(part.archivePath)))) {
            return 1;
        }
    }

    const QString nestedArchiveDir = QDir(archiveDir).filePath(QStringLiteral("nested_archives"));
    QDir().mkpath(nestedArchiveDir);
    const QString movedArchivePath = QDir(nestedArchiveDir).filePath(QFileInfo(parts[1].archivePath).fileName());
    QFile::remove(movedArchivePath);
    if (!check(QFile::rename(parts[1].archivePath, movedArchivePath),
            QStringLiteral("Failed to move archive into nested folder for recursive extraction test."))) {
        return 1;
    }

    const QStringList archives = FileUtil::listZipFiles(archiveDir, &errorMessage);
    if (!check(errorMessage.isEmpty(), errorMessage)) {
        return 1;
    }
    if (!check(archives.size() == 2, QStringLiteral("Expected 2 archive files on disk."))) {
        return 1;
    }
    if (!check(archives.contains(movedArchivePath),
            QStringLiteral("Recursive archive scan missed nested zip file."))) {
        return 1;
    }

    for (const QString& archive : archives) {
        QString extractError;
        const bool ok = ZipUtil::extractArchive(
            archive,
            extractDir,
            QString(),
            cancelRequested,
            [](qint64, const QString&) {},
            &extractError);
        if (!check(ok, extractError)) {
            return 1;
        }
    }

    for (const auto& testFile : testFiles) {
        const QString originalPath = QDir(sourceDir).filePath(QString::fromLatin1(testFile.relativePath));
        const QString extractedPath = QDir(extractDir).filePath(QString::fromLatin1(testFile.relativePath));
        if (!check(QFileInfo::exists(extractedPath),
                QStringLiteral("Extracted file missing: %1").arg(QDir::toNativeSeparators(extractedPath)))) {
            return 1;
        }
        if (!check(fileSha256(originalPath) == fileSha256(extractedPath),
                QStringLiteral("Hash mismatch after round trip: %1").arg(QString::fromLatin1(testFile.relativePath)))) {
            return 1;
        }
    }

    if (!check(QFileInfo(QDir(extractDir).filePath(QStringLiteral("empty_folder"))).isDir(),
            QStringLiteral("Extracted empty folder is missing."))) {
        return 1;
    }
    if (!check(QFileInfo(QDir(extractDir).filePath(QStringLiteral("nested/empty_leaf"))).isDir(),
            QStringLiteral("Extracted nested empty folder is missing."))) {
        return 1;
    }

    const QString protectedPassword = QStringLiteral("password123");
    const QString protectedArchivePath = QDir(archiveDir).filePath(QStringLiteral("protected.zip"));
    QString protectedArchiveError;
    if (!check(ZipUtil::compressArchive(
            protectedArchivePath,
            sourceDir,
            files,
            ZipUtil::CompressionMode::Balanced,
            protectedPassword,
            cancelRequested,
            [](qint64, const QString&) {},
            &protectedArchiveError), protectedArchiveError)) {
        return 1;
    }

    QString protectedSizeError;
    const qint64 protectedBytes = ZipUtil::estimateExtractBytes(
        protectedArchivePath, protectedPassword, &protectedSizeError);
    if (!check(protectedBytes > 0, protectedSizeError.isEmpty()
            ? QStringLiteral("Failed to estimate protected archive size.")
            : protectedSizeError)) {
        return 1;
    }

    const QString protectedExtractDir = QDir(rootDir).filePath(QStringLiteral("protected_output"));
    QDir(protectedExtractDir).removeRecursively();

    QString wrongPasswordError;
    const bool wrongPasswordOk = ZipUtil::extractArchive(
        protectedArchivePath,
        protectedExtractDir,
        QStringLiteral("wrong-password"),
        cancelRequested,
        [](qint64, const QString&) {},
        &wrongPasswordError);
    if (!check(!wrongPasswordOk, QStringLiteral("Extraction with wrong password should fail."))) {
        return 1;
    }

    QString protectedExtractError;
    if (!check(ZipUtil::extractArchive(
            protectedArchivePath,
            protectedExtractDir,
            protectedPassword,
            cancelRequested,
            [](qint64, const QString&) {},
            &protectedExtractError), protectedExtractError)) {
        return 1;
    }

    for (const auto& testFile : testFiles) {
        const QString originalPath = QDir(sourceDir).filePath(QString::fromLatin1(testFile.relativePath));
        const QString extractedPath = QDir(protectedExtractDir).filePath(QString::fromLatin1(testFile.relativePath));
        if (!check(QFileInfo::exists(extractedPath),
                QStringLiteral("Protected extracted file missing: %1").arg(QDir::toNativeSeparators(extractedPath)))) {
            return 1;
        }
        if (!check(fileSha256(originalPath) == fileSha256(extractedPath),
                QStringLiteral("Hash mismatch after protected round trip: %1").arg(QString::fromLatin1(testFile.relativePath)))) {
            return 1;
        }
    }

    std::cout << "Smoke test passed." << std::endl;
    return 0;
}
