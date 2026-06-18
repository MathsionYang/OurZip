#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace FileUtil {

struct FileEntry {
    QString absolutePath;
    QString archiveName;
    qint64 sizeBytes = 0;
    bool isDirectory = false;
};

struct ArchivePart {
    int partIndex = 0;
    qint64 totalBytes = 0;
    QString archivePath;
    QVector<FileEntry> files;
};

QString defaultBaseNameForDir(const QString& dirPath);
QVector<FileEntry> listDirectFiles(const QString& dirPath, QString* errorMessage);
QVector<ArchivePart> splitIntoParts(
    const QVector<FileEntry>& files,
    qint64 maxPartBytes,
    const QString& outputDir,
    const QString& baseName);
QStringList listZipFiles(const QString& dirPath, QString* errorMessage);

}  // namespace FileUtil
