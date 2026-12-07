QT       += core gui

greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

CONFIG += c++17

# 打包/签名实现切换：
#   默认（下面一行保持注释）：使用 com_pbl 内置 zipcom/sigcom 模块，纯 Qt 实现，
#   无需外部 gzipFile.exe / sign.exe；
#   放开注释：切回旧方案，调用运行目录下的外部工具（需随程序发布两个 exe）。
#DEFINES += IP_USE_EXTERNAL_PACKTOOL

# You can make your code fail to compile if it uses deprecated APIs.
# In order to do so, uncomment the following line.
#DEFINES += QT_DISABLE_DEPRECATED_BEFORE=0x060000    # disables all the APIs deprecated before Qt 6.0.0

include(logs/logs.pri)
include(home/home.pri)
include(setups/setups.pri)

CM_PATH = ../com_pbl
include($$CM_PATH/com_pbl.pri)

SOURCES += \
    main.cpp \
    mainwindow.cpp \
    navbarwid.cpp

HEADERS += \
    mainwindow.h \
    navbarwid.h

FORMS += \
    mainwindow.ui \
    navbarwid.ui

# Default rules for deployment.
qnx: target.path = /tmp/$${TARGET}/bin
else: unix:!android: target.path = /opt/$${TARGET}/bin
!isEmpty(target.path): INSTALLS += target
