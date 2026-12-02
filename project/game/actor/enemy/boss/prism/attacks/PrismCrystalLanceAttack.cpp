#include "game/actor/enemy/boss/prism/EnemyPrismSlime.Internal.h"
#include "game/actor/enemy/boss/prism/attacks/PrismAttackSet.h"

using namespace enemyPrismSlimeImplementation;

// 予兆と発動で使う位置や一度きりの判定を初期化する。
void PrismCrystalLanceAttack::PrepareWindup(const EnemyAttackDefinition&) {
    PrepareCrystalLances();
}

// 射程内に予告の終点を置き、扇状に晶槍の射線を示す。
void PrismCrystalLanceAttack::UpdateWindup(const EnemyAttackDefinition& attack, float progress, const engine::Vector3& center) {
    const float predictedDistance =
        std::clamp(boss_.lockedTargetDistance_ + attack.radius, attack.minRange, attack.maxRange);
    boss_.ShowAttackTelegraphLaneFan(center, boss_.lockedDirection_, predictedDistance, attack.radius * 1.20f,
                               kCrystalLanceCount, 1.08f, -0.060f, progress, {0.50f, 0.78f, 1.0f, 0.72f});
    // 槍の射線は毎フレーム描き、溜め粒子だけ間隔を空ける。
    if (boss_.effectTimer_ <= 0.0f) {
        boss_.EmitPreset(kPrismChargePreset, boss_.GetWorldPosition() + engine::Vector3{0.0f, boss_.baseScale_.y * 0.66f, 0.0f});
        boss_.effectTimer_ += 0.10f - progress * 0.03f;
    }
}

// 発射時刻を複数跨いだフレームでも、準備済みの槍を順に送り出す。
void PrismCrystalLanceAttack::UpdateActive(const EnemyAttackDefinition&, float) {
    while (actionIndex_ < static_cast<std::int32_t>(boss_.crystalLanceVisuals_.size()) && actionTimer_ <= 0.0f) {
        LaunchNextCrystalLance();
        ++actionIndex_;
        actionTimer_ += kCrystalLanceInterval;
    }
}

void PrismCrystalLanceAttack::PrepareCrystalLances() {
    // 前の斉射の部品と命中フラグを消してから、新しい槍と円形魔法陣を用意する。
    boss_.crystalLanceVisuals_.clear();
    boss_.crystalLanceVisuals_.reserve(kCrystalLanceCount);
    boss_.crystalVolleyDamageApplied_ = false;
    boss_.crystalCircle_ = boss_.CreateCrystalCircleEffect(false);
    boss_.crystalCircleGlow_ = boss_.CreateCrystalCircleEffect(true);

    for (std::int32_t index = 0; index < kCrystalLanceCount; ++index) {
        EnemyPrismSlime::CrystalLanceVisual lance;
        lance.object = boss_.CreatePrismSpikeObject(index + 10);
        lance.slotIndex = index;

        // 表示部品が作れない枠は登録せず、元の配置番号は各槍に保持する。
        if (!lance.object) {
            continue;
        }

        lance.object->SetName("PrismCrystalLance_" + std::to_string(index));
        lance.object->SetScale({0.01f, 0.01f, 0.01f});
        lance.object->SetTranslate(boss_.GetWorldPosition());
        lance.object->Update(0.0f);
        lance.object->UpdateWorldMatrix(true);
        boss_.crystalLanceVisuals_.push_back(std::move(lance));
    }
}

void PrismCrystalLanceAttack::LaunchNextCrystalLance() {
    // 発射番号に対応する槍があり、まだ飛行を始めていない場合だけ射出する。
    if (actionIndex_ < 0 || actionIndex_ >= static_cast<std::int32_t>(boss_.crystalLanceVisuals_.size())) {
        return;
    }

    EnemyPrismSlime::CrystalLanceVisual& lance = boss_.crystalLanceVisuals_[static_cast<std::size_t>(actionIndex_)];

    // 表示する実体がないか飛行開始済みなら、射出を重複させない。
    if (!lance.object || lance.launched) {
        return;
    }

    // 発射時の標的の高さを使って照準を確定し、標的が無ければ固定方向を使う。
    const EnemyAttackDefinition& attack = boss_.GetCurrentAttackDefinition();
    engine::Vector3 aimPosition = lance.position + boss_.lockedDirection_ * (std::max)(attack.maxRange, 1.0f);

    if (boss_.GetTarget()) {
        aimPosition = boss_.GetTarget()->GetWorldPosition() + engine::Vector3{0.0f, 0.72f, 0.0f};
    }

    engine::Vector3 launchDirection = aimPosition - lance.position;

    // 射出口と狙い点がほぼ同じなら固定方向を使い、十分離れていれば方向を正規化する。
    if (engine::Math::Length(launchDirection) <= 0.001f) {
        launchDirection = boss_.lockedDirection_;
    } else {
        launchDirection = engine::Math::Normalize(launchDirection);
    }

    // 発射方向から速度と初期姿勢を確定し、未発射の組み立て更新から飛行更新に切り替える。
    lance.velocity = launchDirection * (std::max)(12.0f, attack.maxSpeed);
    lance.launched = true;
    lance.age = 0.0f;
    lance.trailTimer = 0.0f;
    lance.object->SetRotation(MakeUpAxisAimRotation(launchDirection));
    lance.object->SetScale({0.42f, 0.72f, 0.42f});
    lance.object->SetEmissive(3.1f);

    // 陣を抜ける位置で閃光を出し、晶槍が魔法陣から射出されたようにつなぎます。
    boss_.EmitDirectedPreset(kPrismLanceReleasePreset, lance.position + boss_.lockedDirection_ * 0.40f, launchDirection, 1.0f);
    const char* trailPreset = attack.activeVfx.empty() ? kPrismLanceTrailPreset : attack.activeVfx.c_str();
    boss_.EmitDirectedPreset(trailPreset, lance.position, launchDirection * -1.0f, 1.25f);
}
