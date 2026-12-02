#pragma once

#include "MagmaAttack.h"

#include <array>
#include <cstdint>

// 間欠泉の位置と噴火順を管理する。各柱の点火・命中・終了は EnemyMagmaSlime が更新する。
class MagmaEruptionFieldAttack final : public MagmaAttack {
public:
    using MagmaAttack::MagmaAttack;

    // 予兆と噴火が参照する地点を、技を選んだ時点の照準から準備する。
    void BeginWindup() override;

    // 照準の追尾中は、噴火地点を更新された向きと中心に合わせる。
    void OnAimUpdated() override;

    // 準備した噴火地点を表示する。progress は予兆の進行度で 0 から 1。
    void UpdateWindup(float deltaTime, const EnemyAttackDefinition& definition, float progress) override;

    // 最初の地点から、発動フレームごとの経過秒で柱を出せるよう準備する。
    void BeginActive() override;

    // 発生時刻を過ぎた柱を順に場へ登録する。出現後の柱はボス側で更新する。
    void UpdateActive(float deltaTime, engine::Vector3& velocity) override;

private:
    // 中心の周囲に並べた候補を地表に投影する。
    void PrepareEruptionTargets();

    // 準備済みの噴火地点に柱を置き、発生元の攻撃 ID を残す。
    void SpawnNextMagmaPillar();

    std::array<engine::Vector3, 9> eruptionTargets_{}; // 連続噴火の発生地点のワールド座標。
    std::int32_t nextPillarIndex_ = 0; // 次に噴出する柱の地点番号。
    float timeToNextPillar_ = 0.0f; // 次の柱までの残り秒数。負値は超過時間。
};
