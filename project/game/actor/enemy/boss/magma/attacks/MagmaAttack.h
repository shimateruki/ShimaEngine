#pragma once

#include "engine/utility/math/Math.h"

class EnemyMagmaSlime;
struct EnemyAttackDefinition;

// マグマスライムの攻撃1種類を担当する。ボスが攻撃の選択と段階の時計を持ち、技は各段階の呼び出しを受ける。
// 発動中に場へ登録した弾や溶岩はボスの設置物更新へ引き渡す。
class MagmaAttack {
  public:
    explicit MagmaAttack(EnemyMagmaSlime& boss) : boss_(boss) {}
    virtual ~MagmaAttack() = default;

    // 照準と予兆の時計を初期化したフレームに一度だけ呼ばれる。
    virtual void BeginWindup() {}

    // 追尾中の照準が動いた後、予兆で使う地点を更新する。
    virtual void OnAimUpdated() {}

    // deltaTime は秒、progress は 0〜1。毎フレームの技固有の予兆を進める。
    virtual void UpdateWindup(float deltaTime, const EnemyAttackDefinition& definition, float progress) = 0;

    // 予兆の最終フレームに、発動の時計を初期化した後で呼ばれる。
    virtual void BeginActive() {}

    // 発動中の技を進め、必要な技はボスの速度に結果を反映する。deltaTime は秒。
    virtual void UpdateActive(float deltaTime, engine::Vector3& velocity) = 0;

    // 通常の発動終了時に、実行中だけ必要な表示を片付ける。
    virtual void BeginRecovery() {}

  protected:
    EnemyMagmaSlime& boss_;
    inline static constexpr engine::Vector4 kWarningColor{1.0f, 0.19f, 0.015f, 0.84f};
};
