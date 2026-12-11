#include "game/actor/enemy/boss/prism/EnemyPrismSlime.Internal.h"
#include "game/actor/enemy/boss/prism/attacks/PrismAttackSet.h"

#include <cstdint>
#include "game/actor/enemy/boss/core/BossChantVisual.h"
#include "game/system/scene/SceneGameplayAccess.h"

using namespace enemyPrismSlimeImplementation;

std::unique_ptr<engine::Object3D> EnemyPrismSlime::CreatePrismSpikeObject(std::int32_t index) const {
    // 棘と晶槍で同じモデルと材質を使う。技ごとの当たり判定と姿勢は呼び出し元で設定する。
    // 3D共通基盤がなければ表示用モデルを初期化できないため、空を返す。
    if (!GetObjectCommon()) {
        return nullptr;
    }

    // 表示専用として初期化し、通常のオブジェクト衝突から外す。
    auto spike = std::make_unique<engine::Object3D>();
    spike->Initialize(GetObjectCommon());
    spike->SetName("PrismSpike_" + std::to_string(index));
    spike->SetClassName("EnemyVisualPart");
    spike->SetModel("Effects/prism_crystal_spike");
    spike->SetColliderType(engine::ColliderType::kNone);
    spike->SetCollisionAttribute(0);
    spike->SetCollisionMask(0);
    spike->SetMaterialType(engine::MaterialType::kPrismCrystal);

    // 連番で色を変える。反射と発光は棘・晶槍で揃える。
    constexpr std::array<engine::Vector4, 3> kCrystalTints = {
        engine::Vector4{0.34f, 0.20f, 0.74f, 1.0f},
        engine::Vector4{0.20f, 0.43f, 0.78f, 1.0f},
        engine::Vector4{0.66f, 0.22f, 0.70f, 1.0f},
    };

    spike->SetColor(kCrystalTints[static_cast<std::size_t>(index) % kCrystalTints.size()]);
    spike->SetMetallic(0.94f);
    spike->SetRoughness(0.11f);
    spike->SetEnableEnvMap(true);
    spike->SetEnvIntensity(1.12f);
    spike->SetEmissive(0.96f);
    spike->SetBlendMode(engine::BlendMode::kNone);
    return spike;
}

// 発生済みの攻撃とボスが所有する表示・召喚個体の寿命を更新する。
void EnemyPrismSlime::UpdatePrismSpikeVisuals(float deltaTime) {
    // 棘ごとの経過秒数に合わせて、隆起・待機・破砕を順に進める。
    auto spike = prismSpikeVisuals_.begin();

    while (spike != prismSpikeVisuals_.end()) {
        spike->age += (std::max)(deltaTime, 0.0f);

        engine::Vector3 scale = spike->fullScale;
        engine::Vector3 position = spike->groundPosition;

        // 隆起中は足元が地表へ届くまで高さと幅を増やす。
        if (spike->age < kPrismSpikeRiseDuration) {
            const float progress = SmoothStep01(spike->age / kPrismSpikeRiseDuration);
            const float overshoot = std::sin(progress * kPi) * 0.12f;
            scale.x *= std::lerp(0.42f, 1.0f, progress);
            scale.y *= (std::max)(0.015f, progress + overshoot);
            scale.z *= std::lerp(0.42f, 1.0f, progress);
            position.y -= (1.0f - progress) * 0.24f;
        } else if (spike->age < kPrismSpikeRiseDuration + kPrismSpikeHoldDuration) {
            // 伸び切った棘は輪郭をわずかに揺らし、設置中の状態を見せる。
            const float shimmer = std::sin((spike->age - kPrismSpikeRiseDuration) * 13.0f) * 0.012f;
            scale.x *= 1.0f + shimmer;
            scale.z *= 1.0f - shimmer;
        } else {
            // 壊れる直前に少し膨らませ、破砕の動きにつなぐ。
            const float fractureTime = spike->age - kPrismSpikeRiseDuration - kPrismSpikeHoldDuration;
            const float fracture = SmoothStep01(fractureTime / kPrismSpikeFractureDuration);
            const float tension = std::sin(fracture * kPi);
            scale.x *= 1.0f + tension * 0.075f;
            scale.y *= 1.0f + tension * 0.035f;
            scale.z *= 1.0f + tension * 0.075f;
            position.y += tension * 0.035f;
        }

        spike->object->SetTranslate(position);
        spike->object->SetScale(scale);
        spike->object->Update(deltaTime);

        // このObject3dはSceneの所有物ではないため、通常の一括GPU更新対象に含まれません。
        spike->object->UpdateWorldMatrix(true);

        // 最終姿勢を反映したら、破片を出して棘を一覧から取り除く。
        if (spike->age >= kPrismSpikeLifetime) {
            SpawnPrismSpikeShatter(*spike);
            spike = prismSpikeVisuals_.erase(spike);
        } else {
            // 寿命内の棘は残し、次の要素へ進む。
            ++spike;
        }
    }
}

// 棘の地面と高さを基準に、破砕時の粒子・破片・地面の閃光を出す。
void EnemyPrismSlime::SpawnPrismSpikeShatter(const PrismSpikeVisual& spike) {
    const bool isMainSpike = spike.index == static_cast<std::int32_t>(prismSpikePositions_.size()) - 1;
    const engine::Vector3 burstPosition = spike.groundPosition + engine::Vector3{
                                                             0.0f,
                                                             spike.fullScale.y * 1.18f,
                                                             0.0f,
                                                         };

    // 主棘と3本ごとに破砕演出を出す。破片と地面の閃光は対応する管理クラスがある場合だけ生成する。
    const bool showShatter = isMainSpike || spike.index % 3 == 0;

    if (showShatter && engine::DebrisEffectManager::GetInstance()) {
        engine::DebrisEffectManager* debris = engine::DebrisEffectManager::GetInstance();
        debris->SpawnOnGround(kPrismSpikeShatterDebrisPreset, burstPosition, spike.groundPosition.y + 0.02f);

        // 主棘だけは高い位置にも破片を足し、大きな結晶が割れたことを示す。
        if (isMainSpike) {
            debris->SpawnOnGround(kPrismSpikeShatterDebrisPreset,
                                  burstPosition + engine::Vector3{0.0f, spike.fullScale.y * 0.82f, 0.0f},
                                  spike.groundPosition.y + 0.02f);
        }
    }

    // 粒子も破砕演出の対象にだけ出す。
    if (showShatter) {
        EmitDirectedPreset(kPrismSpikeBurstPreset, burstPosition, {0.0f, 1.0f, 0.0f}, isMainSpike ? 1.34f : 0.92f);
    }

    if (showShatter && engine::MeshEffectManager::GetInstance()) {
        engine::MeshEffectManager* effects = engine::MeshEffectManager::GetInstance();
        const float groundFlashScale = isMainSpike ? 1.28f : 0.78f;
        effects->SpawnEffectAt(kPrismSpikeGroundEffect, spike.groundPosition + engine::Vector3{0.0f, 0.05f, 0.0f},
                               {0.0f, spike.age * 0.71f, 0.0f}, {groundFlashScale, 1.0f, groundFlashScale});
    }
}

std::unique_ptr<engine::EffectObject3D> EnemyPrismSlime::CreateCrystalCircleEffect(bool glow) const {
    // 同じ JSON を通常層と加算発光層で使い、後段で別々の透明度を制御する。
    // 3D共通基盤がなければ通常層も加算層も作れない。
    if (!GetObjectCommon()) {
        return nullptr;
    }

    auto effect = std::make_unique<engine::EffectObject3D>();
    effect->Initialize(GetObjectCommon());

    // 共通の魔法陣データを読めなければ、初期化途中の部品は返さない。
    if (!effect->LoadFromJson(kPrismCrystalLanceCircleEffect)) {
        return nullptr;
    }

    effect->SetName(glow ? "PrismCrystalCircleGlow" : "PrismCrystalCircle");

    // 発光層だけを加算合成とし、色は画像から取らない。
    if (glow) {
        effect->SetBlendMode(engine::BlendMode::kAdd);
        effect->SetUseTextureColor(false);
    }

    effect->SetRevealProgress(0.0f);
    effect->SetColor({0.92f, 0.97f, 1.0f, 0.0f});
    return effect;
}

std::unique_ptr<engine::EffectObject3D> EnemyPrismSlime::CreateSpellEffect(const char* path) const {
    // 演出データの再生状態だけ準備し、実際の表示時刻は攻撃状態が決める。
    // 3D共通基盤がなければ演出用オブジェクトを作れない。
    if (!GetObjectCommon()) {
        return nullptr;
    }

    auto effect = std::make_unique<engine::EffectObject3D>();
    effect->Initialize(GetObjectCommon());

    // 指定したJSONを読めなければ、準備中の演出を破棄する。
    if (!effect->LoadFromJson(path)) {
        return nullptr;
    }

    // 演出は再生状態に入れて隠し、攻撃側で表示を切り替える。
    effect->Play(10.0f);
    effect->SetIsVisible(false);
    return effect;
}

void EnemyPrismSlime::UpdatePrismSpikeSectorVisual(float deltaTime) {
    // 結晶棘の予備動作・実行中だけ描く。他の技または段階では作成済みの面、弧、境界線を隠す。
    if (currentAttack_ != AttackKind::kPrismSpikes ||
        (attackState_ != AttackState::kWindup && attackState_ != AttackState::kActive)) {
        if (prismSpikeSector_)
            prismSpikeSector_->SetIsVisible(false);
        for (auto& sigil : prismSpikeSigil_)
            if (sigil)
                sigil->SetIsVisible(false);
        return;
    }

    const bool windup = attackState_ == AttackState::kWindup;
    const float progress =
        windup ? 1.0f - std::clamp(attackTimer_ / (std::max)(attackStateDuration_, 0.001f), 0.0f, 1.0f) : 1.0f;
    const float fade = windup ? 1.0f : 0.48f + 0.52f * SmoothStep01(std::clamp(attackTimer_ / 0.24f, 0.0f, 1.0f));
    const float yaw = std::atan2(lockedDirection_.x, lockedDirection_.z);
    const float extent = GetCurrentAttackDefinition().maxRange;

    // 扇形の面があれば、詠唱時の描き上がりと発動後の減光を表示へ反映する。
    if (prismSpikeSector_) {
        prismSpikeSector_->Update(deltaTime);
        prismSpikeSector_->SetIsVisible(progress > 0.01f && fade > 0.01f);
        prismSpikeSector_->SetTranslate(prismSpellOrigin_ + engine::Vector3{0.0f, 0.045f, 0.0f});
        prismSpikeSector_->SetRotation({0.0f, yaw, 0.0f});
        prismSpikeSector_->SetScale({extent, 1.0f, extent});
        prismSpikeSector_->SetColor({0.32f, 0.68f, 1.0f, fade * (0.12f + progress * 0.18f)});
        prismSpikeSector_->UpdateLocalMatrix();
        prismSpikeSector_->UpdateWorldMatrix();
    }

    const float halfAngle =
        std::asin(std::clamp(GetCurrentAttackDefinition().radius / (std::max)(extent, 0.1f), 0.0f, 0.95f));
    for (std::size_t index = 0; index < prismSpikeSigil_.size(); ++index) {
        auto& sigil = prismSpikeSigil_[index];
        // 未作成の弧や境界線は更新しない。
        if (!sigil)
            continue;
        sigil->Update(deltaTime);
        const float assembly =
            SmoothStep01(std::clamp((progress - static_cast<float>(index) * 0.08f) / 0.60f, 0.0f, 1.0f));
        // 先頭2枚は近距離に置き、両端の2枚だけ基準の向きから左右に開く。
        float distanceScale = 1.0f;
        float rotationOffset = 0.0f;
        if (index == 0) {
            distanceScale = 0.38f;
        } else if (index == 1) {
            distanceScale = 0.68f;
        } else if (index == 3) {
            rotationOffset = -halfAngle;
        } else if (index == 4) {
            rotationOffset = halfAngle;
        }
        const float distance = extent * distanceScale;
        const float rotation = yaw + rotationOffset;
        sigil->SetIsVisible(assembly > 0.01f && fade > 0.01f);
        sigil->SetTranslate(prismSpellOrigin_ + engine::Vector3{0.0f, 0.072f + static_cast<float>(index) * 0.002f, 0.0f});
        sigil->SetRotation({0.0f, rotation, 0.0f});
        sigil->SetScale({distance, 1.0f, distance});
        sigil->SetColor({0.47f, 0.86f, 1.0f, assembly * fade * (index == 2 ? 0.80f : 0.55f)});
        sigil->SetIntensity(1.65f);
        sigil->UpdateLocalMatrix();
        sigil->UpdateWorldMatrix();
    }
}

void EnemyPrismSlime::UpdateWindSpellVisual(float deltaTime) {
    // 竜巻は風の予備動作と実行中だけ更新する。対象外の段階では生成済みの陣・内層・外層を隠す。
    if (currentAttack_ != AttackKind::kWindWave ||
        (attackState_ != AttackState::kWindup && attackState_ != AttackState::kActive)) {
        for (WindVortexVisual& vortex : windVortices_) {
            if (vortex.circle)
                vortex.circle->SetIsVisible(false);
            if (vortex.circleGlow)
                vortex.circleGlow->SetIsVisible(false);
            for (auto& effect : vortex.outer)
                if (effect)
                    effect->SetIsVisible(false);
            for (auto& effect : vortex.inner)
                if (effect)
                    effect->SetIsVisible(false);
        }

        return;
    }

    const bool assembling = attackState_ == AttackState::kWindup;
    const float progress =
        assembling ? 1.0f - std::clamp(attackTimer_ / (std::max)(attackStateDuration_, 0.001f), 0.0f, 1.0f) : 1.0f;
    const float fade = assembling ? 1.0f : 0.55f + 0.45f * SmoothStep01(std::clamp(attackTimer_ / 0.26f, 0.0f, 1.0f));

    for (std::size_t vortexIndex = 0; vortexIndex < windVortices_.size(); ++vortexIndex) {
        WindVortexVisual& vortex = windVortices_[vortexIndex];
        const bool primary = vortexIndex == 0;
        const float delayedProgress =
            std::clamp((progress - static_cast<float>(vortexIndex) * 0.11f) / 0.78f, 0.0f, 1.0f);
        const float reveal = SmoothStep01(delayedProgress);
        const float circleRadius = GetCurrentAttackDefinition().radius * (primary ? 1.0f : 0.72f);

        // 陣は召喚地点に固定し、移動する竜巻とは別の存在として見せます。
        const engine::Vector3 circlePosition = vortex.origin;
        auto updateCircle = [&](std::unique_ptr<engine::EffectObject3D>& circle, bool glow) {
            // 通常層と発光層はそれぞれ、作成済みの場合だけ召喚位置に置く。
            if (!circle)
                return;
            circle->Update(deltaTime);
            circle->SetRevealProgress(reveal);
            circle->SetIsVisible(reveal > 0.01f);
            circle->SetTranslate(circlePosition + engine::Vector3{0.0f, glow ? 0.077f : 0.065f, 0.0f});
            circle->SetRotation({0.0f, idleTimer_ * (glow ? -0.70f : 0.46f), 0.0f});
            const float radius = circleRadius * (0.72f + reveal * 0.28f);
            circle->SetScale({radius, 1.0f, radius});
            circle->SetColor(glow ? engine::Vector4{0.45f, 1.0f, 0.78f, reveal * fade * 0.24f}
                                  : engine::Vector4{0.88f, 1.0f, 0.94f, reveal * fade * 0.78f});
            circle->UpdateLocalMatrix();
            circle->UpdateWorldMatrix();
        };

        updateCircle(vortex.circle, false);
        updateCircle(vortex.circleGlow, true);

        // 詠唱中は地面の魔法陣だけを描き、竜巻本体の層は発動後に順次開く。
        if (assembling)
            continue;
        const float localAge = windTornadoAge_ - static_cast<float>(vortexIndex) * 0.15f;
        const float appear = SmoothStep01(std::clamp(localAge / 0.26f, 0.0f, 1.0f));

        // 生成済みの外層を高さの異なる帯として重ね、発生後は渦の中心に追従させる。
        for (std::size_t layer = 0; layer < vortex.outer.size(); ++layer) {
            auto& effect = vortex.outer[layer];
            if (!effect)
                continue;
            effect->Update(deltaTime);
            effect->SetIsVisible(appear > 0.01f);
            const float height = (primary ? 0.42f : 0.32f) + static_cast<float>(layer) * (primary ? 1.42f : 1.08f);
            const float radius =
                (primary ? 1.18f + static_cast<float>(layer) * 0.74f : 0.86f + static_cast<float>(layer) * 0.49f) *
                appear;
            effect->SetTranslate(vortex.position + engine::Vector3{0.0f, height, 0.0f});
            effect->SetRotation(
                {0.0f, localAge * (primary ? 14.0f : -16.0f) + static_cast<float>(layer) * 1.65f, 0.0f});
            effect->SetScale({radius, primary ? 2.2f : 1.8f, radius});
            effect->SetColor({0.74f, 1.0f, 0.92f, fade * appear * 0.72f});
            effect->UpdateLocalMatrix();
            effect->UpdateWorldMatrix();
        }

        // 生成済みの内層は色と回転速度を変え、外層と区別する。
        for (auto& effect : vortex.inner) {
            if (!effect)
                continue;
            effect->Update(deltaTime);
            effect->SetIsVisible(appear > 0.01f);
            effect->SetTranslate(vortex.position + engine::Vector3{0.0f, primary ? 2.90f : 2.15f, 0.0f});
            effect->SetRotation({0.0f, -localAge * 20.0f + static_cast<float>(vortexIndex) * 1.4f, 0.0f});
            const float radius = (primary ? 2.62f : 1.78f) * appear;
            effect->SetScale({radius, primary ? 3.4f : 2.6f, radius});
            effect->SetColor({0.38f, 0.86f, 1.0f, fade * appear * 0.60f});
            effect->UpdateLocalMatrix();
            effect->UpdateWorldMatrix();
        }
    }
}

engine::Vector3 EnemyPrismSlime::GetChantSigilCenter() const {
    // 詠唱の印を本体の前方に置き、攻撃先の予告とは区別する。
    return GetWorldPosition() + lockedDirection_ * std::clamp(baseScale_.x * 1.75f, 1.7f, 2.8f) +
           engine::Vector3{0.0f, baseScale_.y * 0.55f + 1.05f, 0.0f};
}

void EnemyPrismSlime::UpdateChantSigilVisual(float deltaTime) {
    // 攻撃状態から詠唱共通部品の進行率を作り、見た目を本体に追従させる。
    // 共通詠唱部品が生成されていなければ、攻撃状態から表示値を組み立てる必要はない。
    if (!chantVisual_) {
        return;
    }

    BossChantFrame frame;
    frame.casterPosition = GetWorldPosition();
    frame.groundPosition = FindGroundPoint(frame.casterPosition);
    const engine::Aabb bodyBounds = GetModelWorldAabb();
    frame.casterRadius = (std::max)({(bodyBounds.max.x - bodyBounds.min.x) * 0.5f,
                                     (bodyBounds.max.z - bodyBounds.min.z) * 0.5f, baseScale_.x * 0.84f});
    frame.casterHeight = (std::max)(bodyBounds.max.y - bodyBounds.min.y, baseScale_.y * 1.20f);
    frame.sigilCenter = GetChantSigilCenter();
    frame.forward = lockedDirection_;
    frame.casting = attackState_ == AttackState::kWindup;
    frame.releasing = attackState_ == AttackState::kActive;
    frame.windupProgress =
        frame.casting ? 1.0f - std::clamp(attackTimer_ / (std::max)(attackStateDuration_, 0.001f), 0.0f, 1.0f) : 1.0f;
    frame.activeElapsed = frame.releasing ? (std::max)(0.0f, attackStateDuration_ - attackTimer_) : 0.0f;
    frame.time = idleTimer_;
    frame.deltaTime = deltaTime;
    chantVisual_->Update(frame);
}

void EnemyPrismSlime::UpdateCrystalCircleVisual(float deltaTime) {
    // 陣の通常層を作れなければ発光層も進めず、晶槍の予兆・実行中だけ表示する。
    if (!crystalCircle_) {
        return;
    }

    // 晶槍の予備動作・実行中以外では、通常層と作成済みの加算層を隠す。
    if (currentAttack_ != AttackKind::kCrystalLanceVolley ||
        (attackState_ != AttackState::kWindup && attackState_ != AttackState::kActive)) {
        crystalCircle_->SetIsVisible(false);

        if (crystalCircleGlow_) {
            crystalCircleGlow_->SetIsVisible(false);
        }

        return;
    }

    const bool assembling = attackState_ == AttackState::kWindup;
    const float windupProgress =
        assembling ? 1.0f - std::clamp(attackTimer_ / (std::max)(attackStateDuration_, 0.001f), 0.0f, 1.0f) : 1.0f;

    // 予備動作で描き上げ、発射後の余光を短く残します。
    const float assembly = SmoothStep01(std::clamp((windupProgress - 0.04f) / 0.84f, 0.0f, 1.0f));
    const float activeElapsed = assembling ? 0.0f : (std::max)(0.0f, attackStateDuration_ - attackTimer_);
    const float fade = assembling ? 1.0f : 1.0f - SmoothStep01(std::clamp(activeElapsed / 0.32f, 0.0f, 1.0f));

    // 本体足元の地面を取り直し、陣を水平に置く。
    crystalCircle_->Update(deltaTime);
    crystalCircle_->SetRevealProgress(assembly);
    crystalCircle_->SetIsVisible(fade > 0.01f && assembly > 0.001f);
    const engine::Vector3 ground = FindGroundPoint(GetWorldPosition());
    const float radiusScale = std::clamp(baseScale_.x * 1.45f, 1.8f, 3.1f);
    const float completionPulse = SmoothStep01(std::clamp((windupProgress - 0.82f) / 0.18f, 0.0f, 1.0f));
    crystalCircle_->SetTranslate(ground + engine::Vector3{0.0f, 0.08f, 0.0f});
    crystalCircle_->SetRotation({0.0f, idleTimer_ * 0.11f, 0.0f});
    crystalCircle_->SetScale(
        {radiusScale * (0.91f + assembly * 0.09f), 1.0f, radiusScale * (0.91f + assembly * 0.09f)});
    crystalCircle_->SetColor({0.92f, 0.97f, 1.0f, (0.35f + assembly * 0.40f + completionPulse * 0.15f) * fade});
    crystalCircle_->UpdateLocalMatrix();
    crystalCircle_->UpdateWorldMatrix();

    // 加算層があれば通常層より上へ置き、描き上がりが24%を超えてから発光させる。
    if (crystalCircleGlow_) {
        crystalCircleGlow_->Update(deltaTime);
        crystalCircleGlow_->SetRevealProgress(assembly);
        crystalCircleGlow_->SetIsVisible(fade > 0.01f && assembly > 0.24f);
        crystalCircleGlow_->SetTranslate(ground + engine::Vector3{0.0f, 0.092f, 0.0f});
        crystalCircleGlow_->SetRotation({0.0f, idleTimer_ * 0.11f, 0.0f});
        crystalCircleGlow_->SetScale(
            {radiusScale * (0.94f + assembly * 0.09f), 1.0f, radiusScale * (0.94f + assembly * 0.09f)});
        crystalCircleGlow_->SetColor({0.42f, 0.78f, 1.0f, (0.10f + assembly * 0.12f + completionPulse * 0.11f) * fade});
        crystalCircleGlow_->SetIntensity(1.7f);
        crystalCircleGlow_->UpdateLocalMatrix();
        crystalCircleGlow_->UpdateWorldMatrix();
    }
}

// 未発射の槍の組み立てと、発射済みの槍の移動・命中・破砕を更新する。deltaTimeは秒。
void EnemyPrismSlime::UpdateCrystalLanceVisuals(float deltaTime) {
    // 今回更新する晶槍がなければ、攻撃設定の取得も省く。
    if (crystalLanceVisuals_.empty()) {
        return;
    }

    // 予備動作中は残り時間から結晶の組み上がり率を作り、発射済みとは別の更新へ進めます。
    const EnemyAttackDefinition& attack = GetAttackDefinition(kCrystalLanceVolleyAttackId);
    float revealProgress = 1.0f;

    if (currentAttack_ == AttackKind::kCrystalLanceVolley && attackState_ == AttackState::kWindup) {
        revealProgress = 1.0f - std::clamp(attackTimer_ / (std::max)(attackStateDuration_, 0.001f), 0.0f, 1.0f);
    }

    const engine::Vector3 side = {lockedDirection_.z, 0.0f, -lockedDirection_.x};

    auto lance = crystalLanceVisuals_.begin();

    while (lance != crystalLanceVisuals_.end()) {
        // 表示部品を失った記録は、移動させる前に一覧から取り除く。
        if (!lance->object) {
            lance = crystalLanceVisuals_.erase(lance);
            continue;
        }

        // 未発射の槍は陣の奥で育て、標的へ照準を合わせながら発光と周囲の粒子を増やします。
        if (!lance->launched) {
            const float centeredSlot =
                static_cast<float>(lance->slotIndex) - static_cast<float>(kCrystalLanceCount - 1) * 0.5f;
            const float arch = 1.0f - std::abs(centeredSlot) * 0.17f;
            const float bob = std::sin(idleTimer_ * 4.6f + static_cast<float>(lance->slotIndex) * 0.9f) * 0.10f;
            const float buildStart = 0.10f + static_cast<float>(lance->slotIndex) * 0.095f;
            const float lanceBuild = SmoothStep01(std::clamp((revealProgress - buildStart) / 0.50f, 0.0f, 1.0f));

            // 陣の奥で結晶を作り、完成するにつれて射出口へ寄せます。
            lance->position = GetChantSigilCenter() - lockedDirection_ * (0.82f - lanceBuild * 0.42f) +
                              side * centeredSlot * 1.02f + engine::Vector3{0.0f, arch * 0.22f + bob, 0.0f};

            engine::Vector3 aimPosition = lance->position + lockedDirection_ * (std::max)(attack.maxRange, 1.0f);

            // 標的がいる間は、組み立て中もその胴体付近へ照準を向ける。
            if (GetTarget()) {
                aimPosition = GetTarget()->GetWorldPosition() + engine::Vector3{0.0f, 0.72f, 0.0f};
            }

            engine::Vector3 aimDirection = aimPosition - lance->position;

            // 槍と狙い点が近すぎて向きを決められなければ、攻撃開始時の向きに戻す。
            if (engine::Math::Length(aimDirection) <= 0.001f) {
                aimDirection = lockedDirection_;
            }

            const float pulse = std::sin(idleTimer_ * 7.2f + static_cast<float>(lance->slotIndex)) * 0.018f;
            const float charge = lanceBuild * lanceBuild;
            lance->object->SetTranslate(lance->position);
            lance->object->SetRotation(MakeUpAxisAimRotation(aimDirection));
            lance->object->SetScale({
                (0.38f + pulse + charge * 0.035f) * lanceBuild,
                (0.67f - pulse + charge * 0.08f) * lanceBuild,
                (0.38f + pulse + charge * 0.035f) * lanceBuild,
            });
            lance->object->SetEmissive(0.65f + charge * 2.05f);
            // 晶槍の予備動作中で、槍の組み立てが16%を超えた場合だけ周回粒子を出す。
            if (currentAttack_ == AttackKind::kCrystalLanceVolley && attackState_ == AttackState::kWindup &&
                lanceBuild > 0.16f) {
                lance->trailTimer -= deltaTime;

                // 間隔が経過したら粒子を1つ出し、成長に応じて次の発生を早める。
                if (lance->trailTimer <= 0.0f) {
                    const float orbit = idleTimer_ * 5.2f + static_cast<float>(lance->slotIndex) * 2.4f;
                    const engine::Vector3 motePosition =
                        lance->position +
                        engine::Vector3{std::cos(orbit) * 0.48f, std::sin(orbit * 1.3f) * 0.32f, std::sin(orbit) * 0.48f};
                    EmitPreset(kPrismSpellMotesPreset, motePosition);
                    lance->trailTimer += 0.17f - charge * 0.045f;
                }
            }

            lance->object->Update(deltaTime);
            lance->object->UpdateWorldMatrix(true);
            ++lance;
            continue;
        }

        // 発射後は速度で進め、前位置と現位置を使って速い槍の接触すり抜けを防ぎます。
        lance->age += (std::max)(deltaTime, 0.0f);

        // 発射の閃光だけを強くし、飛行中は結晶の輪郭が読める明るさへ戻します。
        lance->object->SetEmissive(1.28f + 1.82f * std::exp(-lance->age * 13.0f));
        lance->trailTimer -= deltaTime;
        const engine::Vector3 previousPosition = lance->position;
        lance->position += lance->velocity * deltaTime;

        // 飛行中の発生間隔を過ぎたら、現在位置から進行方向の逆へ軌跡を出す。
        if (lance->trailTimer <= 0.0f) {
            const char* trailPreset = attack.activeVfx.empty() ? kPrismLanceTrailPreset : attack.activeVfx.c_str();
            EmitDirectedPreset(trailPreset, lance->position, lance->velocity * -1.0f, 1.0f);
            lance->trailTimer += kCrystalLanceTrailInterval;
        }

        bool hitTarget = false;

        // 標的がいるときだけ、前位置から現位置までの線分と標的中心との距離を判定する。
        if (GetTarget()) {
            const engine::Vector3 targetCenter = GetTarget()->GetWorldPosition() + engine::Vector3{0.0f, 0.72f, 0.0f};
            const float hitRadius = (std::max)(0.90f, GetTarget()->GetCollisionRadius() + 0.34f);
            hitTarget =
                DistanceSquaredToSegment(targetCenter, previousPosition, lance->position) <= hitRadius * hitRadius;
        }

        // 一斉射の複数の槍が重なっても、PlayerへのDamageEventは一度だけ送ります。
        if (hitTarget && !crystalVolleyDamageApplied_) {
            const engine::Vector3 knockbackDirection = NormalizePlanar(lance->velocity);
            DamageEvent event;
            event.target = GetTarget();
            event.attacker = this;
            event.damageAmount = attack.damage;
            event.damageType = DamageType::kPhysical;
            event.knockbackVelocity = {
                knockbackDirection.x * 5.5f,
                4.2f,
                knockbackDirection.z * 5.5f,
            };

            EventManager::GetInstance()->Dispatch(event);
            crystalVolleyDamageApplied_ = true;
        }

        // 命中と寿命終了のどちらでも破片を出し、配列から消して次の更新対象にしません。
        const bool expired = lance->age >= (std::max)(0.3f, attack.lifetime);

        if (hitTarget || expired) {
            SpawnCrystalLanceShatter(*lance);
            lance = crystalLanceVisuals_.erase(lance);
            continue;
        }

        // 命中も寿命切れもしていない槍は、現在の位置と速度を描画へ反映して残す。
        lance->object->SetTranslate(lance->position);
        lance->object->SetRotation(MakeUpAxisAimRotation(lance->velocity));
        lance->object->Update(deltaTime);
        lance->object->UpdateWorldMatrix(true);
        ++lance;
    }
}

void EnemyPrismSlime::SpawnCrystalLanceShatter(const CrystalLanceVisual& lance) {
    // 命中または寿命切れの位置で破砕エフェクトを出す。破片の着地高さには真下の地面を使う。
    const EnemyAttackDefinition& attack = GetAttackDefinition(kCrystalLanceVolleyAttackId);
    const engine::Vector3 groundPosition = FindGroundPoint(lance.position);

    // 破片の管理クラスがある場合だけ、地面の高さを指定して破片を出す。
    if (engine::DebrisEffectManager* debris = engine::DebrisEffectManager::GetInstance()) {
        debris->SpawnOnGround(kPrismSpikeShatterDebrisPreset, lance.position, groundPosition.y + 0.02f);
    }

    const char* impactPreset = attack.impactVfx.empty() ? kPrismSpikeBurstPreset : attack.impactVfx.c_str();
    EmitDirectedPreset(impactPreset, lance.position, lance.velocity * -1.0f, 1.08f);
}

void EnemyPrismSlime::ClearPrismAttackVisuals() {
    // 死亡・遭遇演出・プレビューの再生成では、未発射のイベントも取り消します。
    attacks_->fireFan.CancelSequence();
    prismSpikeVisuals_.clear();
    crystalLanceVisuals_.clear();
    crystalCircle_.reset();
    crystalCircleGlow_.reset();
    prismSpikeSector_.reset();

    for (auto& sigil : prismSpikeSigil_)
        sigil.reset();
    for (WindVortexVisual& vortex : windVortices_) {
        vortex.circle.reset();
        vortex.circleGlow.reset();

        for (auto& effect : vortex.outer)
            effect.reset();
        for (auto& effect : vortex.inner)
            effect.reset();
    }

    chantVisual_.reset();
    summonPortalVisuals_.clear();
}

// 召喚陣を予備動作中に組み立て、敵を出した後の回復段階で閉じる。deltaTimeは秒。
void EnemyPrismSlime::UpdateSummonPortalVisuals(float deltaTime) {
    // 陣の記録が空なら描画更新を省く。
    if (summonPortalVisuals_.empty()) {
        return;
    }

    // 予備動作の経過に合わせて魔法陣の組み上がり率を作り、発光層にも同じ進行を渡します。
    float revealProgress = 1.0f;

    if (currentAttack_ == AttackKind::kSlimeSummon && attackState_ == AttackState::kWindup) {
        revealProgress = 1.0f - std::clamp(attackTimer_ / (std::max)(attackStateDuration_, 0.001f), 0.0f, 1.0f);
    }

    const float easedReveal = SmoothStep01(revealProgress);

    for (std::size_t index = 0; index < summonPortalVisuals_.size(); ++index) {
        SummonPortalVisual& portal = summonPortalVisuals_[index];

        // 通常層がない陣は見た目の進行を省く。敵を出す処理は SpawnNextSummonedSlime() が担当する。
        if (!portal.effect) {
            continue;
        }

        // 通常層の時間を進め、発光層があれば同じ時間と描き上がり率を渡す。
        portal.age += deltaTime;
        portal.effect->Update(deltaTime);

        if (portal.glow) {
            portal.glow->Update(deltaTime);
        }

        const float assembly = SmoothStep01(std::clamp((revealProgress - 0.04f) / 0.84f, 0.0f, 1.0f));
        portal.effect->SetRevealProgress(assembly);

        if (portal.glow) {
            portal.glow->SetRevealProgress(assembly);
        }

        // 通常層と発光層の不透明度を分け、完成に向けて明るさを増やします。
        float scale = 1.36f * (0.42f + easedReveal * 0.58f);
        float alpha = 0.26f + assembly * 0.58f;
        float glowAlpha = portal.color.w * (0.06f + assembly * 0.18f);
        float intensity = 1.05f + assembly * 0.68f;

        if (portal.spawned) {
            // 敵が出現しても陣を残し、召喚動作が終わる回復フェーズで閉じます。
            if (attackState_ == AttackState::kRecovery) {
                portal.spawnedAge += deltaTime;
            }

            const float fade = std::clamp(portal.spawnedAge / kSummonPortalFadeDuration, 0.0f, 1.0f);
            scale *= 1.0f + fade * 0.36f;
            alpha *= (1.0f - fade) * (1.0f - fade);
            glowAlpha *= (1.0f - fade) * (1.0f - fade);
            intensity += (1.0f - fade) * 0.55f;

            // フェードが最後まで進んだら、存在する両方の層を隠して更新を終了する。
            if (fade >= 1.0f) {
                portal.effect->SetIsVisible(false);

                if (portal.glow) {
                    portal.glow->SetIsVisible(false);
                }

                continue;
            }
        } else {
            // 召喚前は小さな呼吸と周回粒子を続け、ゲートが動いていることを示します。
            const float pulse = std::sin(portal.age * (5.5f + easedReveal * 7.0f) + static_cast<float>(index) * 1.7f);
            scale *= 1.0f + pulse * (0.015f + easedReveal * 0.035f);
            alpha *= 0.91f + pulse * 0.09f;
            glowAlpha *= 0.85f + pulse * 0.15f;
            intensity += (0.5f + pulse * 0.5f) * assembly * 0.30f;
            // 召喚技の詠唱中で、陣が十分に開いた場合だけ周回粒子の発生間隔を進める。
            if (currentAttack_ == AttackKind::kSlimeSummon && attackState_ == AttackState::kWindup &&
                easedReveal > 0.10f) {
                portal.moteTimer -= deltaTime;

                // 発生間隔が経過したら陣の縁から粒子を出し、描き上がりに応じて間隔を縮める。
                if (portal.moteTimer <= 0.0f) {
                    const float orbit = portal.age * 4.0f + static_cast<float>(index) * 2.1f;
                    const float orbitRadius = scale * 0.78f;
                    EmitPreset(kPrismSpellMotesPreset,
                               portal.groundPosition +
                                   engine::Vector3{std::cos(orbit) * orbitRadius, 0.13f, std::sin(orbit) * orbitRadius});
                    portal.moteTimer += 0.23f - easedReveal * 0.12f;
                }
            }
        }

        // 通常層を地面に置き、作成済みの発光層は少し高く大きく重ねる。
        portal.effect->SetIsVisible(assembly > 0.001f);
        portal.effect->SetTranslate(portal.groundPosition + engine::Vector3{0.0f, 0.065f, 0.0f});
        portal.effect->SetRotation(
            {0.0f, portal.age * (0.46f + easedReveal * 0.92f) * (index == 1 ? -1.0f : 1.0f), 0.0f});
        portal.effect->SetScale({scale, 1.0f, scale});
        portal.effect->SetColor({0.94f, 0.98f, 1.0f, alpha});
        portal.effect->SetIntensity(intensity);
        portal.effect->UpdateLocalMatrix();
        portal.effect->UpdateWorldMatrix();

        if (portal.glow) {
            portal.glow->SetIsVisible(assembly > 0.24f);
            portal.glow->SetTranslate(portal.groundPosition + engine::Vector3{0.0f, 0.077f, 0.0f});
            portal.glow->SetRotation(
                {0.0f, portal.age * (0.46f + easedReveal * 0.92f) * (index == 1 ? -1.0f : 1.0f), 0.0f});
            portal.glow->SetScale({scale * 1.035f, 1.0f, scale * 1.035f});
            portal.glow->SetColor({portal.color.x, portal.color.y, portal.color.z, glowAlpha});
            portal.glow->SetIntensity(1.65f + assembly * 0.50f);
            portal.glow->UpdateLocalMatrix();
            portal.glow->UpdateWorldMatrix();
        }
    }
}

void EnemyPrismSlime::SpawnSummonedSlime(std::unique_ptr<BaseEnemy> enemy) {
    // プレビューはコールバックへ、本番は現シーンへ所有権を移す。
    // 生成した敵がなければ、プレビューにもシーンにも渡せない。
    if (!enemy) {
        return;
    }

    // プレビュー用の登録先が指定されていれば、実行中のシーンへは登録しない。
    if (spawnCallback_) {
        spawnCallback_(std::move(enemy));
        return;
    }

    engine::SceneManager* sceneManager = engine::SceneManager::GetInstance();

    // 本番の登録先シーンがまだ有効でなければ、未登録の敵をそのまま破棄する。
    if (!sceneManager || !sceneManager->GetCurrentScene()) {
        return;
    }

    enemy->SetTarget(GetScenePlayer(sceneManager->GetCurrentScene()));
    sceneManager->GetCurrentScene()->AddObject(std::move(enemy));
}
