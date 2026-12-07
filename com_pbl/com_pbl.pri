
INCLUDEPATH += $$PWD

include(rpc/rpc.pri)
include(dtls/dtls.pri)
include(ssl/ssl.pri)
include(ssdp/ssdp.pri)
include(http/http.pri)
include(users/users.pri)
include(excel/excel.pri)
include(sqlcom/sqlcom.pri)
include(logcom/logcom.pri)
include(cfgcom/cfgcom.pri)
include(msgcom/msgcom.pri)
include(tabcom/tabcom.pri)
include(RK9800/RK9800.pri)
include(printer/printer.pri)
include(network/network.pri)
include(websocket/websocket.pri)
lessThan(QT_MAJOR_VERSION, 6) {
include(smtpclient/smtpclient.pri)
include(snmpclient/snmpclient.pri)
}
include(serialport/serialport.pri)
include(backcolour/backcolour.pri)
include(qtsingleapplication/qtsingleapplication.pri)
include(zipcom/zipcom.pri)
include(sigcom/sigcom.pri)

HEADERS += \
    $$PWD/print.h
	
SOURCES += \
    $$PWD/print.cpp

FORMS += \

RESOURCES += \
    $$PWD/images/image.qrc

win32: LIBS += -liphlpapi -lws2_32 -lwinspool

DISTFILES += \
    $$PWD/json/Json协议/test.json \
    $$PWD/json/Json协议/test.json \
    $$PWD/json/json.pri \
    $$PWD/json/json.pri




