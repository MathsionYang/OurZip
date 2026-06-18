#include "workers/ZipWorker.h"

#include "util/FileUtil.h"

#include <QtConcurrent/QtConcurrentRun>

#include <QDir>
#include <QFileInfo>
#include <QMetaObject>

#include <algorithm>
#include <chrono>
#include <future>
#include <thread>

namespace {

constexpr qint64 kOneGiB = 1024ll * 1024ll * 1024ll;

struct PartResult {
    bool success = false;
    bool cancelled = false;
    QString message;
};

}  // namespace

ZipWorker::ZipWorker(QObject* parent)
    : QObject(parent)
{
    connect(&m_futureWatcher, &QFutureWatcher<TaskResult>::finished,
        this, &ZipWorker::handleFutureFinished);
}

bool ZipWorker::isBusy() const
{
    return m_busy;
}

void ZipWorker::startCompression(const CompressionSettings& settings)
{
    if (m_busy) {
        return;
    }

    m_cancelRequested.store(false);
    emit progressChanged(0);
    emit statusChanged(QStringLiteral("Preparing compression task..."));
    setBusy(true);
    m_futureWatcher.setFuture(QtConcurrent::run([this, settings]() {
        return runCompression(settings);
    }));
}

void ZipWorker::startExtraction(const ExtractionSettings& settings)
{
    if (m_busy) {
        return;
    }

    m_cancelRequested.store(false);
    emit progressChanged(0);
    emit statusChanged(QStringLiteral("Preparing extraction task..."));
    setBusy(true);
    m_futureWatcher.setFuture(QtConcurrent::run([this, settings]() {
        return runExtraction(settings);
    }));
}

void ZipWorker::cancel()
{
    m_cancelRequested.store(true);
    emit statusChanged(QStringLiteral("Cancelling, please wait..."));
    emit logMessage(QStringLiteral("Cancellation requested. Waiting for active work to stop safely."));
}

void ZipWorker::handleFutureFinished()
{
    const TaskResult result = m_futureWatcher.result();
    setBusy(false);
    emit operationFinished(result.success, result.cancelled, result.message);
}

void ZipWorker::postProgress(qint64 processedBytes, qint64 totalBytes, const QString& currentLabel)
{
    const int percent = totalBytes <= 0
        ? 0
        : static_cast<int>((processedBytes * 100) / totalBytes);
    emit progressChanged(std::clamp(percent, 0, 100));

    const QString label = currentLabel.isEmpty()
        ? QStringLiteral("Processing")
        : currentLabel;
    emit statusChanged(QStringLiteral("%1 (%2 / %3 MB)")
            .arg(label)
            .arg(QString::number(processedBytes / (1024.0 * 1024.0), 'f', 1))
            .arg(QString::number(totalBytes / (1024.0 * 1024.0), 'f', 1)));
}

void ZipWorker::postLog(const QString& message)
{
    emit logMessage(message);
}

void ZipWorker::postStatus(const QString& message)
{
    emit statusChanged(message);
}

TaskResult ZipWorker::runCompression(const CompressionSettings& settings)
{
    QString errorMessage;
    const QVector<FileUtil::FileEntry> files = FileUtil::listDirectFiles(settings.sourceDir, &errorMessage);
    if (!errorMessage.isEmpty()) {
        return {false, false, errorMessage};
    }
    if (files.isEmpty()) {
        return {false, false, QStringLiteral("No files or folders were found in the source folder.")};
    }

    if (!QDir().mkpath(settings.outputDir)) {
        return {false, false, QStringLiteral("Failed to create output directory: %1")
            .arg(QDir::toNativeSeparators(settings.outputDir))};
    }

    const qint64 maxPartBytes = std::max<qint64>(
        1,
        static_cast<qint64>(settings.splitSizeGiB * static_cast<double>(kOneGiB)));
    const QString baseName = settings.baseName.trimmed().isEmpty()
        ? FileUtil::defaultBaseNameForDir(settings.sourceDir)
        : settings.baseName.trimmed();
    const QVector<FileUtil::ArchivePart> parts =
        FileUtil::splitIntoParts(files, maxPartBytes, settings.outputDir, baseName);

    qint64 totalBytes = 0;
    for (const FileUtil::FileEntry& file : files) {
        totalBytes += file.sizeBytes;
    }
    const int directoryCount = static_cast<int>(std::count_if(files.cbegin(), files.cend(), [](const FileUtil::FileEntry& entry) {
        return entry.isDirectory;
    }));
    const int fileCount = files.size() - directoryCount;

    QMetaObject::invokeMethod(this, "postLog", Qt::QueuedConnection,
        Q_ARG(QString, QStringLiteral("Found %1 files and %2 folders. Planned archives: %3.")
            .arg(fileCount)
            .arg(directoryCount)
            .arg(parts.size())));

    const int maxParallelJobs = std::clamp(settings.parallelJobs, 1, 4);
    const int effectiveParallelJobs = std::min(maxParallelJobs, std::max(1, parts.size()));
    QMetaObject::invokeMethod(this, "postLog", Qt::QueuedConnection,
        Q_ARG(QString, QStringLiteral("Compression profile: %1; engine: %2; encryption: %3; parallel archives: %4.")
            .arg(settings.compressionMode == ZipUtil::CompressionMode::Fast
                    ? QStringLiteral("Fast")
                    : settings.compressionMode == ZipUtil::CompressionMode::Balanced
                        ? QStringLiteral("Balanced")
                        : QStringLiteral("Store"))
            .arg(ZipUtil::preferredCompressionEngine())
            .arg(settings.password.isEmpty() ? QStringLiteral("Off") : QStringLiteral("On"))
            .arg(effectiveParallelJobs)));

    std::atomic<qint64> processedBytes {0};
    std::vector<std::future<PartResult>> activeFutures;
    activeFutures.reserve(static_cast<size_t>(effectiveParallelJobs));

    QString firstError;
    QString cancelMessage = QStringLiteral("Operation cancelled");
    int nextPartIndex = 0;

    auto launchPart = [&](const FileUtil::ArchivePart& part) {
        return std::async(std::launch::async, [this, &processedBytes, totalBytes, part, &settings]() -> PartResult {
            QMetaObject::invokeMethod(this, "postLog", Qt::QueuedConnection,
                Q_ARG(QString, QStringLiteral("Creating %1 (%2 entries, about %3 MB).")
                    .arg(QFileInfo(part.archivePath).fileName())
                    .arg(part.files.size())
                    .arg(QString::number(part.totalBytes / (1024.0 * 1024.0), 'f', 1))));

            QString error;
            const bool ok = ZipUtil::compressArchive(
                part.archivePath,
                settings.sourceDir,
                part.files,
                settings.compressionMode,
                settings.password,
                m_cancelRequested,
                [this, &processedBytes, totalBytes](qint64 deltaBytes, const QString& label) {
                    const qint64 current = processedBytes.fetch_add(deltaBytes) + deltaBytes;
                    QMetaObject::invokeMethod(this, "postProgress", Qt::QueuedConnection,
                        Q_ARG(qint64, current),
                        Q_ARG(qint64, totalBytes),
                        Q_ARG(QString, label));
                },
                &error);

            if (ok) {
                QMetaObject::invokeMethod(this, "postLog", Qt::QueuedConnection,
                    Q_ARG(QString, QStringLiteral("Done: %1").arg(QDir::toNativeSeparators(part.archivePath))));
                return {true, false, QString()};
            }

            if (m_cancelRequested.load() && error.contains(QStringLiteral("cancel"), Qt::CaseInsensitive)) {
                return {false, true, QStringLiteral("Compression cancelled")};
            }
            return {false, false, error};
        });
    };

    while (nextPartIndex < parts.size() || !activeFutures.empty()) {
        while (!m_cancelRequested.load()
            && nextPartIndex < parts.size()
            && static_cast<int>(activeFutures.size()) < effectiveParallelJobs) {
            activeFutures.push_back(launchPart(parts[nextPartIndex]));
            ++nextPartIndex;
        }

        bool completedOne = false;
        for (auto it = activeFutures.begin(); it != activeFutures.end();) {
            if (it->wait_for(std::chrono::milliseconds(30)) == std::future_status::ready) {
                const PartResult result = it->get();
                completedOne = true;
                if (!result.success) {
                    m_cancelRequested.store(true);
                    if (result.cancelled) {
                        cancelMessage = result.message;
                    } else if (firstError.isEmpty()) {
                        firstError = result.message;
                    }
                }
                it = activeFutures.erase(it);
            } else {
                ++it;
            }
        }

        if (!completedOne) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }

    if (m_cancelRequested.load()) {
        return {false, true, firstError.isEmpty() ? cancelMessage : firstError};
    }

    QMetaObject::invokeMethod(this, "postProgress", Qt::QueuedConnection,
        Q_ARG(qint64, totalBytes),
        Q_ARG(qint64, totalBytes),
        Q_ARG(QString, QStringLiteral("Compression completed")));
    return {true, false, QStringLiteral("Compression finished. Generated %1 archives.").arg(parts.size())};
}

TaskResult ZipWorker::runExtraction(const ExtractionSettings& settings)
{
    QString errorMessage;
    const QStringList zipFiles = FileUtil::listZipFiles(settings.archiveDir, &errorMessage);
    if (!errorMessage.isEmpty()) {
        return {false, false, errorMessage};
    }
    if (zipFiles.isEmpty()) {
        return {false, false, QStringLiteral("No .zip files were found in the selected archive folder or its subfolders.")};
    }
    if (!QDir().mkpath(settings.outputDir)) {
        return {false, false, QStringLiteral("Failed to create extraction directory: %1")
            .arg(QDir::toNativeSeparators(settings.outputDir))};
    }

    qint64 totalBytes = 0;
    for (const QString& archivePath : zipFiles) {
        QString sizeError;
        const qint64 archiveBytes = ZipUtil::estimateExtractBytes(archivePath, settings.password, &sizeError);
        if (archiveBytes < 0) {
            return {false, false, sizeError};
        }
        totalBytes += archiveBytes;
    }

    QMetaObject::invokeMethod(this, "postLog", Qt::QueuedConnection,
        Q_ARG(QString, QStringLiteral("Found %1 archives. Extraction engine: %2; password supplied: %3.")
            .arg(zipFiles.size())
            .arg(ZipUtil::preferredExtractionEngine())
            .arg(settings.password.isEmpty() ? QStringLiteral("No") : QStringLiteral("Yes"))));

    std::atomic<qint64> processedBytes {0};
    for (const QString& archivePath : zipFiles) {
        if (m_cancelRequested.load()) {
            return {false, true, QStringLiteral("Extraction cancelled")};
        }

        QMetaObject::invokeMethod(this, "postLog", Qt::QueuedConnection,
            Q_ARG(QString, QStringLiteral("Extracting: %1").arg(QDir::toNativeSeparators(archivePath))));

        QString extractError;
        const bool ok = ZipUtil::extractArchive(
            archivePath,
            settings.outputDir,
            settings.password,
            m_cancelRequested,
            [this, &processedBytes, totalBytes](qint64 deltaBytes, const QString& label) {
                const qint64 current = processedBytes.fetch_add(deltaBytes) + deltaBytes;
                QMetaObject::invokeMethod(this, "postProgress", Qt::QueuedConnection,
                    Q_ARG(qint64, current),
                    Q_ARG(qint64, totalBytes),
                    Q_ARG(QString, label));
            },
            &extractError);

        if (!ok) {
            return {false, m_cancelRequested.load(), extractError};
        }

        QMetaObject::invokeMethod(this, "postLog", Qt::QueuedConnection,
            Q_ARG(QString, QStringLiteral("Done extracting: %1").arg(QFileInfo(archivePath).fileName())));
    }

    QMetaObject::invokeMethod(this, "postProgress", Qt::QueuedConnection,
        Q_ARG(qint64, totalBytes),
        Q_ARG(qint64, totalBytes),
        Q_ARG(QString, QStringLiteral("Extraction completed")));
    return {true, false, QStringLiteral("Extraction finished. Processed %1 archives.").arg(zipFiles.size())};
}

void ZipWorker::setBusy(bool busy)
{
    if (m_busy == busy) {
        return;
    }
    m_busy = busy;
    emit busyChanged(m_busy);
}
