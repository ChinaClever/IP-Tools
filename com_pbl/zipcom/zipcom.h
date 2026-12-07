#ifndef ZIPCOM_H
#define ZIPCOM_H

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QStringList>
#include <QVector>

// 把目录打成标准 zip（deflate），替代外部 gzipFile.exe。
// 压缩包内是目录中的相对路径，不额外套一层目录名。
class ZipCom
{
public:
    ZipCom();
    ~ZipCom();

    ZipCom(const ZipCom &) = delete;
    ZipCom &operator=(const ZipCom &) = delete;

    // 0 只存储，1-9 为压缩级别，-1 使用默认级别。
    void setCompressionLevel(int level);
    // 非空时使用传统 ZIP 密码。空字符串表示不加密。
    void setPassword(const QString &password);

    bool open(const QString &zipFile);
    bool addFile(const QString &entryName, const QString &sourceFile);
    bool addDirectory(const QString &entryName);
    bool addSymLink(const QString &entryName, const QString &target);
    bool addTree(const QString &dirPath, const QString &prefix = QString());
    bool close();
    void abort();

    QString errorString() const;
    int fileCount() const;
    int dirCount() const;
    qint64 uncompressedSize() const;

    // excludeNames 是源目录第一层要跳过的文件或文件夹名。
    // 成功时 detail 为摘要，失败时为原因。失败不会留下半截 zip。
    static bool compressDir(const QString &dirPath, const QString &zipFile, QString *detail = nullptr,
                            const QStringList &excludeNames = QStringList(),
                            const QString &password = QString());

private:
    struct Entry {
        QByteArray name;
        quint16 method = 0;
        quint16 flags = 0;
        quint16 dosTime = 0;
        quint16 dosDate = 0;
        quint32 crc = 0;
        quint32 compSize = 0;
        quint32 uncompSize = 0;
        quint32 localOffset = 0;
        quint32 externalAttr = 0;
    };

    bool writeRaw(const char *data, int len);
    bool write16(quint16 value);
    bool write32(quint32 value);
    bool write64(quint64 value);
    bool writeLocalHeader(Entry &entry, bool sizesKnown);
    bool patchLocalSizes(const Entry &entry);
    bool writeCentral(const Entry &entry);
    bool writeZip64(quint64 cdOffset, quint64 cdSize, quint64 count);
    bool writeEocd(quint64 cdOffset, quint64 cdSize, quint64 count, bool zip64);
    bool storeFile(QFile &in, Entry &entry);
    bool deflateFile(QFile &in, Entry &entry);
    bool addDirEntry(const QString &entryName, const QDateTime &modified, quint32 mode);
    bool addLinkEntry(const QString &entryName, const QString &target, const QDateTime &modified);
    bool addEncryptedFile(const QString &entryName, const QFileInfo &info, QFile &in);
    bool loadCompressed(QFile &in, bool store, QByteArray *payload, quint32 *crc, quint32 *rawSize, quint16 *method);
    QByteArray encryptTraditional(const QByteArray &data, quint32 crc) const;
    bool shouldSkip(const QString &path) const;
    bool isExcludedName(const QString &fileName) const;
    void pump(qint64 bytes);
    int zlibLevel() const;

    static QByteArray makeName(const QString &entryName, bool directory, QString *error);
    static void toDos(const QDateTime &dt, quint16 *dosTime, quint16 *dosDate);
    static quint32 modeOf(const QFileInfo &info, bool isDir, bool isLink);
    static bool samePath(const QString &left, const QString &right);

    QFile m_file;
    QVector<Entry> m_entries;
    QStringList m_skip;
    QStringList m_excludeNames;
    QString m_error;
    QByteArray m_password;
    int m_level = -1;
    int m_fileCount = 0;
    int m_dirCount = 0;
    qint64 m_rawBytes = 0;
    qint64 m_pumpBytes = 0;
    bool m_open = false;
    bool m_finished = false;
};

#endif // ZIPCOM_H
