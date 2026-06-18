#include "util/ZipUtil.h"

#include <quazip.h>
#include <quazipfile.h>
#include <quazipfileinfo.h>
#include <quazipnewinfo.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>
#include <QTemporaryDir>

#include <algorithm>

namespace {

constexpr qint64 kCopyBufferBytes = 1024 * 1024;

QString zipErrorText(const QString& archivePath, int zipError)
{
    return QStringLiteral("ZIP operation failed: %1 (code %2)")
        .arg(QDir::toNativeSeparators(archivePath))
        .arg(zipError);
}

int compressionMethod(ZipUtil::CompressionMode mode)
{
    return mode == ZipUtil::CompressionMode::Store ? 0 : Z_DEFLATED;
}

int compressionLevel(ZipUtil::CompressionMode mode)
{
    switch (mode) {
    case ZipUtil::CompressionMode::Fast:
        return 1;
    case ZipUtil::CompressionMode::Balanced:
        return 6;
    case ZipUtil::CompressionMode::Store:
        return 0;
    }
    return Z_DEFAULT_COMPRESSION;
}

QString sevenZipExecutablePath()
{
    return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("7z.exe"));
}

bool hasSevenZipExecutable()
{
    return QFileInfo(sevenZipExecutablePath()).isFile();
}

QString sevenZipCompressionSwitch(ZipUtil::CompressionMode mode)
{
    switch (mode) {
    case ZipUtil::CompressionMode::Fast:
        return QStringLiteral("-mx=1");
    case ZipUtil::CompressionMode::Balanced:
        return QStringLiteral("-mx=5");
    case ZipUtil::CompressionMode::Store:
        return QStringLiteral("-mx=0");
    }
    return QStringLiteral("-mx=5");
}

QStringList sevenZipPasswordArguments(const QString& password, bool forZipEncryption = false)
{
    if (password.isEmpty()) {
        return {};
    }

    QStringList arguments {QStringLiteral("-p") + password};
    if (forZipEncryption) {
        arguments.push_back(QStringLiteral("-mem=AES256"));
    }
    return arguments;
}

QStringList sevenZipInputs(const QVector<FileUtil::FileEntry>& files)
{
    QStringList inputs;
    inputs.reserve(files.size());

    for (const FileUtil::FileEntry& entry : files) {
        if (!entry.isDirectory) {
            inputs.push_back(QDir::toNativeSeparators(entry.archiveName));
            continue;
        }

        const bool hasChildren = std::any_of(files.cbegin(), files.cend(), [&](const FileUtil::FileEntry& candidate) {
            return candidate.archiveName != entry.archiveName && candidate.archiveName.startsWith(entry.archiveName);
        });
        if (!hasChildren) {
            QString directoryPath = entry.archiveName;
            if (directoryPath.endsWith('/')) {
                directoryPath.chop(1);
            }
            if (!directoryPath.isEmpty()) {
                inputs.push_back(QDir::toNativeSeparators(directoryPath));
            }
        }
    }

    return inputs;
}

bool isSafeExtractionPath(const QString& rootDir, const QString& relativePath, QString* targetPath)
{
    const QString cleanedRelative = QDir::cleanPath(QDir::fromNativeSeparators(relativePath));
    if (cleanedRelative.isEmpty() || cleanedRelative == QStringLiteral(".")) {
        return false;
    }
    if (QDir::isAbsolutePath(cleanedRelative)) {
        return false;
    }

    const QString rootClean = QDir::fromNativeSeparators(QDir(rootDir).absolutePath());
    const QString candidate = QDir::fromNativeSeparators(
        QDir::cleanPath(QDir(rootClean).filePath(cleanedRelative)));
    const QString rootWithSep = rootClean.endsWith('/')
        ? rootClean
        : rootClean + '/';

    const QString candidateLower = candidate.toLower();
    const QString rootLower = rootClean.toLower();
    const QString rootWithSepLower = rootWithSep.toLower();
    const bool insideRoot = candidateLower == rootLower || candidateLower.startsWith(rootWithSepLower);
    if (!insideRoot) {
        return false;
    }

    if (targetPath) {
        *targetPath = candidate;
    }
    return true;
}

bool copyIODevice(
    QIODevice& input,
    QIODevice& output,
    const QString& label,
    std::atomic_bool& cancelRequested,
    const ZipUtil::ProgressCallback& progressCallback,
    QString* errorMessage)
{
    QByteArray buffer;
    buffer.resize(kCopyBufferBytes);

    while (!input.atEnd()) {
        if (cancelRequested.load()) {
            if (errorMessage) {
                *errorMessage = QStringLiteral("Operation cancelled");
            }
            return false;
        }

        const qint64 bytesRead = input.read(buffer.data(), buffer.size());
        if (bytesRead < 0) {
            if (errorMessage) {
                *errorMessage = QStringLiteral("Read failed: %1").arg(label);
            }
            return false;
        }
        if (bytesRead == 0) {
            continue;
        }

        const qint64 bytesWritten = output.write(buffer.constData(), bytesRead);
        if (bytesWritten != bytesRead) {
            if (errorMessage) {
                *errorMessage = QStringLiteral("Write failed: %1").arg(label);
            }
            return false;
        }

        if (progressCallback) {
            progressCallback(bytesRead, label);
        }
    }

    return true;
}

bool runSevenZipProcess(
    const QStringList& arguments,
    const QString& workingDirectory,
    std::atomic_bool* cancelRequested,
    QByteArray* processOutput,
    QString* errorMessage)
{
    QProcess process;
    process.setProgram(sevenZipExecutablePath());
    if (!workingDirectory.isEmpty()) {
        process.setWorkingDirectory(workingDirectory);
    }
    process.setArguments(arguments);

    QByteArray output;
    process.start();
    if (!process.waitForStarted()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Failed to start 7z.exe from: %1")
                .arg(QDir::toNativeSeparators(sevenZipExecutablePath()));
        }
        return false;
    }

    while (!process.waitForFinished(100)) {
        output += process.readAllStandardOutput();
        output += process.readAllStandardError();

        if (cancelRequested && cancelRequested->load()) {
            process.kill();
            process.waitForFinished(3000);
            if (processOutput) {
                *processOutput = output;
            }
            if (errorMessage) {
                *errorMessage = QStringLiteral("Operation cancelled");
            }
            return false;
        }
    }

    output += process.readAllStandardOutput();
    output += process.readAllStandardError();

    if (processOutput) {
        *processOutput = output;
    }

    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        if (errorMessage) {
            const QString rawOutput = QString::fromLocal8Bit(output).trimmed();
            *errorMessage = rawOutput.isEmpty()
                ? QStringLiteral("7z.exe failed")
                : rawOutput;
        }
        return false;
    }

    return true;
}

qint64 parseSevenZipListedSize(const QByteArray& listOutput)
{
    qint64 totalBytes = 0;
    bool insideEntries = false;
    bool currentIsFolder = false;

    for (const QString& rawLine : QString::fromLocal8Bit(listOutput).split('\n')) {
        const QString line = rawLine.trimmed();
        if (line == QStringLiteral("----------")) {
            insideEntries = true;
            currentIsFolder = false;
            continue;
        }
        if (!insideEntries || line.isEmpty()) {
            if (line.isEmpty()) {
                currentIsFolder = false;
            }
            continue;
        }
        if (line == QStringLiteral("Folder = +")) {
            currentIsFolder = true;
            continue;
        }
        if (!currentIsFolder && line.startsWith(QStringLiteral("Size = "))) {
            bool ok = false;
            const qint64 size = line.mid(QStringLiteral("Size = ").size()).toLongLong(&ok);
            if (ok) {
                totalBytes += size;
            }
        }
    }

    return totalBytes;
}

bool compressArchiveWithSevenZip(
    const QString& archivePath,
    const QString& sourceRootDir,
    const QVector<FileUtil::FileEntry>& files,
    ZipUtil::CompressionMode mode,
    const QString& password,
    std::atomic_bool& cancelRequested,
    const ZipUtil::ProgressCallback& progressCallback,
    QString* errorMessage)
{
    if (!hasSevenZipExecutable()) {
        return false;
    }

    const QStringList inputPaths = sevenZipInputs(files);
    if (inputPaths.isEmpty()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("No files to compress");
        }
        return false;
    }

    QTemporaryDir tempDir;
    if (!tempDir.isValid()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Failed to create temporary workspace for 7z.exe");
        }
        return false;
    }

    QFile listFile(tempDir.filePath(QStringLiteral("7z-inputs.txt")));
    if (!listFile.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Failed to prepare input list for 7z.exe");
        }
        return false;
    }
    for (const QString& inputPath : inputPaths) {
        listFile.write(inputPath.toUtf8());
        listFile.write("\n");
    }
    listFile.close();

    QDir().mkpath(QFileInfo(archivePath).absolutePath());
    QFile::remove(archivePath);

    QStringList arguments {
        QStringLiteral("a"),
        QStringLiteral("-tzip"),
        sevenZipCompressionSwitch(mode),
        QStringLiteral("-scsUTF-8"),
        QStringLiteral("-y")
    };
    arguments.append(sevenZipPasswordArguments(password, true));
    arguments.append({
        QDir::toNativeSeparators(archivePath),
        QStringLiteral("@") + QDir::toNativeSeparators(listFile.fileName())
    });

    QByteArray processOutput;
    if (!runSevenZipProcess(arguments, sourceRootDir, &cancelRequested, &processOutput, errorMessage)) {
        QFile::remove(archivePath);
        return false;
    }

    qint64 processedBytes = 0;
    for (const FileUtil::FileEntry& entry : files) {
        if (!entry.isDirectory) {
            processedBytes += entry.sizeBytes;
        }
    }
    if (processedBytes > 0 && progressCallback) {
        progressCallback(processedBytes, QFileInfo(archivePath).fileName());
    }

    return true;
}

bool extractArchiveWithSevenZip(
    const QString& archivePath,
    const QString& destinationDir,
    const QString& password,
    std::atomic_bool& cancelRequested,
    const ZipUtil::ProgressCallback& progressCallback,
    QString* errorMessage)
{
    if (!hasSevenZipExecutable()) {
        return false;
    }

    QDir().mkpath(destinationDir);

    QStringList listArguments {
        QStringLiteral("l"),
        QStringLiteral("-slt"),
        QStringLiteral("-scsUTF-8")
    };
    listArguments.append(sevenZipPasswordArguments(password));
    listArguments.push_back(QDir::toNativeSeparators(archivePath));

    QByteArray listOutput;
    if (!runSevenZipProcess(listArguments, QString(), nullptr, &listOutput, errorMessage)) {
        return false;
    }
    const qint64 totalBytes = parseSevenZipListedSize(listOutput);

    QStringList extractArguments {
        QStringLiteral("x"),
        QStringLiteral("-y"),
        QStringLiteral("-scsUTF-8"),
        QStringLiteral("-o") + QDir::toNativeSeparators(destinationDir)
    };
    extractArguments.append(sevenZipPasswordArguments(password));
    extractArguments.push_back(QDir::toNativeSeparators(archivePath));

    QByteArray processOutput;
    const bool ok = runSevenZipProcess(
        extractArguments, QString(), &cancelRequested, &processOutput, errorMessage);
    if (!ok) {
        return false;
    }

    if (totalBytes > 0 && progressCallback) {
        progressCallback(totalBytes, QFileInfo(archivePath).fileName());
    }

    return true;
}

bool compressArchiveWithQuaZip(
    const QString& archivePath,
    const QVector<FileUtil::FileEntry>& files,
    ZipUtil::CompressionMode mode,
    const QString& password,
    std::atomic_bool& cancelRequested,
    const ZipUtil::ProgressCallback& progressCallback,
    QString* errorMessage)
{
    QDir().mkpath(QFileInfo(archivePath).absolutePath());

    QuaZip zip(archivePath);
    zip.setFileNameCodec("UTF-8");
    if (!zip.open(QuaZip::mdCreate)) {
        if (errorMessage) {
            *errorMessage = zipErrorText(archivePath, zip.getZipError());
        }
        return false;
    }

    const int method = compressionMethod(mode);
    const int level = compressionLevel(mode);
    const QByteArray passwordBytes = password.toUtf8();
    const char* passwordPtr = passwordBytes.isEmpty() ? nullptr : passwordBytes.constData();

    for (const FileUtil::FileEntry& fileEntry : files) {
        if (cancelRequested.load()) {
            zip.close();
            QFile::remove(archivePath);
            if (errorMessage) {
                *errorMessage = QStringLiteral("Operation cancelled");
            }
            return false;
        }

        if (fileEntry.isDirectory) {
            QuaZipFile output(&zip);
            QuaZipNewInfo info(fileEntry.archiveName);
            info.name = QDir::fromNativeSeparators(fileEntry.archiveName);

            if (!output.open(QIODevice::WriteOnly, info, nullptr, 0, 0, 0)) {
                zip.close();
                QFile::remove(archivePath);
                if (errorMessage) {
                    *errorMessage = zipErrorText(archivePath, output.getZipError());
                }
                return false;
            }

            output.close();
            continue;
        }

        QFile input(fileEntry.absolutePath);
        if (!input.open(QIODevice::ReadOnly)) {
            zip.close();
            QFile::remove(archivePath);
            if (errorMessage) {
                *errorMessage = QStringLiteral("Failed to open input file: %1").arg(QDir::toNativeSeparators(fileEntry.absolutePath));
            }
            return false;
        }

        QuaZipFile output(&zip);
        QuaZipNewInfo info(fileEntry.archiveName, fileEntry.absolutePath);
        info.name = QDir::fromNativeSeparators(fileEntry.archiveName);

        if (!output.open(QIODevice::WriteOnly, info, passwordPtr, 0, method, level)) {
            input.close();
            zip.close();
            QFile::remove(archivePath);
            if (errorMessage) {
                *errorMessage = zipErrorText(archivePath, output.getZipError());
            }
            return false;
        }

        QString copyError;
        const bool copied = copyIODevice(
            input, output, fileEntry.archiveName, cancelRequested, progressCallback, &copyError);
        output.close();
        input.close();

        if (!copied) {
            zip.close();
            QFile::remove(archivePath);
            if (errorMessage) {
                *errorMessage = copyError;
            }
            return false;
        }
    }

    zip.close();
    if (zip.getZipError() != UNZ_OK) {
        QFile::remove(archivePath);
        if (errorMessage) {
            *errorMessage = zipErrorText(archivePath, zip.getZipError());
        }
        return false;
    }

    return true;
}

}  // namespace

namespace ZipUtil {

QString preferredCompressionEngine()
{
    return hasSevenZipExecutable()
        ? QStringLiteral("7z.exe")
        : QStringLiteral("built-in ZIP");
}

QString preferredExtractionEngine()
{
    return hasSevenZipExecutable()
        ? QStringLiteral("7z.exe")
        : QStringLiteral("built-in ZIP");
}

bool compressArchive(
    const QString& archivePath,
    const QString& sourceRootDir,
    const QVector<FileUtil::FileEntry>& files,
    CompressionMode mode,
    const QString& password,
    std::atomic_bool& cancelRequested,
    const ProgressCallback& progressCallback,
    QString* errorMessage)
{
    if (files.isEmpty()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("No files to compress");
        }
        return false;
    }

    if (!sourceRootDir.isEmpty() && hasSevenZipExecutable()) {
        return compressArchiveWithSevenZip(
            archivePath, sourceRootDir, files, mode, password, cancelRequested, progressCallback, errorMessage);
    }

    return compressArchiveWithQuaZip(
        archivePath, files, mode, password, cancelRequested, progressCallback, errorMessage);
}

bool extractArchive(
    const QString& archivePath,
    const QString& destinationDir,
    const QString& password,
    std::atomic_bool& cancelRequested,
    const ProgressCallback& progressCallback,
    QString* errorMessage)
{
    if (hasSevenZipExecutable()) {
        return extractArchiveWithSevenZip(
            archivePath, destinationDir, password, cancelRequested, progressCallback, errorMessage);
    }

    QDir().mkpath(destinationDir);

    QuaZip zip(archivePath);
    zip.setFileNameCodec("UTF-8");
    if (!zip.open(QuaZip::mdUnzip)) {
        if (errorMessage) {
            *errorMessage = zipErrorText(archivePath, zip.getZipError());
        }
        return false;
    }

    if (!zip.goToFirstFile()) {
        const bool emptyArchive = zip.getZipError() == UNZ_OK;
        zip.close();
        if (emptyArchive) {
            return true;
        }
        if (errorMessage) {
            *errorMessage = zipErrorText(archivePath, zip.getZipError());
        }
        return false;
    }

    do {
        if (cancelRequested.load()) {
            zip.close();
            if (errorMessage) {
                *errorMessage = QStringLiteral("Operation cancelled");
            }
            return false;
        }

        QuaZipFileInfo64 info;
        if (!zip.getCurrentFileInfo(&info)) {
            zip.close();
            if (errorMessage) {
                *errorMessage = zipErrorText(archivePath, zip.getZipError());
            }
            return false;
        }

        const QString relativeName = QDir::fromNativeSeparators(info.name);
        QString destinationPath;
        if (!isSafeExtractionPath(destinationDir, relativeName, &destinationPath)) {
            zip.close();
            if (errorMessage) {
                *errorMessage = QStringLiteral("Unsafe archive path detected: %1").arg(relativeName);
            }
            return false;
        }

        if (relativeName.endsWith('/')) {
            if (!QDir().mkpath(destinationPath)) {
                zip.close();
                if (errorMessage) {
                    *errorMessage = QStringLiteral("Failed to create directory: %1").arg(QDir::toNativeSeparators(destinationPath));
                }
                return false;
            }
            continue;
        }

        if (!QDir().mkpath(QFileInfo(destinationPath).absolutePath())) {
            zip.close();
            if (errorMessage) {
                *errorMessage = QStringLiteral("Failed to create directory: %1")
                    .arg(QDir::toNativeSeparators(QFileInfo(destinationPath).absolutePath()));
            }
            return false;
        }

        QuaZipFile input(&zip);
        const QByteArray passwordBytes = password.toUtf8();
        const char* passwordPtr = passwordBytes.isEmpty() ? nullptr : passwordBytes.constData();
        if (!input.open(QIODevice::ReadOnly, passwordPtr)) {
            zip.close();
            if (errorMessage) {
                *errorMessage = zipErrorText(archivePath, input.getZipError());
            }
            return false;
        }

        QSaveFile output(destinationPath);
        if (!output.open(QIODevice::WriteOnly)) {
            input.close();
            zip.close();
            if (errorMessage) {
                *errorMessage = QStringLiteral("Failed to write file: %1").arg(QDir::toNativeSeparators(destinationPath));
            }
            return false;
        }

        QString copyError;
        const bool copied = copyIODevice(
            input, output, QStringLiteral("%1 :: %2").arg(QFileInfo(archivePath).fileName(), relativeName),
            cancelRequested, progressCallback, &copyError);

        input.close();
        if (!copied || !output.commit()) {
            output.cancelWriting();
            zip.close();
            if (errorMessage) {
                *errorMessage = copied
                    ? QStringLiteral("Write failed: %1").arg(QDir::toNativeSeparators(destinationPath))
                    : copyError;
            }
            return false;
        }

    } while (zip.goToNextFile());

    if (zip.getZipError() != UNZ_OK) {
        zip.close();
        if (errorMessage) {
            *errorMessage = zipErrorText(archivePath, zip.getZipError());
        }
        return false;
    }

    zip.close();
    return true;
}

qint64 estimateExtractBytes(const QString& archivePath, const QString& password, QString* errorMessage)
{
    if (hasSevenZipExecutable()) {
        QStringList arguments {
            QStringLiteral("l"),
            QStringLiteral("-slt"),
            QStringLiteral("-scsUTF-8")
        };
        arguments.append(sevenZipPasswordArguments(password));
        arguments.push_back(QDir::toNativeSeparators(archivePath));

        QByteArray listOutput;
        if (!runSevenZipProcess(arguments, QString(), nullptr, &listOutput, errorMessage)) {
            return -1;
        }
        return parseSevenZipListedSize(listOutput);
    }

    qint64 totalBytes = 0;

    QuaZip zip(archivePath);
    zip.setFileNameCodec("UTF-8");
    if (!zip.open(QuaZip::mdUnzip)) {
        if (errorMessage) {
            *errorMessage = zipErrorText(archivePath, zip.getZipError());
        }
        return -1;
    }

    if (!zip.goToFirstFile()) {
        const bool emptyArchive = zip.getZipError() == UNZ_OK;
        zip.close();
        if (emptyArchive) {
            return 0;
        }
        if (errorMessage) {
            *errorMessage = zipErrorText(archivePath, zip.getZipError());
        }
        return -1;
    }

    do {
        QuaZipFileInfo64 info;
        if (!zip.getCurrentFileInfo(&info)) {
            zip.close();
            if (errorMessage) {
                *errorMessage = zipErrorText(archivePath, zip.getZipError());
            }
            return -1;
        }

        if (!info.name.endsWith('/')) {
            totalBytes += static_cast<qint64>(info.uncompressedSize);
        }
    } while (zip.goToNextFile());

    zip.close();
    return totalBytes;
}

}  // namespace ZipUtil
