#pragma once

#include "Sophon.h"
#include "UpdateTransaction.h"
#include <QHash>
#include <QJsonArray>
#include <QSet>

namespace quaybolt {

struct ChunkSource {
    QString path;
    qint64 offset = 0;
};

class ChunkIndex {
public:
    explicit ChunkIndex(QString root);
    void load(const QString& category, const QSet<QString>& targets, const std::atomic_bool& cancel);
    void add(const QString& category, const SophonAsset& asset, bool changed, const std::atomic_bool& cancel);
    ChunkSource find(const SophonChunk& chunk, const QString& target, const std::atomic_bool& cancel) const;
    bool save() const;
    QVector<UpdateEntry> obsolete;

private:
    QString root_;
    QString state_;
    QMultiHash<QString, ChunkSource> chunks_;
    QHash<QString, QJsonArray> manifests_;
};
}
