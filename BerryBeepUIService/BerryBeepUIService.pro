APP_NAME = BerryBeepUIService


CONFIG += qt warn_on

include(config.pri)

LIBS += -lbb -lbbsystem -lbbplatform -lunifieddatasourcec
QT += network
QT += cascades sql
LIBS += -lbbdata
INCLUDEPATH += $$quote($$_PRO_FILE_PWD_/../BerryBeepUI/src)
INCLUDEPATH += $$quote($$_PRO_FILE_PWD_/../third_party/olm-3.2.16/include)
INCLUDEPATH += $$quote($$_PRO_FILE_PWD_/../third_party/mbedtls-2.28.9/include)
LIBS += -L$$quote($$_PRO_FILE_PWD_/../third_party/olm-3.2.16/build_bb10) -lolm -lcrypto
LIBS += -L$$quote($$_PRO_FILE_PWD_/../third_party/mbedtls-2.28.9/build_bb10) -lmbedtls -lmbedx509 -lmbedcrypto
SOURCES += src/HubIntegration.cpp \
           $$quote($$_PRO_FILE_PWD_/../BerryBeepUI/src/ModernHttpClient.cpp) \
           $$quote($$_PRO_FILE_PWD_/../BerryBeepUI/src/MatrixCrypto.cpp) \
           $$quote($$_PRO_FILE_PWD_/../BerryBeepUI/src/MatrixSync.cpp)
HEADERS += src/HubIntegration.hpp \
           $$quote($$_PRO_FILE_PWD_/../BerryBeepUI/src/ModernHttpClient.hpp) \
           $$quote($$_PRO_FILE_PWD_/../BerryBeepUI/src/MatrixCrypto.hpp) \
           $$quote($$_PRO_FILE_PWD_/../BerryBeepUI/src/MatrixSync.hpp)