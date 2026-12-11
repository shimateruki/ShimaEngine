#define NOMINMAX
#include <cstdint>
#include "game/scene/select/GameSelectScene.Internal.h"
#include "Easing.h"
#include "Object3D.h"
#include "CollisionManager.h"
#include "CollisionConfig.h"
#include <algorithm>
#include <cmath>

namespace stageSelectDetail {
// ステージ選択演出の補間率を0～1へ制限します。
float SelectClamp01(float value) {
    // ゲート演出の曲線を定義域の外へ延ばさない。
    return std::clamp(value, 0.0f, 1.0f);
}

// ゲート演出の終点で減速する補間率を返します。
float SelectEaseOutCubic(float value) {
    // 補間曲線と入力範囲の扱いを共通のEasingへ委譲する。
    return engine::Easing::OutCubic01(value);
}

engine::Vector3 SelectLookAtRotation(const engine::Vector3& eye, const engine::Vector3& target) {
    // カメラから目標への角度を求め、同一点なら回転をゼロへ戻す。
    engine::Vector3 direction = target - eye;
    const float lengthSq = direction.x * direction.x + direction.y * direction.y + direction.z * direction.z;

    // 目と注視点から安定した方向を作れない場合は、回転を全軸0で返す。
    if (lengthSq <= 0.000001f) {
        return {0.0f, 0.0f, 0.0f};
    }

    const float invLength = 1.0f / std::sqrt(lengthSq);
    direction.x *= invLength;
    direction.y *= invLength;
    direction.z *= invLength;

    // 視線の上下角は正規化したY成分から求め、真上・真下付近まで回し切らない。左右角はXZの向きを使う。
    const float pitch = -std::asin(std::clamp(direction.y, -0.98f, 0.98f));
    const float yaw = std::atan2(direction.x, direction.z);
    return {pitch, yaw, 0.0f};
}

engine::Vector3 SelectNormalizeGateDirectionXZ(const engine::Vector3& value, const engine::Vector3& fallback) {
    // ゲートの向きは水平面へ投影し、無効なら代替方向を使う。
    engine::Vector3 direction{value.x, 0.0f, value.z};
    float lengthSq = direction.x * direction.x + direction.z * direction.z;

    // 水平への投影がほぼゼロなら、指定された代替方向を水平に投影する。
    if (lengthSq <= 0.000001f) {
        direction = {fallback.x, 0.0f, fallback.z};
        lengthSq = direction.x * direction.x + direction.z * direction.z;

        // 代替方向も水平成分を持たない場合は、ワールドの+Zを使う。
        if (lengthSq <= 0.000001f) {
            return {0.0f, 0.0f, 1.0f};
        }
    }

    const float invLength = 1.0f / std::sqrt(lengthSq);
    direction.x *= invLength;
    direction.z *= invLength;
    return direction;
}

float SelectResolveGateReturnGroundY(const engine::Vector3& probePosition, const engine::Vector3& gatePos,
                                     const engine::Vector3& stageNodePosition, const engine::Vector3& playerPosition,
                                     const engine::Object3D* ignoredObject) {
    // ゲートの原点や縁は浮いていることがあるため、帰還演出の接地Yにはそのまま使いません。
    // まず着地予定XZから下向きレイを飛ばし、本当に床として登録されている位置を優先します。
    // 床が見つからない場合は既知の基準高さの最小値を使い、レイは全ての候補より上から始めます。
    const float gateBasedGroundY = gatePos.y - kGateReturnGroundOffsetFromGateOrigin;
    const float fallbackGroundY = (std::min)({stageNodePosition.y, playerPosition.y, gateBasedGroundY});
    const float rayStartY =
        (std::max)({gatePos.y, stageNodePosition.y, playerPosition.y, fallbackGroundY}) + kGateReturnGroundProbeHeight;
    const engine::Vector3 sampleOffsets[] = {
        {0.0f, 0.0f, 0.0f}, {0.65f, 0.0f, 0.0f}, {-0.65f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.65f}, {0.0f, 0.0f, -0.65f}};

    bool foundGround = false;
    float resolvedGroundY = fallbackGroundY;

    // 中心と周囲の各点から、地面属性を対象に下向きレイを飛ばす。
    for (const engine::Vector3& offset : sampleOffsets) {
        const engine::Vector3 rayStart = {probePosition.x + offset.x, rayStartY, probePosition.z + offset.z};
        const engine::RaycastHit hit = engine::CollisionManager::GetInstance()->Raycast(rayStart, {0.0f, -1.0f, 0.0f},
                                                                        kGateReturnGroundProbeDistance, engine::collisionCategories::Get("ground"));
        // 床が見つからないか、最初の接触が除外対象に当たったプローブは候補にしない。
        if (!hit.isHit || hit.hitObject == ignoredObject) {
            continue;
        }

        // 採用できた最初の接触か、現在の候補より高い床なら、帰還時の接地高さを更新する。
        if (!foundGround || hit.hitPoint.y > resolvedGroundY) {
            resolvedGroundY = hit.hitPoint.y;
            foundGround = true;
        }
    }

    return resolvedGroundY;
}

engine::Vector3 SelectGateEntryDirection(engine::Object3D* gateObject, const engine::Vector3& fallbackDirection) {
    // 配置されたゲートの回転から入場方向を得て、欠けた場合は指定方向へ戻す。
    const engine::Vector3 fallback = SelectNormalizeGateDirectionXZ(fallbackDirection, {0.0f, 0.0f, 1.0f});

    // ゲートが見つからなければ、正規化済みの代替方向を返す。
    if (!gateObject) {
        return fallback;
    }

    const engine::Transform* transform = gateObject->GetTransform();

    // ゲートに変換情報を取得できない場合も、代替方向を使う。
    if (!transform) {
        return fallback;
    }

    // 配置済みモデルのワールド行列から各軸を取り出し、移動経路に最も近い水平軸を探します。
    const engine::Matrix4x4& world = transform->matWorld;
    engine::Vector3 candidates[] = {SelectNormalizeGateDirectionXZ({world.m[0][0], world.m[0][1], world.m[0][2]}, fallback),
                            SelectNormalizeGateDirectionXZ({world.m[1][0], world.m[1][1], world.m[1][2]}, fallback),
                            SelectNormalizeGateDirectionXZ({world.m[2][0], world.m[2][1], world.m[2][2]}, fallback)};

    engine::Vector3 gateAxis = fallback;
    float bestDot = -1.0f;

    for (const engine::Vector3& candidate : candidates) {
        // 逆向きの軸も候補なので、内積の絶対値で同じ直線を向く軸を選ぶ。符号は選んだ後で合わせる。
        const float dot = std::fabs(candidate.x * fallback.x + candidate.z * fallback.z);

        // 現在の候補よりも予定経路と平行に近い水平軸だけ、採用する軸を更新する。
        if (dot > bestDot) {
            bestDot = dot;
            gateAxis = candidate;
        }
    }

    // 対応する軸が逆向きの場合は符号をそろえ、ゲートを通る向きを保ちます。
    const float dot = gateAxis.x * fallback.x + gateAxis.z * fallback.z;

    // 内積が負の場合は選んだ軸が反対を向くため、水平成分を反転する。
    if (dot < 0.0f) {
        gateAxis.x *= -1.0f;
        gateAxis.z *= -1.0f;
    }

    return gateAxis;
}

SelectGateEntryRoute SelectBuildGateEntryRoute(const engine::Vector3& gatePos, const engine::Vector3& direction, float entryY) {
    // ゲート面を基準に前後の通過点を作り、入場経路を配置向きへ合わせる。
    const engine::Vector3 entryDirection = SelectNormalizeGateDirectionXZ(direction, {0.0f, 0.0f, 1.0f});
    // 表面は入場方向の手前、内部は奥に置く。三点のYは同じ高さに固定し、地面への着地は呼出側で扱う。
    return {{gatePos.x - entryDirection.x * kGateEntrySurfaceOffset, entryY,
             gatePos.z - entryDirection.z * kGateEntrySurfaceOffset},
            {gatePos.x, entryY, gatePos.z},
            {gatePos.x + entryDirection.x * kGateEntryInsideDepth, entryY,
             gatePos.z + entryDirection.z * kGateEntryInsideDepth}};
}

// ゲート演出の始点と終点を滑らかにつなぎます。
float SelectEaseInOutCubic(float value) {
    // 補間曲線と入力範囲の扱いを共通のEasingへ委譲する。
    return engine::Easing::InOutCubic01(value);
}

engine::Vector3 SelectLerpVector3(const engine::Vector3& a, const engine::Vector3& b, float t) {
    // 経路の端を越えないよう補間率を制限する。
    t = SelectClamp01(t);
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}

engine::Vector3 SelectBezierVector3(const engine::Vector3& p0, const engine::Vector3& p1, const engine::Vector3& p2, const engine::Vector3& p3, float t) {
    // 四点の三次Bezierでゲートへ吸い込まれる曲線を作る。
    t = SelectClamp01(t);
    const float inv = 1.0f - t;
    const float b0 = inv * inv * inv;
    const float b1 = 3.0f * inv * inv * t;
    const float b2 = 3.0f * inv * t * t;
    const float b3 = t * t * t;
    return {p0.x * b0 + p1.x * b1 + p2.x * b2 + p3.x * b3, p0.y * b0 + p1.y * b1 + p2.y * b2 + p3.y * b3,
            p0.z * b0 + p1.z * b1 + p2.z * b2 + p3.z * b3};
}

engine::Vector3 SelectNormalizeXZ(const engine::Vector3& value, const engine::Vector3& fallback) {
    // 高さを除いた方向がほぼゼロなら、呼び出し側の代替方向を保つ。
    const float lengthSq = value.x * value.x + value.z * value.z;

    // XZの長さの二乗が0.0001以下の場合は、方向を計算せず入力の代替値を返す。
    if (lengthSq <= 0.0001f) {
        return fallback;
    }

    const float invLength = 1.0f / std::sqrt(lengthSq);
    return {value.x * invLength, 0.0f, value.z * invLength};
}

// 報酬の王冠を少し大きく弾ませてから通常サイズへ戻す。
float SelectEaseOutBack(float value) {
    // 補間曲線と入力範囲の扱いを共通のEasingへ委譲する。
    return engine::Easing::OutBack01(value);
}

engine::Vector3 SelectLerp(const engine::Vector3& a, const engine::Vector3& b, float t) {
    // 入場経路の区間外を参照しないよう補間率を制限する。
    t = SelectClamp01(t);
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}

engine::Vector4 GetStageIslandColor(std::int32_t stageIndex, bool selected) {
    // 選択時は各島の色系統を変えず、通常時より明るい色を使います。
    if (selected) {
        switch (stageIndex) {
        case 0:
            return {0.56f, 0.70f, 0.50f, 1.0f};

        case 1:
            return {0.48f, 0.58f, 0.72f, 1.0f};

        case 2:
            return {0.62f, 0.52f, 0.72f, 1.0f};

        default:
            return {0.54f, 0.64f, 0.58f, 1.0f};
        }
    }

    switch (stageIndex) {
    case 0:
        return {0.46f, 0.60f, 0.44f, 1.0f};

    case 1:
        return {0.38f, 0.48f, 0.62f, 1.0f};

    case 2:
        return {0.52f, 0.44f, 0.64f, 1.0f};

    default:
        return {0.40f, 0.52f, 0.48f, 1.0f};
    }
}

// 旧材質の島は、選択中だけ発光を脈動させる。
float GetStageIslandEmissive(bool selected, float pulse) {
    return selected ? 1.05f + pulse * 0.45f : 0.72f;
}

engine::Vector4 GetStageGateModelColor(bool selected, bool cleared) {
    // 選択されたゲートはクリア表示よりも優先して明るい黄色にする。
    if (selected) {
        return {1.0f, 0.92f, 0.42f, 1.0f};
    }

    // 選択されていないクリア済みゲートは、淡い緑色で示す。
    if (cleared) {
        return {0.72f, 1.0f, 0.78f, 1.0f};
    }

    return {0.86f, 0.95f, 1.0f, 1.0f};
}

// 旧ゲートの選択中とクリア済みの発光量を決める。
float GetStageGateModelEmissive(bool selected, bool cleared, float pulse) {
    // 選択中のゲートは、通常時より強い発光を脈動させる。
    if (selected) {
        return 1.9f + pulse * 0.55f;
    }

    return cleared ? 1.35f : 1.0f;
}

std::string MakeStageClearCrownName(std::int32_t stageIndex) {
    // ステージごとの王冠を名前で探せるよう、配置時と同じ接頭辞を使う。
    return std::string(kStageClearCrownPrefix) + std::to_string(stageIndex);
}

} // namespace stageSelectDetail
