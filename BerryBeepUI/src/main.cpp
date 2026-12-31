/*
 * Copyright (c) 2013-2015 BlackBerry Limited.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "applicationui.hpp"
#include "Database.hpp"
#include <bb/cascades/Application>
#include "LocationSession.hpp"

#include <QLocale>
#include <QTranslator>

#include <Qt/qdeclarativedebug.h>
#include <bb/cascades/pickers/FilePicker>
#include <bb/cascades/pickers/FilePickerMode>
#include <bb/cascades/pickers/FilePickerSortFlag>
#include <bb/cascades/pickers/FilePickerSortOrder>
#include <bb/cascades/pickers/FilePickerViewMode>
#include <bb/cascades/pickers/FileType>
#include <bb/cascades/pickers/ContactPicker>
#include <bb/cascades/pickers/ContactSelectionMode>
#include <bb/cascades/ThemeSupport>
#include <bb/cascades/VisualStyle>
#include <QSettings>
#include <QFile>
#include <QTextStream>
#include <QDateTime>
#include <QMutex>
#include <cstdio>

static QMutex s_logMutex;
static void berryBeepMsgHandler(QtMsgType type, const char *msg)
{
    QMutexLocker lock(&s_logMutex);
    const char *lvl = "D";
    if (type == QtWarningMsg) lvl = "W";
    else if (type == QtCriticalMsg) lvl = "C";
    else if (type == QtFatalMsg) lvl = "F";

    QString line = QString("%1 [%2] %3\n")
        .arg(QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz"))
        .arg(lvl)
        .arg(QString::fromUtf8(msg));

    std::fprintf(stderr, "%s", line.toUtf8().constData());
    std::fflush(stderr);

    QFile f("logs/debug.log");
    if (f.open(QIODevice::Append | QIODevice::Text)) {
        f.write(line.toUtf8());
        f.close();
    }
}

using namespace bb::cascades;

Q_DECL_EXPORT int main(int argc, char **argv)
{
    qInstallMsgHandler(berryBeepMsgHandler);
    qDebug() << "=== BerryBeepUI started ===";
    qmlRegisterType<pickers::FilePicker>("bb.cascades.pickers", 1, 0, "FilePicker");
    qmlRegisterUncreatableType<pickers::FilePickerMode>("bb.cascades.pickers", 1, 0, "FilePickerMode", "");
    qmlRegisterUncreatableType<pickers::FilePickerSortFlag>("bb.cascades.pickers", 1, 0, "FilePickerSortFlag", "");
    qmlRegisterUncreatableType<pickers::FilePickerSortOrder>("bb.cascades.pickers", 1, 0, "FilePickerSortOrder", "");
    qmlRegisterUncreatableType<pickers::FileType>("bb.cascades.pickers", 1, 0, "FileType", "");
    qmlRegisterUncreatableType<pickers::FilePickerViewMode>("bb.cascades.pickers", 1, 0, "FilePickerViewMode", "");
    qmlRegisterType<pickers::ContactPicker>("bb.cascades.pickers", 1, 0, "ContactPicker");
    qmlRegisterUncreatableType<pickers::ContactSelectionMode>("bb.cascades.pickers", 1, 0, "ContactSelectionMode", "");

    Application app(argc, argv);

    // is loaded and the application scene is set.
    qmlRegisterType<Database>("com.database.web", 1, 0, "Database");
    qmlRegisterType<LocationSession>("my.location", 1, 0, "LocationSession");
    ApplicationUI appui;

    QSettings settings;
    bool isDarkMode = settings.value("settings/darkMode", false).toBool();

    // 2. Global temayı C++ üzerinden programatik olarak set ediyoruz
    if (isDarkMode) {
        Application::instance()->themeSupport()->setVisualStyle(VisualStyle::Dark);
    } else {
        Application::instance()->themeSupport()->setVisualStyle(VisualStyle::Bright);
    }

    // Enter the application main event loop.
    return Application::exec();
}
