#include <cstdint>
#include "game/system/combat/HitEffectDirector.h"
#include <numbers>

#include "DebrisEffectManager.h"
#include "GpuParticleManager.h"
#include "game/system/combat/GroundEffectLocator.h"
#include "MeshEffectManager.h"
#include "Object3D.h"
#include "Player.h"
#include "VfxSequencer.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace {
constexpr const char* kSlimeElasticPreset = "shared/hit_slime_elastic";
constexpr const char* kPullBindPreset = "shared/hit_pull_bind";
constexpr const char* kPullCatchPreset = "shared/hit_pull_catch";
constexpr const char* kThrowSlamDustPreset = "shared/hit_throw_slam_dust";
constexpr const char* kThrowSlamDebrisPreset = "shared/throw_slam_pebble_burst";
constexpr const char* kBombFireCorePreset = "shared/hit_bomb_fire_core";
constexpr const char* kBombSparkPreset = "shared/hit_bomb_fire_sparks";
constexpr const char* kBombGoldenSparkPreset = "shared/hit_bomb_golden_sparks";
constexpr const char* kBombSmokePreset = "shared/hit_bomb_black_smoke";
constexpr const char* kBombDebrisPreset = "shared/bomb_hit_fragment_burst";
constexpr const char* kEnemyAbilityPreset = "shared/hit_enemy_ability";
constexpr const char* kThunderShockPreset = "shared/thunder_slime_idle_spark";
constexpr const char* kPlayerFireFlamePreset = "player/copy/fire/hit_player_fire_flame";
constexpr const char* kPlayerFireEmberPreset = "player/copy/fire/hit_player_fire_embers";
constexpr const char* kPlayerExplosionCorePreset = "shared/hit_player_explosion_core";
constexpr const char* kPlayerExplosionSparkPreset = "shared/hit_player_explosion_sparks";
constexpr const char* kPlayerExplosionSmokePreset = "shared/hit_player_explosion_smoke";
constexpr const char* kDamagePuniBurstSequence = "shared/damage_puni_burst_cue";
constexpr const char* kSlimeElasticSequence = "shared/slime_elastic_hit_cue";
constexpr const char* kPullBindSequence = "shared/pull_bind_cue";
constexpr const char* kPullCatchSequence = "shared/pull_catch_cue";
constexpr const char* kThrowSlamSequence = "shared/throw_slam_cue";
constexpr const char* kBombExplosionSequence = "shared/bomb_explosion_cue";
constexpr const char* kEnemyAbilitySequence = "shared/enemy_ability_hit_cue";
constexpr float kGroundEffectLift = 0.035f;

bool IsTinyPlanar(const engine::Vector3& value);
engine::Vector3 NormalizePlanar(engine::Vector3 value);

void SpawnThunderShockHitBurst(engine::Object3D* target) {
    // 対象の横幅・高さに合わせて電撃を周囲へ分散し、大型敵でも接触位置を見せる。
    auto* manager = engine::GpuParticleManager::GetInstance();

    // 対象または初期化済みの粒子管理を取得できなければ、電撃の位置を組み立てない。
    if (!target || !manager || !manager->IsInitialized()) {
        return;
    }

    const engine::Vector3 scale = target->GetScale();
    const float maxXZ = (std::max)({1.0f, std::abs(scale.x), std::abs(scale.z)});
    const float yScale = (std::max)(std::abs(scale.y), 0.18f);
    const float horizontalDiameter = (std::max)(2.55f, maxXZ * 1.35f);
    const float verticalDiameter = (std::max)(0.46f, yScale * 1.28f);
    engine::Vector3 center = target->GetWorldPosition();
    center.y += (std::max)(0.22f, yScale * 0.43f);

    const float horizontalRadius = horizontalDiameter * 0.52f;
    const float verticalRadius = verticalDiameter * 0.38f;
    constexpr std::int32_t kSparkCount = 5;
    constexpr float kTwoPi = (2.0f * std::numbers::pi_v<float>);

    // 接触を一点に重ねず、水平の輪と高さの揺れで電撃の位置を分散させます。
    for (std::int32_t i = 0; i < kSparkCount; ++i) {
        const float angle = kTwoPi * static_cast<float>(i) / static_cast<float>(kSparkCount) + 0.28f;
        engine::Vector3 pos = center;
        pos.x += std::cos(angle) * horizontalRadius;
        pos.z += std::sin(angle) * horizontalRadius;
        pos.y += std::sin(angle * 1.37f) * verticalRadius;
        manager->Emit(kThunderShockPreset, pos);
    }
}

engine::Vector3 ResolveBodyHitPosition(engine::Object3D* target, engine::Object3D* attacker, const engine::Vector3& knockbackVelocity) {
    // ノックバックが水平にほぼ無い場合は、攻撃者から対象へ向かう方向で打撃面を決める。
    engine::Vector3 awayDirection = knockbackVelocity;
    awayDirection.y = 0.0f;

    // 水平のノックバックがほぼなく、攻撃者と対象が揃う場合は、二者の位置から向きを求める。
    if (IsTinyPlanar(awayDirection) && target && attacker) {
        awayDirection = target->GetWorldPosition() - attacker->GetWorldPosition();
        awayDirection.y = 0.0f;
    }

    awayDirection = NormalizePlanar(awayDirection);

    // 対象の大きさに応じて位置を横へずらして持ち上げ、モデルの原点に埋もれないようにします。
    const engine::Vector3 scale = target ? target->GetScale() : engine::Vector3{1.0f, 1.0f, 1.0f};
    const float bodyScale = (std::max)({1.0f, std::abs(scale.x), std::abs(scale.y), std::abs(scale.z)});
    engine::Vector3 position = target ? target->GetWorldPosition() : engine::Vector3{};
    position += awayDirection * bodyScale * 0.34f;
    position.y += (std::max)(0.56f, std::abs(scale.y) * 0.44f);
    return position;
}

void SpawnFireDamageHit(engine::Object3D* target, engine::Object3D* attacker, const engine::Vector3& knockbackVelocity) {
    // 攻撃方向に炎と火の粉を飛ばし、ノックバックが無い場合は上向きへ補う。
    auto* manager = engine::GpuParticleManager::GetInstance();

    // 被弾対象か粒子管理を利用できなければ、炎と火の粉を生成しない。
    if (!target || !manager || !manager->IsInitialized()) {
        return;
    }

    const engine::Vector3 position = ResolveBodyHitPosition(target, attacker, knockbackVelocity);
    engine::Vector3 direction = knockbackVelocity;
    // 炎と火の粉の向きには、ノックバックの水平成分に加え、上向き0.55以上を使う。
    direction.y = (std::max)(direction.y, 0.55f);

    // 方向がほぼゼロの場合に備えて上向きを用意する。通常の有限値は上で0.55以上のY成分になる。
    if (engine::Math::Length(direction) <= 0.001f) {
        direction = {0.0f, 1.0f, 0.0f};
    }

    manager->EmitDirected(kPlayerFireFlamePreset, position, direction, 1.0f);
    manager->EmitDirected(kPlayerFireEmberPreset, position, direction, 1.0f);
}

void SpawnExplosionDamageHit(engine::Object3D* target, engine::Object3D* attacker, const engine::Vector3& knockbackVelocity) {
    // 衝突面から爆発の核と火花を出し、煙だけは上昇方向へ流す。
    auto* manager = engine::GpuParticleManager::GetInstance();

    // 被弾対象か粒子管理を利用できなければ、爆発の粒子を生成しない。
    if (!target || !manager || !manager->IsInitialized()) {
        return;
    }

    const engine::Vector3 position = ResolveBodyHitPosition(target, attacker, knockbackVelocity);
    engine::Vector3 direction = knockbackVelocity;
    // 爆発の核と火花は、ノックバックに少なくとも0.42の上向き成分を加えた方向へ飛ばす。
    direction.y = (std::max)(direction.y, 0.42f);

    // 方向がほぼゼロの場合に備えて上向きを用意する。通常の有限値は上で0.42以上のY成分になる。
    if (engine::Math::Length(direction) <= 0.001f) {
        direction = {0.0f, 1.0f, 0.0f};
    }

    manager->EmitDirected(kPlayerExplosionCorePreset, position, direction, 1.0f);
    manager->EmitDirected(kPlayerExplosionSparkPreset, position, direction, 1.0f);
    manager->EmitDirected(kPlayerExplosionSmokePreset, position, {0.0f, 1.0f, 0.0f}, 1.0f);
}

bool IsTinyPlanar(const engine::Vector3& value) {
    // 水平方向が使えないときは攻撃者との位置関係へ切り替える。
    return std::fabs(value.x) < 0.001f && std::fabs(value.z) < 0.001f;
}

engine::Vector3 NormalizePlanar(engine::Vector3 value) {
    // 水平成分がゼロなら前方を仮方向にして回転計算を成立させる。
    value.y = 0.0f;
    const float length = std::sqrt(value.x * value.x + value.z * value.z);

    // 水平長が0.001以下なら正規化できる向きが無いため、+Zを使う。
    if (length <= 0.001f) {
        return {0.0f, 0.0f, 1.0f};
    }

    return {value.x / length, 0.0f, value.z / length};
}

void SpawnPlayerPuniDamageHit(engine::Object3D* target, engine::Object3D* attacker, const engine::Vector3& knockbackVelocity) {
    // 被弾した身体の手前側へ演出を置き、対象の大きさに応じて広げる。
    if (!target) {
        return;
    }

    engine::Vector3 awayDirection = knockbackVelocity;
    awayDirection.y = 0.0f;

    // 水平成分がほぼ無く攻撃者を参照できる場合は、攻撃者の位置から向きを求める。
    if (IsTinyPlanar(awayDirection) && attacker) {
        awayDirection = target->GetWorldPosition() - attacker->GetWorldPosition();
        awayDirection.y = 0.0f;
    }

    awayDirection = NormalizePlanar(awayDirection);

    const engine::Vector3 incomingDirection = {-awayDirection.x, 0.0f, -awayDirection.z};
    const engine::Vector3 scale = target->GetScale();
    const float bodyScale = (std::max)({1.0f, scale.x, scale.y, scale.z});
    engine::Vector3 worldOffset = {incomingDirection.x * bodyScale * 0.52f, (std::max)(0.92f, bodyScale * 0.70f),
                           incomingDirection.z * bodyScale * 0.52f};
    const engine::Vector3 effectPosition = target->GetWorldPosition() + worldOffset;

    const float readableScale = bodyScale * 1.32f;
    const engine::Vector3 effectScale = {readableScale, readableScale, readableScale};
    const engine::Vector3 effectRotation = {0.0f, std::atan2(incomingDirection.x, incomingDirection.z), 0.0f};

    engine::VfxSequencer::PlayOneShot(kDamagePuniBurstSequence, effectPosition, effectScale, effectRotation);
}
} // namespace

void HitEffectDirector::SpawnSlimeElasticHit(const engine::Vector3& position) {
    // 弾力のある命中演出はVFXシーケンス側の時間設定で再生する。
    engine::VfxSequencer::PlayOneShot(kSlimeElasticSequence, position);
}

void HitEffectDirector::SpawnPullBindHit(const engine::Vector3& position) {
    // 引き寄せの拘束開始を単発シーケンスへ委ねる。
    engine::VfxSequencer::PlayOneShot(kPullBindSequence, position);
}

void HitEffectDirector::SpawnPullCatchHit(const engine::Vector3& position) {
    // 対象を捕まえた時点の演出を拘束開始とは別に再生する。
    engine::VfxSequencer::PlayOneShot(kPullCatchSequence, position);
}

void HitEffectDirector::SpawnThrowSlamShockwave(const engine::Vector3& position, float impactSpeed) {
    // 速度による追加リングの有無だけを変え、配置は地面の高さに合わせる。
    // 衝突速度を基準速度22で割って無次元の強さにする。1.1を超えると二枚目の輪を重ねる。
    const float power = (std::max)(0.75f, (std::min)(1.45f, impactSpeed / 22.0f));
    const engine::Vector3 groundPos = ResolveGroundEffectPosition(position);
    engine::Vector3 effectPos = groundPos;
    effectPos.y += kGroundEffectLift;

    engine::VfxSequencer::PlayOneShot(kThrowSlamSequence, effectPos);
    SpawnDebris(kThrowSlamDebrisPreset, effectPos, groundPos.y);

    // メッシュ効果の管理を取得できる場合は、共通VFXと破片に輪を重ねる。
    if (auto* meshEffect = engine::MeshEffectManager::GetInstance()) {
        meshEffect->SpawnRingWaveEffect(effectPos);

        // 補正後の衝撃の強さが1.1を超えた場合だけ、少し高い位置に二枚目の輪を重ねる。
        if (power > 1.1f) {
            meshEffect->SpawnRingWaveEffect(effectPos + engine::Vector3{0.0f, 0.02f, 0.0f});
        }
    }
}

void HitEffectDirector::SpawnBombExplosionHit(const engine::Vector3& position) {
    // 爆発と破片の起点を地面に合わせ、空中へ沈んだ演出を防ぐ。
    const engine::Vector3 groundPos = ResolveGroundEffectPosition(position);
    const engine::Vector3 effectBase = groundPos + engine::Vector3{0.0f, kGroundEffectLift, 0.0f};

    engine::VfxSequencer::PlayOneShot(kBombExplosionSequence, effectBase);
    SpawnDebris(kBombDebrisPreset, effectBase, groundPos.y);
}

void HitEffectDirector::SpawnEnemyAbilityHit(const engine::Vector3& position) {
    // 能力攻撃の共通ヒット演出は一つのシーケンス名から解決する。
    engine::VfxSequencer::PlayOneShot(kEnemyAbilitySequence, position);
}

void HitEffectDirector::SpawnDamageEventHit(engine::Object3D* target, engine::Object3D* attacker, const engine::Vector3& knockbackVelocity,
                                            DamageType damageType) {
    // 被弾対象または攻撃者が無い場合は、演出を分類できないため生成しない。
    if (!target || !attacker) {
        return;
    }

    const std::string attackerClass = attacker->GetClassName();
    const std::string targetClass = target->GetClassName();

    // ピンク形態のプレイヤーが別クラスの対象へ物理攻撃を当てた場合は、専用の衝撃線を選ぶ。
    if (auto* player = dynamic_cast<Player*>(attacker);
        player && player->IsPinkSlimeMorphed() && damageType == DamageType::kPhysical && targetClass != "Player") {
        // メッシュ効果の管理を取得できる場合にだけ、打撃の核と放射状の線を出す。
        if (auto* meshes = engine::MeshEffectManager::GetInstance()) {
            const engine::Vector3 position = ResolveBodyHitPosition(target, attacker, knockbackVelocity);
            const engine::Vector3 direction = NormalizePlanar(target->GetWorldPosition() - attacker->GetWorldPosition());
            // +Zを基準にワールドの水平角を求め、攻撃者から敵へ向けて短い線を扇状に分ける。
            const float yaw = std::atan2(direction.x, direction.z);
            meshes->SpawnEffectAt("Resources/json/effect/player/copy/pink/effect_player_pink_hit_core.json", position,
                                  {0.0f, yaw, 0.0f});

            // 打撃の接触点から短い衝撃線を出し、魔法陣に見える閉じた輪は使いません。
            for (std::int32_t i = 0; i < 3; ++i) {
                meshes->SpawnEffectAt(
                    "Resources/json/effect/player/copy/pink/effect_player_pink_hit_spoke.json", position,
                    {-0.35f - 0.35f * static_cast<float>(i % 2), yaw + (static_cast<float>(i) - 1.0f) * 1.5f, 0.0f});
            }
        }

        // 専用演出の条件に該当したため、この攻撃には属性・共通演出を重ねない。
        return;
    }

    // ピンクの物理攻撃に該当しなければ属性別の演出を選び、該当した時点で共通演出を省きます。
    if (damageType == DamageType::kFire) {
        SpawnFireDamageHit(target, attacker, knockbackVelocity);
        return;
    }

    // 電撃属性では、対象の大きさに合わせた火花を出して終了する。
    if (damageType == DamageType::kElectric) {
        SpawnThunderShockHitBurst(target);
        return;
    }

    // 爆発属性では、被弾の位置から核・火花・煙を出して終了する。
    if (damageType == DamageType::kExplosion) {
        SpawnExplosionDamageHit(target, attacker, knockbackVelocity);
        return;
    }

    // 属性専用演出を使わないプレイヤー被弾では、攻撃が来た側から体の変形を見せます。
    if (targetClass == "Player" && attackerClass != "Player") {
        SpawnPlayerPuniDamageHit(target, attacker, knockbackVelocity);
        return;
    }

    // 通常の対敵攻撃で吹き飛びがない場合に限り、対象位置へ共通の弾力エフェクトを出します。
    if (attackerClass == "Player" && targetClass != "Player" && IsAlmostZero(knockbackVelocity)) {
        SpawnSlimeElasticHit(target->GetWorldPosition());
    }
}

engine::Vector3 HitEffectDirector::ResolveGroundEffectPosition(const engine::Vector3& position) {
    // 地面に広がる衝撃波・破片の高さを共通Locatorで求める。
    return GroundEffectLocator::ResolveGroundPosition(position);
}

void HitEffectDirector::EmitGpu(const char* presetName, const engine::Vector3& position) {
    // 先読み前などManager未初期化の場面では放出を見送る。
    auto* manager = engine::GpuParticleManager::GetInstance();

    // 粒子管理が未初期化の場合を含め、発生先を使えなければ要求を出さない。
    if (!manager || !manager->IsInitialized()) {
        return;
    }

    manager->Emit(presetName, position);
}

void HitEffectDirector::SpawnDebris(const char* presetName, const engine::Vector3& position, float groundY) {
    // 地面の高さを明示して破片の着地位置を決める。
    if (auto* manager = engine::DebrisEffectManager::GetInstance()) {
        manager->SpawnOnGround(presetName, position, groundY);
    }
}

bool HitEffectDirector::IsAlmostZero(const engine::Vector3& value) {
    // 三軸ともほぼ無いノックバックは弾力ヒットの演出条件に使う。
    return std::fabs(value.x) < 0.001f && std::fabs(value.y) < 0.001f && std::fabs(value.z) < 0.001f;
}
