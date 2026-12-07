/*
 * RSA PKCS#1 v1.5 签名，替代外部 sign.exe。
 * 与原 sign.exe（F:\GitHub\gzipFile\ooo\sign.py）算法一致：
 * SHA256 摘要 + PKCS#1 v1.5 填充 + RSA 私钥签名，输出 base64 文本。
 * 私钥内嵌在程序中，纯 Qt 实现（自带大数运算），不依赖 OpenSSL 或其它程序。
 */
#include "sigcom.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>

#include <cstring>

namespace {

constexpr int kChunk = 64 * 1024;

// 内嵌私钥，内容与原 sign.exe 中的私钥一致（PEM，TraditionalOpenSSL/PKCS#1 格式）
const QByteArray kPrivateKeyPem = QByteArray("-----BEGIN RSA PRIVATE KEY-----\nMIIEogIBAAKCAQEAuvQJUSeObNKKQYhh5fvBwi6NCnCZ+P679TekB4+o808YOHOF\npQvVDc9glzqDmUMIkG7bzL+/43A6zY7ja+gnMk5BhDOEKNyDHbDRWYIuldkIC2tN\nM5k5ifrTwfkUyhxvORDVSt03ThU/WME0jJ2uJKS2PYDYghvnULGY01KVEdmnyNdZ\nrUrYedPYv3P90q0GX6ZuQ9EF1VcsZfz3CA/57E6k6PHNteOJnjtBvzrJIhJHQC9L\n5UxWE0lpdHx+UvoDmmAQnNLWvlr4etojpCe7X7wFozJ7owKbRcj3Lvkb9mSUe91f\nPJ1ymWLKWljIo6hXe61YnHcz4qgwRkHaV1gEbQIDAQABAoIBAD3x7EBinfN602qh\nWObOQ0YnDH6gDrSNGxRGSmhi9nUgCQNza53jTMXVp8iUD9SxfF33DYdLJbajkihY\nJwyzEIG/oj++nhS39A3bb5J76xmlnt/BvwPQylrorE+CS5woTcYXyMSUheWubp3m\n7pWFDZWAqg246oQ54KxBHEUxAMm3xWX9cuLhFgnSwfseZyxPblY99BxS+678wo7Z\nHiLEdJxMpwfyu0IEHraL75p20dOiFsP6uWuy31+YsSD35z/uEjIBOXoiym1hKAD0\nLKgQSXT7hq6Ra0+MQM+4LChF/QDDOJ+XgfDoxheLPITgZgKX/G6rN2VhoDCVjSC4\nmr/LDbUCgYEAvs8G8XqLVXKp5at/QzLI5bjtDxVDmzX+IcARz3IRDlIE/LcpFfcv\nbK3JNS/K5VwFeelhX/PpCUfptRpVj/u2vY2jxOFBAHMjQvHqWnkQE8ZTCs+ncaJA\n1oKS70ooX0Lf1JElfYSyXRtGgdYHJD/Jlqdrz+bTGgVv/+cG8m0RYqcCgYEA+tPL\nzIgB0IrTp91zVBwtJDoqsjWHywKnYquItEQ1OmpluRHBgx8WMIxlSqAH9yxSQjog\npxn5aNjQCL4Qb1PE+cYCAsQK+Z+q8WMFV0JmbFgZRxnB+kbWHMGwwbVHspDJBwrp\nqSZEewc8vOW7rK2NTVjpMphSQSSU9e4nABoGJssCgYBa+L2ot/JiZO7Xz3I3iaj6\nzbZIcKzw/UcStE5Jh2rWVwiFrJXsIRP9TsYVk5m6zKrXuwtwAgxjHmQwskOFCE/S\nBAvGvFaPblWrf0dqpzmhE/dXujVtGhyrqUmAyOyCrpGk+SbUt0WK2ow9LtvsznTA\nXUYrszOGvnztlypavuGBFQKBgFW5GMe4G9an+5o9RvMSBiOBdaIeRWCOcaJ5OWlS\nflaOkmFjvh0P/Mdu1BdjBhXlod9celhhuimpH8A9JOTHXmR21a0YTx/s/8ErtGGU\nIekZWto/5Vmh5/8/+ybYy74tWWb8xcq3d2QMnyd35GIplkc/AcP25vW4iOhcEhwo\nyL1tAoGABfzglRlVqu7j9rZ9LnqEvqNWyKgYJgPe7TEPhVhrsHw5oahJnTDU+CJX\nkMB1MC38NkizqYQgxayMI8x1N25ngHVkFDFya3KubgxBfrLksNn2jZBv62V8ba3I\nqbxVEhb1VZRvGKaB9u6tILQI9AkhO7yxN85iiH8dvwhUBjBwAdk=\n-----END RSA PRIVATE KEY-----\n");

const unsigned char kMd5DigestInfo[] = {
    0x30, 0x20, 0x30, 0x0c, 0x06, 0x08, 0x2a, 0x86, 0x48, 0x86,
    0xf7, 0x0d, 0x02, 0x05, 0x05, 0x00, 0x04, 0x10
};
const unsigned char kSha256DigestInfo[] = {
    0x30, 0x31, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01,
    0x65, 0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20
};

struct Bn {
    QVector<quint32> w;

    static Bn zero()
    {
        Bn n;
        n.w = {0};
        return n;
    }

    static Bn fromWord(quint32 v)
    {
        Bn n;
        n.w = {v};
        return n;
    }

    void trim()
    {
        while (w.size() > 1 && w.last() == 0)
            w.removeLast();
        if (w.isEmpty())
            w.append(0);
    }

    bool isZero() const
    {
        return w.isEmpty() || (w.size() == 1 && w.at(0) == 0);
    }

    int bitLength() const
    {
        if (isZero())
            return 0;
        int bits = (w.size() - 1) * 32;
        quint32 x = w.last();
        while (x) {
            ++bits;
            x >>= 1;
        }
        return bits;
    }

    bool bit(int index) const
    {
        const int wi = index / 32;
        if (wi < 0 || wi >= w.size())
            return false;
        return (w.at(wi) >> (index % 32)) & 1u;
    }

    static int cmp(const Bn &a, const Bn &b)
    {
        if (a.w.size() != b.w.size())
            return a.w.size() < b.w.size() ? -1 : 1;
        for (int i = a.w.size() - 1; i >= 0; --i) {
            if (a.w.at(i) != b.w.at(i))
                return a.w.at(i) < b.w.at(i) ? -1 : 1;
        }
        return 0;
    }

    static Bn fromBe(const uchar *data, int len)
    {
        while (len > 0 && *data == 0) {
            ++data;
            --len;
        }
        Bn n;
        if (len <= 0) {
            n.w = {0};
            return n;
        }
        n.w.fill(0, (len + 3) / 4);
        for (int i = 0; i < len; ++i) {
            const int bi = len - 1 - i;
            n.w[bi / 4] |= quint32(data[i]) << ((bi % 4) * 8);
        }
        n.trim();
        return n;
    }

    static Bn fromBe(const QByteArray &bytes)
    {
        return fromBe(reinterpret_cast<const uchar *>(bytes.constData()), bytes.size());
    }

    QByteArray toBe(int size) const
    {
        QByteArray out(size, 0);
        for (int i = 0; i < w.size(); ++i) {
            for (int b = 0; b < 4; ++b) {
                const int pos = size - 1 - (i * 4 + b);
                if (pos >= 0)
                    out[pos] = char((w.at(i) >> (8 * b)) & 0xff);
            }
        }
        return out;
    }

    void shl1()
    {
        quint32 carry = 0;
        for (int i = 0; i < w.size(); ++i) {
            const quint32 next = (w.at(i) >> 31);
            w[i] = (w.at(i) << 1) | carry;
            carry = next;
        }
        if (carry)
            w.append(carry);
    }

    void shr1()
    {
        quint32 carry = 0;
        for (int i = w.size() - 1; i >= 0; --i) {
            const quint32 next = w.at(i) & 1u;
            w[i] = (w.at(i) >> 1) | (carry << 31);
            carry = next;
        }
        trim();
    }

    static Bn add(const Bn &a, const Bn &b)
    {
        Bn r;
        const int n = qMax(a.w.size(), b.w.size());
        r.w.resize(n);
        quint64 carry = 0;
        for (int i = 0; i < n; ++i) {
            quint64 sum = carry;
            if (i < a.w.size())
                sum += a.w.at(i);
            if (i < b.w.size())
                sum += b.w.at(i);
            r.w[i] = quint32(sum);
            carry = sum >> 32;
        }
        if (carry)
            r.w.append(quint32(carry));
        return r;
    }

    static Bn sub(const Bn &a, const Bn &b)
    {
        Bn r;
        r.w.resize(a.w.size());
        quint64 borrow = 0;
        for (int i = 0; i < a.w.size(); ++i) {
            quint64 av = a.w.at(i);
            const quint64 bv = i < b.w.size() ? b.w.at(i) : 0;
            quint64 diff;
            if (av < bv + borrow) {
                diff = (quint64(1) << 32) + av - bv - borrow;
                borrow = 1;
            } else {
                diff = av - bv - borrow;
                borrow = 0;
            }
            r.w[i] = quint32(diff);
        }
        r.trim();
        return r;
    }

    static Bn mul(const Bn &a, const Bn &b)
    {
        if (a.isZero() || b.isZero())
            return zero();
        Bn r;
        r.w.fill(0, a.w.size() + b.w.size());
        for (int i = 0; i < a.w.size(); ++i) {
            quint64 carry = 0;
            for (int j = 0; j < b.w.size(); ++j) {
                const quint64 sum = quint64(r.w.at(i + j))
                        + quint64(a.w.at(i)) * quint64(b.w.at(j))
                        + carry;
                r.w[i + j] = quint32(sum);
                carry = sum >> 32;
            }
            r.w[i + b.w.size()] = quint32(carry);
        }
        r.trim();
        return r;
    }

    static Bn mod(Bn a, const Bn &m)
    {
        if (m.isZero())
            return zero();
        a.trim();
        if (cmp(a, m) < 0)
            return a;
        const int shift = a.bitLength() - m.bitLength();
        Bn d = m;
        for (int i = 0; i < shift; ++i)
            d.shl1();
        for (int i = shift; i >= 0; --i) {
            if (cmp(a, d) >= 0)
                a = sub(a, d);
            if (i)
                d.shr1();
        }
        return a;
    }

    static Bn modexp(Bn base, const Bn &exp, const Bn &mod)
    {
        base = Bn::mod(base, mod);
        Bn result = fromWord(1);
        const int bits = exp.bitLength();
        for (int i = bits - 1; i >= 0; --i) {
            result = Bn::mod(mul(result, result), mod);
            if (exp.bit(i))
                result = Bn::mod(mul(result, base), mod);
        }
        return result;
    }
};

struct Der {
    const uchar *p = nullptr;
    const uchar *end = nullptr;

    bool readLen(int *len)
    {
        if (p >= end)
            return false;
        const int b = *p++;
        if ((b & 0x80) == 0) {
            *len = b;
            return true;
        }
        const int n = b & 0x7f;
        if (n <= 0 || n > 4 || p + n > end)
            return false;
        int v = 0;
        for (int i = 0; i < n; ++i)
            v = (v << 8) | *p++;
        if (v < 0 || end - p < v)
            return false;
        *len = v;
        return true;
    }

    bool readTlv(int expectTag, QByteArray *body)
    {
        if (p >= end || *p != uchar(expectTag))
            return false;
        ++p;
        int len = 0;
        if (!readLen(&len) || len < 0 || p + len > end)
            return false;
        if (body)
            *body = QByteArray(reinterpret_cast<const char *>(p), len);
        p += len;
        return true;
    }

    bool readInt(Bn *number)
    {
        QByteArray body;
        if (!readTlv(0x02, &body))
            return false;
        *number = Bn::fromBe(body);
        return true;
    }
};

QByteArray decodePem(const QByteArray &pem, const QByteArray &begin, const QByteArray &endMark)
{
    const int start = pem.indexOf(begin);
    const int stop = pem.indexOf(endMark);
    if (start < 0 || stop < start)
        return QByteArray();
    QByteArray body = pem.mid(start + begin.size(), stop - (start + begin.size()));
    QByteArray compact;
    compact.reserve(body.size());
    for (char c : body) {
        if (c != '\n' && c != '\r' && c != ' ' && c != '\t')
            compact.append(c);
    }
    return QByteArray::fromBase64(compact);
}

struct RsaKey {
    Bn n;
    Bn e;
    Bn d;
    Bn p;
    Bn q;
    Bn dp;
    Bn dq;
    Bn qinv;
    bool hasPrivate = false;
    bool hasCrt = false;
};

bool parsePkcs1Private(const QByteArray &der, RsaKey *key)
{
    Der parser;
    parser.p = reinterpret_cast<const uchar *>(der.constData());
    parser.end = parser.p + der.size();
    QByteArray seq;
    if (!parser.readTlv(0x30, &seq))
        return false;
    Der inner;
    inner.p = reinterpret_cast<const uchar *>(seq.constData());
    inner.end = inner.p + seq.size();
    Bn version;
    if (!inner.readInt(&version) || !inner.readInt(&key->n) || !inner.readInt(&key->e) || !inner.readInt(&key->d))
        return false;
    key->hasPrivate = true;
    if (inner.readInt(&key->p) && inner.readInt(&key->q) && inner.readInt(&key->dp)
            && inner.readInt(&key->dq) && inner.readInt(&key->qinv))
        key->hasCrt = true;
    return !key->n.isZero() && !key->d.isZero();
}

bool loadPrivateKey(RsaKey *key, QString *error)
{
    // PEM 首尾标记为 PKCS#1 / PKCS#8 标准公开字符串
    const QByteArray beginPkcs1 = "-----BEGIN RSA PRIVATE KEY-----";
    const QByteArray endPkcs1   = "-----END RSA PRIVATE KEY-----";
    const QByteArray beginPkcs8 = "-----BEGIN PRIVATE KEY-----";
    const QByteArray endPkcs8   = "-----END PRIVATE KEY-----";

    QByteArray der = decodePem(kPrivateKeyPem, beginPkcs1, endPkcs1);
    if (der.isEmpty())
        der = decodePem(kPrivateKeyPem, beginPkcs8, endPkcs8);
    if (der.isEmpty() || !parsePkcs1Private(der, key)) {
        if (error)
            *error = QStringLiteral("内嵌私钥格式无法识别");
        return false;
    }
    return true;
}

QByteArray hashBytes(const QByteArray &data, SigCom::Hash hash)
{
    const auto alg = hash == SigCom::Sha256
            ? QCryptographicHash::Sha256
            : QCryptographicHash::Md5;
    return QCryptographicHash::hash(data, alg);
}

bool hashFile(const QString &filePath, SigCom::Hash hash, QByteArray *digest, QString *error)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("无法读取待签名文件：%1").arg(filePath);
        return false;
    }
    QCryptographicHash hasher(hash == SigCom::Sha256
                              ? QCryptographicHash::Sha256
                              : QCryptographicHash::Md5);
    qint64 pumped = 0;
    while (!file.atEnd()) {
        const QByteArray chunk = file.read(kChunk);
        if (chunk.isEmpty() && !file.atEnd()) {
            if (error)
                *error = QStringLiteral("读取待签名文件失败：%1").arg(filePath);
            return false;
        }
        hasher.addData(chunk);
        pumped += chunk.size();
        if (pumped >= 1024 * 1024) {
            pumped = 0;
            if (QCoreApplication::instance())
                QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        }
    }
    *digest = hasher.result();
    return true;
}

QByteArray digestInfo(const QByteArray &digest, SigCom::Hash hash)
{
    const unsigned char *prefix = hash == SigCom::Sha256 ? kSha256DigestInfo : kMd5DigestInfo;
    const int prefixLen = hash == SigCom::Sha256 ? int(sizeof(kSha256DigestInfo)) : int(sizeof(kMd5DigestInfo));
    QByteArray info(prefixLen + digest.size(), 0);
    memcpy(info.data(), prefix, size_t(prefixLen));
    memcpy(info.data() + prefixLen, digest.constData(), size_t(digest.size()));
    return info;
}

QByteArray emsaPkcs1(const QByteArray &digest, SigCom::Hash hash, int keyBytes, QString *error)
{
    const QByteArray info = digestInfo(digest, hash);
    if (keyBytes < info.size() + 11) {
        if (error)
            *error = QStringLiteral("密钥长度不足以签名");
        return QByteArray();
    }
    QByteArray em(keyBytes, char(0xff));
    em[0] = 0x00;
    em[1] = 0x01;
    const int sep = keyBytes - info.size() - 1;
    em[sep] = 0x00;
    memcpy(em.data() + sep + 1, info.constData(), size_t(info.size()));
    return em;
}

Bn privateExponentiate(const Bn &message, const RsaKey &key)
{
    if (!key.hasCrt)
        return Bn::modexp(message, key.d, key.n);
    const Bn s1 = Bn::modexp(Bn::mod(message, key.p), key.dp, key.p);
    const Bn s2 = Bn::modexp(Bn::mod(message, key.q), key.dq, key.q);
    const Bn s2modp = Bn::mod(s2, key.p);
    Bn diff;
    if (Bn::cmp(s1, s2modp) >= 0)
        diff = Bn::sub(s1, s2modp);
    else
        diff = Bn::sub(Bn::add(s1, key.p), s2modp);
    const Bn h = Bn::mod(Bn::mul(key.qinv, diff), key.p);
    Bn s = Bn::add(s2, Bn::mul(h, key.q));
    if (Bn::cmp(s, key.n) >= 0)
        s = Bn::sub(s, key.n);
    return s;
}

QByteArray signatureBytes(const QByteArray &digest, SigCom::Hash hash, const RsaKey &key, QString *error)
{
    const int keyBytes = (key.n.bitLength() + 7) / 8;
    const QByteArray em = emsaPkcs1(digest, hash, keyBytes, error);
    if (em.isEmpty())
        return QByteArray();
    const Bn message = Bn::fromBe(em);
    if (Bn::cmp(message, key.n) >= 0) {
        if (error)
            *error = QStringLiteral("签名填充超出模数");
        return QByteArray();
    }
    return privateExponentiate(message, key).toBe(keyBytes);
}

QByteArray formatSignature(const QByteArray &raw, SigCom::Format format)
{
    switch (format) {
    case SigCom::Raw:
        return raw;
    case SigCom::HexUpper:
        return raw.toHex().toUpper();
    case SigCom::Base64:
    default:
        return raw.toBase64();
    }
}

} // namespace

QByteArray SigCom::signData(const QByteArray &data, QString *error, Hash hash, Format format)
{
    RsaKey key;
    if (!loadPrivateKey(&key, error))
        return QByteArray();
    const QByteArray raw = signatureBytes(hashBytes(data, hash), hash, key, error);
    if (raw.isEmpty())
        return QByteArray();
    return formatSignature(raw, format);
}

QByteArray SigCom::signFile(const QString &filePath, QString *error, Hash hash, Format format)
{
    QByteArray digest;
    if (!hashFile(filePath, hash, &digest, error))
        return QByteArray();
    RsaKey key;
    if (!loadPrivateKey(&key, error))
        return QByteArray();
    const QByteArray raw = signatureBytes(digest, hash, key, error);
    if (raw.isEmpty())
        return QByteArray();
    return formatSignature(raw, format);
}
