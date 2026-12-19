#pragma once

#include <QByteArray>
#include <QString>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>

#include "Settings.h"

namespace quaybolt {

// 所有 CDN 工作线程共享同一个速率预算。暂停和限速都可以被取消唤醒。
class TransferControl {
public:
    void setPaused(bool value);
    void setLimit(qint64 bytesPerSecond);
    bool receive(qint64 bytes, const std::atomic_bool& cancel);
    bool paused() const { return paused_.load(); }
    qint64 received() const { return received_.load(); }
private:
    std::atomic_bool paused_{false};
    std::atomic<qint64> received_{0};
    std::mutex mutex_;
    std::condition_variable wake_;
    qint64 limit_ = 0;
    double budget_ = 0;
    std::chrono::steady_clock::time_point last_{};
};

struct HttpResult {
    bool ok = false;
    QByteArray body;
    long status = 0;
    qint64 received = 0;
    QString error;
};

struct HttpOptions {
    QByteArray json;
    QByteArray range;
    qint64 maxBytes = INT64_MAX;
};

// 默认 GET，提供 json 时 POST。直连时显式关闭代理；cancel 非空时可中断传输。
HttpResult httpGet(const QString& url, const ProxySetting& proxy, int timeoutMs = 60000,
                   std::atomic_bool* cancel = nullptr, TransferControl* control = nullptr,
                   const HttpOptions& options = {});

}  // namespace quaybolt
