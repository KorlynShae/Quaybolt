#include "Language.h"
#include "LibraryPage.h"

#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include "Scenery.h"

namespace quaybolt {

namespace {
constexpr int posterWidth = 162;
constexpr int posterHeight = posterWidth * 4 / 3;
constexpr int cardWidth = posterWidth + 12;
constexpr int gap = 10;

// 普通按钮按按钮文字计算高度，这里的尺寸由封面和游戏名决定。
class GameCard final : public QPushButton {
public:
    using QPushButton::QPushButton;
    QSize sizeHint() const override {
        return layout() ? QSize(cardWidth, layout()->totalHeightForWidth(cardWidth)) : QPushButton::sizeHint();
    }
};
}


LibraryPage::LibraryPage(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(32, 20, 32, 20);
    layout->setSizeConstraint(QLayout::SetMinimumSize);
    layout->setSpacing(16);
    auto* row = new QHBoxLayout;
    auto* title = new QLabel(Text::tr("我的游戏"), this);
    title->setObjectName("heading");
    count_ = new QLabel(this);
    count_->setObjectName("count");
    row->setSpacing(14);
    row->addWidget(title);
    row->addWidget(count_);
    row->addStretch();
    layout->addLayout(row);

    cardsContainer_ = new QWidget(this);
    cardsContainer_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    cardsContainer_->setMinimumWidth(cardWidth);
    cardsLayout_ = new QGridLayout(cardsContainer_);
    cardsLayout_->setSizeConstraint(QLayout::SetNoConstraint);
    cardsLayout_->setContentsMargins(0, 0, 0, 0);
    cardsLayout_->setSpacing(gap);
    cardsLayout_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    layout->addWidget(cardsContainer_);
    layout->addStretch();
}

void LibraryPage::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    arrangeCards();
}

void LibraryPage::arrangeCards() {
    const int available = width() - layout()->contentsMargins().left() - layout()->contentsMargins().right();
    const int columns = std::min(int(cards_.size()), std::max(1, (available + gap) / (cardWidth + gap)));
    if (columns == columns_) return;
    while (auto* item = cardsLayout_->takeAt(0)) delete item;
    columns_ = columns;
    for (int i = 0; i < cards_.size(); ++i)
        cardsLayout_->addWidget(cards_[i], i / columns_, i % columns_);
    cardsContainer_->updateGeometry();
}

void LibraryPage::setArtwork(const QString& id, const QImage& image) {
    artwork_.insert(id, image);
    if (auto* poster = posters_.value(id)) poster->setImage(image);
}

void LibraryPage::refresh(const Settings& settings) {
    // 重建卡片，数量很小，不需要复杂的增量更新。
    while (QLayoutItem* item = cardsLayout_->takeAt(0)) {
        if (QWidget* widget = item->widget()) {
            // 旧卡片立即隐藏，避免与新卡片在事件循环处理 deleteLater 前重叠。
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }

    posters_.clear();
    cards_.clear();
    columns_ = 0;
    int installed = 0;
    for (const auto& game : games()) {
        const GameConfig* config = settings.findGameConfig(game.id);
        const Region selected = config ? config->region : Region::China;
        QStringList details;
        bool anyInstalled = false;
        auto* card = new GameCard(cardsContainer_);
        card->setObjectName("gameCard");
        card->setFixedWidth(cardWidth);
        card->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        card->setCursor(Qt::PointingHandCursor);
        card->setAccessibleName(Text::tr("打开") + game.displayName);
        connect(card, &QPushButton::clicked, this, [this, id = game.id] { emit gameActivated(id); });

        auto* tile = new QVBoxLayout(card);
        tile->setContentsMargins(6, 6, 6, 8);
        tile->setSpacing(8);
        auto* poster = new Scenery(card);
        poster->setFixedSize(posterWidth, posterHeight);
        poster->setGame(game.id);
        const auto id = officialGameId(game.id, selected);
        posters_.insert(id, poster);
        if (artwork_.contains(id)) poster->setImage(artwork_.value(id));
        poster->setAttribute(Qt::WA_TransparentForMouseEvents);
        tile->addWidget(poster);

        auto* overlay = new QVBoxLayout(poster);
        overlay->setContentsMargins(8, 8, 8, 8);
        overlay->addStretch();
        overlay->setSpacing(3);
        for (Region region : {Region::China, Region::Global}) {
            const auto dir = settings.regionConfig(game, region).installDir;
            const QFileInfo executable(dir + "/" + game.executableFor(region));
            const bool present = !dir.isEmpty() && executable.isFile() && executable.size() > 0;
            const bool partial = !dir.isEmpty() && (executable.exists() || QFileInfo(dir + "/pkg_version").isFile());
            const QString state = present ? Text::tr("已安装") : partial ? Text::tr("安装不完整") : Text::tr("未安装");
            const auto label = regionDisplayName(region);
            const bool current = region == selected;
            // 每个区服独占一行，按单行文本计算宽度，避免左对齐时折行被裁切。
            auto* badge = new QLabel(label + " · " + state, poster);
            badge->setObjectName("coverState");
            badge->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
            badge->setProperty("selected", current);
            badge->setProperty("region", regionId(region));
            // Fit wider translations and fallback fonts without clipping the status.
            badge->ensurePolished();
            QFont font = badge->font();
            const int available = posterWidth - 16 - 14; // overlay margins and badge padding
            while (font.pixelSize() > 9 && QFontMetrics(font).size(Qt::TextSingleLine, badge->text()).width() > available)
                font.setPixelSize(font.pixelSize() - 1);
            if (font.pixelSize() < badge->font().pixelSize())
                badge->setStyleSheet(QString("font-size: %1px").arg(font.pixelSize()));
            overlay->addWidget(badge, 0, Qt::AlignLeft);
            details << label + (current ? Text::tr("（当前）") : "") + " · " + state + "  " + dir;
            anyInstalled |= present;
        }
        if (anyInstalled) ++installed;
        card->setToolTip(details.join('\n'));
        card->setAccessibleDescription(card->toolTip());

        auto* name = new QLabel(game.displayName, card);
        name->setObjectName("libraryTitle");
        name->setAttribute(Qt::WA_TransparentForMouseEvents);
        name->setAlignment(Qt::AlignCenter);
        name->setWordWrap(true);
        tile->addWidget(name);

        cards_.append(card);
    }
    arrangeCards();
    count_->setText(Text::tr("已安装 %1 / %2 款").arg(installed).arg(games().size()));
}

}  // namespace quaybolt
