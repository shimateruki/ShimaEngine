#define NOMINMAX
#include "MagmaMortarAttack.h"
#include "game/actor/enemy/boss/magma/EnemyMagmaSlime.Internal.h"

#include <cmath>
#include <utility>

using namespace enemyMagmaSlimeImplementation;

void MagmaMortarAttack::BeginWindup() {
    // 開始時の個体の時計と自動選択の通算回数で、今回の散布角を固定する。
    mortarPatternPhase_ =
        std::fmod(boss_.idleTimer_ * 1.731f + static_cast<float>(boss_.automaticAttackSerial_) * 0.917f, kPi * 2.0f);
    PrepareMortarTargets();
}

void MagmaMortarAttack::OnAimUpdated() {
    PrepareMortarTargets();
}

void MagmaMortarAttack::PrepareMortarTargets() {
    constexpr float kGoldenAngle = 2.39996323f;
    const engine::Vector3 origin = boss_.FindGroundPoint(boss_.GetTranslate());
    const engine::Vector3 spreadCenter = LerpVector3(origin, boss_.lockedTargetPosition_, 0.54f);

    // 弾番号と攻撃開始時の位相で角度と距離を決め、散布位置を地表へ落とす。
    for (std::size_t index = 0; index < mortarTargets_.size(); ++index) {
        const float indexValue = static_cast<float>(index + 1);
        const float rawNoise = std::sin(indexValue * 12.9898f + mortarPatternPhase_ * 31.733f) * 43758.5453f;
        const float random01 = rawNoise - std::floor(rawNoise);
        const float secondaryNoise = std::sin(indexValue * 43.133f + mortarPatternPhase_ * 7.913f) * 15731.743f;
        const float secondary01 = secondaryNoise - std::floor(secondaryNoise);
        const float angle = mortarPatternPhase_ + kGoldenAngle * static_cast<float>(index) + (random01 - 0.5f) * 1.08f;
        const float radius = 2.8f + random01 * 5.7f + secondary01 * 1.35f;
        const engine::Vector3 scatterDirection = {std::sin(angle), 0.0f, std::cos(angle)};
        mortarTargets_[index] = boss_.FindGroundPoint(spreadCenter + scatterDirection * radius);
    }
}

void MagmaMortarAttack::UpdateWindup(float, const EnemyAttackDefinition& definition, float progress) {
    boss_.ShowAttackTelegraphImpactAreas(mortarTargets_.data(), mortarTargets_.size(), definition.radius, progress,
                                         kWarningColor);
}

void MagmaMortarAttack::BeginActive() {
    nextShotIndex_ = 0;
    timeToNextShot_ = 0.0f;
}

void MagmaMortarAttack::UpdateActive(float deltaTime, engine::Vector3&) {
    timeToNextShot_ -= deltaTime;

    // 長いフレームで複数の発射時刻をまたいでも、未発射分を着弾地点の順に処理する。
    while (nextShotIndex_ < static_cast<std::int32_t>(mortarTargets_.size()) && timeToNextShot_ <= 0.0f) {
        LaunchNextMagmaBlob();
        ++nextShotIndex_;
        timeToNextShot_ += kMortarInterval;
    }
}

void MagmaMortarAttack::LaunchNextMagmaBlob() {
    // 対応する着弾点がある番号だけ、飛行中の弾を用意する。
    if (nextShotIndex_ < 0 || nextShotIndex_ >= static_cast<std::int32_t>(mortarTargets_.size())) {
        return;
    }

    EnemyMagmaSlime::MagmaBlob blob;
    blob.visual = boss_.CreateMagmaVisual("MagmaSlime_Mortar_" + std::to_string(nextShotIndex_), "Primitives/sphere",
                                    engine::MaterialType::kMagma, {1.0f, 0.16f, 0.008f, 0.97f}, 2.6f);
    // 弾の表示を生成できなければ、飛行も着弾も登録しない。
    if (!blob.visual) {
        return;
    }

    const engine::Vector3 side = {boss_.lockedDirection_.z, 0.0f, -boss_.lockedDirection_.x};

    // 5発ごとに発射位置と滞空時間をずらし、同時着弾を避ける。
    const std::int32_t withinWave = nextShotIndex_ % 5;
    const std::int32_t wave = nextShotIndex_ / 5;
    const float sideOffset = (static_cast<float>(withinWave) - 2.0f) * 0.46f;
    blob.start = boss_.GetWorldPosition() + side * sideOffset +
                 engine::Vector3{0.0f, boss_.baseScale_.y * 0.68f + 0.72f + static_cast<float>(wave) * 0.18f, 0.0f};
    blob.target = mortarTargets_[static_cast<std::size_t>(nextShotIndex_)];
    const engine::Vector3 launchDirection = NormalizePlanar(blob.target - blob.start);
    blob.control = blob.start + launchDirection * (2.2f + static_cast<float>(wave) * 0.55f) +
                   engine::Vector3{0.0f, 21.0f + static_cast<float>(wave) * 1.65f, 0.0f};
    blob.flightDuration = 1.18f + static_cast<float>(withinWave) * 0.04f + static_cast<float>(wave) * 0.10f;
    blob.visual->SetTranslate(blob.start);
    blob.visual->SetScale({0.92f, 0.92f, 0.92f});
    blob.visual->UpdateWorldMatrix(true);

    // 発射時の尾を出してから、UpdateMagmaBlobs() が進める弾の一覧へ登録する。
    const EnemyAttackDefinition& attack = boss_.GetCurrentAttackDefinition();
    // 発射直後も飛行中と同じ攻撃設定から軌跡を選ぶ。
    const char* activePreset = magmaAttackVfx::kMortar.Resolve(&attack);
    boss_.EmitDirectedPreset(activePreset, blob.start, boss_.lockedDirection_ + engine::Vector3{0.0f, 1.0f, 0.0f}, 1.18f);
    boss_.magmaBlobs_.push_back(std::move(blob));
}
