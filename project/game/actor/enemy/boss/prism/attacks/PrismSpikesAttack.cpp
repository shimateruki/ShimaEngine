#include "game/actor/enemy/boss/prism/EnemyPrismSlime.Internal.h"
#include "game/actor/enemy/boss/prism/attacks/PrismAttackSet.h"

using namespace enemyPrismSlimeImplementation;

// 予兆と発動で使う位置や一度きりの判定を初期化する。
void PrismSpikesAttack::PrepareWindup(const EnemyAttackDefinition&) {
    damageApplied_ = false;
    PreparePrismSpikePoints();
}

// 魔法陣の中心に棘の予兆を重ねる。
void PrismSpikesAttack::UpdateWindup(const EnemyAttackDefinition& attack, float progress, const engine::Vector3&) {
    // 前の溜め粒子から指定の間隔が過ぎたフレームで発生させる。
    if (boss_.effectTimer_ <= 0.0f) {
        const char* windupPreset = attack.windupVfx.empty() ? kPrismSpikeWarningPreset : attack.windupVfx.c_str();
        boss_.EmitPreset(windupPreset, boss_.prismSpellCenter_ + engine::Vector3{0.0f, 0.08f, 0.0f});
        const float orbit = boss_.idleTimer_ * (2.2f + progress * 2.6f);
        boss_.EmitPreset(kPrismSpellMotesPreset,
                   boss_.prismSpellCenter_ + engine::Vector3{std::cos(orbit) * 1.65f, 0.12f, std::sin(orbit) * 1.65f});
        boss_.EmitPreset(kPrismChargePreset, boss_.GetWorldPosition() + engine::Vector3{0.0f, boss_.baseScale_.y * 0.50f, 0.0f});
        boss_.effectTimer_ += 0.15f - progress * 0.035f;
    }
}

// 時刻を複数跨いだフレームでも、準備済みの棘を順に出す。
void PrismSpikesAttack::UpdateActive(const EnemyAttackDefinition&, float) {
    while (actionIndex_ < static_cast<std::int32_t>(boss_.prismSpikePositions_.size()) && actionTimer_ <= 0.0f) {
        SpawnNextPrismSpike();
        ++actionIndex_;
        actionTimer_ += kPrismSpikeInterval;
    }
}

// 射程と標的位置から、扇形の各列と最後の主棘を配置する。
void PrismSpikesAttack::PreparePrismSpikePoints() {
    // 主棘の候補は標的の位置を優先し、射程より遠いときはボスからの水平距離を制限する。
    const EnemyAttackDefinition& attack = boss_.GetCurrentAttackDefinition();
    const engine::Vector3 casterPosition = boss_.GetWorldPosition();
    engine::Vector3 requestedCenter =
        casterPosition + boss_.lockedDirection_ * std::clamp(boss_.lockedTargetDistance_, 0.0f, (std::max)(attack.maxRange, 0.1f));
    // 標的が存在すれば現在位置から主棘の候補を決める。標的がいなければ攻撃開始時の方向と距離を使う。
    if (boss_.GetTarget()) {
        requestedCenter = boss_.GetTarget()->GetWorldPosition();
        engine::Vector3 fromCaster = requestedCenter - casterPosition;
        fromCaster.y = 0.0f;
        const float targetDistance = std::sqrt(fromCaster.x * fromCaster.x + fromCaster.z * fromCaster.z);

        // 水平距離が射程を超えていて向きを計算できる場合だけ、主棘を射程端まで手前に寄せる。
        if (targetDistance > attack.maxRange && targetDistance > 0.001f) {
            requestedCenter = casterPosition + fromCaster * (attack.maxRange / targetDistance);
        }
    }

    // 攻撃の原点と主棘の位置を地表へ投影し、半径と射程から扇形の角度を求める。
    boss_.prismSpellOrigin_ = boss_.FindGroundPoint(casterPosition);
    boss_.prismSpellCenter_ = boss_.FindGroundPoint(requestedCenter);
    boss_.prismSpikeSector_ = boss_.CreateSpellEffect(kPrismSpikeSectorEffect);
    const float sine = std::clamp(attack.radius / (std::max)(attack.maxRange, 0.1f), 0.0f, 0.95f);
    const float sectorAngle = 2.0f * std::asin(sine);

    // 扇形の表示を作れた場合に、判定と同じ全角を度へ変換してメッシュへ反映する。
    if (boss_.prismSpikeSector_) {
        boss_.prismSpikeSector_->SetMeshSetting(&EffectObject3D::MeshSettings::slashAngle, sectorAngle * (180.0f / kPi));
        boss_.prismSpikeSector_->UpdateProceduralMesh();
    }

    // 三重の弧と左右の境界線で、予告と同じ扇形を魔法陣として描きます。
    for (std::size_t sigilIndex = 0; sigilIndex < boss_.prismSpikeSigil_.size(); ++sigilIndex) {
        auto& sigil = boss_.prismSpikeSigil_[sigilIndex];
        sigil = boss_.CreateSpellEffect(kPrismSpikeSectorEffect);
        // 魔法陣の一部を作れなければ、その弧または境界線だけを省く。
        if (!sigil)
            continue;
        sigil->SetBlendMode(BlendMode::kAdd);
        sigil->SetMeshSetting(&EffectObject3D::MeshSettings::innerRadius, sigilIndex < 3 ? 0.975f : 0.06f);
        sigil->SetMeshSetting(&EffectObject3D::MeshSettings::slashAngle, sigilIndex < 3 ? sectorAngle * (180.0f / kPi) : 1.25f);
        sigil->UpdateProceduralMesh();
    }

    // 距離に比例して列を増やし、扇形の外周まで隙間を均等に埋めます。
    const float halfAngle = std::asin(std::clamp(attack.radius / (std::max)(attack.maxRange, 0.1f), 0.0f, 0.95f));
    std::size_t index = 0;

    for (std::int32_t row = 0; row < 8; ++row) {
        const std::int32_t columns = 4 + row * 2;
        const float distance = attack.maxRange * (0.14f + static_cast<float>(row) * 0.118f);

        for (std::int32_t column = 0; column < columns; ++column) {
            const float fraction =
                (static_cast<float>(column) + (row % 2 == 0 ? 0.5f : 0.22f)) / static_cast<float>(columns);
            const float angle = halfAngle * (fraction * 2.0f - 1.0f);
            const engine::Vector3 direction = RotatePlanar(boss_.lockedDirection_, angle);
            boss_.prismSpikePositions_[index++] = boss_.FindGroundPoint(boss_.prismSpellOrigin_ + direction * distance);
        }
    }

    // 最後の主棘は標的付近に置き、扇形の中で詠唱の焦点を作ります。
    boss_.prismSpikePositions_.back() = boss_.prismSpellCenter_;
}

void PrismSpikesAttack::SpawnNextPrismSpike() {
    // 予告済みの座標に一棘ずつ立て、最後の主棘だけ大きさと演出を強める。
    // 未設定や最後の棘を超えた番号では生成位置を取得できない。
    if (actionIndex_ < 0 || actionIndex_ >= static_cast<std::int32_t>(boss_.prismSpikePositions_.size())) {
        return;
    }

    EnemyPrismSlime::PrismSpikeVisual visual;
    visual.object = boss_.CreatePrismSpikeObject(actionIndex_);

    // 棘を作れなければ、その地点の発生演出と到達距離の更新を省く。
    if (!visual.object) {
        return;
    }

    visual.index = actionIndex_;

    // 棘は地表より少し下へ置いておき、更新時に伸び上がるようにする。
    const bool isCenterSpike = actionIndex_ == static_cast<std::int32_t>(boss_.prismSpikePositions_.size()) - 1;
    const float heightVariation = isCenterSpike ? 1.58f : 0.78f + static_cast<float>((actionIndex_ * 5) % 7) * 0.075f;
    const float widthVariation = isCenterSpike ? 1.38f : 0.92f + static_cast<float>((actionIndex_ * 7) % 5) * 0.06f;
    visual.groundPosition = boss_.prismSpikePositions_[actionIndex_];
    visual.fullScale = {widthVariation, 1.22f * heightVariation, widthVariation * 1.86f};
    visual.object->SetTranslate(visual.groundPosition + engine::Vector3{0.0f, -0.24f, 0.0f});
    visual.object->SetRotation({
        0.0f,
        std::atan2(boss_.lockedDirection_.x, boss_.lockedDirection_.z) + static_cast<float>(actionIndex_ - 2) * 0.13f,
        0.0f,
    });
    visual.object->SetScale({visual.fullScale.x * 0.42f, 0.015f, visual.fullScale.z * 0.42f});
    visual.object->Update(0.0f);
    visual.object->UpdateWorldMatrix(true);

    // 地面の閃光と粒子を間引き、主棘だけは間引きの対象から外す。
    const float groundEffectScale = isCenterSpike ? 1.34f : 0.74f;

    // 地面の閃光は生成先があり、主棘または偶数番の棘の場合だけ出す。
    if ((isCenterSpike || actionIndex_ % 2 == 0) && MeshEffectManager::GetInstance()) {
        MeshEffectManager* effects = MeshEffectManager::GetInstance();
        effects->SpawnEffectAt(kPrismSpikeGroundEffect, visual.groundPosition + engine::Vector3{0.0f, 0.045f, 0.0f},
                               {0.0f, static_cast<float>(actionIndex_) * 0.37f, 0.0f},
                               {groundEffectScale, 1.0f, groundEffectScale});
    }

    const EnemyAttackDefinition& attack = boss_.GetCurrentAttackDefinition();
    const char* activePreset = attack.activeVfx.empty() ? kPrismSpikeBurstPreset : attack.activeVfx.c_str();

    // 粒子は主棘と3本ごとに出し、すべての棘に発生させない。
    if (isCenterSpike || actionIndex_ % 3 == 0) {
        boss_.EmitDirectedPreset(activePreset, visual.groundPosition + engine::Vector3{0.0f, 0.12f, 0.0f}, {0.0f, 1.0f, 0.0f},
                           isCenterSpike ? 1.04f : 0.68f);
    }

    // 現在の棘の位置より1.15ワールド単位先まで扇形の命中を調べ、棘を成長演出の更新一覧へ渡す。
    engine::Vector3 fromOrigin = visual.groundPosition - boss_.prismSpellOrigin_;
    fromOrigin.y = 0.0f;
    ApplyPrismSpellDamage(engine::Math::Length(fromOrigin) + 1.15f);
    boss_.prismSpikeVisuals_.push_back(std::move(visual));
}

void PrismSpikesAttack::ApplyPrismSpellDamage(float reachedDistance) {
    // 標的がいないかこの技ですでに命中していれば終了する。標的がいれば、伸びた扇形の内側かを調べる。
    if (!boss_.GetTarget() || damageApplied_) {
        return;
    }

    const EnemyAttackDefinition& attack = boss_.GetCurrentAttackDefinition();
    engine::Vector3 difference = boss_.GetTarget()->GetWorldPosition() - boss_.prismSpellOrigin_;
    difference.y = 0.0f;
    const float distance = std::sqrt(difference.x * difference.x + difference.z * difference.z);
    const float forward = engine::Math::Dot(difference, boss_.lockedDirection_);
    const float halfAngle = std::asin(std::clamp(attack.radius / (std::max)(attack.maxRange, 0.1f), 0.0f, 0.95f));
    // 最大射程・到達距離・角度のどれかを外れた標的を除く。原点付近は角度を計算せず通す。
    if (distance > attack.maxRange || distance > reachedDistance ||
        (distance > 0.001f && forward / distance < std::cos(halfAngle))) {
        return;
    }

    // 扇形内で最も近い棘の地面を基準にし、棘より高い足場への貫通を防ぐ。
    float nearestDistanceSq = (std::numeric_limits<float>::max)();
    float nearbyGroundY = boss_.prismSpellOrigin_.y;

    for (std::int32_t i = 0; i <= actionIndex_ && i < static_cast<std::int32_t>(boss_.prismSpikePositions_.size()); ++i) {
        const engine::Vector3& spike = boss_.prismSpikePositions_[i];
        const float dx = spike.x - boss_.GetTarget()->GetWorldPosition().x;
        const float dz = spike.z - boss_.GetTarget()->GetWorldPosition().z;
        const float distanceSq = dx * dx + dz * dz;

        // 水平距離が最小の発生点を更新し、高さ判定に使う地面を選ぶ。
        if (distanceSq < nearestDistanceSq) {
            nearestDistanceSq = distanceSq;
            nearbyGroundY = spike.y;
        }
    }

    const engine::Aabb targetBounds = boss_.GetTarget()->GetAabb();
    constexpr float kSpikeReachHeight = 2.4f;
    // 標的の上下端が地面から-0.3～+2.4の範囲と重ならなければ命中させない。
    if (targetBounds.min.y > nearbyGroundY + kSpikeReachHeight ||
        targetBounds.max.y < nearbyGroundY - 0.3f) {
        return;
    }

    const engine::Vector3 direction = distance > 0.001f ? NormalizePlanar(difference) : boss_.lockedDirection_;
    DamageEvent event;
    event.target = boss_.GetTarget();
    event.attacker = &boss_;
    event.damageAmount = attack.damage;
    event.damageType = DamageType::kPhysical;
    event.knockbackVelocity = {
        direction.x * 5.5f,
        10.5f,
        direction.z * 5.5f,
    };

    EventManager::GetInstance()->Dispatch(event);
    damageApplied_ = true;
}
