#include "MainWindow.h"
#include "ui_MainWindow.h"

#include "util/FileUtil.h"

#include <QCheckBox>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QLineEdit>
#include <QMessageBox>

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
    , m_worker(new ZipWorker(this))
{
    ui->setupUi(this);

    ui->compressionModeComboBox->addItem(QStringLiteral("Fast"), static_cast<int>(ZipUtil::CompressionMode::Fast));
    ui->compressionModeComboBox->addItem(QStringLiteral("Balanced"), static_cast<int>(ZipUtil::CompressionMode::Balanced));
    ui->compressionModeComboBox->addItem(QStringLiteral("Store only"), static_cast<int>(ZipUtil::CompressionMode::Store));
    ui->compressionModeComboBox->setCurrentIndex(0);
    ui->compressPasswordLineEdit->setEchoMode(QLineEdit::Password);
    ui->compressPasswordConfirmLineEdit->setEchoMode(QLineEdit::Password);
    ui->extractPasswordLineEdit->setEchoMode(QLineEdit::Password);

    connect(ui->compressSourceButton, &QToolButton::clicked, this, &MainWindow::browseCompressSource);
    connect(ui->compressOutputButton, &QToolButton::clicked, this, &MainWindow::browseCompressOutput);
    connect(ui->extractSourceButton, &QToolButton::clicked, this, &MainWindow::browseExtractSource);
    connect(ui->extractOutputButton, &QToolButton::clicked, this, &MainWindow::browseExtractOutput);
    connect(ui->compressStartButton, &QPushButton::clicked, this, &MainWindow::startCompression);
    connect(ui->extractStartButton, &QPushButton::clicked, this, &MainWindow::startExtraction);
    connect(ui->compressCancelButton, &QPushButton::clicked, this, &MainWindow::cancelCurrentTask);
    connect(ui->extractCancelButton, &QPushButton::clicked, this, &MainWindow::cancelCurrentTask);

    connect(m_worker, &ZipWorker::busyChanged, this, &MainWindow::onWorkerBusyChanged);
    connect(m_worker, &ZipWorker::progressChanged, this, &MainWindow::onWorkerProgressChanged);
    connect(m_worker, &ZipWorker::statusChanged, this, &MainWindow::onWorkerStatusChanged);
    connect(m_worker, &ZipWorker::logMessage, this, &MainWindow::onWorkerLogMessage);
    connect(m_worker, &ZipWorker::operationFinished, this, &MainWindow::onWorkerFinished);
    connect(ui->compressShowPasswordCheckBox, &QCheckBox::toggled, this, [this](bool checked) {
        const QLineEdit::EchoMode mode = checked ? QLineEdit::Normal : QLineEdit::Password;
        ui->compressPasswordLineEdit->setEchoMode(mode);
        ui->compressPasswordConfirmLineEdit->setEchoMode(mode);
    });
    connect(ui->extractShowPasswordCheckBox, &QCheckBox::toggled, this, [this](bool checked) {
        ui->extractPasswordLineEdit->setEchoMode(checked ? QLineEdit::Normal : QLineEdit::Password);
    });

    ui->compressProgressBar->setValue(0);
    ui->extractProgressBar->setValue(0);
    resize(1120, 820);
    setMinimumSize(980, 760);
    updateUiState();
}

MainWindow::~MainWindow()
{
    delete ui;
}

void MainWindow::browseCompressSource()
{
    const QString dir = chooseDirectory(
        QStringLiteral("Select source folder"),
        ui->compressSourceLineEdit->text());
    if (dir.isEmpty()) {
        return;
    }

    ui->compressSourceLineEdit->setText(QDir::toNativeSeparators(dir));
    if (ui->baseNameLineEdit->text().trimmed().isEmpty()) {
        ui->baseNameLineEdit->setText(FileUtil::defaultBaseNameForDir(dir));
    }
    if (ui->compressOutputLineEdit->text().trimmed().isEmpty()) {
        ui->compressOutputLineEdit->setText(QDir::toNativeSeparators(dir));
    }
}

void MainWindow::browseCompressOutput()
{
    const QString dir = chooseDirectory(
        QStringLiteral("Select output folder"),
        ui->compressOutputLineEdit->text());
    if (!dir.isEmpty()) {
        ui->compressOutputLineEdit->setText(QDir::toNativeSeparators(dir));
    }
}

void MainWindow::browseExtractSource()
{
    const QString dir = chooseDirectory(
        QStringLiteral("Select archive folder"),
        ui->extractSourceLineEdit->text());
    if (!dir.isEmpty()) {
        ui->extractSourceLineEdit->setText(QDir::toNativeSeparators(dir));
    }
}

void MainWindow::browseExtractOutput()
{
    const QString dir = chooseDirectory(
        QStringLiteral("Select extraction folder"),
        ui->extractOutputLineEdit->text());
    if (!dir.isEmpty()) {
        ui->extractOutputLineEdit->setText(QDir::toNativeSeparators(dir));
    }
}

void MainWindow::startCompression()
{
    const QString sourceDir = QDir::fromNativeSeparators(ui->compressSourceLineEdit->text().trimmed());
    const QString outputDir = QDir::fromNativeSeparators(ui->compressOutputLineEdit->text().trimmed());
    if (sourceDir.isEmpty() || outputDir.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Missing information"), QStringLiteral("Please choose both source and output folders."));
        return;
    }

    CompressionSettings settings;
    settings.sourceDir = sourceDir;
    settings.outputDir = outputDir;
    settings.baseName = ui->baseNameLineEdit->text().trimmed();
    settings.password = ui->compressPasswordLineEdit->text();
    settings.splitSizeGiB = ui->splitSizeSpinBox->value();
    settings.parallelJobs = ui->parallelSpinBox->value();
    settings.compressionMode = static_cast<ZipUtil::CompressionMode>(
        ui->compressionModeComboBox->currentData().toInt());

    if (settings.password != ui->compressPasswordConfirmLineEdit->text()) {
        QMessageBox::warning(this, QStringLiteral("Password mismatch"), QStringLiteral("The compression passwords do not match."));
        return;
    }

    m_activeOperation = ActiveOperation::Compress;
    ui->compressProgressBar->setValue(0);
    ui->compressStatusLabel->setText(QStringLiteral("Starting compression..."));
    appendLog(QStringLiteral("Compression started: %1").arg(QDir::toNativeSeparators(sourceDir)));
    m_worker->startCompression(settings);
    updateUiState();
}

void MainWindow::startExtraction()
{
    const QString archiveDir = QDir::fromNativeSeparators(ui->extractSourceLineEdit->text().trimmed());
    const QString outputDir = QDir::fromNativeSeparators(ui->extractOutputLineEdit->text().trimmed());
    if (archiveDir.isEmpty() || outputDir.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Missing information"), QStringLiteral("Please choose both archive and destination folders."));
        return;
    }

    ExtractionSettings settings;
    settings.archiveDir = archiveDir;
    settings.outputDir = outputDir;
    settings.password = ui->extractPasswordLineEdit->text();

    m_activeOperation = ActiveOperation::Extract;
    ui->extractProgressBar->setValue(0);
    ui->extractStatusLabel->setText(QStringLiteral("Starting extraction..."));
    appendLog(QStringLiteral("Extraction started: %1").arg(QDir::toNativeSeparators(archiveDir)));
    m_worker->startExtraction(settings);
    updateUiState();
}

void MainWindow::cancelCurrentTask()
{
    if (m_worker->isBusy()) {
        m_worker->cancel();
    }
}

void MainWindow::onWorkerBusyChanged(bool)
{
    updateUiState();
}

void MainWindow::onWorkerProgressChanged(int value)
{
    setOperationProgress(value);
}

void MainWindow::onWorkerStatusChanged(const QString& text)
{
    setOperationStatus(text);
}

void MainWindow::onWorkerLogMessage(const QString& message)
{
    appendLog(message);
}

void MainWindow::onWorkerFinished(bool success, bool cancelled, const QString& message)
{
    appendLog(message);
    setOperationProgress(100);
    setOperationStatus(message);
    updateUiState();

    if (!success && !cancelled) {
        QMessageBox::critical(this, QStringLiteral("Operation failed"), message);
    }

    if (cancelled) {
        QMessageBox::information(this, QStringLiteral("Cancelled"), message);
    }

    m_activeOperation = ActiveOperation::None;
    updateUiState();
}

QString MainWindow::chooseDirectory(const QString& title, const QString& currentPath) const
{
    const QString initialDir = currentPath.trimmed().isEmpty()
        ? QDir::homePath()
        : QDir::fromNativeSeparators(currentPath.trimmed());
    return QFileDialog::getExistingDirectory(
        const_cast<MainWindow*>(this),
        title,
        initialDir,
        QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
}

void MainWindow::appendLog(const QString& message)
{
    const QString stamped = QStringLiteral("[%1] %2")
        .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")))
        .arg(message);
    ui->logPlainTextEdit->appendPlainText(stamped);
}

void MainWindow::updateUiState()
{
    const bool busy = m_worker->isBusy();

    ui->compressSourceButton->setEnabled(!busy);
    ui->compressOutputButton->setEnabled(!busy);
    ui->extractSourceButton->setEnabled(!busy);
    ui->extractOutputButton->setEnabled(!busy);
    ui->compressStartButton->setEnabled(!busy);
    ui->extractStartButton->setEnabled(!busy);

    const bool compressBusy = busy && m_activeOperation == ActiveOperation::Compress;
    const bool extractBusy = busy && m_activeOperation == ActiveOperation::Extract;
    ui->compressCancelButton->setEnabled(compressBusy);
    ui->extractCancelButton->setEnabled(extractBusy);
}

void MainWindow::setOperationStatus(const QString& text)
{
    switch (m_activeOperation) {
    case ActiveOperation::Compress:
        ui->compressStatusLabel->setText(text);
        break;
    case ActiveOperation::Extract:
        ui->extractStatusLabel->setText(text);
        break;
    case ActiveOperation::None:
        ui->compressStatusLabel->setText(text);
        ui->extractStatusLabel->setText(text);
        break;
    }
}

void MainWindow::setOperationProgress(int value)
{
    switch (m_activeOperation) {
    case ActiveOperation::Compress:
        ui->compressProgressBar->setValue(value);
        break;
    case ActiveOperation::Extract:
        ui->extractProgressBar->setValue(value);
        break;
    case ActiveOperation::None:
        ui->compressProgressBar->setValue(value);
        ui->extractProgressBar->setValue(value);
        break;
    }
}
