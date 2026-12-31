#include "LocationSession.hpp"
#include <QtCore/QDebug>
#include <QtCore/QDateTime>
#include <QtCore/QUrl>
#include <bb/location/PositionErrorCode>
#include <bb/system/InvokeRequest>
#include <bps/bps.h>
#include <bps/geolocation.h>

LocationSession::LocationSession(QObject *parent)
    : QObject(parent)
    , m_positionSource(QGeoPositionInfoSource::createDefaultSource(this))
    , m_networkSource(QGeoPositionInfoSource::createDefaultSource(this))
    , m_invokeManager(new bb::system::InvokeManager(this))
    , m_latitude(0.0)
    , m_longitude(0.0)
    , m_bestAccuracy(-1.0)
    , m_sourceLabel("")
    , m_hasLiveFix(false)
    , m_disabledReported(false)
    , m_bpsActive(false)
{
    // 1. Hybrid source: GNSS (GPS/GLONASS/A-GPS) + Wi-Fi + Cell-site
    if (m_positionSource) {
        m_positionSource->setPreferredPositioningMethods(QGeoPositionInfoSource::AllPositioningMethods);
        m_positionSource->setProperty("provider", "hybrid");
        m_positionSource->setProperty("fixType", "best");
        m_positionSource->setProperty("canRunInBackground", false);
        m_positionSource->setUpdateInterval(1000);

        connect(m_positionSource, SIGNAL(positionUpdated(const QGeoPositionInfo &)),
                this, SLOT(onHybridPositionUpdated(const QGeoPositionInfo &)));
        connect(m_positionSource, SIGNAL(updateTimeout()),
                this, SLOT(onUpdateTimeout()));
    } else {
        qWarning() << "[LOCATION] Hybrid QGeoPositionInfoSource could not be created!";
    }

    // 2. Fast Network source: Wi-Fi + Cell-tower (baz istasyonu) for rapid indoor lock
    if (m_networkSource) {
        m_networkSource->setPreferredPositioningMethods(QGeoPositionInfoSource::NonSatellitePositioningMethods);
        m_networkSource->setProperty("provider", "network");
        m_networkSource->setProperty("fixType", "best");
        m_networkSource->setProperty("canRunInBackground", false);
        m_networkSource->setUpdateInterval(1000);

        connect(m_networkSource, SIGNAL(positionUpdated(const QGeoPositionInfo &)),
                this, SLOT(onNetworkPositionUpdated(const QGeoPositionInfo &)));
        connect(m_networkSource, SIGNAL(updateTimeout()),
                this, SLOT(onUpdateTimeout()));
    }
}

LocationSession::~LocationSession()
{
    stopUpdates();
}

void LocationSession::startUpdates()
{
    m_hasLiveFix = false;
    m_bestAccuracy = -1.0;
    m_disabledReported = false;
    m_sourceLabel = "";

    // Subscribe to native BPS geolocation events so GEOLOCATION_ERROR_FATAL_DISABLED
    // is caught immediately when Location Services are OFF on the device.
    if (!m_bpsActive) {
        subscribe(geolocation_get_domain());
        geolocation_set_provider(GEOLOCATION_PROVIDER_HYBRID);
        geolocation_set_period(1);
        if (geolocation_request_events(0) == BPS_SUCCESS) {
            m_bpsActive = true;
            qDebug() << "[LOCATION] BPS geolocation events started";
        } else {
            qWarning() << "[LOCATION] Failed to start BPS geolocation events";
        }
    }

    // Start fast network (Wi-Fi / Cell tower) first for indoor speed
    if (m_networkSource) {
        m_networkSource->requestUpdate(15000);
        m_networkSource->startUpdates();
    }

    // Start Hybrid (A-GPS / GNSS + Network) in parallel to refine accuracy
    if (m_positionSource) {
        m_positionSource->startUpdates();
    }
}

void LocationSession::stopUpdates()
{
    if (m_bpsActive) {
        geolocation_stop_events(0);
        unsubscribe(geolocation_get_domain());
        m_bpsActive = false;
    }
    if (m_networkSource) {
        m_networkSource->stopUpdates();
    }
    if (m_positionSource) {
        m_positionSource->stopUpdates();
    }
}

void LocationSession::event(bps_event_t *event)
{
    if (!event) return;
    if (bps_event_get_domain(event) != geolocation_get_domain()) return;

    int code = bps_event_get_code(event);
    if (code == GEOLOCATION_ERROR) {
        int errCode = geolocation_event_get_error_code(event);
        qWarning() << "[LOCATION] BPS GEOLOCATION_ERROR code:" << errCode;
        if (errCode == GEOLOCATION_ERROR_FATAL_DISABLED) {
            if (!m_disabledReported) {
                m_disabledReported = true;
                stopUpdates();
                emit locationDisabled();
            }
        } else if (errCode == GEOLOCATION_ERROR_FATAL_PERMISSION) {
            if (!m_disabledReported) {
                m_disabledReported = true;
                stopUpdates();
                emit locationError("Location permission is disabled for BerryBeep.");
            }
        }
    }
}

void LocationSession::openLocationSettings()
{
    if (!m_invokeManager) return;
    bb::system::InvokeRequest request;
    request.setTarget("sys.settings.target");
    request.setAction("bb.action.OPEN");
    request.setMimeType("settings/view");
    request.setUri(QUrl("settings://location"));
    m_invokeManager->invoke(request);
}

double LocationSession::latitude() const
{
    return m_latitude;
}

double LocationSession::longitude() const
{
    return m_longitude;
}

double LocationSession::accuracy() const
{
    return m_bestAccuracy;
}

QString LocationSession::sourceLabel() const
{
    return m_sourceLabel;
}

void LocationSession::onHybridPositionUpdated(const QGeoPositionInfo &pos)
{
    handlePosition(pos, false);
}

void LocationSession::onNetworkPositionUpdated(const QGeoPositionInfo &pos)
{
    handlePosition(pos, true);
}

void LocationSession::handlePosition(const QGeoPositionInfo &pos, bool isNetworkOnly)
{
    if (!pos.isValid() || !pos.coordinate().isValid()) return;

    double lat = pos.coordinate().latitude();
    double lon = pos.coordinate().longitude();
    if (lat == 0.0 && lon == 0.0) return;

    double acc = pos.hasAttribute(QGeoPositionInfo::HorizontalAccuracy)
        ? pos.attribute(QGeoPositionInfo::HorizontalAccuracy)
        : -1.0;

    // If we already have a good Hybrid/GPS fix (< 80m), don't downgrade it with a coarse network fix
    if (isNetworkOnly && m_hasLiveFix && m_bestAccuracy > 0.0 && m_bestAccuracy < 80.0) {
        if (acc <= 0.0 || acc > m_bestAccuracy) {
            return;
        }
    }

    m_hasLiveFix = true;
    m_latitude = lat;
    m_longitude = lon;
    if (acc > 0.0) {
        m_bestAccuracy = acc;
    }
    m_sourceLabel = isNetworkOnly ? "Network" : "Hybrid/GPS";

    qDebug() << "[LOCATION] Fix (" << m_sourceLabel << "):" << m_latitude << "," << m_longitude << "acc:" << acc << "m";

    // Once Hybrid/GPS locks with high accuracy, stop redundant network-only updates
    if (!isNetworkOnly && acc > 0.0 && acc <= 50.0 && m_networkSource) {
        m_networkSource->stopUpdates();
    }

    emit dataChanged();
    emit locationFound(m_latitude, m_longitude);
}

void LocationSession::onUpdateTimeout()
{
    QGeoPositionInfoSource *src = qobject_cast<QGeoPositionInfoSource*>(sender());
    QVariant errVar = src ? src->property("replyErrorCode") : QVariant();
    int errCode = errVar.canConvert<bb::location::PositionErrorCode::Type>()
        ? static_cast<int>(errVar.value<bb::location::PositionErrorCode::Type>())
        : errVar.toInt();
    qWarning() << "[LOCATION] updateTimeout replyErrorCode:" << errCode;

    if (errCode == bb::location::PositionErrorCode::FatalDisabled) {
        if (!m_disabledReported) {
            m_disabledReported = true;
            stopUpdates();
            emit locationDisabled();
        }
    } else if (errCode == bb::location::PositionErrorCode::FatalPermission) {
        if (!m_disabledReported) {
            m_disabledReported = true;
            stopUpdates();
            emit locationError("Location permission is disabled for BerryBeep.");
        }
    }
}
