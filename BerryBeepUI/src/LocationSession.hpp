#ifndef LOCATIONSESSION_HPP
#define LOCATIONSESSION_HPP

#include <QtCore/QObject>
#include <QtLocationSubset/QGeoPositionInfo>
#include <QtLocationSubset/QGeoPositionInfoSource>
#include <bb/system/InvokeManager>
#include <bb/AbstractBpsEventHandler>

using namespace QtMobilitySubset;

class LocationSession : public QObject, public bb::AbstractBpsEventHandler
{
    Q_OBJECT

    // QML tarafında koordinatları okumak için property tanımları
    Q_PROPERTY(double latitude READ latitude NOTIFY dataChanged)
    Q_PROPERTY(double longitude READ longitude NOTIFY dataChanged)
    Q_PROPERTY(double accuracy READ accuracy NOTIFY dataChanged)
    Q_PROPERTY(QString sourceLabel READ sourceLabel NOTIFY dataChanged)

public:
    explicit LocationSession(QObject *parent = 0);
    virtual ~LocationSession();

    // QML'den çağrılabilecek metodlar
    Q_INVOKABLE void startUpdates();
    Q_INVOKABLE void stopUpdates();
    Q_INVOKABLE void openLocationSettings();

    double latitude() const;
    double longitude() const;
    double accuracy() const;
    QString sourceLabel() const;

Q_SIGNALS:
    void dataChanged();
    void locationFound(double lat, double lng);
    void locationDisabled();
    void locationError(const QString &message);

private Q_SLOTS:
    void onHybridPositionUpdated(const QGeoPositionInfo &pos);
    void onNetworkPositionUpdated(const QGeoPositionInfo &pos);
    void onUpdateTimeout();

private:
    virtual void event(bps_event_t *event);
    void handlePosition(const QGeoPositionInfo &pos, bool isNetworkOnly);

    QGeoPositionInfoSource *m_positionSource;
    QGeoPositionInfoSource *m_networkSource;
    bb::system::InvokeManager *m_invokeManager;
    double m_latitude;
    double m_longitude;
    double m_bestAccuracy;
    QString m_sourceLabel;
    bool m_hasLiveFix;
    bool m_disabledReported;
    bool m_bpsActive;
};

#endif /* LOCATIONSESSION_HPP */
