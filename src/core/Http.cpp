#include "Language.h"
#include "Http.h"

#include <curl/curl.h>

#include <mutex>
#include <algorithm>

namespace quaybolt {

using Clock = std::chrono::steady_clock;

void TransferControl::setPaused(bool value) {
    std::lock_guard lock(mutex_);
    paused_ = value;
    last_ = Clock::now();
    wake_.notify_all();
}

void TransferControl::setLimit(qint64 bytesPerSecond) {
    std::lock_guard lock(mutex_);
    limit_ = std::clamp<qint64>(bytesPerSecond, 0, 1LL << 30);
    budget_ = 0;
    last_ = {};
    wake_.notify_all();
}

bool TransferControl::receive(qint64 bytes, const std::atomic_bool& cancel) {
    std::unique_lock lock(mutex_);
    while (!cancel.load()) {
        if (paused_) {
            wake_.wait_for(lock, std::chrono::milliseconds(100));
            continue;
        }
        if (!limit_ || !bytes) {
            received_ += bytes;
            return true;
        }
        const auto now = Clock::now();
        if (last_ == Clock::time_point{}) last_ = now;
        budget_ = std::min(std::max(1.0, limit_ * 0.15), budget_ + std::chrono::duration<double>(now - last_).count() * limit_);
        last_ = now;
        const auto take = std::min(bytes, static_cast<qint64>(budget_));
        budget_ -= take;
        received_ += take;
        bytes -= take;
        if (!bytes) return true;
        wake_.wait_for(lock, std::chrono::milliseconds(15));
    }
    return false;
}

namespace {

struct GetContext {
    QByteArray body;
    qint64 bytes = 0;
    qint64 maxBytes = INT64_MAX;
    std::atomic_bool* cancel = nullptr;
    TransferControl* control = nullptr;
    Clock::time_point lastByte = Clock::now();
};

int checkCancel(void* data, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    auto* context = static_cast<GetContext*>(data);
    if (context->cancel && context->cancel->load()) return 1;
    if (!context->control) return 0;
    if (context->control->paused()) context->lastByte = Clock::now();
    return Clock::now() - context->lastByte > std::chrono::seconds(30);
}

size_t writeCallback(char* data, size_t size, size_t count, void* userdata) {
    auto* context = static_cast<GetContext*>(userdata);
    if (size * count > static_cast<size_t>(context->maxBytes - context->bytes)) return 0;
    context->bytes += size * count;
    if (context->cancel != nullptr && context->cancel->load()) return 0;
    if (context->control && !context->control->receive(size * count, *context->cancel)) return 0;
    context->lastByte = Clock::now();
    context->body.append(data, static_cast<qsizetype>(size * count));
    return size * count;
}

std::once_flag g_init;
void ensureInit() {
    std::call_once(g_init, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

}  // namespace

HttpResult httpGet(const QString& url, const ProxySetting& proxy, int timeoutMs,
                   std::atomic_bool* cancel, TransferControl* control, const HttpOptions& options) {
    ensureInit();
    HttpResult result;
    GetContext context;
    context.maxBytes = options.maxBytes;
    context.cancel = cancel;
    context.control = cancel ? control : nullptr;

    // 每个线程复用一个句柄，保留连接缓存（keep-alive），避免每块重新握手。
    // 用 thread_local 的析构函数释放句柄，避免线程退出时泄漏连接。
    struct Handle {
        CURL* curl = nullptr;
        Handle() : curl(curl_easy_init()) {}
        ~Handle() {
            if (curl != nullptr) curl_easy_cleanup(curl);
        }
    };
    thread_local Handle handle;
    CURL* curl = handle.curl;
    if (curl == nullptr) {
        result.error = Text::tr("无法初始化 HTTP 客户端");
        return result;
    }
    curl_easy_setopt(curl, CURLOPT_URL, url.toUtf8().constData());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, context.control ? 0L : static_cast<long>(timeoutMs / 1000));
    // 传输停滞时尽快失败，交给上层重试，避免长时间挂住。
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, context.control ? 0L : 30L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "Quaybolt/0.1");
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &context);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, checkCancel);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &context);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, options.range.isEmpty() ? "" : "identity");
    curl_slist* headers = nullptr;
    if (!options.json.isEmpty()) {
        headers = curl_slist_append(nullptr, "Content-Type: application/json");
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, options.json.constData());
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    }
    if (!options.range.isEmpty()) curl_easy_setopt(curl, CURLOPT_RANGE, options.range.constData());
    if (url.startsWith("https://")) {
#if LIBCURL_VERSION_NUM >= 0x075500
        curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
        curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, CURLPROTO_HTTPS);
#endif
    }

    switch (proxy.mode) {
        case ProxyMode::Inherit:
            break;
        case ProxyMode::Direct:
            curl_easy_setopt(curl, CURLOPT_PROXY, "");
            break;
        case ProxyMode::Custom:
            curl_easy_setopt(curl, CURLOPT_PROXY, proxy.url.toUtf8().constData());
            break;
    }

    const CURLcode code = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &result.status);
    curl_easy_reset(curl);
    curl_slist_free_all(headers);
    result.received = context.bytes;

    if (code != CURLE_OK) {
        result.error = (cancel != nullptr && cancel->load()) ? Text::tr("已取消")
                                                             : Text::tr("请求失败：%1").arg(curl_easy_strerror(code));
        return result;
    }
    result.ok = true;
    result.body = std::move(context.body);
    return result;
}

}  // namespace quaybolt
