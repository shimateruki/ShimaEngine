#define NOMINMAX
#include "MagmaLavaRushAttack.h"
#include "game/actor/enemy/boss/magma/EnemyMagmaSlime.Internal.h"
#include "MeshRenderer.h"

#include <algorithm>
#include <cmath>

using namespace enemyMagmaSlimeImplementation;

void MagmaLavaRushAttack::UpdateWindup(float, const EnemyAttackDefinition& definition, float progress) {
    // 現在の照準を線で示す。発動した瞬間の進路は BeginActive() が確定する。
    boss_.ShowAttackTelegraphLine(boss_.GetTranslate(), boss_.lockedDirection_, definition.maxRange,
                                  definition.radius * 2.0f, progress, kWarningColor);
}

// 突進の起点・終点を地面にそろえ、進行方向と初期の炎を準備する。
void MagmaLavaRushAttack::BeginActive() {
    // 新しい突進では、前回の命中・終点処理と床の発生間隔を持ち越さない。
    hasHitTarget_ = false;
    hasCreatedImpact_ = false;
    poolTimer_ = 0.0f;

    // 発動した位置と標的の位置を地面に合わせ、進路の基準を求める。
    const EnemyAttackDefinition& attack = boss_.GetCurrentAttackDefinition();
    startPosition_ = boss_.FindGroundPoint(boss_.GetTranslate());

    // 標的がいる場合は発動時の地面位置から方向を取り直す。いない場合は保持していた方向と狙いを使う。
    if (boss_.GetTarget()) {
        boss_.lockedTargetPosition_ = boss_.FindGroundPoint(boss_.GetTarget()->GetWorldPosition());
        boss_.lockedDirection_ = NormalizePlanar(boss_.lockedTargetPosition_ - startPosition_);
    }

    // 狙いを開始時に固定し、突進中のプレイヤー追尾で回避先まで曲がらないようにする。
    float rushDistance = PlanarDistance(startPosition_, boss_.lockedTargetPosition_) + 2.2f;
    rushDistance = std::clamp(rushDistance, 7.0f, (std::max)(7.0f, attack.maxRange));
    endPosition_ = boss_.FindGroundPoint(startPosition_ + boss_.lockedDirection_ * rushDistance);
    boss_.SetGrounded(true);
    boss_.SetRotationY(std::atan2(boss_.lockedDirection_.x, boss_.lockedDirection_.z) + kMagmaSlimeModelYawOffset);
    EnsureRushFlameVisuals();
    UpdateRushFlameVisuals(startPosition_, 0.0f, 0.0f);
    boss_.EmitDirectedPreset(attack.activeVfx.empty() ? kRushWakePreset : attack.activeVfx.c_str(),
                             startPosition_ + engine::Vector3{0.0f, 0.24f, 0.0f}, boss_.lockedDirection_ * -1.0f, 1.42f);
}

void MagmaLavaRushAttack::UpdateActive(float deltaTime, engine::Vector3& velocity) {
    // 突進距離は開始時に固定し、粒子・床・接触判定を進行率に同期させる。
    poolTimer_ -= deltaTime;

    const EnemyAttackDefinition& attack = boss_.GetCurrentAttackDefinition();
    const float progress =
        1.0f - std::clamp(boss_.attackTimer_ / (std::max)(boss_.attackStateDuration_, 0.01f), 0.0f, 1.0f);
    // 攻撃時間の82%で移動を終え、残りの間は突進終点に留まります。
    const float travelRate = SmoothStep01(std::clamp(progress / 0.82f, 0.0f, 1.0f));
    engine::Vector3 position = LerpVector3(startPosition_, endPosition_, travelRate);
    position.y += std::sin(travelRate * kPi) * 0.32f;
    boss_.SetTranslate(position);
    boss_.SetGrounded(true);
    velocity = {0.0f, 0.0f, 0.0f};
    boss_.SetRotationY(std::atan2(boss_.lockedDirection_.x, boss_.lockedDirection_.z) + kMagmaSlimeModelYawOffset);
    UpdateRushFlameVisuals(position, progress, deltaTime);

    // 粒子の発生間隔が経過し、突進が90%以下の間だけ、後方の尾と左右の飛沫を出す。
    if (boss_.effectTimer_ <= 0.0f && progress <= 0.90f) {
        const engine::Vector3 side = {boss_.lockedDirection_.z, 0.0f, -boss_.lockedDirection_.x};
        boss_.EmitDirectedPreset(attack.activeVfx.empty() ? kRushWakePreset : attack.activeVfx.c_str(),
                                 position + engine::Vector3{0.0f, 0.20f, 0.0f},
                                boss_.lockedDirection_ * -1.0f + engine::Vector3{0.0f, 0.18f, 0.0f},
                                1.25f + progress * 0.52f);
        boss_.EmitDirectedPreset(kRushSplashPreset, position + side * attack.radius * 0.56f + engine::Vector3{0.0f, 0.18f, 0.0f},
                                 side + engine::Vector3{0.0f, 0.52f, 0.0f}, 1.15f + progress * 0.38f);
        boss_.EmitDirectedPreset(kRushSplashPreset, position - side * attack.radius * 0.56f + engine::Vector3{0.0f, 0.18f, 0.0f},
                                 side * -1.0f + engine::Vector3{0.0f, 0.52f, 0.0f}, 1.15f + progress * 0.38f);
        boss_.effectTimer_ += kRushWakeInterval;
    }

    // 床用の間隔が経過し、突進が84%以下の間だけ、通過点へ残留床を置く。
    if (poolTimer_ <= 0.0f && progress <= 0.84f) {
        boss_.SpawnMagmaPool(position, (std::max)(0.82f, attack.radius * 0.46f), 2.55f);
        poolTimer_ += kRushPoolInterval;
    }

    // 標的がいて未命中なら、突進半径と標的の半径を足した水平距離で一度だけ本体ダメージを調べる。
    if (!hasHitTarget_ && boss_.GetTarget() &&
        PlanarDistance(boss_.GetTarget()->GetWorldPosition(), position) <=
            attack.radius + boss_.GetTarget()->GetCollisionRadius()) {
        boss_.DamageTargetAt(position, attack.radius + boss_.GetTarget()->GetCollisionRadius(), attack.damage,
                             {boss_.lockedDirection_.x * 12.0f, 5.2f, boss_.lockedDirection_.z * 12.0f}, attack.statusDuration,
                             attack.statusTickInterval, attack.statusTickDamage);
        hasHitTarget_ = true;
    }

    // 進行率84%に達して終点演出がまだなら、FinishRush() で衝撃と床を出して炎を解放する。
    if (progress >= 0.84f && !hasCreatedImpact_) {
        FinishRush();
    }
}

void MagmaLavaRushAttack::FinishRush() {
    // 終点の衝撃と左右の床を一回だけ作り、突進中の炎を片付ける。
    hasCreatedImpact_ = true;
    const EnemyAttackDefinition& attack = boss_.GetCurrentAttackDefinition();
    boss_.EmitDirectedPreset(attack.impactVfx.empty() ? kImpactPreset : attack.impactVfx.c_str(),
                             endPosition_ + engine::Vector3{0.0f, 0.12f, 0.0f}, {0.0f, 1.0f, 0.0f}, 1.35f);
    const engine::Vector3 side = {boss_.lockedDirection_.z, 0.0f, -boss_.lockedDirection_.x};
    boss_.SpawnMagmaPool(endPosition_, (std::max)(1.55f, attack.radius * 0.86f), 3.1f);
    boss_.SpawnMagmaPool(endPosition_ + side * attack.radius * 0.88f, attack.radius * 0.48f, 2.5f);
    boss_.SpawnMagmaPool(endPosition_ - side * attack.radius * 0.88f, attack.radius * 0.48f, 2.5f);
    boss_.EmitDirectedPreset(kRushSplashPreset, endPosition_, side + engine::Vector3{0.0f, 0.72f, 0.0f}, 1.62f);
    boss_.EmitDirectedPreset(kRushSplashPreset, endPosition_, side * -1.0f + engine::Vector3{0.0f, 0.72f, 0.0f}, 1.62f);
    ClearVisuals();
}

void MagmaLavaRushAttack::EnsureRushFlameVisuals() {
    // 突進中に必要な炎メッシュだけを遅延生成し、炎用材質の流れ方を設定する。
    for (std::size_t index = 0; index < flameVisuals_.size(); ++index) {
        // すでに作成済みの炎は再利用する。
        if (flameVisuals_[index]) {
            continue;
        }

        flameVisuals_[index] =
            boss_.CreateMagmaVisual("MagmaSlime_RushFlame_" + std::to_string(index), "Primitives/sphere", engine::MaterialType::kFire,
                              {1.0f, 0.19f, 0.018f, 0.78f}, 2.9f);
        engine::Object3D* flame = flameVisuals_[index].get();

        // 生成に失敗した枠は非表示設定や材質設定を行わず飛ばす。
        if (!flame) {
            continue;
        }

        flame->SetIsVisible(false);

        // 炎用材質のパラメーターを取得できた場合にだけ、流れと発光の初期値を設定する。
        if (engine::MeshRenderer* renderer = flame->GetMeshRenderer()) {
            // 炎材質用のバッファまで確保できている場合に初期値を反映する。
            if (engine::MeshRenderer::WaterParamForGpu* fire = renderer->GetWaterParamData()) {
                fire->effectType = 2.0f;
                fire->waveSpeed = 3.4f;
                fire->waveFrequency = 3.2f;
                fire->effectScale = 1.08f;
                fire->effectSoftness = 0.54f;
                fire->effectIntensity = 1.62f;
                fire->billboardScale = 0.92f;
                fire->effectScaleX = 1.08f;
                fire->effectScaleY = 0.86f;
            }
        }
    }
}

void MagmaLavaRushAttack::UpdateRushFlameVisuals(const engine::Vector3& position, float progress, float deltaTime) {
    // 本体の前後左右へ炎を追従させ、突進の開始と終了では明るさを弱める。
    constexpr std::array<float, 5> kSideOffsets = {-0.74f, 0.0f, 0.74f, -0.42f, 0.42f};
    constexpr std::array<float, 5> kBackOffsets = {0.20f, -0.08f, 0.20f, 0.92f, 0.92f};
    constexpr std::array<float, 5> kHeightOffsets = {0.52f, 0.70f, 0.52f, 0.36f, 0.36f};
    constexpr std::array<float, 5> kSizeMultipliers = {1.04f, 1.34f, 1.04f, 0.82f, 0.82f};
    const engine::Vector3 side = {boss_.lockedDirection_.z, 0.0f, -boss_.lockedDirection_.x};
    const float horizontalScale = (std::max)(1.0f, (std::abs(boss_.baseScale_.x) + std::abs(boss_.baseScale_.z)) * 0.5f);
    const float verticalScale = (std::max)(1.0f, std::abs(boss_.baseScale_.y));
    const float speedPulse = 1.0f + std::sin(boss_.idleTimer_ * 22.0f) * 0.08f;
    const float envelope = SmoothStep01(std::clamp(progress / 0.10f, 0.0f, 1.0f)) *
                           SmoothStep01(std::clamp((1.0f - progress) / 0.10f, 0.0f, 1.0f));

    for (std::size_t index = 0; index < flameVisuals_.size(); ++index) {
        engine::Object3D* flame = flameVisuals_[index].get();

        // 作れなかった炎の枠は位置や色を更新しない。
        if (!flame) {
            continue;
        }

        engine::Vector3 flamePosition = position;
        flamePosition = flamePosition + side * (kSideOffsets[index] * horizontalScale);
        flamePosition = flamePosition - boss_.lockedDirection_ * (kBackOffsets[index] * horizontalScale);
        flamePosition.y += kHeightOffsets[index] * verticalScale;
        const float scale = horizontalScale * kSizeMultipliers[index] * speedPulse * (0.78f + envelope * 0.44f);
        flame->SetTranslate(flamePosition);
        flame->SetScale({scale, scale * (0.88f + verticalScale * 0.08f), scale});
        flame->SetColor({
            1.0f,
            0.14f + envelope * 0.12f + static_cast<float>(index) * 0.008f,
            0.008f,
            0.52f + envelope * 0.34f,
        });
        flame->SetIsVisible(envelope > 0.01f || progress <= 0.02f);

        // 描画用のパラメーターがあれば、左右の流れと突進中の発光量を材質へ渡す。
        if (engine::MeshRenderer* renderer = flame->GetMeshRenderer()) {
            // 炎材質用のバッファを取得できた場合だけ、各メッシュの流れを更新する。
            if (engine::MeshRenderer::WaterParamForGpu* fire = renderer->GetWaterParamData()) {
                fire->flowSpeedX = kSideOffsets[index] * -0.18f;
                fire->flowSpeedY = 1.0f;
                fire->effectIntensity = 1.45f + envelope * 0.32f;
            }
        }

        flame->Update(deltaTime);
        flame->UpdateWorldMatrix(true);
    }
}

void MagmaLavaRushAttack::ClearVisuals() {
    // 次回の突進で古い炎が出現位置に残らないよう、所有するメッシュを解放する。
    for (std::unique_ptr<engine::Object3D>& flame : flameVisuals_) {
        flame.reset();
    }
}

bool MagmaLavaRushAttack::HasSpecialVisuals() const {
    return flameVisuals_[0] != nullptr;
}

void MagmaLavaRushAttack::DrawSpecialVisuals(std::uint32_t depthSrvHandle, std::uint32_t grabSrvHandle) {
    for (const std::unique_ptr<engine::Object3D>& flame : flameVisuals_) {
        // 作成済みで表示中の炎だけを、最新のカメラに合わせて描く。
        if (flame && flame->GetIsVisible()) {
            flame->RefreshRenderCameraData();
            flame->DrawFire(depthSrvHandle, grabSrvHandle);
        }
    }
}
