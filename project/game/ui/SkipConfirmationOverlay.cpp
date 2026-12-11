#define NOMINMAX
#include "game/ui/SkipConfirmationOverlay.h"
#include "game/ui/MenuControls.h"
#include "engine/graphics/2d/SpriteLayoutFactory.h"
#include "BaseScene.h"
#include "WinApp.h"
#ifdef USE_IMGUI
#include "DebugEditor.h"
#endif
#include <algorithm>
#include <fstream>

void SkipConfirmationOverlay::Initialize(engine::BaseScene& scene, const char* layoutPath) {
    // レイアウトを読み、通常ボタンと確認画面の描画部品を初期化する。
    json layout;
    // 先読み結果を受け取れなかったときだけ、編集シーンなどで直接ファイルから読み込む。
    if (!scene.TakePreparedJson(layoutPath, layout)) {
        std::ifstream input(layoutPath);
        // ファイルが開けた場合だけ解析する。構文エラーは後続の型検査で除外する。
        if (input) layout = json::parse(input, nullptr, false);
    }
    // 配置が壊れているときは、クリック可能な範囲も作れないため初期化を中止する。
    if (!layout.is_object() || !layout.contains("sprites") || !layout["sprites"].is_array()) return;

    constexpr std::array<const char*, static_cast<size_t>(SkipUiPart::kCount)> names{
        "skip_open", "skip_open_label", "skip_open_hint", "skip_backdrop", "skip_panel", "skip_title",
        "skip_description", "skip_save_error", "skip_cancel", "skip_cancel_label", "skip_confirm", "skip_confirm_label", "skip_hint"
    };

    // Sprite Editorの基準解像度とアンカーを描画・クリックの両方で使用する。
    const auto scale = engine::spriteLayoutScaler::Make(layout);
    for (const auto& entry : layout["sprites"]) {
        const auto name = engine::spriteLayoutScaler::ReadString(entry, "name", "");
        const auto found = std::find(names.begin(), names.end(), name);
        // 他の画面と共有する配置ファイルでも、スキップ画面の部品だけを読み込む。
        if (found == names.end()) continue;
        auto sprite = engine::spriteLayoutFactory::Create(scene.GetSpriteCommon(), entry, scale, *found);
        const auto crop = entry.find("textureCrop");
        // 左上と寸法が揃っている場合だけ、元画像のピクセル座標で切り抜く。
        if (crop != entry.end() && crop->is_array() && crop->size() == 4 &&
            std::all_of(crop->begin(), crop->end(), [](const auto& value) { return value.is_number(); })) {
            sprite->SetTextureRect({(*crop)[0].get<float>(), (*crop)[1].get<float>()},
                                   {(*crop)[2].get<float>(), (*crop)[3].get<float>()});
        }
        skipSprites_[static_cast<size_t>(found - names.begin())] = std::move(sprite);
    }
    skipButtonNormal_ = engine::Sprite::LoadTexture("ui/settings/settings_footer_button.png");
    skipButtonSelected_ = engine::Sprite::LoadTexture("ui/settings/settings_footer_button_selected.png");
    skipMenuOpen_ = skipButtonHovered_ = skipConfirmSelected_ = skipSaveFailed_ = false;
}

SkipConfirmationOverlay::Result SkipConfirmationOverlay::Update(engine::InputManager& input, engine::DebugEditor* editor) {
    // ウィンドウの黒帯や、Game View以外のエディター領域はクリック対象から外す。
    auto pointer = input.GetMousePosition();
    auto area = engine::WinApp::CalculateGameViewRect(engine::WinApp::GetWindowWidth(), engine::WinApp::GetWindowHeight());
#ifdef USE_IMGUI
    // エディターで開いている間は、ウィンドウ全体でなくGame Viewを判定領域にする。
    if (editor) {
        std::int32_t left = 0, top = 0, right = 0, bottom = 0;
        POINT screen{};
        // Game Viewの矩形とカーソルを同じスクリーン座標系に揃える。
        if (editor->GetGameViewScreenRect(left, top, right, bottom) && GetCursorPos(&screen)) {
            area = {static_cast<float>(left), static_cast<float>(top),
                static_cast<float>(right - left), static_cast<float>(bottom - top)};
            pointer = {static_cast<float>(screen.x), static_cast<float>(screen.y)};
        } else {
            area = {};
        }
    }
#endif
    engine::WinApp::ClientToGamePosition(pointer.x, pointer.y, area, pointer.x, pointer.y);
    const auto hit = [&](SkipUiPart part) {
        const auto& sprite = skipSprites_[static_cast<size_t>(part)];
        // 未配置の部品には当たり領域がないため、操作を受け付けない。
        if (!sprite) return false;
        const auto position = sprite->GetPosition();
        const auto anchor = sprite->GetAnchorPoint();
        const auto size = sprite->GetSize();
        const float x = position.x - anchor.x * size.x;
        const float y = position.y - anchor.y * size.y;
        return pointer.x >= x && pointer.x < x + size.x && pointer.y >= y && pointer.y < y + size.y;
    };

    // 開いた入力を決定に使い回さず、初期選択は「もどる」にする。
    const bool clicked = input.IsMouseButtonTriggered(0);
    const bool openButton = input.IsKeyTriggered(DIK_F8) ||
                            input.IsGamepadButtonTriggered(XINPUT_GAMEPAD_START);
    // 閉じているときは開く操作だけを受け付ける。
    if (!skipMenuOpen_) {
        skipButtonHovered_ = hit(SkipUiPart::kOpen);
        if (!skipSprites_[static_cast<size_t>(SkipUiPart::kPanel)] ||
            !(openButton || (clicked && skipButtonHovered_))) return Result::kPass;
        skipConfirmSelected_ = false;
        skipSaveFailed_ = false;
        skipMenuOpen_ = true;
        return Result::kConsumed;
    }

    // マウスは各ボタンを直接選び、キー・パッドは既存メニューと同じ左右・決定操作を使う。
    const auto menu = menuControls::Read(menuControls::Screen::kPause, input);
    const bool clickCancel = clicked && hit(SkipUiPart::kCancel);
    const bool clickConfirm = clicked && hit(SkipUiPart::kConfirm);
    // 横入力の方向は次の決定で選ぶボタンを表す。左は戻る、右はスキップ。
    if (menu.Horizontal() != 0) skipConfirmSelected_ = menu.Horizontal() > 0;
    // 戻る入力と取消ボタンは確認の確定より先に扱う。
    if (clickCancel || menu.cancel || input.IsKeyTriggered(DIK_BACK) || openButton ||
        (menu.confirm && !skipConfirmSelected_ && !clickConfirm)) {
        skipMenuOpen_ = false;
        return Result::kConsumed;
    }

    // 確定後の保存・シーン遷移は所有者へ委ね、失敗すればこの画面で再試行できる。
    return clickConfirm || menu.confirm ? Result::kConfirmed : Result::kConsumed;
}

void SkipConfirmationOverlay::Draw() {
    const auto draw = [&](SkipUiPart part, uint32_t texture = 0) {
        const auto& sprite = skipSprites_[static_cast<size_t>(part)];
        if (!sprite) return;
        if (texture && texture != sprite->GetTextureHandle()) sprite->SetTextureHandle(texture);
        sprite->SetVisible(true);
        sprite->Update();
        sprite->Draw();
    };
    if (!skipMenuOpen_) {
        draw(SkipUiPart::kOpen, skipButtonHovered_ ? skipButtonSelected_ : skipButtonNormal_);
        draw(SkipUiPart::kOpenLabel);
        draw(SkipUiPart::kOpenHint);
        return;
    }

    // 保存に失敗した場合もボタンの位置を保ち、説明だけをエラー表示に切り替える。
    draw(SkipUiPart::kBackdrop);
    draw(SkipUiPart::kPanel);
    draw(SkipUiPart::kTitle);
    draw(skipSaveFailed_ ? SkipUiPart::kSaveError : SkipUiPart::kDescription);
    draw(SkipUiPart::kCancel, skipConfirmSelected_ ? skipButtonNormal_ : skipButtonSelected_);
    draw(SkipUiPart::kCancelLabel);
    draw(SkipUiPart::kConfirm, skipConfirmSelected_ ? skipButtonSelected_ : skipButtonNormal_);
    draw(SkipUiPart::kConfirmLabel);
    draw(SkipUiPart::kHint);
}

