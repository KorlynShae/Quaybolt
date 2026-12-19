#include "Language.h"
#include "Download.h"

#include <QByteArrayView>
#include <QCryptographicHash>
#include <QDir>
#include <QSaveFile>
#include <QRegularExpression>
#include <QFileInfo>

#include <cerrno>
#include <cstring>
#include <unistd.h>

#include <curl/curl.h>

#include <QDateTime>

#include <mutex>

namespace quaybolt {

namespace {

struct WriteContext {
    QSaveFile* file = nullptr;
    QCryptographicHash* hash = nullptr;
    Downloader* owner = nullptr;
    qint64 received = 0;
    qint64 lastEmit = 0;
    std::atomic_bool* cancel = nullptr;
};

std::once_flag g_curlInit;
void ensureCurlInit() {
    std::call_once(g_curlInit, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

size_t writeCallback(char* data, size_t size, size_t count, void* userdata) {
    auto* context = static_cast<WriteContext*>(userdata);
    if (context->cancel->load()) return 0;  // 取消下载
    const size_t bytes = size * count;
    if (context->file->write(data, static_cast<qint64>(bytes)) != static_cast<qint64>(bytes)) return 0;
    context->hash->addData(QByteArrayView(data, static_cast<qsizetype>(bytes)));
    context->received += static_cast<qint64>(bytes);
    return bytes;
}

int progressCallback(void* userdata, curl_off_t dltotal, curl_off_t, curl_off_t, curl_off_t) {
    auto* context = static_cast<WriteContext*>(userdata);
    if (context->cancel->load()) return 1;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - context->lastEmit < 100) return 0;
    context->lastEmit = now;
    emit context->owner->progress(context->received, static_cast<qint64>(dltotal));
    return 0;
}

}  // namespace

Downloader::Downloader(QString url, QString destPath, ProxySetting proxy, QString expectedSha256,
                       QObject* parent)
    : QObject(parent),
      url_(std::move(url)),
      destPath_(std::move(destPath)),
      proxy_(std::move(proxy)),
      expectedSha256_(std::move(expectedSha256)) {}

void Downloader::requestCancel() { cancel_.store(true); }

void Downloader::run() {
    DownloadResult result;
    ensureCurlInit();

    QString error;
    if (destPath_.isEmpty() || url_.isEmpty()) {
        result.error = Text::tr("下载地址或目标路径为空");
        emit finished(result);
        return;
    }
    static const QRegularExpression sha256(R"(\A[0-9A-Fa-f]{64}\z)");
    if (!sha256.match(expectedSha256_).hasMatch()) {
        result.error = Text::tr("下载组件需要提供完整的 64 位十六进制 SHA256");
        emit finished(result);
        return;
    }
    if (QDir().mkpath(QFileInfo(destPath_).absolutePath()) == false) {
        result.error = Text::tr("无法创建下载目录：") + QFileInfo(destPath_).absolutePath();
        emit finished(result);
        return;
    }

    QSaveFile file(destPath_);
    if (!file.open(QIODevice::WriteOnly)) {
        result.error = Text::tr("无法写入下载文件：") + file.errorString();
        emit finished(result);
        return;
    }

    QCryptographicHash hash(QCryptographicHash::Sha256);
    WriteContext context{&file, &hash, this, 0, 0, &cancel_};

    CURL* curl = curl_easy_init();
    if (curl == nullptr) {
        result.error = Text::tr("无法初始化 HTTP 客户端");
        emit finished(result);
        return;
    }

    curl_easy_setopt(curl, CURLOPT_URL, url_.toUtf8().constData());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "Quaybolt/0.1");
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &context);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progressCallback);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &context);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);

    // 两套代理设置：直连时显式关闭代理，避免 libcurl 继承环境变量。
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
    const QString actual = QString::fromLatin1(hash.result().toHex());
    if (cancel_.load()) {
        result.error = Text::tr("下载已取消");
    } else if (code != CURLE_OK) {
        result.error = Text::tr("下载失败：%1").arg(curl_easy_strerror(code));
    } else if (actual.compare(expectedSha256_, Qt::CaseInsensitive) != 0) {
        result.error = Text::tr("下载文件校验失败：期望 %1，实际 %2").arg(expectedSha256_, actual);
    } else if (!file.flush()) {
        result.error = Text::tr("写入下载文件失败：") + file.errorString();
    } else if (::fsync(file.handle()) != 0) {
        result.error = Text::tr("同步下载文件失败：") + QString::fromLocal8Bit(std::strerror(errno));
    } else if (!file.commit()) {
        result.error = Text::tr("保存下载文件失败：") + file.errorString();
    }
    if (!result.error.isEmpty()) {
        emit finished(result);
        return;
    }

    result.ok = true;
    result.bytes = context.received;
    result.path = destPath_;
    emit finished(result);
}

}  // namespace quaybolt
