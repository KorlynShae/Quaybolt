#pragma once
#include "Http.h"
#include "Sophon.h"
#include <QJsonObject>
#include <QLockFile>
#include <QSet>
#include <functional>

namespace quaybolt {

struct PatchSlice {
    QString path, md5, original, originalHash, id, checksum;
    qint64 size = 0, originalSize = 0, bundleSize = 0, offset = 0, length = 0;
};
bool parsePatchManifest(const QByteArray& data, const QString& base, QVector<PatchSlice>& result);

struct PatchBuild {
    QString base, target, cache, identity;
    QJsonObject categories;
    bool complete = false;
};

QString branchesUrl(const QString& game, Region region);
QJsonObject gameBranches(const QByteArray& response, const QString& officialId);
PatchBuild queryPatch(const QString& game, Region region, const QString& root, const QString& base,
                      const QString& target, const ProxySetting& proxy, std::atomic_bool& cancel,
                      const QJsonObject& branches = {});
QString patchCache(const QString& game, Region region, const QString& root);
bool clearPatchCache(const QString& cache);
QString cachedPatchBase(const QString& cache, const QString& target);

class GamePatch {
public:
    struct Bundle {
        QString id, checksum, prefix;
        qint64 size = 0, offset = 0;
    };
    GamePatch(PatchBuild build, ProxySetting proxy, std::atomic_bool& cancel, TransferControl& control);
    bool prepare(QString& error, bool readOnly = false);
    bool loadCategory(const QByteArray& raw, const QString& prefix);
    bool fetch(Bundle& bundle, const std::function<void(qint64)>& progress);
    bool apply(const PatchSlice& slice, const QString& root, int output, QString* reason = nullptr);
    bool finish();
    bool removeConsumed(const QSet<QString>& ids);
    PatchBuild build;
    QHash<QString, PatchSlice> slices;
    QMap<QString, Bundle> bundles;
private:
    ProxySetting proxy_;
    std::atomic_bool& cancel_;
    TransferControl& control_;
    QLockFile lock_;
};
}
