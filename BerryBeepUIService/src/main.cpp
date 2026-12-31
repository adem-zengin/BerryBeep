#include "service.hpp"

#include <bb/Application>
#include <QLocale>
#include <QTranslator>
#include <QFile>
#include <QTextStream>
#include <QDateTime>
#include <QDir>

using namespace bb;

static void serviceMsgHandler(QtMsgType type, const char *msg)
{
    QDir().mkpath("logs");
    QFile f("logs/service.log");
    if (f.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        QTextStream out(&f);
        const char *lvl = (type == QtDebugMsg) ? "D" : (type == QtWarningMsg) ? "W" : "E";
        out << QDateTime::currentDateTime().toString("hh:mm:ss.zzz") << " [" << lvl << "] " << msg << "\n";
        f.close();
    }
}

int main(int argc, char **argv)
{
    qInstallMsgHandler(serviceMsgHandler);
    qDebug() << "=== BerryBeepUIService started ===";

    Application app(argc, argv);

    Service srv;

    return Application::exec();
}
