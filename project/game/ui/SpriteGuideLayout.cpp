#include "game/ui/SpriteGuideLayout.h"

#include "engine/graphics/2d/SpriteLayoutVideo.h"
#include "engine/graphics/2d/SpriteLayoutFactory.h"
#include "engine/graphics/3d/camera/Camera.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {
enum class LayerRole {
    kCommon,
    kKeyboardLabel,
    kGamepadLabel,
    kKeyboardGlyph,
    kGamepadGlyph,
    kCompletion,
};

LayerRole GetLayerRole(std::string_view name) {
    // エディターで指定したレイヤー名を表示条件へ対応させる。背景などの任意名は常時表示する。
    if (name == "label_keyboard") return LayerRole::kKeyboardLabel;
    if (name == "label_gamepad") return LayerRole::kGamepadLabel;
    if (name == "glyph_keyboard") return LayerRole::kKeyboardGlyph;
    if (name == "glyph_gamepad") return LayerRole::kGamepadGlyph;
    if (name == "completion_check") return LayerRole::kCompletion;
    return LayerRole::kCommon;
}
}

// 1枚の案内を組み立てた結果。表示中のSpriteと動画・達成表示の状態を同じ寿命で保持する。
struct SpriteGuideLayout::Layout {
    // 配置順の1段。親子接続が済んだ後も、入力機器の切替に使う表示区分を保持する。
    struct Layer {
        std::unique_ptr<engine::Sprite> sprite;
        std::string parentName;
        LayerRole role = LayerRole::kCommon;
        engine::Vector2 position; // 親基準の通常描画座標。単位はロード時の画面ピクセル。
        engine::Vector2 size; // 通常描画の画像サイズ。ワールド投影の描画後に戻す。
    };

    std::vector<Layer> layers; // JSONの順序で描画。チェックだけは最後に重ねる。
    engine::spriteLayoutScaler::LayoutScale layoutScale; // 設計キャンバスとロード時の画面倍率。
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
            videoPlayer_ = std::make_unique<engine::VideoSpritePlayer>();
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
        if (layer.role == LayerRole::kCompletion) {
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

        const bool keyboardLayer = layer.role == LayerRole::kKeyboardLabel || layer.role == LayerRole::kKeyboardGlyph;
        const bool gamepadLayer = layer.role == LayerRole::kGamepadLabel || layer.role == LayerRole::kGamepadGlyph;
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

// ワールド座標にキャンバスの下辺中央を合わせ、Spriteは保存時の比率で描画する。
void SpriteGuideLayout::DrawAtWorldPosition(engine::Camera* camera, const engine::Vector3& anchor, float widthRatio) {
    // レイアウトや画面寸法が揃っていない間は、追従位置を決められない。
    const float width = static_cast<float>(engine::WinApp::GetClientWidth());
    const float height = static_cast<float>(engine::WinApp::GetClientHeight());
    if (!layout_ || !camera || width < 1.0f || height < 1.0f || !std::isfinite(widthRatio) || widthRatio <= 0.0f) {
        return;
    }

    // 透視除算の前にカメラの背後を除き、投影点が画面外ならガイドを出さない。
    const auto view = engine::Math::Transform(anchor, camera->GetViewMatrix());
    if (!std::isfinite(view.z) || view.z <= 0.001f) {
        return;
    }
    const auto ndc = engine::Math::Transform(anchor, camera->GetViewProjectionMatrix());
    if (!std::isfinite(ndc.x) || !std::isfinite(ndc.y) || !std::isfinite(ndc.z) ||
        std::abs(ndc.x) > 1.0f || std::abs(ndc.y) > 1.0f || ndc.z < 0.0f || ndc.z > 1.0f) {
        return;
    }

    // キャンバスが画面内に収まる範囲で幅を決め、元の縦横比は保つ。
    const auto& layoutScale = layout_->layoutScale;
    const auto& design = layoutScale.designResolution;
    const float scale = (std::min)(width * (std::min)(widthRatio, 1.0f) / design.x, height / design.y);
    const float left = ((ndc.x + 1.0f) * width - design.x * scale) * 0.5f;
    const float top = (1.0f - ndc.y) * height * 0.5f - design.y * scale;
    const engine::Vector2 origin{std::clamp(left, 0.0f, (std::max)(0.0f, width - design.x * scale)),
                                 std::clamp(top, 0.0f, (std::max)(0.0f, height - design.y * scale))};

    // 通常表示用の倍率を戻した上で、ワールド表示の等倍変換を各Spriteへ掛ける。
    const engine::Vector2 loadedRatio = layoutScale.enabled ? layoutScale.ratio : engine::Vector2{1.0f, 1.0f};
    if (loadedRatio.x <= 0.0f || loadedRatio.y <= 0.0f) {
        return;
    }
    const engine::Vector2 factor{scale / loadedRatio.x, scale / loadedRatio.y};
    for (const auto& layer : layout_->layers) {
        const auto base = layer.parentName.empty() ? origin : engine::Vector2{0.0f, 0.0f};
        layer.sprite->SetPosition({base.x + layer.position.x * factor.x, base.y + layer.position.y * factor.y});
        layer.sprite->SetSize({layer.size.x * factor.x, layer.size.y * factor.y});
    }

    // 操作機器の表示切り替えは通常描画と共通にし、描画後はレイアウトの座標を戻す。
    Draw();
    for (const auto& layer : layout_->layers) {
        layer.sprite->SetPosition(layer.position);
        layer.sprite->SetSize(layer.size);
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
        layout->layoutScale = engine::spriteLayoutScaler::Make(data);
        std::unordered_map<std::string, engine::Sprite*> byName;

        // 先にすべてのSpriteを生成し、JSONに保存した配置・角度・切り抜きを取り込む。
        for (const auto& row : data["sprites"]) {
            const auto name = engine::spriteLayoutScaler::ReadString(row, "name", "");
            // 親子を名前で結ぶため、名前無しや重複を含む文書は採用しない。
            if (name.empty() || byName.contains(name)) {
                return {};
            }
            auto sprite = engine::spriteLayoutFactory::Create(common, row, layout->layoutScale, "sprite");
            sprite->SetRotation(engine::spriteLayoutScaler::ReadFloat(row, "rotation", 0.0f));
            sprite->SetVisible(engine::spriteLayoutScaler::ReadBool(row, "visible", true));
            const auto crop = row.find("textureCrop");
            // エディターの切り抜き範囲は、値が4個揃った時だけ使う。
            if (crop != row.end() && crop->is_array() && crop->size() == 4 &&
                std::all_of(crop->begin(), crop->end(), [](const auto& value) { return value.is_number(); })) {
                sprite->SetTextureRect({(*crop)[0].get<float>(), (*crop)[1].get<float>()},
                                       {(*crop)[2].get<float>(), (*crop)[3].get<float>()});
            }

            const auto video = engine::spriteLayoutScaler::ReadString(row, "video", "");
            // 1案内につき映像は1枚。指定の動画が読めない場合は画像だけを表示する。
            if (!video.empty() && !layout->videoSprite) {
                layout->videoPath = engine::spriteLayoutVideo::Resolve(video);
                layout->videoSprite = sprite.get();

                // 異なる画面比率でも、JSONの枠に収めつつ映像自体の縦横比を保つ。
                const auto size = sprite->GetSize();
                const auto fit = (std::min)(size.x / engine::VideoSpritePlayer::kWidth, size.y / engine::VideoSpritePlayer::kHeight);
                sprite->SetSize({engine::VideoSpritePlayer::kWidth * fit, engine::VideoSpritePlayer::kHeight * fit});
            }
            const LayerRole role = GetLayerRole(name);
            // 特殊レイヤーを控え、達成や入力機器の切替時に名前を検索せず参照する。
            if (role == LayerRole::kCompletion) layout->check = sprite.get();

            byName.emplace(name, sprite.get());
            const auto position = sprite->GetPosition();
            const auto size = sprite->GetSize();
            layout->layers.push_back({std::move(sprite), engine::spriteLayoutScaler::ReadString(row, "parentName", ""),
                                      role, position, size});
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
