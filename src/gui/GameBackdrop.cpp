#include "GameBackdrop.h"
#include "Http.h"
#include "Language.h"
#include "Paths.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QSaveFile>
#include <QUrl>
#include <webp/decode.h>

namespace quaybolt {
namespace {
constexpr int maxImage = 12 * 1024 * 1024;

QImage decode(const QByteArray& bytes) {
    const auto* data = reinterpret_cast<const uint8_t*>(bytes.constData());
    int w, h;
    if (!WebPGetInfo(data, bytes.size(), &w, &h) || w > 4096 || h > 2560 || w < h) return {};
    QImage image(w, h, QImage::Format_RGBA8888);
    if (image.isNull() || !WebPDecodeRGBAInto(data, bytes.size(), image.bits(),
                                             image.sizeInBytes(), image.bytesPerLine())) return {};
    return image;
}

QString catalog(Region region, const QString& language) {
    const bool cn = region == Region::China;
    return QString("https://%1/hyp/hyp-connect/api/getAllGameBasicInfo?launcher_id=%2&language=%3")
        .arg(cn ? "hyp-api.mihoyo.com" : "sg-hyp-api.hoyoverse.com",
             cn ? "jGHBHlcOq1" : "VYTpXlbWo8", cn ? QString("zh-cn") : voiceForLanguage(language));
}
}

QString GameBackdrop::imageUrl(const QByteArray& response, const QString& id) {
    const auto root = QJsonDocument::fromJson(response).object();
    if (id.isEmpty() || root["retcode"].toInt(-1) != 0) return {};
    const auto games = root["data"].toObject()["game_info_list"].toArray();
    for (const auto& entry : games) {
        const auto game = entry.toObject();
        if (game["game"].toObject()["id"].toString() != id) continue;
        QString fallback;
        for (const auto& item : game["backgrounds"].toArray()) {
            const auto poster = item.toObject();
            const auto url = poster["background"].toObject()["url"].toString();
            const QUrl parsed(url, QUrl::StrictMode);
            if (url.size() > 2048 || !parsed.isValid() || parsed.scheme() != "https" ||
                !parsed.userInfo().isEmpty() || parsed.port(443) != 443) continue;
            const auto host = parsed.host();
            if (host != "launcher-webstatic.mihoyo.com" && host != "launcher-webstatic.hoyoverse.com" &&
                host != "fastcdn.hoyoverse.com") continue;
            // 视频条目的标题可能独立于底图，优先使用已带标题的静态海报。
            if (poster["type"].toString() != "BACKGROUND_TYPE_VIDEO") return url;
            if (fallback.isEmpty()) fallback = url;
        }
        return fallback;
    }
    return {};
}

GameBackdrop::GameBackdrop(QWidget* parent) : QScrollArea(parent) {
    setObjectName("gameBackdrop");
    pool_.setMaxThreadCount(2);
}

GameBackdrop::~GameBackdrop() {
    cancel_ = true;
    pool_.waitForDone();
}

void GameBackdrop::select(const QString& game, Region region) {
    selected_ = officialGameId(game, region);
    viewport()->update();
}

void GameBackdrop::present(const QString& id, const QImage& image) {
    QMetaObject::invokeMethod(this, [this, id, image] {
        images_.insert(id, image);
        if (id == selected_) viewport()->update();
        emit imageAvailable(id, image);
    }, Qt::QueuedConnection);
}

void GameBackdrop::loadAtStartup(const QString& language, const ProxySetting& proxy) {
    for (Region region : {Region::China, Region::Global}) {
        pool_.start([this, region, api = catalog(region, language), proxy] {
            loadRegion(region, api, proxy);
        });
    }
}

void GameBackdrop::loadRegion(Region region, const QString& api, const ProxySetting& proxy) {
    const auto root = paths::cacheDir() + "/backgrounds/";
    const auto suffix = "/" + regionId(region) + ".cache";
    QMap<QString, QString> previous;
    // 优先展示所有已有图片，网络请求慢时也能立即进入游戏页。
    for (const auto& game : games()) {
        if (cancel_) return;
        const auto id = officialGameId(game.id, region);
        QFile file(root + game.id + suffix);
        if (!file.open(QIODevice::ReadOnly) || file.size() > maxImage + 2049) continue;
        const auto url = QString::fromUtf8(file.readLine(2049).trimmed());
        const auto cached = decode(file.read(maxImage));
        if (cached.isNull()) continue;
        present(id, cached);
        previous.insert(id, url);
    }

    if (cancel_ || qEnvironmentVariableIsSet("QUAYBOLT_OFFLINE_BACKGROUNDS")) return;
    auto fetch = [&](const QString& url, int timeout, int limit) {
        HttpOptions options;
        options.maxBytes = limit;
        auto result = httpGet(url, proxy, timeout, &cancel_, nullptr, options);
        if (!cancel_ && !result.ok && (result.status == 0 || result.status >= 500))
            result = httpGet(url, proxy, timeout, &cancel_, nullptr, options);
        return result;
    };
    const auto response = fetch(api, 7000, 1024 * 1024);
    if (cancel_ || !response.ok) return;
    for (const auto& game : games()) {
        if (cancel_) return;
        const auto id = officialGameId(game.id, region);
        const auto url = imageUrl(response.body, id);
        if (url.isEmpty() || url == previous.value(id)) continue;
        const auto download = fetch(url, 30000, maxImage);
        if (cancel_ || !download.ok) continue;
        const auto image = decode(download.body);
        if (cancel_ || image.isNull()) continue;
        present(id, image);
        if (!QDir().mkpath(root + game.id)) continue;
        // 只有新图解码成功且完整写入后才替换旧缓存。
        QSaveFile output(root + game.id + suffix);
        const auto header = url.toUtf8() + '\n';
        if (output.open(QIODevice::WriteOnly) && output.write(header) == header.size() &&
            output.write(download.body) == download.body.size()) output.commit();
    }
}

void GameBackdrop::scrollContentsBy(int dx, int dy) {
    QScrollArea::scrollContentsBy(dx, dy);
    viewport()->update();
}

void GameBackdrop::paintEvent(QPaintEvent*) {
    QPainter p(viewport());
    const auto image = images_.value(selected_);
    const QRect area = viewport()->rect();
    if (image.isNull() || area.isEmpty()) {
        p.fillRect(area, palette().window());
        return;
    }
    QRectF crop(QPointF(), QSizeF(area.size()).scaled(image.size(), Qt::KeepAspectRatio));
    // 官方海报左上角是游戏标识和版本标题，缩放时保留安全边距。
    crop.moveLeft(qMin((image.width() - crop.width()) / 2, image.width() * 0.06));
    crop.moveTop(qMin((image.height() - crop.height()) / 2, image.height() * 0.05));
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(QRectF(area), image, crop);
}
}
