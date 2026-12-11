#pragma once

// 敵・プレイヤーの戦闘演出で使う補間計算。入力を0〜1に収める補助関数を提供する。

#include "engine/utility/math/Math.h"
#include "Easing.h"
#include <algorithm>
#include <cmath>

// 攻撃側とコピー能力で共有する、状態を持たない計算。
// 微小方向の扱いと補間式は既存の戦闘挙動を維持します。
namespace combatMath {
// 入力の Y を捨てて XZ 平面で正規化します。長さがほぼゼロなら前方向 +Z を返します。
inline engine::Vector3 NormalizePlanar(engine::Vector3 value) {
    value.y = 0.0f;
    const float length = std::sqrt(value.x * value.x + value.z * value.z);
    // 水平距離が0.001ワールド単位以下では方向を安定して求められないため、前方へ揃える。
    if (length <= 0.001f) {
        return {0.0f, 0.0f, 1.0f};
    }
    return {value.x / length, 0.0f, value.z / length};
}

// 高さを除いた XZ 平面の距離を返す。立体的な射程判定とは使い分ける。
inline float PlanarDistance(const engine::Vector3& lhs, const engine::Vector3& rhs) {
    const float x = lhs.x - rhs.x;
    const float z = lhs.z - rhs.z;
    return std::sqrt(x * x + z * z);
}

inline float SmoothStep01(float value) {
    // 補間曲線と入力範囲の扱いを共通のEasingへ委譲する。
    return engine::Easing::SmoothStep01(value);
}

inline float EaseOutCubic(float value) {
    // 補間曲線と入力範囲の扱いを共通のEasingへ委譲する。
    return engine::Easing::OutCubic01(value);
}

// 補間率は制限しない。区間外の値を許可しない呼び出し側は先に 0～1 に収める。
inline engine::Vector3 LerpVector3(const engine::Vector3& start, const engine::Vector3& end, float rate) {
    return {
        engine::Math::Lerp(start.x, end.x, rate),
        engine::Math::Lerp(start.y, end.y, rate),
        engine::Math::Lerp(start.z, end.z, rate),
    };
}

// toTarget は XZ 平面の正規化方向、distance と near/farDistance は同じワールド距離単位です。
// 間合い内では cycleSeconds 秒ごとに横移動と静止を交互に挟みます。
inline engine::Vector3 MakePacedSpacingVelocity(const engine::Vector3& toTarget, float distance, float nearDistance, float farDistance,
                                        float speed, float retreatRate, float strafeRate, float elapsed,
                                        float cycleSeconds) {
    // 遠距離の境界を越えたら、横移動をせず目標へ接近する。
    if (distance > farDistance) {
        return {toTarget.x * speed, 0.0f, toTarget.z * speed};
    }
    // 近距離の境界より内側では、目標と反対方向へ移動して間合いを戻す。
    if (distance < nearDistance) {
        return {-toTarget.x * speed * retreatRate, 0.0f, -toTarget.z * speed * retreatRate};
    }
    // 周期内で右移動・静止・左移動・静止を順に挟み、間合いの端では横移動を弱めます。
    const float phase =
        std::fmod((std::max)(elapsed, 0.0f), (std::max)(cycleSeconds, 0.1f)) / (std::max)(cycleSeconds, 0.1f);
    const float side = phase < 0.38f ? 1.0f : (phase < 0.50f ? 0.0f : (phase < 0.88f ? -1.0f : 0.0f));
    const float band = SmoothStep01((std::min)(distance - nearDistance, farDistance - distance) / 1.2f);
    return {toTarget.z * speed * strafeRate * side * band, 0.0f, -toTarget.x * speed * strafeRate * side * band};
}

// deltaTime は秒、followRate は 1/秒です。Y 成分は補間せず要求値をそのまま使います。
inline engine::Vector3 SmoothPlanarVelocity(const engine::Vector3& previous, const engine::Vector3& requested, float deltaTime,
                                    float followRate) {
    const float blend = 1.0f - std::exp(-(std::max)(deltaTime, 0.0f) * followRate);
    return {engine::Math::Lerp(previous.x, requested.x, blend), requested.y, engine::Math::Lerp(previous.z, requested.z, blend)};
}
} // namespace combatMath
