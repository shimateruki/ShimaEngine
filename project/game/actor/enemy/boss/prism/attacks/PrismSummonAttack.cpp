#include "game/actor/enemy/boss/prism/EnemyPrismSlime.Internal.h"
#include "game/actor/enemy/boss/prism/attacks/PrismAttackSet.h"

using namespace enemyPrismSlimeImplementation;

// 予兆と発動で使う位置や一度きりの判定を初期化する。
void PrismSummonAttack::PrepareWindup(const EnemyAttackDefinition&) {
    // 召喚では先に転送先のポータルを用意する。
    PrepareSummonPortals();

    // 固定技プレビューでは実戦の召喚回数を消費しない。
    if (boss_.debugPreviewAttackId_.empty()) {
        ++boss_.summonWavesUsed_;
    }
}

// ポータルは準備時に生成済みなので、ここでは本体の溜め粒子を出す。
void PrismSummonAttack::UpdateWindup(const EnemyAttackDefinition&, float progress, const engine::Vector3&) {
    // 前の溜め粒子から指定の間隔が過ぎたフレームで発生させる。
    if (boss_.effectTimer_ <= 0.0f) {
        boss_.EmitPreset(kPrismChargePreset, boss_.GetWorldPosition() + engine::Vector3{0.0f, boss_.baseScale_.y * 0.52f, 0.0f});
        boss_.effectTimer_ += 0.12f - progress * 0.035f;
    }
}

// 召喚時刻を複数跨いだフレームでも、準備済みのポータルから順に敵を出す。
void PrismSummonAttack::UpdateActive(const EnemyAttackDefinition&, float) {
    while (actionIndex_ < static_cast<std::int32_t>(boss_.summonPortalVisuals_.size()) && actionTimer_ <= 0.0f) {
        SpawnNextSummonedSlime();
        ++actionIndex_;
        actionTimer_ += kSummonInterval;
    }
}

// 硬直が終わったら詠唱時の転送陣を片付ける。召喚した敵は登録先が引き続き保持する。
void PrismSummonAttack::Finish() {
    boss_.summonPortalVisuals_.clear();
}

void PrismSummonAttack::PrepareSummonPortals() {
    // 古い陣を破棄し、今回の召喚番号から配置と敵種の乱数を作る。
    boss_.summonPortalVisuals_.clear();
    boss_.summonPortalVisuals_.reserve(kSummonPortalCount);

    const EnemyAttackDefinition& attack = boss_.GetCurrentAttackDefinition();
    const engine::Vector3 center = boss_.GetWorldPosition();
    const float placementRadius = (std::max)(3.6f, attack.radius);
    std::uint32_t randomState = 0x9e3779b9u ^ ((summonRandomSerial_ + 1u) * 0x85ebca6bu);
    const float startAngle = NextSummonRandom01(randomState) * kPi * 2.0f;

    // 術者の周囲を分割し、角度と距離を小さくずらして陣を置く。
    for (std::int32_t index = 0; index < kSummonPortalCount; ++index) {
        const float spreadAngle = (kPi * 2.0f * static_cast<float>(index)) / static_cast<float>(kSummonPortalCount);
        const float angleJitter = (NextSummonRandom01(randomState) - 0.5f) * 0.58f;
        // 各召喚点は角度に加えて距離もずらし、中心から配置半径の62～94%の範囲で地面を探します。
        const float distanceRate = 0.62f + NextSummonRandom01(randomState) * 0.32f;
        const float angle = startAngle + spreadAngle + angleJitter;

        engine::Vector3 samplePosition = center + engine::Vector3{
                                              std::sin(angle) * placementRadius * distanceRate,
                                              0.0f,
                                              std::cos(angle) * placementRadius * distanceRate,
                                          };

        EnemyPrismSlime::SummonPortalVisual portal;
        portal.groundPosition = boss_.FindGroundPoint(samplePosition);
        portal.effect = CreateSummonPortalEffect(false);
        portal.glow = CreateSummonPortalEffect(true);

        // 通常層と発光層のうち、生成できた部品を非展開から始める。
        if (portal.effect) {
            portal.effect->SetRevealProgress(0.0f);
        }

        if (portal.glow) {
            portal.glow->SetRevealProgress(0.0f);
        }

        // 発動前に召喚する種類を確定し、対応する発光色で予告する。
        const std::int32_t kindIndex = (std::min)(3, static_cast<std::int32_t>(NextSummonRandom01(randomState) * 4.0f));
        portal.slimeKind = static_cast<EnemyPrismSlime::SummonSlimeKind>(kindIndex);

        switch (portal.slimeKind) {
        case EnemyPrismSlime::SummonSlimeKind::kFire:
            // 炎を示す赤橙色で出現する種類を予告する。
            portal.color = {1.0f, 0.20f, 0.035f, 0.90f};
            break;

        case EnemyPrismSlime::SummonSlimeKind::kBomber:
            // 暗い敵色は発光層で読めなくなるため、紫のハイライトで種類を示します。
            portal.color = {0.62f, 0.33f, 0.92f, 0.90f};
            break;

        case EnemyPrismSlime::SummonSlimeKind::kPink:
            // ピンクスライムの色を召喚の予告に使う。
            portal.color = {1.0f, 0.24f, 0.68f, 0.90f};
            break;

        case EnemyPrismSlime::SummonSlimeKind::kThunder:
            // 雷を示す黄色で召喚を予告する。
            portal.color = {1.0f, 0.86f, 0.055f, 0.94f};
            break;
        }

        // 通常層を作れた場合は地面の少し上へ置き、最初は小さく透明にしておく。
        if (portal.effect) {
            portal.effect->SetTranslate(portal.groundPosition + engine::Vector3{0.0f, 0.065f, 0.0f});
            portal.effect->SetScale({0.48f, 1.0f, 0.48f});
            portal.effect->SetColor({1.0f, 1.0f, 1.0f, 0.0f});
            portal.effect->UpdateLocalMatrix();
            portal.effect->UpdateWorldMatrix();
        }

        // 表示素材の成否とは別に、召喚地点と敵の種類を発動処理へ渡す。
        boss_.summonPortalVisuals_.push_back(std::move(portal));
    }

    // 次回の召喚では乱数の種を替え、同じ色と配置が繰り返されないようにする。
    ++summonRandomSerial_;
}

std::unique_ptr<EffectObject3D> PrismSummonAttack::CreateSummonPortalEffect(bool glow) const {
    // 召喚陣は結晶円の材質を使い、名前だけを用途に合わせて区別する。
    auto effect = boss_.CreateCrystalCircleEffect(glow);

    // 生成に成功した部品には、発光層か通常層かを判別できる名前を付ける。
    if (effect) {
        effect->SetName(glow ? "PrismSlimeSummonGlow" : "PrismSlimeSummonCircle");
    }

    return effect;
}

void PrismSummonAttack::SpawnNextSummonedSlime() {
    // 予兆時に選んだスライム種を実体化し、同じ門から二重召喚しない。
    // 生成対象の番号が陣の一覧外なら敵の種類と出現位置を取得できない。
    if (actionIndex_ < 0 || actionIndex_ >= static_cast<std::int32_t>(boss_.summonPortalVisuals_.size())) {
        return;
    }

    EnemyPrismSlime::SummonPortalVisual& portal = boss_.summonPortalVisuals_[static_cast<std::size_t>(actionIndex_)];

    // 出現処理が済んだ陣では敵を増やさない。
    if (portal.spawned) {
        return;
    }

    // 陣が保持する種類をファクトリーのIDと召喚時の粒子へ変換する。
    const char* enemyType = "Slime";
    const char* nameSuffix = "Pink";
    const char* spawnPreset = kPrismPhasePulsePreset;

    switch (portal.slimeKind) {
    case EnemyPrismSlime::SummonSlimeKind::kFire:
        // 炎はFireSlimeを使い、火炎の発生粒子で出現を見せる。
        enemyType = "FireSlime";
        nameSuffix = "Fire";
        spawnPreset = kFireCastPreset;
        break;

    case EnemyPrismSlime::SummonSlimeKind::kBomber:
        // ボムはBomberを使い、結晶棘の予告粒子を出現に流用する。
        enemyType = "Bomber";
        nameSuffix = "Bomb";
        spawnPreset = kPrismSpikeWarningPreset;
        break;

    case EnemyPrismSlime::SummonSlimeKind::kPink:
        // ピンクは既定のSlimeと発生粒子をそのまま使う。
        break;

    case EnemyPrismSlime::SummonSlimeKind::kThunder:
        // 雷はThunderSlimeを使い、帯電の粒子で出現を見せる。
        enemyType = "ThunderSlime";
        nameSuffix = "Thunder";
        spawnPreset = kThunderChargePreset;
        break;
    }

    std::unique_ptr<BaseEnemy> enemy = EnemyFactory::GetInstance()->CreateEnemy(enemyType, boss_.GetObjectCommon());

    // Factoryが敵を生成できなければ、陣は未発動のまま戻る。
    if (!enemy) {
        return;
    }

    // 地面に置き、ボスと同じ標的を与えて駆け出せる状態にする。
    enemy->SetName(std::string("PrismSummon_") + nameSuffix + "_" + std::to_string(summonRandomSerial_) + "_" +
                   std::to_string(actionIndex_));
    enemy->SetTranslate(portal.groundPosition + engine::Vector3{0.0f, 0.12f, 0.0f});
    enemy->SetVelocity({0.0f, 0.0f, 0.0f});
    enemy->SetGrounded(true);
    enemy->SetDetectionRange(24.0f);
    enemy->SetTarget(boss_.GetTarget());

    // 召喚に成功した陣だけを発動済みに変え、描画側の閉じる処理が動けるようにする。
    portal.spawned = true;
    portal.spawnedAge = 0.0f;
    boss_.EmitPreset(spawnPreset, portal.groundPosition + engine::Vector3{0.0f, 0.24f, 0.0f});

    for (std::int32_t mote = 0; mote < 4; ++mote) {
        const float angle = (kPi * 2.0f * static_cast<float>(mote)) / 4.0f;
        boss_.EmitPreset(kPrismSpellMotesPreset,
                   portal.groundPosition + engine::Vector3{std::cos(angle) * 0.72f, 0.18f, std::sin(angle) * 0.72f});
    }

    // 設定済みの個体の所有権を、プレビューの登録先または実行中のシーンへ渡す。
    boss_.SpawnSummonedSlime(std::move(enemy));
}
