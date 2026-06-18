#pragma once

#include "workers/ZipWorker.h"

#include <QMainWindow>

QT_BEGIN_NAMESPACE
namespace Ui {
class MainWindow;
}
QT_END_NAMESPACE

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

private slots:
    void browseCompressSource();
    void browseCompressOutput();
    void browseExtractSource();
    void browseExtractOutput();
    void startCompression();
    void startExtraction();
    void cancelCurrentTask();
    void onWorkerBusyChanged(bool busy);
    void onWorkerProgressChanged(int value);
    void onWorkerStatusChanged(const QString& text);
    void onWorkerLogMessage(const QString& message);
    void onWorkerFinished(bool success, bool cancelled, const QString& message);

private:
    enum class ActiveOperation {
        None,
        Compress,
        Extract
    };

    QString chooseDirectory(const QString& title, const QString& currentPath) const;
    void appendLog(const QString& message);
    void updateUiState();
    void setOperationStatus(const QString& text);
    void setOperationProgress(int value);

    Ui::MainWindow* ui;
    ZipWorker* m_worker = nullptr;
    ActiveOperation m_activeOperation = ActiveOperation::None;
};
