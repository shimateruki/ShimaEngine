#pragma once

#include "game/actor/combat/AttackSequence.h"
#include "game/actor/enemy/boss/prism/EnemyPrismSlime.h"

// プリズムの技が、ボスの予兆・発動・硬直と合わせて各処理を行うための入口。
// ボスは段階と共通の詠唱を管理し、技は発射番号と技固有の準備・発生を保持する。
class PrismAttack {
public:
    explicit PrismAttack(EnemyPrismSlime& boss) : boss_(boss) {}
    virtual ~PrismAttack() = default;

    virtual void PrepareWindup(const EnemyAttackDefinition&) {}
    // progress は予兆開始0・終了1。center はボスの予告位置の基準。
    virtual void UpdateWindup(const EnemyAttackDefinition& attack, float progress, const engine::Vector3& center) = 0;
    // 炎のシーケンスは発動時計の初期化より先に時刻0のイベントを処理する。
    virtual void PrepareActive(const EnemyAttackDefinition&, float&) {}
    virtual void BeginActive(const EnemyAttackDefinition&) {}
    // deltaTime は秒。ボスの発動時間と技内の発生間隔を減らした後に呼ばれる。
    virtual void UpdateActive(const EnemyAttackDefinition& attack, float deltaTime) = 0;
    virtual void Finish() {}

    void ResetActionClock() {
        actionTimer_ = 0.0f;
        actionIndex_ = 0;
    }
    // 発動中だけ呼ばれる。deltaTime は今回の経過秒数。
    void AdvanceActionClock(float deltaTime) { actionTimer_ -= deltaTime; }

protected:
    // 低フレームレートで複数の発生時刻を跨いでも、未処理分を順番に発生させる。
    template <class Actions, class Emit>
    void EmitDueActions(const Actions& actions, float interval, Emit emit) {
        // 発生処理は現在の番号を使うため、呼び出してから番号と次の発生時刻を進める。
        while (actionIndex_ < static_cast<std::int32_t>(actions.size()) && actionTimer_ <= 0.0f) {
            emit();
            ++actionIndex_;
            actionTimer_ += interval;
        }
    }

    EnemyPrismSlime& boss_;
    float actionTimer_ = 0.0f; // 次の発生までの秒数。複数発生を処理するため負の値も保持する。
    std::int32_t actionIndex_ = 0; // 次に発生させる弾・着弾点の番号。
};

// 地面から広がる結晶棘の位置を決め、出現順に判定する。
class PrismSpikesAttack final : public PrismAttack {
public:
    using PrismAttack::PrismAttack;

    void PrepareWindup(const EnemyAttackDefinition& attack) override;
    void UpdateWindup(const EnemyAttackDefinition& attack, float progress, const engine::Vector3& center) override;
    void UpdateActive(const EnemyAttackDefinition& attack, float deltaTime) override;

private:
    // 結晶棘の起点と順番を準備する。主棘は現在の標的位置を優先し、攻撃の射程に収める。
    void PreparePrismSpikePoints();
    /// 候補位置に次の結晶棘を発生させる。
    void SpawnNextPrismSpike();
    /// <summary>結晶棘が到達した扇形の範囲に攻撃判定を適用する。</summary>
    /// <param name="reachedDistance">術者から今回の攻撃前線までの距離。</param>
    void ApplyPrismSpellDamage(float reachedDistance);
    bool damageApplied_ = false; // 結晶棘が標的に命中したら、同じ波の後続では再適用しない。
};

// 晶槍を準備し、扇状の射線を予告してから順に発射する。
class PrismCrystalLanceAttack final : public PrismAttack {
public:
    using PrismAttack::PrismAttack;

    void PrepareWindup(const EnemyAttackDefinition& attack) override;
    void UpdateWindup(const EnemyAttackDefinition& attack, float progress, const engine::Vector3& center) override;
    void UpdateActive(const EnemyAttackDefinition& attack, float deltaTime) override;

private:
    // 予兆で使う結晶槍の表示と、その足元の魔法陣を作る。
    void PrepareCrystalLances();
    /// 予告した次の結晶槍を発射する。
    void LaunchNextCrystalLance();
};

// 炎の扇射の定義・連射の進行を保持し、設定に応じて弾を発射する。
class PrismFireFanAttack final : public PrismAttack {
public:
    using PrismAttack::PrismAttack;

    void UpdateWindup(const EnemyAttackDefinition& attack, float progress, const engine::Vector3& center) override;
    void UpdateActive(const EnemyAttackDefinition& attack, float deltaTime) override;
    // 開始時の距離とプレビュー指定で定義を選び、発動中と硬直中に参照する。
    void SelectDefinition(float distance);
    const EnemyAttackDefinition& GetDefinition() const { return selectedFireFan_; }
    void CancelSequence() { attackSequence_.Cancel(); }
    const char* GetSequenceStateLabel() const;
    void PrepareActive(const EnemyAttackDefinition& attack, float& duration) override;

private:
    /// 扇状攻撃の次の炎弾を発射する。
    void FireNextFanProjectile();
    EnemyAttackDefinition selectedFireFan_; // 技を開始した時点の選択結果を硬直まで保持する。
    AttackSequence attackSequence_;
};

// 落雷位置を先に決め、準備した地点に順番に雷を落とす。
class PrismThunderChainAttack final : public PrismAttack {
public:
    using PrismAttack::PrismAttack;

    void PrepareWindup(const EnemyAttackDefinition& attack) override;
    void UpdateWindup(const EnemyAttackDefinition& attack, float progress, const engine::Vector3& center) override;
    void UpdateActive(const EnemyAttackDefinition& attack, float deltaTime) override;

private:
    /// 落雷候補位置を攻撃開始前に確定する。
    void PrepareThunderPoints();
    /// 確定した次の落雷位置へ攻撃を発生させる。
    void StrikeNextThunderPoint();
    std::array<engine::Vector3, 5> thunderStrikePositions_{}; // 予兆で確定する落雷の地面座標。
    bool damageApplied_ = false; // 同じ連鎖で標的に複数回は命中させない。
};

// 三つの渦の発動位置・漂流・押し出し判定を扱う。
class PrismWindWaveAttack final : public PrismAttack {
public:
    using PrismAttack::PrismAttack;

    void PrepareWindup(const EnemyAttackDefinition& attack) override;
    void UpdateWindup(const EnemyAttackDefinition& attack, float progress, const engine::Vector3& center) override;
    void UpdateActive(const EnemyAttackDefinition& attack, float deltaTime) override;
    void BeginActive(const EnemyAttackDefinition& attack) override;

private:
    /// 風の竜巻による押し出し判定を適用する。
    void ApplyWindTornado();
    std::uint32_t windRandomState_ = 0xC671AE29u; // 漂流の向きの抽選に使う乱数列。
    bool damageApplied_ = false; // 見た目と押し出し間隔とは別に、命中は技につき一度。
};

// 転送陣の配置と召喚を扱い、生成した敵をボス経由でシーンやプレビューへ渡す。
class PrismSummonAttack final : public PrismAttack {
public:
    using PrismAttack::PrismAttack;

    void PrepareWindup(const EnemyAttackDefinition& attack) override;
    void UpdateWindup(const EnemyAttackDefinition& attack, float progress, const engine::Vector3& center) override;
    void UpdateActive(const EnemyAttackDefinition& attack, float deltaTime) override;
    void Finish() override;

private:
    // 召喚陣の生成から敵の引き渡しまでを扱います。
    void PrepareSummonPortals();
    // 同じ召喚陣の素材で通常層と加算発光層を作り分ける。
    std::unique_ptr<engine::EffectObject3D> CreateSummonPortalEffect(bool glow) const;
    /// 次の召喚口から敵を生成する。
    void SpawnNextSummonedSlime();
    std::uint32_t summonRandomSerial_ = 0; // 召喚位置・個体名に使う波の通し番号。
};

// ゲーム中に同じ技を繰り返し選択できるよう、一体につき各技を一つずつ保持する。
struct PrismAttackSet {
    explicit PrismAttackSet(EnemyPrismSlime& boss)
        : spikes(boss), crystalLance(boss), fireFan(boss), thunderChain(boss), windWave(boss), summon(boss) {}

    PrismSpikesAttack spikes;
    PrismCrystalLanceAttack crystalLance;
    PrismFireFanAttack fireFan;
    PrismThunderChainAttack thunderChain;
    PrismWindWaveAttack windWave;
    PrismSummonAttack summon;
};
