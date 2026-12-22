#include "Language.h"
#include "GamePatch.h"
#include "VersionQuery.h"

#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <curl/curl.h>

#include "Paths.h"

namespace quaybolt {

namespace {

// 国服与国际服的官方启动器标识，用于 getGameScanInfo。
constexpr char kChinaLauncherId[] = "jGHBHlcOq1";
constexpr char kGlobalLauncherId[] = "VYTpXlbWo8";
constexpr char kChinaHost[] = "https://hyp-api.mihoyo.com";
constexpr char kGlobalHost[] = "https://sg-hyp-api.hoyoverse.com";

int cancelCallback(void* userdata, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    auto* cancel = static_cast<std::atomic_bool*>(userdata);
    return (cancel != nullptr && cancel->load()) ? 1 : 0;
}

size_t appendToString(char* data, size_t size, size_t count, void* userdata) {
    auto* buffer = static_cast<QByteArray*>(userdata);
    buffer->append(data, static_cast<qsizetype>(size * count));
    return size * count;
}

QString md5OfFile(const QString& path, const std::atomic_bool& cancel) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Md5);
    QByteArray buffer(128 * 1024, Qt::Uninitialized);
    while (!file.atEnd()) {
        if (cancel.load()) return {};
        const auto count = file.read(buffer.data(), buffer.size());
        if (count <= 0) return {};
        hash.addData(QByteArrayView(buffer.constData(), count));
    }
    return QString::fromLatin1(hash.result().toHex());
}

}  // namespace

VersionQuery::VersionQuery(QString gameId, Region region, QString installDir, ProxySetting proxy,
                           QObject* parent)
    : QObject(parent),
      gameId_(std::move(gameId)),
      region_(region),
      installDir_(std::move(installDir)),
      proxy_(std::move(proxy)) {}

void VersionQuery::requestCancel() { cancel_.store(true); }

void VersionQuery::run() {
    VersionInfo info;
    const GameDescriptor* game = findGame(gameId_);
    if (game == nullptr) {
        info.error = Text::tr("未知游戏 ID");
        emit finished(info);
        return;
    }

    // 本地版本：官方列表按可执行文件 md5 索引，先用本地 exe 换取身份。
    const QString exePath = installDir_ + "/" + game->executableFor(region_);
    const QString localMd5 = md5OfFile(exePath, cancel_);
    if (cancel_.load()) {
        info.error = Text::tr("已取消");
        emit finished(info);
        return;
    }
    if (localMd5.isEmpty()) {
        info.error = Text::tr("无法读取本地可执行文件：") + exePath;
        emit finished(info);
        return;
    }

    const QString url = QString("%1/hyp/hyp-connect/api/getGameScanInfo?launcher_id=%2")
                            .arg(region_ == Region::China ? kChinaHost : kGlobalHost,
                                 region_ == Region::China ? kChinaLauncherId : kGlobalLauncherId);
    info.source = url;
    info.proxyNote = proxyModeDisplayName(proxy_.mode);

    QByteArray response;
    CURL* curl = curl_easy_init();
    if (curl == nullptr) {
        info.error = Text::tr("无法初始化 HTTP 客户端");
        emit finished(info);
        return;
    }
    curl_easy_setopt(curl, CURLOPT_URL, url.toUtf8().constData());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 3L);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "Quaybolt/0.1");
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, appendToString);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, cancelCallback);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &cancel_);
    switch (proxy_.mode) {
        case ProxyMode::Inherit:
            break;
        case ProxyMode::Direct:
            curl_easy_setopt(curl, CURLOPT_PROXY, "");
            break;
        case ProxyMode::Custom:
            curl_easy_setopt(curl, CURLOPT_PROXY, proxy_.url.toUtf8().constData());
            break;
    }
    const CURLcode code = curl_easy_perform(curl);
    curl_easy_cleanup(curl);

    if (code != CURLE_OK) {
        info.error = cancel_.load() ? Text::tr("已取消") : Text::tr("版本查询失败：%1").arg(curl_easy_strerror(code));
        emit finished(info);
        return;
    }

    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(response, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        info.error = Text::tr("版本接口返回无法解析");
        emit finished(info);
        return;
    }
    const QJsonObject root = document.object();
    if (root.value("retcode").toInt(-1) != 0) {
        info.error = Text::tr("版本接口返回错误：") + root.value("message").toString();
        emit finished(info);
        return;
    }

    for (const auto& value : root.value("data").toObject().value("game_scan_info").toArray()) {
        const QJsonObject entry = value.toObject();
        if (entry.value("game_id").toString() != officialGameId(gameId_, region_)) continue;
        const QJsonArray exeList = entry.value("game_exe_list").toArray();
        // 扫描列表会提前收录预下载版本，仅用于识别本地文件。
        const auto release = httpGet(branchesUrl(gameId_, region_), proxy_, 12000, &cancel_);
        if (!release.ok) {
            info.error = cancel_ ? Text::tr("已取消") : Text::tr("获取分支失败：") + release.error;
            emit finished(info);
            return;
        }
        const auto branches = gameBranches(release.body, officialGameId(gameId_, region_));
        info.latest = branches["main"].toObject()["tag"].toString();
        if (QVersionNumber::fromString(info.latest).isNull()) {
            info.error = Text::tr("分支信息不完整");
            emit finished(info);
            return;
        }
        QString matchedVersion;
        for (const auto& exeValue : exeList) {
            const QJsonObject exe = exeValue.toObject();
            if (exe.value("md5").toString().compare(localMd5, Qt::CaseInsensitive) == 0) {
                const auto version = exe.value("version").toString();
                if (matchedVersion.isEmpty() || version == info.latest) matchedVersion = version;
                if (matchedVersion == info.latest) break;
            }
        }
        if (QVersionNumber::fromString(matchedVersion).isNull()) continue;
        info.ok = true;
        info.gameId = entry.value("game_id").toString();
        info.local = matchedVersion;

        if (info.local == info.latest) {
            auto patch = queryPatch(gameId_, region_, installDir_, info.local, {}, proxy_, cancel_, branches);
            info.upcoming = patch.target;
            info.preloaded = patch.complete;
        }
        emit finished(info);
        return;
    }

    // 能连上接口，但本地可执行文件不在列表里：按需求报告原因，不猜测版本。
    info.error = Text::tr("本地可执行文件不在官方版本列表中，无法识别版本");
    emit finished(info);
}

}  // namespace quaybolt
