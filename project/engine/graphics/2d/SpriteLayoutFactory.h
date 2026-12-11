#pragma once

// 各画面が配置JSONからSpriteを生成し、名前と基本姿勢を設定する共通入口。表示条件や入力処理は画面側が担当する。

#include "Sprite.h"
#include "SpriteCommon.h"
#include "engine/graphics/2d/SpriteLayoutScaler.h"

#include <memory>

namespace engine {

namespace spriteLayoutFactory {

// 配置の指定項目だけを反映する。省略された座標と旧RGB指定の透明度はSpriteの現在値を使う。
inline void ApplyAuthoredGeometry(engine::Sprite& sprite, const nlohmann::json& spriteData,
                                 const spriteLayoutScaler::LayoutScale& layoutScale) {
    // 配置JSONに座標がある場合だけ、設計座標を現在の表示寸法へ換算する。
    if (const auto position = spriteData.find("position"); position != spriteData.end()) {
        sprite.SetPosition(spriteLayoutScaler::ScalePosition(
            spriteLayoutScaler::ReadVector2(*position, sprite.GetPosition()), layoutScale));
    }
    // 明示された寸法は座標と同じ設計単位で、現在のGame Viewに合わせる。
    if (const auto size = spriteData.find("size"); size != spriteData.end()) {
        sprite.SetSize(spriteLayoutScaler::ScaleSize(
            spriteLayoutScaler::ReadVector2(*size, sprite.GetSize()), layoutScale));
    }
    // アンカーは割合なので、解像度に応じた拡縮はしない。
    if (const auto anchor = spriteData.find("anchor"); anchor != spriteData.end()) {
        sprite.SetAnchorPoint(spriteLayoutScaler::ReadVector2(*anchor, sprite.GetAnchorPoint()));
    }
    // RGBだけを保存した旧レイアウトでは、現在の透明度を維持する。
    if (const auto color = spriteData.find("color"); color != spriteData.end()) {
        sprite.SetColor(spriteLayoutScaler::ReadColor(*color, sprite.GetColor()));
    }
}

// spriteDataは一枚分の設定オブジェクト。切り抜きや表示条件は呼び出し側で設定し、最後にUpdateする。
// 生成したSpriteの所有権を返す。初期状態は非表示で、表示とUpdateは呼び出し側で確定する。
inline std::unique_ptr<engine::Sprite> Create(engine::SpriteCommon* spriteCommon, const nlohmann::json& spriteData,
    const spriteLayoutScaler::LayoutScale& layoutScale, const char* fallbackName) {
    // 名前と画像を決める。画像名が空の場合も白画像を初期テクスチャとして使う。
    const std::string name = spriteLayoutScaler::ReadString(spriteData, "name", fallbackName);
    const std::string texture = spriteLayoutScaler::ReadString(spriteData, "texture", "common/white.png");
    const uint32_t textureHandle = engine::Sprite::LoadTexture(texture.empty() ? "common/white.png" : texture);

    auto sprite = std::make_unique<engine::Sprite>();
    sprite->Initialize(spriteCommon, textureHandle);
    sprite->SetName(name);
    sprite->SetTextureName(texture);
    ApplyAuthoredGeometry(*sprite, spriteData, layoutScale);
    // オーバーレイの新規Spriteでは、省略時も初期位置と画像の大きさを設計解像度として扱う。
    if (!spriteData.contains("position")) {
        sprite->SetPosition(spriteLayoutScaler::ScalePosition(sprite->GetPosition(), layoutScale));
    }
    // 旧レイアウトに寸法の指定がなければ、解像度倍率を初期の画像寸法に掛ける。
    if (!spriteData.contains("size")) {
        sprite->SetSize(spriteLayoutScaler::ScaleSize(sprite->GetSize(), layoutScale));
    }
    sprite->SetEmissive(spriteLayoutScaler::ReadFloat(spriteData, "emissive", 1.0f));
    sprite->SetVisible(false);
    return sprite;
}

} // namespace spriteLayoutFactory

} // namespace engine
