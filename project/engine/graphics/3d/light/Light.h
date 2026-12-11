#pragma once
#include "engine/utility/math/Math.h"
#include <cstdint> // int32_t

namespace engine {

/// <summary>
/// 平行光源
/// </summary>
// DirectionalLightは、太陽光のように方向だけを持つライト情報です。
// 関連：LightManager（管理・GPU転送）、MeshRenderer（照明利用）
struct DirectionalLight {
    engine::Vector4 color;         // 16 byte
    engine::Vector3 direction;     // 12 byte
    float intensity;       // 4 byte

    engine::Vector3 ambientColor;  // 12 byte
    float fogStart;        // 4 byte (パディングの代わりに入れる)

    float fogEnd;          // 4 byte
    engine::Vector3 fogColor;      // 12 byte
    float fogHeightMin = -5.0f;
    float fogHeightMax = 5.0f;
    float volumetricIntensity = 0.1f; // 光の筋の強さ (4 byte)
    int32_t volumetricSteps = 16;     // 計算の精密さ (4 byte)
    int32_t enableFog = 0; // 1=ON, 0=OFF
    float atmosphericDensity = 0.0f; // ワールド距離1あたりの霞の密度。0で無効。
    float padding3[2];
    engine::Matrix4x4 lightViewProj;          // ライトのビュープロジェクション行列 (64 byte)
};


/// <summary>
/// 点光源
/// </summary>
// PointLightは、位置から周囲へ減衰しながら照らすライト情報です。
// 関連：LightManager（管理・GPU転送）、MeshRenderer（照明利用）
struct PointLight {
    engine::Vector4 color;      // ライトの色
    engine::Vector3 position;   // 位置
    float intensity;    // 輝度
    float radius;       // 影響範囲
    float decay;        // 減衰率
    int32_t isActive;   // 有効フラグ
    float padding;      // アライメント用
};


// シェーダーに渡すライトの定数バッファ (CBV)
// (ポイントライトの最大数を定義)
const std::int32_t kMaxPointLights = 50;


/// <summary>平行光源と固定上限の点光源を束ねる描画用データ。</summary>
// 関連：LightManager（管理・GPU転送）、MeshRenderer（照明利用）
struct LightGroup {
    DirectionalLight directionalLight;
    PointLight pointLights[kMaxPointLights];
};

} // namespace engine
