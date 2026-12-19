#include "Language.h"
#include "VoicePacks.h"

#include "GameDirectoryLock.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>

#include <iterator>

namespace quaybolt {

namespace {

struct VoiceName {
    const char* directoryName;
    const char* id;
    const char* name;
};

// 两款游戏的语音包目录名不同，但都落在同一层「语言目录」下。
const VoiceName kGenshinVoices[] = {
    {"Chinese", "zh-cn", QT_TRANSLATE_NOOP("Text", "中文")},
    {"English(US)", "en-us", QT_TRANSLATE_NOOP("Text", "英语")},
    {"Japanese", "ja-jp", QT_TRANSLATE_NOOP("Text", "日语")},
    {"Korean", "ko-kr", QT_TRANSLATE_NOOP("Text", "韩语")},
};

const VoiceName kStarRailVoices[] = {
    {"Chinese(PRC)", "zh-cn", QT_TRANSLATE_NOOP("Text", "中文")},
    {"English(US)", "en-us", QT_TRANSLATE_NOOP("Text", "英语")},
    {"Japanese", "ja-jp", QT_TRANSLATE_NOOP("Text", "日语")},
    {"Korean", "ko-kr", QT_TRANSLATE_NOOP("Text", "韩语")},
};

}  // namespace

QString initialVoiceForInstall(const GameDescriptor& game, Region region, const QString& root, const QString& id) {
    // 在取得目录锁并完成恢复后判断，修复或更新不能重新装回用户删掉的语言。
    if (!game.voices.contains(id) || QFileInfo::exists(root + "/" + game.executableFor(region)) ||
        QFileInfo::exists(root + "/pkg_version") || QFileInfo::exists(root + "/.version")) return {};
    return id;
}

QString voiceName(const QString& id) {
    for (const auto& voice : kGenshinVoices)
        if (voice.id == id) return Text::tr(voice.name);
    return id;
}

QVector<VoicePack> detectVoicePacks(const GameDescriptor& game, Region region, const QString& installDir) {
    QVector<VoicePack> packs;
    const QString baseDir = QDir(installDir).canonicalPath();
    if (installDir.isEmpty() || baseDir.isEmpty()) return packs;

    QStringList roots;
    if (game.id == "genshin") {
        const QString base = baseDir + (region == Region::China ? "/YuanShen_Data" : "/GenshinImpact_Data");
        roots << base + "/StreamingAssets/AudioAssets" << base + "/Persistent/AudioAssets";
    } else {
        // DecodedBanks 下会自动出现空缓存目录，实际下载的语音包在语言目录中。
        const QString base = baseDir + "/StarRail_Data/";
        roots << base + "Persistent/Audio/AudioPackage/Windows"
              << base + "StreamingAssets/Audio/AudioPackage/Windows";
    }

    const VoiceName* table = game.id == "genshin" ? kGenshinVoices : kStarRailVoices;
    const int count = game.id == "genshin" ? static_cast<int>(std::size(kGenshinVoices))
                                           : static_cast<int>(std::size(kStarRailVoices));
    for (int i = 0; i < count; ++i) {
        VoicePack pack;
        pack.id = table[i].id;
        pack.name = voiceName(pack.id);
        auto add = [&](const QFileInfo& file) {
            pack.files << QDir(baseDir).relativeFilePath(file.absoluteFilePath());
            pack.bytes += file.size();
        };
        for (const auto& root : roots) {
            const QDir dir(root + "/" + table[i].directoryName);
            if (dir.canonicalPath() != dir.absolutePath()) continue;
            const auto files = dir.entryInfoList({"*.pck", "*.hash"}, QDir::Files | QDir::NoSymLinks, QDir::Name);
            for (const auto& file : files) {
                if (!file.isFile()) continue;
                if (pack.directory.isEmpty()) pack.directory = dir.path();
                add(file);
            }
        }
        if (pack.files.isEmpty()) continue;
        if (game.id == "genshin") {
            const QFileInfo meta(baseDir + "/Audio_" + table[i].directoryName + "_pkg_version");
            if (meta.isFile() && !meta.isSymLink()) add(meta);
        }
        packs.push_back(pack);
    }
    return packs;
}

void VoiceRemoval::run() {
    GameDirectoryLock lock;
    QString error;
    const auto* game = findGame(gameId_);
    if (root_.isEmpty() || !game || !QFileInfo(root_ + "/" + game->executableFor(region_)).isFile())
        return emit finished(false, Text::tr("请先检查游戏安装路径"));
    if (!lock.acquire(root_, GameDirectoryLock::Mode::Exclusive, &error)) return emit finished(false, error);
    const auto packs = detectVoicePacks(*game, region_, root_);
    VoicePack current;
    for (const auto& pack : packs)
        if (pack.id == pack_.id) current = pack;
    if (current.files.isEmpty() || current.files != pack_.files || current.bytes != pack_.bytes ||
        current.directory != pack_.directory)
        return emit finished(false, Text::tr("语音文件已变化，请重新确认"));

    QVector<UpdateEntry> entries;
    for (const auto& path : current.files) {
        QFile file(root_ + "/" + path);
        QCryptographicHash hash(QCryptographicHash::Md5);
        if (!file.open(QIODevice::ReadOnly)) return emit finished(false, Text::tr("无法读取 ") + path);
        while (!file.atEnd()) {
            if (cancel_.load()) return emit finished(false, Text::tr("已取消删除"));
            const auto block = file.read(1048576);
            if (block.isEmpty()) return emit finished(false, Text::tr("读取失败 ") + path);
            hash.addData(block);
        }
        entries.append({path, {}, hash.result().toHex(), file.size()});
        emit progress(50 * entries.size() / current.files.size());
    }
    bool recoveryFailed = false;
    const bool ok = publishUpdate(root_, entries, cancel_, error, [this](int done, int total) {
        emit progress(50 + 50 * done / total);
    }, &recoveryFailed);
    if (!ok && cancel_.load() && !recoveryFailed) error = Text::tr("已取消删除");
    emit finished(ok, ok ? Text::tr("已删除") + current.name + Text::tr("语音包 ") + error : error);
}

QString voicePackSummary(const QVector<VoicePack>& packs) {
    if (packs.isEmpty()) return Text::tr("未检测到");
    QStringList names;
    for (const auto& pack : packs) names << pack.name;
    return names.join("、");
}

}  // namespace quaybolt
