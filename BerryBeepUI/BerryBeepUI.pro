APP_NAME = BerryBeepUI

CONFIG += qt warn_on cascades10

include(config.pri)

LIBS += -lbb -lbbsystem
LIBS += -lbbdata -lbbdevice -lbbmultimedia
LIBS += -lbbpim
LIBS += -lbbplatform
QT += network
LIBS += -lQtLocationSubset
LIBS += -lcurl
LIBS += -lbbcascadespickers
QT += gui
LIBS += -lscreen
INCLUDEPATH += $$quote($$_PRO_FILE_PWD_/../third_party/olm-3.2.16/include)
INCLUDEPATH += $$quote($$_PRO_FILE_PWD_/../third_party/mbedtls-2.28.9/include)
INCLUDEPATH += $$quote($$_PRO_FILE_PWD_/../third_party/libwebp-1.4.0/src)
INCLUDEPATH += $$quote($$_PRO_FILE_PWD_/../third_party/opusfile-0.12/include)
INCLUDEPATH += $$quote($$_PRO_FILE_PWD_/../third_party/opus-1.4/include)
INCLUDEPATH += $$quote($$_PRO_FILE_PWD_/../third_party/libogg-1.3.5/include)
LIBS += -L$$quote($$_PRO_FILE_PWD_/../third_party/olm-3.2.16/build_bb10) -lolm -lcrypto
LIBS += -L$$quote($$_PRO_FILE_PWD_/../third_party/mbedtls-2.28.9/build_bb10) -lmbedtls -lmbedx509 -lmbedcrypto
LIBS += -L$$quote($$_PRO_FILE_PWD_/../third_party/libwebp-1.4.0/build_bb10) -lwebpdec
LIBS += -L$$quote($$_PRO_FILE_PWD_/../third_party/opus_bb10) -lopusall
SOURCES += $$quote($$_PRO_FILE_PWD_/src/SystemEmojiManager.cpp)
HEADERS += $$quote($$_PRO_FILE_PWD_/src/SystemEmojiManager.hpp)
SOURCES += $$quote($$_PRO_FILE_PWD_/src/ContactAvatarSync.cpp)
HEADERS += $$quote($$_PRO_FILE_PWD_/src/ContactAvatarSync.hpp)