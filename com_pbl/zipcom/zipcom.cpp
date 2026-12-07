/*
 * 目录打包为 zip，替代外部 gzipFile.exe。
 * 使用 QtCore 自带的 zlib 写标准 ZIP（方法 8 / deflate），不依赖额外程序。
 */
#include "zipcom.h"

#if defined(__has_include)
#  if __has_include(<QtZlib/zlib.h>)
#    include <QtZlib/zlib.h>
#  else
#    include <zlib.h>
#  endif
#else
#  include <QtZlib/zlib.h>
#endif

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QRandomGenerator>

#include <cstring>

namespace {

constexpr int kChunk = 64 * 1024;
constexpr quint16 kUtf8Flag = 0x0800;
constexpr quint16 kVersionNeeded = 20;
constexpr quint16 kVersionMadeBy = 0x0314; // Unix, ZIP 2.0
constexpr quint32 kLocalSig = 0x04034b50u;
constexpr quint32 kCentralSig = 0x02014b50u;
constexpr quint32 kEocdSig = 0x06054b50u;
constexpr quint32 kZip64EocdSig = 0x06064b50u;
constexpr quint32 kZip64LocatorSig = 0x07064b50u;
constexpr quint16 kEncryptFlag = 0x0001;

quint32 zipKeyCrc(quint32 crc, uchar value)
{
    const Bytef byte = value;
    return quint32(::crc32(crc ^ 0xffffffffu, &byte, 1) ^ 0xffffffffu);
}

} // namespace

ZipCom::ZipCom()
{
}

ZipCom::~ZipCom()
{
    abort();
}

void ZipCom::setCompressionLevel(int level)
{
    m_level = level;
}

void ZipCom::setPassword(const QString &password)
{
    m_password = password.toUtf8();
}

int ZipCom::zlibLevel() const
{
    if (m_level >= 1 && m_level <= 9)
        return m_level;
    return Z_DEFAULT_COMPRESSION;
}

QString ZipCom::errorString() const
{
    return m_error;
}

int ZipCom::fileCount() const
{
    return m_fileCount;
}

int ZipCom::dirCount() const
{
    return m_dirCount;
}

qint64 ZipCom::uncompressedSize() const
{
    return m_rawBytes;
}

bool ZipCom::samePath(const QString &left, const QString &right)
{
    if (left.isEmpty() || right.isEmpty())
        return false;
    const QString a = QDir::cleanPath(left);
    const QString b = QDir::cleanPath(right);
#if defined(Q_OS_WIN)
    return QString::compare(a, b, Qt::CaseInsensitive) == 0;
#else
    return a == b;
#endif
}

bool ZipCom::shouldSkip(const QString &path) const
{
    for (const QString &item : m_skip) {
        if (samePath(path, item))
            return true;
    }
    return false;
}

bool ZipCom::isExcludedName(const QString &fileName) const
{
    for (const QString &name : m_excludeNames) {
        if (name == fileName)
            return true;
    }
    return false;
}

void ZipCom::pump(qint64 bytes)
{
    m_pumpBytes += bytes;
    if (m_pumpBytes < 1024 * 1024)
        return;
    m_pumpBytes = 0;
    if (QCoreApplication::instance())
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
}

QByteArray ZipCom::makeName(const QString &entryName, bool directory, QString *error)
{
    QString name = QDir::cleanPath(QDir::fromNativeSeparators(entryName));
    while (name.startsWith(QLatin1Char('/')))
        name.remove(0, 1);
    if (name == QLatin1String(".") || name.isEmpty()) {
        if (error)
            *error = QStringLiteral("压缩条目名为空");
        return QByteArray();
    }
    if (name == QLatin1String("..")
            || name.startsWith(QLatin1String("../"))
            || name.contains(QLatin1String("/../"))
            || name.contains(QLatin1Char(':'))) {
        if (error)
            *error = QStringLiteral("压缩条目名无效：%1").arg(entryName);
        return QByteArray();
    }
    if (directory) {
        if (!name.endsWith(QLatin1Char('/')))
            name.append(QLatin1Char('/'));
    } else if (name.endsWith(QLatin1Char('/'))) {
        name.chop(1);
    }
    const QByteArray utf8 = name.toUtf8();
    if (utf8.isEmpty() || utf8.size() > 65535) {
        if (error)
            *error = QStringLiteral("压缩条目名过长：%1").arg(entryName);
        return QByteArray();
    }
    return utf8;
}

void ZipCom::toDos(const QDateTime &dt, quint16 *dosTime, quint16 *dosDate)
{
    QDateTime local = dt.isValid() ? dt.toLocalTime() : QDateTime::currentDateTime();
    if (!local.isValid())
        local = QDateTime::currentDateTime();
    const QDate date = local.date();
    const QTime time = local.time();
    const int year = qBound(1980, date.year(), 2107);
    *dosTime = quint16((time.hour() << 11) | (time.minute() << 5) | (time.second() / 2));
    *dosDate = quint16(((year - 1980) << 9) | (date.month() << 5) | date.day());
}

quint32 ZipCom::modeOf(const QFileInfo &info, bool isDir, bool isLink)
{
    if (isLink)
        return 0120777u;
    quint32 mode = isDir ? 0040000u : 0100000u;
    const QFile::Permissions perm = info.permissions();
    if (perm & QFile::ReadOwner)  mode |= 0400u;
    if (perm & QFile::WriteOwner) mode |= 0200u;
    if (perm & QFile::ExeOwner)   mode |= 0100u;
    if (perm & QFile::ReadGroup)  mode |= 0040u;
    if (perm & QFile::WriteGroup) mode |= 0020u;
    if (perm & QFile::ExeGroup)   mode |= 0010u;
    if (perm & QFile::ReadOther)  mode |= 0004u;
    if (perm & QFile::WriteOther) mode |= 0002u;
    if (perm & QFile::ExeOther)   mode |= 0001u;
    if ((mode & 0777u) == 0)
        mode |= isDir ? 0755u : 0644u;
    return mode;
}

bool ZipCom::writeRaw(const char *data, int len)
{
    if (len <= 0)
        return true;
    int off = 0;
    while (off < len) {
        const qint64 n = m_file.write(data + off, len - off);
        if (n <= 0) {
            m_error = QStringLiteral("写入压缩包失败：%1").arg(m_file.errorString());
            return false;
        }
        off += int(n);
    }
    return true;
}

bool ZipCom::write16(quint16 value)
{
    quint8 b[2];
    b[0] = quint8(value & 0xff);
    b[1] = quint8((value >> 8) & 0xff);
    return writeRaw(reinterpret_cast<const char *>(b), 2);
}

bool ZipCom::write32(quint32 value)
{
    quint8 b[4];
    b[0] = quint8(value & 0xff);
    b[1] = quint8((value >> 8) & 0xff);
    b[2] = quint8((value >> 16) & 0xff);
    b[3] = quint8((value >> 24) & 0xff);
    return writeRaw(reinterpret_cast<const char *>(b), 4);
}

bool ZipCom::write64(quint64 value)
{
    quint8 b[8];
    for (int i = 0; i < 8; ++i)
        b[i] = quint8((value >> (8 * i)) & 0xff);
    return writeRaw(reinterpret_cast<const char *>(b), 8);
}

bool ZipCom::writeLocalHeader(Entry &entry, bool sizesKnown)
{
    const qint64 pos = m_file.pos();
    if (pos < 0 || quint64(pos) > 0xffffffffu) {
        m_error = QStringLiteral("压缩包超过 4GB，无法继续打包");
        return false;
    }
    entry.localOffset = quint32(pos);
    if (!write32(kLocalSig))
        return false;
    if (!write16(kVersionNeeded) || !write16(entry.flags) || !write16(entry.method))
        return false;
    if (!write16(entry.dosTime) || !write16(entry.dosDate))
        return false;
    if (!write32(sizesKnown ? entry.crc : 0))
        return false;
    if (!write32(sizesKnown ? entry.compSize : 0))
        return false;
    if (!write32(sizesKnown ? entry.uncompSize : 0))
        return false;
    if (!write16(quint16(entry.name.size())) || !write16(0))
        return false;
    return writeRaw(entry.name.constData(), int(entry.name.size()));
}

bool ZipCom::patchLocalSizes(const Entry &entry)
{
    const qint64 endPos = m_file.pos();
    const qint64 dataStart = qint64(entry.localOffset) + 30 + entry.name.size();
    if (endPos < dataStart || endPos - dataStart != qint64(entry.compSize)) {
        m_error = QStringLiteral("压缩大小不一致：%1").arg(QString::fromUtf8(entry.name));
        return false;
    }
    if (!m_file.seek(qint64(entry.localOffset) + 14)) {
        m_error = QStringLiteral("回写压缩信息失败");
        return false;
    }
    if (!write32(entry.crc) || !write32(entry.compSize) || !write32(entry.uncompSize))
        return false;
    if (!m_file.seek(endPos)) {
        m_error = QStringLiteral("回写压缩信息失败");
        return false;
    }
    return true;
}

bool ZipCom::writeCentral(const Entry &entry)
{
    if (!write32(kCentralSig))
        return false;
    if (!write16(kVersionMadeBy) || !write16(kVersionNeeded))
        return false;
    if (!write16(entry.flags) || !write16(entry.method))
        return false;
    if (!write16(entry.dosTime) || !write16(entry.dosDate))
        return false;
    if (!write32(entry.crc) || !write32(entry.compSize) || !write32(entry.uncompSize))
        return false;
    if (!write16(quint16(entry.name.size())) || !write16(0) || !write16(0))
        return false;
    if (!write16(0) || !write16(0))
        return false;
    if (!write32(entry.externalAttr) || !write32(entry.localOffset))
        return false;
    return writeRaw(entry.name.constData(), int(entry.name.size()));
}

bool ZipCom::writeZip64(quint64 cdOffset, quint64 cdSize, quint64 count)
{
    const qint64 recordPos = m_file.pos();
    if (recordPos < 0) {
        m_error = QStringLiteral("写入目录失败");
        return false;
    }
    if (!write32(kZip64EocdSig) || !write64(44))
        return false;
    if (!write16(kVersionMadeBy) || !write16(45))
        return false;
    if (!write32(0) || !write32(0))
        return false;
    if (!write64(count) || !write64(count))
        return false;
    if (!write64(cdSize) || !write64(cdOffset))
        return false;
    if (!write32(kZip64LocatorSig) || !write32(0))
        return false;
    if (!write64(quint64(recordPos)) || !write32(1))
        return false;
    return true;
}

bool ZipCom::writeEocd(quint64 cdOffset, quint64 cdSize, quint64 count, bool zip64)
{
    const quint16 count16 = (zip64 || count > 0xffffu) ? quint16(0xffffu) : quint16(count);
    const quint32 size32 = (zip64 || cdSize > 0xffffffffu) ? 0xffffffffu : quint32(cdSize);
    const quint32 offset32 = (zip64 || cdOffset > 0xffffffffu) ? 0xffffffffu : quint32(cdOffset);
    if (!write32(kEocdSig))
        return false;
    if (!write16(0) || !write16(0))
        return false;
    if (!write16(count16) || !write16(count16))
        return false;
    if (!write32(size32) || !write32(offset32))
        return false;
    return write16(0);
}

bool ZipCom::storeFile(QFile &in, Entry &entry)
{
    entry.crc = 0;
    entry.compSize = 0;
    entry.uncompSize = 0;
    QByteArray buf(kChunk, Qt::Uninitialized);
    while (!in.atEnd()) {
        const qint64 n = in.read(buf.data(), buf.size());
        if (n < 0) {
            m_error = QStringLiteral("读取文件失败：%1").arg(in.fileName());
            return false;
        }
        if (n == 0)
            break;
        if (quint64(entry.uncompSize) + quint64(n) > 0xffffffffu) {
            m_error = QStringLiteral("文件超过 4GB，无法打包：%1").arg(in.fileName());
            return false;
        }
        entry.crc = quint32(crc32(entry.crc,
                                   reinterpret_cast<const Bytef *>(buf.constData()),
                                   uInt(n)) & 0xffffffffu);
        if (!writeRaw(buf.constData(), int(n)))
            return false;
        entry.uncompSize += quint32(n);
        entry.compSize += quint32(n);
        pump(n);
    }
    return true;
}

bool ZipCom::deflateFile(QFile &in, Entry &entry)
{
    z_stream strm;
    std::memset(&strm, 0, sizeof(strm));
    const int initRet = deflateInit2(&strm, zlibLevel(), Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
    if (initRet != Z_OK) {
        m_error = QStringLiteral("初始化压缩失败（%1）").arg(initRet);
        return false;
    }
    struct Guard {
        z_stream *stream;
        ~Guard() { deflateEnd(stream); }
    } guard{&strm};

    entry.crc = 0;
    entry.compSize = 0;
    entry.uncompSize = 0;
    QByteArray inBuf(kChunk, Qt::Uninitialized);
    QByteArray outBuf(kChunk, Qt::Uninitialized);
    int ret = Z_OK;
    int flush = Z_NO_FLUSH;
    do {
        const qint64 n = in.read(inBuf.data(), inBuf.size());
        if (n < 0) {
            m_error = QStringLiteral("读取文件失败：%1").arg(in.fileName());
            return false;
        }
        if (n == 0 && !in.atEnd()) {
            m_error = QStringLiteral("读取文件失败：%1").arg(in.fileName());
            return false;
        }
        if (n > 0) {
            if (quint64(entry.uncompSize) + quint64(n) > 0xffffffffu) {
                m_error = QStringLiteral("文件超过 4GB，无法打包：%1").arg(in.fileName());
                return false;
            }
            entry.crc = quint32(crc32(entry.crc,
                                       reinterpret_cast<const Bytef *>(inBuf.constData()),
                                       uInt(n)) & 0xffffffffu);
            entry.uncompSize += quint32(n);
        }
        strm.avail_in = uInt(n);
        strm.next_in = reinterpret_cast<Bytef *>(inBuf.data());
        flush = in.atEnd() ? Z_FINISH : Z_NO_FLUSH;
        do {
            strm.avail_out = uInt(outBuf.size());
            strm.next_out = reinterpret_cast<Bytef *>(outBuf.data());
            ret = deflate(&strm, flush);
            if (ret != Z_OK && ret != Z_STREAM_END) {
                m_error = QStringLiteral("压缩数据失败：%1").arg(in.fileName());
                return false;
            }
            const int have = int(outBuf.size()) - int(strm.avail_out);
            if (have > 0) {
                if (quint64(entry.compSize) + quint64(have) > 0xffffffffu) {
                    m_error = QStringLiteral("压缩结果超过 4GB，无法打包：%1").arg(in.fileName());
                    return false;
                }
                if (!writeRaw(outBuf.constData(), have))
                    return false;
                entry.compSize += quint32(have);
            }
        } while (strm.avail_out == 0);
        pump(n > 0 ? n : 0);
    } while (flush != Z_FINISH);

    if (ret != Z_STREAM_END) {
        m_error = QStringLiteral("压缩未完成：%1").arg(in.fileName());
        return false;
    }
    return true;
}

bool ZipCom::open(const QString &zipFile)
{
    if (m_open) {
        m_error = QStringLiteral("压缩包已经打开");
        return false;
    }
    const QFileInfo info(zipFile);
    QDir parent = info.absoluteDir();
    if (!parent.exists() && !QDir().mkpath(parent.absolutePath())) {
        m_error = QStringLiteral("无法创建输出目录：%1").arg(parent.absolutePath());
        return false;
    }
    m_file.setFileName(info.absoluteFilePath());
    if (!m_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        m_error = QStringLiteral("无法创建压缩包：%1\n%2").arg(m_file.fileName(), m_file.errorString());
        return false;
    }
    m_skip.clear();
    m_skip.append(QFileInfo(m_file.fileName()).absoluteFilePath());
    m_entries.clear();
    m_error.clear();
    m_fileCount = 0;
    m_dirCount = 0;
    m_rawBytes = 0;
    m_pumpBytes = 0;
    m_open = true;
    m_finished = false;
    return true;
}

bool ZipCom::addDirEntry(const QString &entryName, const QDateTime &modified, quint32 mode)
{
    if (!m_open || m_finished) {
        m_error = QStringLiteral("压缩包未打开");
        return false;
    }
    QString nameError;
    const QByteArray name = makeName(entryName, true, &nameError);
    if (name.isEmpty()) {
        m_error = nameError;
        return false;
    }
    Entry entry;
    entry.name = name;
    entry.method = 0;
    entry.flags = kUtf8Flag;
    toDos(modified, &entry.dosTime, &entry.dosDate);
    entry.externalAttr = (mode << 16) | 0x10u;
    if (!writeLocalHeader(entry, true))
        return false;
    m_entries.append(entry);
    ++m_dirCount;
    return true;
}

bool ZipCom::addDirectory(const QString &entryName)
{
    return addDirEntry(entryName, QDateTime::currentDateTime(), 0040755u);
}

bool ZipCom::addLinkEntry(const QString &entryName, const QString &target, const QDateTime &modified)
{
    if (!m_open || m_finished) {
        m_error = QStringLiteral("压缩包未打开");
        return false;
    }
    QString nameError;
    const QByteArray name = makeName(entryName, false, &nameError);
    if (name.isEmpty()) {
        m_error = nameError;
        return false;
    }
    const QByteArray payload = QDir::fromNativeSeparators(target).toUtf8();
    if (quint64(payload.size()) > 0xffffffffu) {
        m_error = QStringLiteral("链接目标过长：%1").arg(entryName);
        return false;
    }
    Entry entry;
    entry.name = name;
    entry.method = 0;
    entry.flags = kUtf8Flag;
    entry.compSize = quint32(payload.size());
    entry.uncompSize = entry.compSize;
    entry.externalAttr = 0120777u << 16;
    toDos(modified, &entry.dosTime, &entry.dosDate);
    uLong crc = crc32(0L, Z_NULL, 0);
    if (!payload.isEmpty()) {
        crc = crc32(crc, reinterpret_cast<const Bytef *>(payload.constData()), uInt(payload.size()));
    }
    entry.crc = quint32(crc & 0xffffffffu);
    if (!writeLocalHeader(entry, true))
        return false;
    if (!writeRaw(payload.constData(), int(payload.size())))
        return false;
    m_entries.append(entry);
    ++m_fileCount;
    m_rawBytes += payload.size();
    return true;
}

bool ZipCom::addSymLink(const QString &entryName, const QString &target)
{
    return addLinkEntry(entryName, target, QDateTime::currentDateTime());
}

QByteArray ZipCom::encryptTraditional(const QByteArray &data, quint32 crc) const
{
    quint32 key0 = 0x12345678u;
    quint32 key1 = 0x23456789u;
    quint32 key2 = 0x34567890u;
    auto update = [&](uchar value) {
        key0 = zipKeyCrc(key0, value);
        key1 = quint32(key1 + (key0 & 0xffu));
        key1 = quint32(quint64(key1) * 134775813ull + 1ull);
        key2 = zipKeyCrc(key2, uchar(key1 >> 24));
    };
    auto decryptByte = [&]() -> uchar {
        const quint32 temp = (key2 & 0xffffu) | 2u;
        return uchar(((temp * (temp ^ 1u)) >> 8) & 0xffu);
    };
    auto encryptByte = [&](uchar value) -> uchar {
        const uchar mask = decryptByte();
        update(value);
        return uchar(value ^ mask);
    };
    for (uchar value : m_password)
        update(value);

    QByteArray header(12, 0);
    for (int i = 0; i < 11; ++i)
        header[i] = char(QRandomGenerator::global()->generate() & 0xff);
    header[11] = char((crc >> 24) & 0xff);

    QByteArray out;
    out.reserve(header.size() + data.size());
    for (int i = 0; i < header.size(); ++i)
        out.append(char(encryptByte(uchar(header.at(i)))));
    for (int i = 0; i < data.size(); ++i)
        out.append(char(encryptByte(uchar(data.at(i)))));
    return out;
}

bool ZipCom::loadCompressed(QFile &in, bool store, QByteArray *payload, quint32 *crc, quint32 *rawSize, quint16 *method)
{
    *crc = 0;
    *rawSize = 0;
    payload->clear();
    if (store) {
        *method = 0;
        while (!in.atEnd()) {
            const QByteArray chunk = in.read(kChunk);
            if (chunk.isEmpty() && !in.atEnd()) {
                m_error = QStringLiteral("读取文件失败：%1").arg(in.fileName());
                return false;
            }
            if (chunk.isEmpty())
                break;
            if (quint64(*rawSize) + quint64(chunk.size()) > 0xffffffffu) {
                m_error = QStringLiteral("文件超过 4GB，无法打包：%1").arg(in.fileName());
                return false;
            }
            *crc = quint32(::crc32(*crc, reinterpret_cast<const Bytef *>(chunk.constData()), uInt(chunk.size())) & 0xffffffffu);
            payload->append(chunk);
            *rawSize += quint32(chunk.size());
            pump(chunk.size());
        }
        return true;
    }

    *method = 8;
    z_stream strm;
    std::memset(&strm, 0, sizeof(strm));
    const int initRet = deflateInit2(&strm, zlibLevel(), Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
    if (initRet != Z_OK) {
        m_error = QStringLiteral("初始化压缩失败（%1）").arg(initRet);
        return false;
    }
    struct Guard {
        z_stream *stream;
        ~Guard() { deflateEnd(stream); }
    } guard{&strm};

    QByteArray inBuf(kChunk, Qt::Uninitialized);
    QByteArray outBuf(kChunk, Qt::Uninitialized);
    int ret = Z_OK;
    int flush = Z_NO_FLUSH;
    do {
        const qint64 n = in.read(inBuf.data(), inBuf.size());
        if (n < 0 || (n == 0 && !in.atEnd())) {
            m_error = QStringLiteral("读取文件失败：%1").arg(in.fileName());
            return false;
        }
        if (n > 0) {
            if (quint64(*rawSize) + quint64(n) > 0xffffffffu) {
                m_error = QStringLiteral("文件超过 4GB，无法打包：%1").arg(in.fileName());
                return false;
            }
            *crc = quint32(::crc32(*crc, reinterpret_cast<const Bytef *>(inBuf.constData()), uInt(n)) & 0xffffffffu);
            *rawSize += quint32(n);
        }
        strm.avail_in = uInt(n);
        strm.next_in = reinterpret_cast<Bytef *>(inBuf.data());
        flush = in.atEnd() ? Z_FINISH : Z_NO_FLUSH;
        do {
            strm.avail_out = uInt(outBuf.size());
            strm.next_out = reinterpret_cast<Bytef *>(outBuf.data());
            ret = deflate(&strm, flush);
            if (ret != Z_OK && ret != Z_STREAM_END) {
                m_error = QStringLiteral("压缩数据失败：%1").arg(in.fileName());
                return false;
            }
            const int have = int(outBuf.size()) - int(strm.avail_out);
            if (have > 0) {
                if (quint64(payload->size()) + quint64(have) > 0xffffffffu) {
                    m_error = QStringLiteral("压缩结果超过 4GB，无法打包：%1").arg(in.fileName());
                    return false;
                }
                payload->append(outBuf.constData(), have);
            }
        } while (strm.avail_out == 0);
        pump(n > 0 ? n : 0);
    } while (flush != Z_FINISH);

    if (ret != Z_STREAM_END) {
        m_error = QStringLiteral("压缩未完成：%1").arg(in.fileName());
        return false;
    }
    return true;
}

bool ZipCom::addEncryptedFile(const QString &entryName, const QFileInfo &info, QFile &in)
{
    QString nameError;
    const QByteArray name = makeName(entryName, false, &nameError);
    if (name.isEmpty()) {
        m_error = nameError;
        return false;
    }
    const qint64 knownSize = in.size();
    const bool store = (m_level == 0 || knownSize == 0);
    QByteArray compressed;
    quint32 crc = 0;
    quint32 rawSize = 0;
    quint16 method = 0;
    if (!loadCompressed(in, store, &compressed, &crc, &rawSize, &method))
        return false;
    const QByteArray encrypted = encryptTraditional(compressed, crc);
    if (quint64(encrypted.size()) > 0xffffffffu) {
        m_error = QStringLiteral("加密结果超过 4GB，无法打包：%1").arg(info.fileName());
        return false;
    }

    Entry entry;
    entry.name = name;
    entry.flags = quint16(kUtf8Flag | kEncryptFlag);
    entry.method = method;
    entry.crc = crc;
    entry.compSize = quint32(encrypted.size());
    entry.uncompSize = rawSize;
    entry.externalAttr = (modeOf(info, false, false) << 16) | 0x20u;
    toDos(info.lastModified(), &entry.dosTime, &entry.dosDate);
    if (!writeLocalHeader(entry, true))
        return false;
    if (!writeRaw(encrypted.constData(), encrypted.size()))
        return false;
    m_rawBytes += rawSize;
    ++m_fileCount;
    m_entries.append(entry);
    return true;
}

bool ZipCom::addFile(const QString &entryName, const QString &sourceFile)
{
    if (!m_open || m_finished) {
        m_error = QStringLiteral("压缩包未打开");
        return false;
    }
    const QFileInfo info(sourceFile);
    if (shouldSkip(info.absoluteFilePath()))
        return true;
    if (!info.exists() || !info.isFile()) {
        m_error = QStringLiteral("文件不存在：%1").arg(sourceFile);
        return false;
    }
    QString nameError;
    const QByteArray name = makeName(entryName, false, &nameError);
    if (name.isEmpty()) {
        m_error = nameError;
        return false;
    }

    QFile in(info.absoluteFilePath());
    if (!in.open(QIODevice::ReadOnly)) {
        m_error = QStringLiteral("无法读取文件：%1\n%2").arg(sourceFile, in.errorString());
        return false;
    }
    const qint64 knownSize = in.size();
    if (knownSize > 0xffffffffLL) {
        m_error = QStringLiteral("文件超过 4GB，无法打包：%1").arg(sourceFile);
        return false;
    }
    if (!m_password.isEmpty())
        return addEncryptedFile(entryName, info, in);

    Entry entry;
    entry.name = name;
    entry.flags = kUtf8Flag;
    entry.method = (m_level == 0 || knownSize == 0) ? 0 : 8;
    entry.externalAttr = (modeOf(info, false, false) << 16) | 0x20u;
    toDos(info.lastModified(), &entry.dosTime, &entry.dosDate);
    if (!writeLocalHeader(entry, false))
        return false;
    const bool stored = entry.method == 0;
    if (!(stored ? storeFile(in, entry) : deflateFile(in, entry)))
        return false;
    if (!patchLocalSizes(entry))
        return false;
    m_rawBytes += entry.uncompSize;
    ++m_fileCount;
    m_entries.append(entry);
    return true;
}

bool ZipCom::addTree(const QString &dirPath, const QString &prefix)
{
    if (!m_open || m_finished) {
        m_error = QStringLiteral("压缩包未打开");
        return false;
    }
    const QFileInfo rootInfo(dirPath);
    if (!rootInfo.exists() || !rootInfo.isDir()) {
        m_error = QStringLiteral("目录不存在：%1").arg(dirPath);
        return false;
    }
    const QFileInfoList list = QDir(rootInfo.absoluteFilePath()).entryInfoList(
                QDir::Dirs | QDir::Files | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                QDir::Name | QDir::DirsFirst);
    for (const QFileInfo &info : list) {
        if (shouldSkip(info.absoluteFilePath()))
            continue;
        if (prefix.isEmpty() && isExcludedName(info.fileName()))
            continue;
        const QString rel = prefix.isEmpty()
                ? info.fileName()
                : (prefix + QLatin1Char('/') + info.fileName());
        const bool link = info.isSymLink() && !info.isShortcut();
        if (link) {
            if (!addLinkEntry(rel, info.symLinkTarget(), info.lastModified()))
                return false;
            continue;
        }
        if (info.isDir()) {
            if (!addDirEntry(rel, info.lastModified(), modeOf(info, true, false)))
                return false;
            if (!addTree(info.absoluteFilePath(), rel))
                return false;
            continue;
        }
        if (!addFile(rel, info.absoluteFilePath()))
            return false;
    }
    return true;
}

bool ZipCom::close()
{
    if (m_finished)
        return true;
    if (!m_open) {
        if (m_error.isEmpty())
            m_error = QStringLiteral("压缩包未打开");
        return false;
    }
    const qint64 cdOffset = m_file.pos();
    if (cdOffset < 0) {
        m_error = QStringLiteral("写入压缩包失败");
        abort();
        return false;
    }
    for (const Entry &entry : m_entries) {
        if (!writeCentral(entry)) {
            abort();
            return false;
        }
    }
    const qint64 cdEnd = m_file.pos();
    if (cdEnd < cdOffset) {
        m_error = QStringLiteral("写入目录失败");
        abort();
        return false;
    }
    const quint64 cdSize = quint64(cdEnd - cdOffset);
    const quint64 count = quint64(m_entries.size());
    if (quint64(cdOffset) > 0xffffffffu || cdSize > 0xffffffffu) {
        m_error = QStringLiteral("压缩包超过 4GB，无法完成");
        abort();
        return false;
    }
    const bool zip64 = count > 0xffffu;
    if (zip64 && !writeZip64(quint64(cdOffset), cdSize, count)) {
        abort();
        return false;
    }
    if (!writeEocd(quint64(cdOffset), cdSize, count, zip64)) {
        abort();
        return false;
    }
    if (!m_file.flush()) {
        m_error = QStringLiteral("保存压缩包失败：%1").arg(m_file.errorString());
        abort();
        return false;
    }
    m_file.close();
    m_open = false;
    m_finished = true;
    return true;
}

void ZipCom::abort()
{
    if (!m_open)
        return;
    m_file.close();
    m_open = false;
    m_finished = false;
}

bool ZipCom::compressDir(const QString &dirPath, const QString &zipFile, QString *detail,
                           const QStringList &excludeNames, const QString &password)
{
    const QFileInfo dirInfo(dirPath);
    if (!dirInfo.exists() || !dirInfo.isDir()) {
        if (detail)
            *detail = QStringLiteral("目录不存在：%1").arg(dirPath);
        return false;
    }
    if (zipFile.trimmed().isEmpty()) {
        if (detail)
            *detail = QStringLiteral("压缩包路径为空");
        return false;
    }

    const QString tempFile = zipFile + QStringLiteral(".part");
    QFile::remove(tempFile);

    ZipCom zip;
    if (!zip.open(tempFile)) {
        if (detail)
            *detail = zip.errorString();
        QFile::remove(tempFile);
        return false;
    }
    zip.m_skip.append(QFileInfo(zipFile).absoluteFilePath());
    zip.m_excludeNames = excludeNames;
    zip.setPassword(password);
    if (!zip.addTree(dirInfo.absoluteFilePath())) {
        const QString err = zip.errorString().isEmpty()
                ? QStringLiteral("压缩失败")
                : zip.errorString();
        zip.abort();
        QFile::remove(tempFile);
        if (detail)
            *detail = err;
        return false;
    }
    if (zip.fileCount() <= 0) {
        zip.abort();
        QFile::remove(tempFile);
        if (detail)
            *detail = QStringLiteral("没有可压缩的文件");
        return false;
    }
    if (!zip.close()) {
        const QString err = zip.errorString().isEmpty()
                ? QStringLiteral("压缩失败")
                : zip.errorString();
        zip.abort();
        QFile::remove(tempFile);
        if (detail)
            *detail = err;
        return false;
    }

    if (QFile::exists(zipFile) && !QFile::remove(zipFile)) {
        QFile::remove(tempFile);
        if (detail)
            *detail = QStringLiteral("无法覆盖已有压缩包：%1").arg(zipFile);
        return false;
    }
    if (!QFile::rename(tempFile, zipFile)) {
        QFile::remove(tempFile);
        if (detail)
            *detail = QStringLiteral("无法保存压缩包：%1").arg(zipFile);
        return false;
    }

    if (detail) {
        *detail = QStringLiteral("压缩完成\n目录：") + dirInfo.absoluteFilePath()
                + QStringLiteral("\n输出：") + QFileInfo(zipFile).absoluteFilePath()
                + QStringLiteral("\n文件 ") + QString::number(zip.fileCount())
                + QStringLiteral(" 个，文件夹 ") + QString::number(zip.dirCount())
                + QStringLiteral(" 个\n原始大小 ") + QString::number(zip.uncompressedSize())
                + QStringLiteral(" 字节，压缩包 ") + QString::number(QFileInfo(zipFile).size())
                + QStringLiteral(" 字节");
    }
    return true;
}
