#include "GameBackdrop.h"
#include "Paths.h"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QThread>
#include <webp/encode.h>

using namespace quaybolt;

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QTemporaryDir root;
    if (!root.isValid()) return 1;
    qputenv("XDG_CACHE_HOME", root.path().toUtf8());
    const QByteArray url = "https://fastcdn.hoyoverse.com/scene.webp";
    const QByteArray data = R"({"retcode":0,"data":{"games":[{"id":"a","display":{"background":{"url":")"
                            + url + R"("}}}]}})";
    if (GameBackdrop::imageUrl(data, "a") != url || !GameBackdrop::imageUrl(data, "b").isEmpty() ||
        !GameBackdrop::imageUrl(QByteArray(data).replace("https:", "http:"), "a").isEmpty() ||
        !GameBackdrop::imageUrl(QByteArray(data).replace(".com/", ".com.invalid/"), "a").isEmpty()) return 2;
    const auto dir = paths::cacheDir() + "/backgrounds/hsr/";
    if (!QDir().mkpath(dir)) return 3;
    auto cache = [&](Region region, const QByteArray& image) {
        QFile file(dir + regionId(region) + ".scene.cache");
        return file.open(QIODevice::WriteOnly) && file.write(url + '\n' + image) == url.size()+1+image.size();
    };
    const uint8_t red[] = {255,0,0};
    uint8_t* encoded = nullptr;
    auto size = WebPEncodeLosslessRGB(red, 1, 1, 3, &encoded);
    if (!size) return 4;
    QByteArray bytes(reinterpret_cast<char*>(encoded), size);
    WebPFree(encoded);
    if (!cache(Region::Global, bytes) || !cache(Region::China, "damaged")) return 5;

    GameBackdrop view(nullptr);
    view.show();
    app.processEvents();
    auto pixel = [&] { return view.viewport()->grab().toImage().pixelColor(8,8); };
    const auto initial = pixel();
    view.loadAtStartup("en", {});
    auto select = [&](Region region) { view.select("hsr", region); };
    select(Region::China);
    select(Region::Global);
    QElapsedTimer timer;
    timer.start();
    while (pixel() == initial && timer.elapsed() < 2000) {
        app.processEvents();
        QThread::msleep(5);
    }
    if (pixel().red() <= pixel().blue() + 80) return 6;
    select(Region::Global);
    select(Region::China);
    timer.restart();
    while (timer.elapsed() < 100) {
        app.processEvents();
        QThread::msleep(5);
    }
    if (pixel() != initial) return 7;
    return 0;
}
