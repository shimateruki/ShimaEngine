#pragma once
#include "Sprite.h"
#include <array>
#include <memory>

namespace engine { class BaseScene; }
namespace engine { class DebugEditor; }
namespace engine { class InputManager; }

// シーン共通のスキップ確認画面。確定後の進行や保存は呼び出したシーンが担当する。
class SkipConfirmationOverlay {
public:
    enum class Result { kPass, kConsumed, kConfirmed };
    static constexpr char kMovieLayoutPath[] = "Resources/json/sprite/movieSkip.json";
    void Initialize(engine::BaseScene& scene, const char* layoutPath);
    // 確認画面を操作したフレームは通常入力を止める。確定だけをシーンへ通知する。
    Result Update(engine::InputManager& input, engine::DebugEditor* editor);
    void Draw();
    bool IsOpen() const { return skipMenuOpen_; }
    void Close() { skipMenuOpen_ = false; skipButtonHovered_ = false; }
    void ShowSaveError() { skipSaveFailed_ = true; }

private:
    enum class SkipUiPart : size_t { kOpen, kOpenLabel, kOpenHint, kBackdrop, kPanel, kTitle,
                                    kDescription, kSaveError, kCancel, kCancelLabel, kConfirm, kConfirmLabel, kHint, kCount };
    std::array<std::unique_ptr<engine::Sprite>, static_cast<size_t>(SkipUiPart::kCount)> skipSprites_;
    uint32_t skipButtonNormal_ = 0;
    uint32_t skipButtonSelected_ = 0;
    bool skipMenuOpen_ = false;
    bool skipButtonHovered_ = false;
    bool skipConfirmSelected_ = false;
    bool skipSaveFailed_ = false;
};
