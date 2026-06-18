#pragma once

#include "util/ZipUtil.h"

#include <QFutureWatcher>
#include <QObject>

#include <atomic>

struct CompressionSettings {
    QString sourceDir;
    QString outputDir;
    QString baseName;
    QString password;
    double splitSizeGiB = 2.0;
    int parallelJobs = 4;
    ZipUtil::CompressionMode compressionMode = ZipUtil::CompressionMode::Fast;
};

struct ExtractionSettings {
    QString archiveDir;
    QString outputDir;
    QString password;
};

struct TaskResult {
    bool success = false;
    bool cancelled = false;
    QString message;
};

class ZipWorker : public QObject {
    Q_OBJECT

public:
    explicit ZipWorker(QObject* parent = nullptr);
    bool isBusy() const;

public slots:
    void startCompression(const CompressionSettings& settings);
    void startExtraction(const ExtractionSettings& settings);
    void cancel();

signals:
    void busyChanged(bool busy);
    void progressChanged(int value);
    void statusChanged(const QString& text);
    void logMessage(const QString& message);
    void operationFinished(bool success, bool cancelled, const QString& message);

private slots:
    void handleFutureFinished();
    void postProgress(qint64 processedBytes, qint64 totalBytes, const QString& currentLabel);
    void postLog(const QString& message);
    void postStatus(const QString& message);

private:
    TaskResult runCompression(const CompressionSettings& settings);
    TaskResult runExtraction(const ExtractionSettings& settings);
    void setBusy(bool busy);

    std::atomic_bool m_cancelRequested {false};
    bool m_busy = false;
    QFutureWatcher<TaskResult> m_futureWatcher;
};
