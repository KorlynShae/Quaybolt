#pragma once

#include <QObject>
#include <QString>
#include <atomic>

#include "Settings.h"

namespace quaybolt {

struct DownloadResult {
    bool ok = false;
    QString error;
    qint64 bytes = 0;
    QString path;
};

// libcurl 下载，放到工作线程运行。校验 SHA256，使用 QSaveFile 原子提交。
class Downloader : public QObject {
    Q_OBJECT
public:
    Downloader(QString url, QString destPath, ProxySetting proxy, QString expectedSha256,
               QObject* parent = nullptr);

    void requestCancel();

public slots:
    void run();

signals:
    void progress(qint64 received, qint64 total);
    void finished(quaybolt::DownloadResult result);

private:
    QString url_;
    QString destPath_;
    ProxySetting proxy_;
    QString expectedSha256_;
    std::atomic_bool cancel_{false};
};

}  // namespace quaybolt

Q_DECLARE_METATYPE(quaybolt::DownloadResult)
