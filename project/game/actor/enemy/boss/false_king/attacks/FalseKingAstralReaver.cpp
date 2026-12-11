#include "game/actor/enemy/boss/false_king/EnemyFalseKingSlime.Internal.h"

#include "game/actor/enemy/boss/false_king/attacks/FalseKingAttacks.h"
#include "Easing.h"

using namespace enemyFalseKingSlimeImplementation;

namespace {
constexpr const char* kAstralReaverChargePreset = "enemy/false_king/false_king_astral_reaver_charge";

engine::Vector3 AstralReaverRimOffset(const engine::Vector3& rotation, const engine::Vector3& scale, float phase) {
    // 刃の縁のローカル円周点を回転・拡大縮小込みの方向へ変換します。
    const engine::Matrix4x4 ringMatrix = engine::Math::MakeAffineMatrix(scale, rotation, {});
    return engine::Math::TransformNormal({std::cos(phase), 0.0f, std::sin(phase)}, ringMatrix);
}

engine::Vector3 AstralReaverFlightPosition(const engine::Vector3& origin, const engine::Vector3& destination, const engine::Vector3& forward,
                                   const engine::Vector3& right, float progress, size_t index, float hitRadius) {
    // 向きの算出で進行率の前後をサンプルするため、軌道の始点と終点で範囲を止めます。
    const float t = std::clamp(progress, 0.0f, 1.0f);

    // 前半は外へ回り込み、後半で急加速して着弾点へ収束します。
    const float early = engine::Easing::SmoothStep01(t / 0.56f);
    const float late = std::clamp((t - 0.56f) / 0.44f, 0.0f, 1.0f);
    const float travel =
        t < 0.56f ? early * 0.38f : 0.38f + 0.62f * (1.0f - (1.0f - late) * (1.0f - late) * (1.0f - late));
    // 迂回の幅は中盤で大きくし、命中範囲と飛行距離に合わせて半径を制限します。
    const float orbitEnvelope = engine::Easing::SmoothStep01((t - 0.04f) / 0.22f) * (1.0f - engine::Easing::SmoothStep01((t - 0.75f) / 0.25f));
    const float dx = destination.x - origin.x;
    const float dz = destination.z - origin.z;
    const float distance = std::sqrt(dx * dx + dz * dz);
    const float orbitRadius =
        std::clamp(distance * 0.27f, (std::max)(1.2f, hitRadius * 0.7f), (std::max)(2.4f, hitRadius * 1.6f));
    const float turnDirection = index == 1 ? -1.0f : 1.0f;
    const float orbitPhase = turnDirection * (t * kTwoPi * 1.15f) + static_cast<float>(index) * 2.12f;
    // 始点から終点への移動に、左右・前後の回り込みと高さの弧を重ねます。
    engine::Vector3 position = origin + (destination - origin) * travel;
    position += right * (std::sin(orbitPhase) * orbitRadius * orbitEnvelope);
    position += forward * (std::cos(orbitPhase) * orbitRadius * orbitEnvelope * 0.33f);
    position.y +=
        std::sin(t * kPi) * (1.45f + static_cast<float>(index) * 0.27f) + std::cos(orbitPhase) * orbitEnvelope * 0.42f;
    return position;
}
} // namespace

// 固有の演出を準備してから、指定の配色と消え始める時刻で共通の詠唱を始める。
void FalseKingAstralReaver::BeginWindup(const EnemyAttackDefinition&) {
    PrepareAstralReaver();
    boss_.StartSpellChant("enemy/false_king/false_king_chant_motes", {0.82f, 0.22f, 1.0f, 1.0f}, 0.16f);
}

// 予兆段階として表示を進める。
void FalseKingAstralReaver::UpdateWindup(float deltaTime, const EnemyAttackDefinition&, float, const engine::Vector4&) {
    UpdateAstralReaver(deltaTime, false);
}

// 本体は水平移動を止め、攻撃の進行と命中判定を更新する。
void FalseKingAstralReaver::UpdateActive(float deltaTime, const engine::Vector3&, engine::Vector3& velocity) {
    velocity.x = 0.0f;
    velocity.z = 0.0f;
    UpdateAstralReaver(deltaTime, true);
}

void FalseKingAstralReaver::BeginActive() {
    // 回転刃を発動の最初へ戻し、着弾を未発生にする。
    astralReaverElapsed_ = 0.0f;
    astralReaverImpactAge_ = -1.0f;
    astralReaverDamageApplied_ = false;
}

// 次の攻撃まで表示物を残さないよう、発動が終わった時点で片付ける。
void FalseKingAstralReaver::BeginRecovery() {
    for (AstralReaverOrb& orb : astralReaverOrbs_) {
        orb.halo.reset();
        orb.blade.reset();
        orb.arc.reset();
        orb.core.reset();
    }

    for (auto& ring : astralReaverImpactRings_) {
        ring.reset();
    }
    astralReaverTargetRing_.reset();
    astralReaverImpactCore_.reset();
}

void FalseKingAstralReaver::PrepareAstralReaver() {
    // 三枚の魔法刃の発射元と着弾先を固定し、各層の EffectObject を準備します。
    const EnemyAttackDefinition& attack = boss_.GetAttackDefinition(kAstralReaverAttackId);
    // 飛行時間と命中履歴を初期化します。着弾経過が負の間は着弾演出を始めません。
    astralReaverElapsed_ = 0.0f;
    astralReaverImpactAge_ = -1.0f;
    astralReaverDamageApplied_ = false;
    // ボスの向きとモデルの大きさから、刃を体の前へ置く基準を作ります。
    const engine::Vector3 forward = NormalizePlanar(boss_.lockedDirection_);
    const engine::Vector3 right{forward.z, 0.0f, -forward.x};
    const engine::Aabb bounds = boss_.GetModelWorldAabb();
    const float casterRadius = (std::max)(boss_.baseScale_.x * 0.84f, (bounds.max.x - bounds.min.x) * 0.5f);
    const float casterHeight = (std::max)(boss_.baseScale_.y * 1.2f, bounds.max.y - bounds.min.y);
    // 各層は素材を読めたときだけ生成し、配置と表示は毎フレームの更新に任せます。
    auto makeEffect = [this](const char* path, const std::string& name) {
        auto effect = std::make_unique<engine::EffectObject3D>();
        effect->Initialize(boss_.GetObjectCommon());
        if (!effect->LoadFromJson(path))
            return std::unique_ptr<engine::EffectObject3D>{};
        effect->SetName(name);
        effect->SetIsVisible(false);
        effect->Play(10.0f);
        return effect;
    };

    for (size_t index = 0; index < astralReaverOrbs_.size(); ++index) {
        AstralReaverOrb& orb = astralReaverOrbs_[index];
        orb.halo = makeEffect(kAstralReaverCutterHaloEffect, "FalseKing_AstralReaverHalo_" + std::to_string(index));
        orb.blade = makeEffect(kAstralReaverCutterBladeEffect, "FalseKing_AstralReaverBlade_" + std::to_string(index));
        orb.arc = makeEffect(kAstralReaverCutterArcEffect, "FalseKing_AstralReaverArc_" + std::to_string(index));
        orb.core = makeEffect(kAstralReaverOrbEffect, "FalseKing_AstralReaverGlint_" + std::to_string(index));
        // 刃の出発点と到着点を左右にずらし、三枚が同じ軌道を通らないようにします。
        const float lateral = static_cast<float>(index) - 1.0f;
        orb.origin = boss_.GetWorldPosition() + forward * (casterRadius + 0.7f) + right * (lateral * 0.82f) +
                     engine::Vector3{0.0f, casterHeight * (0.57f + 0.13f * static_cast<float>(index % 2)), 0.0f};
        orb.destination =
            boss_.lockedTargetPosition_ + right * (lateral * attack.radius * 0.10f) + engine::Vector3{0.0f, 1.05f, 0.0f};

        // Editorの攻撃継続時間に合わせ、軌道と着弾の順番を維持します。
        orb.launchDelay = attack.activeDuration * static_cast<float>(index) * 0.072f;
        orb.flightDuration = attack.activeDuration * (0.678f + static_cast<float>(index) * 0.028f);
        orb.trailTimer = 0.0f;
    }

    // 着弾範囲の予兆と、全刃到着後に広がる衝撃の素材を、飛ぶ刃とは別に用意します。
    astralReaverTargetRing_ = makeEffect(kAstralReaverRingEffect, "FalseKing_AstralReaverTarget");
    astralReaverImpactCore_ = makeEffect(kAstralReaverOrbEffect, "FalseKing_AstralReaverImpactCore");

    for (size_t index = 0; index < astralReaverImpactRings_.size(); ++index) {
        astralReaverImpactRings_[index] =
            makeEffect(kAstralReaverRingEffect, "FalseKing_AstralReaverImpactRing_" + std::to_string(index));
    }
}

void FalseKingAstralReaver::UpdateAstralReaver(float deltaTime, bool active) {
    // 詠唱中の組み立てと発射後の軌道を同じ刃の配列で評価します。
    const EnemyAttackDefinition& attack = boss_.GetAttackDefinition(kAstralReaverAttackId);
    const engine::Vector3 forward = NormalizePlanar(boss_.lockedDirection_);
    const engine::Vector3 right{forward.z, 0.0f, -forward.x};
    const float yaw = std::atan2(forward.x, forward.z);
    const float finalArrival = astralReaverOrbs_.back().launchDelay + astralReaverOrbs_.back().flightDuration;
    // 汎用の予兆を消し、この技専用のリングで範囲を表示します。最後の刃の到着に合わせて薄くします。
    boss_.HideAttackTelegraph();
    const float windupProgress =
        active ? 1.0f : 1.0f - std::clamp(boss_.attackTimer_ / (std::max)(boss_.attackStateDuration_, 0.001f), 0.0f, 1.0f);
    if (astralReaverTargetRing_) {
        astralReaverTargetRing_->Update(deltaTime);
        const float fade = active ? std::clamp((finalArrival - astralReaverElapsed_) * 2.0f, 0.0f, 1.0f)
                                  : std::clamp(windupProgress * 2.4f, 0.0f, 1.0f);
        astralReaverTargetRing_->SetIsVisible(fade > 0.01f);
        astralReaverTargetRing_->SetTranslate(boss_.lockedTargetPosition_ + engine::Vector3{0.0f, 0.10f, 0.0f});
        astralReaverTargetRing_->SetRotation({0.0f, boss_.idleTimer_ * 0.55f, 0.0f});
        astralReaverTargetRing_->SetScale({attack.radius, 1.0f, attack.radius});
        astralReaverTargetRing_->SetColor({0.80f, 0.25f, 1.0f, fade * 0.58f});
        astralReaverTargetRing_->UpdateLocalMatrix();
        astralReaverTargetRing_->UpdateWorldMatrix();
    }

    // 詠唱中は発射元で刃と発光を組み立て、飛行時間と着弾判定は進めません。
    if (!active) {
        for (size_t index = 0; index < astralReaverOrbs_.size(); ++index) {
            AstralReaverOrb& orb = astralReaverOrbs_[index];

            // 発射直前に輪郭を組み立て、詠唱中の術式を隠さないようにします。
            const float assembly = std::clamp((windupProgress - 0.66f) / 0.34f, 0.0f, 1.0f);
            const float size = 0.42f + assembly * 0.58f;
            const float phase = boss_.idleTimer_ * 5.2f + static_cast<float>(index) * 1.8f;
            const engine::Vector3 rotation{1.06f, yaw, 0.20f + std::sin(phase) * 0.13f};
            const engine::Vector3 haloRotation{rotation.x - 0.16f, rotation.y - 0.08f, rotation.z - 0.14f};
            const engine::Vector3 arcRotation{rotation.x + 0.13f, rotation.y, rotation.z + phase * 0.65f};
            const float rimPhase = phase * 2.7f;
            const engine::Vector3 glintOffset = AstralReaverRimOffset(rotation, {1.45f * size, 1.0f, 0.98f * size}, rimPhase);
            PlaceMagicLayer(orb.halo.get(), deltaTime, assembly > 0.01f, orb.origin, haloRotation,
                            {1.65f * size, size, 1.12f * size}, {0.78f, 0.18f, 1.0f, assembly * 0.44f});
            PlaceMagicLayer(orb.blade.get(), deltaTime, assembly > 0.01f, orb.origin, rotation,
                            {1.45f * size, size, 0.98f * size}, {1.0f, 0.75f, 1.0f, assembly * 0.72f});
            PlaceMagicLayer(orb.arc.get(), deltaTime, assembly > 0.01f, orb.origin, arcRotation,
                            {1.82f * size, size, 1.20f * size}, {1.0f, 0.38f, 1.0f, assembly * 0.62f});
            PlaceMagicLayer(orb.core.get(), deltaTime, assembly > 0.01f, orb.origin + glintOffset, {},
                            {0.24f * size, 0.24f * size, 0.24f * size}, {1.0f, 0.88f, 1.0f, assembly * 0.96f});
            // 組み立てが見え始めた後に吸い込みの時計を進め、間隔を過ぎた刃から粒子を出す。
            if (assembly > 0.08f) {
                orb.trailTimer -= deltaTime;

                if (orb.trailTimer <= 0.0f) {
                    // 外側の光を回転する刃先へ吸い込み、発射前に密度を上げます。
                    const engine::Vector3 outerOffset =
                        AstralReaverRimOffset(rotation, {2.10f * size, 1.0f, 1.42f * size}, rimPhase + 0.34f);
                    boss_.EmitDirectedPreset(kAstralReaverChargePreset, orb.origin + outerOffset, glintOffset - outerOffset,
                                       1.0f + assembly * 0.35f);
                    orb.trailTimer = 0.045f;
                }
            } else {
                orb.trailTimer = 0.0f;
            }
        }

        return;
    }

    // 実行に入ってからの時間を進め、各刃の発射待ちを引いて軌道上の位置を求めます。
    astralReaverElapsed_ += deltaTime;

    for (size_t index = 0; index < astralReaverOrbs_.size(); ++index) {
        AstralReaverOrb& orb = astralReaverOrbs_[index];
        const float t = std::clamp((astralReaverElapsed_ - orb.launchDelay) / orb.flightDuration, 0.0f, 1.0f);
        // 前後にずらす0.012は秒ではなく飛行区間の1.2%です。二点の差から曲線の接線を近似します。
        const engine::Vector3 previousPosition =
            AstralReaverFlightPosition(orb.origin, orb.destination, forward, right, t - 0.012f, index, attack.radius);
        const engine::Vector3 nextPosition =
            AstralReaverFlightPosition(orb.origin, orb.destination, forward, right, t + 0.012f, index, attack.radius);
        engine::Vector3 position =
            AstralReaverFlightPosition(orb.origin, orb.destination, forward, right, t, index, attack.radius);
        if (t >= 1.0f && astralReaverImpactAge_ < 0.0f) {
            // 先着した輪は急に位置を飛ばさず、標的の周囲へ回り込みます。
            const float orbit = astralReaverElapsed_ * 8.0f + static_cast<float>(index) * 2.1f;
            const engine::Vector3 orbitPosition = boss_.lockedTargetPosition_ + right * (std::cos(orbit) * 0.72f) +
                                          forward * (std::sin(orbit) * 0.72f) + engine::Vector3{0.0f, 1.15f, 0.0f};
            const float holdAge = astralReaverElapsed_ - orb.launchDelay - orb.flightDuration;
            const float blend = engine::Easing::SmoothStep01(holdAge / 0.14f);
            position = position + (orbitPosition - position) * blend;
        }

        // 発射前は隠し、着弾後は刃を消します。軌道の前後二点から飛行中の向きを求めます。
        const bool visible = astralReaverElapsed_ >= orb.launchDelay && astralReaverImpactAge_ < 0.20f;
        const float fade =
            astralReaverImpactAge_ < 0.0f ? 1.0f : std::clamp(1.0f - astralReaverImpactAge_ / 0.20f, 0.0f, 1.0f);
        const float phase = astralReaverElapsed_ * 12.0f + static_cast<float>(index) * 1.8f;
        const engine::Vector3 pathTangent = nextPosition - previousPosition;
        // 前後の点の水平距離がほぼゼロなら向きを算出できないため、攻撃開始時のヨーを使います。
        const float pathYaw = pathTangent.x * pathTangent.x + pathTangent.z * pathTangent.z > 0.0001f
                                  ? std::atan2(pathTangent.x, pathTangent.z)
                                  : yaw;
        const engine::Vector3 rotation{1.06f + std::sin(phase * 0.50f) * 0.10f, pathYaw, 0.20f + std::sin(phase) * 0.20f};
        const engine::Vector3 haloRotation{rotation.x - 0.16f, rotation.y - 0.08f, rotation.z - 0.14f};
        const engine::Vector3 arcRotation{rotation.x + 0.13f, rotation.y, rotation.z + phase * 0.75f};
        const float rimPhase = phase * 1.4f;
        const engine::Vector3 glintOffset = AstralReaverRimOffset(rotation, {1.45f, 1.0f, 0.98f}, rimPhase);
        PlaceMagicLayer(orb.halo.get(), deltaTime, visible, position, haloRotation, {1.65f, 1.0f, 1.12f},
                        {0.78f, 0.18f, 1.0f, fade * 0.44f});
        PlaceMagicLayer(orb.blade.get(), deltaTime, visible, position, rotation, {1.45f, 1.0f, 0.98f},
                        {1.0f, 0.75f, 1.0f, fade * 0.78f});
        PlaceMagicLayer(orb.arc.get(), deltaTime, visible, position, arcRotation, {1.82f, 1.0f, 1.20f},
                        {1.0f, 0.38f, 1.0f, fade * 0.66f});
        PlaceMagicLayer(orb.core.get(), deltaTime, visible, position + glintOffset, {}, {0.24f, 0.24f, 0.24f},
                        {1.0f, 0.88f, 1.0f, fade * 0.98f});
        orb.trailTimer -= deltaTime;

        // 発射済みでまだ接地していない刃だけ、残光の間隔を満たしたときに発生させる。
        if (astralReaverElapsed_ >= orb.launchDelay && t < 1.0f && orb.trailTimer <= 0.0f) {
            // 刃先から後方へ光跡を残し、輪が一つの流れとして見えるようにします。
            const engine::Vector3 trailDirection = previousPosition - nextPosition;
            boss_.EmitDirectedPreset(kAstralReaverTrailPreset, position + glintOffset, trailDirection, 1.0f);
            boss_.EmitDirectedPreset(kAstralReaverTrailPreset, position - glintOffset, trailDirection, 0.70f);
            const engine::Vector3 tangent =
                AstralReaverRimOffset(rotation, {1.45f, 1.0f, 0.98f}, rimPhase + 0.28f) - glintOffset;
            boss_.EmitDirectedPreset(kAstralReaverChargePreset, position + glintOffset, tangent, 1.4f);
            orb.trailTimer = 0.045f;
        }
    }

    // 最後の刃が到着した時点で一度だけ範囲ダメージを出し、衝撃演出の時計を開始します。
    if (!astralReaverDamageApplied_ && astralReaverElapsed_ >= finalArrival) {
        astralReaverDamageApplied_ = true;
        astralReaverImpactAge_ = 0.0f;
        boss_.DamageTargetAt(boss_.lockedTargetPosition_, attack.radius, 3.2f, attack.damage, DamageType::kPhysical,
                       boss_.lockedDirection_ * 4.0f + engine::Vector3{0.0f, 2.2f, 0.0f});
        boss_.EmitPreset(kAstralReaverImpactPreset, boss_.lockedTargetPosition_ + engine::Vector3{0.0f, 1.1f, 0.0f});
    }

    // 未着弾の間は、衝撃の芯とリングを更新する段階へ進みません。
    if (astralReaverImpactAge_ < 0.0f)
        return;
    astralReaverImpactAge_ += deltaTime;
    const float fade = std::clamp(1.0f - astralReaverImpactAge_ / 0.72f, 0.0f, 1.0f);

    // 着弾点で中央の光を広げながら薄くします。
    if (astralReaverImpactCore_) {
        astralReaverImpactCore_->Update(deltaTime);
        astralReaverImpactCore_->SetIsVisible(fade > 0.01f);
        astralReaverImpactCore_->SetTranslate(boss_.lockedTargetPosition_ + engine::Vector3{0.0f, 1.0f, 0.0f});
        const float size = 0.45f + astralReaverImpactAge_ * 2.8f;
        astralReaverImpactCore_->SetScale({size, size, size});
        astralReaverImpactCore_->SetColor({0.92f, 0.68f, 1.0f, fade * 0.64f});
        astralReaverImpactCore_->UpdateLocalMatrix();
        astralReaverImpactCore_->UpdateWorldMatrix();
    }

    // リングは互いに角度を変え、各リングの開始をずらして立体的に広げます。
    for (size_t index = 0; index < astralReaverImpactRings_.size(); ++index) {
        auto& ring = astralReaverImpactRings_[index];
        // 素材が用意できた衝撃輪だけ、各層の開始時刻と拡大を計算する。
        if (!ring)
            continue;
        ring->Update(deltaTime);
        const float ringAge = astralReaverImpactAge_ - static_cast<float>(index) * 0.065f;
        ring->SetIsVisible(ringAge >= 0.0f && fade > 0.01f);
        ring->SetTranslate(boss_.lockedTargetPosition_ + engine::Vector3{0.0f, 1.0f, 0.0f});
        const float angle = static_cast<float>(index) * (kPi / 3.0f);
        ring->SetRotation({angle + ringAge * 1.8f, ringAge * 2.4f + static_cast<float>(index) * 1.9f, angle * 0.7f});
        const float size = (0.65f + (std::max)(ringAge, 0.0f) * 4.6f) * (0.82f + static_cast<float>(index) * 0.16f);
        ring->SetScale({size, size, size});
        ring->SetColor({0.76f, 0.24f, 1.0f, fade * 0.68f});
        ring->UpdateLocalMatrix();
        ring->UpdateWorldMatrix();
    }
}
