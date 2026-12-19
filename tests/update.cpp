#include "GameDownload.h"
#include "GameDirectoryLock.h"
#include "UpdateTransaction.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QUrl>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

using namespace quaybolt;
using namespace std::chrono_literals;

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "失败 %d %s\n", __LINE__, #expr); return 1; } } while (0)

static QString hash(const QByteArray& data) {
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Md5).toHex());
}

static SophonAsset asset(const QString& path, const QList<QByteArray>& blocks) {
    QByteArray bytes;
    SophonAsset a;
    a.path = path;
    for (const auto& b : blocks) {
        a.chunks.append({hash(b), hash(b), {}, bytes.size(), b.size(), b.size()});
        bytes += b;
    }
    a.size = bytes.size();
    a.md5 = hash(bytes);
    return a;
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    CHECK(dir.isValid());
    qputenv("QUAYBOLT_DATA_HOME", dir.filePath("data").toUtf8());
    qunsetenv("QUAYBOLT_DOWNLOAD_LIMIT_MB");
    const QString root = dir.filePath("game");
    CHECK(QDir().mkpath(root));
    auto write = [&](const QString& path, const QByteArray& bytes) {
        QFile f(root + "/" + path);
        return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
    };
    auto read = [&](const QString& path) {
        QFile f(root + "/" + path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    };
    auto run = [&](const QVector<SophonAsset>& assets, bool dry = false) {
        GameDownloader worker("hsr", Region::Global, root, {}, 4, true, dry);
        DownloadReport report;
        QObject::connect(&worker, &GameDownloader::finished, [&](DownloadReport r) { report = r; });
        worker.runWithManifest(assets, QUrl::fromLocalFile(dir.filePath("absent")).toString(), "test");
        if (!report.ok) fprintf(stderr, "%s\n", qPrintable(report.error));
        return report;
    };
    auto huge = asset("huge", {"x"});
    huge.size = huge.chunks[0].sizeDecompressed = qint64(1) << 60;
    auto space = run({huge});
    CHECK(!space.ok && space.error.contains("空间不足") && !QFile::exists(root + "/huge"));
    CHECK(write("a", "abcd") && write("b", "efghi") && write("modified", "ok") && write("local", "user"));
    CHECK(run({asset("a", {"ab", "cd"}), asset("b", {"efg", "hi"}), asset("modified", {"ok"})}).ok);
    CHECK(write("modified", "no"));
    const QVector<SophonAsset> update{asset("a", {"cd", "ab"}), asset("new", {"hi", "efg"})};
    auto plan = run(update, true);
    CHECK(plan.ok && plan.bytesPlanned == 0 && plan.obsolete == QStringList{"b"});
    CHECK(plan.spaceNeeded >= 9 && read("b") == "efghi");
    auto result = run(update);
    CHECK(result.ok && !result.bytesDownloaded && result.bytesReused == 9);
    CHECK(read("a") == "cdab" && read("new") == "hiefg" && !QFile::exists(root + "/b"));
    CHECK(read("modified") == "no" && read("local") == "user");
    CHECK(write("a", "abcd"));
    CHECK(run(update).ok && read("a") == "cdab");

    // 复核第二个文件时失败，已替换的第一个文件也必须恢复。
    CHECK(write(".quaybolt-a.part", "v2") && write(".quaybolt-new.part", "xx"));
    const QVector<UpdateEntry> changes{{"a", ".quaybolt-a.part", hash("v2"), 2},
                                       {"new", ".quaybolt-new.part", hash("v3"), 2}};
    std::atomic_bool cancel{false};
    QString error;
    CHECK(!publishUpdate(root, changes, cancel, error, [](int, int) {}));
    CHECK(read("a") == "cdab" && read("new") == "hiefg" && read(".quaybolt-a.part") == "v2");
    CHECK(write(".quaybolt-new.part", "v3"));
    auto protectedChanges = changes;
    protectedChanges.append({"modified", {}, hash("ok"), 2});
    CHECK(!publishUpdate(root, protectedChanges, cancel, error, [](int, int) {}));
    CHECK(read("modified") == "no" && read("a") == "cdab" && read("new") == "hiefg");
    CHECK(!publishUpdate(root, changes, cancel, error, [&](int, int) { cancel = true; }));
    CHECK(read("a") == "cdab" && read("new") == "hiefg");
    cancel = false;
    // 使用独立子进程模拟发布中断，绕过所有析构和正常退出路径。
    auto child = ::fork();
    CHECK(child >= 0);
    if (!child) {
        QVector<UpdateEntry> interrupted{{"local", {}, hash("user"), 4},
                                         {"extra", ".quaybolt-new.part", hash("v3"), 2}, changes[0]};
        publishUpdate(root, interrupted, cancel, error, [](int n, int total) {
            if (n == total) ::_exit(42);
        });
        ::_exit(3);
    }
    int status;
    CHECK(::waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 42);
    CHECK(read("a") == "v2" && read("extra") == "v3" && !QFile::exists(root + "/local"));
    GameDirectoryLock lock;
    CHECK(!lock.acquire(root, GameDirectoryLock::Mode::Read, &error) && read("a") == "v2");
    CHECK(lock.acquire(root, GameDirectoryLock::Mode::Exclusive, &error));
    CHECK(read("a") == "cdab" && read("new") == "hiefg");
    CHECK(read("local") == "user" && !QFile::exists(root + "/extra"));
    CHECK(publishUpdate(root, changes, cancel, error, [](int, int) {}));
    CHECK(read("a") == "v2" && read("new") == "v3");
    lock.release();

    // 两线程共享限速，暂停时不放行字节，取消可唤醒。
    TransferControl control;
    control.setLimit(32768);
    control.setPaused(true);
    std::jthread first([&] { control.receive(8192, cancel); });
    std::jthread second([&] { control.receive(8192, cancel); });
    std::this_thread::sleep_for(100ms);
    CHECK(control.received() == 0);
    const auto start = std::chrono::steady_clock::now();
    control.setPaused(false);
    first.join();
    second.join();
    CHECK(control.received() == 16384 && std::chrono::steady_clock::now() - start >= 450ms);
    control.setPaused(true);
    std::jthread blocked([&] { control.receive(1, cancel); });
    cancel = true;
    blocked.join();
    CHECK(control.received() == 16384);

    // 本地 HTTP 首次断流，第二次返回 503，重试成功后流量也应计入首次收到的字节。
    QTcpServer server;
    CHECK(server.listen(QHostAddress::LocalHost));
    const auto url = QString("http://127.0.0.1:%1").arg(server.serverPort());
    GameDownloader worker("hsr", Region::Global, root, {ProxyMode::Direct, {}}, 1, true, false);
    DownloadReport net;
    QObject::connect(&worker, &GameDownloader::finished, [&](DownloadReport r) { net = r; });
    std::jthread request([&] { worker.runWithManifest({asset("online", {"yes"})}, url); });
    for (int i = 0; i < 3; ++i) {
        CHECK(server.waitForNewConnection(5000));
        auto* socket = server.nextPendingConnection();
        CHECK(socket && (socket->bytesAvailable() || socket->waitForReadyRead(2000)));
        socket->readAll();
        socket->write(i == 0 ? "HTTP/1.1 200 OK\r\nContent-Length: 3\r\nConnection: close\r\n\r\ny"
                        : i == 2 ? "HTTP/1.1 200 OK\r\nContent-Length: 3\r\nConnection: close\r\n\r\nyes"
                        : "HTTP/1.1 503 Busy\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        socket->disconnectFromHost();
        if (socket->state() != QAbstractSocket::UnconnectedState) socket->waitForDisconnected(1000);
    }
    request.join();
    CHECK(net.ok && net.bytesDownloaded == 4 && net.bytesPlanned == 3 && read("online") == "yes");
    return 0;
}
