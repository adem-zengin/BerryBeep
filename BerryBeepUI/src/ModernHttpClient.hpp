#ifndef MODERNHTTPCLIENT_HPP
#define MODERNHTTPCLIENT_HPP

#include <QObject>
#include <QThread>
#include <QByteArray>
#include <QString>
#include <QMap>
#include <QUrl>

typedef QMap<QString, QString> StringMap;

class ModernHttpReply : public QObject
{
    Q_OBJECT
public:
    explicit ModernHttpReply(QObject *parent = 0);
    virtual ~ModernHttpReply();

    int statusCode() const { return m_statusCode; }
    QByteArray readAll() const { return m_body; }
    QString errorString() const { return m_errorString; }
    bool hasError() const { return !m_errorString.isEmpty(); }
    QString header(const QString &name) const { return m_headers.value(name.toLower()); }

    Q_INVOKABLE void setResult(int statusCode, const QByteArray &body, const StringMap &headers, const QString &errorString);
    Q_INVOKABLE void emitDownloadProgress(qint64 bytesReceived, qint64 bytesTotal);
    Q_INVOKABLE void emitUploadProgress(qint64 bytesSent, qint64 bytesTotal);

signals:
    void finished();
    void downloadProgress(qint64 bytesReceived, qint64 bytesTotal);
    void uploadProgress(qint64 bytesSent, qint64 bytesTotal);

private:
    int m_statusCode;
    QByteArray m_body;
    QMap<QString, QString> m_headers;
    QString m_errorString;
};

class ModernHttpClient : public QObject
{
    Q_OBJECT
public:
    explicit ModernHttpClient(QObject *parent = 0);
    virtual ~ModernHttpClient();

    ModernHttpReply* request(const QString &method,
                             const QUrl &url,
                             const QMap<QString, QString> &headers = QMap<QString, QString>(),
                             const QByteArray &body = QByteArray(),
                             int timeoutSec = 30);

    ModernHttpReply* get(const QUrl &url,
                         const QMap<QString, QString> &headers = QMap<QString, QString>(),
                         int timeoutSec = 30);

    ModernHttpReply* post(const QUrl &url,
                          const QByteArray &body,
                          const QMap<QString, QString> &headers = QMap<QString, QString>(),
                          int timeoutSec = 30);

    ModernHttpReply* put(const QUrl &url,
                         const QByteArray &body,
                         const QMap<QString, QString> &headers = QMap<QString, QString>(),
                         int timeoutSec = 30);

    ModernHttpReply* del(const QUrl &url,
                         const QMap<QString, QString> &headers = QMap<QString, QString>(),
                         int timeoutSec = 30);
};

#endif // MODERNHTTPCLIENT_HPP
