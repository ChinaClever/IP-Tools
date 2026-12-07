#ifndef SIGCOM_H
#define SIGCOM_H

#include <QByteArray>
#include <QString>

// RSA PKCS#1 v1.5 签名，替代外部 sign.exe。
// 默认对文件内容做 SHA256，签名输出 base64 文本，
// 与原 sign.exe（sign.py）同私钥、同算法、同填充，签名结果逐字节一致，
// 设备端验签无需任何改动。
// 私钥内嵌在程序中（与原 sign.exe 持有方式一致），纯 Qt 实现，不依赖 OpenSSL。
class SigCom
{
public:
    enum Hash {
        Md5,
        Sha256
    };

    // 签名输出格式：Base64 与原 sign.exe 一致；HexUpper 大写十六进制；Raw 原始签名字节。
    enum Format {
        Base64,
        HexUpper,
        Raw
    };

    static QByteArray signFile(const QString &filePath, QString *error = nullptr,
                               Hash hash = Sha256, Format format = Base64);
    static QByteArray signData(const QByteArray &data, QString *error = nullptr,
                               Hash hash = Sha256, Format format = Base64);

private:
    SigCom() = delete;
};

#endif // SIGCOM_H
