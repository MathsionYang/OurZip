#include "util/FileUtil.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

namespace {

QString sanitizeBaseName(QString name)
{
    name = name.trimmed();
    if (name.isEmpty()) {
        return QStringLiteral("archive");
    }

    name.replace(QRegularExpression(QStringLiteral(R"([\\/:*?"<>|]+)")), QStringLiteral("_"));
    name.replace(QRegularExpression(QStringLiteral(R"(\s+)")), QStringLiteral("_"));
    name.remove(QRegularExpression(QStringLiteral(R"(^[._]+|[._]+$)")));

    return name.isEmpty() ? QStringLiteral("archive") : name;
}

void appendDirectoryEntries(
    const QDir& rootDir,
    const QDir& currentDir,
    QVector<FileUtil::FileEntry>& entries)
{
    const QFileInfoList childDirs = currentDir.entryInfoList(
        QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks | QDir::Readable,
        QDir::Name | QDir::IgnoreCase);
    for (const QFileInfo& childDir : childDirs) {
        FileUtil::FileEntry entry;
        entry.absolutePath = childDir.absoluteFilePath();
        entry.archiveName = QDir::fromNativeSeparators(rootDir.relativeFilePath(childDir.absoluteFilePath())) + '/';
        entry.isDirectory = true;
        entries.push_back(entry);

        appendDirectoryEntries(rootDir, QDir(childDir.absoluteFilePath()), entries);
    }

    const QFileInfoList childFiles = currentDir.entryInfoList(
        QDir::Files | QDir::NoSymLinks | QDir::Readable,
        QDir::Name | QDir::IgnoreCase);
    for (const QFileInfo& childFile : childFiles) {
        FileUtil::FileEntry entry;
        entry.absolutePath = childFile.absoluteFilePath();
        entry.archiveName = QDir::fromNativeSeparators(rootDir.relativeFilePath(childFile.absoluteFilePath()));
        entry.sizeBytes = childFile.size();
        entries.push_back(entry);
    }
}

void appendZipFiles(const QDir& currentDir, QStringList& zipFiles)
{
    const QFileInfoList childDirs = currentDir.entryInfoList(
        QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks | QDir::Readable,
        QDir::Name | QDir::IgnoreCase);
    for (const QFileInfo& childDir : childDirs) {
        appendZipFiles(QDir(childDir.absoluteFilePath()), zipFiles);
    }

    const QFileInfoList childArchives = currentDir.entryInfoList(
        QStringList() << QStringLiteral("*.zip"),
        QDir::Files | QDir::Readable,
        QDir::Name | QDir::IgnoreCase);
    for (const QFileInfo& archive : childArchives) {
        zipFiles.push_back(archive.absoluteFilePath());
    }
}

}  // namespace

namespace FileUtil {

QString defaultBaseNameForDir(const QString& dirPath)
{
    const QFileInfo info(dirPath);
    const QString candidate = info.fileName().isEmpty() ? info.absoluteFilePath() : info.fileName();
    return sanitizeBaseName(candidate);
}

QVector<FileEntry> listDirectFiles(const QString& dirPath, QString* errorMessage)
{
    QVector<FileEntry> files;
    QDir dir(dirPath);
    if (!dir.exists()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Source folder does not exist: %1").arg(QDir::toNativeSeparators(dirPath));
        }
        return files;
    }

    appendDirectoryEntries(QDir(dir.absolutePath()), dir, files);
    return files;
}

QVector<ArchivePart> splitIntoParts(
    const QVector<FileEntry>& files,
    qint64 maxPartBytes,
    const QString& outputDir,
    const QString& baseName)
{
    QVector<ArchivePart> parts;
    if (files.isEmpty()) {
        return parts;
    }

    const QString safeBaseName = sanitizeBaseName(baseName);
    QVector<FileEntry> currentFiles;
    qint64 currentBytes = 0;
    int partIndex = 1;

    auto flushPart = [&]() {
        if (currentFiles.isEmpty()) {
            return;
        }

        ArchivePart part;
        part.partIndex = partIndex++;
        part.totalBytes = currentBytes;
        part.files = currentFiles;
        part.archivePath = QDir(outputDir).filePath(
            QStringLiteral("%1_part%2.zip")
                .arg(safeBaseName)
                .arg(part.partIndex, 3, 10, QChar('0')));
        parts.push_back(part);

        currentFiles.clear();
        currentBytes = 0;
    };

    for (const FileEntry& file : files) {
        const bool needsNewPart = !currentFiles.isEmpty() && currentBytes + file.sizeBytes > maxPartBytes;
        if (needsNewPart) {
            flushPart();
        }

        currentFiles.push_back(file);
        currentBytes += file.sizeBytes;

        if (file.sizeBytes >= maxPartBytes) {
            flushPart();
        }
    }

    flushPart();
    return parts;
}

QStringList listZipFiles(const QString& dirPath, QString* errorMessage)
{
    QDir dir(dirPath);
    if (!dir.exists()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Archive folder does not exist: %1").arg(QDir::toNativeSeparators(dirPath));
        }
        return {};
    }

    QStringList result;
    appendZipFiles(dir, result);
    return result;
}

}  // namespace FileUtil
