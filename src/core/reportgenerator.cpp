/*
 * DataClonePro - Report Generator Implementation
 * Copyright (C) 2026
 */

#include "reportgenerator.h"
#include <QFile>
#include <QTextStream>
#include <QStringConverter>
#include <QXmlStreamWriter>
#include <QXmlStreamReader>
#include <QSysInfo>

namespace {
const char* checksumAlgoName(ChecksumAlgorithm algo)
{
    switch (algo) {
        case ChecksumAlgorithm::MD5:      return "MD5";
        case ChecksumAlgorithm::XXH64:    return "XXH64";
        case ChecksumAlgorithm::XXH3:     return "XXH3";
        case ChecksumAlgorithm::XXH128:   return "XXH128";
        case ChecksumAlgorithm::BLAKE3:   return "BLAKE3";
        case ChecksumAlgorithm::SHA256:   return "SHA-256";
        case ChecksumAlgorithm::FileSize: return "FileSize";
        default:                          return "Unknown";
    }
}
}

ReportGenerator::ReportGenerator(const ReportConfig& config, QObject *parent)
    : QObject(parent)
    , m_config(config)
{
}

ReportGenerator::~ReportGenerator() = default;

void ReportGenerator::setTaskResult(const TaskResult& result)
{
    m_result = result;
}

void ReportGenerator::generateHTML(const QString& outputPath)
{
    QFile file(outputPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        emit errorOccurred(tr("Cannot create HTML file: %1").arg(outputPath));
        return;
    }
    
    QTextStream out(&file);
    out.setEncoding(QStringConverter::Utf8);
    out << generateHTMLContent();
    out.flush();
    
    if (out.status() != QTextStream::Ok || file.error() != QFile::NoError) {
        QString error = tr("Failed to write HTML file: %1").arg(file.errorString());
        file.close();
        QFile::remove(outputPath);
        emit errorOccurred(error);
        return;
    }
    file.close();
    
    emit reportGenerated("HTML", outputPath);
}

void ReportGenerator::generateMHL(const QString& outputPath)
{
    QFile file(outputPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        emit errorOccurred(tr("Cannot create MHL file: %1").arg(outputPath));
        return;
    }
    
    QTextStream out(&file);
    out.setEncoding(QStringConverter::Utf8);
    out << generateMHLContent();
    out.flush();
    
    if (out.status() != QTextStream::Ok || file.error() != QFile::NoError) {
        QString error = tr("Failed to write MHL file: %1").arg(file.errorString());
        file.close();
        QFile::remove(outputPath);
        emit errorOccurred(error);
        return;
    }
    file.close();
    
    emit reportGenerated("MHL", outputPath);
}

void ReportGenerator::generateChecksumTXT(const QString& outputPath)
{
    QFile file(outputPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        emit errorOccurred(tr("Cannot create TXT file: %1").arg(outputPath));
        return;
    }
    
    QTextStream out(&file);
    out.setEncoding(QStringConverter::Utf8);
    out << generateChecksumTXTContent();
    out.flush();
    
    if (out.status() != QTextStream::Ok || file.error() != QFile::NoError) {
        QString error = tr("Failed to write TXT file: %1").arg(file.errorString());
        file.close();
        QFile::remove(outputPath);
        emit errorOccurred(error);
        return;
    }
    file.close();
    
    emit reportGenerated("TXT", outputPath);
}

TaskResult ReportGenerator::parseMHL(const QString& filePath)
{
    TaskResult result;
    
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return result;
    }
    
    QXmlStreamReader xml(&file);
    
    while (!xml.atEnd() && !xml.hasError()) {
        QXmlStreamReader::TokenType token = xml.readNext();
        
        if (token == QXmlStreamReader::StartElement) {
            if (xml.name() == QString("hashlist")) {
                
            } else if (xml.name() == QString("creatorinfo")) {
                while (!(xml.tokenType() == QXmlStreamReader::EndElement && 
                         xml.name() == QString("creatorinfo"))) {
                    if (xml.atEnd() || xml.hasError()) break;
                    xml.readNext();
                    
                    if (xml.tokenType() == QXmlStreamReader::StartElement) {
                        if (xml.name() == QString("creationdate")) {
                            result.endTime = QDateTime::fromString(xml.readElementText(), Qt::ISODate);
                        }
                    }
                }
            } else if (xml.name() == QString("hash")) {
                FileResult fileResult;
                int hashPriority = 0;
                
                while (!(xml.tokenType() == QXmlStreamReader::EndElement && 
                         xml.name() == QString("hash"))) {
                    if (xml.atEnd() || xml.hasError()) break;
                    xml.readNext();
                    
                    if (xml.tokenType() == QXmlStreamReader::StartElement) {
                        if (xml.name() == QString("path")) {
                            QXmlStreamAttributes attrs = xml.attributes();
                            if (attrs.hasAttribute("size")) {
                                fileResult.size = attrs.value("size").toLongLong();
                            }
                            fileResult.fileName = xml.readElementText();
                        } else if (xml.name() == QString("file")) {
                            fileResult.fileName = xml.readElementText();
                        } else if (xml.name() == QString("size")) {
                            fileResult.size = xml.readElementText().toLongLong();
                        } else if (xml.name() == QString("xxh128")) {
                            if (hashPriority < 7) {
                                fileResult.checksum = xml.readElementText();
                                fileResult.verified = true;
                                hashPriority = 7;
                            } else { xml.readElementText(); }
                        } else if (xml.name() == QString("xxh3")) {
                            if (hashPriority < 6) {
                                fileResult.checksum = xml.readElementText();
                                fileResult.verified = true;
                                hashPriority = 6;
                            } else { xml.readElementText(); }
                        } else if (xml.name() == QString("xxh64") || xml.name() == QString("xxhash64be")) {
                            if (hashPriority < 5) {
                                fileResult.checksum = xml.readElementText();
                                fileResult.verified = true;
                                hashPriority = 5;
                            } else { xml.readElementText(); }
                        } else if (xml.name() == QString("md5")) {
                            if (hashPriority < 4) {
                                fileResult.checksum = xml.readElementText();
                                fileResult.verified = true;
                                hashPriority = 4;
                            } else { xml.readElementText(); }
                        } else if (xml.name() == QString("sha1")) {
                            if (hashPriority < 3) {
                                fileResult.checksum = xml.readElementText();
                                fileResult.verified = true;
                                hashPriority = 3;
                            } else { xml.readElementText(); }
                        } else if (xml.name() == QString("c4")) {
                            if (hashPriority < 2) {
                                fileResult.checksum = xml.readElementText();
                                fileResult.verified = true;
                                hashPriority = 2;
                            } else { xml.readElementText(); }
                        } else if (xml.name() == QString("sha256")) {
                            if (hashPriority < 1) {
                                fileResult.checksum = xml.readElementText();
                                fileResult.verified = true;
                                hashPriority = 1;
                            } else { xml.readElementText(); }
                        }
                    }
                }
                
                result.fileResults.append(fileResult);
                result.totalFiles++;
                result.totalBytes += fileResult.size;
                if (fileResult.verified) {
                    result.successFiles++;
                    result.copiedBytes += fileResult.size;
                } else {
                    
                    
                    result.failedFiles++;
                }
            }
        }
    }
    
    if (xml.hasError()) {
        qWarning() << "ReportGenerator: MHL parse error:" << xml.errorString()
                   << "at line" << xml.lineNumber() << "column" << xml.columnNumber();
        result.fileResults.clear();
        result.totalFiles = 0;
        result.successFiles = 0;
        result.failedFiles = 0;
        result.totalBytes = 0;
        result.copiedBytes = 0;
    }

    file.close();
    return result;
}

QString ReportGenerator::generateHTMLContent()
{
    QString html;
    QTextStream out(&html);
    
    out << "<!DOCTYPE html>\n";
    out << "<html lang=\"en\">\n";
    out << "<head>\n";
    out << "  <meta charset=\"UTF-8\">\n";
    out << "  <meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">\n";
    out << "  <title>" << tr("Copy Report") << " - " << m_result.taskName.toHtmlEscaped() << "</title>\n";
    out << "  <style>\n";
    out << "    body { font-family: Arial, sans-serif; margin: 20px; }\n";
    out << "    h1 { color: #333; }\n";
    out << "    .summary { background: #f5f5f5; padding: 15px; margin-bottom: 20px; }\n";
    out << "    table { width: 100%; border-collapse: collapse; }\n";
    out << "    th, td { border: 1px solid #ddd; padding: 8px; text-align: left; }\n";
    out << "    th { background: #73c991; color: white; }\n";
    out << "    .success { color: green; }\n";
    out << "    .failed { color: red; }\n";
    out << "  </style>\n";
    out << "</head>\n";
    out << "<body>\n";
    
    out << "  <h1>" << tr("Copy Report") << "</h1>\n";
    
    out << "  <div class=\"summary\">\n";
    out << "    <h2>" << tr("Summary") << "</h2>\n";
    out << "    <p><strong>" << tr("Task Name:") << "</strong> " << m_result.taskName.toHtmlEscaped() << "</p>\n";
    out << "    <p><strong>" << tr("Source:") << "</strong> " << m_result.sourcePath.toHtmlEscaped() << "</p>\n";
    out << "    <p><strong>" << tr("Destinations:") << "</strong> " << m_result.destinationPaths.join(", ").toHtmlEscaped() << "</p>\n";
    out << "    <p><strong>" << tr("Start Time:") << "</strong> " << m_result.startTime.toString(Qt::ISODate) << "</p>\n";
    out << "    <p><strong>" << tr("End Time:") << "</strong> " << m_result.endTime.toString(Qt::ISODate) << "</p>\n";
    out << "    <p><strong>" << tr("Duration:") << "</strong> " << formatDuration(m_result.getDurationSeconds()) << "</p>\n";
    out << "    <p><strong>" << tr("Total Files:") << "</strong> " << m_result.totalFiles << "</p>\n";
    out << "    <p><strong>" << tr("Successful:") << "</strong> <span class=\"success\">" << m_result.successFiles << "</span></p>\n";
    out << "    <p><strong>" << tr("Failed:") << "</strong> <span class=\"failed\">" << m_result.failedFiles << "</span></p>\n";
    out << "    <p><strong>" << tr("Skipped:") << "</strong> " << m_result.skippedFiles << "</p>\n";
    out << "    <p><strong>" << tr("Total Size:") << "</strong> " << formatFileSize(m_result.totalBytes) << "</p>\n";

    out << "    <p><strong>" << tr("Average Speed:") << "</strong> " << formatSpeed(m_result.avgSpeedMBps * 1024.0 * 1024.0) << "</p>\n";

    out << "  </div>\n";
    
    int totalFileCount = static_cast<int>(m_result.fileResults.size());

    out << "  <h2>" << tr("File List") << "</h2>\n";
    out << "  <table>\n";
    out << "    <tr>\n";
    out << "      <th>" << tr("File Name") << "</th>\n";
    out << "      <th>" << tr("Size") << "</th>\n";
    out << "      <th>" << tr("Checksum (%1)").arg(checksumAlgoName(m_result.checksumAlgorithm)) << "</th>\n";
    out << "      <th>" << tr("Status") << "</th>\n";
    out << "    </tr>\n";
    
    for (int i = 0; i < totalFileCount; ++i) {
        const auto& file = m_result.fileResults[i];
        out << "    <tr>\n";
        out << "      <td>" << file.fileName.toHtmlEscaped() << "</td>\n";
        out << "      <td>" << formatFileSize(file.size) << "</td>\n";
        out << "      <td>" << formatChecksumDisplay(file.checksum, m_result.checksumAlgorithm).toHtmlEscaped() << "</td>\n";
        out << "      <td class=\"" << (file.verified ? "success" : "failed") << "\">";
        out << (file.verified ? tr("Verified") : file.errorMessage.toHtmlEscaped()) << "</td>\n";
        out << "    </tr>\n";
    }
    
    out << "  </table>\n";
    out << "</body>\n";
    out << "</html>\n";
    
    return html;
}

QString ReportGenerator::generateMHLContent()
{
    QString mhl;
    QXmlStreamWriter xml(&mhl);
    
    xml.setAutoFormatting(true);
    xml.setAutoFormattingIndent(2);
    xml.writeStartDocument();
    
    
    xml.writeStartElement("hashlist");
    xml.writeDefaultNamespace("urn:ASC:MHL:v2.0");
    xml.writeAttribute("version", "2.0");
    
    
    xml.writeStartElement("creatorinfo");
    xml.writeTextElement("creationdate",
        QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    xml.writeTextElement("hostname", QSysInfo::machineHostName());
    xml.writeStartElement("tool");
    xml.writeAttribute("version", "1.0.0");
    xml.writeCharacters("DataClonePro");
    xml.writeEndElement(); 
    xml.writeEndElement(); 
    
    
    xml.writeStartElement("processinfo");
    xml.writeTextElement("process", "transfer");
    xml.writeEndElement(); 
    
    
    xml.writeStartElement("hashes");
    
    for (const auto& file : m_result.fileResults) {
        
        if (file.checksum.isEmpty()) continue;
        
        QString hashType;
        switch (m_result.checksumAlgorithm) {
            case ChecksumAlgorithm::MD5:    hashType = "md5"; break;
            case ChecksumAlgorithm::XXH64:  hashType = "xxh64"; break;
            case ChecksumAlgorithm::XXH3:   hashType = "xxh3"; break;
            case ChecksumAlgorithm::XXH128: hashType = "xxh128"; break;
            default: break;
        }
        
        if (hashType.isEmpty()) continue;
        
        xml.writeStartElement("hash");
        
        
        xml.writeStartElement("path");
        xml.writeAttribute("size", QString::number(file.size));
        xml.writeCharacters(QString(file.fileName).replace('\\', '/'));
        xml.writeEndElement(); 
        
        
        xml.writeStartElement(hashType);
        xml.writeAttribute("action", file.verified ? "verified" : "failed");
        if (m_result.endTime.isValid()) {
            xml.writeAttribute("hashdate", m_result.endTime.toUTC().toString(Qt::ISODate));
        }
        xml.writeCharacters(file.checksum);
        xml.writeEndElement(); 
        
        xml.writeEndElement(); 
    }
    
    xml.writeEndElement(); 
    xml.writeEndElement(); 
    xml.writeEndDocument();
    
    return mhl;
}

QString ReportGenerator::generateChecksumTXTContent()
{
    QString content;
    content.reserve(m_result.fileResults.size() * 128);
    QTextStream stream(&content);
    for (const auto& file : m_result.fileResults) {
        if (file.checksum.isEmpty()) continue;
        stream << file.checksum << ' ' << file.fileName << '\n';
    }
    return content;
}

QString ReportGenerator::formatFileSize(qint64 bytes)
{
    const char* units[] = {"B", "KB", "MB", "GB", "TB"};
    int unitIndex = 0;
    double size = bytes;
    
    while (size >= 1024 && unitIndex < 4) {
        size /= 1024;
        unitIndex++;
    }
    
    return QString("%1 %2").arg(size, 0, 'f', 2).arg(units[unitIndex]);
}

QString ReportGenerator::formatDuration(double seconds)
{
    int hours = static_cast<int>(seconds) / 3600;
    int minutes = (static_cast<int>(seconds) % 3600) / 60;
    int secs = static_cast<int>(seconds) % 60;
    
    if (hours > 0) {
        return QString("%1h %2m %3s").arg(hours).arg(minutes).arg(secs);
    } else if (minutes > 0) {
        return QString("%1m %2s").arg(minutes).arg(secs);
    } else {
        return QString("%1s").arg(secs);
    }
}

QString ReportGenerator::formatSpeed(double bytesPerSecond)
{
    if (bytesPerSecond <= 0) {
        return tr("0.00 MB/s");
    }

    const char* units[] = { "B/s", "KB/s", "MB/s", "GB/s" };
    int unitIndex = 0;
    double speed = bytesPerSecond;

    while (speed >= 1024 && unitIndex < 3) {
        speed /= 1024;
        unitIndex++;
    }

    return QString("%1 %2").arg(speed, 0, 'f', 2).arg(units[unitIndex]);
}

