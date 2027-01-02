#include "Database.hpp"
#include <QDebug>
#include <QtNetwork/QNetworkRequest>
#include <QUrl>
#include <bb/data/JsonDataAccess>
#include <QtSql/QSqlDatabase>
#include <QtSql/QSqlQuery>
#include <QtSql/QSqlError>
#include <QtSql/QSqlRecord>
#include <bb/system/InvokeRequest>
#include <bb/system/InvokeManager>
#include <bb/system/InvokeTargetReply>
#include <QDateTime>
#include <bb/pim/contacts/ContactService>
#include <bb/pim/contacts/Contact>
#include <bb/pim/contacts/ContactListFilters> // Örnekteki gibi ekle
#include <bb/pim/contacts/ContactSearchFilters>
#include <QRegExp>
#include <bb/system/Clipboard>
#include <QtNetwork/QSslConfiguration>
#include <QtNetwork/QSslSocket>
#include <QtNetwork/QHttpMultiPart>
#include <QtNetwork/QHttpPart>
#include <QFile>
#include <QFileInfo>
#include <QBuffer>
#include <QCryptographicHash>
#include <QtGui/QImage>
#include <QtGui/QImageReader>
#include <QtGui/QPainter>
#include <cmath>
#include <webp/decode.h>
#include <webp/demux.h>
#include <opusfile.h>
#include <opus.h>
#include <ogg/ogg.h>
#include <vector>

static QByteArray encodeWavToOggOpus(const QByteArray &wavBytes, int &outDurationMs, QVariantList &outWaveform) {
    outDurationMs = 0;
    outWaveform.clear();
    if (wavBytes.size() < 44 || wavBytes.left(4) != "RIFF" || wavBytes.mid(8, 4) != "WAVE") {
        qWarning() << "[VOICE] Invalid WAV header, size:" << wavBytes.size();
        return QByteArray();
    }

    const unsigned char *d = reinterpret_cast<const unsigned char*>(wavBytes.constData());
    int pos = 12;
    quint16 audioFmt = 1, numChannels = 1, bitsPerSample = 16;
    quint32 sampleRate = 48000;
    int dataOffset = -1, dataSize = 0;

    while (pos + 8 <= wavBytes.size()) {
        QByteArray chunkId = wavBytes.mid(pos, 4);
        quint32 chunkSz = (quint32)d[pos+4] | ((quint32)d[pos+5] << 8) | ((quint32)d[pos+6] << 16) | ((quint32)d[pos+7] << 24);
        pos += 8;
        if (chunkId == "fmt " && chunkSz >= 16 && pos + 16 <= wavBytes.size()) {
            audioFmt      = (quint16)d[pos]   | ((quint16)d[pos+1] << 8);
            numChannels   = (quint16)d[pos+2] | ((quint16)d[pos+3] << 8);
            sampleRate    = (quint32)d[pos+4] | ((quint32)d[pos+5] << 8) | ((quint32)d[pos+6] << 16) | ((quint32)d[pos+7] << 24);
            bitsPerSample = (quint16)d[pos+14] | ((quint16)d[pos+15] << 8);
        } else if (chunkId == "data") {
            dataOffset = pos;
            dataSize = qMin((int)chunkSz, wavBytes.size() - pos);
            break;
        }
        pos += (int)chunkSz + (chunkSz & 1);
    }

    if (dataOffset < 0 || dataSize <= 0 || audioFmt != 1 || bitsPerSample != 16 || numChannels < 1 || numChannels > 2) {
        qWarning() << "[VOICE] Unsupported WAV fmt:" << audioFmt << "ch:" << numChannels << "bits:" << bitsPerSample << "sr:" << sampleRate;
        return QByteArray();
    }

    const qint16 *rawPcm = reinterpret_cast<const qint16*>(wavBytes.constData() + dataOffset);
    int totalFrames = dataSize / (2 * numChannels);
    if (totalFrames <= 0) return QByteArray();

    // Downmix to mono for clean voice notes
    std::vector<opus_int16> monoPcm;
    monoPcm.resize(totalFrames);
    if (numChannels == 1) {
        std::memcpy(&monoPcm[0], rawPcm, totalFrames * sizeof(opus_int16));
    } else {
        for (int i = 0; i < totalFrames; ++i) {
            int s = ((int)rawPcm[2*i] + (int)rawPcm[2*i + 1]) / 2;
            monoPcm[i] = static_cast<opus_int16>(s);
        }
    }

    outDurationMs = (int)((qint64)totalFrames * 1000 / (sampleRate > 0 ? sampleRate : 48000));

    // Compute 32-bar MSC1767 waveform (values 0..1024)
    const int numBars = 32;
    int step = qMax(1, totalFrames / numBars);
    for (int b = 0; b < numBars; ++b) {
        int start = b * step;
        int end = qMin(totalFrames, start + step);
        int peak = 0;
        for (int i = start; i < end; ++i) {
            int a = monoPcm[i] < 0 ? -monoPcm[i] : monoPcm[i];
            if (a > peak) peak = a;
        }
        int norm = qBound(0, (peak * 1024) / 32767, 1024);
        outWaveform.append(norm);
    }

    // Opus supports 8000, 12000, 16000, 24000, 48000 Hz. Resample to 48000 if needed (e.g. 44100 Hz).
    int encRate = (int)sampleRate;
    if (encRate != 8000 && encRate != 12000 && encRate != 16000 && encRate != 24000 && encRate != 48000) {
        int targetRate = 48000;
        int newCount = (int)((qint64)totalFrames * targetRate / sampleRate);
        std::vector<opus_int16> resampled(newCount);
        double ratio = (double)sampleRate / (double)targetRate;
        for (int i = 0; i < newCount; ++i) {
            double srcPos = i * ratio;
            int idx0 = (int)srcPos;
            int idx1 = qMin(idx0 + 1, totalFrames - 1);
            double frac = srcPos - idx0;
            resampled[i] = (opus_int16)(monoPcm[idx0] * (1.0 - frac) + monoPcm[idx1] * frac);
        }
        monoPcm.swap(resampled);
        totalFrames = newCount;
        encRate = targetRate;
    }

    int err = 0;
    OpusEncoder *enc = opus_encoder_create(encRate, 1, OPUS_APPLICATION_VOIP, &err);
    if (!enc || err != OPUS_OK) {
        qWarning() << "[VOICE] opus_encoder_create failed:" << err;
        return QByteArray();
    }
    opus_encoder_ctl(enc, OPUS_SET_BITRATE(24000));
    opus_int32 preSkip = 0;
    opus_encoder_ctl(enc, OPUS_GET_LOOKAHEAD(&preSkip));
    // Pre-skip in OpusHead is always in 48 kHz samples
    quint16 preSkip48 = (quint16)(preSkip * (48000 / encRate));

    ogg_stream_state os;
    ogg_stream_init(&os, (int)(QDateTime::currentMSecsSinceEpoch() & 0x7FFFFFFF));
    QByteArray oggOut;
    ogg_page og;
    ogg_packet op;
    ogg_int64_t packetNo = 0;

    // Packet 0: OpusHead (19 bytes, RFC 7845)
    unsigned char opusHead[19];
    std::memcpy(opusHead, "OpusHead", 8);
    opusHead[8] = 1; // version
    opusHead[9] = 1; // channels (mono)
    opusHead[10] = preSkip48 & 0xFF;
    opusHead[11] = (preSkip48 >> 8) & 0xFF;
    opusHead[12] = encRate & 0xFF;
    opusHead[13] = (encRate >> 8) & 0xFF;
    opusHead[14] = (encRate >> 16) & 0xFF;
    opusHead[15] = (encRate >> 24) & 0xFF;
    opusHead[16] = 0; opusHead[17] = 0; // output gain
    opusHead[18] = 0; // channel mapping family 0

    op.packet = opusHead; op.bytes = 19;
    op.b_o_s = 1; op.e_o_s = 0; op.granulepos = 0; op.packetno = packetNo++;
    ogg_stream_packetin(&os, &op);
    while (ogg_stream_flush(&os, &og)) {
        oggOut.append(reinterpret_cast<const char*>(og.header), og.header_len);
        oggOut.append(reinterpret_cast<const char*>(og.body), og.body_len);
    }

    // Packet 1: OpusTags
    const char *vendor = "BerryBeep";
    quint32 vlen = 9;
    QByteArray tags;
    tags.append("OpusTags", 8);
    tags.append((char)(vlen & 0xFF)); tags.append((char)((vlen>>8)&0xFF));
    tags.append((char)((vlen>>16)&0xFF)); tags.append((char)((vlen>>24)&0xFF));
    tags.append(vendor, vlen);
    tags.append("\0\0\0\0", 4); // 0 comments

    op.packet = reinterpret_cast<unsigned char*>(tags.data()); op.bytes = tags.size();
    op.b_o_s = 0; op.e_o_s = 0; op.granulepos = 0; op.packetno = packetNo++;
    ogg_stream_packetin(&os, &op);
    while (ogg_stream_flush(&os, &og)) {
        oggOut.append(reinterpret_cast<const char*>(og.header), og.header_len);
        oggOut.append(reinterpret_cast<const char*>(og.body), og.body_len);
    }

    // Audio frames: 20ms each
    const int frameSamples = encRate / 50;
    std::vector<opus_int16> frameBuf(frameSamples, 0);
    unsigned char opusPkt[4000];
    ogg_int64_t granulePos = 0;

    for (int offset = 0; offset < totalFrames; offset += frameSamples) {
        int avail = qMin(frameSamples, totalFrames - offset);
        std::memcpy(&frameBuf[0], &monoPcm[offset], avail * sizeof(opus_int16));
        if (avail < frameSamples) {
            std::memset(&frameBuf[avail], 0, (frameSamples - avail) * sizeof(opus_int16));
        }
        int encBytes = opus_encode(enc, &frameBuf[0], frameSamples, opusPkt, sizeof(opusPkt));
        if (encBytes <= 0) continue;

        bool isLast = (offset + frameSamples >= totalFrames);
        granulePos += 960; // 20ms at 48 kHz = 960 samples
        op.packet = opusPkt; op.bytes = encBytes;
        op.b_o_s = 0; op.e_o_s = isLast ? 1 : 0;
        op.granulepos = granulePos;
        op.packetno = packetNo++;
        ogg_stream_packetin(&os, &op);

        while (ogg_stream_pageout(&os, &og)) {
            oggOut.append(reinterpret_cast<const char*>(og.header), og.header_len);
            oggOut.append(reinterpret_cast<const char*>(og.body), og.body_len);
        }
    }
    while (ogg_stream_flush(&os, &og)) {
        oggOut.append(reinterpret_cast<const char*>(og.header), og.header_len);
        oggOut.append(reinterpret_cast<const char*>(og.body), og.body_len);
    }

    ogg_stream_clear(&os);
    opus_encoder_destroy(enc);
    qDebug() << "[VOICE] Encoded WAV -> Ogg Opus! durMs:" << outDurationMs << "sr:" << encRate << "oggBytes:" << oggOut.size();
    return oggOut;
}

static bool decodeOggOpusToWav(const QByteArray &oggData, const QString &outWavPath) {
    if (oggData.size() < 36 || oggData.left(4) != "OggS" || !oggData.left(64).contains("OpusHead")) {
        return false;
    }

    int err = 0;
    OggOpusFile *of = op_open_memory(reinterpret_cast<const unsigned char*>(oggData.constData()),
                                     static_cast<size_t>(oggData.size()), &err);
    if (!of) {
        qWarning() << "[DATABASE] op_open_memory failed err:" << err;
        return false;
    }

    int channels = op_channel_count(of, -1);
    if (channels < 1) channels = 1;
    bool forceStereo = (channels > 2);
    if (forceStereo) channels = 2;

    QByteArray pcmBytes;
    pcmBytes.reserve(48000 * channels * 2 * 5); // pre-reserve ~5s
    opus_int16 pcmBuf[5760 * 2];

    for (;;) {
        int ret = 0;
        if (forceStereo) {
            ret = op_read_stereo(of, pcmBuf, 5760 * 2);
        } else {
            int li = 0;
            ret = op_read(of, pcmBuf, 5760 * channels, &li);
        }
        if (ret > 0) {
            pcmBytes.append(reinterpret_cast<const char*>(pcmBuf), ret * channels * static_cast<int>(sizeof(opus_int16)));
        } else if (ret == 0) {
            break; // EOF
        } else if (ret == OP_HOLE) {
            continue;
        } else {
            qWarning() << "[DATABASE] op_read error:" << ret;
            break;
        }
    }
    op_free(of);

    if (pcmBytes.isEmpty()) {
        qWarning() << "[DATABASE] Ogg Opus decoded 0 PCM bytes";
        return false;
    }

    // Write standard 44-byte RIFF/WAVE header (16-bit PCM, 48000 Hz)
    const quint32 sampleRate = 48000;
    const quint16 numChannels = static_cast<quint16>(channels);
    const quint16 bitsPerSample = 16;
    const quint32 byteRate = sampleRate * numChannels * (bitsPerSample / 8);
    const quint16 blockAlign = numChannels * (bitsPerSample / 8);
    const quint32 dataSize = static_cast<quint32>(pcmBytes.size());
    const quint32 riffSize = 36 + dataSize;

    QByteArray hdr(44, '\0');
    unsigned char *h = reinterpret_cast<unsigned char*>(hdr.data());
    h[0]='R'; h[1]='I'; h[2]='F'; h[3]='F';
    h[4]=riffSize & 0xFF; h[5]=(riffSize>>8)&0xFF; h[6]=(riffSize>>16)&0xFF; h[7]=(riffSize>>24)&0xFF;
    h[8]='W'; h[9]='A'; h[10]='V'; h[11]='E';
    h[12]='f'; h[13]='m'; h[14]='t'; h[15]=' ';
    h[16]=16; h[17]=0; h[18]=0; h[19]=0; // PCM fmt chunk size
    h[20]=1; h[21]=0; // AudioFormat = 1 (PCM)
    h[22]=numChannels & 0xFF; h[23]=(numChannels>>8)&0xFF;
    h[24]=sampleRate & 0xFF; h[25]=(sampleRate>>8)&0xFF; h[26]=(sampleRate>>16)&0xFF; h[27]=(sampleRate>>24)&0xFF;
    h[28]=byteRate & 0xFF; h[29]=(byteRate>>8)&0xFF; h[30]=(byteRate>>16)&0xFF; h[31]=(byteRate>>24)&0xFF;
    h[32]=blockAlign & 0xFF; h[33]=(blockAlign>>8)&0xFF;
    h[34]=bitsPerSample & 0xFF; h[35]=(bitsPerSample>>8)&0xFF;
    h[36]='d'; h[37]='a'; h[38]='t'; h[39]='a';
    h[40]=dataSize & 0xFF; h[41]=(dataSize>>8)&0xFF; h[42]=(dataSize>>16)&0xFF; h[43]=(dataSize>>24)&0xFF;

    QFile outFile(outWavPath);
    if (!outFile.open(QIODevice::WriteOnly)) {
        qWarning() << "[DATABASE] Failed to write WAV:" << outWavPath << outFile.errorString();
        return false;
    }
    outFile.write(hdr);
    outFile.write(pcmBytes);
    outFile.close();
    qDebug() << "[DATABASE] Decoded Ogg Opus -> WAV:" << outWavPath << "ch:" << channels << "pcmBytes:" << dataSize;
    return true;
}

static QString sanitizeMsgIdForFile(const QString &msgId) {
    QString safeMsgId = msgId;
    safeMsgId.remove('$');
    int colonIdx = safeMsgId.indexOf(':');
    if (colonIdx > 0) safeMsgId = safeMsgId.left(colonIdx);
    safeMsgId.replace(QRegExp("[^A-Za-z0-9_-]"), "_");
    return safeMsgId;
}

static QString locationTileFilePath(double lat, double lon) {
    QString latStr = QString::number(lat, 'f', 4).replace('-', "m").replace('.', "_");
    QString lonStr = QString::number(lon, 'f', 4).replace('-', "m").replace('.', "_");
    return "/accounts/1000/shared/misc/BerryBeep/locations/LOC2_" + latStr + "_" + lonStr + ".png";
}

static bool extractLocationCoords(const QString &rawText, const QVariantList &attachments, double &outLat, double &outLon, QString &outLabel) {
    outLat = 0.0;
    outLon = 0.0;
    outLabel = "";

    // 1. Check structured Matrix m.location attachment first
    for (int i = 0; i < attachments.size(); ++i) {
        QVariantMap att = attachments.at(i).toMap();
        if (att.value("type").toString() == "location") {
            if (att.contains("lat") && att.contains("lon")) {
                outLat = att.value("lat").toDouble();
                outLon = att.value("lon").toDouble();
                outLabel = att.value("label").toString().trimmed();
                if (outLabel.startsWith("http://") || outLabel.startsWith("https://") || outLabel.startsWith("geo:") || outLabel.startsWith("Location:")) {
                    outLabel = "";
                }
                if (outLat >= -85.0 && outLat <= 85.0 && outLon >= -180.0 && outLon <= 180.0 && (outLat != 0.0 || outLon != 0.0)) {
                    return true;
                }
            }
            QString geo = att.value("geoUri").toString();
            QRegExp geoRx("geo:(-?[0-9]+\\.?[0-9]*),(-?[0-9]+\\.?[0-9]*)");
            if (geoRx.indexIn(geo) != -1) {
                outLat = geoRx.cap(1).toDouble();
                outLon = geoRx.cap(2).toDouble();
                if (outLat >= -85.0 && outLat <= 85.0 && outLon >= -180.0 && outLon <= 180.0) return true;
            }
        }
    }

    // 2. Check text for geo: / Google Maps / Apple Maps / OSM URLs
    QString t = rawText.trimmed();
    if (t.isEmpty()) return false;
    bool hasMapHint = t.contains("maps.google.", Qt::CaseInsensitive)
                   || t.contains("google.com/maps", Qt::CaseInsensitive)
                   || t.contains("maps.apple.com", Qt::CaseInsensitive)
                   || t.contains("openstreetmap.org", Qt::CaseInsensitive)
                   || t.contains("geo:", Qt::CaseInsensitive);
    if (!hasMapHint) return false;

    QRegExp coordRx("(-?[0-9]{1,2}\\.[0-9]{3,}),\\s*(-?[0-9]{1,3}\\.[0-9]{3,})");
    if (coordRx.indexIn(t) != -1) {
        double lat = coordRx.cap(1).toDouble();
        double lon = coordRx.cap(2).toDouble();
        if (lat >= -85.0 && lat <= 85.0 && lon >= -180.0 && lon <= 180.0) {
            outLat = lat;
            outLon = lon;
            return true;
        }
    }
    return false;
}

static QString extractFirstUrl(const QString &rawText) {
    // Strip HTML tags first so <a href="https://matrix.to/..."> Matrix mention attributes never trigger link previews
    QString cleaned = rawText;
    QRegExp htmlTag("<[^>]+>");
    htmlTag.setMinimal(true);
    cleaned.replace(htmlTag, " ");

    QRegExp rx("(https?://[^\\s<>\"'\\)\\]]+)", Qt::CaseInsensitive);
    int pos = 0;
    while ((pos = rx.indexIn(cleaned, pos)) != -1) {
        QString u = rx.cap(1);
        pos += rx.matchedLength();
        while (!u.isEmpty() && (u.endsWith('.') || u.endsWith(',') || u.endsWith(';') || u.endsWith('!') || u.endsWith('?') || u.endsWith(')'))) {
            u.chop(1);
        }
        if (u.contains("://matrix.to/", Qt::CaseInsensitive)) continue;
        return u;
    }
    return QString();
}

static QString linkPreviewCacheKey(const QString &url) {
    return QString::fromLatin1(QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha1).toHex());
}

static QString linkPreviewJsonPath(const QString &url) {
    return "/accounts/1000/shared/misc/BerryBeep/linkpreviews/LP_" + linkPreviewCacheKey(url) + ".json";
}

static QString extractTweetPath(const QString &url);

static QString linkPreviewImgPath(const QString &url) {
    if (!extractTweetPath(url).isEmpty()) {
        return "/accounts/1000/shared/misc/BerryBeep/linkpreviews/LP_" + linkPreviewCacheKey(url) + "_v2.png";
    }
    return "/accounts/1000/shared/misc/BerryBeep/linkpreviews/LP_" + linkPreviewCacheKey(url) + ".png";
}

static QString unescapeHtmlBasic(QString s) {
    s.replace("&amp;", "&");
    s.replace("&quot;", "\"");
    s.replace("&#39;", "'");
    s.replace("&apos;", "'");
    s.replace("&lt;", "<");
    s.replace("&gt;", ">");
    s.replace("&#x27;", "'");
    s.replace("&nbsp;", " ");

    // Decode hex numeric HTML entities (e.g. &#xf6; -> ö, &#xfc; -> ü, &#xa0; -> space)
    QRegExp hexRx("&#x([0-9a-fA-F]{1,6});", Qt::CaseInsensitive);
    int pos = 0;
    while ((pos = hexRx.indexIn(s, pos)) != -1) {
        bool ok = false;
        uint cp = hexRx.cap(1).toUInt(&ok, 16);
        if (ok && cp > 0) {
            QString rep;
            if (cp == 0xA0) {
                rep = " ";
            } else if (cp <= 0xFFFF) {
                rep = QString(QChar((ushort)cp));
            } else if (cp <= 0x10FFFF) {
                uint v = cp - 0x10000;
                rep.append(QChar((ushort)(0xD800 + (v >> 10))));
                rep.append(QChar((ushort)(0xDC00 + (v & 0x3FF))));
            }
            s.replace(pos, hexRx.matchedLength(), rep);
            pos += rep.length();
        } else {
            pos += hexRx.matchedLength();
        }
    }

    // Decode decimal numeric HTML entities (e.g. &#246; -> ö)
    QRegExp decRx("&#([0-9]{1,7});");
    pos = 0;
    while ((pos = decRx.indexIn(s, pos)) != -1) {
        bool ok = false;
        uint cp = decRx.cap(1).toUInt(&ok, 10);
        if (ok && cp > 0) {
            QString rep;
            if (cp == 160) {
                rep = " ";
            } else if (cp <= 0xFFFF) {
                rep = QString(QChar((ushort)cp));
            } else if (cp <= 0x10FFFF) {
                uint v = cp - 0x10000;
                rep.append(QChar((ushort)(0xD800 + (v >> 10))));
                rep.append(QChar((ushort)(0xDC00 + (v & 0x3FF))));
            }
            s.replace(pos, decRx.matchedLength(), rep);
            pos += rep.length();
        } else {
            pos += decRx.matchedLength();
        }
    }

    return s.simplified();
}

static QVariantMap loadCachedLinkPreview(const QString &url) {
    QString path = linkPreviewJsonPath(url);
    if (!QFile::exists(path)) return QVariantMap();
    bb::data::JsonDataAccess jda;
    QVariantMap m = jda.load(path).toMap();
    if (!m.isEmpty()) {
        if (m.contains("title")) m["title"] = unescapeHtmlBasic(m.value("title").toString());
        if (m.contains("description")) m["description"] = unescapeHtmlBasic(m.value("description").toString());
        QString imgPath = linkPreviewImgPath(url);
        if (QFile::exists(imgPath)) {
            m["localImage"] = "file://" + imgPath;
        }
    }
    return m;
}

static void saveCachedLinkPreview(const QString &url, const QVariantMap &meta) {
    QDir dir("/accounts/1000/shared/misc/BerryBeep/linkpreviews");
    if (!dir.exists()) dir.mkpath(".");
    bb::data::JsonDataAccess jda;
    jda.save(meta, linkPreviewJsonPath(url));
}

static QString extractMetaContent(const QString &html, const QString &propName) {
    // Matches <meta property="og:title" content="..."> or <meta name="description" content="..."> in either attribute order
    QRegExp rx1(QString("<meta[^>]+(?:property|name)\\s*=\\s*[\"']%1[\"'][^>]+content\\s*=\\s*[\"']([^\"']+)[\"']").arg(QRegExp::escape(propName)), Qt::CaseInsensitive);
    if (rx1.indexIn(html) != -1) return unescapeHtmlBasic(rx1.cap(1));
    QRegExp rx2(QString("<meta[^>]+content\\s*=\\s*[\"']([^\"']+)[\"'][^>]+(?:property|name)\\s*=\\s*[\"']%1[\"']").arg(QRegExp::escape(propName)), Qt::CaseInsensitive);
    if (rx2.indexIn(html) != -1) return unescapeHtmlBasic(rx2.cap(1));
    return QString();
}

static QString extractYouTubeVideoId(const QString &url) {
    QUrl u(url);
    QString host = u.host().toLower();
    if (host.startsWith("www.")) host = host.mid(4);
    if (host.startsWith("m.")) host = host.mid(2);

    if (host == "youtu.be") {
        QString path = u.path();
        if (path.startsWith("/")) path = path.mid(1);
        int slash = path.indexOf('/');
        if (slash != -1) path = path.left(slash);
        if (path.size() >= 10 && path.size() <= 15) return path;
    } else if (host == "youtube.com" || host == "music.youtube.com") {
        if (u.hasQueryItem("v")) {
            QString v = u.queryItemValue("v").trimmed();
            if (v.size() >= 10 && v.size() <= 15) return v;
        }
        QRegExp rx("/(?:shorts|live|embed|v)/([A-Za-z0-9_-]{10,15})");
        if (rx.indexIn(u.path()) != -1) {
            return rx.cap(1);
        }
    }
    return QString();
}

static QString extractTweetPath(const QString &url) {
    QUrl u(url);
    QString host = u.host().toLower();
    if (host.startsWith("www.")) host = host.mid(4);
    if (host.startsWith("mobile.")) host = host.mid(7);

    if (host == "x.com" || host == "twitter.com" || host == "fxtwitter.com" || host == "vxtwitter.com") {
        QRegExp rx("/(?:status|statuses)/([0-9]+)");
        if (rx.indexIn(u.path()) != -1) {
            return "status/" + rx.cap(1);
        }
    }
    return QString();
}

static QString extractFxTwitterMediaImage(const QVariantMap &tweet) {
    QVariantMap media = tweet.value("media").toMap();
    QVariantList photos = media.value("photos").toList();
    if (!photos.isEmpty()) {
        QString u = photos.first().toMap().value("url").toString().trimmed();
        if (!u.isEmpty()) return u;
    }
    QVariantList videos = media.value("videos").toList();
    if (!videos.isEmpty()) {
        QString u = videos.first().toMap().value("thumbnail_url").toString().trimmed();
        if (!u.isEmpty()) return u;
    }
    QVariantList allMedia = media.value("all").toList();
    if (!allMedia.isEmpty()) {
        QVariantMap m0 = allMedia.first().toMap();
        QString u = m0.value("thumbnail_url").toString().trimmed();
        if (u.isEmpty()) u = m0.value("url").toString().trimmed();
        if (!u.isEmpty()) return u;
    }
    QString mosaic = media.value("mosaic").toMap().value("formats").toMap().value("jpeg").toString().trimmed();
    if (!mosaic.isEmpty()) return mosaic;
    QString extThumb = media.value("external").toMap().value("thumbnail_url").toString().trimmed();
    if (!extThumb.isEmpty()) return extThumb;
    QString articleImg = tweet.value("article").toMap().value("cover_media").toMap().value("media_info").toMap().value("original_img_url").toString().trimmed();
    if (!articleImg.isEmpty()) return articleImg;
    return QString();
}

static QUrl resolveLinkPreviewFetchUrl(const QString &url, QString &outMode) {
    QString ytId = extractYouTubeVideoId(url);
    if (!ytId.isEmpty()) {
        outMode = "youtube_oembed";
        QString enc = QString::fromLatin1(QUrl::toPercentEncoding("https://www.youtube.com/watch?v=" + ytId));
        return QUrl::fromEncoded(("https://www.youtube.com/oembed?url=" + enc + "&format=json").toUtf8());
    }
    QString tweetPath = extractTweetPath(url);
    if (!tweetPath.isEmpty()) {
        outMode = "fxtwitter";
        return QUrl("https://api.fxtwitter.com/" + tweetPath);
    }
    outMode = "html";
    return QUrl(url);
}

static QVariantMap parseOpenGraphFromHtml(const QByteArray &htmlBytes, const QString &url) {
    QVariantMap meta;
    QUrl qurl(url);
    QString domain = qurl.host();
    if (domain.startsWith("www.")) domain = domain.mid(4);

    // Inspect head / first 256KB of HTML
    QString html = QString::fromUtf8(htmlBytes.left(262144));
    QString title = extractMetaContent(html, "og:title");
    if (title.isEmpty()) title = extractMetaContent(html, "twitter:title");
    if (title.isEmpty()) {
        QRegExp titleRx("<title[^>]*>([^<]+)</title>", Qt::CaseInsensitive);
        if (titleRx.indexIn(html) != -1) title = unescapeHtmlBasic(titleRx.cap(1));
    }
    QString desc = extractMetaContent(html, "og:description");
    if (desc.isEmpty()) desc = extractMetaContent(html, "twitter:description");
    if (desc.isEmpty()) desc = extractMetaContent(html, "description");
    QString siteName = extractMetaContent(html, "og:site_name");
    QString imageUrl = extractMetaContent(html, "og:image");
    if (imageUrl.isEmpty()) imageUrl = extractMetaContent(html, "twitter:image");
    if (!imageUrl.isEmpty() && imageUrl.startsWith("/")) {
        imageUrl = qurl.resolved(QUrl(imageUrl)).toString();
    }

    if (imageUrl.isEmpty()) {
        QString ytId = extractYouTubeVideoId(url);
        if (!ytId.isEmpty()) {
            imageUrl = "https://i.ytimg.com/vi/" + ytId + "/hqdefault.jpg";
        }
    }

    if (title.isEmpty()) title = domain;
    if (siteName.isEmpty()) siteName = domain;

    meta["url"] = url;
    meta["title"] = title.left(140);
    meta["description"] = desc.left(220);
    meta["siteName"] = siteName.left(60);
    meta["domain"] = domain;
    meta["imageUrl"] = imageUrl;
    return meta;
}

static QVariantMap parseLinkPreviewResponse(const QByteArray &bytes, const QString &originalUrl, const QString &mode) {
    if (mode == "youtube_oembed") {
        bb::data::JsonDataAccess jda;
        QVariantMap obj = jda.loadFromBuffer(bytes).toMap();
        QString ytId = extractYouTubeVideoId(originalUrl);
        QString title = obj.value("title").toString().trimmed();
        QString author = obj.value("author_name").toString().trimmed();
        QString thumb = obj.value("thumbnail_url").toString().trimmed();
        if (thumb.isEmpty() && !ytId.isEmpty()) {
            thumb = "https://i.ytimg.com/vi/" + ytId + "/hqdefault.jpg";
        }
        if (title.isEmpty()) title = "YouTube";

        QVariantMap meta;
        meta["url"] = originalUrl;
        meta["title"] = title.left(140);
        meta["description"] = author.left(220);
        meta["siteName"] = "YouTube";
        meta["domain"] = "youtube.com";
        meta["imageUrl"] = thumb;
        return meta;
    }

    if (mode == "fxtwitter") {
        bb::data::JsonDataAccess jda;
        QVariantMap root = jda.loadFromBuffer(bytes).toMap();
        QVariantMap tweet = root.value("tweet").toMap();
        if (!tweet.isEmpty()) {
            QVariantMap author = tweet.value("author").toMap();
            QString aName = author.value("name").toString().trimmed();
            QString aHandle = author.value("screen_name").toString().trimmed();
            QString title = aName;
            if (!aHandle.isEmpty()) {
                title = title.isEmpty() ? ("@" + aHandle) : (title + " (@" + aHandle + ")");
            }
            if (title.isEmpty()) title = "X";
            QString text = tweet.value("text").toString().trimmed();

            // Prefer actual tweet media -> quoted tweet media -> only fallback to author avatar if text-only
            QString imageUrl = extractFxTwitterMediaImage(tweet);
            if (imageUrl.isEmpty() && tweet.contains("quote")) {
                imageUrl = extractFxTwitterMediaImage(tweet.value("quote").toMap());
            }
            if (imageUrl.isEmpty()) {
                imageUrl = author.value("avatar_url").toString().trimmed();
            }

            QVariantMap meta;
            meta["url"] = originalUrl;
            meta["title"] = title.left(140);
            meta["description"] = text.left(220);
            meta["siteName"] = "X";
            meta["domain"] = "x.com";
            meta["imageUrl"] = imageUrl;
            meta["source"] = "fxtwitter";
            meta["lpVersion"] = 2;
            return meta;
        }
    }

    return parseOpenGraphFromHtml(bytes, originalUrl);
}

static QVariantList buildBeeperLinkPreviews(const QVariantMap &meta) {
    QVariantList list;
    if (meta.isEmpty() || meta.value("url").toString().isEmpty()) return list;
    QVariantMap lp;
    lp["matched_url"] = meta.value("url").toString();
    lp["og:url"] = meta.value("url").toString();
    if (!meta.value("title").toString().isEmpty()) lp["og:title"] = meta.value("title").toString();
    if (!meta.value("description").toString().isEmpty()) lp["og:description"] = meta.value("description").toString();
    if (!meta.value("siteName").toString().isEmpty()) lp["og:site_name"] = meta.value("siteName").toString();
    QString mxcImg = meta.value("imageMxc").toString();
    if (!mxcImg.isEmpty()) {
        lp["og:image"] = mxcImg;
        lp["og:image:type"] = meta.value("imageMime", "image/jpeg").toString();
        if (meta.value("imageW").toInt() > 0) lp["og:image:width"] = meta.value("imageW").toInt();
        if (meta.value("imageH").toInt() > 0) lp["og:image:height"] = meta.value("imageH").toInt();
        if (meta.value("imageSize").toInt() > 0) lp["matrix:image:size"] = meta.value("imageSize").toInt();
    } else if (!meta.value("imageUrl").toString().isEmpty()) {
        lp["og:image"] = meta.value("imageUrl").toString();
    }
    list.append(lp);
    return list;
}

static bool decodeWebpToPng(const QByteArray &webpData, const QString &outPngPath) {
    if (webpData.size() < 12 || webpData.left(4) != "RIFF" || webpData.mid(8, 4) != "WEBP") {
        return false;
    }

    // Use WebPAnimDecoder first: handles both static and animated WebP (extracting frame 0 with alpha)
    WebPData data;
    data.bytes = reinterpret_cast<const uint8_t*>(webpData.constData());
    data.size = static_cast<size_t>(webpData.size());

    WebPAnimDecoderOptions decOptions;
    WebPAnimDecoderOptionsInit(&decOptions);
    decOptions.color_mode = MODE_BGRA; // Matches little-endian QImage::Format_ARGB32 directly

    WebPAnimDecoder* dec = WebPAnimDecoderNew(&data, &decOptions);
    if (dec) {
        WebPAnimInfo info;
        if (WebPAnimDecoderGetInfo(dec, &info) && info.canvas_width > 0 && info.canvas_height > 0) {
            uint8_t* frameBuf = 0;
            int timestamp = 0;
            if (WebPAnimDecoderGetNext(dec, &frameBuf, &timestamp) && frameBuf) {
                QImage img(frameBuf, static_cast<int>(info.canvas_width), static_cast<int>(info.canvas_height), QImage::Format_ARGB32);
                bool ok = img.save(outPngPath, "PNG");
                WebPAnimDecoderDelete(dec);
                if (ok) {
                    qDebug() << "[DATABASE] Decoded WebP (anim/static) to PNG:" << info.canvas_width << "x" << info.canvas_height << "->" << outPngPath;
                    return true;
                }
            }
        }
        WebPAnimDecoderDelete(dec);
    }

    // Fallback: simple static WebP decoder
    int w = 0, h = 0;
    uint8_t* bgra = WebPDecodeBGRA(reinterpret_cast<const uint8_t*>(webpData.constData()),
                                   static_cast<size_t>(webpData.size()), &w, &h);
    if (bgra && w > 0 && h > 0) {
        QImage img(bgra, w, h, QImage::Format_ARGB32);
        bool ok = img.save(outPngPath, "PNG");
        WebPFree(bgra);
        if (ok) {
            qDebug() << "[DATABASE] Decoded WebP (simple) to PNG:" << w << "x" << h << "->" << outPngPath;
            return true;
        }
    } else if (bgra) {
        WebPFree(bgra);
    }
    qWarning() << "[DATABASE] Failed to decode WebP data, size:" << webpData.size();
    return false;
}

using namespace bb::data;
using namespace bb::system;
using namespace bb::pim::contacts;

static QString sanitizeThumbKey(const QString &msgId) {
    QString key = msgId;
    key.remove('$');
    int colonIdx = key.indexOf(':');
    if (colonIdx > 0) key = key.left(colonIdx);
    key.replace(QRegExp("[^A-Za-z0-9_-]"), "_");
    return key;
}

static QString ensureImageThumbnail(const QString &localFilePath, const QString &msgId, int maxDim = 480) {
    QString cleanPath = localFilePath;
    if (cleanPath.startsWith("file://")) cleanPath = cleanPath.mid(7);
    if (cleanPath.isEmpty() || !QFile::exists(cleanPath)) return cleanPath;

    QString key = sanitizeThumbKey(msgId);
    if (key.isEmpty()) key = sanitizeThumbKey(QFileInfo(cleanPath).completeBaseName());
    if (key.isEmpty()) return cleanPath;

    const QString thumbDir = QDir::currentPath() + "/data/thumbs";
    const QString thumbPath = thumbDir + "/THUMB_" + key + ".jpg";
    if (QFile::exists(thumbPath)) return thumbPath;

    QImageReader reader(cleanPath);
    QSize origSize = reader.size();
    if (origSize.isValid() && origSize.width() <= maxDim && origSize.height() <= maxDim && QFileInfo(cleanPath).size() <= 80 * 1024) {
        return cleanPath;
    }
    if (origSize.isValid() && (origSize.width() > maxDim || origSize.height() > maxDim)) {
        QSize scaled = origSize;
        scaled.scale(maxDim, maxDim, Qt::KeepAspectRatio);
        reader.setScaledSize(scaled);
    }

    QImage img = reader.read();
    if (img.isNull()) return cleanPath;
    if (img.width() > maxDim || img.height() > maxDim) {
        img = img.scaled(maxDim, maxDim, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }

    QDir().mkpath(thumbDir);
    if (img.save(thumbPath, "JPEG", 82)) {
        return thumbPath;
    }
    return cleanPath;
}

Database::Database(QObject *parent) : QObject(parent)
{
    // --- GLOBAL SSL/TLS KONFİGÜRASYONU ---
    // Qt 4.8'de QSsl::SecureProtocols sadece TLS 1.0 kullanir; AnyProtocol (SSLv23_client_method) TLS 1.2 destekler.
    QSslConfiguration sslConfig = QSslConfiguration::defaultConfiguration();
    sslConfig.setProtocol(QSsl::AnyProtocol);
    sslConfig.setPeerVerifyMode(QSslSocket::VerifyNone);
    QSslConfiguration::setDefaultConfiguration(sslConfig);

    m_initRun = m_settings.value("initRun", false).toBool();
    m_netManager = new QNetworkAccessManager(this);

    // Periodic Sync
    m_syncTimer = 0;
    m_syncReply = 0;
    m_totalMessagesDownloaded = 0;
    m_netConfManager = new QNetworkConfigurationManager(this);
    m_lastSyncTimestamp = "1970-01-01T00:00:00Z";
    m_nextCursor = "";
    m_searchRequestId = 0;
    m_forwardInFlight = false;
    m_forwardTotalCount = 0;
    m_forwardDoneCount = 0;
    m_forwardFailedCount = 0;
    m_bridgePollTimer = new QTimer(this);
    m_bridgePollTimer->setInterval(1500);
    connect(m_bridgePollTimer, SIGNAL(timeout()), this, SLOT(pollBridgeBotReply()));
    m_bridgeSearchTimer = new QTimer(this);
    m_bridgeSearchTimer->setInterval(1200);
    connect(m_bridgeSearchTimer, SIGNAL(timeout()), this, SLOT(pollBridgeSearchReply()));
    m_waGroupSyncTimer = new QTimer(this);
    m_waGroupSyncTimer->setInterval(1200);
    connect(m_waGroupSyncTimer, SIGNAL(timeout()), this, SLOT(pollWaGroupSyncReply()));
    m_audioRecorder = 0;
    m_lastThumbPruneMs = 0;
    m_voiceTimer = 0;
    m_voiceStartMs = 0;

    if (!m_invokeManager) {
        m_invokeManager = new bb::system::InvokeManager(this);
    }

    QTimer::singleShot(4000, this, SLOT(startSyncLoop()));

    // QNetworkAccessManager üzerindeki tüm HTTPS SSL hatalarını otomatik yok say
    connect(m_netManager, SIGNAL(sslErrors(QNetworkReply*, QList<QSslError>)),
            this, SLOT(onGlobalSslErrors(QNetworkReply*, QList<QSslError>)));

    m_invokeManager = new InvokeManager(this);
    m_chatsReply = 0;
    m_contactsReply = 0;
    chatPercent = 0;
    initContext();
    initAvatarDatabase();
    m_url = m_settings.value("matrixHomeserver", m_settings.value("serverUrl")).toString();
    m_accessToken = m_settings.value("matrixAccessToken", m_settings.value("accessToken")).toString();

    m_modernHttp = new ModernHttpClient(this);
    m_beeperAuth = new BeeperAuth(m_modernHttp, this);
    m_matrixCrypto = new MatrixCrypto(m_modernHttp, this);
    m_matrixCrypto->setCredentials(m_url, m_accessToken, m_beeperAuth->userId(), m_beeperAuth->deviceId());
    if (m_settings.value("selfSigningSeedB64", "").toString().isEmpty()) {
        QString savedRec = m_settings.value("recoveryKey", "").toString();
        if (!savedRec.isEmpty() && !m_accessToken.isEmpty()) {
            m_matrixCrypto->unlockAndRestoreBackup(savedRec);
        }
    }
    m_matrixSync = new MatrixSync(m_modernHttp, m_matrixCrypto, this);
    m_matrixSync->setCredentials(m_url, m_accessToken, m_beeperAuth->userId());

    connect(m_beeperAuth, SIGNAL(statusChanged(QString)), this, SIGNAL(connectionStatus(QString)));
    connect(m_beeperAuth, SIGNAL(emailCodeSent(QString)), this, SIGNAL(emailCodeSent(QString)));
    connect(m_beeperAuth, SIGNAL(loginFailed(QString)), this, SIGNAL(beeperLoginFailed(QString)));
    connect(m_beeperAuth, SIGNAL(loggedOut()), this, SIGNAL(beeperLoggedOut()));
    connect(m_beeperAuth, SIGNAL(loginSucceeded(QString,QString,QString,QString)),
            this, SLOT(onBeeperLoginSucceeded(QString,QString,QString,QString)));

    connect(m_matrixCrypto, SIGNAL(cryptoStatus(QString)), this, SIGNAL(connectionStatus(QString)));
    connect(m_matrixCrypto, SIGNAL(backupRestored(int)), this, SIGNAL(cryptoBackupRestored(int)));
    connect(m_matrixCrypto, SIGNAL(backupFailed(QString)), this, SIGNAL(cryptoBackupFailed(QString)));

    connect(m_matrixSync, SIGNAL(syncProgress(QString,int)), this, SIGNAL(syncProgress(QString,int)));
    connect(m_matrixSync, SIGNAL(initialSyncFinished(int,int)), this, SLOT(onMatrixInitialSyncFinished(int,int)));
    connect(m_matrixSync, SIGNAL(incrementalSyncFinished(int)), this, SLOT(onMatrixIncrementalSyncFinished(int)));
    connect(m_matrixSync, SIGNAL(roomMessagesFetched(QString,int)), this, SLOT(onMatrixRoomMessagesFetched(QString,int)));
    connect(m_matrixSync, SIGNAL(roomReadOnlyChanged(QString,bool)), this, SLOT(onMatrixRoomReadOnlyChanged(QString,bool)));
    connect(m_matrixSync, SIGNAL(olderMessagesFetched(QString,int,bool)), this, SIGNAL(olderMessagesReady(QString,int,bool)));
    connect(m_matrixSync, SIGNAL(syncError(QString)), this, SLOT(onMatrixSyncError(QString)));
    connect(m_matrixSync, SIGNAL(messageSent(QString,QString)), this, SLOT(onMatrixMessageSent(QString,QString)));
    connect(m_matrixSync, SIGNAL(reactionSent(QString,QString)), this, SIGNAL(reactionSentSuccessfully(QString,QString)));
    connect(m_matrixSync, SIGNAL(messageDeleted(QString)), this, SIGNAL(messageDeletedSuccessfully(QString)));
    connect(m_matrixSync, SIGNAL(messageEdited(QString)), this, SIGNAL(messageEditedSuccessfully(QString)));
    connect(m_matrixSync, SIGNAL(incomingMessageNotification(QString,QString,QString,QString,QString)),
            this, SLOT(sendNotificationToService(QString,QString,QString,QString,QString)));

    connect(this, SIGNAL(imageDownloaded(QString,QString)), this, SLOT(onForwardMediaDownloaded(QString,QString)));
    connect(this, SIGNAL(downloadFailed(QString,QString)), this, SLOT(onForwardMediaDownloadFailed(QString,QString)));

    QTimer::singleShot(3000, this, SLOT(pruneOldImageThumbnails()));
}

// REST Isteklerinde olusan SSL hatalarini otomatik bastiran slot
void Database::onGlobalSslErrors(QNetworkReply *reply, const QList<QSslError> &errors) {
    Q_UNUSED(errors);
    if (reply) {
        reply->ignoreSslErrors();
    }
}

bool Database::initRun() const {
    return m_initRun;
}

void Database::setInitRun(bool value) {
    qDebug() << "[Database.cpp] \n[DATABASE] setInitRun() called with value:" << value;
    if (m_initRun != value) {
        qDebug() << "[DATABASE] Value changed from" << m_initRun << "to" << value;
        m_initRun = value;

        // Save the value persistently
        m_settings.setValue("initRun", value);
        m_settings.sync();
        qDebug() << "[DATABASE] Saved initRun=" << value << "to QSettings";
        emit initRunChanged();
        //m_url = m_settings.value("serverUrl").toString();
        //m_accessToken=m_settings.value("accessToken").toString();
        qDebug() << "[DATABASE] Emitted initRunChanged() signal";

    } else {
        qDebug() << "[DATABASE] Value unchanged (still" << value << "), no signal emitted";
    }

}

QVariantList Database::getSettingsList() {
    QVariantList uiList;
    m_settings.sync();
    QStringList names = m_settings.value("network_names").toStringList();
    QStringList accIDs = m_settings.value("account_ids").toStringList();


    qDebug() << "[Database.cpp] --- C++: Reading names:" << names;

    for (int i = 0; i < names.size(); ++i) {
        QString name = names[i];
        QString accID = accIDs[i];

        QVariantMap row;
        row["account"] = accID;
        row["network"] = name;
        row["active"] = m_settings.value("state_" + accID, true).toBool();
        uiList.append(row);
    }
    return uiList;
}

QVariantList Database::getSelectedAccountsForMain() {
    QVariantList selectedList;
    m_settings.sync();

    QStringList accountNames = m_settings.value("network_names").toStringList();
    QStringList accountIDs = m_settings.value("account_ids").toStringList();
    //QStringList displayTexts = m_settings.value("display_texts").toStringList();

    // Return only accounts where state_X is true
    for (int i = 0; i < accountNames.size(); ++i) {
        QString name = accountNames[i];
        QString idds = accountIDs[i];
        bool isSelected = m_settings.value("state_" + idds, true).toBool();

        if (isSelected) {
            QVariantMap accountData;
            accountData["network"] = name;

            // USE THE API 'network' FIELD SAVED IN displayTexts
            //QString display = (i < displayTexts.size()) ? displayTexts[i] : name;
            //accountData["label"] = display;
            //accountData["displayText"] = display;

            accountData["accountID"] = (i < accountIDs.size()) ? accountIDs[i] : "";
            //accountData["index"] = selectedList.size();
            selectedList.append(accountData);
        }
    }

    //qDebug() << "[DATABASE] getSelectedAccounts: Labels found:" << selectedList;
    return selectedList;
}

// settings.qml'de hesaplar aktif/deaktif edildiğinde çalışır.
void Database::updateSetting(const QString &accID, bool value) {
    m_settings.setValue("state_" + accID, value);
    m_settings.sync();
    qDebug()<<"DATABASE updateSetting called!" << accID << value;
    if (m_invokeManager) {
        bb::system::InvokeRequest hubSyncReq;
        hubSyncReq.setTarget("com.example.BerryBeepUIService");
        hubSyncReq.setAction("com.example.BerryBeepUIService.HUB_SYNC_ACCOUNTS");
        m_invokeManager->invoke(hubSyncReq);
    }
}

bool Database::getSetting(const QString &accID, bool defaultValue) {
    m_settings.sync();
    qDebug()<<"DATABASE getSettings called!";
    return m_settings.value("state_" + accID, defaultValue).toBool();
}

// hesapların listesini ve etkinlik ayarını döndürür
QStringList Database::getActiveAccountIDs() {
    QStringList activeList;

    // 1. Tüm kayıtlı ID listesini hafızadan çek
    QStringList allIDs = m_settings.value("account_ids").toStringList();

    // 2. Her ID için kontrol yap
    foreach (const QString &accID, allIDs) {
        // "state_ID" ayarını oku, değer yoksa varsayılanı true (aktif) kabul et
        bool isActive = m_settings.value("state_" + accID, true).toBool();

        // Sadece aktifse listeye ekle
        if (isActive) {
            activeList << accID;
        }
    }

    return activeList;
}

void Database::fetchAccounts() {
    if (m_accessToken.isEmpty()) {
        emit connectionStatus("Please sign in with your Beeper email first.");
        return;
    }

    QMap<QString, QString> headers;
    headers["Authorization"] = "Bearer " + m_accessToken;
    headers["Accept"] = "application/json";

    emit connectionStatus("Fetching Beeper accounts...");
    ModernHttpReply *reply = m_modernHttp->get(QUrl("https://api.beeper.com/whoami"), headers, 30);
    connect(reply, SIGNAL(finished()), this, SLOT(onWhoamiFetched()));
}

void Database::onWhoamiFetched() {
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;

    int statusCode = reply->statusCode();
    QByteArray responseData = reply->readAll();
    QString errStr = reply->errorString();
    reply->deleteLater();

    qDebug() << "[DATABASE] /whoami HTTP:" << statusCode << "err:" << errStr << "body:" << responseData.left(600);

    QStringList networkNames;
    QStringList accountIDs;
    QStringList loginIDs;

    m_settings.beginGroup("network_mapping");

    if (statusCode >= 200 && statusCode < 300 && !responseData.isEmpty()) {
        JsonDataAccess jda;
        QVariantMap root = jda.loadFromBuffer(responseData).toMap();
        QVariantMap userMap = root.value("user").toMap();
        QVariantMap bridges = userMap.value("bridges").toMap();

        for (QVariantMap::const_iterator it = bridges.begin(); it != bridges.end(); ++it) {
            QString bridgeName = it.key();
            if (bridgeName.isEmpty()) continue;

            // Pretty display name
            QString displayName = bridgeName;
            displayName[0] = displayName[0].toUpper();
            if (bridgeName.contains("whatsapp", Qt::CaseInsensitive)) displayName = "WhatsApp";
            else if (bridgeName.contains("telegram", Qt::CaseInsensitive)) displayName = "Telegram";
            else if (bridgeName.contains("instagram", Qt::CaseInsensitive)) displayName = "Instagram";
            else if (bridgeName.contains("signal", Qt::CaseInsensitive)) displayName = "Signal";
            else if (bridgeName.contains("facebook", Qt::CaseInsensitive) || bridgeName.contains("meta", Qt::CaseInsensitive) || bridgeName.contains("messenger", Qt::CaseInsensitive)) displayName = "Facebook";
            else if (bridgeName.contains("discord", Qt::CaseInsensitive)) displayName = "Discord";
            else if (bridgeName.contains("slack", Qt::CaseInsensitive)) displayName = "Slack";
            else if (bridgeName.contains("twitter", Qt::CaseInsensitive) || bridgeName.compare("x", Qt::CaseInsensitive) == 0) displayName = "X";
            else if (bridgeName.contains("linkedin", Qt::CaseInsensitive)) displayName = "LinkedIn";
            else if (bridgeName.contains("gmessages", Qt::CaseInsensitive) || bridgeName.contains("googlemessages", Qt::CaseInsensitive) || bridgeName.contains("androidsms", Qt::CaseInsensitive)) displayName = "Google Messages";
            else if (bridgeName.contains("googlechat", Qt::CaseInsensitive) || bridgeName.contains("gchat", Qt::CaseInsensitive)) displayName = "Google Chat";
            else if (bridgeName.contains("imessage", Qt::CaseInsensitive)) displayName = "iMessage";
            else if (bridgeName.contains("bluesky", Qt::CaseInsensitive) || bridgeName.contains("bsky", Qt::CaseInsensitive)) displayName = "Bluesky";
            else if (bridgeName.contains("reddit", Qt::CaseInsensitive)) displayName = "Reddit";
            else if (bridgeName.contains("irc", Qt::CaseInsensitive) || bridgeName.contains("libera", Qt::CaseInsensitive)) displayName = "IRC";
            else if (bridgeName.contains("line", Qt::CaseInsensitive)) displayName = "LINE";
            else if (bridgeName.contains("tumblr", Qt::CaseInsensitive)) displayName = "Tumblr";
            else if (bridgeName.contains("matrix", Qt::CaseInsensitive)) displayName = "Matrix";
            else if (bridgeName.contains("beeper", Qt::CaseInsensitive)) displayName = "Beeper";

            QString loginLabel;
            QString bridgeSelfAvatar;
            QVariantMap bridgeObj = it.value().toMap();
            QVariantMap remoteState = bridgeObj.value("remoteState").toMap();
            for (QVariantMap::const_iterator rit = remoteState.begin(); rit != remoteState.end(); ++rit) {
                QVariantMap rObj = rit.value().toMap();
                QVariantMap rProf = rObj.value("remote_profile").toMap();
                if (bridgeSelfAvatar.isEmpty()) {
                    QString av = rProf.value("avatar").toString().trimmed();
                    if (av.isEmpty()) av = rProf.value("avatar_url").toString().trimmed();
                    if (av.isEmpty()) av = rProf.value("avatarURL").toString().trimmed();
                    if (!av.isEmpty()) bridgeSelfAvatar = av;
                }
                QString phone = rProf.value("phone").toString().trimmed();
                QString email = rProf.value("email").toString().trimmed();
                QString uname = rProf.value("username").toString().trimmed();
                QString rname = rObj.value("remote_name").toString().trimmed();
                if (!phone.isEmpty()) { loginLabel = phone; break; }
                if (!email.isEmpty()) { loginLabel = email; break; }
                if (!uname.isEmpty()) { loginLabel = uname; break; }
                if (!rname.isEmpty()) { loginLabel = rname; break; }
            }
            if (!bridgeSelfAvatar.isEmpty()) {
                m_settings.setValue(bridgeName + "_selfAvatar", bridgeSelfAvatar);
                QString selfUid = m_beeperAuth ? m_beeperAuth->userId() : "";
                if (!selfUid.isEmpty()) {
                    downloadAvatar(selfUid, bridgeSelfAvatar);
                }
            }
            if (loginLabel.isEmpty()) loginLabel = m_beeperAuth->userId();
            qDebug() << "[DATABASE] Bridge" << bridgeName << "display:" << displayName << "loginLabel:" << loginLabel;

            accountIDs << bridgeName;
            networkNames << displayName;
            loginIDs << loginLabel;

            m_settings.setValue(bridgeName, displayName);
            m_settings.setValue(bridgeName + "_loginID", loginLabel);
            if (!m_settings.contains("state_" + bridgeName)) {
                m_settings.setValue("state_" + bridgeName, true);
            }
        }
    }

    // Always include native Matrix / Beeper chats tab
    if (!accountIDs.contains("matrix")) {
        accountIDs << "matrix";
        networkNames << "Beeper (Matrix)";
        loginIDs << m_beeperAuth->userId();
        m_settings.setValue("matrix", "Beeper (Matrix)");
        m_settings.setValue("matrix_loginID", m_beeperAuth->userId());
        if (!m_settings.contains("state_matrix")) {
            m_settings.setValue("state_matrix", true);
        }
    }

    m_settings.endGroup();

    m_settings.setValue("network_names", networkNames);
    m_settings.setValue("account_ids", accountIDs);
    m_settings.setValue("login_ids", loginIDs);
    m_settings.sync();

    emit settingsReady(getSettingsList());
    emit connectionStatus("Accounts found: " + QString::number(accountIDs.size()));

    if (m_invokeManager) {
        bb::system::InvokeRequest hubSyncReq;
        hubSyncReq.setTarget("com.example.BerryBeepUIService");
        hubSyncReq.setAction("com.example.BerryBeepUIService.HUB_SYNC_ACCOUNTS");
        m_invokeManager->invoke(hubSyncReq);
    }
}

void Database::onAccountsFetched() {
    if (!m_accountsReply) return;

    // 1. Ham veriyi oku
    QByteArray responseData = m_accountsReply->readAll();

    // 2. HTTP Durum kodunu kontrol et (200, 401, 404, 500 vb.)
    int statusCode = m_accountsReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    qDebug() << "[DATABASE] HTTP Status Code:" << statusCode;

    // 3. Ağ hatası kontrolü
    if (m_accountsReply->error() != QNetworkReply::NoError) {
        qWarning() << "[DATABASE ERROR] Network: " << m_accountsReply->errorString();
        qWarning() << "[DATABASE ERROR] Server Error Body: " << responseData; // Hata mesajının içeriğini gör
        emit connectionStatus("Network Error: "+m_accountsReply->errorString());
        m_accountsReply->deleteLater();
        m_accountsReply = 0;
        return;
    }

    // Eğer veri boşsa hiç parse etmeye çalışıp crash/hata almayalım
    if (responseData.isEmpty()) {
        qWarning() << "[DATABASE ERROR] Received empty response from server.";
        m_accountsReply->deleteLater();
        m_accountsReply = 0;
        return;
    }

    JsonDataAccess jda;
    QVariant jsonVar = jda.loadFromBuffer(responseData);

    if (jda.hasError()) {
        qWarning() << "[DATABASE ERROR] JSON Parse Error: " << jda.error().errorMessage();
        qWarning() << "[DATABASE ERROR] Invalid JSON Content was: " << responseData;
        m_accountsReply->deleteLater();
        m_accountsReply = 0;
        return;
    }

    QStringList networkNames;
    QStringList accountIDs;
    QStringList loginIDs; // YENİ: loginID listesi eklendi

    QVariantList accountsList = jsonVar.toList();

    m_settings.beginGroup("network_mapping");

    for (int i = 0; i < accountsList.size(); ++i) {
        QVariantMap obj = accountsList.at(i).toMap();
        QString accID = obj["accountID"].toString();
        QString network = obj["network"].toString();
        QString loginID = obj["loginID"].toString(); // YENİ: JSON'dan loginID çekildi

        if (!accID.isEmpty()) {
            accountIDs << accID;
            networkNames << network;
            loginIDs << loginID; // YENİ: Listeye eklendi

            // accID -> network eşleşmesi
            m_settings.setValue(accID, network);

            m_settings.setValue(accID + "_loginID", loginID);

            if (!m_settings.contains("state_" + accID)) {
                m_settings.setValue("state_" + accID, true);
            }
        }
    }

    m_settings.endGroup();

    m_settings.setValue("network_names", networkNames);
    m_settings.setValue("account_ids", accountIDs);
    m_settings.setValue("login_ids", loginIDs); // YENİ: Liste ayarları kaydedildi
    m_settings.sync();

    emit settingsReady(getSettingsList());
    emit syncProgress("Accounts found:" + QString::number(accountIDs.size()), chatPercent);

    m_accountsReply->deleteLater();
    m_accountsReply = 0;
}

QString Database::getNetworkNameByAccountID(const QString &accountID) {
    if (accountID.isEmpty()) return QString();

    // Kaydettiğimiz gruptan veriyi çekiyoruz
    // value(key, defaultValue) yapısı sayesinde veri yoksa "" döner
    return m_settings.value("network_mapping/" + accountID, "").toString();
}

QVariantList Database::getChatListForAccount(const QString &accountID, int limit, int offset) {
    QVariantList chatList;
    if (accountID.isEmpty()) return chatList;

    QSqlDatabase db = QSqlDatabase::database("chats_db_conn");

    if (!db.isOpen()) {
        qCritical() << "[SERVICE] Kritik Hata: Veritabanı açık değil!";
        return chatList;
    }

    QSqlQuery query(db);
    // imgURL sütunu sorguya eklendi
    query.prepare("SELECT id, title, type, unreadCount, lastActivity, "
                  "isPinned, isArchived, isMuted, preview_json, isReadOnly, imgURL, participants_json "
                  "FROM chats "
                  "WHERE accountID = ? "
                  "ORDER BY isPinned DESC, lastActivity DESC "
                  "LIMIT ? OFFSET ?");

    query.addBindValue(accountID);
    query.addBindValue(limit);
    query.addBindValue(offset);

    if (!query.exec()) {
        qWarning() << "[DATABASE] Chat list query failed:" << query.lastError().text();
        return chatList;
    }

    QSqlRecord rec = query.record();
    const int idIdx = rec.indexOf("id");
    const int titleIdx = rec.indexOf("title");
    const int typeIdx = rec.indexOf("type");
    const int unreadIdx = rec.indexOf("unreadCount");
    const int lastActivityIdx = rec.indexOf("lastActivity");
    const int pinnedIdx = rec.indexOf("isPinned");
    const int archivedIdx = rec.indexOf("isArchived");
    const int mutedIdx = rec.indexOf("isMuted");
    const int readOnlyIdx = rec.indexOf("isReadOnly");
    const int previewIdx = rec.indexOf("preview_json");
    const int imgUrlIdx = rec.indexOf("imgURL"); // Avatar URL sütunu
    const int participantsIdx = rec.indexOf("participants_json"); // Avatar URL sütunu

    bb::data::JsonDataAccess jda;

    while (query.next()) {
        QString chatID = query.value(idIdx).toString();
        QString chatTitle = query.value(titleIdx).toString();
        QString timestamp = query.value(lastActivityIdx).toString();
        QString chatType = query.value(typeIdx).toString();
        QString chatImgUrl = query.value(imgUrlIdx).toString();
        QString participantsJsonStr = query.value(participantsIdx).toString();
        //qDebug() <<chatTitle<<":"<<timestamp;
        //qDebug() << "[DATABASE] chatTitle1:" << chatTitle<<" participantsJsonStr:"<<participantsJsonStr;
        // --- GÖRSEL URL BOŞSA PARTICIPANTS_JSON ÜZERİNDEN ALMA MANTIĞI ---
        if (chatImgUrl.isEmpty() && !participantsJsonStr.isEmpty() && chatType == "single") {
            QString cleanedJson = participantsJsonStr.trimmed();

            // Varsa baştaki "[]" ve {} karakterlerini substring (mid) ile kırpıyoruz
            if (cleanedJson.startsWith("[]")) {
                cleanedJson = cleanedJson.mid(2).trimmed();
            }
            if (cleanedJson.startsWith("{}")) {
                cleanedJson = cleanedJson.mid(2).trimmed();
            }

            QVariant parsedData = jda.loadFromBuffer(cleanedJson);
            if (!jda.hasError()) {
                QVariantMap wrapperMap = parsedData.toMap();
                QVariantList itemsList = wrapperMap.value("items").toList();
                if (!itemsList.isEmpty()) {
                    QVariantMap firstItem = itemsList.at(0).toMap();
                    chatImgUrl = firstItem.value("imgURL").toString();
                    //qDebug() << "[DATABASE] chatTitle2:" << chatTitle<<" chatImgUrl:"<<chatImgUrl;
                }
            } else {
                qWarning() << "[DATABASE] Failed to parse participants_json for chatID:" << chatID;
            }
        }

        QVariantMap chat;
        chat["accountID"] = accountID;
        chat["chatID"] = chatID;
        chat["chatName"] = chatTitle;
        chat["unreadCount"] = query.value(unreadIdx).toInt();

        chat["isPinned"] = query.value(pinnedIdx).toBool();
        chat["isArchived"] = query.value(archivedIdx).toBool();
        chat["isMuted"] = query.value(mutedIdx).toBool();
        chat["isReadOnly"] = query.value(readOnlyIdx).toBool();

        chat["lastMessageTime"] = formatTimeForDisplay(timestamp);
        chat["timestamp"] = timestamp;

        // --- AVATAR ÖNBELLEK VE KONTROL MANTIĞI ---
        QString localAvatarUrl = "";
        if (!chatImgUrl.isEmpty()) {
            QSqlDatabase avatarDb = QSqlDatabase::database("avatars_db_conn");
            if (avatarDb.isOpen()) {
                QSqlQuery avatarQuery(avatarDb);
                avatarQuery.prepare("SELECT imgURL, localURL FROM chat_avatars WHERE chatID = ?");
                avatarQuery.addBindValue(chatID);

                bool needsDownload = true;
                if (avatarQuery.exec() && avatarQuery.next()) {
                    QString cachedImgUrl = avatarQuery.value(0).toString();
                    QString cachedLocalUrl = avatarQuery.value(1).toString();

                    // URL aynıysa ve dosya diskte hâlâ duruyorsa tekrar indirme
                    if (cachedImgUrl == chatImgUrl && !cachedLocalUrl.isEmpty() && QFile::exists(cachedLocalUrl)) {
                        localAvatarUrl = "file://" + cachedLocalUrl;
                        needsDownload = false;
                    }
                }

                if (needsDownload) {
                    downloadAvatar(chatID, chatImgUrl);
                }
            }
        }else{
            //qDebug() << "[DATABASE] participants:" << participants;

        }
        chat["avatarUrl"] = localAvatarUrl;

        // --- PREVIEW JSON İŞLEME MANTIĞI ---
        QString previewJsonStr = query.value(previewIdx).toString();
        QString lastMsgText = "";
        QString lastMsgType = "TEXT";
        bool isSender = false;
        QString senderName = "";

        if (!previewJsonStr.isEmpty()) {
            QVariantMap previewMap = jda.loadFromBuffer(previewJsonStr).toMap();
            if (!jda.hasError()) {
                lastMsgText = previewMap.value("text").toString();
                lastMsgType = previewMap.value("type", "TEXT").toString();
                isSender = previewMap.value("isSender", false).toBool();
                senderName = previewMap.value("senderName", "SenderName").toString();
            }
        }

        QString displayBody = convertToPlainText(lastMsgText);
        QString upperLastType = lastMsgType.toUpper();
        if (upperLastType == "IMAGE" && !displayBody.startsWith(QString::fromUtf8("📷"))) {
            displayBody = QString::fromUtf8("📷 Photo ") + displayBody;
        } else if ((upperLastType == "VIDEO" || upperLastType == "VIDEO_MESSAGE") && !displayBody.startsWith(QString::fromUtf8("🎥"))) {
            displayBody = QString::fromUtf8("🎥 Video ") + displayBody;
        } else if ((upperLastType.contains("AUDIO") || upperLastType.contains("VOICE")) && !displayBody.startsWith(QString::fromUtf8("🔉"))) {
            displayBody = QString::fromUtf8("🔉 Audio ") + displayBody;
        } else if (upperLastType == "FILE" && !displayBody.startsWith(QString::fromUtf8("📄"))) {
            displayBody = QString::fromUtf8("📄 File ") + displayBody;
        } else if (upperLastType == "LOCATION" && !displayBody.startsWith(QString::fromUtf8("📍"))) {
            displayBody = QString::fromUtf8("📍 Location ") + displayBody;
        } else if (upperLastType == "STICKER" && !displayBody.startsWith(QString::fromUtf8("🌞"))) {
            displayBody = QString::fromUtf8("🌞 Sticker ") + displayBody;
        }
        displayBody = displayBody.trimmed();
        QString plainBody;

        if (chatType == "group") {
            QString lowerTitle = chatTitle.toLower();
            if (lowerTitle.contains("status") || lowerTitle.contains("broadcast")) {
                chatType = "status";
            } else if (senderName.contains("bot", Qt::CaseInsensitive)) {
                chatType = "channel";
            }
        }

        if (isSender){
            senderName = "you";
        }

        if (chatType != "single" && chatType != "channel" && !displayBody.isEmpty()){
            plainBody = QString("%1: %2").arg(senderName.toUpper()).arg(displayBody);
        } else {
            plainBody = displayBody;
        }

        bool isDel = displayBody.contains("deleted");
        bool isEdit = displayBody.contains("edited");

        if (isDel || isEdit){
            plainBody = QString("%1 %2").arg(senderName.toUpper()).arg(displayBody);
        }

        if (isDel && chatType == "group"){
            plainBody = " A message is deleted";
        }

        chat["displayLower"] = plainBody;
        chat["displayUpper"] = chatTitle;
        chat["avatarInitial"] = getInitial(chatTitle);

        if (chatType == "status") {
            chat["displayUpper"] = "Status Update";
            chat["avatarInitial"] = "S";
        }

        chat["chatType"] = chatType;

        chatList.append(chat);
    }

    qDebug() << "[DATABASE] Loaded" << chatList.size() << "chats for account:" << accountID;
    return chatList;
}
static QString bridgeCommandPrefixForAccount(const QString &accountID);

void Database::syncChats(const QString &cursor, QString callbackAction) {
    Q_UNUSED(cursor);
    if (!m_matrixSync) return;
    m_matrixSync->setCredentials(m_url, m_accessToken, m_beeperAuth->userId());
    QStringList activeAccs = getActiveAccountIDs();
    if (callbackAction == "PREPARE_QUEUE") {
        QStringList groupSyncBridges;
        for (int i = 0; i < activeAccs.size(); ++i) {
            QString low = activeAccs.at(i).toLower();
            if (low.contains("whatsapp") || low.contains("signal")) {
                groupSyncBridges.append(activeAccs.at(i));
            }
        }
        if (!groupSyncBridges.isEmpty() && m_matrixCrypto && m_modernHttp) {
            startWaGroupSyncBeforeInitialSync(activeAccs, groupSyncBridges);
            return;
        }
        m_matrixSync->startInitialSync(activeAccs);
    } else {
        m_matrixSync->startIncrementalSync(activeAccs, 0);
    }
}

void Database::startWaGroupSyncBeforeInitialSync(const QStringList &activeAccounts, const QStringList &targetBridges) {
    m_waGroupSyncTimer->stop();
    m_pendingWaGroupSync = PendingWaGroupSync();
    m_pendingWaGroupSync.activeAccounts = activeAccounts;
    m_pendingWaGroupSync.targetBridges = targetBridges;
    m_pendingWaGroupSync.active = true;
    processNextBridgeGroupSync();
}

void Database::processNextBridgeGroupSync() {
    m_waGroupSyncTimer->stop();
    if (!m_pendingWaGroupSync.active) return;

    if (m_pendingWaGroupSync.targetBridges.isEmpty()) {
        if (m_pendingWaGroupSync.anyQueued) {
            emit syncProgress("Groups queued, fetching chats...", 10);
            QTimer::singleShot(4000, this, SLOT(continueInitialSyncAfterWaGroups()));
        } else {
            continueInitialSyncAfterWaGroups();
        }
        return;
    }

    QString bridgeAcc = m_pendingWaGroupSync.targetBridges.takeFirst();
    QString botUser = bridgeBotUserIdForAccount(bridgeAcc);
    if (botUser.isEmpty()) {
        processNextBridgeGroupSync();
        return;
    }

    m_pendingWaGroupSync.currentBridge = bridgeAcc;
    m_pendingWaGroupSync.currentBotUserId = botUser;
    m_pendingWaGroupSync.botRoomId.clear();

    QString niceName = bridgeAcc.toLower().contains("signal") ? "Signal" : "WhatsApp";
    emit syncProgress("Syncing " + niceName + " groups...", 5);

    QString cacheKey = bridgeBotRoomKeyForAccount(bridgeAcc);
    QString cachedBotRoom = m_settings.value(cacheKey, "").toString().trimmed();
    qDebug() << "[DATABASE] Pre-sync: triggering 'sync groups' for" << bridgeAcc << "via E2EE bot room:" << cachedBotRoom;

    if (!cachedBotRoom.isEmpty()) {
        m_pendingWaGroupSync.botRoomId = cachedBotRoom;
        sendPendingWaGroupSyncCommand();
        return;
    }

    QString base = m_url.isEmpty() ? QString("https://matrix.beeper.com") : m_url;
    while (base.endsWith('/')) base.chop(1);
    QUrl url(base + "/_matrix/client/v3/createRoom");

    QMap<QString, QString> headers;
    headers["Authorization"] = "Bearer " + m_accessToken;
    headers["Content-Type"] = "application/json";
    headers["Accept"] = "application/json";

    QVariantMap payload;
    payload["is_direct"] = true;
    payload["preset"] = "trusted_private_chat";
    QVariantList inviteList;
    inviteList.append(botUser);
    payload["invite"] = inviteList;

    QVariantMap encContent;
    encContent["algorithm"] = "m.megolm.v1.aes-sha2";
    QVariantMap encEvent;
    encEvent["type"] = "m.room.encryption";
    encEvent["state_key"] = "";
    encEvent["content"] = encContent;
    QVariantList initialState;
    initialState.append(encEvent);
    payload["initial_state"] = initialState;

    QByteArray jsonPayload;
    bb::data::JsonDataAccess jda;
    jda.saveToBuffer(payload, &jsonPayload);

    ModernHttpReply *reply = m_modernHttp->post(url, jsonPayload, headers, 20);
    if (!reply) {
        processNextBridgeGroupSync();
        return;
    }
    connect(reply, SIGNAL(finished()), this, SLOT(onWaGroupSyncRoomCreated()));
}

void Database::onWaGroupSyncRoomCreated() {
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;

    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    bool hasErr = reply->hasError();
    reply->deleteLater();

    if (!m_pendingWaGroupSync.active) return;

    if (hasErr || status < 200 || status >= 300) {
        qWarning() << "[DATABASE] Group sync bot room creation failed HTTP" << status << "for" << m_pendingWaGroupSync.currentBridge;
        processNextBridgeGroupSync();
        return;
    }

    bb::data::JsonDataAccess jda;
    QString roomId = jda.loadFromBuffer(body).toMap().value("room_id").toString();
    if (roomId.isEmpty()) {
        processNextBridgeGroupSync();
        return;
    }

    m_pendingWaGroupSync.botRoomId = roomId;
    m_settings.setValue(bridgeBotRoomKeyForAccount(m_pendingWaGroupSync.currentBridge), roomId);
    m_settings.sync();
    muteBridgeBotRoom(roomId);

    qDebug() << "[DATABASE] Group sync E2EE bot room created:" << roomId << "- waiting 1.2s for bot join...";
    QTimer::singleShot(1200, this, SLOT(sendPendingWaGroupSyncCommand()));
}

void Database::sendPendingWaGroupSyncCommand() {
    if (!m_pendingWaGroupSync.active || m_pendingWaGroupSync.botRoomId.isEmpty() || !m_matrixSync || !m_matrixCrypto) {
        processNextBridgeGroupSync();
        return;
    }

    muteBridgeBotRoom(m_pendingWaGroupSync.botRoomId);

    QString prefix = bridgeCommandPrefixForAccount(m_pendingWaGroupSync.currentBridge);
    QString fullCmd = prefix.isEmpty() ? QString("sync groups") : (prefix + " sync groups");

    QString pendingId = "bridge_syncgrp_" + QString::number(QDateTime::currentMSecsSinceEpoch());
    m_pendingWaGroupSync.pendingMsgId = pendingId;
    m_pendingWaGroupSync.sentTimestampMs = QDateTime::currentMSecsSinceEpoch() - 2000;
    m_pendingWaGroupSync.pollCount = 0;

    qDebug() << "[DATABASE] Sending E2EE" << fullCmd << "to room:" << m_pendingWaGroupSync.botRoomId;
    m_matrixSync->sendMessage(m_pendingWaGroupSync.botRoomId, pendingId, fullCmd);
}

void Database::pollWaGroupSyncReply() {
    if (!m_pendingWaGroupSync.active || !m_modernHttp) {
        m_waGroupSyncTimer->stop();
        return;
    }

    m_pendingWaGroupSync.pollCount++;
    if (m_pendingWaGroupSync.pollCount > 10) {
        qWarning() << "[DATABASE] Group sync timed out for" << m_pendingWaGroupSync.currentBridge << "- continuing...";
        processNextBridgeGroupSync();
        return;
    }

    performPeriodicSync();

    QString base = m_url.isEmpty() ? QString("https://matrix.beeper.com") : m_url;
    while (base.endsWith('/')) base.chop(1);
    QString encRoom = QString::fromLatin1(QUrl::toPercentEncoding(m_pendingWaGroupSync.botRoomId));
    QUrl url = QUrl::fromEncoded((base + "/_matrix/client/v3/rooms/" + encRoom + "/messages?dir=b&limit=6").toUtf8());

    QMap<QString, QString> headers;
    headers["Authorization"] = "Bearer " + m_accessToken;
    headers["Accept"] = "application/json";

    ModernHttpReply *reply = m_modernHttp->get(url, headers, 15);
    if (!reply) return;
    connect(reply, SIGNAL(finished()), this, SLOT(onWaGroupSyncMessagesFetched()));
}

void Database::onWaGroupSyncMessagesFetched() {
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;

    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    bool hasErr = reply->hasError();
    reply->deleteLater();

    if (!m_pendingWaGroupSync.active) return;
    if (hasErr || status < 200 || status >= 300 || body.isEmpty()) return;

    bb::data::JsonDataAccess jda;
    QVariantList chunk = jda.loadFromBuffer(body).toMap().value("chunk").toList();

    for (int i = 0; i < chunk.size(); ++i) {
        QVariantMap ev = chunk.at(i).toMap();
        QString evType = ev.value("type").toString();
        QString senderId = ev.value("sender").toString();
        if (senderId.compare(m_pendingWaGroupSync.currentBotUserId, Qt::CaseInsensitive) != 0) continue;

        qint64 tsMs = ev.value("origin_server_ts").toLongLong();
        if (tsMs < m_pendingWaGroupSync.sentTimestampMs) continue;

        QVariantMap content = ev.value("content").toMap();
        if (evType == "m.room.encrypted" && m_matrixCrypto) {
            QVariantMap decrypted = m_matrixCrypto->decryptMegolmEvent(m_pendingWaGroupSync.botRoomId, content);
            if (decrypted.isEmpty()) continue;
            evType = decrypted.value("type").toString();
            content = decrypted.value("content").toMap();
        }
        if (evType != "m.room.message") continue;

        QString msgBody = content.value("body").toString().trimmed();
        QString lowBody = msgBody.toLower();
        QString botEvId = ev.value("event_id").toString();
        if (!botEvId.isEmpty()) markBridgeBotEventRead(m_pendingWaGroupSync.botRoomId, botEvId);

        if (lowBody.contains("bridge bot") || lowBody.contains("for help") || lowBody.startsWith("hello, i'm")) {
            continue;
        }

        qDebug() << "[DATABASE] Group sync bot reply (" << m_pendingWaGroupSync.currentBridge << "):" << msgBody;
        m_waGroupSyncTimer->stop();

        if (lowBody.contains("queued") || lowBody.contains("synced") || lowBody.contains("syncing")) {
            m_pendingWaGroupSync.anyQueued = true;
        }
        processNextBridgeGroupSync();
        return;
    }
}

void Database::continueInitialSyncAfterWaGroups() {
    m_waGroupSyncTimer->stop();
    if (!m_pendingWaGroupSync.active) return;
    QStringList accs = m_pendingWaGroupSync.activeAccounts;
    m_pendingWaGroupSync.active = false;

    if (m_matrixSync) {
        m_matrixSync->startInitialSync(accs);
    }
}

void Database::onMatrixInitialSyncFinished(int totalChats, int totalMessages) {
    m_totalMessagesDownloaded = totalMessages;
    chatPercent = 100;
    qDebug() << "[DATABASE] Matrix initial sync done! Chats:" << totalChats << "Msgs:" << totalMessages;
    finishDatabaseSync();
}

void Database::onMatrixIncrementalSyncFinished(int newMessagesCount) {
    if (newMessagesCount > 0) {
        QFile refreshFile("/accounts/1000/shared/misc/BerryBeep/ui_refresh_trigger.txt");
        if (refreshFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            refreshFile.write(QByteArray::number(QDateTime::currentMSecsSinceEpoch()));
            refreshFile.close();
        }
        emit dataRefreshRequested();
        emit messagesUpdated();
        qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        if (nowMs - m_lastThumbPruneMs > 300000) {
            pruneOldImageThumbnails();
        }
    }
}

void Database::onMatrixRoomMessagesFetched(const QString &roomId, int count) {
    Q_UNUSED(roomId);
    if (count > 0) {
        QFile refreshFile("/accounts/1000/shared/misc/BerryBeep/ui_refresh_trigger.txt");
        if (refreshFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            refreshFile.write(QByteArray::number(QDateTime::currentMSecsSinceEpoch()));
            refreshFile.close();
        }
        emit messagesUpdated();
        emit dataRefreshRequested();
    }
}

void Database::onMatrixRoomReadOnlyChanged(const QString &roomId, bool isReadOnly) {
    emit chatReadOnlyChanged(roomId, isReadOnly);
    emit dataRefreshRequested();
}

void Database::onMatrixSyncError(const QString &error) {
    qWarning() << "[DATABASE] Matrix sync error:" << error;
    emit connectionStatus("Sync error: " + error);
}

void Database::onMatrixMessageSent(const QString &pendingMsgId, const QString &matrixEventId) {
    if (pendingMsgId.startsWith("bridge_cmd_")) {
        if (m_pendingBridgeChat.active && pendingMsgId == m_pendingBridgeChat.pendingMsgId) {
            qDebug() << "[DATABASE] E2EE bridge command delivered:" << matrixEventId << "- starting reply poll...";
            m_pendingBridgeChat.sentTimestampMs = QDateTime::currentMSecsSinceEpoch() - 1000;
            m_pendingBridgeChat.pollCount = 0;
            m_bridgePollTimer->start();
        }
        return;
    }
    if (pendingMsgId.startsWith("bridge_srch_")) {
        if (m_pendingBridgeSearch.active && pendingMsgId == m_pendingBridgeSearch.pendingMsgId &&
            m_pendingBridgeSearch.requestId == m_searchRequestId) {
            qDebug() << "[DATABASE] E2EE bridge search delivered:" << matrixEventId << "- starting reply poll...";
            m_pendingBridgeSearch.sentTimestampMs = QDateTime::currentMSecsSinceEpoch() - 1000;
            m_pendingBridgeSearch.pollCount = 0;
            m_bridgeSearchTimer->start();
        }
        return;
    }
    if (pendingMsgId.startsWith("bridge_syncgrp_")) {
        if (m_pendingWaGroupSync.active && pendingMsgId == m_pendingWaGroupSync.pendingMsgId) {
            qDebug() << "[DATABASE] E2EE WA group sync command delivered:" << matrixEventId << "- starting reply poll...";
            m_pendingWaGroupSync.sentTimestampMs = QDateTime::currentMSecsSinceEpoch() - 1000;
            m_pendingWaGroupSync.pollCount = 0;
            m_waGroupSyncTimer->start();
        }
        return;
    }
    emit messageSentSuccessfully(pendingMsgId);
    emit messageDelivered(pendingMsgId, matrixEventId);
    QFile refreshFile("/accounts/1000/shared/misc/BerryBeep/ui_refresh_trigger.txt");
    if (refreshFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        refreshFile.write(QByteArray::number(QDateTime::currentMSecsSinceEpoch()));
        refreshFile.close();
    }
    if (m_matrixSync) {
        m_matrixSync->startIncrementalSync(getActiveAccountIDs(), 0);
    }
}

void Database::onChatsFetched() {
    if (!m_chatsReply) return;

    QString callback = m_chatsReply->property("callbackAction").toString();
    QByteArray responseData = m_chatsReply->readAll();

    m_chatsReply->deleteLater();
    m_chatsReply = 0;

    bb::data::JsonDataAccess jda;
    QVariantMap root = jda.loadFromBuffer(responseData).toMap();

    if (jda.hasError()) {
        qWarning() << "[DATABASE] JSON Parse Error in onChatsFetched";
        return;
    }

    QVariantList items = root["items"].toList();
    bool hasMore = root["hasMore"].toBool();
    QString oldestCursor = root["oldestCursor"].toString();

    QVariantList selectedAccounts = getSelectedAccountsForMain();
    QStringList activeAccountIDs;
    foreach (const QVariant &acc, selectedAccounts) {
        activeAccountIDs << acc.toMap()["accountID"].toString();
    }

    qDebug() << "[DATABASE] Gelen toplam:" << items.size() << "Filtrelenecek aktif hesaplar:" << activeAccountIDs;

    if (!items.isEmpty()) {
        foreach (const QVariant &v, items) {
            QVariantMap chat = v.toMap();
            QString chatAccountID = chat["accountID"].toString();

            if (!activeAccountIDs.contains(chatAccountID)) {
                continue; // Hesap pasifse atla
            }

            QString chatId = chat["id"].toString();
            if (!chatId.isEmpty()) {
                QVariantMap chatNode;
                chatNode["chatId"] = chatId;
                chatNode["accountId"] = chatAccountID;
                m_syncChatQueue.append(chatNode); // Doğrudan kuyruğa ekle
            }
        }
    }

    // --- PAGINATION & CALLBACK KARARLARI ---
    if (hasMore && !oldestCursor.isEmpty() && !items.isEmpty()) {
        // Sonraki sayfayı iste (Kuyruk birikmeye devam eder)
        syncChats(oldestCursor, callback);
    } else {
        // Tüm sayfalar bitti, kuyruk tamamen doldu. İşlemi başlatabiliriz.
        qDebug() << "[DATABASE] Tum sayfalama tamamlandi. Toplam Kuyruk Boyutu:" << m_syncChatQueue.size();

        if (callback == "PREPARE_QUEUE") {
            prepareMessageSyncQueue();
        } else if (callback == "JUST_REFRESH") {
            emit dataRefreshRequested();
        }
    }
}

void Database::initializeDatabaseSync() {
    qDebug() << "[DATABASE] --- Starting Fresh Global Centralized Sync ---";

    QString utcTimestamp = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    m_settings.setValue("lastSyncTimestamp", utcTimestamp);
    m_settings.remove("matrixNextBatch");
    m_settings.sync();

    pauseSyncing();

    // Cleanly reset chats.db and messages.db (fresh install behavior) while keeping avatars.db/contacts.db cache
    {
        if (QSqlDatabase::contains("messages_db_conn")) {
            QSqlDatabase::database("messages_db_conn").close();
        }
        if (QSqlDatabase::contains("chats_db_conn")) {
            QSqlDatabase::database("chats_db_conn").close();
        }
    }
    QSqlDatabase::removeDatabase("messages_db_conn");
    QSqlDatabase::removeDatabase("chats_db_conn");

    QDir sharedDir("/accounts/1000/shared/misc/BerryBeep");
    if (sharedDir.exists()) {
        QStringList targets;
        targets << "chats.db" << "chats.db-shm" << "chats.db-wal"
                << "messages.db" << "messages.db-shm" << "messages.db-wal";
        foreach (const QString &file, targets) {
            if (sharedDir.exists(file)) {
                sharedDir.remove(file);
            }
        }
    }

    if (!initContext()) {
        qCritical() << "[DATABASE] Re-init failed!";
        return;
    }

    emit syncProgress("Fetching all chats from Beeper...", chatPercent);
    syncChats("", "PREPARE_QUEUE");
}

void Database::prepareMessageSyncQueue() {
    qDebug() << "[DATABASE] Central Message Queue is being prepared...";

    totalChat = m_syncChatQueue.size();
    qDebug() << "[DATABASE] Total chats added to sync queue:" << totalChat;

    // Karar Mekanizması
    if (m_syncChatQueue.isEmpty()) {
        qDebug() << "[DATABASE] No chats found to sync messages. Finishing...";
        finishDatabaseSync();
    } else {
        emit syncProgress(QString("Found %1 chats. Downloading messages...").arg(m_syncChatQueue.size()), chatPercent);
        m_testLoopCounter = 0;
        chatPercent = 0;

        // Mesaj indirme döngüsünü başlat
        processNextChatFromQueue();
    }
}

void Database::processNextChatFromQueue() {
    if (m_syncChatQueue.isEmpty()) {
        qDebug() << "[DATABASE] All messages for all chats have been downloaded.";
        finishDatabaseSync();
        return;
    }

    QVariantMap currentSyncNode = m_syncChatQueue.takeFirst().toMap();
    QString chatId = currentSyncNode["chatId"].toString();
    QString accId = currentSyncNode["accountId"].toString();
    m_testLoopCounter++;
    qDebug() << "[DATABASE] Syncing messages for chat:" << chatId << "-" << accId << "-" << m_testLoopCounter;

    fetchInitialMessages(chatId, "");
    fetchChatsDetails(chatId);
}

void Database::fetchInitialMessages(QString chatId, QString cursor) {
    QUrl url(m_url + QString("/v1/chats/%1/messages").arg(chatId));
    url.addQueryItem("limit", "50");

    if (!cursor.isEmpty() && cursor != "null") {
        url.addQueryItem("cursor", cursor);
    }

    QNetworkRequest request(url);
    request.setRawHeader("Authorization", "Bearer " + m_accessToken.toLatin1());

    m_initialSyncReply = m_netManager->get(request);
    m_initialSyncReply->setProperty("currentChatId", chatId);

    connect(m_initialSyncReply, SIGNAL(finished()), this, SLOT(onInitialMessagesFetched()));
}

void Database::onInitialMessagesFetched() {
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;

    QString chatId = reply->property("currentChatId").toString();
    int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    QByteArray responseData = reply->readAll();

    reply->deleteLater();
    if (reply == m_initialSyncReply) m_initialSyncReply = 0;

    if (httpStatus != 200) {
        qWarning() << "[DATABASE] Error fetching messages for" << chatId << "HTTP:" << httpStatus;
        processNextChatFromQueue();
        return;
    }

    bb::data::JsonDataAccess jda;
    QVariantMap root = jda.loadFromBuffer(responseData).toMap();
    QVariantList messages = root["items"].toList();

    if (!messages.isEmpty()) {
        // --- MERKEZİ DB BAĞLANTISINI KULLAN ---
        QSqlDatabase db = QSqlDatabase::database("messages_db_conn");
        if (db.isOpen()) {
            db.transaction();
            foreach (const QVariant &v, messages) {
                QVariantMap msg = v.toMap();

                QSqlQuery ins(db);
                ins.prepare("INSERT OR REPLACE INTO messages (id, chatID, accountID, senderID, senderName, "
                            "timestamp, sortKey, type, text, isSender, isUnread, attachments, "
                            "reactions, editedTimestamp, isDeleted, linkedMessageID, mentions, seen) "
                            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ? ,?, ?)");

                ins.addBindValue(msg["id"].toString());
                ins.addBindValue(chatId);
                ins.addBindValue(msg["accountID"].toString());
                ins.addBindValue(msg["senderID"].toString());
                ins.addBindValue(msg["senderName"].toString());
                ins.addBindValue(msg["timestamp"].toString()); // UTC olarak kalıyor
                ins.addBindValue(msg["sortKey"].toString());
                ins.addBindValue(msg["type"].toString());
                ins.addBindValue(msg["text"].toString());
                ins.addBindValue(msg["isSender"].toBool() ? 1 : 0);
                ins.addBindValue(msg["isUnread"].toBool() ? 1 : 0);

                // Ekleri JSON string olarak kaydet
                QString attachmentsJson = "";
                QVariantList atts = msg["attachments"].toList();
                if (!atts.isEmpty()) {
                    QByteArray buffer;
                    jda.saveToBuffer(atts, &buffer);
                    attachmentsJson = QString::fromUtf8(buffer);
                }
                ins.addBindValue(attachmentsJson);

                QString reactionsJson = "";
                QVariantList rawReactions = msg["reactions"].toList();
                if (!rawReactions.isEmpty()) {
                    QByteArray buffer;
                    jda.saveToBuffer(rawReactions, &buffer);
                    reactionsJson = QString::fromUtf8(buffer);
                }
                ins.addBindValue(reactionsJson);

                // Diğer standart değerler
                ins.addBindValue(msg["editedTimestamp"].toString());
                ins.addBindValue(msg["isDeleted"].toBool() ? 1 : 0);
                ins.addBindValue(msg["linkedMessageID"].toString());

                // --- 2. Mentions ---
                QString mentionsJson = "";
                QVariantList mentionsList = msg["mentions"].toList();
                if (!mentionsList.isEmpty()) {
                    QByteArray buffer;
                    jda.saveToBuffer(mentionsList, &buffer);
                    mentionsJson = QString::fromUtf8(buffer);
                }
                ins.addBindValue(mentionsJson);

                // --- 3. Seen (Sorun Yaşadığınız Kısım) ---
                QString seenJson = "";
                QVariantMap seenMap = msg["seen"].toMap();
                if (!seenMap.isEmpty()) {
                    QByteArray buffer;
                    jda.saveToBuffer(seenMap, &buffer);
                    seenJson = QString::fromUtf8(buffer);
                }
                ins.addBindValue(seenJson);

                ins.exec();
            }
            db.commit();

            m_totalMessagesDownloaded += messages.size();
            chatPercent = (100 * m_testLoopCounter) / (totalChat+1);
            emit syncProgress(QString("Downloaded %1 messages...").arg(m_totalMessagesDownloaded), chatPercent);
        }
    }

    bool hasMore = root["hasMore"].toBool();
    QString oldestCursor = root["oldestCursor"].toString();

    if (hasMore && !oldestCursor.isEmpty() && oldestCursor != "null") {
        fetchInitialMessages(chatId, oldestCursor);
    } else {
        processNextChatFromQueue();
    }
}

void Database::fetchChatsDetails(QString chatId) {
    QUrl url(QString(m_url+"/v1/chats/%1").arg(chatId));
    QNetworkRequest request(url);
    request.setRawHeader("Authorization", ("Bearer " + m_accessToken).toLatin1());

    m_chatsDetailsReply = m_netManager->get(request);
    m_chatsDetailsReply->setProperty("currentChatId", chatId);

    connect(m_chatsDetailsReply, SIGNAL(finished()), this, SLOT(onChatsDetailsFetched()));
}

void Database::onChatsDetailsFetched() {
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;

    QString chatId = reply->property("currentChatId").toString();
    int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    QByteArray responseData = reply->readAll();

    reply->deleteLater();
    if (reply == m_chatsDetailsReply) m_chatsDetailsReply = 0;

    if (httpStatus != 200) {
        qWarning() << "[DATABASE] Error fetching messages for" << chatId << "HTTP:" << httpStatus;
        processNextChatFromQueue();
        return;
    }

    bb::data::JsonDataAccess jda;
    QVariantMap rawChat = jda.loadFromBuffer(responseData).toMap();
    QSqlDatabase chatDb = QSqlDatabase::database("chats_db_conn");

    QSqlQuery upsertChat(chatDb);
            upsertChat.prepare("INSERT OR REPLACE INTO chats ("
                               "id, localChatID, accountID, network, title, description, imgURL, type, "
                               "isReadOnly, lastActivity, unreadCount, unreadMentionsCount, "
                               "lastReadMessageSortKey, draft, reminder, snooze, "
                               "isArchived, isMarkedUnread, isMuted, isPinned, isLowPriority, "
                               "messageExpirySeconds, participants_json, capabilities_json) "
                               "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");

    // --- VERİYİ SQLITE FORMATINA DÖNÜŞTÜR ---
    QVariantMap chat;
    chat["localChatID"]            = rawChat.value("localChatID", "").toString();
    chat["accountID"]              = rawChat.value("accountID", "").toString();
    chat["network"]                = rawChat.value("network", "").toString();
    chat["title"]                  = rawChat.value("title", "").toString();
    chat["description"]            = rawChat.value("description", "").toString();
    chat["imgURL"]                 = rawChat.value("imgURL");
    chat["type"]                   = rawChat.value("type", "").toString();
    chat["isReadOnly"]             = rawChat.value("isReadOnly", false).toBool() ? 1 : 0;
    chat["lastActivity"]           = rawChat.value("lastActivity", "").toString();
    chat["unreadCount"]            = rawChat.value("unreadCount", 0).toInt();
    chat["unreadMentionsCount"]    = rawChat.value("unreadMentionsCount", 0).toInt();
    chat["lastReadMessageSortKey"] = rawChat.value("lastReadMessageSortKey", "").toString();
    chat["draft"]                  = rawChat.value("draft").isNull() ? "" : rawChat.value("draft").toString();
    chat["reminder"]               = rawChat.value("reminder").isNull() ? "" : rawChat.value("reminder").toString();
    chat["snooze"]                 = rawChat.value("snooze").isNull() ? "" : rawChat.value("snooze").toString();

    // Boolean bayraklar
    chat["isArchived"]     = rawChat.value("isArchived", false).toBool() ? 1 : 0;
    chat["isMarkedUnread"] = rawChat.value("isMarkedUnread", false).toBool() ? 1 : 0;
    chat["isMuted"]        = rawChat.value("isMuted", false).toBool() ? 1 : 0;
    chat["isPinned"]       = rawChat.value("isPinned", false).toBool() ? 1 : 0;
    chat["isLowPriority"]  = rawChat.value("isLowPriority", false).toBool() ? 1 : 0;

    chat["messageExpirySeconds"] = rawChat.value("messageExpirySeconds").isNull() ? 0 : rawChat.value("messageExpirySeconds").toInt();

    // Participants objesini JSON string'e çevir
    QString participantsJsonStr = "";
    if (!rawChat.value("participants").isNull()) {
        jda.saveToBuffer(rawChat.value("participants"), &participantsJsonStr);
    }
    chat["participants_json"] = participantsJsonStr;

    // Capabilities objesini JSON string'e çevir
    QString capabilitiesJsonStr = "";
    if (!rawChat.value("capabilities").isNull()) {
        jda.saveToBuffer(rawChat.value("capabilities"), &capabilitiesJsonStr);
    }
    chat["capabilities_json"] = capabilitiesJsonStr;

    // --- UPSERT BIND İŞLEMLERİ ---
    upsertChat.bindValue(0, chatId);
    upsertChat.bindValue(1, chat["localChatID"].toString());
    upsertChat.bindValue(2, chat["accountID"].toString());
    upsertChat.bindValue(3, chat["network"].toString());
    upsertChat.bindValue(4, chat["title"].toString());
    upsertChat.bindValue(5, chat["description"].toString());
    upsertChat.bindValue(6, chat["imgURL"]);
    upsertChat.bindValue(7, chat["type"].toString());
    upsertChat.bindValue(8, chat["isReadOnly"].toInt());
    upsertChat.bindValue(9, chat["lastActivity"].toString());
    upsertChat.bindValue(10, chat["unreadCount"].toInt());
    upsertChat.bindValue(11, chat["unreadMentionsCount"].toInt());
    upsertChat.bindValue(12, chat["lastReadMessageSortKey"].toString());
    upsertChat.bindValue(13, chat["draft"].toString());
    upsertChat.bindValue(14, chat["reminder"].toString());
    upsertChat.bindValue(15, chat["snooze"].toString());
    upsertChat.bindValue(16, chat["isArchived"].toInt());
    upsertChat.bindValue(17, chat["isMarkedUnread"].toInt());
    upsertChat.bindValue(18, chat["isMuted"].toInt());
    upsertChat.bindValue(19, chat["isPinned"].toInt());
    upsertChat.bindValue(20, chat["isLowPriority"].toInt());
    upsertChat.bindValue(21, chat["messageExpirySeconds"].toInt());
    upsertChat.bindValue(22, chat["participants_json"].toString());
    upsertChat.bindValue(23, chat["capabilities_json"].toString());

    if (!upsertChat.exec()) {
        qWarning() << "[SERVICE] Chat DB yazma hatası:" << upsertChat.lastError().text();
    }

    chatDb.commit();
}

void Database::finishDatabaseSync() {
    emit syncProgress("Finalizing database...", chatPercent);

    // 1. Servis senkronizasyonunu tekrar başlat
    resumeSyncing();

    // 2. İlk kurulumun bittiğini kaydet
    m_settings.setValue("initRun", true);
    m_settings.sync();
    m_initRun = true;

    bb::system::InvokeRequest request;
    request.setTarget("com.example.BerryBeepUIService");
    request.setAction("com.example.BerryBeepUIService.INIT_UPDATE");
    m_invokeManager->invoke(request);

    // 3. UI tarafına her şeyin hazır olduğunu bildir
    emit syncProgress("Complete! Total: " + QString::number(m_totalMessagesDownloaded), chatPercent);
    emit dataRefreshRequested();
    emit syncComplete();

    qDebug() << "[DATABASE] Initial Sync Finished. Total messages:" << m_totalMessagesDownloaded;

    // Not: db.close() yapmıyoruz, çünkü uygulama açık kaldıkça mesaj listesi için
    // bu bağlantılar kullanılmaya devam edecek.
}

/*void Database::saveMessagesToDb(const QVariantList &messages) {
    if (messages.isEmpty()) return;

    // 1. ADIM: initContext ile oluşturulan kalıcı bağlantıyı al
    // Artık her seferinde addDatabase/removeDatabase ile uğraşmıyoruz.
    QSqlDatabase db = QSqlDatabase::database("messages_db_conn");

    if (!db.isOpen()) {
        qWarning() << "[DATABASE] messages_db_conn is not open, trying to recover...";
        if (!db.open()) return;
    }

    // 2. ADIM: Transaction Başlat (Performans için KRİTİK)
    // SQLite'ta 50-100 kaydı transaction olmadan atmak, diski 50-100 kez kilitleyip açar.
    db.transaction();

    bb::data::JsonDataAccess jda;
    QSqlQuery ins(db); // Sorgu nesnesini döngü dışında bir kez oluşturmak daha verimlidir.

    ins.prepare("INSERT OR REPLACE INTO messages ("
                "id, chatID, accountID, senderID, senderName, "
                "timestamp, sortKey, type, text, isSender, isUnread, attachments) "
                "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");

    foreach (const QVariant &v, messages) {
        QVariantMap msg = v.toMap();

        ins.addBindValue(msg["id"].toString());
        ins.addBindValue(msg["chatID"].toString());
        ins.addBindValue(msg["accountID"].toString());
        ins.addBindValue(msg["senderID"].toString());
        ins.addBindValue(msg["senderName"].toString());
        ins.addBindValue(msg["timestamp"].toString());
        ins.addBindValue(msg["sortKey"].toString()); // Sayısal değer olarak saklamak sıralama için iyidir
        ins.addBindValue(msg["type"].toString());
        ins.addBindValue(msg["text"].toString());
        ins.addBindValue(msg["isSender"].toBool() ? 1 : 0);
        ins.addBindValue(msg["isUnread"].toBool() ? 1 : 0);

        // Attachment İşleme
        QString attachmentsJson = "";
        QVariantList atts = msg["attachments"].toList();
        if (!atts.isEmpty()) {
            QByteArray buffer;
            jda.saveToBuffer(atts, &buffer);
            attachmentsJson = QString::fromUtf8(buffer);
        }
        ins.addBindValue(attachmentsJson);

        if (!ins.exec()) {
            qWarning() << "[DATABASE] Insert Error:" << ins.lastError().text();
        }
    }

    // 3. ADIM: Tek seferde diske yaz
    if (db.commit()) {
        // qDebug() << "[DATABASE] Batch save successful:" << messages.size() << "messages.";
    } else {
        qCritical() << "[DATABASE] Transaction commit failed!";
        db.rollback();
    }

    // db.close() YAPMIYORUZ. Bağlantı messages_db_conn adıyla havuzda kalmaya devam ediyor.
}*/

bool Database::removeDirectoryRecursively(const QDir &dir) {
    bool result = true;
    if (dir.exists()) {
        QFileInfoList list = dir.entryInfoList(QDir::NoDotAndDotDot | QDir::System | QDir::Hidden | QDir::AllDirs | QDir::Files, QDir::DirsFirst);
        foreach (QFileInfo info, list) {
            if (info.isDir()) {
                result = removeDirectoryRecursively(QDir(info.absoluteFilePath()));
            } else {
                result = QFile::remove(info.absoluteFilePath());
            }
            if (!result) return false;
        }
        result = dir.rmdir(dir.absolutePath());
    }
    return result;
}

// Helper: Format timestamp for display (show time if today, date if older)
QString Database::formatTimeForDisplay(const QString &timestamp) {
    if (timestamp.isEmpty()) return "";

    // 1. Parse ve UTC Belirleme (Tek adımda)
    QDateTime dt = QDateTime::fromString(timestamp, Qt::ISODate);
    if (!dt.isValid()) return timestamp;

    dt.setTimeSpec(Qt::UTC); // Gelen ham verinin UTC olduğunu işaretle
    QDateTime localDt = dt.toLocalTime(); // Cihazın yerel saatine tek seferde dönüştür

    // 2. Tarih Nesnelerini Hazırla
    QDate itemDate = localDt.date();
    QDate today = QDate::currentDate();

    // 3. Mantık Karşılaştırmaları
    // Bugün ise: HH:mm
    if (itemDate == today) {
        return localDt.time().toString("HH:mm");
    }

    // Dün ise: "Yesterday"
    if (itemDate == today.addDays(-1)) {
        return "Yesterday";
    }

    // Daha eski ise: Kullanıcının yerel formatı (Örn: 07.05.2026)
    return itemDate.toString(Qt::DefaultLocaleShortDate);
}

// Helper: Extract first letter from name for avatar
QString Database::getInitial(const QString &name) {
    if (name.isEmpty()) return "?";
    return name.left(1).toUpper();
}


// --- SOHBETİ OKUNDU İŞARETLEME ---
QVariantMap Database::getChatInfoForCard(const QString &accountID, const QString &chatID) {
    QVariantMap info;
    info["accountID"] = accountID;
    info["chatID"] = chatID;
    info["chatTitle"] = chatID;
    info["chatType"] = "single";
    info["isReadOnly"] = false;
    info["unreadCount"] = 0;
    info["avatarUrl"] = "";
    info["avatarInitial"] = "?";

    QSqlDatabase db = QSqlDatabase::database("chats_db_conn");
    if (!db.isOpen() || chatID.isEmpty()) return info;

    QSqlQuery q(db);
    q.prepare("SELECT title, type, isReadOnly, unreadCount, imgURL FROM chats WHERE id = ?");
    q.addBindValue(chatID);
    if (q.exec() && q.next()) {
        QString title = q.value(0).toString();
        QString type = q.value(1).toString();
        bool readOnly = q.value(2).toBool();
        int unread = q.value(3).toInt();

        if (!title.isEmpty()) {
            info["chatTitle"] = title;
            info["avatarInitial"] = title.trimmed().left(1).toUpper();
        }
        if (!type.isEmpty()) info["chatType"] = type;
        info["isReadOnly"] = readOnly;
        info["unreadCount"] = unread;

        // Check local cached avatar file
        QString safeId = QString::fromLatin1(chatID.toUtf8().toHex());
        QString localPath = "/accounts/1000/shared/misc/BerryBeep/avatars/" + safeId + ".jpg";
        if (QFile::exists(localPath)) {
            info["avatarUrl"] = "file://" + localPath;
        }
    }
    return info;
}

void Database::markChatAsRead(const QString &accountID, const QString &chatID) {
    if (chatID.trimmed().isEmpty()) return;

    qDebug() << "[DATABASE] markChatAsRead called for" << accountID << "chat" << chatID;

    // 1. Matrix read receipt for latest message in this room
    if (m_invokeManager) {
        QVariantMap hubPayload;
        hubPayload["accountID"] = accountID;
        hubPayload["chatID"] = chatID;
        bb::data::JsonDataAccess jdaHub;
        QByteArray hubBuf;
        jdaHub.saveToBuffer(hubPayload, &hubBuf);
        bb::system::InvokeRequest hubReadReq;
        hubReadReq.setTarget("com.example.BerryBeepUIService");
        hubReadReq.setAction("com.example.BerryBeepUIService.HUB_MARK_READ");
        hubReadReq.setData(hubBuf);
        m_invokeManager->invoke(hubReadReq);
    }
    if (m_matrixSync) {
        QSqlDatabase mdbRead = QSqlDatabase::database("messages_db_conn");
        if (mdbRead.isOpen()) {
            QSqlQuery lq(mdbRead);
            lq.prepare("SELECT id FROM messages WHERE chatID = ? ORDER BY sortKey DESC LIMIT 1");
            lq.addBindValue(chatID);
            if (lq.exec() && lq.next()) {
                m_matrixSync->setCredentials(m_url, m_accessToken, m_beeperAuth->userId());
                m_matrixSync->markRoomRead(chatID, lq.value(0).toString());
            }
        }
    }

    // 2. YEREL VERİTABANI GÜNCELLEMELERİ
    bool changed = false;

    QSqlDatabase db = QSqlDatabase::database("chats_db_conn");
    if (db.isOpen()) {
        QSqlQuery query(db);
        query.prepare("UPDATE chats SET unreadCount = 0 WHERE id = ? AND unreadCount > 0");
        query.addBindValue(chatID);

        if (query.exec() && query.numRowsAffected() > 0) {
            qDebug() << "[DATABASE] Local unreadCount reset to 0 for chat:" << chatID;
            changed = true;
        }
    }

    QSqlDatabase mdb = QSqlDatabase::database("messages_db_conn");
    if (mdb.isOpen()) {
        QSqlQuery mQuery(mdb);
        mQuery.prepare("UPDATE messages SET isUnread = 0 WHERE chatID = ? AND isUnread = 1");
        mQuery.addBindValue(chatID);
        if (mQuery.exec() && mQuery.numRowsAffected() > 0) {
            changed = true;
        }
    }

    if (changed) {
        emit dataRefreshRequested();

        QFile refreshFile("/accounts/1000/shared/misc/BerryBeep/ui_refresh_trigger.txt");
        if (refreshFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            refreshFile.write(QByteArray::number(QDateTime::currentMSecsSinceEpoch()));
            refreshFile.close();
        }

        emit chatsUpdated(accountID);
    }
}

// --- SOHBETİ OKUNMADI İŞARETLEME ---
void Database::markChatAsUnread(const QString &accountID, const QString &chatID) {
    if (chatID.trimmed().isEmpty()) return;

    qDebug() << "[DATABASE] markChatAsUnread called for" << accountID << "chat" << chatID;

    // 1. REST İSTEĞİ (Doğrudan Database NWM üzerinden)
    QUrl url(m_url + "/v1/chats/" + chatID + "/unread");
    QNetworkRequest request(url);
    request.setRawHeader("Authorization", "Bearer " + m_accessToken.toLatin1());
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    QNetworkReply* reply = m_netManager->post(request, "{}");
    if (reply) {
        connect(reply, SIGNAL(finished()), this, SLOT(onChatMarkedUnread()));
    }

    // 2. YEREL VERİTABANI GÜNCELLEMELERİ
    bool changed = false;

    QSqlDatabase db = QSqlDatabase::database("chats_db_conn");
    if (db.isOpen()) {
        QSqlQuery query(db);
        query.prepare("UPDATE chats SET unreadCount = 1 WHERE id = ?");
        query.addBindValue(chatID);

        if (query.exec() && query.numRowsAffected() > 0) {
            qDebug() << "[DATABASE] Local unreadCount reset to 1 for chat:" << chatID;
            changed = true;
        }
    }

    QSqlDatabase mdb = QSqlDatabase::database("messages_db_conn");
    if (mdb.isOpen()) {
        QSqlQuery mQuery(mdb);
        mQuery.prepare("UPDATE messages SET isUnread = 1 WHERE chatID = ? AND isUnread = 0");
        mQuery.addBindValue(chatID);
        if (mQuery.exec() && mQuery.numRowsAffected() > 0) {
            changed = true;
        }
    }

    if (changed) {
        emit dataRefreshRequested();

        QFile refreshFile("/accounts/1000/shared/misc/BerryBeep/ui_refresh_trigger.txt");
        if (refreshFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            refreshFile.write(QByteArray::number(QDateTime::currentMSecsSinceEpoch()));
            refreshFile.close();
        }

        emit chatsUpdated(accountID);
    }
}

// --- REST YANIT SLOTLARI ---
void Database::onChatMarkedRead() {
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;

    int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

    if (reply->error() == QNetworkReply::NoError) {
        qDebug() << "[DATABASE] Chat marked as read successfully! Status:" << httpStatus;
        emit chatMarkedReadSuccessfully();
    } else {
        qWarning() << "[DATABASE ERROR] Failed to mark chat as read.";
        qWarning() << "  HTTP Status:" << httpStatus;
        qWarning() << "  Error String:" << reply->errorString();

        QByteArray errorBody = reply->readAll();
        if (!errorBody.isEmpty()) {
            qWarning() << "  Server Response:" << QString::fromUtf8(errorBody);
        }
    }

    reply->deleteLater();
}

void Database::onChatMarkedUnread() {
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;

    int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

    if (reply->error() == QNetworkReply::NoError) {
        qDebug() << "[DATABASE] Chat marked as unread successfully! Status:" << httpStatus;
        emit chatMarkedUnreadSuccessfully();
    } else {
        qWarning() << "[DATABASE ERROR] Failed to mark chat as unread.";
        qWarning() << "  HTTP Status:" << httpStatus;
        qWarning() << "  Error String:" << reply->errorString();

        QByteArray errorBody = reply->readAll();
        if (!errorBody.isEmpty()) {
            qWarning() << "  Server Response:" << QString::fromUtf8(errorBody);
        }
    }

    reply->deleteLater();
}

void Database::fetchOlderMessages(const QString &accountID, const QString &chatID) {
    if (!m_matrixSync || accountID.isEmpty() || chatID.isEmpty()) return;
    m_matrixSync->setCredentials(m_url, m_accessToken, m_beeperAuth->userId());
    m_matrixSync->fetchOlderMessages(chatID, accountID, 40);
}

bool Database::hasMoreServerMessages(const QString &chatID) {
    if (!m_matrixSync || chatID.isEmpty()) return false;
    return m_matrixSync->hasMoreRoomMessages(chatID);
}

QVariantList Database::getMessagesForChat(const QString &accountID, const QString &chatID, const QString &targetMsgId, int limit, int offset) {
    QVariantList messages;
    if (accountID.isEmpty() || chatID.isEmpty()) return messages;

    if (m_matrixSync && offset == 0) {
        m_matrixSync->setCredentials(m_url, m_accessToken, m_beeperAuth->userId());
        m_matrixSync->fetchRoomMessages(chatID, accountID, 50);
    }

    // 1. ADIM: Kalıcı bağlantıyı kullan
    QSqlDatabase db = QSqlDatabase::database("messages_db_conn");
    if (!db.isOpen()) {
        if (!db.open()) return messages;
    }

    // LoginID listesini okuma
    QStringList loginIDs = m_settings.value("login_ids").toStringList();

    // 2. ADIM: Sorguyu hazırla (Yeni sütunlar eklendi: linkedMessageID, mentions, seen)
    QSqlQuery query(db);

    if (!targetMsgId.isEmpty()) {
        query.prepare(
            "SELECT * FROM ("
            "  SELECT senderName, text, timestamp, type, isSender, isUnread, id, attachments, reactions, linkedMessageID, seen, editedTimestamp, isDeleted "
            "  FROM messages WHERE chatID = ? AND (type IS NULL OR type != 'REACTION') "
            "  AND timestamp > (SELECT timestamp FROM messages WHERE id = ?) "
            "  ORDER BY timestamp ASC LIMIT 48"
            ") UNION ALL "
            "SELECT senderName, text, timestamp, type, isSender, isUnread, id, attachments, reactions, linkedMessageID, seen, editedTimestamp, isDeleted "
            "FROM messages WHERE id = ? AND (type IS NULL OR type != 'REACTION') "
            "UNION ALL "
            "SELECT * FROM ("
            "  SELECT senderName, text, timestamp, type, isSender, isUnread, id, attachments, reactions, linkedMessageID, seen, editedTimestamp, isDeleted "
            "  FROM messages WHERE chatID = ? AND (type IS NULL OR type != 'REACTION') "
            "  AND timestamp < (SELECT timestamp FROM messages WHERE id = ?) "
            "  ORDER BY timestamp DESC LIMIT 48"
            ") ORDER BY timestamp DESC"
        );

        query.addBindValue(chatID);
        query.addBindValue(targetMsgId);
        query.addBindValue(targetMsgId);
        query.addBindValue(chatID);
        query.addBindValue(targetMsgId);
    } else {
        //QSqlQuery query(db);
        query.prepare("SELECT senderName, text, timestamp, type, isSender, isUnread, id, attachments, reactions, linkedMessageID, seen, editedTimestamp, isDeleted "
                      "FROM messages WHERE chatID = ? AND (type IS NULL OR type != 'REACTION') "
                      "ORDER BY timestamp DESC LIMIT ? OFFSET ?");

        query.addBindValue(chatID);
        query.addBindValue(limit);
        query.addBindValue(offset);
    }

    // Check room-level lastReadMessageSortKey (saved from m.receipt) so older read messages turn blue even after history fetch
    qint64 roomLastReadTs = 0;
    {
        QSqlDatabase cdb = QSqlDatabase::database("chats_db_conn");
        if (cdb.isOpen()) {
            // One-time reset of previously polluted lastReadMessageSortKey values (from bridge bots / rTs fallback)
            if (!m_settings.value("seen_bot_cleanup_v1", false).toBool()) {
                QSqlQuery clr(cdb);
                clr.exec("UPDATE chats SET lastReadMessageSortKey = ''");
                m_settings.setValue("seen_bot_cleanup_v1", true);
                m_settings.sync();
            }
            QSqlQuery rq(cdb);
            rq.prepare("SELECT lastReadMessageSortKey FROM chats WHERE id = ?");
            rq.addBindValue(chatID);
            if (rq.exec() && rq.next()) {
                roomLastReadTs = rq.value(0).toString().toLongLong();
            }
        }
    }

    if (query.exec()) {
        bb::data::JsonDataAccess jda;
        bool isOlderMessagesSeen = false;
        bool isOlderMessagesDelivered = false;

        while (query.next()) {
            QVariantMap message;
            QString msgId = query.value(6).toString();

            message["id"] = msgId;
            message["senderName"] = query.value(0).toString();
            //qDebug()<<"[Orjinal mesaj]:"<<query.value(1).toString();
            //qDebug()<<"[Formatli mesaj]:"<<formatMessageLinks(query.value(1).toString());
            QString msgText=formatMessageLinks(query.value(1).toString());
            message["text"] = msgText;
            QString msgType = query.value(3).toString();
            message["type"] = msgType;
            message["isSender"] = query.value(4).toBool();
            bool isSenderMain = query.value(4).toBool();
            message["isUnread"] = query.value(5).toBool();
            message["mxcUrl"] = "";
            message["localImagePath"] = "";

            // --- YENİ EKLENEN KISIM: linkedMessageID, mentions, seen ---
            QString linkedMessageID = query.value(9).toString();
            QString seenJson = query.value(10).toString();
            QString editedTimestamp = query.value(11).toString();
            bool isDeleted = query.value(12).toBool();

            // Reaksiyon İşleme (Soldan sağa yan yana, birden fazlaysa yanında adediyle: ❤️2 👍)
            QString reactionsJson = query.value(8).toString();
            QString formattedReactions = "";
            QString myReaction = "";
            QString selfMatrixId = m_beeperAuth ? m_beeperAuth->userId() : "";

            if (!reactionsJson.isEmpty()) {
                QVariant reactions = jda.loadFromBuffer(reactionsJson);
                message["reactions"] = reactions;

                QVariantList rList = reactions.toList();
                QStringList keyOrder;
                QMap<QString, int> keyCounts;
                QMap<QString, QString> displayGlyph;

                for (int i = 0; i < rList.size(); ++i) {
                    QVariantMap rMap = rList.at(i).toMap();
                    QString key = rMap.value("reactionKey").toString().trimmed();

                    if (!key.isEmpty()) {
                        // Strip Variation Selectors (U+FE0F / U+FE0E) and Fitzpatrick skin-tone modifiers
                        // (U+1F3FB-U+1F3FF -> UTF-16 surrogate 0xD83C + 0xDFFB..0xDFFF) which BB10's font renders as tofu boxes
                        QString cleanKey;
                        cleanKey.reserve(key.size());
                        for (int ci = 0; ci < key.size(); ++ci) {
                            ushort u = key.at(ci).unicode();
                            if (u == 0xFE0F || u == 0xFE0E) continue;
                            if (u == 0xD83C && ci + 1 < key.size()) {
                                ushort u2 = key.at(ci + 1).unicode();
                                if (u2 >= 0xDFFB && u2 <= 0xDFFF) {
                                    ++ci;
                                    continue;
                                }
                            }
                            cleanKey.append(key.at(ci));
                        }
                        if (cleanKey.isEmpty()) cleanKey = key;

                        if (!keyCounts.contains(cleanKey)) {
                            keyOrder.append(cleanKey);
                            displayGlyph[cleanKey] = cleanKey;
                        }
                        keyCounts[cleanKey] = keyCounts.value(cleanKey, 0) + 1;
                    }

                    QString participantID = rMap.value("participantID").toString();
                    if (!participantID.isEmpty() && (loginIDs.contains(participantID) || (!selfMatrixId.isEmpty() && participantID == selfMatrixId))) {
                        myReaction = key;
                    }
                }

                QStringList displayParts;
                for (int i = 0; i < keyOrder.size(); ++i) {
                    QString nk = keyOrder.at(i);
                    QString glyph = displayGlyph.value(nk, nk);
                    int cnt = keyCounts.value(nk, 1);
                    if (cnt > 1) {
                        displayParts.append(glyph + QString::number(cnt));
                    } else {
                        displayParts.append(glyph);
                    }
                }
                formattedReactions = displayParts.join("  ");
            } else {
                message["reactions"] = QVariantList();
            }

            message["reactionsText"] = formattedReactions;
            message["myReaction"] = myReaction;


            if(isDeleted){
                message["text"]=QString::fromUtf8("⊘ This message is deleted");
                message["type"]="TEXT";
                message["reactionsText"] ="";
            }

            // Seen & Delivered Parse Mantığı
            bool isSeen = false;
            bool isDelivered = false;

            if (!seenJson.isEmpty()) {
                QVariantMap seenMap = jda.loadFromBuffer(seenJson).toMap();
                if (seenMap.value("_delivered").toBool()) {
                    isDelivered = true;
                    isOlderMessagesDelivered = true;
                }
                QStringList seenKeys = seenMap.keys();
                for (int k = 0; k < seenKeys.size(); ++k) {
                    QString key = seenKeys.at(k);
                    QString keyLower = key.toLower();
                    if (key == "_delivered") continue;
                    if (keyLower.contains("bot:") || keyLower.startsWith("@beeper:") || keyLower.startsWith("@hungrysrv:")) continue;
                    if (!loginIDs.contains(key)) {
                        isSeen = true;
                        isDelivered = true;
                        isOlderMessagesSeen = true;
                        isOlderMessagesDelivered = true;
                        break;
                    }
                }
            }

            if (roomLastReadTs > 0) {
                QDateTime msgDt = QDateTime::fromString(query.value(2).toString(), Qt::ISODate);
                if (msgDt.isValid()) {
                    msgDt.setTimeSpec(Qt::UTC);
                    if (msgDt.toMSecsSinceEpoch() <= roomLastReadTs) {
                        isSeen = true;
                        isDelivered = true;
                        isOlderMessagesSeen = true;
                        isOlderMessagesDelivered = true;
                    }
                }
            }

            if (isOlderMessagesSeen) {
                isSeen = true;
                isDelivered = true;
            } else if (isOlderMessagesDelivered) {
                isDelivered = true;
            }

            message["isSeen"] = isSeen;
            message["isDelivered"] = isDelivered;

            // -----------------------------------------------------------

            // Zaman Formatlama (UTC -> Yerel)
            QDateTime localDt;
            QString timestampStr = query.value(2).toString();
            QDateTime dt = QDateTime::fromString(timestampStr, Qt::ISODate);
            if (dt.isValid()){
                dt.setTimeSpec(Qt::UTC);
                localDt = dt.toLocalTime();
                timestampStr = localDt.time().toString("HH:mm");
                QDate msgDate = localDt.date();
                QDate today = QDate::currentDate();
                int daysDiff = msgDate.daysTo(today);

                QString dateHeader;
                if (daysDiff == 0) {
                    dateHeader = tr("Today");
                } else if (daysDiff == 1) {
                    dateHeader = tr("Yesterday");
                } else if (daysDiff > 1 && daysDiff < 7) {
                    dateHeader = msgDate.toString("dddd");
                } else {
                    dateHeader = msgDate.toString(Qt::DefaultLocaleShortDate);
                }

                message["dateHeader"] = dateHeader;
            } else {
                timestampStr = "??:??";
                message["dateHeader"] = "Unknown";
            }

            if(!editedTimestamp.isEmpty()){
                timestampStr="Edited "+timestampStr;
            }

            if (msgType == "STICKER") {
                QString curTxt = message["text"].toString().trimmed();
                if (curTxt == "[Sticker]" || curTxt.endsWith(".webp", Qt::CaseInsensitive) || curTxt == "sticker") {
                    message["text"] = "";
                }
            } else if (msgType == "IMAGE" || msgType == "VIDEO" || msgType == "AUDIO" || msgType == "VOICE") {
                QString rawCheck = query.value(1).toString().trimmed();
                QString rawLow = rawCheck.toLower();
                bool isBareName = rawLow.isEmpty()
                    || rawLow == "voice_message.ogg" || rawLow == "voice message.ogg"
                    || rawLow == "audio.ogg" || rawLow == "audio.m4a"
                    || rawLow == "image.jpg" || rawLow == "image.jpeg" || rawLow == "image.png"
                    || rawLow == "video.mp4";
                if (!isBareName && !rawLow.contains(' ') && !rawLow.contains('\n')) {
                    static const char *mExts[] = {
                        ".jpg", ".jpeg", ".png", ".gif", ".webp", ".heic", ".bmp",
                        ".mp4", ".mov", ".webm", ".mkv", ".3gp", ".avi",
                        ".ogg", ".oga", ".opus", ".wav", ".m4a", ".mp3", ".aac", ".amr"
                    };
                    for (int ei = 0; ei < (int)(sizeof(mExts) / sizeof(mExts[0])); ++ei) {
                        if (rawLow.endsWith(QLatin1String(mExts[ei]))) {
                            isBareName = true;
                            break;
                        }
                    }
                }
                if (isBareName) {
                    message["text"] = "";
                }
            }
            message["timestamp"] = timestampStr;

            // Ek (Attachment) İşleme
            QString attachmentsJson = query.value(7).toString();
            QVariantList parsedAttachments;
            if (!attachmentsJson.isEmpty()) {
                parsedAttachments = jda.loadFromBuffer(attachmentsJson).toList();
            }

            // Konum (LOCATION) tespiti (Matrix m.location veya harita linki)
            double locLat = 0.0, locLon = 0.0;
            QString locLabel;
            QString rawMsgText = query.value(1).toString();
            if (msgType == "LOCATION" || (msgType == "TEXT" && extractLocationCoords(rawMsgText, parsedAttachments, locLat, locLon, locLabel))) {
                if (msgType == "LOCATION") {
                    extractLocationCoords(rawMsgText, parsedAttachments, locLat, locLon, locLabel);
                }
                if (locLat != 0.0 || locLon != 0.0) {
                    msgType = "LOCATION";
                    message["type"] = "LOCATION";
                    message["locLat"] = locLat;
                    message["locLon"] = locLon;
                    message["locationLabel"] = locLabel.isEmpty()
                        ? QString("%1, %2").arg(QString::number(locLat, 'f', 5)).arg(QString::number(locLon, 'f', 5))
                        : locLabel;
                    QString mapPath = locationTileFilePath(locLat, locLon);
                    if (QFile::exists(mapPath)) {
                        message["localImagePath"] = "file://" + mapPath;
                    }
                    // Saf harita URL'si ise balon altında ham link metnini gizle
                    QString trimmedRaw = rawMsgText.trimmed();
                    if (trimmedRaw.startsWith("http://") || trimmedRaw.startsWith("https://") || trimmedRaw.startsWith("geo:") || trimmedRaw.startsWith("Location:")) {
                        message["text"] = "";
                    }
                }
            }

            // Link Preview tespiti (TEXT mesajlarında URL veya com.beeper.linkpreviews)
            bool isLinkPreviewAttachment = (!parsedAttachments.isEmpty() && parsedAttachments.first().toMap().value("type").toString() == "link_preview");
            if (msgType == "TEXT") {
                QVariantMap lpAtt;
                if (isLinkPreviewAttachment) {
                    lpAtt = parsedAttachments.first().toMap();
                }
                QString linkUrl = lpAtt.value("url").toString();
                if (linkUrl.isEmpty()) {
                    linkUrl = extractFirstUrl(rawMsgText);
                }
                if (!linkUrl.isEmpty()) {
                    QUrl qurl(linkUrl);
                    QString domain = qurl.host();
                    if (domain.startsWith("www.")) domain = domain.mid(4);

                    QVariantMap cachedLp = loadCachedLinkPreview(linkUrl);
                    QString lpTitle = !lpAtt.value("title").toString().isEmpty() ? lpAtt.value("title").toString() : cachedLp.value("title").toString();
                    QString lpDesc  = !lpAtt.value("description").toString().isEmpty() ? lpAtt.value("description").toString() : cachedLp.value("description").toString();
                    QString lpSite  = !lpAtt.value("siteName").toString().isEmpty() ? lpAtt.value("siteName").toString() : cachedLp.value("siteName", domain).toString();
                    QString lpImg   = cachedLp.value("localImage").toString();
                    QString lpImgUrl = !lpAtt.value("imageUrl").toString().isEmpty() ? lpAtt.value("imageUrl").toString() : cachedLp.value("imageUrl").toString();

                    if (cachedLp.isEmpty() && !lpTitle.isEmpty()) {
                        QVariantMap toCache;
                        toCache["url"] = linkUrl;
                        toCache["title"] = lpTitle;
                        toCache["description"] = lpDesc;
                        toCache["siteName"] = lpSite;
                        toCache["domain"] = domain;
                        toCache["imageUrl"] = lpImgUrl;
                        saveCachedLinkPreview(linkUrl, toCache);
                    }

                    bool isTweetUrl = !extractTweetPath(linkUrl).isEmpty();
                    bool needsTweetUpgrade = isTweetUrl && (cachedLp.value("source").toString() != "fxtwitter" || cachedLp.value("lpVersion").toInt() < 2);
                    if (needsTweetUpgrade) {
                        lpImg = "";
                    }

                    message["hasLinkPreview"]   = true;
                    message["linkUrl"]          = linkUrl;
                    message["linkDomain"]       = domain;
                    message["linkTitle"]        = lpTitle;
                    message["linkDescription"]  = lpDesc;
                    message["linkSiteName"]     = lpSite;
                    message["linkPreviewImage"] = lpImg;
                    message["linkImageUrl"]     = lpImgUrl;
                    message["linkNeedsUpgrade"] = needsTweetUpgrade;

                    // Mesaj yalnızca o linkten ibaretse WhatsApp'taki gibi ham URL metnini gizle
                    QString trimmedRaw = rawMsgText.trimmed();
                    if (trimmedRaw.compare(linkUrl, Qt::CaseInsensitive) == 0 ||
                        trimmedRaw.compare(linkUrl + "/", Qt::CaseInsensitive) == 0) {
                        message["text"] = "";
                    }
                }
            }

            if (!parsedAttachments.isEmpty() && msgType != "LOCATION" && !isLinkPreviewAttachment) {
                QVariantList attachments = parsedAttachments;
                if (!attachments.isEmpty()) {
                    QVariantMap firstAttachment = attachments.first().toMap();

                    QString fileName = firstAttachment["fileName"].toString();
                    if (msgType == "FILE" && !fileName.isEmpty()) {
                        QString trimmedRaw = rawMsgText.trimmed();
                        if (trimmedRaw.compare(fileName.trimmed(), Qt::CaseInsensitive) == 0) {
                            message["text"] = "";
                        }
                    }
                    QString mimeType = firstAttachment["mimeType"].toString().toLower();
                    QString attachmentID = firstAttachment["id"].toString();
                    bool isVoiceNote = firstAttachment["isVoiceNote"].toBool();
                    qint64 fileSize = firstAttachment["fileSize"].toLongLong();
                    // Boyutu okunabilir formata dönüştürme (KB veya MB)
                    QString fileSizeStr = "";

                    double bytes = static_cast<double>(fileSize);

                    if (bytes < 1024.0) {
                        fileSizeStr = QString::number(bytes, 'f', 0) + " Bytes";
                    } else if (bytes < (1024.0 * 1024.0)) {
                        fileSizeStr = QString::number(bytes / 1024.0, 'f', 0) + " KB";
                    } else if (bytes < (1024.0 * 1024.0 * 1024.0)) {
                        fileSizeStr = QString::number(bytes / (1024.0 * 1024.0), 'f', 1) + " MB";
                    } else {
                        fileSizeStr = QString::number(bytes / (1024.0 * 1024.0 * 1024.0), 'f', 2) + " GB";
                    }

                    QVariantMap sizeMap;
                    if (firstAttachment.contains("size") && firstAttachment["size"].type() == QVariant::Map) {
                        sizeMap = firstAttachment["size"].toMap();
                    }
                    if (!sizeMap.isEmpty()) {
                        message["size"] = sizeMap;
                    }

                    QString typeUpper = mimeType.toUpper();
                    QString subDir = "files";

                    // Sadece klasörleri belirliyoruz
                    if (msgType == "STICKER") {
                        subDir = "stickers";
                    } else if (typeUpper.contains("VIDEO")) {
                        subDir = "videos";
                    } else if (typeUpper.contains("AUDIO") || typeUpper.contains("VOICE") || isVoiceNote) {
                        subDir = "audio";
                    } else if (typeUpper.contains("IMAGE")) {
                        subDir = "images";
                    }

                    // 1. ÖNCELİK: Gelen gerçek dosya adını kullan
                    QString finalFileName = fileName;

                    // 2. GÜVENLİK AĞI (Fallback): Eğer dosya adı boş geldiyse (örn: anlık ses kaydı) msgId ile isim uydur
                    // 1. Dosya adını temizle ve küçük harfe çevir
                    QString cleanFileName = finalFileName.trimmed();
                    QString lowerFileName = cleanFileName.toLower();

                    // 2. Jenerik/varsayılan sunucu isimlerini tespit et
                    bool isGenericName = lowerFileName.isEmpty()
                        || lowerFileName == "image.jpg"
                        || lowerFileName == "image.jpeg"
                        || lowerFileName == "image.png"
                        || lowerFileName == "image.webp"
                        || lowerFileName == "sticker"
                        || lowerFileName == "[sticker]"
                        || lowerFileName == "sticker.webp"
                        || lowerFileName == "sticker.png"
                        || lowerFileName == "video.mp4"
                        || lowerFileName == "voice message.ogg"
                        || lowerFileName == "voice_message.ogg"
                        || lowerFileName == "audio.ogg"
                        || lowerFileName == "audio.m4a"
                        || lowerFileName == "file"
                        || lowerFileName == "attachment"
                        || msgType == "STICKER";

                    // 3. Dosya uzantısını al (Varsa mevcut uzantıyı koru, yoksa subDir/MIME'dan türet)
                    QString ext0 = QFileInfo(cleanFileName).suffix().toLower();

                    // BB10 native ImageView WebP desteklemediği için WebP dosyaları indirilirken PNG'ye çevrilir
                    if (ext0 == "webp" || typeUpper.contains("WEBP")) {
                        ext0 = "png";
                        isGenericName = true;
                    }
                    // BB10 yerel medya oynatıcısı Ogg Opus (WhatsApp/Telegram sesli mesajları) desteklemediği için WAV'a çevrilir
                    if (subDir == "audio" && (ext0 == "ogg" || ext0 == "oga" || ext0 == "opus" || typeUpper.contains("OGG") || typeUpper.contains("OPUS") || isVoiceNote)) {
                        ext0 = "wav";
                        isGenericName = true;
                    }

                    if (ext0.isEmpty()) {
                        if (subDir == "stickers") {
                            ext0 = "png";
                        } else if (subDir == "videos") {
                            ext0 = "mp4";
                        } else if (subDir == "audio") {
                            ext0 = "wav";
                        } else if (subDir == "images") {
                            ext0 = typeUpper.contains("PNG") ? "png" : "jpg";
                        } else {
                            ext0 = "bin";
                        }
                    }


                    // 4. Nihai Dosya Adını Oluştur
                    if (isGenericName) {
                        // Jenerik veya boş isimlerde çakışmayı önlemek için benzersiz msgId kullanıyoruz (Matrix $ ve : karakterlerini temizle)
                        QString safeMsgId = msgId;
                        safeMsgId.remove('$');
                        int colonIdx = safeMsgId.indexOf(':');
                        if (colonIdx > 0) safeMsgId = safeMsgId.left(colonIdx);
                        safeMsgId.replace(QRegExp("[^A-Za-z0-9_-]"), "_");
                        finalFileName = msgType + localDt.toString("_yyMMdd_") + safeMsgId + "." + ext0;
                    } //else {
                        // Özel bir dosya adı geldiyse (örneğin "fatura_2026.pdf"), yine de çakışmayı engellemek için msgId ekliyoruz
                        //finalFileName = msgId + "_" + cleanFileName;
                    //}



                    // Uzantıyı dinamik olarak nihai dosya adından (finalFileName) çıkart
                    QString ext = "";
                    int lastDot = finalFileName.lastIndexOf(".");
                    if (lastDot != -1) {
                        ext = finalFileName.mid(lastDot);
                    }

                    // Mesaj objesini güncelle
                    message["attachments"] = attachments;
                    message["fileName"]    = finalFileName;
                    message["extension"]   = ext;
                    message["mxcUrl"]      = attachmentID;
                    message["fileSize"]    = fileSize;
                    message["fileSizeStr"] = fileSizeStr;

                    // Dosya yolunu yeni mantığa göre birleştir ve kontrol et
                    QString localPath = "/accounts/1000/shared/misc/BerryBeep/" + subDir + "/" + finalFileName;

                    if (QFile::exists(localPath)) {
                        message["localImagePath"] = "file://" + localPath;
                        if (msgType == "IMAGE") {
                            message["thumbImagePath"] = "file://" + ensureImageThumbnail(localPath, msgId);
                        } else {
                            message["thumbImagePath"] = "";
                        }
                        message["isDownloading"] = false;
                    } else {
                        message["thumbImagePath"] = "";
                        message["isDownloading"] = isAttachmentQueuedOrDownloading(msgId);
                    }
                }
            }

            message["linkedMessageID"] = linkedMessageID;

            bool hasMention = !linkedMessageID.isEmpty();
            message["hasMention"] = hasMention;


            QString mentionSenderName = "";
            QString mentionPreview = "";
            QString mentionImgLocalUrl = "";
            double mentionImgRatio = 1.0;
            bool isMentionImg = false;

            if (hasMention) {
                // Bağlantı hatası olmaması için (db) eklendi
                QSqlQuery linkedQuery(db);
                linkedQuery.prepare("SELECT senderName, text, type, isSender, attachments, timestamp FROM messages WHERE id = :id");
                linkedQuery.bindValue(":id", linkedMessageID);

                if (linkedQuery.exec() && linkedQuery.next()) {
                    mentionSenderName = linkedQuery.value(0).toString();
                    QString linkedType = linkedQuery.value(2).toString().toUpper();
                    bool isSender = linkedQuery.value(3).toBool();
                    if(isSender){
                        mentionSenderName="You";
                    }
                    mentionPreview = linkedQuery.value(1).toString();
                    mentionPreview = formatMessageLinks(mentionPreview);

                    //Get mention message fileName
                    QString menFileName ="";
                    QString menAttachJson = linkedQuery.value(4).toString();
                    QVariantMap sizeMap;
                    QString menMimeType;
                    if (!menAttachJson.isEmpty()) {
                        QVariantList attachments = jda.loadFromBuffer(menAttachJson).toList();
                        if (!attachments.isEmpty()) {
                            QVariantMap firstAttachment = attachments.first().toMap();
                            menFileName = firstAttachment["fileName"].toString();
                            sizeMap = firstAttachment["size"].toMap();
                            menMimeType = firstAttachment["mimeType"].toString().toLower();
                        }
                    }

                    QDateTime localDtMen;
                    QString timestampStrMen = linkedQuery.value(5).toString();
                    QDateTime dtMen = QDateTime::fromString(timestampStrMen, Qt::ISODate);
                    if (dtMen.isValid()){
                        dtMen.setTimeSpec(Qt::UTC);
                        localDtMen = dtMen.toLocalTime();
                    }

                    // Mention Attachment kontrolü
                    QString safeLinkedId = sanitizeMsgIdForFile(linkedMessageID);
                    QVariantList menAttachments;
                    if (!menAttachJson.isEmpty()) {
                        menAttachments = jda.loadFromBuffer(menAttachJson).toList();
                    }
                    double menLat = 0.0, menLon = 0.0;
                    QString menLocLabel;
                    bool isLinkedLoc = (linkedType.contains("LOCATION") || (linkedType == "TEXT" && extractLocationCoords(linkedQuery.value(1).toString(), menAttachments, menLat, menLon, menLocLabel)));

                    if (linkedType == "IMAGE") {
                        isMentionImg = true;
                        mentionImgLocalUrl = "/accounts/1000/shared/misc/BerryBeep/images/" + menFileName;
                        if (!QFile::exists(mentionImgLocalUrl)) {
                            mentionImgLocalUrl = "/accounts/1000/shared/misc/BerryBeep/images/IMAGE" + localDtMen.toString("_yyMMdd_") + safeLinkedId + "." + (menMimeType.contains("png") ? "png" : "jpg");
                        }
                        if (QFile::exists(mentionImgLocalUrl)) {
                            mentionImgLocalUrl = "file://" + ensureImageThumbnail(mentionImgLocalUrl, linkedMessageID);
                        } else {
                            mentionImgLocalUrl = "asset:///images/ic_view_image.png";
                        }
                        if (!sizeMap.isEmpty() && sizeMap["width"].toDouble() > 0) {
                            mentionImgRatio = sizeMap["height"].toDouble() / sizeMap["width"].toDouble();
                        }
                    } else if (linkedType == "STICKER") {
                        isMentionImg = true;
                        mentionImgRatio = 1.0;
                        mentionPreview = "Sticker";
                        mentionImgLocalUrl = "/accounts/1000/shared/misc/BerryBeep/stickers/STICKER" + localDtMen.toString("_yyMMdd_") + safeLinkedId + ".png";
                        if (!QFile::exists(mentionImgLocalUrl) && !menFileName.isEmpty()) {
                            mentionImgLocalUrl = "/accounts/1000/shared/misc/BerryBeep/stickers/" + menFileName;
                        }
                        if (QFile::exists(mentionImgLocalUrl)) {
                            mentionImgLocalUrl = "file://" + mentionImgLocalUrl;
                        } else {
                            mentionImgLocalUrl = "asset:///images/ic_view_image.png";
                        }
                    } else if (isLinkedLoc) {
                        if (linkedType.contains("LOCATION")) {
                            extractLocationCoords(linkedQuery.value(1).toString(), menAttachments, menLat, menLon, menLocLabel);
                        }
                        isMentionImg = true;
                        mentionImgRatio = 1.0;
                        mentionPreview = menLocLabel.isEmpty() ? QString::fromUtf8("📍 Location") : (QString::fromUtf8("📍 ") + menLocLabel);
                        QString mapPath = (menLat != 0.0 || menLon != 0.0) ? locationTileFilePath(menLat, menLon) : "";
                        if (!mapPath.isEmpty() && QFile::exists(mapPath)) {
                            mentionImgLocalUrl = "file://" + mapPath;
                        } else {
                            mentionImgLocalUrl = "asset:///images/ic_location.png";
                        }
                    } else if (linkedType == "VIDEO" || linkedType == "VIDEO_MESSAGE") {
                        mentionPreview = QString::fromUtf8("🎥 Video ")+mentionPreview;
                    } else if (linkedType.contains("AUDIO") || linkedType.contains("VOICE")) {
                        mentionPreview = QString::fromUtf8("🔉 Audio ")+mentionPreview;
                    } else if (linkedType == "FILE") {
                        if(mentionPreview.isEmpty()){
                            mentionPreview = QString::fromUtf8("📄  ")+menFileName;
                        }else{
                            mentionPreview = QString::fromUtf8("📄  ")+menFileName+" : "+mentionPreview;
                        }
                    } else if (linkedType == "TEXT") {
                        QString linkedRawText = linkedQuery.value(1).toString();
                        QString linkedUrl;
                        QString linkedTitle;
                        if (!menAttachments.isEmpty() && menAttachments.first().toMap().value("type").toString() == "link_preview") {
                            QVariantMap lp = menAttachments.first().toMap();
                            linkedUrl = lp.value("url").toString();
                            linkedTitle = lp.value("title").toString();
                        }
                        if (linkedUrl.isEmpty()) linkedUrl = extractFirstUrl(linkedRawText);
                        if (!linkedUrl.isEmpty()) {
                            QVariantMap cachedLp = loadCachedLinkPreview(linkedUrl);
                            if (linkedTitle.isEmpty()) linkedTitle = cachedLp.value("title").toString();
                            QString dom = QUrl(linkedUrl).host();
                            if (dom.startsWith("www.")) dom = dom.mid(4);
                            mentionPreview = QString::fromUtf8("🔗 ") + (linkedTitle.isEmpty() ? dom : linkedTitle);
                            QString thumbPath = cachedLp.value("localImage").toString();
                            if (!thumbPath.isEmpty()) {
                                isMentionImg = true;
                                mentionImgRatio = 1.0;
                                mentionImgLocalUrl = thumbPath;
                            }
                        }
                    }

                } else {
                    mentionPreview = "Message not found";
                }
            }

            // Bulunan verileri QML'in okuyabilmesi için map'e ekliyoruz
            message["mentionSenderName"] = mentionSenderName;
            message["mentionText"] = mentionPreview;
            message["isMentionImg"] = isMentionImg;
            message["mentionImgRatio"] = mentionImgRatio;
            message["mentionImgLocalUrl"] = mentionImgLocalUrl;

            messages.append(message);
        }
    } else {
        qWarning() << "[DATABASE] getMessages query failed:" << query.lastError().text();
    }

    return messages;
}

void Database::downloadLocationMap(const QString &messageId, double lat, double lon) {
    if (messageId.isEmpty() || (lat == 0.0 && lon == 0.0)) return;

    QString localPath = locationTileFilePath(lat, lon);
    if (QFile::exists(localPath)) {
        emit imageDownloaded(messageId, "file://" + localPath);
        return;
    }

    QDir dir("/accounts/1000/shared/misc/BerryBeep/locations");
    if (!dir.exists()) dir.mkpath(".");

    if (m_pendingLocationJobs.contains(messageId)) return;

    // Convert (lat, lon) to OpenStreetMap Slippy Map coordinates (zoom 15)
    // Fetch 2x2 surrounding tiles, stitch 512x512, and crop 256x256 centered EXACTLY on (lat, lon)
    const int zoom = 15;
    const double n = static_cast<double>(1 << zoom);
    const double latRad = lat * 3.14159265358979323846 / 180.0;
    const double xExact = (lon + 180.0) / 360.0 * n;
    const double yExact = (1.0 - std::log(std::tan(latRad) + 1.0 / std::cos(latRad)) / 3.14159265358979323846) / 2.0 * n;
    const int xTile = static_cast<int>(std::floor(xExact));
    const int yTile = static_cast<int>(std::floor(yExact));
    const double fracX = (xExact - xTile) * 256.0;
    const double fracY = (yExact - yTile) * 256.0;

    const int x0 = (fracX < 128.0) ? (xTile - 1) : xTile;
    const int y0 = (fracY < 128.0) ? (yTile - 1) : yTile;
    const int cx512 = static_cast<int>(std::floor((xExact - x0) * 256.0 + 0.5));
    const int cy512 = static_cast<int>(std::floor((yExact - y0) * 256.0 + 0.5));

    PendingLocationJob job;
    job.messageId = messageId;
    job.localPath = localPath;
    job.cropX = qBound(0, cx512 - 128, 256);
    job.cropY = qBound(0, cy512 - 128, 256);
    job.remaining = 4;
    job.canvas = QImage(512, 512, QImage::Format_ARGB32);
    job.canvas.fill(QColor(229, 227, 223));
    m_pendingLocationJobs[messageId] = job;

    QMap<QString, QString> headers;
    headers["User-Agent"] = "BerryBeep/1.2 (BlackBerry10)";

    const int maxTile = (1 << zoom);
    for (int dy = 0; dy < 2; ++dy) {
        for (int dx = 0; dx < 2; ++dx) {
            int tx = (x0 + dx + maxTile) % maxTile;
            int ty = qBound(0, y0 + dy, maxTile - 1);
            QUrl url(QString("https://tile.openstreetmap.org/%1/%2/%3.png").arg(zoom).arg(tx).arg(ty));
            ModernHttpReply *reply = m_modernHttp->get(url, headers, 30);
            reply->setProperty("messageId", messageId);
            reply->setProperty("dx", dx);
            reply->setProperty("dy", dy);
            connect(reply, SIGNAL(finished()), this, SLOT(onLocationMapDownloaded()));
        }
    }
}

void Database::onLocationMapDownloaded() {
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    reply->deleteLater();

    QString messageId = reply->property("messageId").toString();
    int dx = reply->property("dx").toInt();
    int dy = reply->property("dy").toInt();

    if (!m_pendingLocationJobs.contains(messageId)) return;
    PendingLocationJob &job = m_pendingLocationJobs[messageId];

    if (!reply->hasError() && reply->statusCode() >= 200 && reply->statusCode() < 300) {
        QByteArray rawData = reply->readAll();
        QImage tile;
        if (tile.loadFromData(rawData, "PNG")) {
            QPainter p(&job.canvas);
            p.drawImage(dx * 256, dy * 256, tile);
            p.end();
        }
    }

    job.remaining--;
    if (job.remaining > 0) return;

    // All 4 tiles done: crop 256x256 centered exactly on the coordinate and draw pin at dead center (128, 128)
    QImage cropped = job.canvas.copy(job.cropX, job.cropY, 256, 256);
    QPainter p(&cropped);
    p.setRenderHint(QPainter::Antialiasing, true);
    const int cx = 128;
    const int cy = 128;
    // Shadow
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 80));
    p.drawEllipse(QPoint(cx, cy + 2), 9, 4);
    // Pin body (teardrop pointer + circle)
    QPolygon tail;
    tail << QPoint(cx - 8, cy - 6) << QPoint(cx + 8, cy - 6) << QPoint(cx, cy + 2);
    p.setBrush(QColor(229, 57, 53));
    p.drawPolygon(tail);
    p.setPen(QPen(Qt::white, 3));
    p.setBrush(QColor(229, 57, 53));
    p.drawEllipse(QPoint(cx, cy - 12), 11, 11);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::white);
    p.drawEllipse(QPoint(cx, cy - 12), 4, 4);
    p.end();

    QString outPath = job.localPath;
    m_pendingLocationJobs.remove(messageId);

    if (cropped.save(outPath, "PNG")) {
        qDebug() << "[DATABASE] Saved centered 2x2 OSM map preview:" << outPath;
        emit imageDownloaded(messageId, "file://" + outPath);
    } else {
        qWarning() << "[DATABASE] Failed to save OSM map preview:" << outPath;
    }
}

void Database::downloadAttachment(const QString &mxcUrl, const QString &messageId, const QString &fileName,
                                  const QString &type, const QString &accountID, const QString &preferredExt,
                                  const qint64 fileSize) {
    if (mxcUrl.isEmpty() || messageId.isEmpty() || fileName.isEmpty()) return;

    QString typeUpper = type.toUpper();
    QString subDir = "files"; // Varsayılan klasör

    // Sadece klasör adını belirliyoruz
    if (typeUpper.contains("STICKER")) {
        subDir = "stickers";
    } else if (typeUpper.contains("VIDEO")) {
        subDir = "videos";
    } else if (typeUpper.contains("AUDIO") || typeUpper.contains("VOICE")) {
        subDir = "audio";
    } else if (typeUpper.contains("IMAGE")) {
        subDir = "images";
    }

    // Dosya yolunu messageId yerine fileName ile oluşturuyoruz
    QString dirPath = "/accounts/1000/shared/misc/BerryBeep/" + subDir;
    QString localPath = dirPath + "/" + fileName;

    qDebug() << "[DATABASE] Requesting download for type:" << typeUpper << " Path:" << localPath;
    qDebug() << "[DATABASE] mxcUrl:" << mxcUrl;

    // Dosya zaten indirilmişse tekrar ağ isteği atma, doğrudan önbellekten kullan
    if (QFile::exists(localPath)) {
        bool validCached = true;
        if (typeUpper.contains("IMAGE") || typeUpper.contains("STICKER")) {
            QFile chk(localPath);
            if (chk.open(QIODevice::ReadOnly)) {
                QByteArray hdr = chk.read(12);
                chk.close();
                bool isJpg = (hdr.size() >= 2 && (unsigned char)hdr[0] == 0xFF && (unsigned char)hdr[1] == 0xD8);
                bool isPng = (hdr.size() >= 4 && (unsigned char)hdr[0] == 0x89 && hdr[1] == 'P' && hdr[2] == 'N' && hdr[3] == 'G');
                bool isGif = (hdr.size() >= 3 && hdr[0] == 'G' && hdr[1] == 'I' && hdr[2] == 'F');
                if (!isJpg && !isPng && !isGif) {
                    validCached = false;
                    QFile::remove(localPath);
                    qDebug() << "[DATABASE] Removed undecrypted/corrupt/raw-webp cached image, re-downloading:" << localPath;
                }
            }
        } else if ((typeUpper.contains("AUDIO") || typeUpper.contains("VOICE")) && localPath.endsWith(".wav", Qt::CaseInsensitive)) {
            QFile chk(localPath);
            if (chk.open(QIODevice::ReadOnly)) {
                QByteArray hdr = chk.read(12);
                chk.close();
                bool isWav = (hdr.size() >= 12 && hdr.left(4) == "RIFF" && hdr.mid(8, 4) == "WAVE");
                if (!isWav) {
                    validCached = false;
                    QFile::remove(localPath);
                    qDebug() << "[DATABASE] Removed undecrypted/raw-ogg cached audio, re-downloading:" << localPath;
                }
            }
        }
        if (validCached) {
            emit imageDownloaded(messageId, "file://" + localPath);
            finishAutoDownloadJob(messageId, true);
            return;
        }
    }

    // Klasör yoksa oluştur
    QDir dir(dirPath);
    if (!dir.exists()) {
        dir.mkpath(".");
    }

    QUrl url;
    if (mxcUrl.startsWith("mxc://") && m_matrixSync) {
        url = m_matrixSync->mxcToDownloadUrl(mxcUrl);
    } else {
        url = QUrl(mxcUrl);
    }
    if (!url.isValid()) {
        finishAutoDownloadJob(messageId, false);
        return;
    }

    QMap<QString, QString> headers;
    headers["Authorization"] = "Bearer " + m_accessToken;

    ModernHttpReply* reply = m_modernHttp->get(url, headers, 60);
    reply->setProperty("messageId", messageId);
    reply->setProperty("localPath", localPath);
    reply->setProperty("expectedSize", fileSize);

    connect(reply, SIGNAL(downloadProgress(qint64,qint64)), this, SLOT(onDownloadProgress(qint64,qint64)));
    connect(reply, SIGNAL(finished()), this, SLOT(onAttachmentDownloaded()));
}

void Database::onAttachmentDownloaded() {
    ModernHttpReply* reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;

    QString messageId = reply->property("messageId").toString();
    QString localPath = reply->property("localPath").toString();
    int statusCode = reply->statusCode();
    QString errStr = reply->errorString();
    bool hasErr = reply->hasError();
    QByteArray rawData = reply->readAll();
    reply->deleteLater();

    if (hasErr || statusCode < 200 || statusCode >= 300) {
        qWarning() << "[DATABASE] Media download failed HTTP" << statusCode << errStr << "body:" << rawData.left(300);
        QString userMsg;
        if (statusCode == 404) {
            userMsg = "Media not found on server (HTTP 404)";
        } else if (hasErr && !errStr.isEmpty()) {
            userMsg = "Download failed: " + errStr;
        } else {
            userMsg = QString("Download failed (HTTP %1)").arg(statusCode);
        }
        emit downloadFailed(messageId, userMsg);
        finishAutoDownloadJob(messageId, false);
        return;
    }

    // Matrix E2EE media decryption (Beeper FLOE v1 or standard Matrix v2 AES-256-CTR)
    QSqlDatabase mdb = QSqlDatabase::database("messages_db_conn");
    if (mdb.isOpen() && !messageId.isEmpty()) {
        QSqlQuery aq(mdb);
        aq.prepare("SELECT attachments FROM messages WHERE id = ?");
        aq.addBindValue(messageId);
        if (aq.exec() && aq.next()) {
            QString attJson = aq.value(0).toString();
            if (!attJson.isEmpty()) {
                bb::data::JsonDataAccess jda;
                QVariantList attList = jda.loadFromBuffer(attJson.toUtf8()).toList();
                if (!attList.isEmpty()) {
                    QVariantMap att0 = attList.first().toMap();
                    QString floeKey = att0.value("floeKey").toString();
                    QString floeHeader = att0.value("floeHeader").toString();
                    QString encKey = att0.value("encKey").toString();
                    QString encIv = att0.value("encIv").toString();
                    if (!floeKey.isEmpty() && !floeHeader.isEmpty()) {
                        rawData = MatrixCrypto::decryptFloeFile(rawData, floeKey, floeHeader);
                    } else if (!encKey.isEmpty() && !encIv.isEmpty()) {
                        rawData = MatrixCrypto::decryptEncryptedFile(rawData, encKey, encIv);
                    }
                }
            }
        }
    }

    if (rawData.isEmpty()) {
        qWarning() << "[DATABASE] Media decryption/download produced empty data for:" << messageId;
        emit downloadFailed(messageId, "Media decryption failed");
        finishAutoDownloadJob(messageId, false);
        return;
    }

    // WebP -> PNG conversion for BB10 native ImageView compatibility (stickers & webp images)
    if (rawData.size() >= 12 && rawData.left(4) == "RIFF" && rawData.mid(8, 4) == "WEBP") {
        if (decodeWebpToPng(rawData, localPath)) {
            if (localPath.contains("/images/")) {
                ensureImageThumbnail(localPath, messageId);
            }
            emit downloadProgress(messageId, 100);
            emit imageDownloaded(messageId, "file://" + localPath);
            finishAutoDownloadJob(messageId, true);
            return;
        }
    }

    // Ogg Opus -> 16-bit PCM WAV conversion for BB10 native MediaPlayer compatibility (WhatsApp/Telegram voice notes)
    if (rawData.size() >= 36 && rawData.left(4) == "OggS" && rawData.left(64).contains("OpusHead")) {
        if (decodeOggOpusToWav(rawData, localPath)) {
            emit downloadProgress(messageId, 100);
            emit imageDownloaded(messageId, "file://" + localPath);
            finishAutoDownloadJob(messageId, true);
            return;
        }
    }

    QFile file(localPath);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(rawData);
        file.close();
        qDebug() << "[DATABASE] Saved attachment:" << localPath << "bytes:" << rawData.size() << "hdr:" << rawData.left(8).toHex();
        if (localPath.contains("/images/")) {
            ensureImageThumbnail(localPath, messageId);
        }
        emit downloadProgress(messageId, 100);
        emit imageDownloaded(messageId, "file://" + localPath);
        finishAutoDownloadJob(messageId, true);
    } else {
        qWarning() << "[DATABASE] Failed to open file for writing:" << localPath << file.errorString();
        emit downloadFailed(messageId, "Failed to save file");
        finishAutoDownloadJob(messageId, false);
    }
}

QString Database::normalizeAutoDownloadKey(const QString &type) const {
    QString u = type.trimmed().toUpper();
    if (u.contains("STICKER")) return "sticker";
    if (u.contains("IMAGE") || u.contains("PHOTO")) return "image";
    if (u.contains("VIDEO")) return "video";
    if (u.contains("AUDIO") || u.contains("VOICE")) return "audio";
    if (u.contains("FILE") || u.contains("DOCUMENT")) return "file";
    return "";
}

bool Database::isAutoDownloadEnabled(const QString &accountID, const QString &type) const {
    if (accountID.isEmpty()) return false;
    QString key = normalizeAutoDownloadKey(type);
    if (key.isEmpty()) return false;
    bool defaultVal = (key == "sticker" || key == "image");
    return m_settings.value("autodl_" + key + "_" + accountID, defaultVal).toBool();
}

void Database::setAutoDownloadEnabled(const QString &accountID, const QString &type, bool enabled) {
    if (accountID.isEmpty()) return;
    QString key = normalizeAutoDownloadKey(type);
    if (key.isEmpty()) return;
    m_settings.setValue("autodl_" + key + "_" + accountID, enabled);
    m_settings.sync();
}

int Database::getAutoDownloadMaxMB(const QString &accountID) const {
    if (accountID.isEmpty()) return 10;
    return m_settings.value("autodl_max_mb_" + accountID, 10).toInt();
}

void Database::setAutoDownloadMaxMB(const QString &accountID, int maxMB) {
    if (accountID.isEmpty()) return;
    if (maxMB < 0) maxMB = 0;
    m_settings.setValue("autodl_max_mb_" + accountID, maxMB);
    m_settings.sync();
}

bool Database::shouldAutoDownload(const QString &accountID, const QString &type, qint64 fileSize) const {
    if (!isAutoDownloadEnabled(accountID, type)) return false;
    int maxMB = getAutoDownloadMaxMB(accountID);
    if (maxMB > 0 && fileSize > 0) {
        qint64 limitBytes = (qint64)maxMB * 1024LL * 1024LL;
        if (fileSize > limitBytes) return false;
    }
    return true;
}

bool Database::isAttachmentQueuedOrDownloading(const QString &messageId) const {
    if (messageId.isEmpty()) return false;
    return (m_activeAutoDownloadMsgId == messageId || m_autoDownloadEnqueuedIds.contains(messageId));
}

void Database::enqueueAutoDownload(const QString &mxcUrl, const QString &messageId, const QString &fileName,
                                   const QString &type, const QString &accountID,
                                   const QString &preferredExt, qint64 fileSize) {
    if (mxcUrl.isEmpty() || messageId.isEmpty() || fileName.isEmpty()) return;
    if (m_activeAutoDownloadMsgId == messageId || m_autoDownloadEnqueuedIds.contains(messageId)) return;
    if (m_autoDownloadFailedIds.contains(messageId)) return;

    AutoDownloadJob job;
    job.mxcUrl = mxcUrl;
    job.messageId = messageId;
    job.fileName = fileName;
    job.type = type;
    job.accountID = accountID;
    job.preferredExt = preferredExt;
    job.fileSize = fileSize;

    m_autoDownloadEnqueuedIds.insert(messageId);
    m_autoDownloadQueue.append(job);

    if (m_activeAutoDownloadMsgId.isEmpty()) {
        QTimer::singleShot(50, this, SLOT(processNextAutoDownload()));
    }
}

void Database::processNextAutoDownload() {
    if (!m_activeAutoDownloadMsgId.isEmpty()) return;
    if (m_autoDownloadQueue.isEmpty()) return;

    AutoDownloadJob job = m_autoDownloadQueue.takeFirst();
    m_activeAutoDownloadMsgId = job.messageId;
    emit downloadProgress(job.messageId, 1);
    downloadAttachment(job.mxcUrl, job.messageId, job.fileName, job.type, job.accountID, job.preferredExt, job.fileSize);
}

void Database::finishAutoDownloadJob(const QString &messageId, bool succeeded) {
    if (messageId.isEmpty()) return;
    m_autoDownloadEnqueuedIds.remove(messageId);
    if (!succeeded) {
        m_autoDownloadFailedIds.insert(messageId);
    } else {
        m_autoDownloadFailedIds.remove(messageId);
    }
    if (m_activeAutoDownloadMsgId == messageId) {
        m_activeAutoDownloadMsgId.clear();
        if (!m_autoDownloadQueue.isEmpty()) {
            QTimer::singleShot(150, this, SLOT(processNextAutoDownload()));
        }
    }
}

void Database::processAutoDownloadsForRecentMessages() {
    QSqlDatabase mdb = QSqlDatabase::database("messages_db_conn");
    if (!mdb.isOpen()) return;

    QSqlQuery q(mdb);
    q.prepare("SELECT id, accountID, type, timestamp, attachments, isDeleted "
              "FROM messages "
              "WHERE attachments IS NOT NULL AND attachments != '' AND (isDeleted IS NULL OR isDeleted = 0) "
              "ORDER BY timestamp DESC LIMIT 30");
    if (!q.exec()) return;

    bb::data::JsonDataAccess jda;
    while (q.next()) {
        QString msgId = q.value(0).toString();
        QString accountID = q.value(1).toString();
        QString msgType = q.value(2).toString().toUpper();
        QString tsStr = q.value(3).toString();
        QString attJson = q.value(4).toString();

        if (msgId.isEmpty() || accountID.isEmpty() || attJson.isEmpty()) continue;
        if (msgType == "LOCATION" || msgType == "TEXT") continue;
        if (m_activeAutoDownloadMsgId == msgId || m_autoDownloadEnqueuedIds.contains(msgId) || m_autoDownloadFailedIds.contains(msgId)) continue;

        QVariantList attList = jda.loadFromBuffer(attJson.toUtf8()).toList();
        if (attList.isEmpty()) continue;
        QVariantMap att0 = attList.first().toMap();
        if (att0.value("type").toString() == "link_preview") continue;

        QString mxcUrl = att0.value("id").toString();
        qint64 fileSize = att0.value("fileSize").toLongLong();
        if (mxcUrl.isEmpty()) continue;

        if (!shouldAutoDownload(accountID, msgType, fileSize)) continue;

        QString mimeType = att0.value("mimeType").toString().toLower();
        QString typeUpper = mimeType.toUpper();
        bool isVoiceNote = att0.value("isVoiceNote").toBool();

        QString subDir = "files";
        if (msgType == "STICKER") subDir = "stickers";
        else if (typeUpper.contains("VIDEO")) subDir = "videos";
        else if (typeUpper.contains("AUDIO") || typeUpper.contains("VOICE") || isVoiceNote) subDir = "audio";
        else if (typeUpper.contains("IMAGE")) subDir = "images";

        QString cleanFileName = att0.value("fileName").toString().trimmed();
        QString lowerFileName = cleanFileName.toLower();
        bool isGenericName = lowerFileName.isEmpty()
            || lowerFileName == "image.jpg"
            || lowerFileName == "image.jpeg"
            || lowerFileName == "image.png"
            || lowerFileName == "image.webp"
            || lowerFileName == "sticker"
            || lowerFileName == "[sticker]"
            || lowerFileName == "sticker.webp"
            || lowerFileName == "sticker.png"
            || lowerFileName == "video.mp4"
            || lowerFileName == "voice message.ogg"
            || lowerFileName == "voice_message.ogg"
            || lowerFileName == "audio.ogg"
            || lowerFileName == "audio.m4a"
            || lowerFileName == "file"
            || lowerFileName == "attachment"
            || msgType == "STICKER";

        QString ext0 = QFileInfo(cleanFileName).suffix().toLower();
        if (ext0 == "webp" || typeUpper.contains("WEBP")) {
            ext0 = "png";
            isGenericName = true;
        }
        if (subDir == "audio" && (ext0 == "ogg" || ext0 == "oga" || ext0 == "opus" || typeUpper.contains("OGG") || typeUpper.contains("OPUS") || isVoiceNote)) {
            ext0 = "wav";
            isGenericName = true;
        }
        if (ext0.isEmpty()) {
            if (subDir == "stickers") ext0 = "png";
            else if (subDir == "videos") ext0 = "mp4";
            else if (subDir == "audio") ext0 = "wav";
            else if (subDir == "images") ext0 = typeUpper.contains("PNG") ? "png" : "jpg";
            else ext0 = "bin";
        }

        QString finalFileName = cleanFileName;
        if (isGenericName) {
            QDateTime utcDt = QDateTime::fromString(tsStr, Qt::ISODate);
            utcDt.setTimeSpec(Qt::UTC);
            QDateTime localDt = utcDt.isValid() ? utcDt.toLocalTime() : QDateTime::currentDateTime();
            QString safeMsgId = msgId;
            safeMsgId.remove('$');
            int colonIdx = safeMsgId.indexOf(':');
            if (colonIdx > 0) safeMsgId = safeMsgId.left(colonIdx);
            safeMsgId.replace(QRegExp("[^A-Za-z0-9_-]"), "_");
            finalFileName = msgType + localDt.toString("_yyMMdd_") + safeMsgId + "." + ext0;
        }

        QString localPath = "/accounts/1000/shared/misc/BerryBeep/" + subDir + "/" + finalFileName;
        if (QFile::exists(localPath)) continue;

        QString ext = "";
        int lastDot = finalFileName.lastIndexOf('.');
        if (lastDot != -1) ext = finalFileName.mid(lastDot);

        enqueueAutoDownload(mxcUrl, msgId, finalFileName, msgType, accountID, ext, fileSize);
    }
}

void Database::onDownloadProgress(qint64 bytesReceived, qint64 bytesTotal) {
    QObject* reply = sender();
    if (!reply) return;

    QString messageId = reply->property("messageId").toString();
    if (messageId.isEmpty()) return;

    qint64 expectedSize = (bytesTotal > 0) ? bytesTotal : reply->property("expectedSize").toLongLong();
    int progress = 0;
    if (expectedSize > 0) {
        qint64 current = (bytesReceived > expectedSize) ? expectedSize : bytesReceived;
        progress = (int)((current * 99) / expectedSize);
        if (progress < 1 && bytesReceived > 0) progress = 1;
    } else if (bytesReceived > 0) {
        // Chunked response without Content-Length or Matrix info.size: show monotonic progress
        progress = 1 + (int)((94.0 * (double)bytesReceived) / ((double)bytesReceived + 262144.0));
        if (progress > 95) progress = 95;
    } else {
        return;
    }
    emit downloadProgress(messageId, progress);
}

void Database::openUrl(const QString &url) {
    if (url.trimmed().isEmpty()) return;
    bb::system::InvokeRequest request;
    request.setTarget("sys.browser");
    request.setAction("bb.action.OPEN");
    request.setUri(QUrl(url.trimmed()));
    m_invokeManager->invoke(request);
}

void Database::openLocation(double lat, double lon, const QString &label) {
    if (lat == 0.0 && lon == 0.0) return;
    QString latStr = QString::number(lat, 'f', 6);
    QString lonStr = QString::number(lon, 'f', 6);
    QString geoUri = QString("geo:%1,%2?q=%1,%2").arg(latStr).arg(lonStr);
    if (!label.trimmed().isEmpty() && !label.contains(latStr.left(5))) {
        geoUri += "(" + QString::fromLatin1(QUrl::toPercentEncoding(label.trimmed())) + ")";
    }
    qDebug() << "[DATABASE] Native unbound geo invoke:" << geoUri;
    bb::system::InvokeRequest request;
    request.setAction("bb.action.VIEW");
    request.setUri(QUrl(geoUri));
    m_invokeManager->invoke(request);
}

void Database::fetchLinkPreview(const QString &messageId, const QString &url) {
    if (messageId.isEmpty() || url.trimmed().isEmpty() || !m_modernHttp) return;
    if (url.contains("://matrix.to/", Qt::CaseInsensitive)) return;

    bool isYouTubeUrl = !extractYouTubeVideoId(url).isEmpty();
    bool isTweetUrl = !extractTweetPath(url).isEmpty();
    QString lowLink = url.toLower();
    bool isFacebookUrl = lowLink.contains("facebook.com") || lowLink.contains("fb.watch") || lowLink.contains("instagram.com");
    QVariantMap cached = loadCachedLinkPreview(url);
    bool staleRichCache = (isYouTubeUrl && cached.value("imageUrl").toString().isEmpty())
                       || (isFacebookUrl && cached.value("imageUrl").toString().isEmpty())
                       || (isTweetUrl && (cached.value("source").toString() != "fxtwitter" || cached.value("lpVersion").toInt() < 2));

    if (!cached.isEmpty() && !cached.value("title").toString().isEmpty() && !staleRichCache) {
        // If imageUrl exists (http or mxc) but localImage not yet downloaded, fetch thumbnail too
        QString imgUrl = cached.value("imageUrl").toString();
        if (!imgUrl.isEmpty() && cached.value("localImage").toString().isEmpty()) {
            QUrl thumbQUrl = (imgUrl.startsWith("mxc://") && m_matrixSync)
                             ? m_matrixSync->mxcToDownloadUrl(imgUrl)
                             : QUrl(imgUrl);
            if (thumbQUrl.isValid()) {
                QMap<QString, QString> hdrs;
                if (imgUrl.startsWith("mxc://")) hdrs["Authorization"] = "Bearer " + m_accessToken;
                hdrs["User-Agent"] = "Mozilla/5.0 (BB10; Touch) BerryBeep/1.2";
                ModernHttpReply *ir = m_modernHttp->get(thumbQUrl, hdrs, 15);
                ir->setProperty("messageId", messageId);
                ir->setProperty("linkUrl", url);
                ir->setProperty("meta", cached);
                connect(ir, SIGNAL(finished()), this, SLOT(onLinkPreviewImageDownloaded()));
            }
        }
        emit linkPreviewReady(messageId, cached);
        return;
    }

    QString fetchMode;
    QUrl qurl = resolveLinkPreviewFetchUrl(url, fetchMode);
    if (!qurl.isValid()) return;

    QMap<QString, QString> headers;
    if (lowLink.contains("facebook.com") || lowLink.contains("fb.watch")) {
        headers["User-Agent"] = "facebookexternalhit/1.1 (+http://www.facebook.com/externalhit_uatext.php)";
    } else {
        headers["User-Agent"] = "Mozilla/5.0 (compatible; BerryBeep/1.2; BlackBerry10)";
    }
    headers["Accept"] = (fetchMode == "html") ? "text/html,application/xhtml+xml" : "application/json";
    ModernHttpReply *reply = m_modernHttp->get(qurl, headers, 10);
    reply->setProperty("messageId", messageId);
    reply->setProperty("linkUrl", url);
    reply->setProperty("fetchMode", fetchMode);
    reply->setProperty("forceImageRefresh", staleRichCache);
    connect(reply, SIGNAL(finished()), this, SLOT(onLinkPreviewHtmlFetched()));
}

void Database::onLinkPreviewHtmlFetched() {
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    reply->deleteLater();

    QString messageId = reply->property("messageId").toString();
    QString url = reply->property("linkUrl").toString();
    QString fetchMode = reply->property("fetchMode").toString();
    bool forceImageRefresh = reply->property("forceImageRefresh").toBool();
    if (reply->hasError() || reply->statusCode() < 200 || reply->statusCode() >= 400) {
        qDebug() << "[LINKPREVIEW] Fetch failed HTTP" << reply->statusCode() << "mode:" << fetchMode << url;
        // Fallback for YouTube even if oEmbed fails: we still know the exact thumbnail URL
        QString ytId = extractYouTubeVideoId(url);
        if (!ytId.isEmpty()) {
            QVariantMap meta;
            meta["url"] = url;
            meta["title"] = "YouTube";
            meta["description"] = "";
            meta["siteName"] = "YouTube";
            meta["domain"] = "youtube.com";
            meta["imageUrl"] = "https://i.ytimg.com/vi/" + ytId + "/hqdefault.jpg";
            saveCachedLinkPreview(url, meta);
            emit linkPreviewReady(messageId, meta);
            QMap<QString, QString> hdrs;
            hdrs["User-Agent"] = "Mozilla/5.0 (compatible; BerryBeep/1.2; BlackBerry10)";
            ModernHttpReply *ir = m_modernHttp->get(QUrl(meta["imageUrl"].toString()), hdrs, 15);
            ir->setProperty("messageId", messageId);
            ir->setProperty("linkUrl", url);
            ir->setProperty("meta", meta);
            connect(ir, SIGNAL(finished()), this, SLOT(onLinkPreviewImageDownloaded()));
        }
        return;
    }

    QByteArray responseBytes = reply->readAll();
    QVariantMap meta = parseLinkPreviewResponse(responseBytes, url, fetchMode);
    qDebug() << "[LINKPREVIEW] Parsed mode:" << fetchMode << "url:" << url << "imgUrl:" << meta.value("imageUrl").toString();
    saveCachedLinkPreview(url, meta);
    emit linkPreviewReady(messageId, meta);

    QString imgUrl = meta.value("imageUrl").toString();
    if (!imgUrl.isEmpty() && (forceImageRefresh || !QFile::exists(linkPreviewImgPath(url)))) {
        QUrl thumbQUrl = (imgUrl.startsWith("mxc://") && m_matrixSync)
                         ? m_matrixSync->mxcToDownloadUrl(imgUrl)
                         : QUrl(imgUrl);
        if (thumbQUrl.isValid()) {
            QMap<QString, QString> hdrs;
            if (imgUrl.startsWith("mxc://")) hdrs["Authorization"] = "Bearer " + m_accessToken;
            hdrs["User-Agent"] = "Mozilla/5.0 (compatible; BerryBeep/1.2; BlackBerry10)";
            ModernHttpReply *ir = m_modernHttp->get(thumbQUrl, hdrs, 15);
            ir->setProperty("messageId", messageId);
            ir->setProperty("linkUrl", url);
            ir->setProperty("meta", meta);
            connect(ir, SIGNAL(finished()), this, SLOT(onLinkPreviewImageDownloaded()));
        }
    }
}

void Database::onLinkPreviewImageDownloaded() {
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    reply->deleteLater();

    if (reply->hasError() || reply->statusCode() < 200 || reply->statusCode() >= 300) return;

    QString messageId = reply->property("messageId").toString();
    QString url = reply->property("linkUrl").toString();
    QVariantMap meta = reply->property("meta").toMap();
    QByteArray imgBytes = reply->readAll();
    if (imgBytes.isEmpty()) return;

    QDir dir("/accounts/1000/shared/misc/BerryBeep/linkpreviews");
    if (!dir.exists()) dir.mkpath(".");
    QString outPath = linkPreviewImgPath(url);

    bool saved = false;
    if (imgBytes.size() >= 12 && imgBytes.left(4) == "RIFF" && imgBytes.mid(8, 4) == "WEBP") {
        saved = decodeWebpToPng(imgBytes, outPath);
    } else {
        QImage img;
        if (img.loadFromData(imgBytes)) {
            if (img.width() > 360) img = img.scaledToWidth(360, Qt::SmoothTransformation);
            saved = img.save(outPath, "PNG");
        }
    }
    if (saved) {
        meta["localImage"] = "file://" + outPath;
        saveCachedLinkPreview(url, meta);
        emit linkPreviewReady(messageId, meta);
    }
}

void Database::openImage(const QString &localPath) {
    bb::system::InvokeManager manager;
    bb::system::InvokeRequest request;

    QString cleanPath = localPath;
    if (cleanPath.startsWith("file://")) {
        cleanPath.remove("file://");
    }

    // Setup what to show and in what target.
    request.setUri(QUrl::fromLocalFile(cleanPath));
    request.setTarget("sys.pictures.card.previewer");
    request.setAction("bb.action.VIEW");
    InvokeTargetReply *targetReply = manager.invoke(request);
    //setting the parent to "this" will make the manager live on after this function is destroyed
    manager.setParent(this);

    if (targetReply == NULL) {
        qDebug() << "InvokeTargetReply is NULL: targetReply = " << targetReply;
    } else {
        targetReply->setParent(this);
    }
}

void Database::openMedia(const QString &localPath) {
    bb::system::InvokeManager manager;
        bb::system::InvokeRequest request;

        QString cleanPath = localPath;
        if (cleanPath.startsWith("file://")) {
            cleanPath.remove("file://");
        }

        // Setup what to show and in what target.
        request.setUri(QUrl::fromLocalFile(cleanPath));
        request.setTarget("sys.mediaplayer.previewer");
        request.setAction("bb.action.VIEW");
        InvokeTargetReply *targetReply = manager.invoke(request);
        manager.setParent(this);

        if (targetReply == NULL) {
            qDebug() << "InvokeTargetReply is NULL: targetReply = " << targetReply;
        } else {
            targetReply->setParent(this);
        }
}

void Database::openDocument(const QString &localPath) {
    bb::system::InvokeRequest request;
    request.setAction("bb.action.VIEW");
    request.setUri(QUrl(localPath));
    m_invokeManager->invoke(request);
}

void Database::sendLocation(const QString &accountID, const QString &chatID, const QString &pendingMsgID, double lat, double lon, const QString &label, const QString &replyToMessageID) {
    Q_UNUSED(accountID);
    if (chatID.isEmpty() || !m_matrixSync) return;
    m_matrixSync->setCredentials(m_url, m_accessToken, m_beeperAuth->userId());
    m_matrixSync->sendLocationMessage(chatID, pendingMsgID, lat, lon, label, replyToMessageID);
}

void Database::sendMessage(const QString &accountID, const QString &chatID, const QString &pendingMsgID, const QString &text, const QVariantMap &attachment, const QString &replyToMessageID) {
    Q_UNUSED(accountID);
    Q_UNUSED(attachment);
    if (text.trimmed().isEmpty()) return;
    if (!m_matrixSync) return;
    m_matrixSync->setCredentials(m_url, m_accessToken, m_beeperAuth->userId());

    // Check if outgoing text contains a non-map URL -> attach com.beeper.linkpreviews!
    QString firstUrl = extractFirstUrl(text);
    double locLat = 0.0, locLon = 0.0;
    QString locLbl;
    bool isMapUrl = !firstUrl.isEmpty() && extractLocationCoords(text, QVariantList(), locLat, locLon, locLbl);

    // If the outgoing message is a pure map/geo link, send as native Matrix m.location
    if (isMapUrl && text.trimmed() == firstUrl) {
        m_matrixSync->sendLocationMessage(chatID, pendingMsgID, locLat, locLon, locLbl, replyToMessageID);
        return;
    }

    if (!firstUrl.isEmpty() && !isMapUrl && m_modernHttp) {
        bool isYouTubeUrl = !extractYouTubeVideoId(firstUrl).isEmpty();
        bool isTweetUrl = !extractTweetPath(firstUrl).isEmpty();
        QVariantMap cached = loadCachedLinkPreview(firstUrl);
        bool staleRichCache = (isYouTubeUrl && cached.value("imageUrl").toString().isEmpty())
                           || (isTweetUrl && (cached.value("source").toString() != "fxtwitter" || cached.value("lpVersion").toInt() < 2));
        if (!cached.isEmpty() && !cached.value("title").toString().isEmpty() && !staleRichCache &&
            (!cached.value("imageMxc").toString().isEmpty() || cached.value("imageUrl").toString().isEmpty())) {
            m_matrixSync->sendMessage(chatID, pendingMsgID, text, replyToMessageID, buildBeeperLinkPreviews(cached));
            return;
        }
        // Quick preview fetch before sending so WhatsApp/Telegram gets the rich preview
        QString fetchMode;
        QUrl fetchUrl = resolveLinkPreviewFetchUrl(firstUrl, fetchMode);
        QMap<QString, QString> headers;
        headers["User-Agent"] = "Mozilla/5.0 (compatible; BerryBeep/1.2; BlackBerry10)";
        headers["Accept"] = (fetchMode == "html") ? "text/html,application/xhtml+xml" : "application/json";
        ModernHttpReply *reply = m_modernHttp->get(fetchUrl, headers, 5);
        reply->setProperty("chatID", chatID);
        reply->setProperty("pendingMsgID", pendingMsgID);
        reply->setProperty("text", text);
        reply->setProperty("replyToMessageID", replyToMessageID);
        reply->setProperty("linkUrl", firstUrl);
        reply->setProperty("fetchMode", fetchMode);
        connect(reply, SIGNAL(finished()), this, SLOT(onOutgoingLinkPreviewFetched()));
        return;
    }

    m_matrixSync->sendMessage(chatID, pendingMsgID, text, replyToMessageID);
}

void Database::onOutgoingLinkPreviewFetched() {
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    reply->deleteLater();

    QString chatID = reply->property("chatID").toString();
    QString pendingMsgID = reply->property("pendingMsgID").toString();
    QString text = reply->property("text").toString();
    QString replyToMessageID = reply->property("replyToMessageID").toString();
    QString linkUrl = reply->property("linkUrl").toString();
    QString fetchMode = reply->property("fetchMode").toString();

    if (!reply->hasError() && reply->statusCode() >= 200 && reply->statusCode() < 400) {
        QVariantMap meta = parseLinkPreviewResponse(reply->readAll(), linkUrl, fetchMode);
        saveCachedLinkPreview(linkUrl, meta);
        emit linkPreviewReady(pendingMsgID, meta);

        // If page has og:image, download & upload it to Matrix mxc:// so WhatsApp/Telegram bridges show the banner image!
        QString imgUrl = meta.value("imageUrl").toString();
        if (!imgUrl.isEmpty() && imgUrl.startsWith("http") && m_modernHttp) {
            QMap<QString, QString> headers;
            headers["User-Agent"] = "Mozilla/5.0 (compatible; BerryBeep/1.2; BlackBerry10)";
            ModernHttpReply *imgRep = m_modernHttp->get(QUrl(imgUrl), headers, 5);
            imgRep->setProperty("chatID", chatID);
            imgRep->setProperty("pendingMsgID", pendingMsgID);
            imgRep->setProperty("text", text);
            imgRep->setProperty("replyToMessageID", replyToMessageID);
            imgRep->setProperty("linkUrl", linkUrl);
            imgRep->setProperty("meta", meta);
            connect(imgRep, SIGNAL(finished()), this, SLOT(onOutgoingLinkPreviewImgDownloaded()));
            return;
        }

        if (m_matrixSync) {
            m_matrixSync->setCredentials(m_url, m_accessToken, m_beeperAuth->userId());
            m_matrixSync->sendMessage(chatID, pendingMsgID, text, replyToMessageID, buildBeeperLinkPreviews(meta));
        }
        return;
    }

    if (m_matrixSync) {
        m_matrixSync->setCredentials(m_url, m_accessToken, m_beeperAuth->userId());
        m_matrixSync->sendMessage(chatID, pendingMsgID, text, replyToMessageID);
    }
}

void Database::onOutgoingLinkPreviewImgDownloaded() {
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    reply->deleteLater();

    QString chatID = reply->property("chatID").toString();
    QString pendingMsgID = reply->property("pendingMsgID").toString();
    QString text = reply->property("text").toString();
    QString replyToMessageID = reply->property("replyToMessageID").toString();
    QString linkUrl = reply->property("linkUrl").toString();
    QVariantMap meta = reply->property("meta").toMap();

    QByteArray rawImg = reply->readAll();
    if (!reply->hasError() && reply->statusCode() >= 200 && reply->statusCode() < 300 && !rawImg.isEmpty()) {
        QImage img;
        if (rawImg.size() >= 12 && rawImg.left(4) == "RIFF" && rawImg.mid(8, 4) == "WEBP") {
            QString tmpPng = linkPreviewImgPath(linkUrl);
            if (decodeWebpToPng(rawImg, tmpPng)) {
                img.load(tmpPng);
            }
        } else {
            img.loadFromData(rawImg);
        }

        if (!img.isNull()) {
            if (img.width() > 640) img = img.scaledToWidth(640, Qt::SmoothTransformation);
            // Save local PNG cache for BB10 UI
            QDir dir("/accounts/1000/shared/misc/BerryBeep/linkpreviews");
            if (!dir.exists()) dir.mkpath(".");
            QString localPng = linkPreviewImgPath(linkUrl);
            if (img.save(localPng, "PNG")) {
                meta["localImage"] = "file://" + localPng;
            }
            // Encode compact JPEG for Matrix /_matrix/media/v3/upload (unencrypted as expected by com.beeper.linkpreviews)
            QByteArray jpegBytes;
            QBuffer buf(&jpegBytes);
            buf.open(QIODevice::WriteOnly);
            img.save(&buf, "JPEG", 82);
            buf.close();

            if (!jpegBytes.isEmpty()) {
                meta["imageW"] = img.width();
                meta["imageH"] = img.height();
                meta["imageSize"] = jpegBytes.size();
                meta["imageMime"] = "image/jpeg";

                QString baseUrl = m_url;
                while (baseUrl.endsWith('/')) baseUrl.chop(1);
                QUrl upUrl(baseUrl + "/_matrix/media/v3/upload?filename=preview.jpg");
                QMap<QString, QString> hdrs;
                hdrs["Authorization"] = "Bearer " + m_accessToken;
                hdrs["Content-Type"] = "image/jpeg";
                ModernHttpReply *upRep = m_modernHttp->post(upUrl, jpegBytes, hdrs, 10);
                upRep->setProperty("chatID", chatID);
                upRep->setProperty("pendingMsgID", pendingMsgID);
                upRep->setProperty("text", text);
                upRep->setProperty("replyToMessageID", replyToMessageID);
                upRep->setProperty("linkUrl", linkUrl);
                upRep->setProperty("meta", meta);
                connect(upRep, SIGNAL(finished()), this, SLOT(onOutgoingLinkPreviewImgUploaded()));
                return;
            }
        }
    }

    // Fallback: send without mxc image
    if (m_matrixSync) {
        m_matrixSync->setCredentials(m_url, m_accessToken, m_beeperAuth->userId());
        m_matrixSync->sendMessage(chatID, pendingMsgID, text, replyToMessageID, buildBeeperLinkPreviews(meta));
    }
}

void Database::onOutgoingLinkPreviewImgUploaded() {
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    reply->deleteLater();

    QString chatID = reply->property("chatID").toString();
    QString pendingMsgID = reply->property("pendingMsgID").toString();
    QString text = reply->property("text").toString();
    QString replyToMessageID = reply->property("replyToMessageID").toString();
    QString linkUrl = reply->property("linkUrl").toString();
    QVariantMap meta = reply->property("meta").toMap();

    if (!reply->hasError() && reply->statusCode() >= 200 && reply->statusCode() < 300) {
        bb::data::JsonDataAccess jda;
        QString mxcUri = jda.loadFromBuffer(reply->readAll()).toMap().value("content_uri").toString();
        if (!mxcUri.isEmpty()) {
            meta["imageMxc"] = mxcUri;
            qDebug() << "[LINKPREVIEW] Uploaded OG image to Matrix:" << mxcUri;
        }
    }
    saveCachedLinkPreview(linkUrl, meta);
    emit linkPreviewReady(pendingMsgID, meta);

    if (m_matrixSync) {
        m_matrixSync->setCredentials(m_url, m_accessToken, m_beeperAuth->userId());
        m_matrixSync->sendMessage(chatID, pendingMsgID, text, replyToMessageID, buildBeeperLinkPreviews(meta));
    }
}

void Database::onMessageSent() {
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;

    int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() == QNetworkReply::NoError) {
        qDebug() << "[DATABASE] Message sent successfully! Status:" << httpStatus;
        QString messageId = reply->property("pendingMsgID").toString();
        emit messageSentSuccessfully(messageId);
    } else {
        qWarning() << "[DATABASE ERROR] Failed to send message.";
        qWarning() << "  HTTP Status:" << httpStatus;
        qWarning() << "  Error String:" << reply->errorString();


        // Print the error body from the server if available
        QByteArray errorBody = reply->readAll();
        if (!errorBody.isEmpty()) {
            qWarning() << "  Server Response:" << QString::fromUtf8(errorBody);
        }
    }
    reply->deleteLater();
}

void Database::markAllChatsAsRead(const QString &accountID) {
    qDebug() << "[DATABASE] markAllChatsAsRead called for account:" << accountID;
    if (accountID.isEmpty()) return;

    bool changed = false;
    QStringList unreadChatIDs; // Server'a bildirilecek chatID'leri tutacağımız liste

    // --- 1. ADIM: CHATS.DB GÜNCELLEME VE LİSTELEME ---
    QSqlDatabase chatsDb = QSqlDatabase::database("chats_db_conn");
    if (chatsDb.isOpen()) {
        // A. Önce hangi sohbetlerin okunmamış olduğunu bulalım (Server'a bildirmek için)
        QSqlQuery selectQuery(chatsDb);
        selectQuery.prepare("SELECT id FROM chats WHERE accountID = ? AND unreadCount > 0");
        selectQuery.addBindValue(accountID);

        if (selectQuery.exec()) {
            while (selectQuery.next()) {
                unreadChatIDs << selectQuery.value(0).toString();
            }
        }

        // B. Şimdi lokal veri tabanını güncelleyelim
        QSqlQuery query(chatsDb);
        query.prepare("UPDATE chats SET unreadCount = 0 WHERE accountID = ? AND unreadCount > 0");
        query.addBindValue(accountID);

        if (query.exec()) {
            if (query.numRowsAffected() > 0) {
                qDebug() << "[DATABASE] Chat counts reset to 0 for account:" << accountID;
                changed = true;
            }
        }
    }

    // --- 2. ADIM: MESSAGES.DB GÜNCELLEME ---
    QSqlDatabase msgsDb = QSqlDatabase::database("messages_db_conn");
    if (msgsDb.isOpen()) {
        QSqlQuery query(msgsDb);
        query.prepare("UPDATE messages SET isUnread = 0 WHERE accountID = ? AND isUnread = 1");
        query.addBindValue(accountID);

        if (query.exec()) {
            int affected = query.numRowsAffected();
            if (affected > 0) {
                qDebug() << "[DATABASE]" << affected << "messages marked as read for account:" << accountID;
                changed = true;
            }
        }
    }

    // --- 3. ADIM: BİLDİRİM VE TETİKLEYİCİ ---
    if (changed) {

        for (int i = 0; i < unreadChatIDs.size(); ++i) {
            markChatAsRead(accountID, unreadChatIDs.at(i).toUtf8());
        }

        emit dataRefreshRequested();

        // UI tetikleyici dosya yazımı
        QFile refreshFile("/accounts/1000/shared/misc/BerryBeep/ui_refresh_trigger.txt");
        if (refreshFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            refreshFile.write(QByteArray::number(QDateTime::currentMSecsSinceEpoch()));
            refreshFile.close();
        }

        emit chatsUpdated(accountID);
    }
}

static QString normalizeDigitsOnly(const QString &input) {
    QString digits;
    for (int i = 0; i < input.size(); ++i) {
        if (input.at(i).isDigit()) {
            digits.append(input.at(i));
        }
    }
    return digits;
}

static QString turkishFold(const QString &input) {
    QString out;
    out.reserve(input.size());
    for (int i = 0; i < input.size(); ++i) {
        QChar ch = input.at(i);
        ushort u = ch.unicode();
        switch (u) {
            case 0x0130: // İ
            case 0x0131: // ı
            case 'I':
            case 'i':
                out.append(QLatin1Char('i'));
                break;
            case 0x015E: // Ş
            case 0x015F: // ş
                out.append(QLatin1Char('s'));
                break;
            case 0x011E: // Ğ
            case 0x011F: // ğ
                out.append(QLatin1Char('g'));
                break;
            case 0x00DC: // Ü
            case 0x00FC: // ü
                out.append(QLatin1Char('u'));
                break;
            case 0x00D6: // Ö
            case 0x00F6: // ö
                out.append(QLatin1Char('o'));
                break;
            case 0x00C7: // Ç
            case 0x00E7: // ç
                out.append(QLatin1Char('c'));
                break;
            default:
                out.append(ch.toLower());
                break;
        }
    }
    return out;
}

static bool turkishContains(const QString &haystack, const QString &needle) {
    if (needle.isEmpty()) return true;
    if (haystack.isEmpty()) return false;
    return turkishFold(haystack).contains(turkishFold(needle));
}

static QString decodeBasicHtmlEntities(QString s) {
    s.replace("&amp;", "&");
    s.replace("&lt;", "<");
    s.replace("&gt;", ">");
    s.replace("&quot;", "\"");
    s.replace("&#39;", "'");
    s.replace("&apos;", "'");
    return s;
}

static QString bridgeCommandPrefixForAccount(const QString &accountID) {
    QString low = accountID.trimmed().toLower();
    if (low.contains("whatsapp")) return "!wa";
    if (low.contains("telegram")) return "!tg";
    if (low.contains("signal")) return "!signal";
    if (low.contains("instagram")) return "!ig";
    if (low.contains("facebook") || low.contains("messenger") || low == "meta") return "!meta";
    if (low.contains("googlechat") || low.contains("gchat")) return "!gc";
    if (low.contains("gmessages") || low.contains("googlemessages") || low.contains("androidsms")) return "!gm";
    if (low.contains("discord")) return "!discord";
    if (low.contains("slack")) return "!slack";
    if (low.contains("twitter") || low == "x") return "!tw";
    if (low.contains("linkedin")) return "!li";
    if (low.contains("imessage")) return "!im";
    if (low.contains("line")) return "!line";
    if (low.contains("bluesky") || low.contains("bsky")) return "!bsky";
    return QString();
}

QString Database::bridgeBotRoomKeyForAccount(const QString &accountID) const {
    QString low = accountID.trimmed().toLower();
    if (low.contains("whatsapp")) return "bridge_bot_room_e2ee_whatsapp";
    if (low.contains("telegram")) return "bridge_bot_room_e2ee_telegram";
    QString safe = low;
    safe.replace(QRegExp("[^a-z0-9_-]"), "_");
    return "bridge_bot_room_e2ee_" + safe;
}

QString Database::bridgeBotUserIdForAccount(const QString &accountID) const {
    QString low = accountID.trimmed().toLower();
    if (low.isEmpty() || low == "matrix" || low == "beeper") return QString();

    // Self-hosted bridge names keep their exact prefix (e.g. sh-whatsapp -> @sh-whatsappbot:beeper.local)
    if (low.startsWith("sh-")) {
        return "@" + low + "bot:beeper.local";
    }
    if (low.contains("whatsapp")) return "@whatsappbot:beeper.local";
    if (low.contains("telegram")) return "@telegrambot:beeper.local";
    if (low.contains("signal")) return "@signalbot:beeper.local";
    if (low.contains("instagram")) return "@instagrambot:beeper.local";
    if (low.contains("facebook") || low.contains("messenger") || low == "meta") return "@facebookbot:beeper.local";
    if (low.contains("googlechat") || low.contains("gchat")) return "@googlechatbot:beeper.local";
    if (low.contains("gmessages") || low.contains("googlemessages") || low.contains("androidsms")) return "@gmessagesbot:beeper.local";
    if (low.contains("discord")) return "@discordbot:beeper.local";
    if (low.contains("slack")) return "@slackbot:beeper.local";
    if (low.contains("twitter") || low == "x") return "@twitterbot:beeper.local";
    if (low.contains("linkedin")) return "@linkedinbot:beeper.local";
    if (low.contains("bluesky") || low.contains("bsky")) return "@blueskybot:beeper.local";
    if (low.contains("imessage")) return "@imessagebot:beeper.local";
    if (low.contains("line")) return "@linebot:beeper.local";
    if (low.contains("irc") || low.contains("libera") || low.contains("heisenbridge")) return "@heisenbridge:beeper.local";

    // Generic fallback: strip trailing "go" if present (e.g. "redditgo" -> "@redditbot:beeper.local")
    QString base = low;
    if (base.endsWith("go") && base.length() > 3) base.chop(2);
    return "@" + base + "bot:beeper.local";
}

static bool matchesAccountForUserId(const QString &userId, const QString &accountID) {
    if (accountID.isEmpty()) return true;
    QString lowUid = userId.toLower();
    QString lowAcc = accountID.toLower();

    if (lowAcc == "matrix") {
        // Native Matrix users: exclude Beeper bridge ghost accounts
        static const char *bridgePrefixes[] = {
            "@whatsapp_", "@telegram_", "@signal_", "@instagram_", "@facebook_",
            "@meta_", "@discord_", "@slack_", "@twitter_", "@linkedin_",
            "@gmessages_", "@imessage_", "@googlechat_", "@googlevoice_", "@line_"
        };
        for (int i = 0; i < (int)(sizeof(bridgePrefixes) / sizeof(bridgePrefixes[0])); ++i) {
            if (lowUid.startsWith(QLatin1String(bridgePrefixes[i]))) {
                return false;
            }
        }
        if (lowUid.endsWith(":beeper.local") && lowUid.contains("_")) {
            return false;
        }
        return true;
    }

    if (lowUid.startsWith("@" + lowAcc + "_") || lowUid.contains("_" + lowAcc + "_")) {
        return true;
    }
    if (lowAcc == "facebook" && lowUid.startsWith("@meta_")) return true;
    if (lowAcc == "instagram" && lowUid.startsWith("@meta_")) return true;

    int usIdx = lowAcc.indexOf('_');
    if (usIdx > 0) {
        QString baseAcc = lowAcc.left(usIdx);
        if (lowUid.startsWith("@" + baseAcc + "_")) return true;
    }
    return false;
}

static QString extractPhoneFromMatrixUserId(const QString &userId) {
    if (!userId.startsWith("@")) return QString();
    int usIdx = userId.indexOf('_');
    int colonIdx = userId.indexOf(':');
    if (usIdx == -1 || colonIdx == -1 || colonIdx <= usIdx + 1) return QString();
    QString mid = userId.mid(usIdx + 1, colonIdx - (usIdx + 1));
    if (mid.size() < 7) return QString();
    for (int i = 0; i < mid.size(); ++i) {
        if (!mid.at(i).isDigit()) return QString();
    }
    return "+" + mid;
}

QString Database::normalizePhoneE164(const QString &rawPhone) const {
    QString trimmed = rawPhone.trimmed();
    if (trimmed.isEmpty()) return QString();

    bool hasPlus = trimmed.startsWith("+");
    QString digits = normalizeDigitsOnly(trimmed);
    if (digits.isEmpty()) return QString();

    if (!hasPlus && digits.startsWith("00") && digits.size() > 2) {
        digits = digits.mid(2);
        hasPlus = true;
    }

    if (hasPlus) {
        if (digits.size() < 7 || digits.size() > 15) return QString();
        return "+" + digits;
    }

    // Detect user's own country code from saved WhatsApp/Telegram login phone (e.g. "+905...")
    QString userCC;
    QString ownWa = m_settings.value("network_mapping/whatsapp_loginID").toString().trimmed();
    QString ownTg = m_settings.value("network_mapping/telegram_loginID").toString().trimmed();
    QString ownPhone = ownWa.startsWith("+") ? ownWa : (ownTg.startsWith("+") ? ownTg : QString());
    if (!ownPhone.isEmpty()) {
        QString ownDigits = normalizeDigitsOnly(ownPhone);
        if (ownDigits.startsWith("1") && ownDigits.size() == 11) userCC = "1";
        else if (ownDigits.startsWith("7") && ownDigits.size() == 11) userCC = "7";
        else if (ownDigits.size() >= 11) userCC = ownDigits.left(2);
    }

    // Local format with leading 0 (e.g. 05321234567 -> +905321234567)
    if (digits.startsWith("0") && digits.size() >= 10 && digits.size() <= 11 && !userCC.isEmpty()) {
        return "+" + userCC + digits.mid(1);
    }
    // 10-digit local Turkish mobile without leading 0 (e.g. 5321234567 -> +905321234567)
    if (digits.size() == 10 && userCC == "90" && digits.startsWith("5")) {
        return "+90" + digits;
    }
    // Already includes country code without '+' (e.g. 905321234567)
    if (digits.size() >= 10 && digits.size() <= 15) {
        return "+" + digits;
    }

    return QString();
}

QString Database::searchChatByPhone(const QString &searchTerm, const QString &accID, const QString &contactName) {
    Q_UNUSED(contactName);
    QString trimmed = searchTerm.trimmed();
    if (trimmed.isEmpty()) return "";

    QSqlDatabase db = QSqlDatabase::database("chats_db_conn");
    if (!db.isOpen()) {
        if (!db.open()) return "";
    }

    bool isMatrixId = trimmed.startsWith("@") && trimmed.contains(":");
    bool isEmail = !isMatrixId && trimmed.contains("@");
    QString targetE164 = (!isMatrixId && !isEmail) ? normalizePhoneE164(trimmed) : QString();

    if (!isMatrixId && !isEmail && targetE164.isEmpty()) {
        return "";
    }

    QString sql = "SELECT id, participants_json FROM chats WHERE type = 'single'";
    if (!accID.isEmpty()) {
        sql += " AND accountID = ?";
    }

    QSqlQuery query(db);
    query.prepare(sql);
    if (!accID.isEmpty()) {
        query.addBindValue(accID);
    }

    bb::data::JsonDataAccess jda;
    QString selfUserId = m_beeperAuth ? m_beeperAuth->userId() : QString();

    if (query.exec()) {
        while (query.next()) {
            QString chatID = query.value(0).toString();
            QString participantsJson = query.value(1).toString();
            if (participantsJson.isEmpty()) continue;

            QVariantMap pObj = jda.loadFromBuffer(participantsJson.toUtf8()).toMap();
            QVariantList pItems = pObj.value("items").toList();

            for (int i = 0; i < pItems.size(); ++i) {
                QVariantMap p = pItems.at(i).toMap();
                QString pId = p.value("id").toString().trimmed();
                bool isSelf = p.value("isSelf").toBool() || (!selfUserId.isEmpty() && pId.compare(selfUserId, Qt::CaseInsensitive) == 0);
                if (isSelf || pId.contains("bot:", Qt::CaseInsensitive)) continue;

                if (isMatrixId) {
                    if (pId.compare(trimmed, Qt::CaseInsensitive) == 0) {
                        qDebug() << "[SEARCH] Exact Matrix ID match ChatID:" << chatID;
                        return chatID;
                    }
                } else if (isEmail) {
                    QString pEmail = p.value("email").toString().trimmed();
                    if (!pEmail.isEmpty() && pEmail.compare(trimmed, Qt::CaseInsensitive) == 0) {
                        qDebug() << "[SEARCH] Exact email match ChatID:" << chatID;
                        return chatID;
                    }
                } else if (!targetE164.isEmpty()) {
                    // Exact E.164 phone comparison only — LID/unmatched numbers go to E2EE bridge bot start-chat
                    // which always resolves the exact real bridged WhatsApp/Telegram/etc. portal room.
                    QString pPhoneFromId = extractPhoneFromMatrixUserId(pId);
                    QString pPhoneField = p.value("phoneNumber").toString().trimmed();
                    if (!pPhoneFromId.isEmpty() && normalizePhoneE164(pPhoneFromId) == targetE164) {
                        qDebug() << "[SEARCH] Exact E.164 match (from Matrix ID) ChatID:" << chatID << "E164:" << targetE164;
                        return chatID;
                    }
                    if (!pPhoneField.isEmpty() && normalizePhoneE164(pPhoneField) == targetE164) {
                        qDebug() << "[SEARCH] Exact E.164 match (from phoneNumber) ChatID:" << chatID << "E164:" << targetE164;
                        return chatID;
                    }
                }
            }
        }
    } else {
        qWarning() << "[SEARCH] searchChatByPhone DB error:" << query.lastError().text();
    }

    return "";
}

QString Database::findMetaAiChatId(const QString &accountID) {
    QSqlDatabase db = QSqlDatabase::database("chats_db_conn");
    if (!db.isOpen()) return "";

    QSqlQuery q(db);
    q.prepare("SELECT id FROM chats WHERE accountID = ? AND ("
              "participants_json LIKE '%bot-867051314767696%' OR "
              "participants_json LIKE '%13135550002%' OR "
              "LOWER(title) = 'meta ai') "
              "ORDER BY lastActivity DESC LIMIT 1");
    q.addBindValue(accountID);
    if (q.exec() && q.next()) {
        return q.value(0).toString();
    }
    return "";
}

QVariantList Database::getDeviceContacts(const QString &userFilter) {
    QVariantList combinedContacts;
    ContactService contactService;
    QVariantList contactsList;
    QList<Contact> contacts;

    if (userFilter.isEmpty()) {
        // No filter has been specified, so just list all contacts
        ContactListFilters filter;
        contacts = contactService.contacts(filter);
    } else {
        // Use the entered filter string as search value
        ContactSearchFilters filter;
        filter.setSearchValue(userFilter);
        contacts = contactService.searchContacts(filter);
    }

    //qDebug()<<"contacts: "<<contacts.size();

    foreach (const Contact &idContact, contacts) {
        // 2. ADIM: Detayları çek
        const Contact contact = contactService.contactDetails(idContact.id());

        // 3. ADIM: İsim ayıklama
        QString display = (contact.firstName() + " " + contact.lastName()).trimmed();
        if (display.isEmpty()) {
            display = contact.displayName();
        }

        QVariantMap entry;
        entry["displayName"] = display;

        // --- NUMARALARI EKLEME ---
        QStringList phoneNumbers;
        QList<ContactAttribute> attrs = contact.phoneNumbers();

        foreach (const ContactAttribute &attr, attrs) {
            if (!attr.value().isEmpty()) {
                phoneNumbers.append(attr.value());
            }
        }
        entry["number"] = phoneNumbers;

        // --- E-POSTA BİLGİLERİNİ EKLEME ---
        QStringList emails;
        QList<ContactAttribute> emailAttrs = contact.emails();

        foreach (const ContactAttribute &attr, emailAttrs) {
            if (!attr.value().isEmpty()) {
                emails.append(attr.value()); // Sadece e-posta metnini listeye ekle
            }
        }
        entry["emails"] = emails; // QML tarafında bu anahtar ile çağrılacak
        QString photoPath = contact.smallPhotoFilepath();
        if (!photoPath.isEmpty() && QFile::exists(photoPath)) {
            entry["avatarUrl"] = "file://" + photoPath;
        } else {
            entry["avatarUrl"] = "";
        }
        entry["type"] = "single";
        entry["network"] = "local";
        // ---------------------------------------
        combinedContacts.append(entry);
    }

    qDebug() << "!!! [DEBUG] Listelenen toplam isimli kisi:" << combinedContacts.size();
    return combinedContacts;
}

QString Database::exportContactToVcf(int contactId) {
    if (contactId <= 0) return "";

    ContactService contactService;
    QByteArray vcardData = contactService.contactToVCard(contactId);
    if (vcardData.isEmpty()) {
        qWarning() << "[DATABASE] contactToVCard returned empty for contactId:" << contactId;
        return "";
    }

    const Contact contact = contactService.contactDetails(contactId);
    QString display = (contact.firstName() + " " + contact.lastName()).trimmed();
    if (display.isEmpty()) {
        display = contact.displayName().trimmed();
    }
    if (display.isEmpty()) {
        display = "Contact_" + QString::number(contactId);
    }

    // Sanitize filename
    QString safeName = display;
    safeName.replace(QRegExp("[\\\\/:*?\"<>|]"), "_");
    safeName = safeName.simplified();
    if (safeName.isEmpty()) safeName = "Contact_" + QString::number(contactId);

    QString dirPath = "/accounts/1000/shared/misc/BerryBeep/files";
    QDir dir(dirPath);
    if (!dir.exists()) {
        dir.mkpath(".");
    }

    QString outPath = dirPath + "/" + safeName + ".vcf";
    QFile file(outPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        qWarning() << "[DATABASE] Failed to write vCard file:" << outPath << file.errorString();
        return "";
    }
    file.write(vcardData);
    file.close();

    qDebug() << "[DATABASE] Exported contact vCard:" << outPath << "bytes:" << vcardData.size();
    return outPath;
}

// Database.cpp içinde
bool Database::initContext() {
    QDir().mkpath("/accounts/1000/shared/misc/BerryBeep");
    bool messagesSuccess = false;
    bool chatsSuccess = false;
    bool contactsSuccess = false;

    // 1. MESSAGES KANALI
    if (QSqlDatabase::contains("messages_db_conn")) {
        {
            QSqlDatabase oldDb = QSqlDatabase::database("messages_db_conn");
            oldDb.close();
        }
        QSqlDatabase::removeDatabase("messages_db_conn");
    }

    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "messages_db_conn");
        db.setDatabaseName("/accounts/1000/shared/misc/BerryBeep/messages.db");
        if (!db.open()) {
            qCritical() << "[CRITICAL] Messages dosyası acilamadi:" << db.lastError().text();
            return false;
        }

        QSqlQuery q(db);
        q.exec("PRAGMA journal_mode=WAL;");
        q.exec("PRAGMA synchronous=NORMAL;");
        q.exec("PRAGMA busy_timeout=5000;"); // Service tarafıyla yarış durumunu (Race Condition) engellemek için

        messagesSuccess = q.exec(
            "CREATE TABLE IF NOT EXISTS messages ("
            "id TEXT PRIMARY KEY, "
            "chatID TEXT, "
            "accountID TEXT, "
            "senderID TEXT, "
            "senderName TEXT, "
            "timestamp TEXT, "
            "sortKey TEXT, "
            "type TEXT, "
            "text TEXT, "
            "isSender INTEGER, "
            "isUnread INTEGER, "
            "attachments TEXT, "
            "reactions TEXT, "
            "editedTimestamp TEXT, "
            "isDeleted INTEGER, "
            "linkedMessageID TEXT, "
            "mentions TEXT, "
            "seen TEXT"
            ")"
        );

        if (!messagesSuccess) {
            qWarning() << "Messages tablosu olusturulamadi:" << q.lastError().text();
        } else {
            qDebug() << "Messages tablosu başarıyla hazırlandı.";
        }
    }

    // 2. CHATS KANALI
    if (QSqlDatabase::contains("chats_db_conn")) {
        {
            QSqlDatabase oldDb = QSqlDatabase::database("chats_db_conn");
            oldDb.close();
        }
        QSqlDatabase::removeDatabase("chats_db_conn");
    }

    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "chats_db_conn");
        db.setDatabaseName("/accounts/1000/shared/misc/BerryBeep/chats.db");
        if (!db.open()) {
            qCritical() << "[CRITICAL] Chats dosyası acilamadi:" << db.lastError().text();
            return false;
        }
        QSqlQuery q(db);
        q.exec("PRAGMA journal_mode=WAL;");
        q.exec("PRAGMA synchronous=NORMAL;");
        q.exec("PRAGMA busy_timeout=5000;");

        QString createTable = "CREATE TABLE IF NOT EXISTS chats ("
                              "id TEXT PRIMARY KEY, "
                              "localChatID TEXT, "
                              "accountID TEXT, "
                              "network TEXT, "
                              "title TEXT, "
                              "description TEXT, "
                              "imgURL TEXT, "
                              "type TEXT, "
                              "isReadOnly INTEGER, "
                              "lastActivity TEXT, "
                              "unreadCount INTEGER, "
                              "unreadMentionsCount INTEGER, "
                              "lastReadMessageSortKey TEXT, "
                              "draft TEXT, "
                              "reminder TEXT, "
                              "snooze TEXT, "
                              "isArchived INTEGER, "
                              "isMarkedUnread INTEGER, "
                              "isMuted INTEGER, "
                              "isPinned INTEGER, "
                              "isLowPriority INTEGER, "
                              "messageExpirySeconds INTEGER, "
                              "participants_json TEXT, "
                              "capabilities_json TEXT, "
                              "preview_json TEXT)";

        chatsSuccess = q.exec(createTable);

        if (!chatsSuccess) {
            qCritical() << "Chats Tablo Olusturma Hatasi:" << q.lastError().text();
        } else {
            qDebug() << "Chats tablosu başarıyla hazırlandı.";
            // Purge ONLY cached bridge bot management rooms (never real DM portals, which also include the bridge bot as a 3rd member!)
            QSettings botSettings;
            QStringList allKeys = botSettings.allKeys();
            for (int ki = 0; ki < allKeys.size(); ++ki) {
                if (allKeys.at(ki).startsWith("bridge_bot_room_")) {
                    QString botRoomId = botSettings.value(allKeys.at(ki)).toString().trimmed();
                    if (!botRoomId.isEmpty()) {
                        QSqlQuery delQ(db);
                        delQ.prepare("DELETE FROM chats WHERE id = ?");
                        delQ.addBindValue(botRoomId);
                        delQ.exec();
                    }
                }
            }
            // Fix WhatsApp Meta AI room title if mautrix-whatsapp saved it as "Unknown user"
            q.exec("UPDATE chats SET title = 'Meta AI' WHERE (LOWER(title) = 'unknown user' OR title = '') "
                   "AND (participants_json LIKE '%bot-867051314767696%' OR participants_json LIKE '%13135550002%')");
        }
    }

    // 3. CONTACTS
        if (QSqlDatabase::contains("contacts_db_conn")) {
            {
                QSqlDatabase oldDb = QSqlDatabase::database("contacts_db_conn");
                oldDb.close();
            }
            QSqlDatabase::removeDatabase("contacts_db_conn");
        }

        {
            QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "contacts_db_conn");
            db.setDatabaseName("/accounts/1000/shared/misc/BerryBeep/contacts.db");
            if (!db.open()) {
                qCritical() << "[CRITICAL] Contacts dosyası acilamadi:" << db.lastError().text();
                return false;
            }
            QSqlQuery q(db);
            q.exec("PRAGMA journal_mode=WAL;");
            q.exec("PRAGMA synchronous=NORMAL;");
            q.exec("PRAGMA busy_timeout=5000;");

            QString createTable = "CREATE TABLE IF NOT EXISTS contacts ("
                                  "id TEXT PRIMARY KEY, "
                                  "cannotMessage INTEGER, "
                                  "accountID TEXT, "
                                  "email TEXT, "
                                  "fullName TEXT, "
                                  "imgURL TEXT, "
                                  "isSelf INTEGER, "
                                  "phoneNumber TEXT, "
                                  "username TEXT)";

            contactsSuccess = q.exec(createTable);

            if (!contactsSuccess) {
                qCritical() << "Contacts Tablo Olusturma Hatasi:" << q.lastError().text();
            } else {
                qDebug() << "Contacts tablosu başarıyla hazırlandı.";
            }
        }

    // Sadece bağlantıların açık olmasını değil, tabloların da başarıyla kurulduğunu garanti ediyoruz
    return messagesSuccess && chatsSuccess && contactsSuccess;
}

Q_INVOKABLE void Database::setMute(const QString &chatID, bool value) {
    qDebug() << "[DATABASE] setMute called for chat:" << chatID << "Value:" << value;

    if (chatID.isEmpty()) return;

    // 1. ADIM: Kalıcı bağlantıyı al
    QSqlDatabase db = QSqlDatabase::database("chats_db_conn");

    if (!db.isOpen()) {
        qWarning() << "[DATABASE] chats_db_conn is not open!";
        if (!db.open()) return;
    }

    // 2. ADIM: Sorguyu hazırla ve çalıştır
    // SQLite'da boolean değerleri 1 veya 0 olarak sakladığımız için dönüşümü yapıyoruz.
    QSqlQuery query(db);
    query.prepare("UPDATE chats SET isMuted = ? WHERE id = ?");
    query.addBindValue(value ? 1 : 0);
    query.addBindValue(chatID);

    if (query.exec()) {
        // Eğer en az bir satır güncellendiyse (yani chat bulunduysa) sinyal gönder
        if (query.numRowsAffected() > 0) {
            qDebug() << "[DATABASE] Chat mute status updated in DB.";

            // UI tarafındaki modelleri yenilemek için sinyal gönder
            emit dataRefreshRequested();

            // 3. ADIM: Cross-process tetikleyici (Servis tarafı için)
            // Servis'in bu değişikliği algılayıp gerekirse bildirimleri susturması sağlanır.
            QFile refreshFile("/accounts/1000/shared/misc/BerryBeep/ui_refresh_trigger.txt");
            if (refreshFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                refreshFile.write(QByteArray::number(QDateTime::currentMSecsSinceEpoch()));
                refreshFile.close();
            }
        } else {
            qWarning() << "[DATABASE] No chat found with ID:" << chatID;
        }
    } else {
        qWarning() << "[DATABASE] setMute update failed:" << query.lastError().text();
    }
}

QString Database::formatMessageLinks(const QString& rawText) {
    if (rawText.isEmpty()) return "";

    QString formattedText = rawText;

    // 1. ADIM: JSON İçeriğini Ayıkla
    if (formattedText.trimmed().startsWith("{")) {
        bb::data::JsonDataAccess jda;
        QVariant jsonVar = jda.loadFromBuffer(formattedText);
        if (!jda.hasError() && jsonVar.canConvert<QVariantMap>()) {
            QVariantMap msgMap = jsonVar.toMap();
            if (msgMap.contains("text")) {
                formattedText = msgMap["text"].toString();
            }
        }
    }

    // 2. ADIM: Çifte ve Tekli HTML Escape'leri Çöz
    formattedText.replace("&amp;lt;", "<").replace("&amp;gt;", ">")
                 .replace("&amp;quot;", "\"").replace("&amp;amp;", "&");
    formattedText.replace("&lt;", "<").replace("&gt;", ">")
                 .replace("&quot;", "\"").replace("&nbsp;", " ")
                 .replace("&#39;", "'").replace("&#x27;", "'").replace("&apos;", "'");
    formattedText.replace("&amp;", "&");

    // 3. ADIM: Satır Atlamalarını Standartlaştır
    formattedText.replace("@@BRTAGPLACEHOLDER@@", "\n");
    formattedText.replace("##BRTAG##", "\n");
    formattedText.replace("##BR_TAG##", "\n");
    formattedText.replace("</p>", "\n");
    formattedText.replace("<br>", "\n");
    formattedText.replace("<br/>", "\n");

    QString bulletPoint = QString("\n") + QChar(0x2022) + " ";
    formattedText.replace("<li>", bulletPoint);
    formattedText.replace("</li>", "");
    formattedText.replace("<ul>", "");
    formattedText.replace("</ul>", "\n");

    formattedText.replace(QRegExp("[\r\n]+</code>"), "</code>");

    // 4. ADIM: HTML Etiketlerini ve Monospace Yapılarını Korumaya Al
    formattedText.replace(QRegExp("<h[1-6][^>]*>", Qt::CaseInsensitive), "@@BOLD_S@@");
    formattedText.replace(QRegExp("</h[1-6]>", Qt::CaseInsensitive), "@@BOLD_E@@\n");
    formattedText.replace("<strong>", "@@BOLD_S@@").replace("</strong>", "@@BOLD_E@@");
    formattedText.replace("<b>", "@@BOLD_S@@").replace("</b>", "@@BOLD_E@@");
    formattedText.replace("<em>", "@@ITALIC_S@@").replace("</em>", "@@ITALIC_E@@");
    formattedText.replace("<i>", "@@ITALIC_S@@").replace("</i>", "@@ITALIC_E@@");

    // A) Beeper/Matrix Çok Satırlı Bloklar: <pre><code> ve </code></pre> kombinasyonlarını yakala
    QRegExp preCodeOpen("<pre[^>]*>\\s*<code[^>]*>", Qt::CaseInsensitive);
    formattedText.replace(preCodeOpen, "@@CODE_MULTI_S@@");

    QRegExp preCodeClose("</code>\\s*</pre>", Qt::CaseInsensitive);
    formattedText.replace(preCodeClose, "@@CODE_MULTI_E@@");

    // B) Yalın <pre> ve </pre> etiketlerini yakala
    QRegExp preOpen("<pre[^>]*>", Qt::CaseInsensitive);
    formattedText.replace(preOpen, "@@CODE_MULTI_S@@");
    formattedText.replace("</pre>", "@@CODE_MULTI_E@@", Qt::CaseInsensitive);

    // C) Kalan tüm tekli <code> ve </code> etiketlerini yakala (Inline Monospace)
    QRegExp codeOpen("<code[^>]*>", Qt::CaseInsensitive);
    formattedText.replace(codeOpen, "@@CODE_INLINE_S@@");
    formattedText.replace("</code>", "@@CODE_INLINE_E@@", Qt::CaseInsensitive);

    // Beeper / Matrix <del> ve <s> Etiketlerini Korumaya Al
    QRegExp delOpen("<del[^>]*>", Qt::CaseInsensitive);
    formattedText.replace(delOpen, "@@DEL_S@@");
    formattedText.replace("</del>", "@@DEL_E@@", Qt::CaseInsensitive);

    QRegExp sOpen("<s[^>]*>", Qt::CaseInsensitive);
    formattedText.replace(sOpen, "@@DEL_S@@");
    formattedText.replace("</s>", "@@DEL_E@@", Qt::CaseInsensitive);

    // 5. ADIM: Kalan İstenmeyen Tüm HTML Etiketlerini Temizle
    QRegExp htmlTags("<[^>]+>");
    htmlTags.setMinimal(true);
    formattedText.replace(htmlTags, "");

    // 6. ADIM: Link Tespiti ve Koruma
    QRegExp urlRegex("((?:https?|ftp)://[-a-zA-Z0-9$_.+!*'(),;:?%#=/@&~]+)|(www\\.[-a-zA-Z0-9$_.+!*'(),;:?%#=/@&~]+)");
    QStringList protectedUrls;
    int urlIndex = 0;
    int pos = 0;

    while ((pos = urlRegex.indexIn(formattedText, pos)) != -1) {
        QString detectedUrl = urlRegex.cap(1).isEmpty() ? urlRegex.cap(2) : urlRegex.cap(1);
        while (!detectedUrl.isEmpty() && (detectedUrl.endsWith('.') || detectedUrl.endsWith(',') || detectedUrl.endsWith(';'))) {
            detectedUrl.chop(1);
        }
        QString hrefUrl = detectedUrl.startsWith("www.") ? "http://" + detectedUrl : detectedUrl;
        QString htmlHref = hrefUrl;
        htmlHref.replace("&", "&amp;");
        QString displayText = detectedUrl;
        displayText.replace("&", "&amp;");
        QString linkTag = QString("<a href=\"%1\">%2</a>").arg(htmlHref).arg(displayText);
        QString placeholder = QString("@@URLTAG%1@@").arg(urlIndex++);
        protectedUrls.append(linkTag);
        formattedText.replace(pos, detectedUrl.length(), placeholder);
        pos += placeholder.length();
    }


    // 7. ADIM: HTML ve Markdown Dönüştürmeleri
    formattedText.replace("@@BOLD_S@@", "<b>").replace("@@BOLD_E@@", "</b>");
    formattedText.replace("@@ITALIC_S@@", "<i>").replace("@@ITALIC_E@@", "</i>");

    // Çok satırlı (Triple): Arka plan yok, sadece monospace font
    formattedText.replace("@@CODE_MULTI_S@@", "<span style=\"font-family:monospace;\">");
    formattedText.replace("@@CODE_MULTI_E@@", "</span>");

    // Satır içi (Single): Saydam arka plan var
    formattedText.replace("@@CODE_INLINE_S@@", "<span style=\"font-family:monospace; background-color:rgba(0,0,0,0.12);\">");
    formattedText.replace("@@CODE_INLINE_E@@", "</span>");

    formattedText.replace("@@DEL_S@@", "<span style=\"text-decoration: line-through;\">").replace("@@DEL_E@@", "</span>");

    // Ham Markdown Backtick Dönüşümleri (HTML formatted_body olmayan düz metinler için)
    QRegExp codeBlockTriple("```([^`]+)```");
    codeBlockTriple.setMinimal(true);
    formattedText.replace(codeBlockTriple, "<span style=\"font-family:monospace;\">\\1</span>");

    QRegExp codeBlockSingle("`([^`\\n]+)`");
    codeBlockSingle.setMinimal(true);
    formattedText.replace(codeBlockSingle, "<span style=\"font-family:monospace; background-color:rgba(0,0,0,0.12);\">\\1</span>");

    // Bold / İtalik Markdown
    QRegExp boldDouble("\\*\\*([^\\*]+)\\*\\*");
    boldDouble.setMinimal(true);
    formattedText.replace(boldDouble, "<b>\\1</b>");

    QRegExp boldSingle("\\*([^\\*]+)\\*");
    boldSingle.setMinimal(true);
    formattedText.replace(boldSingle, "<b>\\1</b>");

    QRegExp italicReg("_([^_]+)_");
    italicReg.setMinimal(true);
    formattedText.replace(italicReg, "<i>\\1</i>");

    // Üstü Çizili (Strikethrough) - Qt 4.8 Cascades Uyumlu
    QRegExp strikeReg("~([^~\\n]+)~");
    strikeReg.setMinimal(true);
    formattedText.replace(strikeReg, "<span style=\"text-decoration: line-through;\">\\1</span>");

    formattedText.replace("&", "&amp;");

    // 8. ADIM: Korunan Linkleri ve Satır Atlamalarını Geri Yükle
    for (int i = 0; i < protectedUrls.size(); ++i) {
        QString placeholder = QString("@@URLTAG%1@@").arg(i);
        formattedText.replace(placeholder, protectedUrls.at(i));
    }

    QRegExp multipleNewlines("\\n{3,}");
    formattedText.replace(multipleNewlines, "\n\n");
    formattedText.replace("\n", "<br/>");

    return "<font face=\"Slate Pro\">" + formattedText + "</font>";
}


QString Database::convertToPlainText(const QString& rawText) {
    QString plainText = rawText;

    // 1. JSON Ayıkla
    if (plainText.trimmed().startsWith("{")) {
        bb::data::JsonDataAccess jda;
        QVariant jsonVar = jda.loadFromBuffer(plainText);
        if (!jda.hasError() && jsonVar.canConvert<QVariantMap>()) {
            QVariantMap msgMap = jsonVar.toMap();
            if (msgMap.contains("text")) {
                plainText = msgMap["text"].toString();
            }
        }
    }

    // 2. HTML Etiketlerini Kaldır (<...>)
    plainText.remove(QRegExp("<[^>]*>"));

    // 3. Markdown Karakterlerini Kaldır
    // ``` kod işaretlerini sil
    plainText.replace("```", "");
    // Kalın ve İtalik işaretçilerini (*, **, _) sil
    plainText.remove("*").remove("_");

    // 4. HTML Escape Karakterlerini Geri Çevir
    plainText.replace("&amp;", "&").replace("&lt;", "<").replace("&gt;", ">").replace("&quot;", "\"")
             .replace("&#39;", "'").replace("&#x27;", "'").replace("&apos;", "'");

    // 5. Satır Atlamalarını Boşluğa Çevir (Opsiyonel: Tek satır önizleme için)
    plainText.replace("\n", " ").replace("<br/>", " ").replace("<br>", " ");

    return plainText.trimmed();
}

void Database::copyToClipboard(const QString& text) {
    bb::system::Clipboard clipboard;
    clipboard.clear();

    // 1. HTML Desteklemeyen yerler için temiz düz metin (Etiketlerden arındırılmış)
    QString plainText = text;
    plainText.remove(QRegExp("<[^>]*>")); // HTML taglarını temizler
    clipboard.insert("text/plain", plainText.toUtf8());

    // 2. HTML Destekleyen zengin metin alanları için biçimlendirilmiş metin
    clipboard.insert("text/html", text.toUtf8());
}

void Database::saveCredentials(const QString &key, const QString &value) {
    if(key=="serverUrl"){
        m_url = value;
    }
    else if(key=="accessToken"){
        m_accessToken = value;
    }

    QSettings settings;
    settings.setValue(key, value);
    settings.sync();

    bb::system::InvokeRequest request;
    request.setTarget("com.example.BerryBeepUIService");
    request.setAction("com.example.BerryBeepUIService.CRED_UPDATE");
    m_invokeManager->invoke(request);
}

QString Database::getCredentials(const QString &key, const QString &defaultValue) {
    QSettings settings;
    return settings.value(key, defaultValue).toString();
}

void Database::startEmailLogin(const QString &email) {
    if (m_beeperAuth) {
        m_beeperAuth->startEmailLogin(email);
    }
}

void Database::verifyEmailCode(const QString &code) {
    if (m_beeperAuth) {
        m_beeperAuth->verifyEmailCode(code);
    }
}

void Database::logoutBeeper() {
    if (m_beeperAuth) {
        m_beeperAuth->logout();
    }
    m_accessToken.clear();
    bb::system::InvokeRequest request;
    request.setTarget("com.example.BerryBeepUIService");
    request.setAction("com.example.BerryBeepUIService.CRED_UPDATE");
    m_invokeManager->invoke(request);
}

bool Database::isBeeperLoggedIn() const {
    return m_beeperAuth ? m_beeperAuth->isLoggedIn() : false;
}

QString Database::getBeeperUserId() const {
    return m_beeperAuth ? m_beeperAuth->userId() : QString();
}

QString Database::getBeeperEmail() const {
    return m_beeperAuth ? m_beeperAuth->email() : QString();
}

void Database::onBeeperLoginSucceeded(const QString &userId, const QString &deviceId, const QString &homeserver, const QString &accessToken) {
    m_url = homeserver;
    m_accessToken = accessToken;
    if (m_matrixCrypto) {
        m_matrixCrypto->setCredentials(homeserver, accessToken, userId);
    }
    if (m_matrixSync) {
        m_matrixSync->setCredentials(homeserver, accessToken, userId);
    }

    bb::system::InvokeRequest request;
    request.setTarget("com.example.BerryBeepUIService");
    request.setAction("com.example.BerryBeepUIService.CRED_UPDATE");
    m_invokeManager->invoke(request);

    emit beeperLoginSucceeded(userId, deviceId);
}

void Database::unlockRecoveryKey(const QString &recoveryKey) {
    qDebug() << "[DATABASE] unlockRecoveryKey called, len:" << recoveryKey.trimmed().length();
    if (!m_matrixCrypto) return;
    m_matrixCrypto->setCredentials(m_url, m_accessToken, m_beeperAuth->userId());
    m_matrixCrypto->unlockAndRestoreBackup(recoveryKey);
}

bool Database::isCryptoUnlocked() const {
    return m_matrixCrypto ? m_matrixCrypto->isUnlocked() : false;
}

void Database::createChat(const QString& accountID, const QString& participantID, const QString& chatType, const QString& avatar)
{
    Q_UNUSED(chatType);

    if (m_accessToken.isEmpty() || !m_modernHttp) {
        emit chatCreatedError(401, "Not signed in to Matrix.");
        return;
    }

    QString trimmedId = participantID.trimmed();
    QString lowAcc = accountID.toLower();

    // 1. Direct native Matrix user ID (@user:server) — NEVER use raw createRoom for :beeper.local bridge ghosts!
    bool isBridgeGhostMxid = trimmedId.startsWith("@") && trimmedId.endsWith(":beeper.local", Qt::CaseInsensitive);
    if (trimmedId.startsWith("@") && trimmedId.contains(":") && !isBridgeGhostMxid) {
        QString base = m_url.isEmpty() ? QString("https://matrix.beeper.com") : m_url;
        while (base.endsWith('/')) base.chop(1);
        QUrl url(base + "/_matrix/client/v3/createRoom");

        QMap<QString, QString> headers;
        headers["Authorization"] = "Bearer " + m_accessToken;
        headers["Content-Type"] = "application/json";
        headers["Accept"] = "application/json";

        QVariantMap payload;
        payload["is_direct"] = true;
        payload["preset"] = "trusted_private_chat";
        QVariantList inviteList;
        inviteList.append(trimmedId);
        payload["invite"] = inviteList;

        QByteArray jsonPayload;
        bb::data::JsonDataAccess jda;
        jda.saveToBuffer(payload, &jsonPayload);

        qDebug() << "[DATABASE] Creating Matrix DM room with:" << trimmedId;
        ModernHttpReply* reply = m_modernHttp->post(url, jsonPayload, headers, 20);
        reply->setProperty("avatar", avatar);
        reply->setProperty("accountID", accountID);
        reply->setProperty("targetMxid", trimmedId);
        connect(reply, SIGNAL(finished()), this, SLOT(onCreateChatFinished()));
        return;
    }

    // 2. Bridged network identifier (phone number, @username, or :beeper.local ghost MXID):
    //    Use the network's E2EE bridge bot ("!wa start-chat <identifier>") — never create unbridged Matrix rooms!
    QString botUserId = bridgeBotUserIdForAccount(accountID);
    if (!botUserId.isEmpty()) {
        bool isWhatsApp = lowAcc.contains("whatsapp");
        bool isTelegram = lowAcc.contains("telegram");
        bool isSignal = lowAcc.contains("signal");
        bool isSms = lowAcc.contains("gmessages") || lowAcc.contains("androidsms") || lowAcc.contains("imessage");

        QString resolvedIdentifier = trimmedId;
        if (isBridgeGhostMxid) {
            // Extract remote ID after first '_' before ':' (e.g. @whatsapp_lid-12345:beeper.local -> lid-12345,
            // @whatsapp_905536308001:beeper.local -> +905536308001)
            int usIdx = trimmedId.indexOf('_');
            int colonIdx = trimmedId.indexOf(':');
            if (usIdx != -1 && colonIdx > usIdx + 1) {
                QString rawRemote = trimmedId.mid(usIdx + 1, colonIdx - (usIdx + 1));
                QString onlyDigits = normalizeDigitsOnly(rawRemote);
                if (!onlyDigits.isEmpty() && onlyDigits.size() == rawRemote.size() && onlyDigits.size() >= 7 &&
                    (isWhatsApp || isSignal || isSms)) {
                    resolvedIdentifier = "+" + onlyDigits;
                } else {
                    resolvedIdentifier = rawRemote;
                }
            }
        } else if ((isWhatsApp || isSignal || isSms || (isTelegram && !trimmedId.startsWith("@"))) && !trimmedId.contains("@")) {
            QString e164 = normalizePhoneE164(trimmedId);
            if (!e164.isEmpty()) resolvedIdentifier = e164;
        }

        if (resolvedIdentifier.isEmpty()) {
            emit chatCreatedError(400, "Invalid contact identifier: " + trimmedId);
            return;
        }

        m_bridgePollTimer->stop();
        m_pendingBridgeChat = PendingBridgeChat();
        m_pendingBridgeChat.accountID = accountID;
        m_pendingBridgeChat.botUserId = botUserId;
        m_pendingBridgeChat.identifier = resolvedIdentifier;
        m_pendingBridgeChat.avatar = avatar;
        m_pendingBridgeChat.commandUsed = "start-chat";
        m_pendingBridgeChat.active = true;

        QString cacheKey = bridgeBotRoomKeyForAccount(accountID);
        QString cachedBotRoom = m_settings.value(cacheKey, "").toString().trimmed();

        qDebug() << "[DATABASE] Starting bridge chat on" << accountID
                 << "via" << m_pendingBridgeChat.botUserId
                 << "exact identifier:" << resolvedIdentifier
                 << "cachedBotRoom:" << cachedBotRoom;

        if (!cachedBotRoom.isEmpty()) {
            m_pendingBridgeChat.botRoomId = cachedBotRoom;
            QString prefix = bridgeCommandPrefixForAccount(accountID);
            QString fullCmd = prefix.isEmpty()
                ? (m_pendingBridgeChat.commandUsed + " " + resolvedIdentifier)
                : (prefix + " " + m_pendingBridgeChat.commandUsed + " " + resolvedIdentifier);
            sendBridgeBotCommand(cachedBotRoom, fullCmd);
        } else {
            createBridgeBotRoom();
        }
        return;
    }

    qWarning() << "[DATABASE] createChat: Unsupported new-chat network for raw identifier:" << trimmedId << "account:" << accountID;
    emit chatCreatedError(400, "Could not start a new chat with this contact on " + accountID + ".");
}

void Database::createBridgeBotRoom() {
    if (!m_pendingBridgeChat.active || !m_modernHttp) return;

    QString base = m_url.isEmpty() ? QString("https://matrix.beeper.com") : m_url;
    while (base.endsWith('/')) base.chop(1);
    QUrl url(base + "/_matrix/client/v3/createRoom");

    QMap<QString, QString> headers;
    headers["Authorization"] = "Bearer " + m_accessToken;
    headers["Content-Type"] = "application/json";
    headers["Accept"] = "application/json";

    QVariantMap payload;
    payload["is_direct"] = true;
    payload["preset"] = "trusted_private_chat";
    QVariantList inviteList;
    inviteList.append(m_pendingBridgeChat.botUserId);
    payload["invite"] = inviteList;

    // Beeper Cloud bridges require E2EE rooms ("cloud bridges aren't allowed to send unencrypted messages")
    QVariantMap encContent;
    encContent["algorithm"] = "m.megolm.v1.aes-sha2";
    QVariantMap encEvent;
    encEvent["type"] = "m.room.encryption";
    encEvent["state_key"] = "";
    encEvent["content"] = encContent;
    QVariantList initialState;
    initialState.append(encEvent);
    payload["initial_state"] = initialState;

    QByteArray jsonPayload;
    bb::data::JsonDataAccess jda;
    jda.saveToBuffer(payload, &jsonPayload);

    qDebug() << "[DATABASE] Creating E2EE bridge management room with:" << m_pendingBridgeChat.botUserId;
    ModernHttpReply *reply = m_modernHttp->post(url, jsonPayload, headers, 20);
    connect(reply, SIGNAL(finished()), this, SLOT(onBridgeBotRoomCreated()));
}

void Database::onBridgeBotRoomCreated() {
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;

    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    QString errStr = reply->errorString();
    bool hasErr = reply->hasError();
    reply->deleteLater();

    if (!m_pendingBridgeChat.active) return;

    if (hasErr || status < 200 || status >= 300) {
        m_pendingBridgeChat.active = false;
        emit chatCreatedError(status, errStr.isEmpty() ? QString("Failed to reach bridge bot (HTTP %1)").arg(status) : errStr);
        return;
    }

    bb::data::JsonDataAccess jda;
    QString roomId = jda.loadFromBuffer(body).toMap().value("room_id").toString();
    if (roomId.isEmpty()) {
        m_pendingBridgeChat.active = false;
        emit chatCreatedError(500, "Bridge bot room creation returned no room_id.");
        return;
    }

    m_pendingBridgeChat.botRoomId = roomId;
    QString cacheKey = bridgeBotRoomKeyForAccount(m_pendingBridgeChat.accountID);
    m_settings.setValue(cacheKey, roomId);
    m_settings.sync();

    qDebug() << "[DATABASE] E2EE bridge bot room created:" << roomId << "- waiting 1.2s for bot join...";
    QTimer::singleShot(1200, this, SLOT(sendPendingBridgeBotCommand()));
}

void Database::sendPendingBridgeBotCommand() {
    if (!m_pendingBridgeChat.active || m_pendingBridgeChat.botRoomId.isEmpty()) return;
    QString prefix = bridgeCommandPrefixForAccount(m_pendingBridgeChat.accountID);
    QString fullCmd = prefix.isEmpty()
        ? (m_pendingBridgeChat.commandUsed + " " + m_pendingBridgeChat.identifier)
        : (prefix + " " + m_pendingBridgeChat.commandUsed + " " + m_pendingBridgeChat.identifier);
    sendBridgeBotCommand(m_pendingBridgeChat.botRoomId, fullCmd);
}

void Database::muteBridgeBotRoom(const QString &botRoomId) {
    if (botRoomId.isEmpty() || m_accessToken.isEmpty() || !m_modernHttp) return;
    QString mutedKey = "bridge_bot_room_muted_" + botRoomId;
    if (m_settings.value(mutedKey, false).toBool()) return;

    m_settings.setValue(mutedKey, true);
    m_settings.sync();

    QString base = m_url.isEmpty() ? QString("https://matrix.beeper.com") : m_url;
    while (base.endsWith('/')) base.chop(1);
    QString encRoom = QString::fromLatin1(QUrl::toPercentEncoding(botRoomId));

    QMap<QString, QString> headers;
    headers["Authorization"] = "Bearer " + m_accessToken;
    headers["Content-Type"] = "application/json";
    headers["Accept"] = "application/json";

    // 1. Mute notifications globally on all Matrix/Beeper clients (Desktop, Mobile, Windows)
    QUrl pushUrl = QUrl::fromEncoded((base + "/_matrix/client/v3/pushrules/global/room/" + encRoom).toUtf8());
    ModernHttpReply *r1 = m_modernHttp->put(pushUrl, QByteArray("{\"actions\":[]}"), headers, 15);
    if (r1) connect(r1, SIGNAL(finished()), r1, SLOT(deleteLater()));

    // 2. Mark room as m.lowpriority so it stays out of the way in Beeper Desktop
    QString selfId = m_beeperAuth ? m_beeperAuth->userId() : QString();
    if (!selfId.isEmpty()) {
        QString encUser = QString::fromLatin1(QUrl::toPercentEncoding(selfId));
        QUrl tagUrl = QUrl::fromEncoded((base + "/_matrix/client/v3/user/" + encUser + "/rooms/" + encRoom + "/tags/m.lowpriority").toUtf8());
        ModernHttpReply *r2 = m_modernHttp->put(tagUrl, QByteArray("{\"order\":1.0}"), headers, 15);
        if (r2) connect(r2, SIGNAL(finished()), r2, SLOT(deleteLater()));
    }
    qDebug() << "[DATABASE] Muted & deprioritized bridge bot room globally:" << botRoomId;
}

void Database::markBridgeBotEventRead(const QString &botRoomId, const QString &eventId) {
    if (botRoomId.isEmpty() || eventId.isEmpty() || m_accessToken.isEmpty() || !m_modernHttp) return;
    QString base = m_url.isEmpty() ? QString("https://matrix.beeper.com") : m_url;
    while (base.endsWith('/')) base.chop(1);
    QString encRoom = QString::fromLatin1(QUrl::toPercentEncoding(botRoomId));
    QString encEv = QString::fromLatin1(QUrl::toPercentEncoding(eventId));
    QUrl url = QUrl::fromEncoded((base + "/_matrix/client/v3/rooms/" + encRoom + "/receipt/m.read/" + encEv).toUtf8());

    QMap<QString, QString> headers;
    headers["Authorization"] = "Bearer " + m_accessToken;
    headers["Content-Type"] = "application/json";
    headers["Accept"] = "application/json";

    ModernHttpReply *r = m_modernHttp->post(url, QByteArray("{}"), headers, 15);
    if (r) connect(r, SIGNAL(finished()), r, SLOT(deleteLater()));
}

void Database::sendBridgeBotCommand(const QString &botRoomId, const QString &commandText) {
    if (!m_pendingBridgeChat.active || !m_modernHttp || botRoomId.isEmpty()) return;

    muteBridgeBotRoom(botRoomId);

    m_pendingBridgeChat.sentTimestampMs = QDateTime::currentMSecsSinceEpoch() - 2000;
    m_pendingBridgeChat.pollCount = 0;

    if (m_matrixSync && m_matrixCrypto) {
        QString pendingId = "bridge_cmd_" + QString::number(QDateTime::currentMSecsSinceEpoch());
        m_pendingBridgeChat.pendingMsgId = pendingId;
        qDebug() << "[DATABASE] Sending E2EE bridge bot command:" << commandText << "to room:" << botRoomId;
        m_matrixSync->sendMessage(botRoomId, pendingId, commandText);
        // Polling starts in onMatrixMessageSent() once the encrypted event is actually sent
        return;
    }

    QString base = m_url.isEmpty() ? QString("https://matrix.beeper.com") : m_url;
    while (base.endsWith('/')) base.chop(1);
    QString encRoom = QString::fromLatin1(QUrl::toPercentEncoding(botRoomId));
    QString txnId = "bb_cmd_" + QString::number(QDateTime::currentMSecsSinceEpoch());
    QUrl url = QUrl::fromEncoded((base + "/_matrix/client/v3/rooms/" + encRoom + "/send/m.room.message/" + txnId).toUtf8());

    QMap<QString, QString> headers;
    headers["Authorization"] = "Bearer " + m_accessToken;
    headers["Content-Type"] = "application/json";
    headers["Accept"] = "application/json";

    QVariantMap payload;
    payload["msgtype"] = "m.text";
    payload["body"] = commandText;

    QByteArray jsonPayload;
    bb::data::JsonDataAccess jda;
    jda.saveToBuffer(payload, &jsonPayload);

    qDebug() << "[DATABASE] Sending plaintext bridge bot command:" << commandText << "to room:" << botRoomId;
    ModernHttpReply *reply = m_modernHttp->put(url, jsonPayload, headers, 20);
    connect(reply, SIGNAL(finished()), this, SLOT(onBridgeCommandSent()));
}

void Database::onBridgeCommandSent() {
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;

    int status = reply->statusCode();
    QByteArray respBody = reply->readAll();
    QString errStr = reply->errorString();
    bool hasErr = reply->hasError();
    reply->deleteLater();

    if (!m_pendingBridgeChat.active) return;

    qDebug() << "[DATABASE] onBridgeCommandSent HTTP:" << status << "err:" << errStr << "body:" << respBody.left(400);

    if ((status == 403 || status == 404) && !m_pendingBridgeChat.retriedFreshRoom) {
        qWarning() << "[DATABASE] Cached bridge bot room rejected (HTTP" << status << "), creating fresh room...";
        m_pendingBridgeChat.retriedFreshRoom = true;
        QString cacheKey = bridgeBotRoomKeyForAccount(m_pendingBridgeChat.accountID);
        m_settings.remove(cacheKey);
        m_settings.sync();
        createBridgeBotRoom();
        return;
    }

    if (hasErr || status < 200 || status >= 300) {
        m_pendingBridgeChat.active = false;
        QString detail = errStr;
        if (!respBody.isEmpty()) {
            bb::data::JsonDataAccess jda;
            QString matrixErr = jda.loadFromBuffer(respBody).toMap().value("error").toString().trimmed();
            if (!matrixErr.isEmpty()) detail = QString("HTTP %1: %2").arg(status).arg(matrixErr);
            else detail = QString("HTTP %1: %2").arg(status).arg(QString::fromUtf8(respBody.left(200)));
        }
        emit chatCreatedError(status, detail.isEmpty() ? QString("Failed to send bridge command (HTTP %1)").arg(status) : detail);
        return;
    }

    m_pendingBridgeChat.pollCount = 0;
    m_bridgePollTimer->start();
}

void Database::pollBridgeBotReply() {
    if (!m_pendingBridgeChat.active || !m_modernHttp) {
        m_bridgePollTimer->stop();
        return;
    }

    m_pendingBridgeChat.pollCount++;
    if (m_pendingBridgeChat.pollCount > 16) {
        m_bridgePollTimer->stop();
        m_pendingBridgeChat.active = false;
        emit chatCreatedError(408, "Bridge did not respond in time. Please check the phone number and try again.");
        return;
    }

    // Trigger incremental /sync so incoming to_device Megolm room keys from the bridge bot are imported immediately
    performPeriodicSync();

    QString base = m_url.isEmpty() ? QString("https://matrix.beeper.com") : m_url;
    while (base.endsWith('/')) base.chop(1);
    QString encRoom = QString::fromLatin1(QUrl::toPercentEncoding(m_pendingBridgeChat.botRoomId));
    QUrl url = QUrl::fromEncoded((base + "/_matrix/client/v3/rooms/" + encRoom + "/messages?dir=b&limit=8").toUtf8());

    QMap<QString, QString> headers;
    headers["Authorization"] = "Bearer " + m_accessToken;
    headers["Accept"] = "application/json";

    ModernHttpReply *reply = m_modernHttp->get(url, headers, 15);
    connect(reply, SIGNAL(finished()), this, SLOT(onBridgeBotMessagesFetched()));
}

void Database::onBridgeBotMessagesFetched() {
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;

    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    bool hasErr = reply->hasError();
    reply->deleteLater();

    if (!m_pendingBridgeChat.active) return;
    if (hasErr || status < 200 || status >= 300 || body.isEmpty()) return;

    bb::data::JsonDataAccess jda;
    QVariantList chunk = jda.loadFromBuffer(body).toMap().value("chunk").toList();

    QRegExp roomIdRe("(![A-Za-z0-9._=-]+:[A-Za-z0-9.-]+)");

    for (int i = 0; i < chunk.size(); ++i) {
        QVariantMap ev = chunk.at(i).toMap();
        QString evType = ev.value("type").toString();
        QString senderId = ev.value("sender").toString();
        if (senderId.compare(m_pendingBridgeChat.botUserId, Qt::CaseInsensitive) != 0) continue;

        qint64 tsMs = ev.value("origin_server_ts").toLongLong();
        if (tsMs < m_pendingBridgeChat.sentTimestampMs) continue;

        QVariantMap content = ev.value("content").toMap();
        if (evType == "m.room.encrypted" && m_matrixCrypto) {
            QVariantMap decrypted = m_matrixCrypto->decryptMegolmEvent(m_pendingBridgeChat.botRoomId, content);
            if (decrypted.isEmpty()) {
                qDebug() << "[DATABASE] Bridge bot encrypted reply waiting for Megolm key...";
                continue;
            }
            evType = decrypted.value("type").toString();
            content = decrypted.value("content").toMap();
        }
        if (evType != "m.room.message") continue;

        QString msgBody = content.value("body").toString().trimmed();
        QString formattedBody = QUrl::fromPercentEncoding(content.value("formatted_body").toString().toUtf8());
        QString lowBody = msgBody.toLower();
        QString botEvId = ev.value("event_id").toString();
        if (!botEvId.isEmpty()) markBridgeBotEventRead(m_pendingBridgeChat.botRoomId, botEvId);
        qDebug() << "[DATABASE] Bridge bot reply:" << msgBody;

        // Ignore the bridge bot's automatic welcome greeting sent upon joining a new room
        if (lowBody.contains("bridge bot") || lowBody.contains("for help") || lowBody.startsWith("hello, i'm")) {
            continue;
        }

        // 1. Look for a Matrix room ID in formatted_body or body
        QString foundRoomId;
        if (roomIdRe.indexIn(formattedBody) != -1) {
            QString cand = roomIdRe.cap(1);
            if (cand != m_pendingBridgeChat.botRoomId) foundRoomId = cand;
        }
        if (foundRoomId.isEmpty() && roomIdRe.indexIn(msgBody) != -1) {
            QString cand = roomIdRe.cap(1);
            if (cand != m_pendingBridgeChat.botRoomId) foundRoomId = cand;
        }

        if (!foundRoomId.isEmpty()) {
            m_bridgePollTimer->stop();
            qDebug() << "[DATABASE] Bridge bot resolved exact roomId:" << foundRoomId;

            QString base = m_url.isEmpty() ? QString("https://matrix.beeper.com") : m_url;
            while (base.endsWith('/')) base.chop(1);
            QString encRoom = QString::fromLatin1(QUrl::toPercentEncoding(foundRoomId));
            QUrl joinUrl = QUrl::fromEncoded((base + "/_matrix/client/v3/join/" + encRoom).toUtf8());

            QMap<QString, QString> headers;
            headers["Authorization"] = "Bearer " + m_accessToken;
            headers["Content-Type"] = "application/json";
            headers["Accept"] = "application/json";

            ModernHttpReply *joinReply = m_modernHttp->post(joinUrl, QByteArray("{}"), headers, 20);
            joinReply->setProperty("roomId", foundRoomId);
            connect(joinReply, SIGNAL(finished()), this, SLOT(onBridgeRoomJoined()));
            return;
        }

        // 2. If bridge doesn't recognize "start-chat", automatically fallback once to "pm"
        if (lowBody.contains("unknown command") && !m_pendingBridgeChat.retriedWithPm) {
            m_bridgePollTimer->stop();
            m_pendingBridgeChat.retriedWithPm = true;
            m_pendingBridgeChat.commandUsed = "pm";
            qDebug() << "[DATABASE] Retrying bridge bot with 'pm' command...";
            QString prefix = bridgeCommandPrefixForAccount(m_pendingBridgeChat.accountID);
            QString fullCmd = prefix.isEmpty()
                ? ("pm " + m_pendingBridgeChat.identifier)
                : (prefix + " pm " + m_pendingBridgeChat.identifier);
            sendBridgeBotCommand(m_pendingBridgeChat.botRoomId, fullCmd);
            return;
        }

        // 3. If it's a definitive error reply (not a transient progress message), report it clearly
        if (!lowBody.isEmpty() && !lowBody.contains("resolving") && !lowBody.contains("creating")) {
            m_bridgePollTimer->stop();
            m_pendingBridgeChat.active = false;
            emit chatCreatedError(404, msgBody);
            return;
        }
    }
}

void Database::onBridgeRoomJoined() {
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;

    QString roomId = reply->property("roomId").toString();
    int status = reply->statusCode();
    reply->deleteLater();

    if (!m_pendingBridgeChat.active) return;
    QString avatar = m_pendingBridgeChat.avatar;
    QString accId = m_pendingBridgeChat.accountID;
    QString digits = normalizeDigitsOnly(m_pendingBridgeChat.identifier);
    m_pendingBridgeChat.active = false;

    qDebug() << "[DATABASE] Joined bridge room:" << roomId << "HTTP:" << status;

    if (!accId.isEmpty() && digits.size() >= 7 && !roomId.isEmpty()) {
        m_settings.setValue("phone_dm_cache/" + accId.toLower() + "_" + digits, roomId);
        m_settings.sync();
    }

    bb::data::JsonDataAccess jda;
    QVariantMap outMap;
    outMap["chatID"] = roomId;
    QByteArray outJson;
    jda.saveToBuffer(outMap, &outJson);

    performPeriodicSync();
    emit chatCreatedSuccess(QString::fromUtf8(outJson), avatar);
}

void Database::onCreateChatFinished()
{
    ModernHttpReply* reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;

    QString avatar = reply->property("avatar").toString();
    QString accountID = reply->property("accountID").toString();
    QString targetMxid = reply->property("targetMxid").toString();
    QString phoneDigits = reply->property("phoneDigits").toString();
    int statusCode = reply->statusCode();
    QByteArray responseData = reply->readAll();
    QString errStr = reply->errorString();
    reply->deleteLater();

    qDebug() << "[DATABASE] onCreateChatFinished HTTP:" << statusCode << "err:" << errStr << "body:" << responseData.left(300);

    if (!reply->hasError() && statusCode >= 200 && statusCode < 300) {
        bb::data::JsonDataAccess jda;
        QVariantMap resp = jda.loadFromBuffer(responseData).toMap();
        QString roomId = resp.value("room_id").toString();
        if (!roomId.isEmpty()) {
            QVariantMap outMap;
            outMap["chatID"] = roomId;
            QByteArray outJson;
            jda.saveToBuffer(outMap, &outJson);
            performPeriodicSync();
            emit chatCreatedSuccess(QString::fromUtf8(outJson), avatar);
            return;
        }
    }

    QString friendlyErr = errStr;
    if (!responseData.isEmpty()) {
        bb::data::JsonDataAccess jda;
        QString matrixErr = jda.loadFromBuffer(responseData).toMap().value("error").toString().trimmed();
        if (!matrixErr.isEmpty()) friendlyErr = matrixErr;
        else if (friendlyErr.isEmpty()) friendlyErr = QString::fromUtf8(responseData);
    }
    emit chatCreatedError(statusCode, friendlyErr);
}

void Database::uploadAssetAndSend(const QString &filePath, const QString &accountID, const QString &chatID, const QString &text, const QString &pendingMsgID, const QString &replyToMessageID) {

    QString cleanFilePath = filePath;
    if (cleanFilePath.startsWith("file://")) {
        cleanFilePath = QUrl(filePath).toLocalFile();
    }

    QFile file(cleanFilePath);
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning() << "[DATABASE] Upload için dosya açılamadı:" << cleanFilePath;
        return;
    }
    QByteArray plainBytes = file.readAll();
    file.close();
    if (plainBytes.isEmpty()) {
        qWarning() << "[DATABASE] Upload dosyası boş:" << cleanFilePath;
        return;
    }

    m_settings.sync();
    QFileInfo fileInfo(cleanFilePath);
    QString originalFileName = fileInfo.fileName();

    // --- MIME Tipi Belirleme (Qt 4.8 için basit çözüm) ---
    QString mimeType;
    QString ext = fileInfo.suffix().toLower();

    if (ext == "jpg" || ext == "jpeg") mimeType = "image/jpeg";
    else if (ext == "png") mimeType = "image/png";
    else if (ext == "gif") mimeType = "image/gif";
    else if (ext == "webp") mimeType = "image/webp";
    else if (ext == "bmp") mimeType = "image/bmp";
    else if (ext == "heic") mimeType = "image/heic";
    else if (ext == "heif") mimeType = "image/heif";
    else if (ext == "svg") mimeType = "image/svg+xml";

    // Ses (Voice note, müzik vb.)
    else if (ext == "mp3") mimeType = "audio/mpeg";
    else if (ext == "ogg" || ext == "oga" || ext == "opus") mimeType = "audio/ogg";
    else if (ext == "wav") mimeType = "audio/wav";
    else if (ext == "m4a") mimeType = "audio/mp4";
    else if (ext == "aac") mimeType = "audio/aac";
    else if (ext == "flac") mimeType = "audio/flac";

    // Video
    else if (ext == "mp4") mimeType = "video/mp4";
    else if (ext == "webm") mimeType = "video/webm";
    else if (ext == "mkv") mimeType = "video/x-matroska";
    else if (ext == "mov") mimeType = "video/quicktime";
    else if (ext == "avi") mimeType = "video/x-msvideo";
    else if (ext == "3gp") mimeType = "video/3gpp";

    // Belgeler & İletişim
    else if (ext == "pdf") mimeType = "application/pdf";
    else if (ext == "vcf") mimeType = "text/vcard";
    else if (ext == "txt") mimeType = "text/plain";
    else if (ext == "csv") mimeType = "text/csv";
    else if (ext == "json") mimeType = "application/json";
    else if (ext == "doc") mimeType = "application/msword";
    else if (ext == "docx") mimeType = "application/vnd.openxmlformats-officedocument.wordprocessingml.document";
    else if (ext == "xls") mimeType = "application/vnd.ms-excel";
    else if (ext == "xlsx") mimeType = "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet";
    else if (ext == "ppt") mimeType = "application/vnd.ms-powerpoint";
    else if (ext == "pptx") mimeType = "application/vnd.openxmlformats-officedocument.presentationml.presentation";

    // Sıkıştırılmış Dosyalar
    else if (ext == "zip") mimeType = "application/zip";
    else if (ext == "rar") mimeType = "application/x-rar-compressed";
    else if (ext == "7z") mimeType = "application/x-7z-compressed";
    else if (ext == "tar") mimeType = "application/x-tar";
    else if (ext == "gz") mimeType = "application/gzip";
    else mimeType = "application/octet-stream";

    int imgW = 0, imgH = 0;
    if (mimeType.startsWith("image/")) {
        QImageReader ir(cleanFilePath);
        QSize sz = ir.size();
        if (sz.isValid()) {
            imgW = sz.width();
            imgH = sz.height();
        }
    }

    // Matrix v2 E2EE media encryption (AES-256-CTR + SHA-256)
    qint64 plainFileSize = (qint64)plainBytes.size();
    QVariantMap encryptedFileObj;
    QByteArray uploadBytes = MatrixCrypto::encryptEncryptedFile(plainBytes, encryptedFileObj);
    plainBytes.clear(); // Free raw file buffer immediately before HTTP upload (important for large videos)
    if (uploadBytes.isEmpty()) {
        qWarning() << "[DATABASE] Media encryption failed for:" << cleanFilePath;
        return;
    }

    QString baseUrl = m_url;
    while (baseUrl.endsWith('/')) baseUrl.chop(1);
    QString encFilename = QString::fromLatin1(QUrl::toPercentEncoding(originalFileName));
    QUrl url(baseUrl + "/_matrix/media/v3/upload?filename=" + encFilename);

    QMap<QString, QString> headers;
    headers["Authorization"] = "Bearer " + m_accessToken;
    headers["Content-Type"] = "application/octet-stream";

    qDebug() << "[DATABASE] Uploading E2EE media to Matrix:" << originalFileName
             << "mime:" << mimeType << "bytes:" << uploadBytes.size() << "dim:" << imgW << "x" << imgH;
    emit downloadProgress(pendingMsgID, 5);

    ModernHttpReply *reply = m_modernHttp->post(url, uploadBytes, headers, 120);
    reply->setProperty("accountID", accountID);
    reply->setProperty("chatID", chatID);
    reply->setProperty("text", text);
    reply->setProperty("pendingMsgID", pendingMsgID);
    reply->setProperty("replyMessageId", replyToMessageID);
    reply->setProperty("mimeType", mimeType);
    reply->setProperty("fileName", originalFileName);
    reply->setProperty("fileSize", plainFileSize);
    reply->setProperty("imgW", imgW);
    reply->setProperty("imgH", imgH);
    reply->setProperty("encryptedFileObj", encryptedFileObj);
    reply->setProperty("originalFilePath", cleanFilePath);

    connect(reply, SIGNAL(uploadProgress(qint64,qint64)), this, SLOT(onUploadProgress(qint64,qint64)));
    connect(reply, SIGNAL(finished()), this, SLOT(onAssetUploadFinished()));
}

void Database::onUploadProgress(qint64 bytesSent, qint64 bytesTotal) {
    QObject *reply = sender();
    if (!reply) return;

    if (bytesTotal > 0) {
        QString pendingMsgID = reply->property("pendingMsgID").toString();
        if (pendingMsgID.isEmpty()) return;

        int progress = 5 + (int)((bytesSent * 90) / bytesTotal);
        if (progress > 95) progress = 95;
        emit downloadProgress(pendingMsgID, progress);
    }
}

void Database::onAssetUploadFinished() {
    ModernHttpReply *reply = qobject_cast<ModernHttpReply *>(sender());
    if (!reply) return;
    reply->deleteLater();

    QString pendingMsgID = reply->property("pendingMsgID").toString();
    int status = reply->statusCode();
    QByteArray responseData = reply->readAll();

    if (reply->hasError() || status < 200 || status >= 300) {
        qWarning() << "[DATABASE] Matrix media upload failed HTTP" << status << reply->errorString() << responseData.left(300);
        return;
    }

    bb::data::JsonDataAccess jda;
    QVariantMap resultMap = jda.loadFromBuffer(responseData).toMap();
    QString mxcUrl = resultMap.value("content_uri").toString();
    qDebug() << "[DATABASE] Matrix media uploaded! mxc:" << mxcUrl;
    if (mxcUrl.isEmpty()) return;

    QString accountID        = reply->property("accountID").toString();
    QString chatID           = reply->property("chatID").toString();
    QString text             = reply->property("text").toString();
    QString mimeType         = reply->property("mimeType").toString();
    QString fileName         = reply->property("fileName").toString();
    qint64 fileSize          = reply->property("fileSize").toLongLong();
    int imgW                 = reply->property("imgW").toInt();
    int imgH                 = reply->property("imgH").toInt();
    QVariantMap encFileObj   = reply->property("encryptedFileObj").toMap();
    QString originalFilePath = reply->property("originalFilePath").toString();
    QString rMsgId           = reply->property("replyMessageId").toString();

    // =========================================================================
    // DOSYAYI PAYLAŞILAN "SHARED" DİZİNİNE KOPYALAMA İŞLEMİ
    // =========================================================================
    if (!originalFilePath.isEmpty() && !fileName.isEmpty()) {
        QString typeUpper = mimeType.toUpper();
        QString subDir = "files";

        if (typeUpper.contains("VIDEO")) {
            subDir = "videos";
        } else if (typeUpper.contains("AUDIO") || typeUpper.contains("VOICE")) {
            subDir = "audio";
        } else if (typeUpper.contains("IMAGE")) {
            subDir = "images";
        }

        QString dirPath = "/accounts/1000/shared/misc/BerryBeep/" + subDir;
        QString localPath = dirPath + "/" + fileName;

        QDir dir;
        if (!dir.exists(dirPath)) {
            dir.mkpath(dirPath);
        }

        if (originalFilePath == localPath) {
            qDebug() << "[DATABASE] Kaynak ve hedef aynı. Kopyalamaya gerek yok:" << localPath;
        } else {
            if (QFile::exists(localPath)) {
                QFile::remove(localPath);
            }
            if (QFile::copy(originalFilePath, localPath)) {
                qDebug() << "[DATABASE] Dosya başarıyla BerryBeep klasörüne kopyalandı:" << localPath;
            } else {
                qDebug() << "[DATABASE] HATA: Dosya kopyalanamadı! Kaynak:" << originalFilePath << "Hedef:" << localPath;
            }
        }
    }

    emit downloadProgress(pendingMsgID, 100);

    if (m_matrixSync) {
        bool isVoiceNote = reply->property("isVoiceNote").toBool();
        int durationMs = reply->property("durationMs").toInt();
        QVariantList waveform = reply->property("waveform").toList();
        m_matrixSync->setCredentials(m_url, m_accessToken, m_beeperAuth->userId());
        m_matrixSync->sendMediaMessage(chatID, pendingMsgID, mxcUrl, encFileObj,
                                       fileName, mimeType, fileSize, imgW, imgH, text, rMsgId,
                                       isVoiceNote, durationMs, waveform);
    }
}

bool Database::startVoiceRecording() {
    QDir dir("/accounts/1000/shared/misc/BerryBeep/audio");
    if (!dir.exists()) dir.mkpath(".");

    if (!m_audioRecorder) {
        m_audioRecorder = new bb::multimedia::AudioRecorder(this);
    }
    m_audioRecorder->reset();

    QString ts = QDateTime::currentDateTime().toString("yyMMdd_HHmmss");
    m_currentVoiceFile = "/accounts/1000/shared/misc/BerryBeep/audio/VOICE_" + ts + ".wav";
    m_audioRecorder->setOutputUrl(QUrl::fromLocalFile(m_currentVoiceFile));
    bb::multimedia::MediaError::Type err = m_audioRecorder->record();
    if (err != bb::multimedia::MediaError::None) {
        qWarning() << "[VOICE] AudioRecorder::record() failed err:" << err;
        return false;
    }

    m_voiceStartMs = QDateTime::currentMSecsSinceEpoch();
    if (!m_voiceTimer) {
        m_voiceTimer = new QTimer(this);
        m_voiceTimer->setInterval(500);
        connect(m_voiceTimer, SIGNAL(timeout()), this, SLOT(onVoiceRecordTimerTick()));
    }
    m_voiceTimer->start();
    emit voiceRecordTick("0:00");
    qDebug() << "[VOICE] Started recording to:" << m_currentVoiceFile;
    return true;
}

void Database::onVoiceRecordTimerTick() {
    int secs = (int)((QDateTime::currentMSecsSinceEpoch() - m_voiceStartMs) / 1000);
    if (secs < 0) secs = 0;
    int m = secs / 60;
    int s = secs % 60;
    emit voiceRecordTick(QString("%1:%2").arg(m).arg(s, 2, 10, QChar('0')));
}

void Database::cancelVoiceRecording() {
    if (m_voiceTimer) m_voiceTimer->stop();
    if (m_audioRecorder) m_audioRecorder->reset();
    if (!m_currentVoiceFile.isEmpty() && QFile::exists(m_currentVoiceFile)) {
        QFile::remove(m_currentVoiceFile);
    }
    m_currentVoiceFile.clear();
    qDebug() << "[VOICE] Recording cancelled.";
}

QString Database::stopAndSendVoiceRecording(const QString &accountID, const QString &chatID,
                                            const QString &pendingMsgID, const QString &replyToMessageID) {
    if (m_voiceTimer) m_voiceTimer->stop();
    if (m_audioRecorder) m_audioRecorder->reset();

    QString wavPath = m_currentVoiceFile;
    m_currentVoiceFile.clear();
    if (wavPath.isEmpty() || !QFile::exists(wavPath)) {
        qWarning() << "[VOICE] Recorded file missing:" << wavPath;
        return "";
    }

    QFile wf(wavPath);
    if (!wf.open(QIODevice::ReadOnly)) return "";
    QByteArray wavBytes = wf.readAll();
    wf.close();

    int durationMs = 0;
    QVariantList waveform;
    QByteArray uploadPlain = encodeWavToOggOpus(wavBytes, durationMs, waveform);
    QString mimeType = "audio/ogg";
    QString uploadName = "voice_message.ogg";

    if (uploadPlain.isEmpty()) {
        // Fallback: if WAV encoding fails for any reason, upload raw WAV as voice note
        qWarning() << "[VOICE] Opus encode failed, falling back to raw WAV";
        uploadPlain = wavBytes;
        mimeType = "audio/wav";
        uploadName = QFileInfo(wavPath).fileName();
        durationMs = (int)(QDateTime::currentMSecsSinceEpoch() - m_voiceStartMs);
    }

    QVariantMap encryptedFileObj;
    QByteArray encryptedBytes = MatrixCrypto::encryptEncryptedFile(uploadPlain, encryptedFileObj);
    if (encryptedBytes.isEmpty()) {
        qWarning() << "[VOICE] Failed to encrypt voice note";
        return "";
    }

    QString baseUrl = m_url;
    while (baseUrl.endsWith('/')) baseUrl.chop(1);
    QString encFilename = QString::fromLatin1(QUrl::toPercentEncoding(uploadName));
    QUrl url(baseUrl + "/_matrix/media/v3/upload?filename=" + encFilename);

    QMap<QString, QString> headers;
    headers["Authorization"] = "Bearer " + m_accessToken;
    headers["Content-Type"] = "application/octet-stream";

    qDebug() << "[VOICE] Uploading E2EE Ogg Opus voice note, bytes:" << encryptedBytes.size() << "durMs:" << durationMs;
    emit downloadProgress(pendingMsgID, 5);

    ModernHttpReply *reply = m_modernHttp->post(url, encryptedBytes, headers, 120);
    reply->setProperty("accountID", accountID);
    reply->setProperty("chatID", chatID);
    reply->setProperty("text", "");
    reply->setProperty("pendingMsgID", pendingMsgID);
    reply->setProperty("replyMessageId", replyToMessageID);
    reply->setProperty("mimeType", mimeType);
    reply->setProperty("fileName", uploadName);
    reply->setProperty("fileSize", (qint64)uploadPlain.size());
    reply->setProperty("imgW", 0);
    reply->setProperty("imgH", 0);
    reply->setProperty("encryptedFileObj", encryptedFileObj);
    reply->setProperty("originalFilePath", wavPath);
    reply->setProperty("isVoiceNote", true);
    reply->setProperty("durationMs", durationMs);
    reply->setProperty("waveform", waveform);

    connect(reply, SIGNAL(uploadProgress(qint64,qint64)), this, SLOT(onUploadProgress(qint64,qint64)));
    connect(reply, SIGNAL(finished()), this, SLOT(onAssetUploadFinished()));
    return "file://" + wavPath;
}

QVariantList Database::searchMessages(const QString &accountID, const QString &query)
{
    QVariantList results;

    QString trimmedQuery = query.trimmed();
    if (trimmedQuery.isEmpty() || accountID.isEmpty()) {
        return results;
    }

    // 1. ADIM: Mesajlar veritabanı bağlantısı
    QSqlDatabase dbMessages = QSqlDatabase::database("messages_db_conn");
    if (!dbMessages.isOpen() && !dbMessages.open()) {
        qCritical() << "[DATABASE] Failed to open messages_db_conn!";
        return results;
    }

    // 2. ADIM: Chat veritabanı bağlantısı
    QSqlDatabase dbChats = QSqlDatabase::database("chats_db_conn");
    if (!dbChats.isOpen() && !dbChats.open()) {
        qCritical() << "[DATABASE] Failed to open chats_db_conn!";
        return results;
    }

    // 3. ADIM: Arama sorgusunu çalıştırma
    QSqlQuery qMsg(dbMessages);
    qMsg.prepare("SELECT id, chatID, timestamp, text FROM messages "
                 "WHERE accountID = ? AND text LIKE ? "
                 "ORDER BY sortKey DESC");
    qMsg.addBindValue(accountID);
    qMsg.addBindValue("%" + trimmedQuery + "%");

    if (!qMsg.exec()) {
        qWarning() << "[DATABASE] Search Query Error:" << qMsg.lastError().text();
        return results;
    }

    // Chat başlıklarını önbelleğe alarak mükerrer sorguları önlüyoruz
    QHash<QString, QString> titleCache;
    QSqlQuery qChat(dbChats);
    qChat.prepare("SELECT title FROM chats WHERE id = ? AND accountID = ? LIMIT 1");

    while (qMsg.next()) {
        QString messageID = qMsg.value(0).toString();
        QString chatID = qMsg.value(1).toString();
        QString timestamp = qMsg.value(2).toString();
        QString fullText = qMsg.value(3).toString();

        // chatID üzerinden title bulma
        QString chatTitle;
        if (titleCache.contains(chatID)) {
            chatTitle = titleCache.value(chatID);
        } else {
            qChat.bindValue(0, chatID);
            qChat.bindValue(1, accountID);
            if (qChat.exec() && qChat.next()) {
                chatTitle = qChat.value(0).toString();
            }
            titleCache.insert(chatID, chatTitle);
        }

        // Metin kesiti (snippet) alma
        int index = fullText.indexOf(trimmedQuery, 0, Qt::CaseInsensitive);
        QString snippet = fullText;

        if (index != -1) {
            int margin = 30;
            int start = qMax(0, index - margin);
            int length = trimmedQuery.length() + (index - start) + margin;

            snippet = fullText.mid(start, length);

            if (start > 0) snippet.prepend("...");
            if (start + length < fullText.length()) snippet.append("...");
        }

        QVariantMap item;
        item["type"] = "";
        item["messageID"] = messageID; // Tıklanan mesaja gitmek için kritik
        item["chatID"] = chatID;
        item["chatTitle"] = chatTitle.isEmpty() ? "Sohbet" : chatTitle;
        item["timestamp"] = formatTimeForDisplay(timestamp);
        item["snippet"] = snippet;

        results.append(item);
    }

    return results;
}

#include <QTimer>
void Database::requestDelayedScroll() {
    // 100 ms sonra QML'e kaydırma sinyali gönderir
    QTimer::singleShot(100, this, SIGNAL(scrollToTargetRequested()));
}

void Database::sendReaction(const QString &chatID, const QString &msgID, const QString &reactionKey) {
    if (reactionKey.trimmed().isEmpty() || !m_matrixSync) return;
    m_matrixSync->setCredentials(m_url, m_accessToken, m_beeperAuth->userId());
    m_matrixSync->sendReaction(chatID, msgID, reactionKey);
}

void Database::onSendReactionFinished() {
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;

    // İstek gönderilirken property olarak kaydettiğimiz değerleri geri alıyoruz
    QString msgID = reply->property("msgID").toString();
    QString reactionKey = reply->property("reactionKey").toString();

    int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

    if (reply->error() == QNetworkReply::NoError) {
        qDebug() << "[DATABASE] Reaction sent successfully! Status:" << httpStatus << "MsgID:" << msgID;
        emit reactionSentSuccessfully(msgID, reactionKey);
    } else {
        qWarning() << "[DATABASE ERROR] Failed to send reaction.";
        qWarning() << "  HTTP Status:" << httpStatus;
        qWarning() << "  Error String:" << reply->errorString();

        // Sunucudan dönen detaylı hatayı logla (API docs: 400, 404 vb. dönebilir)
        QByteArray errorBody = reply->readAll();
        if (!errorBody.isEmpty()) {
            qWarning() << "  Server Response:" << QString::fromUtf8(errorBody);
        }

        emit reactionSendFailed(msgID, reply->errorString());
    }

    // Hafıza yönetimi
    reply->deleteLater();
}

void Database::removeReaction(const QString &chatID, const QString &msgID, const QString &reactionKey) {
    if (reactionKey.trimmed().isEmpty() || msgID.isEmpty()) return;

    QString selfMatrixId = m_beeperAuth ? m_beeperAuth->userId() : "";
    QString reactionEvId;

    QSqlDatabase msgDb = QSqlDatabase::database("messages_db_conn");
    if (msgDb.isOpen()) {
        QSqlQuery sel(msgDb);
        sel.prepare("SELECT reactions FROM messages WHERE id = ?");
        sel.addBindValue(msgID);
        if (sel.exec() && sel.next()) {
            bb::data::JsonDataAccess jda;
            QVariantList rList = jda.loadFromBuffer(sel.value(0).toString().toUtf8()).toList();
            QVariantList remaining;
            bool removed = false;
            for (int i = 0; i < rList.size(); ++i) {
                QVariantMap rm = rList.at(i).toMap();
                QString pid = rm.value("participantID").toString();
                QString rk = rm.value("reactionKey").toString();
                if (!removed && rk == reactionKey && (pid == selfMatrixId || pid.isEmpty())) {
                    reactionEvId = rm.value("eventId").toString();
                    removed = true;
                } else {
                    remaining.append(rm);
                }
            }
            if (removed) {
                QByteArray outBuf;
                jda.saveToBuffer(remaining, &outBuf);
                QSqlQuery upd(msgDb);
                upd.prepare("UPDATE messages SET reactions = ? WHERE id = ?");
                upd.addBindValue(QString::fromUtf8(outBuf));
                upd.addBindValue(msgID);
                upd.exec();
            }
        }
    }

    if (m_matrixSync && !reactionEvId.isEmpty()) {
        m_matrixSync->setCredentials(m_url, m_accessToken, selfMatrixId);
        m_matrixSync->redactMessage(chatID, reactionEvId);
    }

    emit reactionRemovedSuccessfully(msgID, reactionKey);
    emit messagesUpdated();
    emit dataRefreshRequested();
}

void Database::onRemoveReactionFinished() {
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;

    // İstek gönderilirken property olarak kaydettiğimiz değerleri geri alıyoruz
    QString msgID = reply->property("msgID").toString();
    QString reactionKey = reply->property("reactionKey").toString();

    int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

    if (reply->error() == QNetworkReply::NoError) {
        qDebug() << "[DATABASE] Reaction removed successfully! Status:" << httpStatus << "MsgID:" << msgID;

        // Remove Reaction from local database
        QStringList loginIDs = m_settings.value("login_ids").toStringList();
        QSqlDatabase db = QSqlDatabase::database("messages_db_conn");

        if (!db.isOpen()) {
            db.open();
        }

        if (db.isOpen()) {
            // 1. ADIM: İlgili mesajın mevcut reaksiyon verisini veritabanından çek
            QSqlQuery selectQuery(db);
            selectQuery.prepare("SELECT reactions FROM messages WHERE id = ?");
            selectQuery.addBindValue(msgID);

            if (selectQuery.exec() && selectQuery.next()) {
                QString currentReactionsStr = selectQuery.value(0).toString();

                if (!currentReactionsStr.isEmpty()) {
                    bb::data::JsonDataAccess jda;
                    QVariantList reactionsList = jda.loadFromBuffer(currentReactionsStr).toList();

                    QVariantList updatedList;
                    bool modified = false;

                    // 2. ADIM: Reaksiyonları dön ve yerel kullanıcınınkini listeden çıkar
                    for (int i = 0; i < reactionsList.size(); ++i) {
                        QVariantMap reactionMap = reactionsList.at(i).toMap();

                        // participantID veya senderID alanını oku
                        QString participantID = reactionMap.value("participantID").toString();
                        if (participantID.isEmpty()) {
                            participantID = reactionMap.value("senderID").toString();
                        }

                        // Eğer reaksiyon sahibi (login_ids içindeki) kullanıcımız ise listeye ekleme
                        if (loginIDs.contains(participantID)) {
                            modified = true;
                        } else {
                            // Başkalarının reaksiyonlarını yeni listeye ekleyerek koru
                            updatedList.append(reactionMap);
                        }
                    }

                    // 3. ADIM: Listeden kendi reaksiyonumuz silindiyse veritabanını güncelle
                    if (modified) {
                        QString newReactionsStr = "[]"; // Varsayılan olarak boş liste

                        if (!updatedList.isEmpty()) {
                            QByteArray buffer;
                            jda.saveToBuffer(updatedList, &buffer);
                            newReactionsStr = QString::fromUtf8(buffer);
                        }

                        // Sadece spesifik mesaja (msgID) ait reaksiyon alanını güncelle
                        QSqlQuery updateQuery(db);
                        updateQuery.prepare("UPDATE messages SET reactions = ? WHERE id = ?");
                        updateQuery.addBindValue(newReactionsStr);
                        updateQuery.addBindValue(msgID);

                        if (updateQuery.exec()) {
                            qDebug() << "[DATABASE] Local reaction soft-deleted successfully for MsgID:" << msgID;
                        } else {
                            qWarning() << "[DATABASE ERROR] Failed to soft-delete reaction:" << updateQuery.lastError().text();
                        }
                    } else {
                        qDebug() << "[DATABASE] No local user reaction found to delete on MsgID:" << msgID;
                    }
                }
            } else {
                qWarning() << "[DATABASE ERROR] Failed to fetch message for reaction deletion:" << selectQuery.lastError().text();
            }
        }

        // UI Arayüzünü Tetikle
        QFile refreshFile("/accounts/1000/shared/misc/BerryBeep/ui_refresh_trigger.txt");
        if (refreshFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            refreshFile.write(QByteArray::number(QDateTime::currentMSecsSinceEpoch()));
            refreshFile.close();
        }
        emit reactionRemovedSuccessfully(msgID, reactionKey);
    } else {
        qWarning() << "[DATABASE ERROR] Failed to remove reaction.";
        qWarning() << "  HTTP Status:" << httpStatus;
        qWarning() << "  Error String:" << reply->errorString();

        // Sunucudan dönen detaylı hatayı logla
        QByteArray errorBody = reply->readAll();
        if (!errorBody.isEmpty()) {
            qWarning() << "  Server Response:" << QString::fromUtf8(errorBody);
        }

        emit reactionRemoveFailed(msgID, reply->errorString());
    }

    // Hafıza yönetimi
    reply->deleteLater();
}

void Database::deleteMessage(const QString &chatID, const QString &msgID, bool forEveryone) {
    if (chatID.trimmed().isEmpty() || msgID.trimmed().isEmpty()) return;

    // --- "FOR ME" SEÇİLDİYSE: SADECE LOKAL VERİTABANINDAN SİL VE BİTİR ---
    if (!forEveryone) {
        qDebug() << "[DATABASE] Soft-deleting message locally for MsgID:" << msgID;

        QSqlDatabase db = QSqlDatabase::database("messages_db_conn");
        if (!db.isOpen()) {
            db.open();
        }

        if (db.isOpen()) {
            QSqlQuery updateQuery(db);
            updateQuery.prepare("UPDATE messages SET isDeleted = 1 WHERE id = ?");
            updateQuery.addBindValue(msgID);

            if (updateQuery.exec()) {
                qDebug() << "[DATABASE] Local message soft-deleted successfully for MsgID:" << msgID;
            } else {
                qWarning() << "[DATABASE ERROR] Failed to soft-delete message:" << updateQuery.lastError().text();
            }
        }

        // UI Arayüzünü Tetikle
        QFile refreshFile("/accounts/1000/shared/misc/BerryBeep/ui_refresh_trigger.txt");
        if (refreshFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            refreshFile.write(QByteArray::number(QDateTime::currentMSecsSinceEpoch()));
            refreshFile.close();
        }

        emit messageDeletedSuccessfully(msgID);
        emit messagesUpdated();
        emit dataRefreshRequested();
        return;
    }

    // --- "FOR EVERYONE" SEÇİLDİYSE: MATRIX REDACT ---
    if (m_matrixSync) {
        m_matrixSync->setCredentials(m_url, m_accessToken, m_beeperAuth->userId());
        m_matrixSync->redactMessage(chatID, msgID);
    }
}

void Database::onDeleteMessageFinished() {
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;

    QString msgID = reply->property("msgID").toString();
    int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

    if (reply->error() == QNetworkReply::NoError) {
        qDebug() << "[DATABASE] Message deleted successfully! Status:" << httpStatus << "MsgID:" << msgID;
        emit messageDeletedSuccessfully(msgID);
    } else {
        qWarning() << "[DATABASE ERROR] Failed to delete message.";
        qWarning() << "  HTTP Status:" << httpStatus;
        qWarning() << "  Error String:" << reply->errorString();

        QByteArray errorBody = reply->readAll();
        if (!errorBody.isEmpty()) {
            qWarning() << "  Server Response:" << QString::fromUtf8(errorBody);
        }

        emit messageDeleteFailed(msgID, reply->errorString());
    }

    reply->deleteLater();
}

void Database::editMessage(const QString &chatID, const QString &msgID, const QString &text) {
    if (chatID.trimmed().isEmpty() || msgID.trimmed().isEmpty() || text.trimmed().isEmpty()) return;
    if (m_matrixSync) {
        m_matrixSync->setCredentials(m_url, m_accessToken, m_beeperAuth->userId());
        m_matrixSync->editMessage(chatID, msgID, text);
    }
}

void Database::onEditMessageFinished() {
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;

    QString msgID = reply->property("msgID").toString();
    int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

    if (reply->error() == QNetworkReply::NoError) {
        qDebug() << "[DATABASE] Message edited successfully! Status:" << httpStatus << "MsgID:" << msgID;
        emit messageEditedSuccessfully(msgID);
    } else {
        qWarning() << "[DATABASE ERROR] Failed to edit message.";
        qWarning() << "  HTTP Status:" << httpStatus;
        qWarning() << "  Error String:" << reply->errorString();

        QByteArray errorBody = reply->readAll();
        if (!errorBody.isEmpty()) {
            qWarning() << "  Server Response:" << QString::fromUtf8(errorBody);
        }

        emit messageEditFailed(msgID, reply->errorString());
    }

    reply->deleteLater();
}

void Database::deleteChat(const QString &chatID) {
    if (chatID.trimmed().isEmpty()) return;

    qDebug() << "[DATABASE] Deleting chat locally for chatID:" << chatID;

    QSqlDatabase db = QSqlDatabase::database("chats_db_conn");
    if (!db.isOpen()) {
        if (!db.open()) {
            qWarning() << "[DATABASE ERROR] Failed to open database:" << db.lastError().text();
            return; // Veritabanı açılamazsa işleme devam etme
        }
    }

    if (db.isOpen()) {
        QSqlQuery deleteQuery(db);

        // DİKKAT: 'chats' ve 'chat_id' isimlerini kendi veritabanı şemanıza göre güncelleyin.
        deleteQuery.prepare("DELETE FROM chats WHERE id = ?");
        deleteQuery.addBindValue(chatID);

        if (deleteQuery.exec()) {
            if (deleteQuery.numRowsAffected() > 0) {
                qDebug() << "[DATABASE] Local chat deleted successfully for chatID:" << chatID;
            } else {
                qDebug() << "[DATABASE] ChatID not found, no rows deleted:" << chatID;
            }
        } else {
            qWarning() << "[DATABASE ERROR] Failed to delete chat:" << deleteQuery.lastError().text();
            return; // Hata durumunda UI'ı tetiklememek için fonksiyondan çık
        }
    }

    // UI Arayüzünü Tetikle
    QFile refreshFile("/accounts/1000/shared/misc/BerryBeep/ui_refresh_trigger.txt");
    if (refreshFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        refreshFile.write(QByteArray::number(QDateTime::currentMSecsSinceEpoch()));
        refreshFile.close();
    }

    emit chatDeletedSuccessfully(chatID);
}

Q_INVOKABLE void Database::setPin(const QString &chatID, bool value) {
    qDebug() << "[DATABASE] setMute called for chat:" << chatID << "Value:" << value;

    if (chatID.isEmpty()) return;

    // 1. ADIM: Kalıcı bağlantıyı al
    QSqlDatabase db = QSqlDatabase::database("chats_db_conn");

    if (!db.isOpen()) {
        qWarning() << "[DATABASE] chats_db_conn is not open!";
        if (!db.open()) return;
    }

    // 2. ADIM: Sorguyu hazırla ve çalıştır
    // SQLite'da boolean değerleri 1 veya 0 olarak sakladığımız için dönüşümü yapıyoruz.
    QSqlQuery query(db);
    query.prepare("UPDATE chats SET isPinned = ? WHERE id = ?");
    query.addBindValue(value ? 1 : 0);
    query.addBindValue(chatID);

    if (query.exec()) {
        // Eğer en az bir satır güncellendiyse (yani chat bulunduysa) sinyal gönder
        if (query.numRowsAffected() > 0) {
            qDebug() << "[DATABASE] Chat pin status updated in DB.";

            // UI tarafındaki modelleri yenilemek için sinyal gönder
            emit dataRefreshRequested();

            // 3. ADIM: Cross-process tetikleyici (Servis tarafı için)
            // Servis'in bu değişikliği algılayıp gerekirse bildirimleri susturması sağlanır.
            QFile refreshFile("/accounts/1000/shared/misc/BerryBeep/ui_refresh_trigger.txt");
            if (refreshFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                refreshFile.write(QByteArray::number(QDateTime::currentMSecsSinceEpoch()));
                refreshFile.close();
            }
        } else {
            qWarning() << "[DATABASE] No chat found with ID:" << chatID;
        }
    } else {
        qWarning() << "[DATABASE] setMute update failed:" << query.lastError().text();
    }
}

QVariantMap Database::getImageDimensions(const QString &filePath) {
    QString cleanPath = filePath.startsWith("file://") ? QUrl(filePath).toLocalFile() : filePath;

    QImageReader reader(cleanPath);
    QSize size = reader.size(); // Sadece başlık bilgisini okur

    QVariantMap result;
    result["width"] = size.width();
    result["height"] = size.height();
    result["isValid"] = size.isValid(); // Dosya geçerli bir resim mi?

    return result;
}

QString Database::toPlainText(const QString& htmlText) {
    if (htmlText.isEmpty()) return "";

    QString plainText = htmlText;

    // 1. ADIM: En dıştaki <font face="Slate Pro"> ve </font> etiketlerini temizle
    QRegExp fontStart("^<font[^>]*>", Qt::CaseInsensitive);
    plainText.replace(fontStart, "");
    QRegExp fontEnd("</font>$", Qt::CaseInsensitive);
    plainText.replace(fontEnd, "");

    // 2. ADIM: Satır atlamalarını geri çevir (<br/> -> \n)
    plainText.replace("<br/>", "\n");
    plainText.replace("<br>", "\n");

    // 3. ADIM: Linkleri temizle (<a href="...">METİN</a> -> METİN)
    // formatMessageLinks fonksiyonunda eklenen link etiketini kaldırıp sadece görünen metni bırakıyoruz
    QRegExp aTag("<a[^>]*>(.*)</a>", Qt::CaseInsensitive);
    aTag.setMinimal(true);
    plainText.replace(aTag, "\\1");

    // 4. ADIM: Biçimlendirmeleri WhatsApp / Markdown Formatına Geri Çevir
    // DİKKAT: Qt 4.8 uyumluluğu için (.*?) yerine (.*) ve setMinimal(true) kullanıldı!

    // A) Satır İçi Kod Bloğu
    QRegExp inlineCode("<span style=\"font-family:monospace; background-color:rgba\\(0,0,0,0\\.12\\);?\">(.*)</span>", Qt::CaseInsensitive);
    inlineCode.setMinimal(true);
    plainText.replace(inlineCode, "`\\1`");

    // B) Çok Satırlı Kod Bloğu
    QRegExp multiCode("<span style=\"font-family:monospace;\">(.*)</span>", Qt::CaseInsensitive);
    multiCode.setMinimal(true);
    plainText.replace(multiCode, "```\\1```");

    // C) Kalın (Bold) - <b>metin</b> -> *metin*
    QRegExp boldTag("<b>(.*)</b>", Qt::CaseInsensitive);
    boldTag.setMinimal(true);
    plainText.replace(boldTag, "*\\1*");

    // D) İtalik (Italic) - <i>metin</i> -> _metin_
    QRegExp italicTag("<i>(.*)</i>", Qt::CaseInsensitive);
    italicTag.setMinimal(true);
    plainText.replace(italicTag, "_\\1_");

    // E) Üstü Çizili (Strikethrough) - <span style="text-decoration: line-through;">metin</span> -> ~metin~
    QRegExp strikeTag("<span style=\"text-decoration: line-through;\">(.*)</span>", Qt::CaseInsensitive);
    strikeTag.setMinimal(true);
    plainText.replace(strikeTag, "~\\1~");

    // 5. ADIM: Listeleme (•) işaretlerini veya fazladan kalan istenmeyen HTML etiketlerini sil
    QRegExp htmlTags("<[^>]+>");
    htmlTags.setMinimal(true);
    plainText.replace(htmlTags, "");

    // 6. ADIM: Formatlama sırasında (formatMessageLinks 7. adımda) eklenen kaçış (Escape) karakterlerini geri al
    plainText.replace("&amp;", "&");
    plainText.replace("&lt;", "<");
    plainText.replace("&gt;", ">");
    plainText.replace("&quot;", "\"");
    plainText.replace("&nbsp;", " ");

    return plainText;
}

void Database::startSyncLoop()
{
    m_initRun = m_settings.value("initRun", true).toBool();
    if (!m_initRun) {
        qDebug() << "[DATABASE] Setup not completed (initRun=false), retrying sync loop in 30s...";
        QTimer::singleShot(30000, this, SLOT(startSyncLoop()));
        return;
    }

    qDebug() << "[DATABASE] Starting Periodic Sync Loop...";

    if (m_syncTimer) {
        m_syncTimer->stop();
        m_syncTimer->deleteLater();
        m_syncTimer = 0;
    }

    m_syncTimer = new QTimer(this);
    connect(m_syncTimer, SIGNAL(timeout()), this, SLOT(performPeriodicSync()));

    // İlk senkronizasyonu hemen çalıştır ve zamanlayıcıyı 60 saniyeye ayarla
    // Refresh bridge login labels (phone/email/username) if still using Matrix ID placeholder
    QString waLogin = m_settings.value("network_mapping/whatsapp_loginID", "").toString();
    if (!m_accessToken.isEmpty() && (waLogin.isEmpty() || waLogin.startsWith("@"))) {
        fetchAccounts();
    }
    // Pre-fetch self Matrix profile avatar if not yet cached locally
    if (!m_accessToken.isEmpty() && m_beeperAuth && !m_beeperAuth->userId().isEmpty()) {
        QString selfId = m_beeperAuth->userId();
        bool hasSelfAv = false;
        QSqlDatabase avDb = QSqlDatabase::database("avatars_db_conn");
        if (avDb.isOpen()) {
            QSqlQuery aq(avDb);
            aq.prepare("SELECT localURL FROM chat_avatars WHERE chatID = ? LIMIT 1");
            aq.addBindValue(selfId);
            if (aq.exec() && aq.next()) {
                QString lp = aq.value(0).toString();
                if (!lp.isEmpty() && QFile::exists(lp)) hasSelfAv = true;
            }
        }
        if (!hasSelfAv) {
            fetchAndDownloadSelfAvatar("", selfId);
        }
    }
    performPeriodicSync();
    m_syncTimer->start(60000);
}

void Database::pauseSyncing()
{
    qDebug() << "[DATABASE] Pausing sync loop";
    if (m_syncTimer) m_syncTimer->stop();
}

void Database::resumeSyncing()
{
    qDebug() << "[DATABASE] Resuming sync loop";
    if (m_syncTimer) m_syncTimer->start();
}

void Database::refreshCardConnections(const QString &chatID)
{
    qDebug() << "[DATABASE] Refreshing pooled Hub Card DB connections & crypto keys for chat:" << chatID;
    m_settings.sync();
    m_url = m_settings.value("matrixHomeserver", m_settings.value("serverUrl")).toString();
    m_accessToken = m_settings.value("matrixAccessToken", m_settings.value("accessToken")).toString();

    initContext();
    initAvatarDatabase();

    if (m_matrixCrypto) {
        m_matrixCrypto->setCredentials(m_url, m_accessToken, m_beeperAuth->userId(), m_beeperAuth->deviceId());
        m_matrixCrypto->loadCachedKeysFromDb();
    }
    if (m_matrixSync) {
        m_matrixSync->setCredentials(m_url, m_accessToken, m_beeperAuth->userId());
        if (!chatID.isEmpty()) {
            m_matrixSync->clearFetchedRoom(chatID);
        }
    }
}

void Database::performPeriodicSync()
{
    if (m_netConfManager && !m_netConfManager->isOnline()) {
        qDebug() << "[DATABASE] Device offline, skipping sync iteration";
        return;
    }

    m_accessToken = m_settings.value("matrixAccessToken", m_settings.value("accessToken", "")).toString();
    m_url = m_settings.value("matrixHomeserver", m_settings.value("serverUrl", "")).toString();

    if (m_accessToken.isEmpty() || m_url.isEmpty() || !m_matrixSync) {
        return;
    }

    m_matrixSync->setCredentials(m_url, m_accessToken, m_beeperAuth->userId());
    m_matrixSync->startIncrementalSync(getActiveAccountIDs(), 0);
    return;

    bool isPaginating = !m_nextCursor.isEmpty();
    QUrl url(m_url + "/v1/messages/search");

    if (isPaginating) {
        url.addQueryItem("cursor", m_nextCursor);
        url.addQueryItem("direction", "before");
    } else {
        QString ts = m_lastSyncTimestamp.isEmpty() ? "1970-01-01T00:00:00Z" : m_lastSyncTimestamp;
        url.addQueryItem("dateAfter", ts);
    }
    url.addQueryItem("limit", "10");

    // Database.hpp içindeki getActiveAccountIDs() fonksiyonunu kullanıyoruz
    QStringList activeAccounts = getActiveAccountIDs();
    foreach (const QString &accountID, activeAccounts) {
        if (!accountID.isEmpty()) {
            url.addQueryItem("accountIDs", accountID);
        }
    }

    QNetworkRequest request(url);
    request.setRawHeader("Authorization", ("Bearer " + m_accessToken).toUtf8());
    request.setRawHeader("Accept", "application/json");

    if (m_syncReply) {
        m_syncReply->deleteLater();
        m_syncReply = 0;
    }

    m_syncReply = m_netManager->get(request);
    if (m_syncReply) {
        connect(m_syncReply, SIGNAL(finished()), this, SLOT(onSyncResponseReceived()));
    }
}

void Database::onSyncResponseReceived()
{
    // Sinyali gönderen reply nesnesini sender() ile alıyoruz
    QNetworkReply *reply = qobject_cast<QNetworkReply*>(sender());

    // Güvenlik kontrolü (Eğer sender null ise m_syncReply'a düş)
    if (!reply) {
        reply = m_syncReply;
    }
    if (!reply) return;

    qint64 bytesAvailable = reply->bytesAvailable();
    qDebug() << "[DATABASE] [DEBUG] Sync Response Size:" << (bytesAvailable / 1024) << "KB";

    // 1. AŞIRI BÜYÜK YANIT KORUMASI (RAM Koruması - BB10)
    if (bytesAvailable > 102400) {
        qWarning() << "[DATABASE] [WARN] Response too large! Aborting request.";
        reply->abort();
        reply->readAll();
        if (m_syncReply == reply) m_syncReply = 0;
        reply->deleteLater();
        if (m_syncTimer) m_syncTimer->start(60000);
        return;
    }

    // 2. HTTP / AĞ HATASI KORUMASI
    int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() != QNetworkReply::NoError || httpStatus >= 400) {
        qWarning() << "[DATABASE] Sync Failed! HTTP:" << httpStatus;
        m_nextCursor = "";
        if (m_syncTimer) m_syncTimer->start(60000);
        if (m_syncReply == reply) m_syncReply = 0;
        reply->deleteLater();
        return;
    }

    bool hasMore = false;
    int newMessagesCounter = 0;
    int alreadyExistingMessages = 0; // FREN MEKANİZMASI İÇİN
    int totalMessagesInBatch = 0;
    QString maxTimestampInBatch = "";

    // Kilitlenmeyi önlemek için transaction bayrakları
    bool msgInTx = false;
    bool chatInTx = false;

    try {
        QByteArray responseData = reply->readAll();
        bb::data::JsonDataAccess jda;
        QVariantMap root = jda.loadFromBuffer(responseData).toMap();
        responseData.clear(); // Ham yanıtı bellekten derhal serbest bırak

        if (jda.hasError()) throw std::runtime_error("JSON Parse Error");

        QVariantList items = root.take("items").toList();
        QVariantMap chatsMap = root.take("chats").toMap();
        hasMore = root.take("hasMore").toBool();
        QString oldestCursor = root.take("oldestCursor").toString();
        root.clear();

        if (!QSqlDatabase::contains("messages_db_conn") ||
            !QSqlDatabase::contains("chats_db_conn") ||
            !QSqlDatabase::database("messages_db_conn").isOpen() ||
            !QSqlDatabase::database("chats_db_conn").isOpen())
        {
            qWarning() << "[DATABASE] Veritabanı bağlantıları kapalı veya eksik! initDatabases tetikleniyor...";
            initContext();
        }

        QSqlDatabase msgDb = QSqlDatabase::database("messages_db_conn");
        QSqlDatabase chatDb = QSqlDatabase::database("chats_db_conn");

        if (!msgDb.isOpen() || !chatDb.isOpen()) {
            qCritical() << "[DATABASE] Kritik Hata: Veritabanları açılamadı!";
            if (m_syncTimer) m_syncTimer->start(60000);
            if (m_syncReply == reply) m_syncReply = 0;
            reply->deleteLater();
            return;
        }

        QSqlQuery msgCheck(msgDb);
        msgCheck.prepare("SELECT 1 FROM messages WHERE id = ?");

        QSqlQuery ins(msgDb);
        ins.prepare("INSERT OR REPLACE INTO messages ("
                "id, chatID, accountID, senderID, senderName, timestamp, sortKey, type, text, "
                "isSender, isUnread, attachments, reactions, editedTimestamp, isDeleted, "
                "linkedMessageID, mentions, seen) "
                "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");

        QSqlQuery chatCheck(chatDb);
        chatCheck.prepare("SELECT unreadCount, isPinned, isMuted, lastActivity, preview_json FROM chats WHERE id = ?");

        QSqlQuery upsertChat(chatDb);
        upsertChat.prepare("INSERT OR REPLACE INTO chats ("
                "id, localChatID, accountID, network, title, description, imgURL, type, "
                "isReadOnly, lastActivity, unreadCount, unreadMentionsCount, "
                "lastReadMessageSortKey, draft, reminder, snooze, "
                "isArchived, isMarkedUnread, isMuted, isPinned, isLowPriority, "
                "messageExpirySeconds, participants_json, capabilities_json, preview_json) "
                "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");

        QMap<QString, QVariantMap> latestMessagesPerChat;
        QMap<QString, QVariantMap> previewMap;
        QMap<QString, int> incomingUnreadCounts;

        // Transaction başlatma
        if (msgDb.isOpen() && msgDb.transaction()) msgInTx = true;
        if (chatDb.isOpen() && chatDb.transaction()) chatInTx = true;

        totalMessagesInBatch = items.size();
        QString msgId;
        QString nText = "";
        QString nType = "TEXT";
        bool isSender = false;
        QString senderName = "";
        QString nPreview;

        // 1. MESAJLARI İŞLE
        while (!items.isEmpty()) {
            QVariantMap msg = items.takeFirst().toMap();
            msgId = msg["id"].toString();
            QString chatId = msg["chatID"].toString();
            QString currentTs = msg["timestamp"].toString();
            nText = msg["text"].toString();
            nType = msg["type"].toString();
            isSender = msg["isSender"].toBool();
            senderName = msg["senderName"].toString();

            if (nType == "TEXT") { nPreview = nText; }
            else if (nType == "IMAGE") { nText = QString::fromUtf8("📷 Photo ") + nText; }
            else if (nType == "VIDEO" || nType == "VIDEO_MESSAGE") { nText = QString::fromUtf8("🎥 Video ") + nText; }
            else if (nType.contains("AUDIO") || nType.contains("VOICE")) { nText = QString::fromUtf8("🔉 Audio ") + nText; }
            else if (nType == "FILE") { nText = QString::fromUtf8("📄   File ") + nText; }
            else if (nType == "LOCATION") { nText = QString::fromUtf8("📍 Location ") + nText; }
            else if (nType == "STICKER") { nText = QString::fromUtf8("🌞 Sticker ") + nText; }
            else { nText = nType + " " + nText; }
            nPreview = nText;
            if (maxTimestampInBatch.isEmpty() || currentTs > maxTimestampInBatch) {
                maxTimestampInBatch = currentTs;
            }

            if (!latestMessagesPerChat.contains(chatId) ||
                currentTs > latestMessagesPerChat[chatId]["timestamp"].toString()) {

                latestMessagesPerChat[chatId] = msg;
                latestMessagesPerChat[chatId]["timestamp"] = currentTs; // Güncel zamanı tutuyoruz

                previewMap[chatId].insert("type", nType);
                previewMap[chatId].insert("isSender", isSender);
                previewMap[chatId].insert("senderName", senderName);
                previewMap[chatId].insert("text", nPreview);
                previewMap[chatId].insert("timestamp", currentTs); // ZAMAN DAMGASINI (TIMESTAMP) EKLİYORUZ
            }

            msgCheck.bindValue(0, msgId);
            msgCheck.exec();

            if (!msgCheck.next()) { // Yeni mesaj

                QString attachmentsJson = "";
                QVariantList atts = msg["attachments"].toList();
                QByteArray buffer;
                if (!atts.isEmpty()) {
                    buffer.clear();
                    jda.saveToBuffer(atts, &buffer);
                    attachmentsJson = QString::fromUtf8(buffer);
                }

                QString reactionsJson = "";
                QVariantList rawReactions = msg["reactions"].toList();
                if (!rawReactions.isEmpty()) {
                    buffer.clear();
                    jda.saveToBuffer(rawReactions, &buffer);
                    reactionsJson = QString::fromUtf8(buffer);
                }

                QString mentionsJson = "";
                QVariantList mentionsList = msg["mentions"].toList();
                if (!mentionsList.isEmpty()) {
                    buffer.clear();
                    jda.saveToBuffer(mentionsList, &buffer);
                    mentionsJson = QString::fromUtf8(buffer);
                }

                QString seenJson = "";
                QVariantMap seenMap = msg["seen"].toMap();
                if (!seenMap.isEmpty()) {
                    buffer.clear();
                    jda.saveToBuffer(seenMap, &buffer);
                    seenJson = QString::fromUtf8(buffer);
                }

                ins.bindValue(0, msgId);
                ins.bindValue(1, chatId);
                ins.bindValue(2, msg["accountID"].toString());
                ins.bindValue(3, msg["senderID"].toString());
                ins.bindValue(4, senderName);
                ins.bindValue(5, currentTs);
                ins.bindValue(6, msg["sortKey"].toString());
                ins.bindValue(7, nType);
                ins.bindValue(8, msg["text"].toString());
                ins.bindValue(9, isSender ? 1 : 0);
                ins.bindValue(10, msg["isUnread"].toBool() ? 1 : 0);
                ins.bindValue(11, attachmentsJson);
                ins.bindValue(12, reactionsJson);
                ins.bindValue(13, msg["editedTimestamp"].toString());
                ins.bindValue(14, msg["isDeleted"].toBool() ? 1 : 0);
                ins.bindValue(15, msg["linkedMessageID"].toString());
                ins.bindValue(16, mentionsJson);
                ins.bindValue(17, seenJson);

                if (ins.exec()) {
                    newMessagesCounter++;
                    if (!msg["isSender"].toBool() && msg["isUnread"].toBool()) {
                        incomingUnreadCounts[chatId]++;
                    }
                }
            } else {
                alreadyExistingMessages++;
            }
        }

        // 2. CHATLERİ İŞLE
        QStringList chatIds = chatsMap.keys();
        foreach (const QString& chatId, chatIds) {
            QVariantMap rawChat = chatsMap.take(chatId).toMap();

            chatCheck.bindValue(0, chatId);
            chatCheck.exec();

            int currentUnreadInDb = 0;
            int isPinned, isMuted;
            bool hasDbRecord = false;
            QString dbLastActivity;
            QString oldPreviewJson = "";
            QString cAccountID = rawChat["accountID"].toString();

            if (chatCheck.next()) {
                hasDbRecord = true;
                currentUnreadInDb = chatCheck.value(0).toInt();
                isPinned = chatCheck.value(1).toInt();
                isMuted = chatCheck.value(2).toInt();
                dbLastActivity = chatCheck.value(3).toString();
                oldPreviewJson=chatCheck.value(4).toString();
            } else {
                isPinned = rawChat["isPinned"].toBool() ? 1 : 0;
                isMuted = rawChat["isMuted"].toBool() ? 1 : 0;
            }

            QString apiLastActivity = rawChat.value("lastActivity", "").toString();
            QString finalLastActivity = apiLastActivity;

            // Eğer DB'deki tarih, API'den gelenden daha yeniyse, DB'dekini koru!
            if (hasDbRecord && !dbLastActivity.isEmpty() && dbLastActivity > apiLastActivity) {
                finalLastActivity = dbLastActivity;
            }

            QVariantMap batchPreview = previewMap.value(chatId);
            QString PreviewJson = oldPreviewJson; // Varsayılan olarak db'deki eski preview'i koru
            bool isNewPreviewValid = false;

            // Eğer bu batch içinde bu chat'e ait bir mesaj varsa
            if (!batchPreview.isEmpty()) {
                QString batchPreviewTs = batchPreview.value("timestamp").toString();

                // SADECE VE SADECE gelen mesaj veritabanındaki son aktiviteden daha yeniyse
                // veya veritabanında daha önce hiç kayıt/preview yoksa güncelleyelim!
                if (!hasDbRecord || oldPreviewJson.isEmpty() || batchPreviewTs >= dbLastActivity) {
                    QByteArray jsonBuffer;
                    jda.saveToBuffer(batchPreview, &jsonBuffer);
                    PreviewJson = QString::fromUtf8(jsonBuffer);
                    isNewPreviewValid = true; // Bildirim atabilmek için işaretliyoruz
                }
            }

            upsertChat.bindValue(0, rawChat.value("id", chatId).toString());
            upsertChat.bindValue(1, rawChat.value("localChatID", "").toString());
            upsertChat.bindValue(2, cAccountID);
            upsertChat.bindValue(3, rawChat.value("network", "").toString());
            upsertChat.bindValue(4, rawChat.value("title", "").toString());
            upsertChat.bindValue(5, rawChat.value("description", "").toString());
            upsertChat.bindValue(6, rawChat.value("imgURL"));
            upsertChat.bindValue(7, rawChat.value("type", "").toString());
            upsertChat.bindValue(8, rawChat.value("isReadOnly", false).toBool() ? 1 : 0);
            upsertChat.bindValue(9, finalLastActivity);
            upsertChat.bindValue(10, currentUnreadInDb + incomingUnreadCounts.value(chatId, 0));
            upsertChat.bindValue(11, rawChat.value("unreadMentionsCount", 0).toInt());
            upsertChat.bindValue(12, rawChat.value("lastReadMessageSortKey", "").toString());
            upsertChat.bindValue(13, rawChat.value("draft").toString());
            upsertChat.bindValue(14, rawChat.value("reminder").toString());
            upsertChat.bindValue(15, rawChat.value("snooze").toString());
            upsertChat.bindValue(16, rawChat.value("isArchived", false).toBool() ? 1 : 0);
            upsertChat.bindValue(17, rawChat.value("isMarkedUnread", false).toBool() ? 1 : 0);
            upsertChat.bindValue(18, isMuted);
            upsertChat.bindValue(19, isPinned);
            upsertChat.bindValue(20, rawChat.value("isLowPriority", false).toBool() ? 1 : 0);
            upsertChat.bindValue(21, rawChat.value("messageExpirySeconds", 0).toInt());

            QString participantsJsonStr = "";
            if (!rawChat.value("participants").isNull()) {
                jda.saveToBuffer(rawChat.value("participants"), &participantsJsonStr);
            }

            QString capabilitiesJsonStr = "";
            if (!rawChat.value("capabilities").isNull()) {
                jda.saveToBuffer(rawChat.value("capabilities"), &capabilitiesJsonStr);
            }

            upsertChat.bindValue(22, participantsJsonStr);
            upsertChat.bindValue(23, capabilitiesJsonStr);
            upsertChat.bindValue(24, PreviewJson);

            if (upsertChat.exec()) {
                // Sadece geçerli (gerçekten en yeni) bir mesaj geldiğinde bildirim gönder
                if (isNewPreviewValid) {
                    QString nPreviewNot = batchPreview.value("text").toString();
                    bool isSenderNot = batchPreview.value("isSender", false).toBool();

                    if (!nPreviewNot.isEmpty() && !isSenderNot && incomingUnreadCounts.value(chatId, 0) > 0) {
                        sendNotificationToService(cAccountID, chatId,
                                                  batchPreview.value("senderName", "SenderName").toString(),
                                                  batchPreview.value("type", "TEXT").toString(),
                                                  nPreviewNot);
                    }
                }
            }
        }

        // İŞLEMLER BAŞARILI -> COMMIT
        if (msgInTx) { msgDb.commit(); msgInTx = false; }
        if (chatInTx) { chatDb.commit(); chatInTx = false; }

        // SON TARİHİ CİHAZA KAYDET
        if (!maxTimestampInBatch.isEmpty() && maxTimestampInBatch > m_lastSyncTimestamp) {
            m_lastSyncTimestamp = maxTimestampInBatch;
            QSettings settings;
            settings.setValue("lastSyncTimestamp", m_lastSyncTimestamp);
        }

        // FREN MEKANİZMASI
        if (totalMessagesInBatch > 0 && alreadyExistingMessages == totalMessagesInBatch) {
            qDebug() << "[DATABASE] All messages in batch exist. Stopping pagination loop.";
            m_nextCursor = "";
        } else if (hasMore && !oldestCursor.isEmpty()) {
            m_nextCursor = oldestCursor;
        } else {
            m_nextCursor = "";
        }

        latestMessagesPerChat.clear();

    } catch (const std::bad_alloc&) {
        qCritical() << "[DATABASE] [OUT OF MEMORY] JSON Parse esnasında bellek yetersiz!";
        if (msgInTx && QSqlDatabase::database("messages_db_conn").isOpen()) QSqlDatabase::database("messages_db_conn").rollback();
        if (chatInTx && QSqlDatabase::database("chats_db_conn").isOpen()) QSqlDatabase::database("chats_db_conn").rollback();
        m_nextCursor = "";
    } catch (const std::exception& e) {
        qWarning() << "[DATABASE] [EXCEPTION]" << e.what();
        // Exception durumunda SQLite kilitli kalmasın diye ROLLBACK
        if (msgInTx && QSqlDatabase::database("messages_db_conn").isOpen()) QSqlDatabase::database("messages_db_conn").rollback();
        if (chatInTx && QSqlDatabase::database("chats_db_conn").isOpen()) QSqlDatabase::database("chats_db_conn").rollback();
        m_nextCursor = "";
    } catch (...) {
        qCritical() << "[DATABASE] [UNKNOWN EXCEPTION] Bilinmeyen bir hata oluştu!";
        if (msgInTx && QSqlDatabase::database("messages_db_conn").isOpen()) QSqlDatabase::database("messages_db_conn").rollback();
        if (chatInTx && QSqlDatabase::database("chats_db_conn").isOpen()) QSqlDatabase::database("chats_db_conn").rollback();
        m_nextCursor = "";
    }

    if (newMessagesCounter > 0) {
        emit messagesUpdated();
        QFile refreshFile("/accounts/1000/shared/misc/BerryBeep/ui_refresh_trigger.txt");
        if (refreshFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            refreshFile.write(QByteArray::number(QDateTime::currentMSecsSinceEpoch()));
            refreshFile.close();
        }
    }

    if (m_syncTimer) {
        m_syncTimer->start(!m_nextCursor.isEmpty() ? 1000 : 60000);
        bb::system::InvokeRequest request;
        request.setTarget("com.example.BerryBeepUIService");
        request.setAction("com.example.BerryBeepUIService.DELAY_SYNC");
        m_invokeManager->invoke(request);
    }

    if (m_syncReply == reply) m_syncReply = 0;
    reply->deleteLater();
}

void Database::sendNotificationToService(
    const QString &accountID,
    const QString &chatID,
    const QString &senderName,
    const QString &msgType,
    const QString &text)
{
    bb::system::InvokeRequest request;
    request.setTarget("com.example.BerryBeepUIService");
    request.setAction("com.example.BerryBeepUIService.CREATE_NOTIFICATION");

    QVariantMap payload;
    payload["accountID"] = accountID;
    payload["chatID"] = chatID;
    payload["senderName"] = senderName;
    payload["msgType"] = msgType;
    payload["text"] = text;

    QByteArray data;
    bb::data::JsonDataAccess jda;
    jda.saveToBuffer(payload, &data);

    request.setData(data);
    request.setMimeType("application/json");

    if (m_invokeManager) {
        m_invokeManager->invoke(request);
    }
}

bool Database::initAvatarDatabase() {
    bool avatarsSuccess = false;

    // Bağlantı daha önceden kalmışsa güvenli şekilde temizle
    if (QSqlDatabase::contains("avatars_db_conn")) {
        {
            QSqlDatabase oldDb = QSqlDatabase::database("avatars_db_conn");
            oldDb.close();
        }
        QSqlDatabase::removeDatabase("avatars_db_conn");
    }

    // Ayrı bir veritabanı bağlantısı ve dosyası oluşturuyoruz
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "avatars_db_conn");
        db.setDatabaseName("/accounts/1000/shared/misc/BerryBeep/avatars.db");

        if (!db.open()) {
            qCritical() << "[CRITICAL] Avatars dosyası açılamadı:" << db.lastError().text();
            return false;
        }

        QSqlQuery q(db);
        q.exec("PRAGMA journal_mode=WAL;");
        q.exec("PRAGMA synchronous=NORMAL;");
        q.exec("PRAGMA busy_timeout=5000;"); // Eşzamanlı erişim kilitlenmelerini önlemek için

        avatarsSuccess = q.exec(
            "CREATE TABLE IF NOT EXISTS chat_avatars ("
            "chatID TEXT PRIMARY KEY, "
            "imgURL TEXT, "
            "localURL TEXT"
            ")"
        );

        if (!avatarsSuccess) {
            qCritical() << "Avatars Tablo Oluşturma Hatası:" << q.lastError().text();
        } else {
            qDebug() << "Avatars veritabanı ve tablosu başarıyla hazırlandı.";
        }
    }

    return avatarsSuccess;
}

void Database::downloadAvatar(const QString &chatID, const QString &imgUrl) {
    if (chatID.isEmpty() || imgUrl.isEmpty()) return;
    if (m_downloadingAvatars.contains(chatID)) return;

    // Avoid duplicate queued entries
    for (int i = 0; i < m_avatarDownloadQueue.size(); ++i) {
        if (m_avatarDownloadQueue.at(i).first == chatID) return;
    }

    // Throttle concurrent avatar downloads to 3 so TLS handshakes don't starve search/sync
    if (m_downloadingAvatars.size() >= 3) {
        m_avatarDownloadQueue.append(qMakePair(chatID, imgUrl));
        return;
    }

    QString dirPath = "/accounts/1000/shared/misc/BerryBeep/avatars";
    QDir dir(dirPath);
    if (!dir.exists()) {
        dir.mkpath(".");
        // Galeride görünmemesi için .nomedia dosyası oluşturuyoruz
        QFile nomediaFile(dirPath + "/.nomedia");
        if (nomediaFile.open(QIODevice::WriteOnly)) {
            nomediaFile.close();
        }
    }

    QString safeChatId = QString(chatID.toUtf8().toHex());
    QString localPath = dirPath + "/" + safeChatId + ".jpg";

    qDebug() << "[DATABASE] Requesting avatar download for chatID:" << chatID << " Path:" << localPath;

    // --- URL / DOSYA YOLU DÖNÜŞTÜRME MANTIĞI ---
    QString formattedImgUrl = imgUrl;

    // Eğer gelen değer http, mxc, localmxc veya file ile başlamıyorsa (yani düz bir yerel dosya yoluysa)
    if (!formattedImgUrl.startsWith("http://") &&
        !formattedImgUrl.startsWith("https://") &&
        !formattedImgUrl.startsWith("mxc://") &&
        !formattedImgUrl.startsWith("localmxc://") &&
        !formattedImgUrl.startsWith("file://")) {

        // Windows ters bölülerini (backslash) düz bölüye (slash) çeviriyoruz
        formattedImgUrl.replace('\\', '/');

        // Sürücü harfiyle (örn. C:/) veya mutlak yolla başlıyorsa file:/// ekliyoruz
        if (formattedImgUrl.contains(":/")) {
            formattedImgUrl = "file:///" + formattedImgUrl;
        } else if (formattedImgUrl.startsWith("/")) {
            formattedImgUrl = "file://" + formattedImgUrl;
        } else {
            formattedImgUrl = "file:///" + formattedImgUrl;
        }
    }

    QUrl url;
    if (formattedImgUrl.startsWith("mxc://") && m_matrixSync) {
        url = m_matrixSync->mxcToDownloadUrl(formattedImgUrl);
    } else if (formattedImgUrl.startsWith("http://") || formattedImgUrl.startsWith("https://")) {
        url = QUrl(formattedImgUrl);
    } else {
        emit avatarDownloadFailed(chatID);
        return;
    }

    QMap<QString, QString> headers;
    headers["Authorization"] = "Bearer " + m_accessToken;

    m_downloadingAvatars.insert(chatID);
    ModernHttpReply* reply = m_modernHttp->get(url, headers, 30);
    reply->setProperty("chatID", chatID);
    reply->setProperty("imgURL", imgUrl);
    reply->setProperty("localPath", localPath);

    connect(reply, SIGNAL(finished()), this, SLOT(onAvatarDownloaded()));
}

void Database::processAvatarDownloadQueue() {
    while (m_downloadingAvatars.size() < 3 && !m_avatarDownloadQueue.isEmpty()) {
        QPair<QString, QString> next = m_avatarDownloadQueue.takeFirst();
        downloadAvatar(next.first, next.second);
    }
}

void Database::onAvatarDownloaded() {
    ModernHttpReply* reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;

    QString chatID = reply->property("chatID").toString();
    m_downloadingAvatars.remove(chatID);
    processAvatarDownloadQueue();

    reply->deleteLater();

    if (reply->hasError() || reply->statusCode() < 200 || reply->statusCode() >= 300) {
        qWarning() << "[DATABASE] Avatar download failed HTTP" << reply->statusCode() << reply->errorString();
        emit avatarDownloadFailed(chatID);
        return;
    }

    QString imgUrl = reply->property("imgURL").toString();
    QString localPath = reply->property("localPath").toString();

    QFile file(localPath);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(reply->readAll());
        file.close();

        // Ayrı olan avatar veritabanına kayıt işlemi
        QSqlDatabase db = QSqlDatabase::database("avatars_db_conn");
        if (db.isOpen()) {
            db.transaction(); // Güvenli işlem bloku başlatıyoruz
            QSqlQuery query(db);
            query.prepare("INSERT OR REPLACE INTO chat_avatars (chatID, imgURL, localURL) VALUES (?, ?, ?)");
            query.addBindValue(chatID);
            query.addBindValue(imgUrl);
            query.addBindValue(localPath);

            if (!query.exec()) {
                qWarning() << "[DATABASE] Failed to save avatar cache:" << query.lastError().text();
                db.rollback(); // Hata durumunda işlemi geri al
            } else {
                db.commit();   // Başarıyla diske işle
            }
        }

        emit avatarDownloaded(chatID, "file://" + localPath);
    } else {
        emit avatarDownloadFailed(chatID);
    }
}

void Database::searchContacts(const QString &accountID, const QString &cursor, const QString &searchQuery) {
    Q_UNUSED(cursor);
    if (accountID.isEmpty()) {
        emit searchContactsFinished();
        return;
    }

    // 1. Her yeni aramada sayacı 1 artırıyoruz ve bu isteğe özel ID veriyoruz
    m_searchRequestId++;
    int currentRequestId = m_searchRequestId;

    m_bridgeSearchTimer->stop();
    m_pendingBridgeSearch.active = false;

    QString trimmedQuery = searchQuery.trimmed();
    if (trimmedQuery.isEmpty()) {
        emit searchContactsFinished();
        return;
    }

    if (m_accessToken.isEmpty() || !m_modernHttp) {
        qWarning() << "[DATABASE] searchContacts: Not logged in or HTTP client unavailable, falling back to local DB.";
        emit searchContactsFinished();
        return;
    }

    // Bridged networks (WhatsApp, Telegram, Signal, Instagram, Facebook, Google Chat, etc.):
    // Query the network's bridge bot via the single cached E2EE bot room ("!wa search <query>").
    QString botUserId = bridgeBotUserIdForAccount(accountID);
    if (!botUserId.isEmpty() && m_matrixSync && m_matrixCrypto) {
        startBridgeSearch(accountID, trimmedQuery, currentRequestId);
        return;
    }

    QString base = m_url.isEmpty() ? QString("https://matrix.beeper.com") : m_url;
    while (base.endsWith('/')) base.chop(1);
    QUrl url(base + "/_matrix/client/v3/user_directory/search");

    QMap<QString, QString> headers;
    headers["Authorization"] = "Bearer " + m_accessToken;
    headers["Content-Type"] = "application/json";
    headers["Accept"] = "application/json";

    QVariantMap payload;
    payload["search_term"] = trimmedQuery;
    payload["limit"] = 50;

    QByteArray body;
    bb::data::JsonDataAccess jda;
    jda.saveToBuffer(payload, &body);

    qDebug() << "[DATABASE] Matrix user_directory/search for account:" << accountID << "query:" << trimmedQuery;
    ModernHttpReply *reply = m_modernHttp->post(url, body, headers, 30);
    if (!reply) {
        emit searchContactsFinished();
        return;
    }

    reply->setProperty("requestId", currentRequestId);
    reply->setProperty("accountID", accountID);
    reply->setProperty("searchQuery", trimmedQuery);

    connect(reply, SIGNAL(finished()), this, SLOT(onContactsFetched()));
}

struct ParsedBridgeContact {
    QString remoteId;
    QString mxid;
    QString displayName;
    QString dmRoomId;
};

void Database::startBridgeSearch(const QString &accountID, const QString &query, int requestId) {
    QString botUserId = bridgeBotUserIdForAccount(accountID);
    if (botUserId.isEmpty() || !m_modernHttp || !m_matrixSync || !m_matrixCrypto) {
        emit searchContactsFinished();
        return;
    }

    m_bridgeSearchTimer->stop();
    m_pendingBridgeSearch = PendingBridgeSearch();
    m_pendingBridgeSearch.requestId = requestId;
    m_pendingBridgeSearch.accountID = accountID;
    m_pendingBridgeSearch.botUserId = botUserId;
    m_pendingBridgeSearch.query = query;
    m_pendingBridgeSearch.commandUsed = "search";
    m_pendingBridgeSearch.active = true;
    m_lastBridgeSearchQuery = query;
    m_lastBridgeSearchIds.clear();

    QString cacheKey = bridgeBotRoomKeyForAccount(accountID);
    QString cachedBotRoom = m_settings.value(cacheKey, "").toString().trimmed();

    qDebug() << "[DATABASE] E2EE bridge contact search on" << accountID
             << "via" << botUserId
             << "query:" << query
             << "cachedBotRoom:" << cachedBotRoom;

    if (!cachedBotRoom.isEmpty()) {
        m_pendingBridgeSearch.botRoomId = cachedBotRoom;
        sendPendingBridgeSearchCommand();
    } else {
        createBridgeSearchBotRoom();
    }
}

void Database::createBridgeSearchBotRoom() {
    if (!m_pendingBridgeSearch.active || !m_modernHttp) return;

    QString base = m_url.isEmpty() ? QString("https://matrix.beeper.com") : m_url;
    while (base.endsWith('/')) base.chop(1);
    QUrl url(base + "/_matrix/client/v3/createRoom");

    QMap<QString, QString> headers;
    headers["Authorization"] = "Bearer " + m_accessToken;
    headers["Content-Type"] = "application/json";
    headers["Accept"] = "application/json";

    QVariantMap payload;
    payload["is_direct"] = true;
    payload["preset"] = "trusted_private_chat";
    QVariantList inviteList;
    inviteList.append(m_pendingBridgeSearch.botUserId);
    payload["invite"] = inviteList;

    QVariantMap encContent;
    encContent["algorithm"] = "m.megolm.v1.aes-sha2";
    QVariantMap encEvent;
    encEvent["type"] = "m.room.encryption";
    encEvent["state_key"] = "";
    encEvent["content"] = encContent;
    QVariantList initialState;
    initialState.append(encEvent);
    payload["initial_state"] = initialState;

    QByteArray jsonPayload;
    bb::data::JsonDataAccess jda;
    jda.saveToBuffer(payload, &jsonPayload);

    qDebug() << "[DATABASE] Creating E2EE bridge search room with:" << m_pendingBridgeSearch.botUserId;
    ModernHttpReply *reply = m_modernHttp->post(url, jsonPayload, headers, 20);
    if (!reply) {
        m_pendingBridgeSearch.active = false;
        emit searchContactsFinished();
        return;
    }
    reply->setProperty("requestId", m_pendingBridgeSearch.requestId);
    connect(reply, SIGNAL(finished()), this, SLOT(onBridgeSearchBotRoomCreated()));
}

void Database::onBridgeSearchBotRoomCreated() {
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;

    int reqId = reply->property("requestId").toInt();
    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    bool hasErr = reply->hasError();
    reply->deleteLater();

    if (!m_pendingBridgeSearch.active || reqId != m_searchRequestId) return;

    if (hasErr || status < 200 || status >= 300) {
        qWarning() << "[DATABASE] E2EE bridge search room creation failed HTTP" << status;
        m_pendingBridgeSearch.active = false;
        emit searchContactsFinished();
        return;
    }

    bb::data::JsonDataAccess jda;
    QString roomId = jda.loadFromBuffer(body).toMap().value("room_id").toString();
    if (roomId.isEmpty()) {
        m_pendingBridgeSearch.active = false;
        emit searchContactsFinished();
        return;
    }

    m_pendingBridgeSearch.botRoomId = roomId;
    QString cacheKey = bridgeBotRoomKeyForAccount(m_pendingBridgeSearch.accountID);
    m_settings.setValue(cacheKey, roomId);
    m_settings.sync();

    qDebug() << "[DATABASE] E2EE bridge search room created:" << roomId << "- waiting 1.2s for bot join...";
    QTimer::singleShot(1200, this, SLOT(sendPendingBridgeSearchCommand()));
}

void Database::sendPendingBridgeSearchCommand() {
    if (!m_pendingBridgeSearch.active || m_pendingBridgeSearch.botRoomId.isEmpty() ||
        m_pendingBridgeSearch.requestId != m_searchRequestId) {
        return;
    }
    QString prefix = bridgeCommandPrefixForAccount(m_pendingBridgeSearch.accountID);
    QString fullCmd = prefix.isEmpty()
        ? (m_pendingBridgeSearch.commandUsed + " " + m_pendingBridgeSearch.query)
        : (prefix + " " + m_pendingBridgeSearch.commandUsed + " " + m_pendingBridgeSearch.query);
    sendBridgeSearchCommand(m_pendingBridgeSearch.botRoomId, fullCmd);
}

void Database::sendBridgeSearchCommand(const QString &botRoomId, const QString &commandText) {
    if (!m_pendingBridgeSearch.active || !m_matrixSync || !m_matrixCrypto || botRoomId.isEmpty()) return;

    muteBridgeBotRoom(botRoomId);

    QString pendingId = "bridge_srch_" + QString::number(QDateTime::currentMSecsSinceEpoch());
    m_pendingBridgeSearch.pendingMsgId = pendingId;
    m_pendingBridgeSearch.sentTimestampMs = QDateTime::currentMSecsSinceEpoch() - 2000;
    m_pendingBridgeSearch.pollCount = 0;

    qDebug() << "[DATABASE] Sending E2EE bridge search command:" << commandText << "to room:" << botRoomId;
    m_matrixSync->sendMessage(botRoomId, pendingId, commandText);
}

void Database::pollBridgeSearchReply() {
    if (!m_pendingBridgeSearch.active || !m_modernHttp || m_pendingBridgeSearch.requestId != m_searchRequestId) {
        m_bridgeSearchTimer->stop();
        return;
    }

    m_pendingBridgeSearch.pollCount++;
    if (m_pendingBridgeSearch.pollCount > 12) {
        qWarning() << "[DATABASE] E2EE bridge contact search timed out for" << m_pendingBridgeSearch.accountID;
        m_bridgeSearchTimer->stop();
        m_pendingBridgeSearch.active = false;
        emit searchContactsFinished();
        return;
    }

    performPeriodicSync();

    QString base = m_url.isEmpty() ? QString("https://matrix.beeper.com") : m_url;
    while (base.endsWith('/')) base.chop(1);
    QString encRoom = QString::fromLatin1(QUrl::toPercentEncoding(m_pendingBridgeSearch.botRoomId));
    QUrl url = QUrl::fromEncoded((base + "/_matrix/client/v3/rooms/" + encRoom + "/messages?dir=b&limit=8").toUtf8());

    QMap<QString, QString> headers;
    headers["Authorization"] = "Bearer " + m_accessToken;
    headers["Accept"] = "application/json";

    ModernHttpReply *reply = m_modernHttp->get(url, headers, 15);
    if (!reply) return;
    reply->setProperty("requestId", m_pendingBridgeSearch.requestId);
    connect(reply, SIGNAL(finished()), this, SLOT(onBridgeSearchMessagesFetched()));
}

void Database::onBridgeSearchMessagesFetched() {
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;

    int reqId = reply->property("requestId").toInt();
    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    bool hasErr = reply->hasError();
    reply->deleteLater();

    if (!m_pendingBridgeSearch.active || reqId != m_searchRequestId) return;
    if (hasErr || status < 200 || status >= 300 || body.isEmpty()) return;

    bb::data::JsonDataAccess jda;
    QVariantList chunk = jda.loadFromBuffer(body).toMap().value("chunk").toList();

    for (int i = 0; i < chunk.size(); ++i) {
        QVariantMap ev = chunk.at(i).toMap();
        QString evType = ev.value("type").toString();
        QString senderId = ev.value("sender").toString();
        if (senderId.compare(m_pendingBridgeSearch.botUserId, Qt::CaseInsensitive) != 0) continue;

        qint64 tsMs = ev.value("origin_server_ts").toLongLong();
        if (tsMs < m_pendingBridgeSearch.sentTimestampMs) continue;

        QVariantMap content = ev.value("content").toMap();
        if (evType == "m.room.encrypted" && m_matrixCrypto) {
            QVariantMap decrypted = m_matrixCrypto->decryptMegolmEvent(m_pendingBridgeSearch.botRoomId, content);
            if (decrypted.isEmpty()) {
                qDebug() << "[DATABASE] Bridge search encrypted reply waiting for Megolm key...";
                continue;
            }
            evType = decrypted.value("type").toString();
            content = decrypted.value("content").toMap();
        }
        if (evType != "m.room.message") continue;

        QString msgBody = content.value("body").toString().trimmed();
        QString formattedBody = content.value("formatted_body").toString().trimmed();
        QString lowBody = msgBody.toLower();
        QString botEvId = ev.value("event_id").toString();
        if (!botEvId.isEmpty()) markBridgeBotEventRead(m_pendingBridgeSearch.botRoomId, botEvId);

        if (lowBody.contains("bridge bot") || lowBody.contains("for help") || lowBody.startsWith("hello, i'm")) {
            continue;
        }

        qDebug() << "[DATABASE] Bridge search reply (" << m_pendingBridgeSearch.commandUsed << "):" << msgBody.left(350);

        QList<ParsedBridgeContact> parsed;
        QRegExp codeRe("<code>([^<]+)</code>");
        QRegExp linkRe("<a\\s+[^>]*href=[\"']https://matrix\\.to/#/([^\"']+)[\"'][^>]*>([^<]*)</a>");
        QRegExp backtickRe("`([^`]+)`");
        QRegExp mxidRe("(@[A-Za-z0-9._=/-]+:[A-Za-z0-9.-]+)");
        QRegExp roomRe("(![A-Za-z0-9._=-]+:[A-Za-z0-9.-]+)");

        // 1. Parse HTML formatted_body
        if (!formattedBody.isEmpty()) {
            QStringList segments;
            if (formattedBody.contains("<li>", Qt::CaseInsensitive)) {
                QRegExp liRe("<li>(.*)</li>");
                liRe.setMinimal(true);
                int pos = 0;
                while ((pos = liRe.indexIn(formattedBody, pos)) != -1) {
                    segments << liRe.cap(1);
                    pos += liRe.matchedLength();
                }
            } else if (lowBody.startsWith("found ")) {
                segments << formattedBody;
            }

            for (int s = 0; s < segments.size(); ++s) {
                const QString &seg = segments.at(s);
                ParsedBridgeContact c;
                if (codeRe.indexIn(seg) != -1) {
                    c.remoteId = decodeBasicHtmlEntities(codeRe.cap(1)).trimmed();
                }
                int lpos = 0;
                while ((lpos = linkRe.indexIn(seg, lpos)) != -1) {
                    QString target = QUrl::fromPercentEncoding(linkRe.cap(1).toUtf8()).trimmed();
                    QString label = decodeBasicHtmlEntities(linkRe.cap(2)).trimmed();
                    if (target.startsWith("@") && c.mxid.isEmpty()) {
                        c.mxid = target;
                        if (!label.isEmpty()) c.displayName = label;
                    } else if (target.startsWith("!") && target != m_pendingBridgeSearch.botRoomId && c.dmRoomId.isEmpty()) {
                        c.dmRoomId = target;
                    }
                    lpos += linkRe.matchedLength();
                }
                if (c.displayName.isEmpty()) {
                    int slashIdx = seg.indexOf(" / ");
                    if (slashIdx != -1) {
                        QString afterSlash = seg.mid(slashIdx + 3);
                        int dmIdx = afterSlash.indexOf(" - DM portal:");
                        if (dmIdx != -1) afterSlash = afterSlash.left(dmIdx);
                        afterSlash.remove(QRegExp("<[^>]*>"));
                        c.displayName = decodeBasicHtmlEntities(afterSlash).trimmed();
                    }
                }
                if (!c.mxid.isEmpty() || !c.remoteId.isEmpty()) {
                    parsed.append(c);
                }
            }
        }

        // 2. Plain body fallback
        if (parsed.isEmpty() && !msgBody.isEmpty()) {
            QStringList lines = msgBody.split('\n', QString::SkipEmptyParts);
            for (int li = 0; li < lines.size(); ++li) {
                QString line = lines.at(li).trimmed();
                if (line.startsWith("* ") || line.startsWith("- ") || line.toLower().startsWith("found ")) {
                    ParsedBridgeContact c;
                    if (backtickRe.indexIn(line) != -1) c.remoteId = backtickRe.cap(1).trimmed();
                    QString decodedLine = QUrl::fromPercentEncoding(line.toUtf8());
                    if (mxidRe.indexIn(decodedLine) != -1) c.mxid = mxidRe.cap(1).trimmed();
                    if (roomRe.indexIn(decodedLine) != -1) {
                        QString cand = roomRe.cap(1).trimmed();
                        if (cand != m_pendingBridgeSearch.botRoomId) c.dmRoomId = cand;
                    }
                    QRegExp mdLinkRe("\\[([^\\]]+)\\]\\(https://matrix\\.to/#/@");
                    if (mdLinkRe.indexIn(line) != -1) {
                        c.displayName = mdLinkRe.cap(1).trimmed();
                    } else {
                        int slashIdx = line.indexOf(" / ");
                        if (slashIdx != -1) {
                            QString rest = line.mid(slashIdx + 3).trimmed();
                            int dmIdx = rest.indexOf(" - DM portal:");
                            if (dmIdx != -1) rest = rest.left(dmIdx).trimmed();
                            c.displayName = rest;
                        }
                    }
                    if (!c.mxid.isEmpty() || !c.remoteId.isEmpty()) parsed.append(c);
                }
            }
        }

        // 3. Save parsed server contacts into contacts.db
        QStringList profileAvatarUsers;
        if (!parsed.isEmpty()) {
            QSqlDatabase db = QSqlDatabase::database("contacts_db_conn");
            if (!db.isOpen()) db.open();
            QSqlDatabase avatarDb = QSqlDatabase::database("avatars_db_conn");
            bool avatarDbOpen = avatarDb.isOpen();
            QSqlQuery avatarQuery(avatarDb);
            if (avatarDbOpen) {
                avatarQuery.prepare("SELECT localURL FROM chat_avatars WHERE chatID = ?");
            }

            if (db.isOpen()) {
                db.transaction();
                QSqlQuery query(db);
                query.prepare("INSERT OR REPLACE INTO contacts (id, cannotMessage, accountID, email, fullName, imgURL, isSelf, phoneNumber, username) "
                              "VALUES (:id, :cannotMessage, :accountID, :email, :fullName, :imgURL, :isSelf, :phoneNumber, :username)");

                for (int pi = 0; pi < parsed.size(); ++pi) {
                    const ParsedBridgeContact &c = parsed.at(pi);
                    QString contactId = !c.mxid.isEmpty() ? c.mxid : c.remoteId;
                    if (contactId.isEmpty()) continue;

                    QString phone = extractPhoneFromMatrixUserId(c.mxid);
                    if (phone.isEmpty() && !c.remoteId.isEmpty()) {
                        QString digits = normalizeDigitsOnly(c.remoteId);
                        if (digits.size() >= 7 && digits.size() <= 15 && digits.size() >= c.remoteId.size() - 2) {
                            phone = "+" + digits;
                        }
                    }
                    QString displayName = c.displayName;
                    if (displayName.isEmpty()) {
                        displayName = !phone.isEmpty() ? phone : (!c.remoteId.isEmpty() ? c.remoteId : contactId);
                    }
                    QString uname = !c.remoteId.isEmpty() ? c.remoteId : c.mxid;

                    query.bindValue(":id", contactId);
                    query.bindValue(":cannotMessage", 0);
                    query.bindValue(":accountID", m_pendingBridgeSearch.accountID);
                    query.bindValue(":email", "");
                    query.bindValue(":fullName", displayName);
                    query.bindValue(":imgURL", "");
                    query.bindValue(":isSelf", 0);
                    query.bindValue(":phoneNumber", phone);
                    query.bindValue(":username", uname);
                    query.exec();

                    m_lastBridgeSearchIds.insert(contactId.toLower());
                    if (!c.dmRoomId.isEmpty()) {
                        m_contactDmRoomCache[contactId.toLower()] = c.dmRoomId;
                    }

                    // Queue Matrix profile avatar lookup if not already cached locally
                    if (contactId.startsWith("@") && contactId.contains(":") && profileAvatarUsers.size() < 25) {
                        bool hasLocalAvatar = false;
                        if (avatarDbOpen) {
                            avatarQuery.bindValue(0, contactId);
                            if (avatarQuery.exec() && avatarQuery.next()) {
                                QString lp = avatarQuery.value(0).toString();
                                if (!lp.isEmpty() && QFile::exists(lp)) hasLocalAvatar = true;
                            }
                            avatarQuery.finish();
                        }
                        if (!hasLocalAvatar) {
                            profileAvatarUsers.append(contactId);
                        }
                    }
                }
                db.commit();
            }

            qDebug() << "[DATABASE] E2EE bridge search saved" << parsed.size() << "contacts for" << m_pendingBridgeSearch.accountID
                     << "| queuing" << profileAvatarUsers.size() << "avatar lookups";
            m_bridgeSearchTimer->stop();
            m_pendingBridgeSearch.active = false;
            emit searchContactsFinished();

            for (int ai = 0; ai < profileAvatarUsers.size(); ++ai) {
                fetchContactAvatarUrl(profileAvatarUsers.at(ai));
            }
            return;
        }

        // 4. Automatic resolve-identifier fallback if search returned 0 or isn't supported
        bool unsupportedSearch = lowBody.contains("does not support") || lowBody.contains("unknown command");
        QString qDigits = normalizeDigitsOnly(m_pendingBridgeSearch.query);
        bool looksResolvable = (qDigits.size() >= 7) ||
                               m_pendingBridgeSearch.query.startsWith("@") ||
                               m_pendingBridgeSearch.query.contains("@");

        if (!m_pendingBridgeSearch.retriedResolve && (unsupportedSearch || looksResolvable)) {
            m_bridgeSearchTimer->stop();
            m_pendingBridgeSearch.retriedResolve = true;
            m_pendingBridgeSearch.commandUsed = "resolve-identifier";
            QString ident = m_pendingBridgeSearch.query;
            QString lowAcc = m_pendingBridgeSearch.accountID.toLower();
            if (qDigits.size() >= 7 && !ident.contains("@") &&
                (lowAcc.contains("whatsapp") || lowAcc.contains("signal") || lowAcc.contains("telegram") || lowAcc.contains("gmessages"))) {
                QString e164 = normalizePhoneE164(ident);
                if (!e164.isEmpty()) ident = e164;
            }
            m_pendingBridgeSearch.query = ident;
            qDebug() << "[DATABASE] E2EE bridge search falling back to resolve-identifier:" << ident;
            sendPendingBridgeSearchCommand();
            return;
        }

        // 5. Definitive empty/error reply
        if (!lowBody.isEmpty() && !lowBody.contains("searching") && !lowBody.contains("resolving")) {
            m_bridgeSearchTimer->stop();
            m_pendingBridgeSearch.active = false;
            emit searchContactsFinished();
            return;
        }
    }
}

void Database::fetchContactAvatarUrl(const QString &userId) {
    if (userId.isEmpty() || !userId.startsWith("@") || m_accessToken.isEmpty() || !m_modernHttp) return;
    if (m_pendingProfileAvatarFetches.contains(userId)) return;

    m_pendingProfileAvatarFetches.insert(userId);
    QString base = m_url.isEmpty() ? QString("https://matrix.beeper.com") : m_url;
    while (base.endsWith('/')) base.chop(1);
    QString encUser = QString::fromLatin1(QUrl::toPercentEncoding(userId));
    QUrl url = QUrl::fromEncoded((base + "/_matrix/client/v3/profile/" + encUser + "/avatar_url").toUtf8());

    QMap<QString, QString> headers;
    headers["Authorization"] = "Bearer " + m_accessToken;
    headers["Accept"] = "application/json";

    ModernHttpReply *reply = m_modernHttp->get(url, headers, 15);
    if (!reply) {
        m_pendingProfileAvatarFetches.remove(userId);
        return;
    }
    reply->setProperty("userId", userId);
    connect(reply, SIGNAL(finished()), this, SLOT(onContactAvatarUrlFetched()));
}

void Database::onContactAvatarUrlFetched() {
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;

    QString userId = reply->property("userId").toString();
    m_pendingProfileAvatarFetches.remove(userId);

    int status = reply->statusCode();
    QByteArray body = reply->readAll();
    bool hasErr = reply->hasError();
    reply->deleteLater();

    if (hasErr || status < 200 || status >= 300 || body.isEmpty()) return;

    bb::data::JsonDataAccess jda;
    QString avatarUrl = jda.loadFromBuffer(body).toMap().value("avatar_url").toString().trimmed();
    if (avatarUrl.isEmpty()) return;

    QSqlDatabase db = QSqlDatabase::database("contacts_db_conn");
    if (db.isOpen()) {
        QSqlQuery upd(db);
        upd.prepare("UPDATE contacts SET imgURL = ? WHERE id = ?");
        upd.addBindValue(avatarUrl);
        upd.addBindValue(userId);
        upd.exec();
    }

    downloadAvatar(userId, avatarUrl);
}

void Database::onContactsFetched() {
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;

    int replyRequestId = reply->property("requestId").toInt();
    QString accountID = reply->property("accountID").toString();
    QString searchQuery = reply->property("searchQuery").toString();
    int statusCode = reply->statusCode();
    QByteArray responseData = reply->readAll();
    bool hasNetError = reply->hasError();
    QString errString = reply->errorString();
    reply->deleteLater();

    // --- 1. KESİN KORUMA: Eski/Çöp İstekleri Ayıkla ---
    if (replyRequestId != m_searchRequestId) {
        qDebug() << "[DATABASE] Eski/İptal edilen arama isteği yakalandı. ID:" << replyRequestId;
        return;
    }

    // --- 2. AĞ / İNTERNET BAĞLANTI HATASI KONTROLÜ ---
    if (hasNetError) {
        qWarning() << "[DATABASE] Contact search network error:" << errString;
        emit searchContactsError(errString);
        return;
    }

    if (statusCode < 200 || statusCode >= 300 || responseData.isEmpty()) {
        qWarning() << "[DATABASE] user_directory/search HTTP" << statusCode << "body:" << responseData.left(300);
        // Still emit finished so local chats.db and device contacts are shown without a red banner
        emit searchContactsFinished();
        return;
    }

    bb::data::JsonDataAccess jda;
    QVariantMap root = jda.loadFromBuffer(responseData).toMap();
    if (jda.hasError()) {
        qWarning() << "[DATABASE] JSON Parse Error in onContactsFetched for account:" << accountID;
        emit searchContactsFinished();
        return;
    }

    QVariantList results = root["results"].toList();
    qDebug() << "[DATABASE] user_directory/search Account:" << accountID
             << "| Query:" << searchQuery
             << "| Total results:" << results.size();

    QString selfUserId = m_beeperAuth ? m_beeperAuth->userId() : QString();
    QStringList avatarIdsToDownload;
    QStringList avatarUrlsToDownload;

    if (!results.isEmpty()) {
        QSqlDatabase db = QSqlDatabase::database("contacts_db_conn");
        if (db.isOpen()) {
            db.transaction();
            QSqlQuery query(db);
            query.prepare("INSERT OR REPLACE INTO contacts (id, cannotMessage, accountID, email, fullName, imgURL, isSelf, phoneNumber, username) "
                          "VALUES (:id, :cannotMessage, :accountID, :email, :fullName, :imgURL, :isSelf, :phoneNumber, :username)");

            QSqlDatabase avatarDb = QSqlDatabase::database("avatars_db_conn");
            bool avatarDbOpen = avatarDb.isOpen();
            QSqlQuery avatarQuery(avatarDb);
            if (avatarDbOpen) {
                avatarQuery.prepare("SELECT imgURL, localURL FROM chat_avatars WHERE chatID = ?");
            }

            foreach (const QVariant &v, results) {
                if (replyRequestId != m_searchRequestId) {
                    db.rollback();
                    return;
                }

                QVariantMap user = v.toMap();
                QString userId = user["user_id"].toString().trimmed();
                if (userId.isEmpty()) continue;
                if (!selfUserId.isEmpty() && userId.compare(selfUserId, Qt::CaseInsensitive) == 0) continue;
                if (userId.contains("bot:", Qt::CaseInsensitive)) continue;
                if (!matchesAccountForUserId(userId, accountID)) continue;

                QString displayName = user["display_name"].toString().trimmed();
                QString avatarUrl = user["avatar_url"].toString().trimmed();
                QString phoneNumber = extractPhoneFromMatrixUserId(userId);

                if (displayName.isEmpty()) {
                    displayName = !phoneNumber.isEmpty() ? phoneNumber : userId;
                }

                query.bindValue(":id", userId);
                query.bindValue(":cannotMessage", 0);
                query.bindValue(":accountID", accountID);
                query.bindValue(":email", "");
                query.bindValue(":fullName", displayName);
                query.bindValue(":imgURL", avatarUrl);
                query.bindValue(":isSelf", 0);
                query.bindValue(":phoneNumber", phoneNumber);
                query.bindValue(":username", userId);

                if (!query.exec()) {
                    qWarning() << "[DATABASE] Contact insert error:" << query.lastError().text();
                }

                if (avatarDbOpen && !avatarUrl.isEmpty()) {
                    avatarQuery.bindValue(0, userId);
                    bool needsDownload = true;

                    if (avatarQuery.exec() && avatarQuery.next()) {
                        QString cachedImgUrl = avatarQuery.value(0).toString();
                        QString cachedLocalUrl = avatarQuery.value(1).toString();
                        if (cachedImgUrl == avatarUrl && !cachedLocalUrl.isEmpty() && QFile::exists(cachedLocalUrl)) {
                            needsDownload = false;
                        }
                    }
                    avatarQuery.finish();

                    if (needsDownload) {
                        avatarIdsToDownload.append(userId);
                        avatarUrlsToDownload.append(avatarUrl);
                    }
                }
            }
            db.commit();
        }
    }

    for (int i = 0; i < avatarIdsToDownload.size(); ++i) {
        downloadAvatar(avatarIdsToDownload[i], avatarUrlsToDownload[i]);
    }

    if (replyRequestId != m_searchRequestId) return;

    qDebug() << "[DATABASE] Contact search completed. Account:" << accountID;
    emit searchContactsFinished();
}

Q_INVOKABLE QVariantList Database::getGroupsFromDb(const QString &searchQuery, const QString &accountID) {
    QVariantList list;

    // 1. ADIM: initContext ile oluşturulan kalıcı bağlantıyı al
    QSqlDatabase db = QSqlDatabase::database("chats_db_conn");

    if (!db.isOpen()) {
        qWarning() << "[DATABASE] chats_db_conn kapalı, açılmaya çalışılıyor...";
        if (!db.open()) return list;
    }

    // 2. ADIM: Dinamik SQL sorgusunu kurgula
    // SQLite LIKE is ASCII-only case-insensitive (misses Turkish İ/I/Ş/Ğ/Ü/Ö/Ç),
    // so filter by accountID in SQL and match searchQuery with Turkish-aware folding in C++.
    QString sql = "SELECT id, title, accountID, imgURL, isReadOnly FROM chats WHERE type = 'group'";

    if (!accountID.isEmpty()) {
        sql += " AND accountID = ?";
    }

    QSqlQuery query(db);
    query.prepare(sql);

    if (!accountID.isEmpty()) {
        query.bindValue(0, accountID);
    }

    QString trimmedSearch = searchQuery.trimmed();
    QSqlDatabase avatarDb = QSqlDatabase::database("avatars_db_conn");

    // 4. ADIM: Sorguyu çalıştır ve listeyi doldur
    if (query.exec()) {
        while (query.next()) {
            // 1. Verileri al
            QString chatID = query.value(0).toString();
            QString cTitle = query.value(1).toString();
            QString lowerTitle = cTitle.toLower();

            // 2. Filtreleri uygula (Map oluşturmadan önce)
            if (lowerTitle.contains("status") || lowerTitle.contains("broadcast")) {
                continue;
            }
            if (!trimmedSearch.isEmpty() && !turkishContains(cTitle, trimmedSearch)) {
                continue;
            }

            // 3. Filtreyi geçenleri listeye ekle
            QVariantMap map;
            map["id"] = chatID;
            map["displayName"] = cTitle;
            map["network"] = query.value(2).toString();
            map["isReadOnly"] = query.value(4).toBool();
            map["type"] = "group";

            // --- EKSİK ALANLAR (QML Hata Vermesin Diye) ---
            map["number"] = "";
            map["emails"] = QStringList(); // Rehberdeki emails dizisiyle aynı tipte boş dizi

            // --- AVATAR ÖNBELLEK VE KONTROL MANTIĞI ---
            QString groupImgUrl = query.value(3).toString().trimmed();
            QString localAvatarUrl = "";
            bool needsDownload = !groupImgUrl.isEmpty();

            if (avatarDb.isOpen()) {
                QSqlQuery avatarQuery(avatarDb);
                avatarQuery.prepare("SELECT imgURL, localURL FROM chat_avatars WHERE chatID = ?");
                avatarQuery.addBindValue(chatID);
                if (avatarQuery.exec() && avatarQuery.next()) {
                    QString cachedImgUrl = avatarQuery.value(0).toString();
                    QString cachedLocalUrl = avatarQuery.value(1).toString();
                    if (!cachedLocalUrl.isEmpty() && QFile::exists(cachedLocalUrl)) {
                        localAvatarUrl = "file://" + cachedLocalUrl;
                        if (groupImgUrl.isEmpty() || cachedImgUrl == groupImgUrl) {
                            needsDownload = false;
                        }
                    }
                }
            }
            if (needsDownload) {
                downloadAvatar(chatID, groupImgUrl);
            }
            map["avatarUrl"] = localAvatarUrl;         // Boş resim URL'si (default_avatar.png'ye düşer)

            list << map;
        }
    } else {
        qWarning() << "[DATABASE] getGroupsFromDb hatası:" << query.lastError().text();
    }

    // !!! KRİTİK KONTROL: DB'den gerçekten grup dönüyor mu?
    qDebug() << "[DEBUG-GROUPS] accountID:" << accountID << " | Arama:" << searchQuery
             << " | Bulunan Grup Sayısı:" << list.size();

    return list;
}


QVariantList Database::getContactsFromDb(const QString &searchQuery, const QString &accountID) {
    QVariantList list;
    QSet<QString> seenUserIds;
    QSet<QString> seenNames;

    QSqlDatabase avatarDb = QSqlDatabase::database("avatars_db_conn");
    QString trimmedQuery = searchQuery.trimmed();

    // 1. Search existing single (DM) chats in chats.db for this account
    QSqlDatabase chatDb = QSqlDatabase::database("chats_db_conn");
    if (!chatDb.isOpen()) {
        chatDb.open();
    }
    if (chatDb.isOpen()) {
        QString chatSql = "SELECT id, title, accountID, isReadOnly, participants_json, imgURL "
                          "FROM chats WHERE type = 'single'";
        if (!accountID.isEmpty()) {
            chatSql += " AND accountID = ?";
        }

        QSqlQuery cq(chatDb);
        cq.prepare(chatSql);
        if (!accountID.isEmpty()) {
            cq.bindValue(0, accountID);
        }

        bb::data::JsonDataAccess jda;
        QString selfUserId = m_beeperAuth ? m_beeperAuth->userId() : QString();

        if (cq.exec()) {
            while (cq.next()) {
                QString chatID = cq.value(0).toString();
                QString cTitle = cq.value(1).toString().trimmed();
                QString network = cq.value(2).toString();
                bool isReadOnly = cq.value(3).toBool();
                QString pJson = cq.value(4).toString();
                QString chatImgUrl = cq.value(5).toString().trimmed();

                if (cTitle.isEmpty()) continue;
                if (!trimmedQuery.isEmpty() &&
                    !turkishContains(cTitle, trimmedQuery) &&
                    !turkishContains(pJson, trimmedQuery)) {
                    continue;
                }

                QString peerUserId;
                QString peerImgUrl;
                if (!pJson.isEmpty()) {
                    QVariantMap pObj = jda.loadFromBuffer(pJson.toUtf8()).toMap();
                    QVariantList pItems = pObj.value("items").toList();
                    for (int pi = 0; pi < pItems.size(); ++pi) {
                        QVariantMap pm = pItems.at(pi).toMap();
                        QString uid = pm.value("id").toString();
                        bool isSelf = pm.value("isSelf").toBool() || (!selfUserId.isEmpty() && uid == selfUserId);
                        if (!uid.isEmpty() && !isSelf && !uid.contains("bot:", Qt::CaseInsensitive)) {
                            peerUserId = uid;
                            peerImgUrl = pm.value("imgURL").toString().trimmed();
                            break;
                        }
                    }
                }
                if (chatImgUrl.isEmpty()) chatImgUrl = peerImgUrl;

                QString phoneNumber = extractPhoneFromMatrixUserId(peerUserId);
                QString localAvatarUrl = "";
                bool needsDownload = !chatImgUrl.isEmpty();
                if (avatarDb.isOpen()) {
                    QSqlQuery avatarQuery(avatarDb);
                    avatarQuery.prepare("SELECT imgURL, localURL FROM chat_avatars WHERE chatID = ?");
                    avatarQuery.addBindValue(chatID);
                    if (avatarQuery.exec() && avatarQuery.next()) {
                        QString cachedImgUrl = avatarQuery.value(0).toString();
                        QString localUrl = avatarQuery.value(1).toString();
                        if (!localUrl.isEmpty() && QFile::exists(localUrl)) {
                            localAvatarUrl = "file://" + localUrl;
                            if (chatImgUrl.isEmpty() || cachedImgUrl == chatImgUrl) {
                                needsDownload = false;
                            }
                        }
                    }
                }
                if (needsDownload) {
                    downloadAvatar(chatID, chatImgUrl);
                }

                QVariantMap map;
                map["id"] = chatID;
                map["chatID"] = chatID;
                map["userId"] = peerUserId;
                map["type"] = "single";
                map["isReadOnly"] = isReadOnly;
                map["displayName"] = cTitle;
                map["emails"] = QStringList();
                map["number"] = phoneNumber;
                map["username"] = peerUserId;
                map["avatarUrl"] = localAvatarUrl;
                map["network"] = network;

                list << map;
                if (!peerUserId.isEmpty()) seenUserIds.insert(peerUserId.toLower());
                seenNames.insert(cTitle.toLower());
            }
        } else {
            qWarning() << "[DATABASE] getContactsFromDb (chats) error:" << cq.lastError().text();
        }
    }

    // 2. Search contacts.db (populated from bridge bot search & Matrix user_directory/search)
    QSqlDatabase db = QSqlDatabase::database("contacts_db_conn");
    if (!db.isOpen()) {
        qWarning() << "[DATABASE] contacts_db_conn kapalı, açılmaya çalışılıyor...";
        if (!db.open()) return list;
    }

    QString sql = "SELECT id, fullName, email, phoneNumber, accountID, username, imgURL "
                  "FROM contacts WHERE 1=1";

    if (!accountID.isEmpty()) {
        sql += " AND accountID = ?";
    }

    QSqlQuery query(db);
    query.prepare(sql);

    if (!accountID.isEmpty()) {
        query.bindValue(0, accountID);
    }

    if (query.exec()) {
        while (query.next()) {
            QString contactID = query.value(0).toString();
            QString cTitle = query.value(1).toString().trimmed();
            QString email = query.value(2).toString().trimmed();
            QString phoneNumber = query.value(3).toString().trimmed();
            QString network = query.value(4).toString();
            QString username = query.value(5).toString().trimmed();
            QString contImgUrl = query.value(6).toString().trimmed();

            bool isDirectServerMatch = !trimmedQuery.isEmpty() &&
                                       !m_lastBridgeSearchQuery.isEmpty() &&
                                       turkishFold(trimmedQuery) == turkishFold(m_lastBridgeSearchQuery) &&
                                       m_lastBridgeSearchIds.contains(contactID.toLower());

            if (!trimmedQuery.isEmpty() && !isDirectServerMatch &&
                !turkishContains(cTitle, trimmedQuery) &&
                !turkishContains(phoneNumber, trimmedQuery) &&
                !turkishContains(email, trimmedQuery) &&
                !turkishContains(username, trimmedQuery) &&
                !turkishContains(contactID, trimmedQuery)) {
                continue;
            }

            if (cTitle.isEmpty()) cTitle = !phoneNumber.isEmpty() ? phoneNumber : contactID;
            if (!contactID.isEmpty() && seenUserIds.contains(contactID.toLower())) continue;
            if (!username.isEmpty() && seenUserIds.contains(username.toLower())) continue;
            if (seenNames.contains(cTitle.toLower()) && phoneNumber.isEmpty() && email.isEmpty()) continue;

            QString finalAvatarUrl = "";
            bool needsDownload = !contImgUrl.isEmpty();
            if (avatarDb.isOpen()) {
                QSqlQuery avatarQuery(avatarDb);
                avatarQuery.prepare("SELECT imgURL, localURL FROM chat_avatars WHERE chatID = ?");
                avatarQuery.addBindValue(contactID);
                if (avatarQuery.exec() && avatarQuery.next()) {
                    QString cachedImgUrl = avatarQuery.value(0).toString();
                    QString localUrl = avatarQuery.value(1).toString();
                    if (!localUrl.isEmpty() && QFile::exists(localUrl)) {
                        finalAvatarUrl = "file://" + localUrl;
                        if (contImgUrl.isEmpty() || cachedImgUrl == contImgUrl) {
                            needsDownload = false;
                        }
                    }
                }
            }
            if (needsDownload) {
                downloadAvatar(contactID, contImgUrl);
            }

            QString cachedDmRoom = m_contactDmRoomCache.value(contactID.toLower());
            QVariantMap map;
            map["id"] = contactID;
            map["chatID"] = cachedDmRoom;
            map["userId"] = contactID.startsWith("@") ? contactID : username;
            map["type"] = "single";
            map["isReadOnly"] = false;
            map["displayName"] = cTitle;
            map["emails"] = email.isEmpty() ? QStringList() : (QStringList() << email);
            map["number"] = phoneNumber;
            map["username"] = username;
            map["avatarUrl"] = finalAvatarUrl;
            map["network"] = network;

            list << map;
            if (!contactID.isEmpty()) seenUserIds.insert(contactID.toLower());
        }
    } else {
        qWarning() << "[DATABASE] getContactsFromDb hatası:" << query.lastError().text();
    }

    qDebug() << "[DEBUG-CONTACTS] accountID:" << accountID << " | Arama:" << searchQuery
             << " | Bulunan Contact Sayısı:" << list.size();

    return list;
}

QVariantList Database::getChatParticipants(const QString &chatID, const QString &accountID) {
    QVariantList participantsList;
    qDebug() << "[DEBUG] getChatParticipantsWithAvatars başladı. ChatID:" << chatID << "| AccountID:" << accountID;

    QSqlDatabase chatsDb = QSqlDatabase::database("chats_db_conn");
    if (!chatsDb.isOpen()) {
        qWarning() << "[DEBUG ERROR] chats_db_conn bağlantısı açık değil!";
        return participantsList;
    }

    QSqlQuery chatsQuery(chatsDb);
    chatsQuery.prepare("SELECT participants_json FROM chats WHERE id = ?");
    chatsQuery.addBindValue(chatID);

    QString jsonStr = "";
    if (chatsQuery.exec() && chatsQuery.next()) {
        jsonStr = chatsQuery.value(0).toString();
    }

    if (jsonStr.isEmpty()) return participantsList;

    bb::data::JsonDataAccess jda;
    QVariantMap root = jda.loadFromBuffer(jsonStr.toUtf8()).toMap();
    if (jda.hasError()) return participantsList;

    QVariantList items = root["items"].toList();
    if (items.isEmpty()) return participantsList;

    QSqlDatabase avatarDb = QSqlDatabase::database("avatars_db_conn");
    bool avatarDbOpen = avatarDb.isOpen();
    QSqlQuery avatarQuery(avatarDb);
    if (avatarDbOpen) {
        avatarQuery.prepare("SELECT imgURL, localURL FROM chat_avatars WHERE chatID = ?");
    }

    for (int i = 0; i < items.size(); ++i) {
        QVariantMap participant = items[i].toMap();

        bool isSelf = participant["isSelf"].toBool();
        QString phoneNumber = participant["phoneNumber"].toString();
        QString partImgUrl = participant["imgURL"].toString();
        QString partID = participant["id"].toString();

        // Hide Beeper's internal bridge bot accounts (e.g. @whatsappbot:beeper.local) from Chat Info member list
        QString lowPartID = partID.toLower();
        if (!isSelf && (lowPartID.endsWith("bot:beeper.local") || lowPartID.endsWith("bot:beeper.com"))) {
            continue;
        }

        // 1. isSelf: true olan kişi için özel işlemler
        if (isSelf) {
            participant["fullName"] = "You";
            participant["imgURL"] = "";

            QString selfMatrixId = m_beeperAuth ? m_beeperAuth->userId() : "";
            QString selfLookupID = !partID.isEmpty() ? partID : selfMatrixId;
            if (selfLookupID.isEmpty()) {
                selfLookupID = phoneNumber;
                if (selfLookupID.startsWith("+")) selfLookupID.remove(0, 1);
            }

            bool foundLocalSelf = false;
            if (avatarDbOpen) {
                QStringList lookupKeys;
                if (!selfLookupID.isEmpty()) lookupKeys << selfLookupID;
                if (!selfMatrixId.isEmpty() && !lookupKeys.contains(selfMatrixId)) lookupKeys << selfMatrixId;
                for (int lk = 0; lk < lookupKeys.size() && !foundLocalSelf; ++lk) {
                    avatarQuery.bindValue(0, lookupKeys.at(lk));
                    if (avatarQuery.exec() && avatarQuery.next()) {
                        QString cachedLocalUrl = avatarQuery.value(1).toString();
                        if (!cachedLocalUrl.isEmpty() && QFile::exists(cachedLocalUrl)) {
                            participant["imgURL"] = "file://" + cachedLocalUrl;
                            foundLocalSelf = true;
                        }
                    }
                }
            }
            if (!foundLocalSelf) {
                if (!partImgUrl.isEmpty() && !selfLookupID.isEmpty()) {
                    downloadAvatar(selfLookupID, partImgUrl);
                } else if (!selfLookupID.isEmpty()) {
                    fetchAndDownloadSelfAvatar(accountID, selfLookupID);
                }
            }
        } else {
            // Normal katılımcılar için telefon/ID bazlı avatar kontrolü
            QString cleanID = phoneNumber;
            if (cleanID.startsWith("+")) cleanID.remove(0, 1);
            if (cleanID.isEmpty()) cleanID = partID;

            if (avatarDbOpen && !cleanID.isEmpty()) {
                avatarQuery.bindValue(0, cleanID);
                if (avatarQuery.exec() && avatarQuery.next()) {
                    QString cachedImgUrl = avatarQuery.value(0).toString();
                    QString cachedLocalUrl = avatarQuery.value(1).toString();

                    if (cachedImgUrl == partImgUrl && !cachedLocalUrl.isEmpty() && QFile::exists(cachedLocalUrl)) {
                        participant["imgURL"] = "file://" + cachedLocalUrl;
                    } else if (!partImgUrl.isEmpty()) {
                        downloadAvatar(cleanID, partImgUrl);
                    }
                } else if (!partImgUrl.isEmpty()) {
                    QSqlQuery insertQuery(avatarDb);
                    insertQuery.prepare("INSERT OR REPLACE INTO chat_avatars (chatID, imgURL, localURL) VALUES (?, ?, '')");
                    insertQuery.addBindValue(cleanID);
                    insertQuery.addBindValue(partImgUrl);
                    insertQuery.exec();

                    downloadAvatar(cleanID, partImgUrl);
                }
                avatarQuery.finish();
            }
        }

        participantsList.append(participant);
    }

    // isSelf: true olan öğeyi bulup en başa taşıyalım
    int selfIndex = -1;
    QVariantMap selfItem;

    for (int i = 0; i < participantsList.size(); ++i) {
        QVariantMap map = participantsList[i].toMap();
        if (map["isSelf"].toBool()) {
            selfIndex = i;
            selfItem = map;
            break;
        }
    }

    if (selfIndex != -1) {
        participantsList.removeAt(selfIndex); // Eski yerinden kaldır
        participantsList.prepend(selfItem);    // En başa ekle
    }

    return participantsList;
}

void Database::fetchAndDownloadSelfAvatar(const QString &accountID, const QString &queryId) {
    if (!m_modernHttp || m_accessToken.isEmpty()) return;

    QString selfUserId = m_beeperAuth ? m_beeperAuth->userId() : "";
    if (selfUserId.isEmpty()) selfUserId = queryId;
    if (selfUserId.isEmpty()) return;

    QString targetKey = !queryId.isEmpty() ? queryId : selfUserId;

    // 1. Check cached bridge self avatar from /whoami first
    if (!accountID.isEmpty()) {
        QString cachedAv = m_settings.value("network_mapping/" + accountID + "_selfAvatar", "").toString().trimmed();
        if (!cachedAv.isEmpty()) {
            downloadAvatar(targetKey, cachedAv);
            if (selfUserId != targetKey) downloadAvatar(selfUserId, cachedAv);
            return;
        }
    }

    // 2. Query Beeper /whoami for bridge remote_profile avatar (works even when Matrix @user:beeper.com has no avatar_url)
    QUrl url("https://api.beeper.com/whoami");
    QMap<QString, QString> headers;
    headers["Authorization"] = "Bearer " + m_accessToken;
    headers["Accept"] = "application/json";

    ModernHttpReply *reply = m_modernHttp->get(url, headers, 20);
    if (!reply) return;

    reply->setProperty("targetAccountID", accountID);
    reply->setProperty("targetQueryID", targetKey);
    reply->setProperty("selfUserId", selfUserId);

    connect(reply, SIGNAL(finished()), this, SLOT(onSelfAvatarFetched()));
}

void Database::onSelfAvatarFetched() {
    ModernHttpReply *reply = qobject_cast<ModernHttpReply*>(sender());
    if (!reply) return;
    int statusCode = reply->statusCode();
    QByteArray responseData = reply->readAll();
    QString targetAccountID = reply->property("targetAccountID").toString();
    QString targetQueryID = reply->property("targetQueryID").toString();
    QString selfUserId = reply->property("selfUserId").toString();
    reply->deleteLater();

    if (statusCode < 200 || statusCode >= 300) {
        qWarning() << "[DATABASE] Self avatar /whoami HTTP error:" << statusCode << responseData.left(200);
        return;
    }

    bb::data::JsonDataAccess jda;
    QVariantMap root = jda.loadFromBuffer(responseData).toMap();
    if (jda.hasError()) {
        qWarning() << "[DATABASE] Self avatar JSON Parse Error";
        return;
    }

    QVariantMap userMap = root.value("user").toMap();
    QVariantMap bridges = userMap.value("bridges").toMap();
    QString chosenAvatar;
    QString fallbackAvatar;

    for (QVariantMap::const_iterator it = bridges.begin(); it != bridges.end(); ++it) {
        QString bName = it.key();
        QVariantMap remoteState = it.value().toMap().value("remoteState").toMap();
        for (QVariantMap::const_iterator rit = remoteState.begin(); rit != remoteState.end(); ++rit) {
            QVariantMap rProf = rit.value().toMap().value("remote_profile").toMap();
            QString av = rProf.value("avatar").toString().trimmed();
            if (av.isEmpty()) av = rProf.value("avatar_url").toString().trimmed();
            if (av.isEmpty()) av = rProf.value("avatarURL").toString().trimmed();
            if (!av.isEmpty()) {
                m_settings.setValue("network_mapping/" + bName + "_selfAvatar", av);
                if (!targetAccountID.isEmpty() && bName.compare(targetAccountID, Qt::CaseInsensitive) == 0) {
                    chosenAvatar = av;
                } else if (fallbackAvatar.isEmpty()) {
                    fallbackAvatar = av;
                }
            }
        }
    }

    if (chosenAvatar.isEmpty()) chosenAvatar = fallbackAvatar;
    if (chosenAvatar.isEmpty()) {
        QString userAv = userMap.value("avatar").toString().trimmed();
        if (userAv.isEmpty()) userAv = userMap.value("avatar_url").toString().trimmed();
        if (userAv.isEmpty()) userAv = userMap.value("avatarURL").toString().trimmed();
        chosenAvatar = userAv;
    }

    if (chosenAvatar.isEmpty()) {
        qDebug() << "[DATABASE] Self avatar not found in /whoami bridges. User keys:" << userMap.keys();
        return;
    }

    QString key = !targetQueryID.isEmpty() ? targetQueryID : selfUserId;
    if (!key.isEmpty()) {
        qDebug() << "[DATABASE] Self avatar URL found via /whoami. ID:" << key << "| URL:" << chosenAvatar;
        downloadAvatar(key, chosenAvatar);
        if (!selfUserId.isEmpty() && selfUserId != key) {
            downloadAvatar(selfUserId, chosenAvatar);
        }
    }
}

// ============================================================================
// FORWARDING (Cross-Network, Single & Multi-Message, Multi-Target)
// ============================================================================

QVariantList Database::getForwardAccountFilters() {
    QVariantList filters;
    QVariantMap allOpt;
    allOpt["accountID"] = "";
    allOpt["label"] = "All";
    filters.append(allOpt);

    QVariantList activeAccounts = getSelectedAccountsForMain();
    for (int i = 0; i < activeAccounts.size(); ++i) {
        QVariantMap acc = activeAccounts.at(i).toMap();
        QString accId = acc.value("accountID").toString();
        if (accId.isEmpty()) continue;
        QString netName = acc.value("network").toString();
        if (netName.isEmpty()) netName = getNetworkNameByAccountID(accId);
        if (netName.isEmpty()) netName = accId;
        QVariantMap opt;
        opt["accountID"] = accId;
        opt["label"] = netName;
        filters.append(opt);
    }
    return filters;
}

QVariantList Database::getForwardableChats(const QString &accountFilter, const QString &searchQuery) {
    QVariantList result;
    QSqlDatabase db = QSqlDatabase::database("chats_db_conn");
    if (!db.isOpen()) return result;

    QStringList activeAccIds;
    if (accountFilter.isEmpty()) {
        QVariantList activeAccounts = getSelectedAccountsForMain();
        for (int i = 0; i < activeAccounts.size(); ++i) {
            QString aid = activeAccounts.at(i).toMap().value("accountID").toString();
            if (!aid.isEmpty()) activeAccIds.append(aid);
        }
    }

    QString sql = "SELECT id, accountID, network, title, type, imgURL, lastActivity, isPinned "
                  "FROM chats WHERE (isReadOnly IS NULL OR isReadOnly = 0)";
    if (!accountFilter.isEmpty()) {
        sql += " AND accountID = :acc";
    } else if (!activeAccIds.isEmpty()) {
        QStringList accPlaceholders;
        for (int i = 0; i < activeAccIds.size(); ++i) accPlaceholders << QString(":a%1").arg(i);
        sql += " AND accountID IN (" + accPlaceholders.join(",") + ")";
    }
    QString trimmedQuery = searchQuery.trimmed();
    if (!trimmedQuery.isEmpty()) {
        sql += " AND LOWER(title) LIKE :q";
    }
    sql += " ORDER BY isPinned DESC, lastActivity DESC LIMIT 120";

    QSqlQuery q(db);
    q.prepare(sql);
    if (!accountFilter.isEmpty()) {
        q.bindValue(":acc", accountFilter);
    } else if (!activeAccIds.isEmpty()) {
        for (int i = 0; i < activeAccIds.size(); ++i) {
            q.bindValue(QString(":a%1").arg(i), activeAccIds.at(i));
        }
    }
    if (!trimmedQuery.isEmpty()) {
        q.bindValue(":q", "%" + trimmedQuery.toLower() + "%");
    }
    if (!q.exec()) {
        qWarning() << "[FORWARD] getForwardableChats error:" << q.lastError().text();
        return result;
    }

    QSqlDatabase avatarDb = QSqlDatabase::database("avatars_db_conn");
    while (q.next()) {
        QString chatID = q.value(0).toString();
        QString accountID = q.value(1).toString();
        QString network = q.value(2).toString();
        QString title = q.value(3).toString();
        QString chatType = q.value(4).toString();
        QString imgURL = q.value(5).toString();

        if (title.isEmpty()) title = chatID;
        if (network.isEmpty()) network = getNetworkNameByAccountID(accountID);

        QString localAvatarUrl = "";
        if (!imgURL.isEmpty() && avatarDb.isOpen()) {
            QSqlQuery aq(avatarDb);
            aq.prepare("SELECT localURL FROM chat_avatars WHERE chatID = ?");
            aq.addBindValue(chatID);
            if (aq.exec() && aq.next()) {
                QString lp = aq.value(0).toString();
                if (!lp.isEmpty() && QFile::exists(lp)) {
                    localAvatarUrl = "file://" + lp;
                }
            }
        }

        QVariantMap item;
        item["chatID"] = chatID;
        item["accountID"] = accountID;
        item["network"] = network;
        item["title"] = title;
        item["chatType"] = chatType.isEmpty() ? "single" : chatType;
        item["avatarUrl"] = localAvatarUrl;
        item["avatarInitial"] = getInitial(title);
        item["selected"] = false;
        result.append(item);
    }
    return result;
}

QString Database::resolveLocalMediaPathForForward(const QString &typeUpper, const QString &fileName,
                                                  const QString &msgId, const QString &timestamp,
                                                  const QString &mimeType) const {
    QString subDir = "files";
    QString prefix = "FILE";
    if (typeUpper.contains("STICKER")) { subDir = "stickers"; prefix = "STICKER"; }
    else if (typeUpper.contains("VIDEO")) { subDir = "videos"; prefix = "VIDEO"; }
    else if (typeUpper.contains("AUDIO") || typeUpper.contains("VOICE")) { subDir = "audio"; prefix = "AUDIO"; }
    else if (typeUpper.contains("IMAGE")) { subDir = "images"; prefix = "IMAGE"; }

    QString baseDir = "/accounts/1000/shared/misc/BerryBeep/" + subDir;

    if (!fileName.isEmpty()) {
        QString directPath = baseDir + "/" + fileName;
        if (QFile::exists(directPath) && QFileInfo(directPath).size() > 0) {
            return directPath;
        }
    }

    QString safeId = msgId;
    safeId.replace(QRegExp("[^A-Za-z0-9_-]"), "_");
    if (safeId.length() > 48) safeId = safeId.left(48);

    QDateTime dt = QDateTime::fromString(timestamp, Qt::ISODate);
    if (dt.isValid()) {
        dt.setTimeSpec(Qt::UTC);
        QString dateTag = dt.toLocalTime().toString("_yyMMdd_");
        QStringList exts;
        if (typeUpper.contains("STICKER")) exts << "png" << "webp";
        else if (typeUpper.contains("IMAGE")) exts << (mimeType.contains("png") ? "png" : "jpg") << "jpg" << "png";
        else if (typeUpper.contains("VIDEO")) exts << "mp4" << "webm";
        else if (typeUpper.contains("AUDIO") || typeUpper.contains("VOICE")) exts << "wav" << "ogg" << "m4a" << "mp3";
        for (int i = 0; i < exts.size(); ++i) {
            QString legacyPath = baseDir + "/" + prefix + dateTag + safeId + "." + exts.at(i);
            if (QFile::exists(legacyPath) && QFileInfo(legacyPath).size() > 0) {
                return legacyPath;
            }
        }
    }
    return "";
}

void Database::forwardMessages(const QStringList &messageIds, const QVariantList &targets) {
    if (messageIds.isEmpty() || targets.isEmpty()) {
        emit forwardFailed("No messages or targets selected.");
        return;
    }
    if (m_forwardInFlight) {
        emit forwardFailed("Another forward operation is already in progress.");
        return;
    }

    QSqlDatabase msgDb = QSqlDatabase::database("messages_db_conn");
    if (!msgDb.isOpen()) {
        emit forwardFailed("Messages database is not open.");
        return;
    }

    // Load all selected messages in strict chronological order (timestamp ASC)
    QStringList placeholders;
    for (int i = 0; i < messageIds.size(); ++i) placeholders << "?";
    QString sql = QString("SELECT id, accountID, type, text, attachments, timestamp, isDeleted "
                          "FROM messages WHERE id IN (%1) ORDER BY timestamp ASC").arg(placeholders.join(","));

    QSqlQuery q(msgDb);
    q.prepare(sql);
    for (int i = 0; i < messageIds.size(); ++i) {
        q.addBindValue(messageIds.at(i));
    }
    if (!q.exec()) {
        emit forwardFailed("Failed to load messages to forward.");
        return;
    }

    bb::data::JsonDataAccess jda;
    QList<QVariantMap> sourceMsgs;
    while (q.next()) {
        if (q.value(6).toInt() == 1) continue; // skip deleted messages
        QVariantMap sm;
        sm["sourceMsgId"] = q.value(0).toString();
        sm["sourceAccountID"] = q.value(1).toString();
        QString msgType = q.value(2).toString().toUpper();
        QString rawText = q.value(3).toString();
        QString attJson = q.value(4).toString();
        QString ts = q.value(5).toString();
        sm["timestamp"] = ts;
        sm["text"] = rawText;

        QVariantList attList;
        if (!attJson.isEmpty()) {
            attList = jda.loadFromBuffer(attJson.toUtf8()).toList();
        }

        double locLat = 0.0, locLon = 0.0;
        QString locLabel;
        if (msgType == "LOCATION" || (msgType == "TEXT" && extractLocationCoords(rawText, attList, locLat, locLon, locLabel))) {
            if (msgType == "LOCATION") {
                extractLocationCoords(rawText, attList, locLat, locLon, locLabel);
            }
            sm["type"] = "LOCATION";
            sm["lat"] = locLat;
            sm["lon"] = locLon;
            sm["locLabel"] = locLabel;
        } else if (msgType == "IMAGE" || msgType == "VIDEO" || msgType == "AUDIO" ||
                   msgType == "VOICE" || msgType == "FILE" || msgType == "STICKER") {
            sm["type"] = msgType;
            if (!attList.isEmpty()) {
                QVariantMap firstAtt = attList.first().toMap();
                sm["mxcUrl"] = firstAtt.value("srcURL").toString();
                if (sm["mxcUrl"].toString().isEmpty()) {
                    sm["mxcUrl"] = firstAtt.value("id").toString();
                }
                sm["fileName"] = firstAtt.value("fileName").toString();
                sm["mimeType"] = firstAtt.value("mimeType").toString().toLower();
                sm["fileSize"] = firstAtt.value("fileSize").toLongLong();
            }
        } else {
            sm["type"] = "TEXT";
        }

        sourceMsgs.append(sm);
    }

    if (sourceMsgs.isEmpty()) {
        emit forwardFailed("Selected messages cannot be forwarded.");
        return;
    }

    m_forwardQueue.clear();
    m_forwardTargets = targets;
    m_forwardDoneCount = 0;
    m_forwardFailedCount = 0;
    m_forwardWaitingDownloadMsgId.clear();

    // Outer loop by target, inner loop by chronological messages so each target gets messages in order
    for (int t = 0; t < targets.size(); ++t) {
        QVariantMap tgt = targets.at(t).toMap();
        QString targetAcc = tgt.value("accountID").toString();
        QString targetChat = tgt.value("chatID").toString();
        QString targetTitle = tgt.value("title").toString();
        if (targetAcc.isEmpty() || targetChat.isEmpty()) continue;

        for (int m = 0; m < sourceMsgs.size(); ++m) {
            QVariantMap job = sourceMsgs.at(m);
            job["targetAccountID"] = targetAcc;
            job["targetChatID"] = targetChat;
            job["targetTitle"] = targetTitle;
            m_forwardQueue.append(job);
        }
    }

    if (m_forwardQueue.isEmpty()) {
        emit forwardFailed("No valid target chats selected.");
        return;
    }

    m_forwardInFlight = true;
    m_forwardTotalCount = m_forwardQueue.size();
    qDebug() << "[FORWARD] Starting forward queue:" << m_forwardTotalCount << "jobs across" << targets.size() << "targets";
    emit forwardProgress(0, m_forwardTotalCount);
    processNextForwardJob();
}

QVariantMap Database::buildOptimisticPendingMsg(const QString &pendingId, const QString &accountID,
                                                const QString &chatID, const QString &type,
                                                const QString &text, const QString &localPath,
                                                double lat, double lon, const QString &locLabel) {
    QVariantMap msg;
    QString upperType = type.toUpper();
    QString displayMsg = text;
    QString cleanPath = localPath;
    if (cleanPath.startsWith("file://")) {
        cleanPath = QUrl(localPath).toLocalFile();
    }

    // Determine exact BB10 UI type from file extension when EXTERNAL_FILE
    if (upperType == "EXTERNAL_FILE" && !cleanPath.isEmpty()) {
        QString ext = QFileInfo(cleanPath).suffix().toLower();
        if (ext == "jpg" || ext == "jpeg" || ext == "png" || ext == "gif" || ext == "webp" || ext == "bmp") {
            upperType = "IMAGE";
        } else if (ext == "mp4" || ext == "webm" || ext == "mkv" || ext == "mov" || ext == "avi" || ext == "3gp") {
            upperType = "VIDEO";
        } else if (ext == "mp3" || ext == "ogg" || ext == "oga" || ext == "opus" || ext == "wav" || ext == "m4a" || ext == "aac" || ext == "flac") {
            upperType = "AUDIO";
        } else {
            upperType = "FILE";
        }
    }

    bool hasLink = false;
    QString linkUrl;
    QString linkDomain;
    if (upperType == "TEXT" && !text.trimmed().isEmpty()) {
        QString url = extractFirstUrl(text);
        if (!url.isEmpty()) {
            double tmpLat = 0.0, tmpLon = 0.0; QString tmpLbl;
            if (!extractLocationCoords(text, QVariantList(), tmpLat, tmpLon, tmpLbl)) {
                hasLink = true;
                linkUrl = url;
                linkDomain = QUrl(url).host();
                if (linkDomain.startsWith("www.")) linkDomain = linkDomain.mid(4);
                if (text.trimmed().compare(url, Qt::CaseInsensitive) == 0 ||
                    text.trimmed().compare(url + "/", Qt::CaseInsensitive) == 0) {
                    displayMsg = "";
                }
            }
        }
    }

    msg["id"] = pendingId;
    msg["chatID"] = chatID;
    msg["accountID"] = accountID;
    msg["text"] = displayMsg;
    msg["isSender"] = true;
    msg["isSeen"] = false;
    msg["isDelivered"] = false;
    msg["isPending"] = true;
    msg["type"] = upperType;
    msg["timestamp"] = QDateTime::currentDateTime().toString("hh:mm");
    msg["hasLinkPreview"] = hasLink;
    msg["linkUrl"] = linkUrl;
    msg["linkDomain"] = linkDomain;
    msg["linkTitle"] = hasLink ? linkDomain : "";
    msg["linkDescription"] = "";
    msg["linkSiteName"] = linkDomain;
    msg["linkPreviewImage"] = "";
    msg["hasMention"] = false;
    msg["mentionSenderName"] = "";
    msg["mentionText"] = "";
    msg["isMentionImg"] = false;
    msg["mentionImgRatio"] = 1.0;
    msg["mentionImgLocalUrl"] = "";

    if (upperType == "LOCATION") {
        msg["locationLat"] = lat;
        msg["locationLon"] = lon;
        msg["locationLabel"] = locLabel.isEmpty() ? QString("Location") : locLabel;
        msg["localImagePath"] = "asset:///images/ic_location.png";
        msg["isDownloading"] = false;
    } else if (upperType != "TEXT") {
        QFileInfo fi(cleanPath);
        QString ext = fi.suffix().toLower();
        msg["extension"] = ext.isEmpty() ? "" : ("." + ext);
        msg["isDownloading"] = true;
        msg["fileName"] = fi.fileName();
        qint64 bytes = fi.exists() ? fi.size() : 0;
        QString sizeStr;
        if (bytes >= 1048576) sizeStr = QString::number(bytes / 1048576.0, 'f', 1) + " MB";
        else if (bytes >= 1024) sizeStr = QString::number(bytes / 1024.0, 'f', 1) + " KB";
        else if (bytes > 0) sizeStr = QString::number(bytes) + " B";
        msg["fileSizeStr"] = sizeStr;
        msg["localImagePath"] = cleanPath.isEmpty() ? "" : ("file://" + cleanPath);
        if (upperType == "IMAGE" && !cleanPath.isEmpty() && fi.exists()) {
            msg["thumbImagePath"] = "file://" + ensureImageThumbnail(cleanPath, pendingId);
        } else {
            msg["thumbImagePath"] = "";
        }
        if ((upperType == "IMAGE" || upperType == "STICKER") && !cleanPath.isEmpty() && fi.exists()) {
            msg["size"] = getImageDimensions(cleanPath);
        } else {
            msg["size"] = QVariantMap();
        }
    } else {
        msg["extension"] = "";
        msg["isDownloading"] = false;
        msg["fileName"] = "";
        msg["fileSizeStr"] = "";
        msg["localImagePath"] = "";
        msg["size"] = QVariantMap();
    }

    return msg;
}

QString Database::getThumbPathForImage(const QString &localPath, const QString &msgId) {
    if (localPath.isEmpty()) return QString();
    QString thumb = ensureImageThumbnail(localPath, msgId);
    if (thumb.isEmpty()) return localPath;
    if (thumb.startsWith("file://") || thumb.startsWith("asset://")) return thumb;
    return "file://" + thumb;
}

void Database::pruneOldImageThumbnails() {
    m_lastThumbPruneMs = QDateTime::currentMSecsSinceEpoch();

    // Clean up legacy shared thumbs folder so BB10 Gallery never shows duplicate thumbnails
    const QString legacyThumbDirPath = "/accounts/1000/shared/misc/BerryBeep/images/thumbs";
    QDir legacyDir(legacyThumbDirPath);
    if (legacyDir.exists()) {
        QStringList legacyFiles = legacyDir.entryList(QDir::Files);
        for (int i = 0; i < legacyFiles.size(); ++i) {
            legacyDir.remove(legacyFiles.at(i));
        }
        QDir("/accounts/1000/shared/misc/BerryBeep/images").rmdir("thumbs");
        qDebug() << "[THUMBS] Removed legacy shared thumbs folder (" << legacyFiles.size() << " files)";
    }

    const QString thumbDirPath = QDir::currentPath() + "/data/thumbs";
    QDir thumbDir(thumbDirPath);
    if (!thumbDir.exists()) return;

    QStringList existingThumbs = thumbDir.entryList(QStringList() << "THUMB_*.jpg", QDir::Files);
    if (existingThumbs.isEmpty()) return;

    QSqlDatabase db = QSqlDatabase::database("messages_db_conn");
    if (!db.isOpen()) return;

    QSet<QString> keepFiles;
    QSqlQuery chatQ(db);
    if (chatQ.exec("SELECT DISTINCT chatID FROM messages")) {
        QSqlQuery topQ(db);
        topQ.prepare("SELECT id, type, linkedMessageID FROM messages WHERE chatID = ? ORDER BY sortKey DESC LIMIT 25");
        while (chatQ.next()) {
            QString cid = chatQ.value(0).toString();
            if (cid.isEmpty()) continue;
            topQ.bindValue(0, cid);
            if (topQ.exec()) {
                while (topQ.next()) {
                    QString mid = topQ.value(0).toString();
                    QString mtype = topQ.value(1).toString();
                    QString linkedId = topQ.value(2).toString();
                    if (mtype == "IMAGE" && !mid.isEmpty()) {
                        QString k = sanitizeThumbKey(mid);
                        if (!k.isEmpty()) keepFiles.insert("THUMB_" + k + ".jpg");
                    }
                    if (!linkedId.isEmpty()) {
                        QString lk = sanitizeThumbKey(linkedId);
                        if (!lk.isEmpty()) keepFiles.insert("THUMB_" + lk + ".jpg");
                    }
                }
            }
        }
    }

    int removed = 0;
    for (int i = 0; i < existingThumbs.size(); ++i) {
        const QString &fname = existingThumbs.at(i);
        if (!keepFiles.contains(fname)) {
            if (thumbDir.remove(fname)) {
                removed++;
            }
        }
    }
    if (removed > 0) {
        qDebug() << "[THUMBS] Pruned" << removed << "stale image thumbnails outside latest 25 messages per chat (kept" << (existingThumbs.size() - removed) << ")";
    }
}

void Database::processNextForwardJob() {
    if (!m_forwardInFlight) return;

    if (m_forwardQueue.isEmpty()) {
        m_forwardInFlight = false;
        m_forwardWaitingDownloadMsgId.clear();
        m_forwardActiveJob.clear();
        qDebug() << "[FORWARD] Queue completed. Sent:" << m_forwardDoneCount << "Failed:" << m_forwardFailedCount;
        emit forwardCompleted(m_forwardDoneCount, m_forwardFailedCount, m_forwardTargets);
        return;
    }

    m_forwardActiveJob = m_forwardQueue.takeFirst();
    QString targetAcc = m_forwardActiveJob.value("targetAccountID").toString();
    QString targetChat = m_forwardActiveJob.value("targetChatID").toString();
    QString type = m_forwardActiveJob.value("type").toString();
    QString text = m_forwardActiveJob.value("text").toString();
    QString pendingId = QString("pending_fwd_%1_%2").arg(QDateTime::currentMSecsSinceEpoch()).arg(qrand() % 100000);
    m_forwardActiveJob["pendingId"] = pendingId;

    if (type == "EXTERNAL_FILE") {
        QString localPath = m_forwardActiveJob.value("localPath").toString();
        if (!localPath.isEmpty() && QFile::exists(localPath)) {
            qDebug() << "[SHARE] Uploading external file:" << localPath << "-> target:" << targetChat;
            emit pendingMessageCreated(pendingId, buildOptimisticPendingMsg(pendingId, targetAcc, targetChat, "EXTERNAL_FILE", text, localPath));
            uploadAssetAndSend(localPath, targetAcc, targetChat, text, pendingId, "");
            m_forwardDoneCount++;
        } else {
            m_forwardFailedCount++;
        }
        emit forwardProgress(m_forwardDoneCount + m_forwardFailedCount, m_forwardTotalCount);
        QTimer::singleShot(500, this, SLOT(processNextForwardJob()));
        return;
    }

    if (type == "LOCATION") {
        double lat = m_forwardActiveJob.value("lat").toDouble();
        double lon = m_forwardActiveJob.value("lon").toDouble();
        QString label = m_forwardActiveJob.value("locLabel").toString();
        emit pendingMessageCreated(pendingId, buildOptimisticPendingMsg(pendingId, targetAcc, targetChat, "LOCATION", text, "", lat, lon, label));
        sendLocation(targetAcc, targetChat, pendingId, lat, lon, label, "");
        m_forwardDoneCount++;
        emit forwardProgress(m_forwardDoneCount + m_forwardFailedCount, m_forwardTotalCount);
        QTimer::singleShot(350, this, SLOT(processNextForwardJob()));
        return;
    }

    if (type == "TEXT") {
        if (!text.trimmed().isEmpty()) {
            emit pendingMessageCreated(pendingId, buildOptimisticPendingMsg(pendingId, targetAcc, targetChat, "TEXT", text));
            sendMessage(targetAcc, targetChat, pendingId, text, QVariantMap(), "");
            m_forwardDoneCount++;
        } else {
            m_forwardFailedCount++;
        }
        emit forwardProgress(m_forwardDoneCount + m_forwardFailedCount, m_forwardTotalCount);
        QTimer::singleShot(350, this, SLOT(processNextForwardJob()));
        return;
    }

    // Media message (IMAGE, VIDEO, AUDIO, VOICE, FILE, STICKER)
    QString srcMsgId = m_forwardActiveJob.value("sourceMsgId").toString();
    QString srcAccId = m_forwardActiveJob.value("sourceAccountID").toString();
    QString mxcUrl = m_forwardActiveJob.value("mxcUrl").toString();
    QString fileName = m_forwardActiveJob.value("fileName").toString();
    QString mimeType = m_forwardActiveJob.value("mimeType").toString();
    QString ts = m_forwardActiveJob.value("timestamp").toString();
    qint64 fileSize = m_forwardActiveJob.value("fileSize").toLongLong();

    QString localPath = resolveLocalMediaPathForForward(type, fileName, srcMsgId, ts, mimeType);
    if (!localPath.isEmpty()) {
        qDebug() << "[FORWARD] Re-uploading cached media:" << localPath << "-> target:" << targetChat;
        emit pendingMessageCreated(pendingId, buildOptimisticPendingMsg(pendingId, targetAcc, targetChat, type, text, localPath));
        uploadAssetAndSend(localPath, targetAcc, targetChat, text, pendingId, "");
        m_forwardDoneCount++;
        emit forwardProgress(m_forwardDoneCount + m_forwardFailedCount, m_forwardTotalCount);
        QTimer::singleShot(500, this, SLOT(processNextForwardJob()));
        return;
    }

    // Not cached locally yet -> download & decrypt first via existing downloadAttachment pipeline
    if (!mxcUrl.isEmpty()) {
        QString dlName = fileName;
        if (dlName.isEmpty()) {
            QString ext = "bin";
            if (type == "IMAGE") ext = "jpg";
            else if (type == "STICKER") ext = "png";
            else if (type == "VIDEO") ext = "mp4";
            else if (type == "AUDIO" || type == "VOICE") ext = "ogg";
            dlName = "fwd_" + QString::number(QDateTime::currentMSecsSinceEpoch()) + "." + ext;
        }
        qDebug() << "[FORWARD] Downloading & decrypting media before forward:" << srcMsgId << dlName;
        m_forwardWaitingDownloadMsgId = srcMsgId;
        downloadAttachment(mxcUrl, srcMsgId, dlName, type, srcAccId, "", fileSize);
        return;
    }

    // Fallback: if no mxcUrl and no local file, try sending caption text if any
    if (!text.trimmed().isEmpty()) {
        emit pendingMessageCreated(pendingId, buildOptimisticPendingMsg(pendingId, targetAcc, targetChat, "TEXT", text));
        sendMessage(targetAcc, targetChat, pendingId, text, QVariantMap(), "");
        m_forwardDoneCount++;
    } else {
        m_forwardFailedCount++;
    }
    emit forwardProgress(m_forwardDoneCount + m_forwardFailedCount, m_forwardTotalCount);
    QTimer::singleShot(300, this, SLOT(processNextForwardJob()));
}

void Database::onForwardMediaDownloaded(const QString &messageId, const QString &localUrl) {
    if (!m_forwardInFlight || m_forwardWaitingDownloadMsgId.isEmpty() || messageId != m_forwardWaitingDownloadMsgId) {
        return;
    }
    m_forwardWaitingDownloadMsgId.clear();

    QString targetAcc = m_forwardActiveJob.value("targetAccountID").toString();
    QString targetChat = m_forwardActiveJob.value("targetChatID").toString();
    QString type = m_forwardActiveJob.value("type").toString();
    QString text = m_forwardActiveJob.value("text").toString();
    QString pendingId = m_forwardActiveJob.value("pendingId").toString();

    qDebug() << "[FORWARD] Media ready, uploading to target:" << targetChat << "file:" << localUrl;
    emit pendingMessageCreated(pendingId, buildOptimisticPendingMsg(pendingId, targetAcc, targetChat, type, text, localUrl));
    uploadAssetAndSend(localUrl, targetAcc, targetChat, text, pendingId, "");
    m_forwardDoneCount++;
    emit forwardProgress(m_forwardDoneCount + m_forwardFailedCount, m_forwardTotalCount);
    QTimer::singleShot(500, this, SLOT(processNextForwardJob()));
}

void Database::onForwardMediaDownloadFailed(const QString &messageId, const QString &errorMsg) {
    if (!m_forwardInFlight || m_forwardWaitingDownloadMsgId.isEmpty() || messageId != m_forwardWaitingDownloadMsgId) {
        return;
    }
    qWarning() << "[FORWARD] Media download failed for" << messageId << ":" << errorMsg;
    m_forwardWaitingDownloadMsgId.clear();
    m_forwardFailedCount++;
    emit forwardProgress(m_forwardDoneCount + m_forwardFailedCount, m_forwardTotalCount);
    QTimer::singleShot(200, this, SLOT(processNextForwardJob()));
}

void Database::shareExternalContent(const QVariantMap &shareData, const QVariantList &targets, const QString &caption) {
    if (targets.isEmpty()) {
        emit forwardFailed("No target chats selected.");
        return;
    }
    if (m_forwardInFlight) {
        emit forwardFailed("Another send operation is already in progress.");
        return;
    }

    QVariantList files = shareData.value("files").toList();
    QString sharedText = shareData.value("text").toString().trimmed();
    QString trimmedCaption = caption.trimmed();

    if (files.isEmpty() && sharedText.isEmpty()) {
        emit forwardFailed("Nothing to share.");
        return;
    }

    m_forwardQueue.clear();
    m_forwardTargets = targets;
    m_forwardDoneCount = 0;
    m_forwardFailedCount = 0;
    m_forwardWaitingDownloadMsgId.clear();

    for (int t = 0; t < targets.size(); ++t) {
        QVariantMap tgt = targets.at(t).toMap();
        QString targetAcc = tgt.value("accountID").toString();
        QString targetChat = tgt.value("chatID").toString();
        QString targetTitle = tgt.value("title").toString();
        if (targetAcc.isEmpty() || targetChat.isEmpty()) continue;

        if (!files.isEmpty()) {
            for (int f = 0; f < files.size(); ++f) {
                QString fp = files.at(f).toString();
                if (fp.isEmpty() || !QFile::exists(fp)) continue;
                QVariantMap job;
                job["type"] = "EXTERNAL_FILE";
                job["localPath"] = fp;
                job["text"] = (f == 0) ? (!trimmedCaption.isEmpty() ? trimmedCaption : sharedText) : "";
                job["targetAccountID"] = targetAcc;
                job["targetChatID"] = targetChat;
                job["targetTitle"] = targetTitle;
                m_forwardQueue.append(job);
            }
        } else {
            QString finalText = sharedText;
            if (!trimmedCaption.isEmpty() && trimmedCaption != sharedText) {
                finalText = trimmedCaption + "\n" + sharedText;
            }
            QVariantMap job;
            job["type"] = "TEXT";
            job["text"] = finalText;
            job["targetAccountID"] = targetAcc;
            job["targetChatID"] = targetChat;
            job["targetTitle"] = targetTitle;
            m_forwardQueue.append(job);
        }
    }

    if (m_forwardQueue.isEmpty()) {
        emit forwardFailed("No valid files or targets to share.");
        return;
    }

    m_forwardInFlight = true;
    m_forwardTotalCount = m_forwardQueue.size();
    qDebug() << "[SHARE] Starting external share queue:" << m_forwardTotalCount << "jobs across" << targets.size() << "targets";
    emit forwardProgress(0, m_forwardTotalCount);
    processNextForwardJob();
}

static QString cleanReactionEmojiForBB10(const QString &rawKey) {
    QString cleanKey;
    cleanKey.reserve(rawKey.size());
    for (int ci = 0; ci < rawKey.size(); ++ci) {
        ushort u = rawKey.at(ci).unicode();
        if (u == 0xFE0F || u == 0xFE0E) continue;
        if (u == 0xD83C && ci + 1 < rawKey.size()) {
            ushort u2 = rawKey.at(ci + 1).unicode();
            if (u2 >= 0xDFFB && u2 <= 0xDFFF) {
                ++ci;
                continue;
            }
        }
        cleanKey.append(rawKey.at(ci));
    }
    return cleanKey.isEmpty() ? rawKey : cleanKey;
}

QVariantMap Database::getMessageReactionsDetails(const QString &chatID, const QString &messageId) {
    QVariantMap result;
    QVariantList chips;
    QVariantList items;
    result["totalCount"] = 0;
    result["chips"] = chips;
    result["items"] = items;

    if (chatID.isEmpty() || messageId.isEmpty()) return result;

    QSqlDatabase msgDb = QSqlDatabase::database("messages_db_conn");
    if (!msgDb.isOpen()) return result;

    QString reactionsJson;
    {
        QSqlQuery q(msgDb);
        q.prepare("SELECT reactions FROM messages WHERE id = ?");
        q.addBindValue(messageId);
        if (q.exec() && q.next()) {
            reactionsJson = q.value(0).toString();
        }
    }
    if (reactionsJson.isEmpty()) return result;

    bb::data::JsonDataAccess jda;
    QVariantList rList = jda.loadFromBuffer(reactionsJson.toUtf8()).toList();
    if (rList.isEmpty()) return result;

    // Build participant name & imgURL map from chats.participants_json
    QMap<QString, QString> nameMap;
    QMap<QString, QString> imgUrlMap;
    QSqlDatabase chatDb = QSqlDatabase::database("chats_db_conn");
    if (chatDb.isOpen()) {
        QSqlQuery cq(chatDb);
        cq.prepare("SELECT participants_json FROM chats WHERE id = ?");
        cq.addBindValue(chatID);
        if (cq.exec() && cq.next()) {
            QString pJson = cq.value(0).toString();
            if (!pJson.isEmpty()) {
                QVariantMap pObj = jda.loadFromBuffer(pJson.toUtf8()).toMap();
                QVariantList pItems = pObj.value("items").toList();
                for (int i = 0; i < pItems.size(); ++i) {
                    QVariantMap pm = pItems.at(i).toMap();
                    QString uid = pm.value("id").toString();
                    QString fn = pm.value("fullName").toString();
                    QString av = pm.value("imgURL").toString();
                    if (!uid.isEmpty()) {
                        if (!fn.isEmpty()) nameMap[uid] = fn;
                        if (!av.isEmpty()) imgUrlMap[uid] = av;
                    }
                }
            }
        }
    }

    QSqlDatabase avatarDb = QSqlDatabase::database("avatars_db_conn");
    QStringList loginIDs = m_settings.value("login_ids").toStringList();
    QString selfMatrixId = m_beeperAuth ? m_beeperAuth->userId() : "";

    QStringList chipOrder;
    QMap<QString, int> chipCounts;
    QVariantList selfItems;
    QVariantList otherItems;

    for (int i = 0; i < rList.size(); ++i) {
        QVariantMap rm = rList.at(i).toMap();
        QString rawKey = rm.value("reactionKey").toString().trimmed();
        if (rawKey.isEmpty()) continue;

        QString cleanKey = cleanReactionEmojiForBB10(rawKey);
        if (!chipCounts.contains(cleanKey)) {
            chipOrder.append(cleanKey);
        }
        chipCounts[cleanKey] = chipCounts.value(cleanKey, 0) + 1;

        QString pid = rm.value("participantID").toString();
        bool isSelf = !pid.isEmpty() && (loginIDs.contains(pid) || (!selfMatrixId.isEmpty() && pid == selfMatrixId));

        QString displayName;
        if (isSelf) {
            displayName = "You";
        } else {
            displayName = nameMap.value(pid);
            if (displayName.isEmpty() && !pid.isEmpty()) {
                QSqlQuery sq(msgDb);
                sq.prepare("SELECT senderName FROM messages WHERE chatID = ? AND senderID = ? AND senderName != '' LIMIT 1");
                sq.addBindValue(chatID);
                sq.addBindValue(pid);
                if (sq.exec() && sq.next()) {
                    displayName = sq.value(0).toString();
                }
            }
            if (displayName.isEmpty()) {
                displayName = pid.isEmpty() ? QString("Unknown") : pid;
            }
        }

        QString localAvatarUrl = "";
        QString remoteAvatarUrl = imgUrlMap.value(pid);
        if (avatarDb.isOpen() && !pid.isEmpty()) {
            QSqlQuery aq(avatarDb);
            aq.prepare("SELECT localURL FROM chat_avatars WHERE chatID = ? LIMIT 1");
            aq.addBindValue(pid);
            if (aq.exec() && aq.next()) {
                QString lp = aq.value(0).toString();
                if (!lp.isEmpty() && QFile::exists(lp)) {
                    localAvatarUrl = "file://" + lp;
                }
            }
            if (localAvatarUrl.isEmpty() && isSelf && !selfMatrixId.isEmpty() && selfMatrixId != pid) {
                QSqlQuery aqSelf(avatarDb);
                aqSelf.prepare("SELECT localURL FROM chat_avatars WHERE chatID = ? LIMIT 1");
                aqSelf.addBindValue(selfMatrixId);
                if (aqSelf.exec() && aqSelf.next()) {
                    QString lp = aqSelf.value(0).toString();
                    if (!lp.isEmpty() && QFile::exists(lp)) {
                        localAvatarUrl = "file://" + lp;
                    }
                }
            }
            if (localAvatarUrl.isEmpty() && !remoteAvatarUrl.isEmpty()) {
                QSqlQuery aq2(avatarDb);
                aq2.prepare("SELECT localURL FROM chat_avatars WHERE imgURL = ? LIMIT 1");
                aq2.addBindValue(remoteAvatarUrl);
                if (aq2.exec() && aq2.next()) {
                    QString lp = aq2.value(0).toString();
                    if (!lp.isEmpty() && QFile::exists(lp)) {
                        localAvatarUrl = "file://" + lp;
                    }
                }
            }
        }
        if (localAvatarUrl.isEmpty() && !pid.isEmpty()) {
            if (!remoteAvatarUrl.isEmpty()) {
                downloadAvatar(pid, remoteAvatarUrl);
            } else if (isSelf) {
                fetchAndDownloadSelfAvatar("", pid);
            }
        }

        QVariantMap item;
        item["participantID"] = pid;
        item["displayName"] = displayName;
        item["avatarUrl"] = localAvatarUrl;
        item["avatarInitial"] = getInitial(displayName);
        item["isSelf"] = isSelf;
        item["cleanKey"] = cleanKey;
        item["rawKey"] = rawKey;

        if (isSelf) {
            selfItems.append(item);
        } else {
            otherItems.append(item);
        }
    }

    for (int i = 0; i < selfItems.size(); ++i) items.append(selfItems.at(i));
    for (int i = 0; i < otherItems.size(); ++i) items.append(otherItems.at(i));

    for (int i = 0; i < chipOrder.size(); ++i) {
        QString ck = chipOrder.at(i);
        QVariantMap c;
        c["cleanKey"] = ck;
        c["count"] = chipCounts.value(ck, 1);
        chips.append(c);
    }

    result["totalCount"] = items.size();
    result["hasSelfReaction"] = !selfItems.isEmpty();
    result["chips"] = chips;
    result["items"] = items;
    return result;
}

