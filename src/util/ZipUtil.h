#pragma once

#include "util/FileUtil.h"

#include <QString>

#include <atomic>
#include <functional>

namespace ZipUtil {

enum class CompressionMode {
    Fast = 0,
    Balanced = 1,
    Store = 2
};

using ProgressCallback = std::function<void(qint64, const QString&)>;

QString preferredCompressionEngine();
QString preferredExtractionEngine();

bool compressArchive(
    const QString& archivePath,
    const QString& sourceRootDir,
    const QVector<FileUtil::FileEntry>& files,
    CompressionMode mode,
    const QString& password,
    std::atomic_bool& cancelRequested,
    const ProgressCallback& progressCallback,
    QString* errorMessage);

bool extractArchive(
    const QString& archivePath,
    const QString& destinationDir,
    const QString& password,
    std::atomic_bool& cancelRequested,
    const ProgressCallback& progressCallback,
    QString* errorMessage);

qint64 estimateExtractBytes(const QString& archivePath, const QString& password, QString* errorMessage);

}  // namespace ZipUtil
