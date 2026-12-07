#include "game/ui/SpriteGuideLayout.h"

#include "engine/graphics/2d/SpriteLayoutVideo.h"
#include "engine/graphics/2d/SpriteLayoutFactory.h"

#include <algorithm>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {
enum class LayerRole {
    Common,
    KeyboardLabel,
    GamepadLabel,
    KeyboardGlyph,
    GamepadGlyph,
    Completion,
};

LayerRole GetLayerRole(std::string_view name) {
    // エディターで指定したレイヤー名を表示条件へ対応させる。背景などの任意名は常時表示する。
    if (name == "label_keyboard") return LayerRole::KeyboardLabel;
    if (name == "label_gamepad") return LayerRole::GamepadLabel;
    if (name == "glyph_keyboard") return LayerRole::KeyboardGlyph;
    if (name == "glyph_gamepad") return LayerRole::GamepadGlyph;
    if (name == "completion_check") return LayerRole::Completion;
    return LayerRole::Common;
}
}

// 1枚の案内を組み立てた結果。表示中のSpriteと動画・達成表示の状態を同じ寿命で保持する。
struct SpriteGuideLayout::Layout {
    // 配置順の1段。親子接続が済んだ後も、入力機器の切替に使う表示区分を保持する。
    struct Layer {
        std::unique_ptr<engine::Sprite> sprite;
        std::string parentName;
        LayerRole role = LayerRole::Common;
    };

    std::vector<Layer> layers; // JSONの順序で描画。チェックだけは最後に重ねる。
    // layers内の要素を借用し、動画だけ別の描画入口へ渡す。
    engine::Sprite* videoSprite = nullptr;
    // 最前面へ重ねる達成マーク。layout解放時にはlayersと一緒に参照を失う。
    engine::Sprite* check = nullptr;
    std::filesystem::path videoPath;
    bool gamepadMode = false;
    bool completed = false;
};

SpriteGuideLayout::SpriteGuideLayout() = default;
SpriteGuideLayout::~SpriteGuideLayout() = default;

bool SpriteGuideLayout::Show(engine::SpriteCommon* common, std::string_view layoutPath, bool gamepadMode) {
    auto next = Load(common, layoutPath);
    // 開けなかった場合は、途中まで組み立てた案内を公開しない。
    if (!next) {
        return false;
    }

    // 新しい案内が成立した時点で、旧フレームと全Spriteを一緒に閉じる。
    Close();
    next->gamepadMode = gamepadMode;
    layout_ = std::move(next);
    return true;
}

void SpriteGuideLayout::ShowCompletion() {
    SetCompletionShown(true);
}

void SpriteGuideLayout::SetCompletionShown(bool completed) {
    // 案内が開いている場合だけ完了表示へ切り替える。
    if (layout_) {
        layout_->completed = completed;
    }
}

// 動画の要求を無効にしてから、フレームの反映先を含む全Spriteを破棄する。
void SpriteGuideLayout::Close() {
    SuspendVideo();
    layout_.reset();
}

void SpriteGuideLayout::SuspendVideo() {
    // デコードを要求した場合だけ再生を止める。レイアウトと達成状態は残す。
    if (videoRequested_) {
        videoPlayer_->Close();
        videoRequested_ = false;
    }
}

void SpriteGuideLayout::Update(float deltaTime, bool gamepadMode) {
    // 案内が閉じている間は入力機器や映像を更新しない。
    if (!layout_) {
        return;
    }

    auto& layout = *layout_;
    layout.gamepadMode = gamepadMode;

    // この案内に動画が無ければ、共通の再生器を起動しない。
    if (layout.videoPath.empty()) {
        return;
    }

    // 新しい案内や一時非表示からの復帰時にだけ、同じワーカーへ開く要求を渡す。
    if (!videoRequested_) {
        // 動画のないレイアウトだけを使う場合はデコーダーを作らない。
        if (!videoPlayer_) {
            videoPlayer_ = std::make_unique<VideoSpritePlayer>();
        }
        videoPlayer_->RequestOpen(layout.videoPath);
        videoRequested_ = true;
    }
    // 達成後は再生時刻を進めず、まだ準備中の場合も最初のフレームは受け取る。
    videoPlayer_->Update(layout.completed ? 0.0f : deltaTime);
}

void SpriteGuideLayout::Draw() {
    // 開かれていない案内は描画コマンドを発行しない。
    if (!layout_) {
        return;
    }

    auto& layout = *layout_;
    for (const auto& layer : layout.layers) {
        auto& sprite = *layer.sprite;
        // チェックは入力案内や動画より前面に重ねるため、最後に描く。
        if (layer.role == LayerRole::Completion) {
            continue;
        }

        // 動画の取得と描画はエンジンに任せ、未再生の枠は表示しない。
        if (&sprite == layout.videoSprite) {
            // 表示を許可された案内だけが、その時点の映像を描く。
            if (videoRequested_) {
                videoPlayer_->DrawFrame(sprite);
            }
            continue;
        }

        const bool keyboardLayer = layer.role == LayerRole::KeyboardLabel || layer.role == LayerRole::KeyboardGlyph;
        const bool gamepadLayer = layer.role == LayerRole::GamepadLabel || layer.role == LayerRole::GamepadGlyph;
        // 使用中と異なる入力機器の案内を重ねない。
        if ((keyboardLayer && layout.gamepadMode) || (gamepadLayer && !layout.gamepadMode)) {
            continue;
        }
        sprite.Update();
        sprite.Draw();
    }

    // 達成した案内だけに、エディターで指定した位置とサイズでチェックを描く。
    if (layout.completed && layout.check) {
        layout.check->Update();
        layout.check->Draw();
    }
}

bool SpriteGuideLayout::HasCompletionLayer() const {
    return layout_ && layout_->check;
}

std::unique_ptr<SpriteGuideLayout::Layout> SpriteGuideLayout::Load(
    engine::SpriteCommon* common, std::string_view layoutPath) {
    // 描画基盤と相対パスが揃う場合にだけ設定ファイルを探す。
    if (!common || layoutPath.empty()) {
        return {};
    }

    try {
        namespace fs = std::filesystem;
        const fs::path input(std::u8string(layoutPath.begin(), layoutPath.end()));
        const auto root = fs::canonical("Resources/json/sprite");
        const auto path = fs::weakly_canonical(input);
        const auto relative = path.lexically_relative(root);
        // Spriteレイアウト用フォルダー内のJSONだけを読み、他のファイルを誤って開かない。
        if (input.has_root_path() || relative.empty() || relative.is_absolute() ||
            *relative.begin() == L".." || path.extension() != L".json") {
            return {};
        }

        using nlohmann::json;
        std::ifstream file(path);
        json data;
        // 全レイヤーの定義を読めるファイルだけを表示候補にする。
        if (!(file >> data) || !data.is_object() || !data.contains("sprites") ||
            !data["sprites"].is_array() || data["sprites"].empty()) {
            return {};
        }

        auto layout = std::make_unique<Layout>();
        const auto scale = spriteLayoutScaler::Make(data);
        std::unordered_map<std::string, engine::Sprite*> byName;

        // 先にすべてのSpriteを生成し、JSONに保存した配置・角度・切り抜きを取り込む。
        for (const auto& row : data["sprites"]) {
            const auto name = spriteLayoutScaler::ReadString(row, "name", "");
            // 親子を名前で結ぶため、名前無しや重複を含む文書は採用しない。
            if (name.empty() || byName.contains(name)) {
                return {};
            }
            auto sprite = spriteLayoutFactory::Create(common, row, scale, "sprite");
            sprite->SetRotation(spriteLayoutScaler::ReadFloat(row, "rotation", 0.0f));
            sprite->SetVisible(spriteLayoutScaler::ReadBool(row, "visible", true));
            const auto crop = row.find("textureCrop");
            // エディターの切り抜き範囲は、値が4個揃った時だけ使う。
            if (crop != row.end() && crop->is_array() && crop->size() == 4 &&
                std::all_of(crop->begin(), crop->end(), [](const auto& value) { return value.is_number(); })) {
                sprite->SetTextureRect({(*crop)[0].get<float>(), (*crop)[1].get<float>()},
                                       {(*crop)[2].get<float>(), (*crop)[3].get<float>()});
            }

            const auto video = spriteLayoutScaler::ReadString(row, "video", "");
            // 1案内につき映像は1枚。指定の動画が読めない場合は画像だけを表示する。
            if (!video.empty() && !layout->videoSprite) {
                layout->videoPath = spriteLayoutVideo::Resolve(video);
                layout->videoSprite = sprite.get();

                // 異なる画面比率でも、JSONの枠に収めつつ映像自体の縦横比を保つ。
                const auto size = sprite->GetSize();
                const auto fit = (std::min)(size.x / VideoSpritePlayer::kWidth, size.y / VideoSpritePlayer::kHeight);
                sprite->SetSize({VideoSpritePlayer::kWidth * fit, VideoSpritePlayer::kHeight * fit});
            }
            const LayerRole role = GetLayerRole(name);
            // 特殊レイヤーを控え、達成や入力機器の切替時に名前を検索せず参照する。
            if (role == LayerRole::Completion) layout->check = sprite.get();

            byName.emplace(name, sprite.get());
            layout->layers.push_back({std::move(sprite), spriteLayoutScaler::ReadString(row, "parentName", ""), role});
        }

        // 全部品が揃ってから親を結び、JSON上での出現順に依存させない。
        for (const auto& layer : layout->layers) {
            // 親名が空の場合はルートとして扱う。
            if (layer.parentName.empty()) {
                continue;
            }
            const auto parent = byName.find(layer.parentName);
            // 同じ案内に参照先が無ければ、親子関係を解決できないため表示しない。
            if (parent == byName.end()) {
                return {};
            }
            layer.sprite->SetParent(parent->second, false);
            // 循環などで親付けを拒否された場合も、不完全なレイアウトを公開しない。
            if (layer.sprite->GetParent() != parent->second) {
                return {};
            }
        }
        return layout;
    } catch (const std::exception&) {
        // 読み込み途中のデータは捨て、Showの呼び出し元に失敗を返す。
        return {};
    }
}
