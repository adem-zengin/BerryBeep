#include "SystemEmojiManager.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QUrl>
#include <QtConcurrentRun>
#include <QMetaObject>
#include <QDebug>
#include <QVector>
#include <QSettings>
#include <QSet>
#include <bb/data/JsonDataAccess>

#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netdb.h>
#include <unistd.h>
#include <cstring>

#include "mbedtls/net_sockets.h"
#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/error.h"

static const char *kEmojiDownloadUrl = "https://github.com/dmlls/whatsapp-emoji-linux/releases/latest/download/WhatsAppEmoji.ttf";

struct SfntTable {
    QByteArray tag;
    QByteArray data;
    quint32 checksum;
    quint32 offset;
};

static QStringList cfrFileNames()
{
    QStringList list;
    list << "SlatePro-Regular_Color.cfr"
         << "SlatePro-Medium_Color.cfr"
         << "SlatePro-Bold_Color.cfr"
         << "SlatePro-Light_Color.cfr"
         << "SlatePro-Italic_Color.cfr"
         << "SlatePro-MediumItalic_Color.cfr"
         << "SlatePro-BoldItalic_Color.cfr"
         << "SlatePro-LightItalic_Color.cfr";
    return list;
}

static quint16 readBE16(const QByteArray &b, int off)
{
    return (quint16)(((quint8)b[off] << 8) | (quint8)b[off + 1]);
}

static quint32 readBE32(const QByteArray &b, int off)
{
    return ((quint32)(quint8)b[off] << 24) |
           ((quint32)(quint8)b[off + 1] << 16) |
           ((quint32)(quint8)b[off + 2] << 8) |
           (quint32)(quint8)b[off + 3];
}

static void writeBE16(QByteArray &b, int off, quint16 v)
{
    b[off]     = (char)((v >> 8) & 0xFF);
    b[off + 1] = (char)(v & 0xFF);
}

static void writeBE32(QByteArray &b, int off, quint32 v)
{
    b[off]     = (char)((v >> 24) & 0xFF);
    b[off + 1] = (char)((v >> 16) & 0xFF);
    b[off + 2] = (char)((v >> 8) & 0xFF);
    b[off + 3] = (char)(v & 0xFF);
}

static quint32 calcSfntChecksum(const QByteArray &tableBytes)
{
    quint32 sum = 0;
    int len = tableBytes.size();
    int i = 0;
    while (i + 4 <= len) {
        sum += readBE32(tableBytes, i);
        i += 4;
    }
    if (i < len) {
        quint32 tail = 0;
        int shift = 24;
        while (i < len) {
            tail |= ((quint32)(quint8)tableBytes[i] << shift);
            shift -= 8;
            i++;
        }
        sum += tail;
    }
    return sum;
}

SystemEmojiManager::SystemEmojiManager(QObject *parent)
    : QObject(parent)
    , m_rootAvailable(false)
    , m_enabled(false)
    , m_externalDetected(false)
    , m_busy(false)
    , m_progress(0)
    , m_catalogLoaded(false)
{
    refreshStatus();
    loadRecentEmojis();
}

SystemEmojiManager::~SystemEmojiManager()
{
}

void SystemEmojiManager::setBusyState(bool isBusy, const QString &text, int pct)
{
    m_busy = isBusy;
    m_busyText = text;
    m_progress = pct;
    emit busyChanged();
}

void SystemEmojiManager::onWorkerProgress(const QString &text, int pct)
{
    if (m_busy) {
        setBusyState(true, text, pct);
    }
}

void SystemEmojiManager::refreshStatus()
{
    m_rootAvailable = QFile::exists("/bin/__root");
    bool addonInstalled = QFile::exists("/var/addons/emojifix/NotoColorEmoji.ttf");

    if (addonInstalled) {
        m_enabled = true;
        m_externalDetected = false;
        m_statusText = "Active — System emoji update installed (reopen apps to apply).";
    } else {
        m_enabled = false;
        QFileInfo sysFont("/base/usr/fonts/font_repository/monotype/NotoColorEmoji.ttf");
        // Stock BB10 NotoColorEmoji.ttf is ~2-3 MB; modern Unicode 15/16 emoji fonts are > 8 MB
        if (sysFont.exists() && sysFont.size() > (8LL * 1024LL * 1024LL)) {
            m_externalDetected = true;
            m_statusText = "External emoji update detected on system. Toggle on to replace and manage here.";
        } else {
            m_externalDetected = false;
            if (!m_rootAvailable) {
                m_statusText = "Root access (/bin/__root) is required to update system emojis.";
            } else {
                m_statusText = "Updates BB10 native apps to Unicode 16.0 color emojis (~27 MB download).";
            }
        }
    }
    emit stateChanged();
}

void SystemEmojiManager::setEnabled(bool enable)
{
    if (m_busy) return;
    if (!m_rootAvailable) {
        emit operationFinished(false, "Root access (/bin/__root) not found.");
        emit stateChanged();
        return;
    }

    if (enable) {
        setBusyState(true, "Downloading emoji update... 0%", 0);
        QtConcurrent::run(this, &SystemEmojiManager::runDownloadAndApplyWorker);
    } else {
        setBusyState(true, "Reverting system emoji update...", 0);
        QtConcurrent::run(this, &SystemEmojiManager::runRevertWorker);
    }
}

bool SystemEmojiManager::downloadFileWithMbedTls(const QString &startUrl, const QString &outPath, QString &errMsg)
{
    QUrl currentUrl = QUrl::fromEncoded(startUrl.toUtf8());

    for (int hop = 0; hop < 8; ++hop) {
        QString host = currentUrl.host();
        int port = currentUrl.port(443);
        if (host.isEmpty()) {
            errMsg = "Invalid download URL.";
            return false;
        }

        QByteArray hostUtf8 = host.toUtf8();
        QByteArray portUtf8 = QByteArray::number(port);
        QByteArray pathAndQuery = currentUrl.encodedPath();
        if (pathAndQuery.isEmpty()) pathAndQuery = "/";
        if (currentUrl.hasQuery()) {
            pathAndQuery.append('?');
            pathAndQuery.append(currentUrl.encodedQuery());
        }

        mbedtls_net_context serverFd;
        mbedtls_ssl_context ssl;
        mbedtls_ssl_config conf;
        mbedtls_entropy_context entropy;
        mbedtls_ctr_drbg_context ctrDrbg;

        mbedtls_net_init(&serverFd);
        mbedtls_ssl_init(&ssl);
        mbedtls_ssl_config_init(&conf);
        mbedtls_entropy_init(&entropy);
        mbedtls_ctr_drbg_init(&ctrDrbg);

        const char *pers = "berrybeep_emoji_dl";
        int ret = mbedtls_ctr_drbg_seed(&ctrDrbg, mbedtls_entropy_func, &entropy,
                                        (const unsigned char *)pers, strlen(pers));
        if (ret != 0) {
            errMsg = "TLS RNG init failed.";
            mbedtls_net_free(&serverFd);
            mbedtls_ssl_free(&ssl);
            mbedtls_ssl_config_free(&conf);
            mbedtls_ctr_drbg_free(&ctrDrbg);
            mbedtls_entropy_free(&entropy);
            return false;
        }

        ret = mbedtls_net_connect(&serverFd, hostUtf8.constData(), portUtf8.constData(), MBEDTLS_NET_PROTO_TCP);
        if (ret != 0) {
            errMsg = "TCP connect failed to " + host;
            mbedtls_net_free(&serverFd);
            mbedtls_ssl_free(&ssl);
            mbedtls_ssl_config_free(&conf);
            mbedtls_ctr_drbg_free(&ctrDrbg);
            mbedtls_entropy_free(&entropy);
            return false;
        }

        struct timeval tv;
        tv.tv_sec = 45;
        tv.tv_usec = 0;
        setsockopt(serverFd.fd, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tv, sizeof(tv));
        setsockopt(serverFd.fd, SOL_SOCKET, SO_SNDTIMEO, (const char *)&tv, sizeof(tv));

        mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT,
                                    MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
        mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_NONE);
        mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &ctrDrbg);

        ret = mbedtls_ssl_setup(&ssl, &conf);
        if (ret == 0) ret = mbedtls_ssl_set_hostname(&ssl, hostUtf8.constData());
        mbedtls_ssl_set_bio(&ssl, &serverFd, mbedtls_net_send, mbedtls_net_recv, NULL);

        while (ret == 0 && (ret = mbedtls_ssl_handshake(&ssl)) != 0) {
            if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
                break;
            }
        }
        if (ret != 0) {
            char errBuf[128];
            mbedtls_strerror(ret, errBuf, sizeof(errBuf));
            errMsg = QString("TLS handshake failed (%1): %2").arg(host).arg(QString::fromLatin1(errBuf));
            mbedtls_ssl_free(&ssl);
            mbedtls_net_free(&serverFd);
            mbedtls_ssl_config_free(&conf);
            mbedtls_ctr_drbg_free(&ctrDrbg);
            mbedtls_entropy_free(&entropy);
            return false;
        }

        QByteArray req;
        req.append("GET ");
        req.append(pathAndQuery);
        req.append(" HTTP/1.1\r\n");
        req.append("Host: ");
        req.append(hostUtf8);
        req.append("\r\n");
        req.append("User-Agent: BerryBeep-BB10/1.2\r\n");
        req.append("Accept: */*\r\n");
        req.append("Connection: close\r\n\r\n");

        int written = 0;
        while (written < req.size()) {
            int w = mbedtls_ssl_write(&ssl, (const unsigned char *)req.constData() + written, req.size() - written);
            if (w == MBEDTLS_ERR_SSL_WANT_READ || w == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (w <= 0) {
                errMsg = "TLS write failed.";
                mbedtls_ssl_free(&ssl);
                mbedtls_net_free(&serverFd);
                mbedtls_ssl_config_free(&conf);
                mbedtls_ctr_drbg_free(&ctrDrbg);
                mbedtls_entropy_free(&entropy);
                return false;
            }
            written += w;
        }

        // Read HTTP response headers
        QByteArray headerBuf;
        int headerEnd = -1;
        unsigned char buf[16384];
        while (headerEnd < 0) {
            int r = mbedtls_ssl_read(&ssl, buf, sizeof(buf));
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (r <= 0) break;
            headerBuf.append((const char *)buf, r);
            headerEnd = headerBuf.indexOf("\r\n\r\n");
            if (headerBuf.size() > 65536 && headerEnd < 0) break;
        }

        if (headerEnd < 0) {
            errMsg = "Invalid HTTP response from " + host;
            mbedtls_ssl_free(&ssl);
            mbedtls_net_free(&serverFd);
            mbedtls_ssl_config_free(&conf);
            mbedtls_ctr_drbg_free(&ctrDrbg);
            mbedtls_entropy_free(&entropy);
            return false;
        }

        QByteArray rawHeaders = headerBuf.left(headerEnd);
        QByteArray initialBody = headerBuf.mid(headerEnd + 4);

        int statusCode = 0;
        QString locationHeader;
        qint64 contentLength = -1;
        bool isChunked = false;

        QList<QByteArray> lines = rawHeaders.split('\n');
        for (int i = 0; i < lines.size(); ++i) {
            QByteArray line = lines.at(i).trimmed();
            if (i == 0) {
                QList<QByteArray> parts = line.split(' ');
                if (parts.size() >= 2) statusCode = parts.at(1).toInt();
            } else {
                int colon = line.indexOf(':');
                if (colon > 0) {
                    QByteArray k = line.left(colon).trimmed().toLower();
                    QByteArray v = line.mid(colon + 1).trimmed();
                    if (k == "location") locationHeader = QString::fromUtf8(v);
                    else if (k == "content-length") contentLength = v.toLongLong();
                    else if (k == "transfer-encoding" && v.toLower().contains("chunked")) isChunked = true;
                }
            }
        }

        if ((statusCode == 301 || statusCode == 302 || statusCode == 303 || statusCode == 307 || statusCode == 308) && !locationHeader.isEmpty()) {
            mbedtls_ssl_close_notify(&ssl);
            mbedtls_ssl_free(&ssl);
            mbedtls_net_free(&serverFd);
            mbedtls_ssl_config_free(&conf);
            mbedtls_ctr_drbg_free(&ctrDrbg);
            mbedtls_entropy_free(&entropy);
            currentUrl = currentUrl.resolved(QUrl::fromEncoded(locationHeader.toUtf8()));
            qDebug() << "[SystemEmoji] Redirect" << statusCode << "->" << currentUrl.toString().left(120);
            continue;
        }

        if (statusCode < 200 || statusCode >= 300) {
            errMsg = QString("HTTP %1 from %2").arg(statusCode).arg(host);
            mbedtls_ssl_free(&ssl);
            mbedtls_net_free(&serverFd);
            mbedtls_ssl_config_free(&conf);
            mbedtls_ctr_drbg_free(&ctrDrbg);
            mbedtls_entropy_free(&entropy);
            return false;
        }

        QFile::remove(outPath);
        QFile outFile(outPath);
        if (!outFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            errMsg = "Cannot create temporary download file.";
            mbedtls_ssl_free(&ssl);
            mbedtls_net_free(&serverFd);
            mbedtls_ssl_config_free(&conf);
            mbedtls_ctr_drbg_free(&ctrDrbg);
            mbedtls_entropy_free(&entropy);
            return false;
        }

        qint64 totalWritten = 0;
        qint64 lastReportedBytes = 0;

        if (!isChunked) {
            if (!initialBody.isEmpty()) {
                outFile.write(initialBody);
                totalWritten += initialBody.size();
            }
            while (true) {
                if (contentLength > 0 && totalWritten >= contentLength) break;
                int r = mbedtls_ssl_read(&ssl, buf, sizeof(buf));
                if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
                if (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || r == 0) break;
                if (r < 0) {
                    if (contentLength > 0 && totalWritten >= contentLength) break;
                    errMsg = "Download interrupted during TLS read.";
                    outFile.close();
                    QFile::remove(outPath);
                    mbedtls_ssl_free(&ssl);
                    mbedtls_net_free(&serverFd);
                    mbedtls_ssl_config_free(&conf);
                    mbedtls_ctr_drbg_free(&ctrDrbg);
                    mbedtls_entropy_free(&entropy);
                    return false;
                }
                outFile.write((const char *)buf, r);
                totalWritten += r;

                if (totalWritten - lastReportedBytes >= 262144 || (contentLength > 0 && totalWritten >= contentLength)) {
                    lastReportedBytes = totalWritten;
                    int pct = (contentLength > 0) ? (int)((totalWritten * 100) / contentLength) : 0;
                    if (pct > 100) pct = 100;
                    double recMb = totalWritten / (1024.0 * 1024.0);
                    QString txt;
                    if (contentLength > 0) {
                        double totMb = contentLength / (1024.0 * 1024.0);
                        txt = QString("Downloading emoji update... %1% (%2 / %3 MB)")
                                  .arg(pct).arg(recMb, 0, 'f', 1).arg(totMb, 0, 'f', 1);
                    } else {
                        txt = QString("Downloading emoji update... %1 MB").arg(recMb, 0, 'f', 1);
                    }
                    QMetaObject::invokeMethod(this, "onWorkerProgress", Qt::QueuedConnection,
                                              Q_ARG(QString, txt), Q_ARG(int, pct));
                }
            }
        } else {
            // Streamed chunked decoding
            QByteArray chunkBuf = initialBody;
            bool doneChunks = false;
            while (!doneChunks) {
                while (true) {
                    int crlf = chunkBuf.indexOf("\r\n");
                    if (crlf < 0) break;
                    QByteArray sizeLine = chunkBuf.left(crlf).trimmed();
                    int semi = sizeLine.indexOf(';');
                    if (semi >= 0) sizeLine = sizeLine.left(semi);
                    bool ok = false;
                    int chunkLen = sizeLine.toInt(&ok, 16);
                    if (!ok) { doneChunks = true; break; }
                    if (chunkLen == 0) { doneChunks = true; break; }
                    if (chunkBuf.size() < crlf + 2 + chunkLen + 2) break;
                    outFile.write(chunkBuf.constData() + crlf + 2, chunkLen);
                    totalWritten += chunkLen;
                    chunkBuf.remove(0, crlf + 2 + chunkLen + 2);
                }
                if (doneChunks) break;
                int r = mbedtls_ssl_read(&ssl, buf, sizeof(buf));
                if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
                if (r <= 0) break;
                chunkBuf.append((const char *)buf, r);
                if (totalWritten - lastReportedBytes >= 262144) {
                    lastReportedBytes = totalWritten;
                    double recMb = totalWritten / (1024.0 * 1024.0);
                    QMetaObject::invokeMethod(this, "onWorkerProgress", Qt::QueuedConnection,
                                              Q_ARG(QString, QString("Downloading emoji update... %1 MB").arg(recMb, 0, 'f', 1)),
                                              Q_ARG(int, 0));
                }
            }
        }

        outFile.flush();
        outFile.close();

        mbedtls_ssl_close_notify(&ssl);
        mbedtls_ssl_free(&ssl);
        mbedtls_net_free(&serverFd);
        mbedtls_ssl_config_free(&conf);
        mbedtls_ctr_drbg_free(&ctrDrbg);
        mbedtls_entropy_free(&entropy);

        if (totalWritten < 1024 * 1024) {
            QFile::remove(outPath);
            errMsg = QString("Downloaded file too small (%1 bytes).").arg(totalWritten);
            return false;
        }
        return true;
    }

    errMsg = "Too many HTTP redirects.";
    return false;
}

bool SystemEmojiManager::runRootScript(const QString &script, const QString &expectedMarker, QString &outLog, int timeoutMs)
{
    QProcess proc;
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start("/bin/__root");
    if (!proc.waitForStarted(5000)) {
        outLog = "Failed to start /bin/__root";
        return false;
    }

    QByteArray payload = script.toUtf8();
    if (!payload.endsWith('\n')) payload.append('\n');
    payload.append("exit\n");
    proc.write(payload);
    proc.closeWriteChannel();

    if (!proc.waitForFinished(timeoutMs)) {
        proc.kill();
        outLog = "Root command timed out";
        return false;
    }

    outLog = QString::fromUtf8(proc.readAll());
    bool ok = (proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0);
    if (ok && !expectedMarker.isEmpty()) {
        ok = outLog.contains(expectedMarker);
    }
    return ok;
}

bool SystemEmojiManager::patchFontNameToNoto(const QString &inputPath, const QString &outputPath, QString &errMsg)
{
    QFile inFile(inputPath);
    if (!inFile.open(QIODevice::ReadOnly)) {
        errMsg = "Cannot open downloaded font file.";
        return false;
    }
    QByteArray raw = inFile.readAll();
    inFile.close();

    if (raw.size() < 12) {
        errMsg = "Invalid TTF header.";
        return false;
    }

    quint32 sfntVersion = readBE32(raw, 0);
    quint16 numTables = readBE16(raw, 4);
    if (raw.size() < 12 + numTables * 16) {
        errMsg = "Corrupt TTF table directory.";
        return false;
    }

    QVector<SfntTable> tables;
    tables.reserve(numTables);
    int nameIdx = -1;
    int headIdx = -1;

    for (int i = 0; i < numTables; ++i) {
        int recOff = 12 + i * 16;
        SfntTable t;
        t.tag = raw.mid(recOff, 4);
        t.checksum = readBE32(raw, recOff + 4);
        quint32 off = readBE32(raw, recOff + 8);
        quint32 len = readBE32(raw, recOff + 12);
        if ((qint64)off + (qint64)len > raw.size()) {
            errMsg = "TTF table out of bounds.";
            return false;
        }
        t.data = raw.mid((int)off, (int)len);
        t.offset = 0;
        if (t.tag == "name") nameIdx = i;
        if (t.tag == "head") headIdx = i;
        tables.append(t);
    }

    raw.clear();

    if (nameIdx < 0 || headIdx < 0) {
        errMsg = "Missing name or head table in font.";
        return false;
    }

    const QByteArray &origName = tables[nameIdx].data;
    if (origName.size() < 6) {
        errMsg = "Invalid name table.";
        return false;
    }
    quint16 nameFormat = readBE16(origName, 0);
    quint16 nameCount = readBE16(origName, 2);
    quint16 origStrOff = readBE16(origName, 4);
    if (origName.size() < 6 + nameCount * 12 || origStrOff > origName.size()) {
        errMsg = "Corrupt name records.";
        return false;
    }

    QByteArray newNameHeader;
    newNameHeader.resize(6 + nameCount * 12);
    writeBE16(newNameHeader, 0, 0);
    writeBE16(newNameHeader, 2, nameCount);
    quint16 newStrOff = (quint16)newNameHeader.size();
    writeBE16(newNameHeader, 4, newStrOff);

    QByteArray newStrPool;
    for (int i = 0; i < nameCount; ++i) {
        int rOff = 6 + i * 12;
        quint16 platformID = readBE16(origName, rOff);
        quint16 encodingID = readBE16(origName, rOff + 2);
        quint16 languageID = readBE16(origName, rOff + 4);
        quint16 nameID     = readBE16(origName, rOff + 6);
        quint16 strLen     = readBE16(origName, rOff + 8);
        quint16 strRelOff  = readBE16(origName, rOff + 10);

        int absOff = (int)origStrOff + (int)strRelOff;
        QByteArray strBytes = (absOff + strLen <= origName.size()) ? origName.mid(absOff, strLen) : QByteArray();

        if (nameID == 1 || nameID == 3 || nameID == 4 || nameID == 6 || nameID == 16) {
            bool isUtf16 = (platformID == 3 || platformID == 0);
            QString decoded;
            if (isUtf16) {
                int chars = strBytes.size() / 2;
                decoded.reserve(chars);
                for (int c = 0; c < chars; ++c) {
                    decoded.append(QChar(readBE16(strBytes, c * 2)));
                }
            } else {
                decoded = QString::fromLatin1(strBytes);
            }

            QString replacement = (nameID == 6) ? QString("NotoColorEmoji") : QString("Noto Color Emoji");
            QString updated = decoded;
            updated.replace("Apple Color Emoji", replacement, Qt::CaseInsensitive);
            updated.replace("AppleColorEmoji", "NotoColorEmoji", Qt::CaseInsensitive);
            updated.replace("WhatsApp Emoji", replacement, Qt::CaseInsensitive);
            updated.replace("WhatsAppEmoji", (nameID == 6) ? QString("NotoColorEmoji") : replacement, Qt::CaseInsensitive);
            if (nameID == 1 || nameID == 4 || nameID == 16) updated = "Noto Color Emoji";
            if (nameID == 6) updated = "NotoColorEmoji";

            if (isUtf16) {
                QByteArray enc;
                enc.resize(updated.size() * 2);
                for (int c = 0; c < updated.size(); ++c) {
                    writeBE16(enc, c * 2, updated.at(c).unicode());
                }
                strBytes = enc;
            } else {
                strBytes = updated.toLatin1();
            }
        }

        quint16 outRelOff = (quint16)newStrPool.size();
        newStrPool.append(strBytes);

        writeBE16(newNameHeader, rOff, platformID);
        writeBE16(newNameHeader, rOff + 2, encodingID);
        writeBE16(newNameHeader, rOff + 4, languageID);
        writeBE16(newNameHeader, rOff + 6, nameID);
        writeBE16(newNameHeader, rOff + 8, (quint16)strBytes.size());
        writeBE16(newNameHeader, rOff + 10, outRelOff);
    }

    Q_UNUSED(nameFormat);
    tables[nameIdx].data = newNameHeader + newStrPool;

    if (tables[headIdx].data.size() < 12) {
        errMsg = "Invalid head table.";
        return false;
    }
    writeBE32(tables[headIdx].data, 8, 0);

    int headerSize = 12 + numTables * 16;
    quint32 curOff = (quint32)headerSize;
    for (int i = 0; i < numTables; ++i) {
        tables[i].checksum = calcSfntChecksum(tables[i].data);
        tables[i].offset = curOff;
        quint32 paddedLen = ((quint32)tables[i].data.size() + 3U) & ~3U;
        curOff += paddedLen;
    }

    QByteArray outFont;
    outFont.resize((int)curOff);
    outFont.fill('\0');

    quint16 searchRange = 1;
    quint16 entrySelector = 0;
    while (searchRange * 2 <= numTables) {
        searchRange *= 2;
        entrySelector++;
    }
    searchRange *= 16;
    quint16 rangeShift = numTables * 16 - searchRange;

    writeBE32(outFont, 0, sfntVersion);
    writeBE16(outFont, 4, numTables);
    writeBE16(outFont, 6, searchRange);
    writeBE16(outFont, 8, entrySelector);
    writeBE16(outFont, 10, rangeShift);

    for (int i = 0; i < numTables; ++i) {
        int recOff = 12 + i * 16;
        memcpy(outFont.data() + recOff, tables[i].tag.constData(), 4);
        writeBE32(outFont, recOff + 4, tables[i].checksum);
        writeBE32(outFont, recOff + 8, tables[i].offset);
        writeBE32(outFont, recOff + 12, (quint32)tables[i].data.size());
        memcpy(outFont.data() + tables[i].offset, tables[i].data.constData(), tables[i].data.size());
    }

    quint32 fullSum = calcSfntChecksum(outFont);
    quint32 adjustment = 0xB1B0AFBAU - fullSum;
    writeBE32(outFont, (int)tables[headIdx].offset + 8, adjustment);

    QFile outFile(outputPath);
    if (!outFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        errMsg = "Cannot write patched font to work directory.";
        return false;
    }
    qint64 written = outFile.write(outFont);
    outFile.close();
    if (written != outFont.size()) {
        errMsg = "Incomplete write for patched font.";
        return false;
    }
    return true;
}

bool SystemEmojiManager::patchColorCfr(const QString &cfrPath, QString &errMsg)
{
    QFile f(cfrPath);
    if (!f.open(QIODevice::ReadOnly)) {
        errMsg = "Cannot open CFR: " + cfrPath;
        return false;
    }
    QString xml = QString::fromUtf8(f.readAll());
    f.close();

    int notoPos = xml.indexOf("NotoColorEmoji.ttf");
    if (notoPos < 0) return true;

    int compStart = xml.lastIndexOf("<ComponentDef", notoPos);
    int compEnd = xml.indexOf("</ComponentDef>", notoPos);
    if (compStart < 0) compStart = qMax(0, notoPos - 300);
    if (compEnd < 0) compEnd = qMin(xml.size(), notoPos + 800);

    int usetPos = xml.indexOf("uset=\"", compStart);
    if (usetPos < 0 || usetPos > compEnd) {
        usetPos = xml.indexOf("uset=\"", notoPos);
    }
    if (usetPos >= 0 && usetPos < compEnd + 600) {
        int valStart = usetPos + 6;
        int valEnd = xml.indexOf('"', valStart);
        if (valEnd > valStart) {
            QString curUset = xml.mid(valStart, valEnd - valStart);
            // Full BMP + SMP Unicode 16.0 emoji ranges (preserving ASCII/digits untouched!)
            // Includes U+2763-U+2764 (❤️), U+2600-U+27BF (☀️✈️✂️❗✉️), U+20E3 (keycaps),
            // U+1F000-U+1FAFF, ZWJ U+200D, VS15/16 U+FE0E-U+FE0F, and flag tags U+E0030-U+E007F.
            QStringList ranges;
            ranges << "[\\u200d]"
                   << "[\\u203c]"
                   << "[\\u2049]"
                   << "[\\u20e3]"
                   << "[\\u2122]"
                   << "[\\u2139]"
                   << "[\\u2194-\\u2199]"
                   << "[\\u21a9-\\u21aa]"
                   << "[\\u231a-\\u231b]"
                   << "[\\u2328]"
                   << "[\\u23cf]"
                   << "[\\u23e9-\\u23f3]"
                   << "[\\u23f8-\\u23fa]"
                   << "[\\u24c2]"
                   << "[\\u25aa-\\u25ab]"
                   << "[\\u25b6]"
                   << "[\\u25c0]"
                   << "[\\u25fb-\\u25fe]"
                   << "[\\u2600-\\u27bf]"
                   << "[\\u2763-\\u2764]"
                   << "[\\u2934-\\u2935]"
                   << "[\\u2b05-\\u2b07]"
                   << "[\\u2b1b-\\u2b1c]"
                   << "[\\u2b50]"
                   << "[\\u2b55]"
                   << "[\\u3030]"
                   << "[\\u303d]"
                   << "[\\u3297]"
                   << "[\\u3299]"
                   << "[\\ufe0e-\\ufe0f]"
                   << "[\\u1f1e6-\\u1f1ff]"
                   << "[\\u1f680-\\u1faff]"
                   << "[\\ue0030-\\ue007f]";

            QString additions;
            for (int r = 0; r < ranges.size(); ++r) {
                if (!curUset.contains(ranges.at(r), Qt::CaseInsensitive)) {
                    additions += " " + ranges.at(r);
                }
            }

            if (!additions.isEmpty()) {
                int closeBracket = curUset.lastIndexOf(']');
                QString newUset = (closeBracket >= 0)
                                  ? (curUset.left(closeBracket) + additions + " " + curUset.mid(closeBracket))
                                  : (curUset + additions);
                xml.replace(valStart, valEnd - valStart, newUset);
            }
        }
    }

    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        errMsg = "Cannot write patched CFR: " + cfrPath;
        return false;
    }
    f.write(xml.toUtf8());
    f.close();
    return true;
}

static quint16 rdU16(const unsigned char *p) { return (quint16)((p[0] << 8) | p[1]); }
static quint32 rdU32(const unsigned char *p) { return ((quint32)p[0] << 24) | ((quint32)p[1] << 16) | ((quint32)p[2] << 8) | p[3]; }
static void wrU16(unsigned char *p, quint16 v) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)(v & 0xFF); }
static void wrU32(unsigned char *p, quint32 v) {
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)((v >> 16) & 0xFF);
    p[2] = (unsigned char)((v >> 8) & 0xFF);
    p[3] = (unsigned char)(v & 0xFF);
}

bool SystemEmojiManager::patchEmojisWsd(const QString &srcPath, const QString &dstPath)
{
    QFile in(srcPath);
    if (!in.open(QIODevice::ReadOnly)) return false;
    QByteArray data = in.readAll();
    in.close();
    if (data.size() < 20 || memcmp(data.constData(), "Wsdd", 4) != 0)
        return false;

    unsigned char *p = (unsigned char *)data.data();
    quint16 hdrLen  = rdU16(p + 8);
    quint16 rootCnt = rdU16(p + 12);
    if (hdrLen + (int)rootCnt * 10 > data.size())
        return false;

    // Zero outIdx for standalone BMP emojis (U+2764 heart, U+2708 plane, U+2600 sun, etc.);
    // keep country flags (U+1F1E6..U+1F1FF) and keycaps untouched.
    for (quint16 i = 0; i < rootCnt; ++i) {
        int o = hdrLen + i * 10;
        quint32 cp       = rdU32(p + o);
        quint16 childCnt = rdU16(p + o + 6);
        quint16 outIdx   = rdU16(p + o + 8);
        if (cp >= 0x2000 && cp <= 0x3FFF && childCnt == 0 && outIdx != 0) {
            wrU16(p + o + 8, 0);
        }
    }

    // Recompute Monotype WSD big-endian 32-bit zero-sum checksum in last 4 bytes
    int nWords = data.size() / 4;
    if (nWords >= 2) {
        quint32 sum = 0;
        for (int i = 0; i < nWords - 1; ++i)
            sum += rdU32(p + i * 4);
        wrU32(p + (nWords - 1) * 4, (quint32)(0u - sum));
    }

    QFile out(dstPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    out.write(data);
    out.close();
    return true;
}

void SystemEmojiManager::runDownloadAndApplyWorker()
{
    QString downloadedPath = QDir::tempPath() + "/berrybeep_emoji_dl.ttf";
    QString dlErr;
    if (!downloadFileWithMbedTls(QString::fromLatin1(kEmojiDownloadUrl), downloadedPath, dlErr)) {
        QFile::remove(downloadedPath);
        QMetaObject::invokeMethod(this, "onWorkerApplyFinished", Qt::QueuedConnection,
                                  Q_ARG(bool, false), Q_ARG(QString, "Download failed: " + dlErr));
        return;
    }

    QMetaObject::invokeMethod(this, "onWorkerProgress", Qt::QueuedConnection,
                              Q_ARG(QString, "Installing emoji update..."), Q_ARG(int, 100));

    QString workDir = "/tmp/berrybeep_emoji_work";
    QStringList cfrs = cfrFileNames();

    // PHASE 1 (root): Prepare work dir & backup original CFRs + emojis-subst-dict.wsd
    QString phase1;
    phase1 += "rm -rf " + workDir + "\n";
    phase1 += "mkdir -p " + workDir + "\n";
    phase1 += "chmod 777 " + workDir + "\n";
    phase1 += "mkdir -p /var/addons/emojifix/backup\n";
    phase1 += "if [ -L /base/usr/share/monotype/emojis-subst-dict.wsd ]; then rm -f /base/usr/share/monotype/emojis-subst-dict.wsd; fi\n";
    phase1 += "if [ ! -f /var/addons/emojifix/backup/emojis-subst-dict.wsd.orig ] && [ -f /base/usr/share/monotype/emojis-subst-dict.wsd ]; then cp /base/usr/share/monotype/emojis-subst-dict.wsd /var/addons/emojifix/backup/emojis-subst-dict.wsd.orig; fi\n";
    phase1 += "if [ -f /var/addons/emojifix/backup/emojis-subst-dict.wsd.orig ]; then cp /var/addons/emojifix/backup/emojis-subst-dict.wsd.orig \"" + workDir + "/emojis-subst-dict.wsd.orig\"; chmod 666 \"" + workDir + "/emojis-subst-dict.wsd.orig\"; fi\n";
    for (int i = 0; i < cfrs.size(); ++i) {
        QString name = cfrs.at(i);
        QString sysPath = "/base/usr/fonts/font_repository/monotype/" + name;
        QString bakPath = "/var/addons/emojifix/backup/" + name;
        QString wrkPath = workDir + "/" + name;
        phase1 += "if [ -L \"" + sysPath + "\" ]; then rm -f \"" + sysPath + "\"; fi\n";
        phase1 += "if [ ! -f \"" + bakPath + "\" ] && [ -f \"" + sysPath + "\" ]; then cp \"" + sysPath + "\" \"" + bakPath + "\"; fi\n";
        phase1 += "if [ -f \"" + bakPath + "\" ]; then cp \"" + bakPath + "\" \"" + wrkPath + "\"; chmod 666 \"" + wrkPath + "\"; fi\n";
    }
    phase1 += "echo PHASE1_OK\n";

    QString log1;
    if (!runRootScript(phase1, "PHASE1_OK", log1, 30000)) {
        QFile::remove(downloadedPath);
        QMetaObject::invokeMethod(this, "onWorkerApplyFinished", Qt::QueuedConnection,
                                  Q_ARG(bool, false), Q_ARG(QString, "Phase 1 failed: " + log1.left(200)));
        return;
    }

    // PHASE 2 (app user C++): Patch TTF name table + 8 CFR files
    QString patchErr;
    if (!patchFontNameToNoto(downloadedPath, workDir + "/NotoColorEmoji.ttf", patchErr)) {
        QFile::remove(downloadedPath);
        QString cleanupLog;
        runRootScript("rm -rf " + workDir + "\n", "", cleanupLog, 10000);
        QMetaObject::invokeMethod(this, "onWorkerApplyFinished", Qt::QueuedConnection,
                                  Q_ARG(bool, false), Q_ARG(QString, "Font patch failed: " + patchErr));
        return;
    }
    QFile::remove(downloadedPath);

    for (int i = 0; i < cfrs.size(); ++i) {
        QString wrkPath = workDir + "/" + cfrs.at(i);
        if (QFile::exists(wrkPath)) {
            if (!patchColorCfr(wrkPath, patchErr)) {
                QString cleanupLog;
                runRootScript("rm -rf " + workDir + "\n", "", cleanupLog, 10000);
                QMetaObject::invokeMethod(this, "onWorkerApplyFinished", Qt::QueuedConnection,
                                          Q_ARG(bool, false), Q_ARG(QString, "CFR patch failed: " + patchErr));
                return;
            }
        }
    }

    bool wsdPatched = false;
    if (QFile::exists(workDir + "/emojis-subst-dict.wsd.orig")) {
        wsdPatched = patchEmojisWsd(workDir + "/emojis-subst-dict.wsd.orig", workDir + "/emojis-subst-dict.wsd");
    }

    // PHASE 3 (root): Install to /var/addons/emojifix, create start.sh, apply live ln -sP overlays
    QString phase3;
    phase3 += "mkdir -p /var/addons/emojifix/cfr /var/addons/emojifix/init\n";
    phase3 += "cp \"" + workDir + "/NotoColorEmoji.ttf\" /var/addons/emojifix/NotoColorEmoji.ttf\n";
    phase3 += "chmod 644 /var/addons/emojifix/NotoColorEmoji.ttf\n";
    phase3 += "rm -f /var/addons/emojifix/empty.wsd\n";
    if (wsdPatched) {
        phase3 += "cp \"" + workDir + "/emojis-subst-dict.wsd\" /var/addons/emojifix/emojis-subst-dict.wsd\n";
        phase3 += "chmod 644 /var/addons/emojifix/emojis-subst-dict.wsd\n";
    }

    for (int i = 0; i < cfrs.size(); ++i) {
        QString name = cfrs.at(i);
        phase3 += "if [ -f \"" + workDir + "/" + name + "\" ]; then cp \"" + workDir + "/" + name + "\" \"/var/addons/emojifix/cfr/" + name + "\"; chmod 644 \"/var/addons/emojifix/cfr/" + name + "\"; fi\n";
    }

    phase3 += "cat << 'EOF_START' > /var/addons/emojifix/init/start.sh\n";
    phase3 += "#!/bin/sh\n";
    phase3 += "apply_links() {\n";
    phase3 += "  if [ -f /var/addons/emojifix/NotoColorEmoji.ttf ]; then\n";
    phase3 += "    ln -sP /var/addons/emojifix/NotoColorEmoji.ttf /base/usr/fonts/font_repository/monotype/NotoColorEmoji.ttf\n";
    phase3 += "  fi\n";
    phase3 += "  if [ -f /var/addons/emojifix/emojis-subst-dict.wsd ]; then\n";
    phase3 += "    ln -sP /var/addons/emojifix/emojis-subst-dict.wsd /base/usr/share/monotype/emojis-subst-dict.wsd\n";
    phase3 += "  fi\n";
    phase3 += "  for f in /var/addons/emojifix/cfr/*_Color.cfr; do\n";
    phase3 += "    if [ -f \"$f\" ]; then\n";
    phase3 += "      bn=$(basename \"$f\")\n";
    phase3 += "      ln -sP \"$f\" \"/base/usr/fonts/font_repository/monotype/$bn\"\n";
    phase3 += "    fi\n";
    phase3 += "  done\n";
    phase3 += "}\n";
    phase3 += "apply_links\n";
    phase3 += "HOST_PID=$(pidin arg 2>/dev/null | awk '$2 == \"/bin/cascades\" && $3 == \"/dev/cascades\" {print $1; exit}')\n";
    phase3 += "[ -n \"$HOST_PID\" ] && kill \"$HOST_PID\" 2>/dev/null\n";
    phase3 += "(sleep 12; apply_links) &\n";
    phase3 += "EOF_START\n";
    phase3 += "chmod 755 /var/addons/emojifix /var/addons/emojifix/cfr /var/addons/emojifix/init /var/addons/emojifix/init/start.sh\n";
    phase3 += "chown -R 0:0 /var/addons/emojifix\n";

    phase3 += "ln -sP /var/addons/emojifix/NotoColorEmoji.ttf /base/usr/fonts/font_repository/monotype/NotoColorEmoji.ttf\n";
    if (wsdPatched) {
        phase3 += "ln -sP /var/addons/emojifix/emojis-subst-dict.wsd /base/usr/share/monotype/emojis-subst-dict.wsd\n";
    }
    for (int i = 0; i < cfrs.size(); ++i) {
        QString name = cfrs.at(i);
        phase3 += "if [ -f \"/var/addons/emojifix/cfr/" + name + "\" ]; then ln -sP \"/var/addons/emojifix/cfr/" + name + "\" \"/base/usr/fonts/font_repository/monotype/" + name + "\"; fi\n";
    }
    phase3 += "rm -rf " + workDir + "\n";
    // Restart Cascades zygote host (/bin/cascades /dev/cascades) so newly launched apps inherit the patched CFR/WSD
    phase3 += "HOST_PID=$(pidin arg 2>/dev/null | awk '$2 == \"/bin/cascades\" && $3 == \"/dev/cascades\" {print $1; exit}')\n";
    phase3 += "[ -n \"$HOST_PID\" ] && kill \"$HOST_PID\" 2>/dev/null\n";
    phase3 += "echo APPLY_OK\n";

    QString log3;
    bool ok = runRootScript(phase3, "APPLY_OK", log3, 45000);
    QMetaObject::invokeMethod(this, "onWorkerApplyFinished", Qt::QueuedConnection,
                              Q_ARG(bool, ok),
                              Q_ARG(QString, ok ? QString("System emoji update installed! Reopen apps to see new emojis.") : QString("Install failed: " + log3.left(200))));
}

void SystemEmojiManager::runRevertWorker()
{
    QStringList cfrs = cfrFileNames();
    QString script;
    script += "[ -L /base/usr/fonts/font_repository/monotype/NotoColorEmoji.ttf ] && rm -f /base/usr/fonts/font_repository/monotype/NotoColorEmoji.ttf\n";
    script += "[ -L /base/usr/share/monotype/emojis-subst-dict.wsd ] && rm -f /base/usr/share/monotype/emojis-subst-dict.wsd\n";
    for (int i = 0; i < cfrs.size(); ++i) {
        script += "[ -L \"/base/usr/fonts/font_repository/monotype/" + cfrs.at(i) + "\" ] && rm -f \"/base/usr/fonts/font_repository/monotype/" + cfrs.at(i) + "\"\n";
    }
    script += "rm -rf /var/addons/emojifix\n";
    script += "HOST_PID=$(pidin arg 2>/dev/null | awk '$2 == \"/bin/cascades\" && $3 == \"/dev/cascades\" {print $1; exit}')\n";
    script += "[ -n \"$HOST_PID\" ] && kill \"$HOST_PID\" 2>/dev/null\n";
    script += "echo REVERT_OK\n";

    QString log;
    bool ok = runRootScript(script, "REVERT_OK", log, 30000);
    QMetaObject::invokeMethod(this, "onWorkerRevertFinished", Qt::QueuedConnection,
                              Q_ARG(bool, ok),
                              Q_ARG(QString, ok ? QString("System emoji update reverted to stock.") : QString("Revert failed: " + log.left(200))));
}

void SystemEmojiManager::onWorkerApplyFinished(bool success, const QString &message)
{
    setBusyState(false);
    refreshStatus();
    emit operationFinished(success, message);
}

void SystemEmojiManager::onWorkerRevertFinished(bool success, const QString &message)
{
    setBusyState(false);
    refreshStatus();
    emit operationFinished(success, message);
}

void SystemEmojiManager::ensureCatalogLoaded()
{
    if (m_catalogLoaded) return;
    m_catalogLoaded = true;

    QString jsonPath = QDir::currentPath() + "/app/native/assets/emojis_catalog.json";
    bb::data::JsonDataAccess jda;
    QVariant rootVar = jda.load(jsonPath);
    if (jda.hasError()) {
        qWarning() << "[SystemEmojiManager] Failed to load emojis_catalog.json:" << jda.error().errorMessage();
        return;
    }

    QVariantMap root = rootVar.toMap();
    m_legacyCatalog = root.value("legacy").toMap();
    m_extendedCatalog = root.value("extended").toMap();
}

void SystemEmojiManager::loadRecentEmojis()
{
    QSettings settings("AdemZengin", "BerryBeep");
    m_recentEmojis = settings.value("emoji/recent").toStringList();
}

void SystemEmojiManager::recordRecentEmoji(const QString &emoji)
{
    QString trimmed = emoji.trimmed();
    if (trimmed.isEmpty()) return;

    m_recentEmojis.removeAll(trimmed);
    m_recentEmojis.prepend(trimmed);
    while (m_recentEmojis.size() > 35) {
        m_recentEmojis.removeLast();
    }

    QSettings settings("AdemZengin", "BerryBeep");
    settings.setValue("emoji/recent", m_recentEmojis);
    emit recentEmojisChanged();
}

QVariantList SystemEmojiManager::getEmojisForCategory(const QString &category)
{
    ensureCatalogLoaded();
    bool extended = hasExtendedEmojis();

    if (category == "Recent") {
        QVariantList out;
        if (!m_recentEmojis.isEmpty()) {
            if (extended) {
                for (int i = 0; i < m_recentEmojis.size(); ++i) {
                    out.append(m_recentEmojis.at(i));
                }
            } else {
                QSet<QString> legacySet;
                QMapIterator<QString, QVariant> it(m_legacyCatalog);
                while (it.hasNext()) {
                    it.next();
                    QVariantList lst = it.value().toList();
                    for (int k = 0; k < lst.size(); ++k) {
                        legacySet.insert(lst.at(k).toString());
                    }
                }
                for (int i = 0; i < m_recentEmojis.size(); ++i) {
                    if (legacySet.contains(m_recentEmojis.at(i))) {
                        out.append(m_recentEmojis.at(i));
                    }
                }
            }
        }
        if (out.isEmpty()) {
            static const char *kExtDefaults[] = {
                "\xF0\x9F\x98\x82", "\xE2\x9D\xA4", "\xF0\x9F\x98\x8D", "\xF0\x9F\xA4\xA3",
                "\xF0\x9F\x98\x8A", "\xF0\x9F\x99\x8F", "\xF0\x9F\x91\x8D", "\xF0\x9F\x94\xA5",
                "\xF0\x9F\xA5\xB0", "\xF0\x9F\x98\xAD", "\xF0\x9F\x98\x98", "\xF0\x9F\x8E\x89",
                "\xF0\x9F\xA4\x94", "\xF0\x9F\x91\x8F", "\xF0\x9F\x98\x8E", "\xF0\x9F\x92\xAF",
                "\xF0\x9F\x91\x8C", "\xF0\x9F\x99\x8C", "\xF0\x9F\xA5\xBA", "\xE2\x9C\xA8",
                "\xF0\x9F\x98\x81", "\xF0\x9F\x98\x89", "\xF0\x9F\x98\x85", "\xF0\x9F\xA4\xA9",
                "\xF0\x9F\xA5\xB3", "\xF0\x9F\xA4\x9D", "\xF0\x9F\x92\xAA", "\xF0\x9F\x87\xB9\xF0\x9F\x87\xB7"
            };
            static const char *kLegDefaults[] = {
                "\xF0\x9F\x98\x82", "\xE2\x9D\xA4", "\xF0\x9F\x98\x8D", "\xF0\x9F\x98\x8A",
                "\xF0\x9F\x99\x8F", "\xF0\x9F\x91\x8D", "\xF0\x9F\x94\xA5", "\xF0\x9F\x98\x98",
                "\xF0\x9F\x91\x8F", "\xF0\x9F\x98\x8E", "\xF0\x9F\x92\xAF", "\xF0\x9F\x91\x8C",
                "\xF0\x9F\x99\x8C", "\xF0\x9F\x98\x81", "\xF0\x9F\x98\x89", "\xF0\x9F\x98\x85",
                "\xF0\x9F\x92\xAA", "\xF0\x9F\x87\xB9\xF0\x9F\x87\xB7"
            };
            if (extended) {
                for (unsigned int i = 0; i < sizeof(kExtDefaults) / sizeof(kExtDefaults[0]); ++i) {
                    out.append(QString::fromUtf8(kExtDefaults[i]));
                }
            } else {
                for (unsigned int i = 0; i < sizeof(kLegDefaults) / sizeof(kLegDefaults[0]); ++i) {
                    out.append(QString::fromUtf8(kLegDefaults[i]));
                }
            }
        }
        return out;
    }

    const QVariantMap &catalog = extended ? m_extendedCatalog : m_legacyCatalog;
    return catalog.value(category).toList();
}
