#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>

namespace quaybolt {

// 官方 Sophon 清单里的一块。块本身是 zstd 压缩的，解压后写到文件的指定偏移。
struct SophonChunk {
    QString name;              // 下载文件名
    QString md5Decompressed;   // 解压后内容的 md5
    QString md5Compressed;     // 下载文件的 md5
    qint64 offset = 0;         // 在目标文件中的偏移
    qint64 size = 0;           // 压缩后大小
    qint64 sizeDecompressed = 0;
};

struct SophonAsset {
    QString path;              // 相对安装目录的路径
    qint64 size = 0;
    QString md5;
    int type = 0;              // 0=文件，1=目录
    QVector<SophonChunk> chunks;
};

// 解析 Sophon 清单（zstd 解压后的 protobuf）。
QVector<SophonAsset> parseSophonManifest(const QByteArray& raw, QString* error);

// zstd 解压。失败返回 false。
// expectedSize 用于帧头没有内容大小的流式帧。
bool zstdDecompress(const QByteArray& input, QByteArray* output, QString* error,
                    qint64 expectedSize = -1);
// 用 zstd 压缩内容的大小上限做判断时使用；返回解压后大小，失败返回 -1。
qint64 zstdDecompressedSize(const QByteArray& input);

}  // namespace quaybolt
