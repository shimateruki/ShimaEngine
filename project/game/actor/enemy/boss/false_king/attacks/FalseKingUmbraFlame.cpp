#include "game/actor/enemy/boss/false_king/EnemyFalseKingSlime.Internal.h"

#include "game/actor/enemy/boss/false_king/attacks/FalseKingAttacks.h"

using namespace enemyFalseKingSlimeImplementation;

namespace {
constexpr const char* kUmbraFlameRedEnergyPreset = "enemy/false_king/false_king_umbra_flame_charge_red";

// 魔法陣、炎の描画、当たり判定が同じ扇形範囲を参照するための幾何情報です。
struct UmbraFlameGeometry {
    float nearDistance;
    float farDistance;
    float fanLength;
    float nearWidth;
    float farWidth;
    engine::Vector3 forward;
    engine::Vector3 right;
};

UmbraFlameGeometry ResolveUmbraFlameGeometry(const EnemyAttackDefinition& attack, const engine::Vector3& direction) {
    // 攻撃の射程と半径から、近端・遠端を持つ扇形の炎領域へ換算する。
    constexpr float kNearDistance = 1.5f;
    constexpr float kMinFarDistance = 20.0f;
    constexpr float kReferenceRadius = 1.75f;
    // 遠端には最低距離を設け、幅は基準半径に対する攻撃半径の比で調整します。前・右は水平面上の方向です。
    const float farDistance = (std::max)(attack.maxRange * 0.90f, kMinFarDistance);
    const engine::Vector3 forward = NormalizePlanar(direction);
    return {kNearDistance,
            farDistance,
            farDistance - kNearDistance,
            1.6f * attack.radius / kReferenceRadius,
            farDistance * 0.94f * attack.radius / kReferenceRadius,
            forward,
            {forward.z, 0.0f, -forward.x}};
}
} // namespace

// 固有の演出を準備してから、指定の配色と消え始める時刻で共通の詠唱を始める。
void FalseKingUmbraFlame::BeginWindup(const EnemyAttackDefinition& attack) {
    PrepareUmbraFlames();
    boss_.StartSpellChant("enemy/false_king/false_king_chant_motes", {0.80f, 0.30f, 1.0f, 1.0f}, (std::max)(0.0f, attack.activeDuration - 0.24f));
}

// 予兆段階として表示を進める。
void FalseKingUmbraFlame::UpdateWindup(float deltaTime, const EnemyAttackDefinition&, float, const engine::Vector4&) {
    UpdateUmbraFlames(deltaTime, false);
}

// 本体は水平移動を止め、攻撃の進行と命中判定を更新する。
void FalseKingUmbraFlame::UpdateActive(float deltaTime, const engine::Vector3&, engine::Vector3& velocity) {
    velocity.x = 0.0f;
    velocity.z = 0.0f;
    UpdateUmbraFlames(deltaTime, true);
}

void FalseKingUmbraFlame::BeginActive() {
    // 魔法陣ごとに開始時刻をずらし、今回の扇形への命中を未判定にする。
    umbraFlameFanHit_ = false;

    for (UmbraFlamePortal& portal : umbraFlames_) {
        portal.activeAge = -portal.delay * 0.55f;
        portal.particleTimer = 0.0f;
    }
}

// 次の攻撃まで表示物を残さないよう、発動が終わった時点で片付ける。
void FalseKingUmbraFlame::BeginRecovery() {
    umbraFlames_.clear();
    umbraFlameNetwork_.reset();
}

void FalseKingUmbraFlame::PrepareUmbraFlames() {
    // 前回の魔法陣と命中履歴を消し、固定した向きと攻撃設定から今回の扇を作ります。
    umbraFlames_.clear();
    umbraFlameFanHit_ = false;
    const EnemyAttackDefinition& attack = boss_.GetAttackDefinition(kUmbraFlameAttackId);
    const UmbraFlameGeometry geometry = ResolveUmbraFlameGeometry(attack, boss_.lockedDirection_);
    const auto [nearDistance, farDistance, fanLength, nearWidth, farWidth, forward, right] = geometry;

    // 手前の一点から中段二点、奥三点へ広がる扇状の術式です。
    const std::array<engine::Vector2, 6> nodes = {engine::Vector2{nearDistance + fanLength * 0.148f, 0.0f},
                                          engine::Vector2{nearDistance + fanLength * 0.49f, -farWidth * 0.193f},
                                          engine::Vector2{nearDistance + fanLength * 0.49f, farWidth * 0.193f},
                                          engine::Vector2{nearDistance + fanLength * 0.879f, -farWidth * 0.380f},
                                          engine::Vector2{nearDistance + fanLength * 0.879f, 0.0f},
                                          engine::Vector2{nearDistance + fanLength * 0.879f, farWidth * 0.380f}};
    // 六点を結ぶ術式を先に用意します。素材がなければ接続模様を省き、各点の準備は続けます。
    umbraFlameNetwork_ = std::make_unique<engine::EffectObject3D>();
    umbraFlameNetwork_->Initialize(boss_.GetObjectCommon());

    // 接続模様を読み込めない場合は破棄し、六点の作成へ進む。
    if (!umbraFlameNetwork_->LoadFromJson(kUmbraFlameNetworkEffect)) {
        umbraFlameNetwork_.reset();
    } else {
        // 読み込めた接続模様は、開く進行率をゼロにして非表示から再生する。
        umbraFlameNetwork_->SetName("FalseKing_UmbraFlameNetwork");
        umbraFlameNetwork_->SetRevealProgress(0.0f);
        umbraFlameNetwork_->SetIsVisible(false);
        umbraFlameNetwork_->Play(10.0f);
    }

    // 前後・左右の距離をワールド座標へ変換し、地面に合わせた六点を0.12秒ずつずらして点灯させます。
    for (size_t index = 0; index < nodes.size(); ++index) {
        UmbraFlamePortal portal;
        portal.groundPosition =
            boss_.FindGroundPoint(boss_.attackStartPosition_ + forward * nodes[index].x + right * nodes[index].y);
        portal.delay = static_cast<float>(index) * 0.12f;
        portal.age = -portal.delay;
        portal.sigil = std::make_unique<engine::EffectObject3D>();
        portal.sigil->Initialize(boss_.GetObjectCommon());

        // 個別の魔法陣を読み込めなかった地点は、素材参照を破棄して粒子の起点だけ残す。
        if (!portal.sigil->LoadFromJson(kUmbraFlameSigilEffect)) {
            portal.sigil.reset();
        } else {
            // 読み込めた魔法陣はこの地点の名前を付け、非表示から再生する。
            portal.sigil->SetName("FalseKing_UmbraFlameSigil_" + std::to_string(index));
            portal.sigil->SetRevealProgress(0.0f);
            portal.sigil->SetIsVisible(false);
            portal.sigil->Play(10);
        }

        // 一つの閉じた体積で扇全体を描き、術式の六点は粒子の起点として使います。
        if (index == 0) {
            portal.flame = boss_.CreateRoyalVisual("FalseKing_UmbraFlameFanFlame", "Primitives/cylinder", engine::MaterialType::kFire,
                                             {0.72f, 0.38f, 1.0f, 0.0f}, 2.4f);
        }

        // 扇全体を覆う火炎材質を初期化します。炎の前縁は UpdateUmbraFlames() が進めます。
        if (portal.flame) {
            portal.flame->SetBlendMode(engine::BlendMode::kNormal);
            portal.flame->SetIsVisible(false);

            // 炎のレンダラーが作られている場合に、材質の GPU 用設定を取得する。
            if (engine::MeshRenderer* renderer = portal.flame->GetMeshRenderer()) {
                // 火炎と共用する材質パラメーターを取得できた場合だけ、扇の寸法や初期値を書き込む。
                if (auto* fire = renderer->GetWaterParamData()) {
                    fire->effectType = 7.0f;
                    fire->waveSpeed = 1.45f;
                    fire->effectScale = 1.0f;
                    fire->effectSoftness = 0.0f;
                    fire->effectIntensity = 1.10f;
                    fire->billboardScale = 1.0f;
                    fire->effectScaleX = farWidth * 0.5f;
                    fire->effectScaleY = 4.8f;
                    fire->effectScaleZ = fanLength * 0.5f;
                    fire->uvOffsetX = 0.0f;
                    fire->uvOffsetY = 0.0f;
                }
            }
        }

        // 素材の有無にかかわらず、配置と時間を保存して粒子と表示の更新に渡します。
        umbraFlames_.push_back(std::move(portal));
    }
}

void FalseKingUmbraFlame::UpdateUmbraFlameNetwork(float deltaTime, bool active) {
    // 接続模様の素材を用意できない場合は、この層の描画更新を省きます。
    if (!umbraFlameNetwork_)
        return;
    const EnemyAttackDefinition& attack = boss_.GetAttackDefinition(kUmbraFlameAttackId);
    const UmbraFlameGeometry geometry = ResolveUmbraFlameGeometry(attack, boss_.lockedDirection_);
    const auto [nearDistance, farDistance, fanLength, nearWidth, farWidth, forward, right] = geometry;
    const engine::Vector3 center = boss_.FindGroundPoint(boss_.attackStartPosition_ + forward * (nearDistance + fanLength * 0.5f));
    // 詠唱中に模様を開き、実行中は開いたまま攻撃の残り時間に合わせて薄くします。
    const float progress =
        active ? 1.0f
               : SmoothStep01(std::clamp(
                     (1.0f - boss_.attackTimer_ / (std::max)(boss_.attackStateDuration_, 0.01f) - 0.04f) / 0.82f, 0.0f, 1.0f));
    const float fade = active ? SmoothStep01(std::clamp(boss_.attackTimer_ / 0.70f, 0.0f, 1.0f)) : 1.0f;
    umbraFlameNetwork_->Update(deltaTime);
    umbraFlameNetwork_->SetIsVisible(progress > 0.01f && fade > 0.01f);
    umbraFlameNetwork_->SetRevealProgress(progress);
    umbraFlameNetwork_->SetTranslate(center + engine::Vector3{0.0f, 0.15f, 0.0f});
    umbraFlameNetwork_->SetRotation({0.0f, std::atan2(forward.x, forward.z), 0.0f});

    // PlaneSize は 2.4 m。術式の絵柄を実際の扇範囲へ合わせます。
    umbraFlameNetwork_->SetScale({farWidth / 2.4f, 1.0f, fanLength / 2.4f});
    umbraFlameNetwork_->SetColor({1.0f, 1.0f, 1.0f, fade * (0.18f + progress * 0.52f)});
    umbraFlameNetwork_->SetIntensity(1.10f + progress * 0.35f);
    // 配置・向き・大きさを反映した行列を描画前に確定します。
    umbraFlameNetwork_->UpdateLocalMatrix();
    umbraFlameNetwork_->UpdateWorldMatrix();
}

void FalseKingUmbraFlame::UpdateUmbraFlames(float deltaTime, bool active) {
    const EnemyAttackDefinition& attack = boss_.GetAttackDefinition(kUmbraFlameAttackId);
    const UmbraFlameGeometry geometry = ResolveUmbraFlameGeometry(attack, boss_.lockedDirection_);
    const auto [nearDistance, farDistance, fanLength, nearWidth, farWidth, forward, right] = geometry;
    // 実行に入ってからの秒数を、炎が手前から奥へ広がる進行率へ変換します。
    const float elapsed = active ? boss_.attackStateDuration_ - boss_.attackTimer_ : 0.0f;
    // 発動から1.55秒で最奥に達する0～1の割合です。炎の出始めと広がり切る直前は前縁をゆっくり動かします。
    const float waveFront = SmoothStep01(std::clamp(elapsed / 1.55f, 0.0f, 1.0f));

    // 魔法陣だけで予告するため、従来の扇形ガイドは表示しません。
    boss_.HideAttackTelegraph();
    UpdateUmbraFlameNetwork(deltaTime, active);

    for (UmbraFlamePortal& portal : umbraFlames_) {
        // 点灯待ちを含む詠唱の時計と、発動後の時計を分けます。
        // 発動中は各地点の発動後の経過秒だけを進める。
        if (active)
            portal.activeAge += deltaTime;
        // 詠唱中は点ごとの点灯遅延を含む時計を進める。
        else
            portal.age += deltaTime;
        const float age = active ? portal.activeAge : portal.age;
        const float assembly = active ? 1.0f : SmoothStep01(std::clamp(age / 0.90f, 0.0f, 1.0f));
        const float fade = active ? SmoothStep01(std::clamp(boss_.attackTimer_ / 0.70f, 0.0f, 1.0f)) : 1.0f;

        // 予兆の魔法陣は準備の進行に合わせて広げ、攻撃の終盤で薄くします。
        // 魔法陣の素材を読み込めた地点だけ、表示・展開率・姿勢を更新する。
        if (portal.sigil) {
            portal.sigil->Update(deltaTime);
            portal.sigil->SetIsVisible((active || age >= 0.0f) && fade > 0.01f);
            portal.sigil->SetRevealProgress(active ? 1.0f : assembly);
            portal.sigil->SetTranslate(portal.groundPosition + engine::Vector3{0.0f, 0.16f, 0.0f});
            portal.sigil->SetRotation({0.0f, portal.age * 0.25f, 0.0f});
            const float circleScale = attack.radius * 1.03f * (0.68f + assembly * 0.32f);
            portal.sigil->SetScale({circleScale, 1.0f, circleScale});
            portal.sigil->SetColor({1.0f, 1.0f, 1.0f, fade * (0.42f + assembly * 0.48f)});
            portal.sigil->SetIntensity(1.25f + assembly * 0.55f);
            portal.sigil->UpdateLocalMatrix();
            portal.sigil->UpdateWorldMatrix();
        }

        // 点灯を待つ魔法陣からは粒子を出しません。
        if (age < 0.0f)
            continue;

        // 詠唱中は魔法陣へ光を集める処理までで止め、炎の描画は発動後に行います。
        if (!active) {
            portal.particleTimer -= deltaTime;

            // 生成間隔に達し、魔法陣が一定まで開いてから、収束する光を放つ。
            if (portal.particleTimer <= 0.0f && assembly > 0.18f) {
                // 赤と青の光を上空の別方向から魔法陣へ収束させます。
                const float orbit = age * 1.7f + portal.delay * 7.0f;
                const float radius = attack.radius * 1.22f;
                const engine::Vector3 radial{std::cos(orbit) * radius, 0.0f, std::sin(orbit) * radius};
                const engine::Vector3 redOrigin = portal.groundPosition + radial + engine::Vector3{0.0f, 8.0f, 0.0f};
                const engine::Vector3 blueOrigin = portal.groundPosition - radial + engine::Vector3{0.0f, 7.4f, 0.0f};
                const engine::Vector3 destination = portal.groundPosition + engine::Vector3{0.0f, 0.14f, 0.0f};
                boss_.EmitDirectedPreset(kUmbraFlameRedEnergyPreset, redOrigin, destination - redOrigin, 1.0f);
                boss_.EmitDirectedPreset(kUmbraFlameChargePreset, blueOrigin, destination - blueOrigin, 1.0f);
                portal.particleTimer += 0.12f;
            }

            continue;
        }

        // 炎の本体は術者側から奥へ進む一つの扇形体積です。
        const float rise = SmoothStep01(std::clamp(age / 0.34f, 0.0f, 1.0f));
        const float height = 9.6f * rise;

        // 扇全体の描画を担当する最初の地点に炎オブジェクトがあれば、座標と材質を更新する。
        if (portal.flame) {
            portal.flame->SetIsVisible(rise > 0.01f && fade > 0.01f);
            const engine::Vector3 fanCenter =
                boss_.FindGroundPoint(boss_.attackStartPosition_ + forward * (nearDistance + fanLength * 0.5f));
            portal.flame->SetTranslate(fanCenter + engine::Vector3{0.0f, 4.95f, 0.0f});
            portal.flame->SetRotation({0.0f, std::atan2(forward.x, forward.z), 0.0f});
            portal.flame->SetScale({1.0f, 1.0f, 1.0f});
            portal.flame->SetColor({0.72f, 0.38f, 1.0f, fade * 0.86f});

            // 炎の表示と命中判定が同じ前縁を使うよう、進行率をシェーダーへ渡します。
            // レンダラーを取得できる場合だけ、描画へ炎の前縁を渡す。
            if (engine::MeshRenderer* renderer = portal.flame->GetMeshRenderer()) {
                // 火炎用の材質データが有効な場合だけ、当たり判定と共通の前縁を設定する。
                if (auto* fire = renderer->GetWaterParamData()) {
                    fire->effectSoftness = waveFront;
                }
            }

            portal.flame->Update(deltaTime);
            portal.flame->UpdateWorldMatrix(true);
        }
    }

    // 火の粉も六つの魔法陣ではなく、扇を進む炎の前縁から湧かせます。
    // 発動後に前縁が少し進み、終了まで0.70秒より長く残る間だけ火の粉を出す。
    if (active && waveFront > 0.03f && boss_.attackTimer_ > 0.70f) {
        boss_.effectTimer_ -= deltaTime;

        // 次の発生時刻に達したら、前縁に沿う横5点から火の粉を立ち上げる。
        if (boss_.effectTimer_ <= 0.0f) {
            const engine::Vector3 right{forward.z, 0.0f, -forward.x};
            const float frontDistance = nearDistance + fanLength * waveFront;
            const float frontHalfWidth = (nearWidth + (farWidth - nearWidth) * waveFront) * 0.42f;

            for (std::int32_t lane = -2; lane <= 2; ++lane) {
                const engine::Vector3 ground = boss_.FindGroundPoint(boss_.attackStartPosition_ + forward * frontDistance +
                                                       right * (frontHalfWidth * lane * 0.5f));
                boss_.EmitDirectedPreset(kUmbraFlameFlamePreset, ground + engine::Vector3{0.0f, 0.18f, 0.0f}, {0.0f, 1.0f, 0.0f},
                                   0.84f);
            }

            boss_.effectTimer_ += 0.12f;
        }
    }

    // 詠唱中、命中済み、または対象が不在・死亡・非表示の場合は、今回の命中判定を行わない。
    if (!active || umbraFlameFanHit_ || !boss_.GetTarget() || boss_.GetTarget()->IsDead() || !boss_.GetTarget()->GetIsVisible())
        return;
    // 対象を扇の前後方向と横方向へ分解し、前縁の到達・扇の横幅・足元からの高さを調べます。
    const engine::Vector3 targetPosition = boss_.GetTarget()->GetWorldPosition();
    const engine::Vector3 offset = targetPosition - boss_.attackStartPosition_;
    const float along = offset.x * forward.x + offset.z * forward.z;
    const float side = std::abs(offset.x * right.x + offset.z * right.z);
    const float collisionRadius = boss_.GetTarget()->GetCollisionRadius();
    // 対象の前後距離を扇の長さで割り、前縁と同じ0～1の尺度で到達を判定します。
    const float fanRate = std::clamp((along - nearDistance) / fanLength, 0.0f, 1.0f);
    const float halfWidth = (nearWidth + (farWidth - nearWidth) * fanRate) * 0.5f;
    const engine::Vector3 ground = boss_.FindGroundPoint(targetPosition);
    // 近端・遠端・炎の前縁・横幅・接地面からの高さのどれかが許容範囲外なら、命中処理を行わない。前縁の比較では対象半径を扇の長さで割る。
    if (along < nearDistance - collisionRadius || along > farDistance + collisionRadius ||
        fanRate > waveFront + collisionRadius / fanLength || side > halfWidth + collisionRadius ||
        std::abs(targetPosition.y - ground.y) > 4.0f)
        return;
    // 命中したら術者から離れる向きへ吹き飛ばし、今回の扇で再度当たらないようにします。
    const engine::Vector3 knockback = NormalizePlanar(targetPosition - boss_.attackStartPosition_) * 5.5f;
    boss_.DamageTargetAt(ground, collisionRadius + 0.05f, 4.0f, attack.damage, DamageType::kExplosion,
                   {knockback.x, 6.0f, knockback.z});
    umbraFlameFanHit_ = true;
}
