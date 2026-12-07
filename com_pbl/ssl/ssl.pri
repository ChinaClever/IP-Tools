# -------------------------------------------------------------------
# OpenSSL 运行库子模块（ssl.pri）
#
# 背景：
#   Qt 5.15 (MinGW 64位) 不自带 OpenSSL，QSslSocket/QDtls/QSslConfiguration
#   在运行时动态加载 OpenSSL 1.1.1：
#       libssl-1_1-x64.dll / libcrypto-1_1-x64.dll
#   exe 所在目录缺少这两个库时，QSslSocket::supportsSsl() 返回 false，
#   程序启动即弹出"缺少ssl库，无法进行升级"。
#
# 做法：
#   DLL 随源码存放在 com_pbl/ssl/win64/ 下，各子工程包含 com_pbl.pri 后，
#   链接完成时自动把 DLL 复制到 exe 输出目录（debug/ 或 release/）。
#   打包发布时直接连同输出目录一起打包即可，无需再手动拷贝。
#
# 注意：
#   - 若将来切换 Qt6（需要 OpenSSL 3.x：libssl-3-x64.dll）或 32 位构建，
#     在 win64/ 同级增加对应目录并扩展 SSL_DLLS 列表即可。
#   - .gitignore 中已对 com_pbl/ssl/ 下的 *.dll 做排除豁免，确保 DLL 入库。
# -------------------------------------------------------------------

win32:contains(QT_ARCH, x86_64) {
    SSL_DLL_DIR = $$PWD/win64
    SSL_DLLS = \
        libssl-1_1-x64.dll \
        libcrypto-1_1-x64.dll

    # exe 输出目录：未显式设置 DESTDIR 时，qmake 默认输出到 debug/ 或 release/ 子目录
    isEmpty(DESTDIR) {
        build_pass:CONFIG(debug, debug|release) {
            SSL_OUT_DIR = $$OUT_PWD/debug
        } else {
            SSL_OUT_DIR = $$OUT_PWD/release
        }
    } else {
        SSL_OUT_DIR = $$DESTDIR
    }

    # 链接完成后复制（此时输出目录必然已存在）
    for(_ssl_dll, SSL_DLLS) {
        QMAKE_POST_LINK += $$QMAKE_COPY $$shell_path($$SSL_DLL_DIR/$$_ssl_dll) $$shell_path($$SSL_OUT_DIR) $$escape_expand(\\n\\t)
    }

    DISTFILES += $$files($$SSL_DLL_DIR/*.dll)
}
