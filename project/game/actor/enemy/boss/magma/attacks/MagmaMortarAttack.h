#pragma once

#include "MagmaAttack.h"

#include <array>
#include <cstdint>

// マグマ砲撃の照準と発射順を管理する。発射後の弾の飛行と着弾は EnemyMagmaSlime が更新する。
class MagmaMortarAttack final : public MagmaAttack {
public:
    using MagmaAttack::MagmaAttack;

    // 予兆と弾が参照する着弾点を、照準を確定した時点で準備する。
    void BeginWindup() override;

    // 追尾が許可されている間は、散布角を保ったまま着弾点を照準に合わせる。
    void OnAimUpdated() override;

    // 発射予定の着弾点を地面に表示する。progress は予兆の進行度で 0 から 1。
    void UpdateWindup(float deltaTime, const EnemyAttackDefinition& definition, float progress) override;

    // 次の発射番号と間隔をリセットし、最初の発動フレームから撃てるようにする。
    void BeginActive() override;

    // 経過秒で発射間隔を進め、過ぎた発射時刻の弾を順に場へ登録する。
    void UpdateActive(float deltaTime, engine::Vector3& velocity) override;

private:
    // 現在の照準と開始時の散布角から、予兆と弾が参照する着弾点を求める。
    void PrepareMortarTargets();

    // 準備済みの着弾点に向け、放物線の制御点と発射位置を持つ弾を登録する。
    void LaunchNextMagmaBlob();

    std::array<engine::Vector3, 15> mortarTargets_{}; // 予兆と弾が共有する着弾地点のワールド座標。
    float mortarPatternPhase_ = 0.0f; // 開始時に固定する散布角。単位はラジアン。
    std::int32_t nextShotIndex_ = 0; // 次に登録する弾の着弾点番号。
    float timeToNextShot_ = 0.0f; // 次の発射までの残り秒数。負値は超過時間。
};
