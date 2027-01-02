#include "ModernHttpClient.hpp"
#include <QDebug>
#include <QMetaObject>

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

ModernHttpReply::ModernHttpReply(QObject *parent)
    : QObject(parent)
    , m_statusCode(0)
{
}

ModernHttpReply::~ModernHttpReply()
{
}

void ModernHttpReply::setResult(int statusCode,
                                const QByteArray &body,
                                const StringMap &headers,
                                const QString &errorString)
{
    m_statusCode = statusCode;
    m_body = body;
    m_headers = headers;
    m_errorString = errorString;
    emit finished();
}

void ModernHttpReply::emitDownloadProgress(qint64 bytesReceived, qint64 bytesTotal)
{
    emit downloadProgress(bytesReceived, bytesTotal);
}

void ModernHttpReply::emitUploadProgress(qint64 bytesSent, qint64 bytesTotal)
{
    emit uploadProgress(bytesSent, bytesTotal);
}

namespace {

static QByteArray decodeChunked(const QByteArray &raw)
{
    QByteArray out;
    int pos = 0;
    const int len = raw.size();
    while (pos < len) {
        int crlf = raw.indexOf("\r\n", pos);
        if (crlf < 0) break;
        QByteArray sizeLine = raw.mid(pos, crlf - pos).trimmed();
        int semi = sizeLine.indexOf(';');
        if (semi >= 0) sizeLine = sizeLine.left(semi);
        bool ok = false;
        int chunkSize = sizeLine.toInt(&ok, 16);
        if (!ok || chunkSize <= 0) break;
        pos = crlf + 2;
        if (pos + chunkSize > len) {
            out.append(raw.mid(pos));
            break;
        }
        out.append(raw.mid(pos, chunkSize));
        pos += chunkSize + 2; // skip trailing \r\n
    }
    return out;
}

class HttpWorkerThread : public QThread
{
public:
    QString method;
    QUrl url;
    QMap<QString, QString> headers;
    QByteArray body;
    int timeoutSec;
    ModernHttpReply *reply;

    HttpWorkerThread(QObject *parent = 0)
        : QThread(parent), timeoutSec(30), reply(0) {}

protected:
    void run()
    {
        int statusCode = 0;
        QByteArray responseBody;
        QMap<QString, QString> responseHeaders;
        QString errorStr;

        QUrl currentUrl = url;
        QMap<QString, QString> currentHeaders = headers;

        for (int redirectCount = 0; redirectCount < 4; ++redirectCount) {
            statusCode = 0;
            responseBody.clear();
            responseHeaders.clear();
            errorStr.clear();

            QString scheme = currentUrl.scheme().toLower();
            bool useTls = (scheme == "https");
            QString host = currentUrl.host();
            int port = currentUrl.port(useTls ? 443 : 80);
            QByteArray path = currentUrl.encodedPath();
            if (path.isEmpty()) path = "/";
            if (currentUrl.hasQuery()) {
                path.append('?');
                path.append(currentUrl.encodedQuery());
            }

            // Build HTTP/1.1 request
            QByteArray req;
            req.append(method.toLatin1());
            req.append(" ");
            req.append(path);
            req.append(" HTTP/1.1\r\n");
            req.append("Host: ");
            req.append(host.toLatin1());
            if ((useTls && port != 443) || (!useTls && port != 80)) {
                req.append(":");
                req.append(QByteArray::number(port));
            }
            req.append("\r\n");
            req.append("Connection: close\r\n");
            req.append("Accept-Encoding: identity\r\n");

            bool hasUserAgent = false;
            for (QMap<QString, QString>::const_iterator it = currentHeaders.begin(); it != currentHeaders.end(); ++it) {
                if (it.key().compare("user-agent", Qt::CaseInsensitive) == 0) hasUserAgent = true;
                req.append(it.key().toLatin1());
                req.append(": ");
                req.append(it.value().toUtf8());
                req.append("\r\n");
            }
            if (!hasUserAgent) {
                req.append("User-Agent: BerryBeep/1.0 (BlackBerry10)\r\n");
            }
            if (!body.isEmpty() || method == "POST" || method == "PUT") {
                req.append("Content-Length: ");
                req.append(QByteArray::number(body.size()));
                req.append("\r\n");
            }
            req.append("\r\n");
            if (!body.isEmpty()) {
                req.append(body);
            }

            QByteArray rawResponse;

            if (useTls) {
                mbedtls_net_context server_fd;
                mbedtls_entropy_context entropy;
                mbedtls_ctr_drbg_context ctr_drbg;
                mbedtls_ssl_context ssl;
                mbedtls_ssl_config conf;

                mbedtls_net_init(&server_fd);
                mbedtls_ssl_init(&ssl);
                mbedtls_ssl_config_init(&conf);
                mbedtls_ctr_drbg_init(&ctr_drbg);
                mbedtls_entropy_init(&entropy);

                const char *pers = "berrybeep_tls";
                int ret = mbedtls_ctr_drbg_seed(&ctr_drbg, mbedtls_entropy_func, &entropy,
                                                reinterpret_cast<const unsigned char*>(pers),
                                                std::strlen(pers));
                if (ret != 0) {
                    errorStr = QString("TLS RNG seed failed: -0x%1").arg(-ret, 4, 16, QChar('0'));
                }

                if (errorStr.isEmpty()) {
                    QByteArray hostBytes = host.toLatin1();
                    QByteArray portBytes = QByteArray::number(port);
                    ret = mbedtls_net_connect(&server_fd, hostBytes.constData(), portBytes.constData(), MBEDTLS_NET_PROTO_TCP);
                    if (ret != 0) {
                        errorStr = QString("TCP connect to %1:%2 failed (-0x%3)").arg(host).arg(port).arg(-ret, 4, 16, QChar('0'));
                    } else {
                        struct timeval tv;
                        tv.tv_sec = timeoutSec;
                        tv.tv_usec = 0;
                        setsockopt(server_fd.fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
                        setsockopt(server_fd.fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
                    }
                }

                if (errorStr.isEmpty()) {
                    ret = mbedtls_ssl_config_defaults(&conf,
                                                      MBEDTLS_SSL_IS_CLIENT,
                                                      MBEDTLS_SSL_TRANSPORT_STREAM,
                                                      MBEDTLS_SSL_PRESET_DEFAULT);
                    if (ret != 0) {
                        errorStr = QString("TLS config failed: -0x%1").arg(-ret, 4, 16, QChar('0'));
                    }
                }

                if (errorStr.isEmpty()) {
                    mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_NONE);
                    mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &ctr_drbg);
                    mbedtls_ssl_conf_min_version(&conf, MBEDTLS_SSL_MAJOR_VERSION_3, MBEDTLS_SSL_MINOR_VERSION_3);

                    ret = mbedtls_ssl_setup(&ssl, &conf);
                    if (ret != 0) {
                        errorStr = QString("TLS setup failed: -0x%1").arg(-ret, 4, 16, QChar('0'));
                    }
                }

                if (errorStr.isEmpty()) {
                    QByteArray hostBytes = host.toLatin1();
                    mbedtls_ssl_set_hostname(&ssl, hostBytes.constData());
                    mbedtls_ssl_set_bio(&ssl, &server_fd, mbedtls_net_send, mbedtls_net_recv, NULL);

                    while ((ret = mbedtls_ssl_handshake(&ssl)) != 0) {
                        if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
                            char errBuf[128];
                            mbedtls_strerror(ret, errBuf, sizeof(errBuf));
                            errorStr = QString("TLS handshake failed: %1 (-0x%2)").arg(QString::fromLatin1(errBuf)).arg(-ret, 4, 16, QChar('0'));
                            break;
                        }
                    }
                }

                if (errorStr.isEmpty()) {
                    int written = 0;
                    const unsigned char *ptr = reinterpret_cast<const unsigned char*>(req.constData());
                    int total = req.size();
                    int headerLen = total - body.size();
                    int lastUpPct = -1;
                    qint64 lastUpReported = 0;
                    while (written < total) {
                        int chunkLen = total - written;
                        if (body.size() > 0 && chunkLen > 16384) chunkLen = 16384;
                        ret = mbedtls_ssl_write(&ssl, ptr + written, chunkLen);
                        if (ret > 0) {
                            written += ret;
                            if (reply && body.size() > 0 && written > headerLen) {
                                qint64 sent = (qint64)(written - headerLen);
                                qint64 bTotal = (qint64)body.size();
                                int pct = (int)((sent * 100) / bTotal);
                                if (pct >= lastUpPct + 2 || sent >= bTotal || (sent - lastUpReported) >= 65536) {
                                    lastUpPct = pct;
                                    lastUpReported = sent;
                                    QMetaObject::invokeMethod(reply, "emitUploadProgress", Qt::QueuedConnection,
                                                              Q_ARG(qint64, sent), Q_ARG(qint64, bTotal));
                                }
                            }
                        } else if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
                            errorStr = QString("TLS write failed: -0x%1").arg(-ret, 4, 16, QChar('0'));
                            break;
                        }
                    }
                }

                if (errorStr.isEmpty()) {
                    unsigned char buf[8192];
                    int headerEnd = -1;
                    qint64 contentLength = -1;
                    bool isRedirectResp = false;
                    int lastDlPct = -1;
                    qint64 lastDlReported = 0;
                    while (true) {
                        ret = mbedtls_ssl_read(&ssl, buf, sizeof(buf));
                        if (ret > 0) {
                            rawResponse.append(reinterpret_cast<const char*>(buf), ret);
                            if (headerEnd < 0) {
                                int sep = rawResponse.indexOf("\r\n\r\n");
                                if (sep >= 0) {
                                    headerEnd = sep + 4;
                                    QByteArray hdrBlock = rawResponse.left(sep);
                                    QList<QByteArray> hLines = hdrBlock.split('\n');
                                    if (!hLines.isEmpty()) {
                                        QList<QByteArray> sp = hLines.first().trimmed().split(' ');
                                        if (sp.size() >= 2) {
                                            int sc = sp.at(1).toInt();
                                            isRedirectResp = (sc == 301 || sc == 302 || sc == 303 || sc == 307 || sc == 308);
                                        }
                                    }
                                    for (int hi = 1; hi < hLines.size(); ++hi) {
                                        int col = hLines.at(hi).indexOf(':');
                                        if (col > 0) {
                                            QByteArray hk = hLines.at(hi).left(col).trimmed().toLower();
                                            if (hk == "content-length") {
                                                contentLength = hLines.at(hi).mid(col + 1).trimmed().toLongLong();
                                                break;
                                            }
                                        }
                                    }
                                }
                            }
                            if (reply && headerEnd >= 0 && !isRedirectResp) {
                                qint64 bodyRecv = (qint64)(rawResponse.size() - headerEnd);
                                if (bodyRecv > 0) {
                                    if (contentLength > 0) {
                                        int pct = (int)((bodyRecv * 100) / contentLength);
                                        if (pct > 100) pct = 100;
                                        if (pct >= lastDlPct + 2 || bodyRecv >= contentLength) {
                                            lastDlPct = pct;
                                            lastDlReported = bodyRecv;
                                            QMetaObject::invokeMethod(reply, "emitDownloadProgress", Qt::QueuedConnection,
                                                                      Q_ARG(qint64, bodyRecv), Q_ARG(qint64, contentLength));
                                        }
                                    } else if ((bodyRecv - lastDlReported) >= 8192) {
                                        lastDlReported = bodyRecv;
                                        QMetaObject::invokeMethod(reply, "emitDownloadProgress", Qt::QueuedConnection,
                                                                  Q_ARG(qint64, bodyRecv), Q_ARG(qint64, (qint64)-1));
                                    }
                                }
                            }
                        } else if (ret == 0 || ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) {
                            break;
                        } else if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
                            continue;
                        } else {
                            if (rawResponse.isEmpty()) {
                                errorStr = QString("TLS read failed: -0x%1").arg(-ret, 4, 16, QChar('0'));
                            }
                            break;
                        }
                    }
                }

                mbedtls_ssl_close_notify(&ssl);
                mbedtls_net_free(&server_fd);
                mbedtls_ssl_free(&ssl);
                mbedtls_ssl_config_free(&conf);
                mbedtls_ctr_drbg_free(&ctr_drbg);
                mbedtls_entropy_free(&entropy);
            } else {
                struct addrinfo hints, *res = 0;
                std::memset(&hints, 0, sizeof(hints));
                hints.ai_family = AF_UNSPEC;
                hints.ai_socktype = SOCK_STREAM;
                QByteArray hostBytes = host.toLatin1();
                QByteArray portBytes = QByteArray::number(port);
                if (getaddrinfo(hostBytes.constData(), portBytes.constData(), &hints, &res) != 0 || !res) {
                    errorStr = "DNS lookup failed for " + host;
                } else {
                    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
                    if (fd < 0) {
                        errorStr = "Socket creation failed";
                    } else {
                        struct timeval tv;
                        tv.tv_sec = timeoutSec;
                        tv.tv_usec = 0;
                        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
                        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
                        if (::connect(fd, res->ai_addr, res->ai_addrlen) != 0) {
                            errorStr = QString("TCP connect failed to %1:%2").arg(host).arg(port);
                        } else {
                            int written = 0;
                            while (written < req.size()) {
                                ssize_t w = ::send(fd, req.constData() + written, req.size() - written, 0);
                                if (w <= 0) { errorStr = "TCP send failed"; break; }
                                written += w;
                            }
                            if (errorStr.isEmpty()) {
                                char buf[4096];
                                ssize_t r;
                                while ((r = ::recv(fd, buf, sizeof(buf), 0)) > 0) {
                                    rawResponse.append(buf, r);
                                }
                            }
                        }
                        ::close(fd);
                    }
                    freeaddrinfo(res);
                }
            }

            if (errorStr.isEmpty() && !rawResponse.isEmpty()) {
                int headerEnd = rawResponse.indexOf("\r\n\r\n");
                if (headerEnd < 0) {
                    errorStr = "Malformed HTTP response (no header separator)";
                } else {
                    QByteArray headerBlock = rawResponse.left(headerEnd);
                    QByteArray bodyBlock = rawResponse.mid(headerEnd + 4);
                    QList<QByteArray> lines = headerBlock.split('\n');
                    if (!lines.isEmpty()) {
                        QList<QByteArray> parts = lines.at(0).trimmed().split(' ');
                        if (parts.size() >= 2) {
                            statusCode = parts.at(1).toInt();
                        }
                    }
                    for (int i = 1; i < lines.size(); ++i) {
                        QByteArray line = lines.at(i).trimmed();
                        int colon = line.indexOf(':');
                        if (colon > 0) {
                            QString k = QString::fromLatin1(line.left(colon)).trimmed().toLower();
                            QString v = QString::fromLatin1(line.mid(colon + 1)).trimmed();
                            responseHeaders[k] = v;
                        }
                    }
                    if (responseHeaders.value("transfer-encoding").contains("chunked", Qt::CaseInsensitive)) {
                        responseBody = decodeChunked(bodyBlock);
                    } else {
                        responseBody = bodyBlock;
                    }
                }
            } else if (errorStr.isEmpty()) {
                errorStr = "Empty HTTP response from server";
            }

            // Follow HTTP 301/302/303/307/308 redirects
            if (errorStr.isEmpty() &&
                (statusCode == 301 || statusCode == 302 || statusCode == 303 || statusCode == 307 || statusCode == 308) &&
                responseHeaders.contains("location")) {
                QString loc = responseHeaders.value("location");
                QUrl nextUrl = QUrl::fromEncoded(loc.toUtf8());
                if (nextUrl.isRelative()) {
                    nextUrl = currentUrl.resolved(nextUrl);
                }
                if (nextUrl.host().compare(currentUrl.host(), Qt::CaseInsensitive) != 0) {
                    currentHeaders.remove("Authorization");
                    currentHeaders.remove("authorization");
                }
                currentUrl = nextUrl;
                continue;
            }
            break;
        }

        if (reply) {
            QMetaObject::invokeMethod(reply, "setResult", Qt::QueuedConnection,
                                      Q_ARG(int, statusCode),
                                      Q_ARG(QByteArray, responseBody),
                                      Q_ARG(StringMap, responseHeaders),
                                      Q_ARG(QString, errorStr));
        }
    }
};

} // namespace

ModernHttpClient::ModernHttpClient(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<StringMap>("StringMap");
    qRegisterMetaType<qint64>("qint64");
}

ModernHttpClient::~ModernHttpClient()
{
}

ModernHttpReply* ModernHttpClient::request(const QString &method,
                                           const QUrl &url,
                                           const QMap<QString, QString> &headers,
                                           const QByteArray &body,
                                           int timeoutSec)
{
    ModernHttpReply *reply = new ModernHttpReply(this);
    HttpWorkerThread *worker = new HttpWorkerThread();
    worker->method = method;
    worker->url = url;
    worker->headers = headers;
    worker->body = body;
    worker->timeoutSec = timeoutSec;
    worker->reply = reply;
    connect(worker, SIGNAL(finished()), worker, SLOT(deleteLater()));
    worker->start();
    return reply;
}

ModernHttpReply* ModernHttpClient::get(const QUrl &url, const QMap<QString, QString> &headers, int timeoutSec)
{
    return request("GET", url, headers, QByteArray(), timeoutSec);
}

ModernHttpReply* ModernHttpClient::post(const QUrl &url, const QByteArray &body, const QMap<QString, QString> &headers, int timeoutSec)
{
    return request("POST", url, headers, body, timeoutSec);
}

ModernHttpReply* ModernHttpClient::put(const QUrl &url, const QByteArray &body, const QMap<QString, QString> &headers, int timeoutSec)
{
    return request("PUT", url, headers, body, timeoutSec);
}

ModernHttpReply* ModernHttpClient::del(const QUrl &url, const QMap<QString, QString> &headers, int timeoutSec)
{
    return request("DELETE", url, headers, QByteArray(), timeoutSec);
}
