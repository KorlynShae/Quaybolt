#include "Language.h"
#include "GamePatch.h"
#include <QRegularExpression>
#include "Sophon.h"

#include <zstd.h>

#include <climits>

namespace quaybolt {

namespace {

bool readVarint(const QByteArray& data, int& offset, quint64* value) {
    quint64 result = 0;
    int shift = 0;
    while (offset < data.size()) {
        const auto byte = static_cast<quint8>(data.at(offset++));
        if (shift == 63 && byte > 1) return false;
        result |= static_cast<quint64>(byte & 0x7f) << shift;
        if ((byte & 0x80) == 0) {
            *value = result;
            return true;
        }
        shift += 7;
        if (shift > 63) return false;
    }
    return false;
}

struct Field {
    int number = 0;
    int wireType = 0;
    quint64 varint = 0;
    QByteArray bytes;
};

bool readFields(const QByteArray& data, QVector<Field>* fields) {
    int offset = 0;
    while (offset < data.size()) {
        quint64 key = 0;
        if (!readVarint(data, offset, &key)) return false;
        Field field;
        field.number = static_cast<int>(key >> 3);
        field.wireType = static_cast<int>(key & 7);
        switch (field.wireType) {
            case 0:
                if (!readVarint(data, offset, &field.varint)) return false;
                break;
            case 1:
                if (data.size() - offset < 8) return false;
                field.bytes = data.mid(offset, 8);
                offset += 8;
                break;
            case 2: {
                quint64 length = 0;
                if (!readVarint(data, offset, &length)) return false;
                if (length > static_cast<quint64>(data.size() - offset)) return false;
                field.bytes = data.mid(offset, static_cast<int>(length));
                offset += static_cast<int>(length);
                break;
            }
            case 5:
                if (data.size() - offset < 4) return false;
                field.bytes = data.mid(offset, 4);
                offset += 4;
                break;
            default:
                return false;
        }
        fields->push_back(field);
    }
    return true;
}

}  // namespace
bool parsePatchManifest(const QByteArray& data, const QString& base, QVector<PatchSlice>& result) {
    QVector<Field> top;
    if (!readFields(data, &top)) return false;
    for (const auto& file : top) {
        if (file.number != 1) continue;
        QVector<Field> fields;
        if (!readFields(file.bytes, &fields)) return false;
        PatchSlice slice;
        QByteArray patch;
        for (const auto& f : fields) {
            if (f.number == 1) slice.path = QString::fromUtf8(f.bytes);
            if (f.number == 2) slice.size = f.varint;
            if (f.number == 3) slice.md5 = QString::fromLatin1(f.bytes).toLower();
            if (f.number != 4) continue;
            QVector<Field> entry;
            if (!readFields(f.bytes, &entry)) return false;
            QString key;
            QByteArray value;
            for (const auto& pair : entry) {
                if (pair.number == 1) key = QString::fromUtf8(pair.bytes);
                if (pair.number == 2) value = pair.bytes;
            }
            if (key == base) patch = value;
        }
        if (patch.isEmpty()) continue;
        QVector<Field> info;
        if (!readFields(patch, &info)) return false;
        for (const auto& f : info) {
            switch (f.number) {
                case 1: slice.id = QString::fromLatin1(f.bytes); break;
                case 2: if (QString::fromUtf8(f.bytes) != base) return false; break;
                case 4: slice.bundleSize = f.varint; break;
                case 5: slice.checksum = QString::fromLatin1(f.bytes).toLower(); break;
                case 6: slice.offset = f.varint; break;
                case 7: slice.length = f.varint; break;
                case 8: slice.original = QString::fromUtf8(f.bytes); break;
                case 9: slice.originalSize = f.varint; break;
                case 10: slice.originalHash = QString::fromLatin1(f.bytes).toLower(); break;
            }
        }
        static const QRegularExpression id("^[0-9a-f]{16}_[0-9a-f]{32}$");
        if (!id.match(slice.id).hasMatch() || slice.checksum != slice.id.mid(17) ||
            slice.size < 0 || slice.originalSize < 0 || slice.path.isEmpty() || slice.md5.size() != 32 ||
            slice.bundleSize <= 0 || slice.bundleSize > (1LL << 40) || slice.offset < 0 ||
            slice.length <= 0 || slice.offset > slice.bundleSize - slice.length) return false;
        result.push_back(slice);
    }
    return true;
}


QVector<SophonAsset> parseSophonManifest(const QByteArray& raw, QString* error) {
    QVector<SophonAsset> assets;
    QVector<Field> top;
    if (!readFields(raw, &top)) {
        if (error != nullptr) *error = Text::tr("清单不是合法的 protobuf");
        return assets;
    }

    for (const auto& entry : top) {
        if (entry.number != 1 || entry.wireType != 2) continue;
        QVector<Field> assetFields;
        if (!readFields(entry.bytes, &assetFields)) {
            if (error) *error = Text::tr("文件条目损坏");
            return {};
        }

        SophonAsset asset;
        for (const auto& field : assetFields) {
            switch (field.number) {
                case 1:
                    asset.path = QString::fromUtf8(field.bytes);
                    break;
                case 3:
                    asset.type = static_cast<int>(field.varint);
                    break;
                case 4:
                    asset.size = static_cast<qint64>(field.varint);
                    break;
                case 5:
                    asset.md5 = QString::fromUtf8(field.bytes).toLower();
                    break;
                case 2: {
                    QVector<Field> chunkFields;
                    if (!readFields(field.bytes, &chunkFields)) {
                        if (error) *error = Text::tr("分块条目损坏");
                        return {};
                    }
                    SophonChunk chunk;
                    for (const auto& chunkField : chunkFields) {
                        switch (chunkField.number) {
                            case 1: chunk.name = QString::fromUtf8(chunkField.bytes); break;
                            case 2: chunk.md5Decompressed = QString::fromUtf8(chunkField.bytes).toLower(); break;
                            case 3: chunk.offset = static_cast<qint64>(chunkField.varint); break;
                            case 4: chunk.size = static_cast<qint64>(chunkField.varint); break;
                            case 5: chunk.sizeDecompressed = static_cast<qint64>(chunkField.varint); break;
                            case 7: chunk.md5Compressed = QString::fromUtf8(chunkField.bytes).toLower(); break;
                            default: break;
                        }
                    }
                    asset.chunks.push_back(chunk);
                    break;
                }
                default:
                    break;
            }
        }
        if (asset.path.isEmpty()) {
            if (error) *error = Text::tr("文件条目缺少路径");
            return {};
        }
        assets.push_back(std::move(asset));
    }
    return assets;
}

bool zstdDecompress(const QByteArray& input, QByteArray* output, QString* error,
                    qint64 expectedSize) {
    unsigned long long size = ZSTD_getFrameContentSize(input.constData(), input.size());
    if (size == ZSTD_CONTENTSIZE_UNKNOWN && expectedSize > 0) {
        // 流式帧没有记录内容大小，用清单给出的解压大小作为输出上限。
        size = static_cast<unsigned long long>(expectedSize);
    }
    if (size == ZSTD_CONTENTSIZE_ERROR || size == ZSTD_CONTENTSIZE_UNKNOWN) {
        if (error != nullptr) *error = Text::tr("无法读取 zstd 内容大小");
        return false;
    }
    if (size == 0 || size > static_cast<unsigned long long>(INT32_MAX)) {
        if (error != nullptr) *error = Text::tr("zstd 内容大小超出支持范围");
        return false;
    }
    output->resize(static_cast<int>(size));
    const size_t written = ZSTD_decompress(output->data(), output->size(), input.constData(), input.size());
    if (ZSTD_isError(written)) {
        if (error != nullptr) *error = Text::tr("zstd 解压失败：%1").arg(ZSTD_getErrorName(written));
        return false;
    }
    output->resize(static_cast<int>(written));
    return true;
}

qint64 zstdDecompressedSize(const QByteArray& input) {
    const unsigned long long size = ZSTD_getFrameContentSize(input.constData(), input.size());
    if (size == ZSTD_CONTENTSIZE_ERROR || size == ZSTD_CONTENTSIZE_UNKNOWN) return -1;
    return static_cast<qint64>(size);
}

}  // namespace quaybolt
