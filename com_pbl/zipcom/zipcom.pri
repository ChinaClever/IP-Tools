INCLUDEPATH += $$PWD

HEADERS += \
    $$PWD/zipcom.h

SOURCES += \
    $$PWD/zipcom.cpp

# 官方 Qt 把 zlib 编进 QtCore，头文件在 include/QtZlib。
# 使用系统 zlib 的构建则链接 libz。
!exists($$[QT_INSTALL_HEADERS]/QtZlib/zlib.h) {
    unix: LIBS += -lz
}
