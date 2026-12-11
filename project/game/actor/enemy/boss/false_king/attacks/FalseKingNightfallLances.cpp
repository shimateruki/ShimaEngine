#include "game/actor/enemy/boss/false_king/EnemyFalseKingSlime.Internal.h"

#include "game/actor/enemy/boss/false_king/attacks/FalseKingAttacks.h"
#include "Easing.h"

using namespace enemyFalseKingSlimeImplementation;

// 固有の演出を準備してから、指定の配色と消え始める時刻で共通の詠唱を始める。
void FalseKingNightfallLances::BeginWindup(const EnemyAttackDefinition&) {
    PrepareNightfallLances();
    boss_.StartSpellChant(kNightfallLancesChargePreset, {0.90f, 0.08f, 0.24f, 1.0f}, 0.16f);
}

// 予兆段階として表示を進める。
void FalseKingNightfallLances::UpdateWindup(float deltaTime, const EnemyAttackDefinition&, float, const engine::Vector4&) {
    UpdateNightfallLances(deltaTime, false);
}

// 本体は水平移動を止め、攻撃の進行と命中判定を更新する。
void FalseKingNightfallLances::UpdateActive(float deltaTime, const engine::Vector3&, engine::Vector3& velocity) {
    velocity.x = 0.0f;
    velocity.z = 0.0f;
    UpdateNightfallLances(deltaTime, true);
}

void FalseKingNightfallLances::BeginActive() {
    // 夜墜槍の落下・粒子・命中を最初から進められる状態にする。
    nightfallLances_.activeAge = 0.0f;
    nightfallLances_.particleTimer = 0.0f;
    nightfallLances_.damageApplied = false;
}

// 次の攻撃まで表示物を残さないよう、発動が終わった時点で片付ける。
void FalseKingNightfallLances::BeginRecovery() {
    nightfallLances_ = {};
}

void FalseKingNightfallLances::PrepareNightfallLances() {
    // 天空・着弾点・衝撃の各層を JSON エフェクトから個別に読み込みます。
    // 前回の描画物と時刻・命中状態を破棄し、素材の読み込みから始めます。
    nightfallLances_ = {};
    // 素材の読み込みに失敗した層は空のまま返し、表示を担当する更新側に渡します。
    auto makeEffect = [this](const char* path, const std::string& name) {
        auto effect = std::make_unique<engine::EffectObject3D>();
        effect->Initialize(boss_.GetObjectCommon());
        if (!effect->LoadFromJson(path))
            return std::unique_ptr<engine::EffectObject3D>{};
        effect->SetName(name);
        effect->SetIsVisible(false);
        effect->Play(10.0f);
        return effect;
    };

    // 落下前に使う上空と地面の術式を用意し、地面の印には更新側の色を使います。
    nightfallLances_.skySigil = makeEffect(kNightfallLancesSkySigilEffect, "FalseKing_NightfallLancesSkySigil");
    nightfallLances_.skyCounterSigil = makeEffect(kNightfallLancesSkySigilEffect, "FalseKing_NightfallLancesSkyCounterSigil");
    nightfallLances_.skyOuterRing = makeEffect(kNightfallLancesRingEffect, "FalseKing_NightfallLancesSkyOuterRing");
    nightfallLances_.skyInnerRing = makeEffect(kNightfallLancesRingEffect, "FalseKing_NightfallLancesSkyInnerRing");
    nightfallLances_.targetSigil = makeEffect(kUmbraFlameSigilEffect, "FalseKing_NightfallLancesTargetSigil");
    if (nightfallLances_.targetSigil)
        nightfallLances_.targetSigil->SetUseTextureColor(false);
    nightfallLances_.targetRing = makeEffect(kNightfallLancesRingEffect, "FalseKing_NightfallLancesTargetRing");
    nightfallLances_.innerRing = makeEffect(kNightfallLancesRingEffect, "FalseKing_NightfallLancesInnerRing");
    // 落ちる槍を芯・発光・周囲の刃に分け、位置や回転を別々に更新できるようにします。
    nightfallLances_.spearCore = makeEffect(kNightfallLancesCoreEffect, "FalseKing_NightfallLancesCore");
    nightfallLances_.spearGlow = makeEffect(kNightfallLancesGlowEffect, "FalseKing_NightfallLancesGlow");

    for (size_t index = 0; index < nightfallLances_.barbs.size(); ++index) {
        nightfallLances_.barbs[index] =
            makeEffect(kNightfallLancesCoreEffect, "FalseKing_NightfallLancesBarb_" + std::to_string(index));
    }

    // 最初の着弾で広がるリング、中央の光、地面を走る光を用意します。
    nightfallLances_.impactRing = makeEffect(kNightfallLancesRingEffect, "FalseKing_NightfallLancesImpactRing");
    nightfallLances_.impactCore = makeEffect(kAstralReaverOrbEffect, "FalseKing_NightfallLancesImpactCore");
    nightfallLances_.groundArc = makeEffect(kNightfallGroundArcEffect, "FalseKing_NightfallGroundArc");

    for (size_t index = 0; index < nightfallLances_.groundLightning.size(); ++index) {
        nightfallLances_.groundLightning[index] =
            makeEffect(kNightfallImpactLightningEffect, "FalseKing_NightfallGroundLightning_" + std::to_string(index));
    }

    // 着弾地点から立ち上がる光柱の内外と、その周囲の稲妻を準備します。
    nightfallLances_.impactBeam = makeEffect(kNightfallImpactBeamEffect, "FalseKing_NightfallImpactBeam");
    nightfallLances_.impactBeamHalo = makeEffect(kNightfallImpactBeamEffect, "FalseKing_NightfallImpactBeamHalo");

    for (size_t index = 0; index < nightfallLances_.impactLightning.size(); ++index) {
        nightfallLances_.impactLightning[index] =
            makeEffect(kNightfallImpactLightningEffect, "FalseKing_NightfallImpactLightning_" + std::to_string(index));
    }

    // 最後に二段目の衝撃波で使うリングと外殻を用意します。
    nightfallLances_.blastRing = makeEffect(kNightfallLancesRingEffect, "FalseKing_NightfallLancesBlastRing");
    nightfallLances_.blastShell = makeEffect(kAstralReaverOrbEffect, "FalseKing_NightfallLancesBlastShell");
}

void FalseKingNightfallLances::UpdateNightfallLances(float deltaTime, bool active) {
    // 予兆から落下、着弾、二段目の衝撃波までを共通の経過時間で同期します。
    const EnemyAttackDefinition& attack = boss_.GetAttackDefinition(kNightfallLancesAttackId);
    // 汎用予告を専用の魔法陣に置き換え、実行段階に入ってから秒単位の落下・着弾・衝撃時刻を進めます。
    boss_.HideAttackTelegraph();
    const engine::Vector3 ground = boss_.lockedTargetPosition_;
    const float windup =
        active ? 1.0f : 1.0f - std::clamp(boss_.attackTimer_ / (std::max)(boss_.attackStateDuration_, 0.001f), 0.0f, 1.0f);
    if (active)
        nightfallLances_.activeAge += deltaTime;
    const float age = nightfallLances_.activeAge;
    const float impactTime = 0.68f;
    const float pulseTime = 1.40f;
    const float damageTime = 1.64f;
    const float fallStart = 0.22f;
    const float fall = active ? engine::Easing::SmoothStep01((age - fallStart) / (impactTime - fallStart)) : 0.0f;
    const float groundFade =
        active ? std::clamp(1.0f - (std::max)(0.0f, age - damageTime) / 0.40f, 0.0f, 1.0f) : engine::Easing::SmoothStep01(windup / 0.30f);
    const float warningDetailFade = active ? 1.0f - 0.72f * engine::Easing::SmoothStep01((age - impactTime) / 0.10f) : 1.0f;

    // 術式を槍の射出口まで下げ、横視点でも地表から離れた円として見せます。
    const engine::Vector3 skyCenter = ground + engine::Vector3{0.0f, 10.6f, 0.0f};
    const float skyOpen = active ? 1.0f : engine::Easing::SmoothStep01((windup - 0.04f) / 0.55f);
    const float skyRelease = active ? engine::Easing::SmoothStep01((age - fallStart) / (impactTime - fallStart)) : 0.0f;

    // 槍が抜けた直後にも魔法陣を残し、落下元が消えて見えない時間をなくします。
    const float skyFade = skyOpen * (1.0f - 0.18f * skyRelease) *
                          (active ? 1.0f - engine::Easing::SmoothStep01((age - pulseTime) / 0.42f) : 1.0f);
    const float skyRadius = attack.radius * (0.18f + 1.05f * skyOpen);
    const float skyPulse = 0.88f + 0.12f * std::sin(boss_.idleTimer_ * 7.0f);
    PlaceMagicLayer(nightfallLances_.skySigil.get(), deltaTime, skyFade > 0.01f,
                    skyCenter, {kPi, boss_.idleTimer_ * 0.24f, 0.0f},
                    {skyRadius / 1.2f, 1.0f, skyRadius / 1.2f},
                    {1.0f, 0.48f, 0.86f, skyFade * skyPulse * 0.88f});
    if (nightfallLances_.skySigil)
        nightfallLances_.skySigil->SetRevealProgress(active ? 1.0f : engine::Easing::SmoothStep01(windup / 0.66f));
    PlaceMagicLayer(nightfallLances_.skyCounterSigil.get(), deltaTime, skyFade > 0.01f,
                    skyCenter + engine::Vector3{0.0f, -0.08f, 0.0f}, {kPi, -boss_.idleTimer_ * 0.42f, 0.0f},
                    {skyRadius * 0.39f, 1.0f, skyRadius * 0.39f},
                    {0.42f, 0.72f, 1.0f, skyFade * 0.52f});
    if (nightfallLances_.skyCounterSigil)
        nightfallLances_.skyCounterSigil->SetRevealProgress(active ? 1.0f : engine::Easing::SmoothStep01((windup - 0.25f) / 0.50f));
    PlaceMagicLayer(nightfallLances_.skyOuterRing.get(), deltaTime, skyFade > 0.01f,
                    skyCenter + engine::Vector3{0.0f, 0.08f, 0.0f}, {0.0f, -boss_.idleTimer_ * 0.31f, 0.0f},
                    {skyRadius, 1.0f, skyRadius}, {1.0f, 0.12f, 0.44f, skyFade * 0.86f});
    PlaceMagicLayer(nightfallLances_.skyInnerRing.get(), deltaTime, skyFade > 0.01f,
                    skyCenter + engine::Vector3{0.0f, -0.14f, 0.0f}, {0.0f, boss_.idleTimer_ * 0.54f, 0.0f},
                    {skyRadius * 0.55f, 1.0f, skyRadius * 0.55f},
                    {0.38f, 0.75f, 1.0f, skyFade * 0.66f});

    // 地面には危険範囲の輪と小さい着地点だけを残し、術式の主役を空へ移します。
    const float sigilScale = 1.0f;
    PlaceMagicLayer(nightfallLances_.targetSigil.get(), deltaTime, groundFade > 0.01f,
                    ground + engine::Vector3{0.0f, 0.15f, 0.0f}, {0.0f, boss_.idleTimer_ * 0.21f, 0.0f},
                    {sigilScale, 1.0f, sigilScale},
                    {1.0f, 0.10f, 0.18f, groundFade * warningDetailFade * 0.34f});
    if (nightfallLances_.targetSigil)
        nightfallLances_.targetSigil->SetRevealProgress(active ? 1.0f : engine::Easing::SmoothStep01(windup));
    PlaceMagicLayer(nightfallLances_.targetRing.get(), deltaTime, groundFade > 0.01f,
                    ground + engine::Vector3{0.0f, 0.19f, 0.0f}, {0.0f, -boss_.idleTimer_ * 0.40f, 0.0f},
                    {attack.radius, 1.0f, attack.radius}, {1.0f, 0.08f, 0.16f, groundFade * 0.46f});
    PlaceMagicLayer(nightfallLances_.innerRing.get(), deltaTime, groundFade > 0.01f,
                    ground + engine::Vector3{0.0f, 0.21f, 0.0f}, {0.0f, boss_.idleTimer_ * 0.65f, 0.0f},
                    {1.6f, 1.0f, 1.6f},
                    {0.76f, 0.04f, 0.18f, groundFade * warningDetailFade * 0.30f});

    // 詠唱後半に槍を標的の上空へ組み立て、落下前に逃げる余地を残します。
    const float assembly = active ? 1.0f : engine::Easing::SmoothStep01((windup - 0.42f) / 0.48f);
    const float visibleScale = (std::max)(0.05f, assembly);
    const float dissolveProgress = active ? engine::Easing::SmoothStep01((age - damageTime) / 0.52f) : 0.0f;
    const float spearFade = active ? (dissolveProgress < 1.0f ? 1.0f : 0.0f) : assembly;
    const float spearHeight = 15.2f - fall * 10.4f;
    const engine::Vector3 spearCenter = ground + engine::Vector3{0.0f, spearHeight, 0.0f};
    const float spin = boss_.idleTimer_ * 1.9f;
    nightfallLances_.skyParticleTimer -= deltaTime;

    // 天空術式が見えていて、次に粒子を出せる時刻を過ぎた場合にだけ外周から光を集める。
    if (skyFade > 0.08f && nightfallLances_.skyParticleTimer <= 0.0f) {
        // 外周から槍の根元へ光を集め、魔法陣と攻撃のつながりを見せます。
        for (std::int32_t stream = 0; stream < 3; ++stream) {
            const float angle = boss_.idleTimer_ * 1.6f + static_cast<float>(stream) * kTwoPi / 3.0f;
            const engine::Vector3 source = skyCenter + engine::Vector3{std::cos(angle) * skyRadius * 0.82f, -0.16f,
                                                        std::sin(angle) * skyRadius * 0.82f};
            boss_.EmitDirectedPreset(kNightfallLancesChargePreset, source, spearCenter - source, 4.0f);
        }

        nightfallLances_.skyParticleTimer += 0.12f;
    }

    // 槍の芯、逆回転する外光、周囲を回る刃に同じ落下位置と組み立て率を反映します。
    PlaceMagicLayer(nightfallLances_.spearCore.get(), deltaTime, spearFade > 0.01f, spearCenter, {0.0f, spin, 0.0f},
                    {1.50f * visibleScale, 1.20f * visibleScale, 1.50f * visibleScale},
                    {0.045f, 0.018f, 0.09f, spearFade * 0.98f});
    PlaceMagicLayer(nightfallLances_.spearGlow.get(), deltaTime, spearFade > 0.01f, spearCenter,
                    {0.0f, -spin * 0.8f, 0.0f}, {1.62f * visibleScale, 1.22f * visibleScale, 1.62f * visibleScale},
                    {0.87f, 0.10f, 0.36f, spearFade * (0.35f - dissolveProgress * 0.16f)});
    for (size_t index = 0; index < nightfallLances_.barbs.size(); ++index) {
        const float angle = spin + static_cast<float>(index) * kTwoPi / 3.0f;
        const engine::Vector3 offset{std::cos(angle) * 1.08f, 1.15f, std::sin(angle) * 1.08f};
        PlaceMagicLayer(nightfallLances_.barbs[index].get(), deltaTime, spearFade > 0.01f, spearCenter + offset,
                        {0.0f, angle, 0.40f}, {0.34f * visibleScale, 0.48f * visibleScale, 0.34f * visibleScale},
                        {0.25f, 0.025f, 0.19f, spearFade * 0.92f});
    }

    // Update が再計算するディゾルブ値を描画直前に上書きし、槍の形を保ったまま粒状に削ります。
    auto applySpearDissolve = [dissolveProgress](engine::EffectObject3D* effect) {
        if (effect && effect->GetMaterialData()) {
            effect->GetMaterialData()->dissolveFade = dissolveProgress * 0.88f;
        }
    };

    applySpearDissolve(nightfallLances_.spearCore.get());
    applySpearDissolve(nightfallLances_.spearGlow.get());

    for (const auto& barb : nightfallLances_.barbs)
        applySpearDissolve(barb.get());

    // 槍が消え始めるまで粒子タイマーを初期状態に保ち、消散中だけ高さを分けて破片を出します。
    if (!active || age < damageTime) {
        nightfallLances_.dissolveParticleTimer = 0.0f;
    } else if (dissolveProgress < 1.0f) {
        nightfallLances_.dissolveParticleTimer -= deltaTime;

        if (nightfallLances_.dissolveParticleTimer <= 0.0f) {
            for (std::int32_t section = 0; section < 3; ++section) {
                const float angle = boss_.idleTimer_ * 11.0f + static_cast<float>(section) * kTwoPi / 3.0f;
                const float height = 1.6f + static_cast<float>(section) * 2.7f;
                const engine::Vector3 outward{std::cos(angle), 0.55f, std::sin(angle)};
                boss_.EmitDirectedPreset(kNightfallLancesDissolvePreset,
                                   ground + engine::Vector3{outward.x * 0.65f, height, outward.z * 0.65f}, outward, 1.3f);
            }

            nightfallLances_.dissolveParticleTimer = 0.065f;
        }
    }

    nightfallLances_.particleTimer -= deltaTime;

    // 予兆中は槍の組み立てが始まってから、実行中は第二波の手前まで、間隔を空けて溜め粒子を出す。
    if (nightfallLances_.particleTimer <= 0.0f && (active ? age < pulseTime : assembly > 0.05f)) {
        const float phase = boss_.idleTimer_ * 7.0f;

        if (active && age >= impactTime && age < pulseTime) {
            // 着地した槍へ外周の高所からエネルギーが流れ込み、第二波を溜めます。
            const float radius = attack.radius * 0.82f;
            const engine::Vector3 source = ground + engine::Vector3{std::cos(phase) * radius, 5.0f + std::sin(phase * 0.53f) * 2.0f,
                                                    std::sin(phase) * radius};
            const engine::Vector3 destination = ground + engine::Vector3{0.0f, 1.1f, 0.0f};
            boss_.EmitDirectedPreset(kNightfallLancesChargePreset, source, destination - source, 4.6f);
        } else {
            // 予兆または落下中は、地面へ収束させずに槍の周囲から中心へ集める。
            const engine::Vector3 orbit{std::cos(phase) * 2.15f, 0.0f, std::sin(phase) * 2.15f};
            boss_.EmitDirectedPreset(kNightfallLancesChargePreset, spearCenter + orbit, engine::Vector3{-orbit.x, 0.45f, -orbit.z},
                               1.0f);
        }

        // 落下して接地するまでの間は、槍の後ろに上向きの残光を重ねます。
        if (active && age < impactTime) {
            boss_.EmitDirectedPreset(kNightfallLancesTrailPreset, spearCenter + engine::Vector3{0.0f, 1.5f, 0.0f}, {0.0f, 1.0f, 0.0f},
                               1.2f);
        }

        nightfallLances_.particleTimer += 0.045f;
    }

    // 着弾時刻をまたいだフレームだけ、小さな接地エフェクトを出します。
    if (active && age >= impactTime && age - deltaTime < impactTime) {
        boss_.EmitPreset(kNightfallLancesImpactPreset, ground + engine::Vector3{0.0f, 0.30f, 0.0f});
    }

    if (active && age >= pulseTime && age - deltaTime < pulseTime) {
        // 収束後にだけ広域衝撃を放ち、槍の着地と範囲ダメージを別の拍にします。
        boss_.EmitPreset(kNightfallLancesImpactPreset, ground + engine::Vector3{0.0f, 0.65f, 0.0f});

        for (std::int32_t spoke = 0; spoke < 8; ++spoke) {
            const float angle = static_cast<float>(spoke) * kTwoPi / 8.0f;
            boss_.EmitDirectedPreset(kNightfallLancesTrailPreset, ground + engine::Vector3{0.0f, 0.32f, 0.0f},
                               {std::cos(angle), 0.08f, std::sin(angle)}, 16.0f);
        }
    }

    // 外周まで波が届く時刻に一度だけダメージを適用し、第二形態では封印への判定も行います。
    if (active && !nightfallLances_.damageApplied && age >= damageTime) {
        nightfallLances_.damageApplied = true;

        // 衝撃波が判定半径に届いた瞬間、外周も噴き上げて広い攻撃範囲を見せます。
        for (std::int32_t sector = 0; sector < 12; ++sector) {
            const float angle = static_cast<float>(sector) * kTwoPi / 12.0f;
            const float radius = attack.radius * 0.85f;
            boss_.EmitPreset(kNightfallLancesRimPreset,
                       ground + engine::Vector3{std::cos(angle) * radius, 0.24f, std::sin(angle) * radius});
        }

        boss_.DamageTargetAt(ground, attack.radius, 3.0f, attack.damage, DamageType::kPhysical, {0.0f, 5.5f, 0.0f});
        if (boss_.battlePhase_ == 2)
            boss_.TryBreakCrownSeal(ground, boss_.sealAttackStage_);
    }

    // 着地後は地表の光へ収束させ、第二波の開始から判定時刻まで輪を攻撃半径へ広げます。
    const float impactFade =
        active && age >= impactTime ? std::clamp(1.0f - (std::max)(0.0f, age - damageTime) / 0.40f, 0.0f, 1.0f) : 0.0f;
    const float charge = std::clamp((age - impactTime) / (pulseTime - impactTime), 0.0f, 1.0f);
    const float expansion = std::clamp((age - pulseTime) / (damageTime - pulseTime), 0.0f, 1.0f);
    const float impactRadius =
        age < pulseTime ? 1.05f + charge * 0.60f : 1.65f + (attack.radius - 1.65f) * engine::Easing::SmoothStep01(expansion);
    PlaceMagicLayer(nightfallLances_.impactRing.get(), deltaTime, impactFade > 0.01f,
                    ground + engine::Vector3{0.0f, 0.16f, 0.0f}, {}, {impactRadius, 1.0f, impactRadius},
                    {1.0f, 0.20f, 0.32f, impactFade * 0.88f});
    PlaceMagicLayer(nightfallLances_.impactCore.get(), deltaTime, impactFade > 0.01f,
                    ground + engine::Vector3{0.0f, age < pulseTime ? 4.6f - charge * 3.8f : 0.8f, 0.0f}, {},
                    {0.45f + charge * 0.75f + expansion * 2.0f, 0.45f + charge * 0.75f + expansion * 2.0f,
                     0.45f + charge * 0.75f + expansion * 2.0f},
                    {1.0f, 0.38f, 0.76f, impactFade * (0.92f - expansion * 0.62f)});

    // 白い芯と赤い外光は一瞬で消し、槍の外側へ伸びる雷撃を主役にします。
    const float strikeAge = age - impactTime;
    const float strikeFlash = active && strikeAge >= 0.0f
                                  ? std::pow(1.0f - std::clamp(strikeAge / 0.13f, 0.0f, 1.0f), 2.0f)
                                  : 0.0f;
    const engine::Vector3 beamCenter = ground + engine::Vector3{0.0f, 7.25f, 0.0f};
    PlaceMagicLayer(nightfallLances_.impactBeam.get(), deltaTime, strikeFlash > 0.01f, beamCenter, {},
                    {1.80f, 1.45f, 1.80f}, {1.0f, 0.94f, 0.96f, strikeFlash * 0.62f});
    PlaceMagicLayer(nightfallLances_.impactBeamHalo.get(), deltaTime, strikeFlash > 0.01f, beamCenter, {},
                    {2.65f, 1.45f, 2.65f}, {1.0f, 0.08f, 0.14f, strikeFlash * 0.25f});
    const float lightningFade = active && strikeAge >= 0.0f
                                    ? std::pow(1.0f - std::clamp(strikeAge / 0.46f, 0.0f, 1.0f), 0.8f)
                                    : 0.0f;
    for (size_t index = 0; index < nightfallLances_.impactLightning.size(); ++index) {
        const float yaw = static_cast<float>(index) * kPi / 3.0f + 0.17f;
        const float offset = index == 0 ? 0.0f : (index == 1 ? 1.15f : -1.15f);
        PlaceMagicLayer(nightfallLances_.impactLightning[index].get(), deltaTime, lightningFade > 0.01f,
                        ground + engine::Vector3{std::cos(yaw) * offset, 3.65f, std::sin(yaw) * offset},
                        {kPi * 0.5f, yaw, 0.0f},
                        {index == 0 ? 2.35f : 2.05f, 1.0f, 1.25f},
                        {1.0f, 1.0f, 1.0f, lightningFade});
    }

    // 一度目の接地で細い放電を走らせ、第二波の直後に半径まで広げます。
    const float firstArcAge = age - impactTime;
    const float secondArcAge = age - pulseTime;
    const bool secondArc = active && secondArcAge >= 0.0f;
    const float arcAge = secondArc ? secondArcAge : firstArcAge;
    const float arcDuration = secondArc ? 0.48f : 0.68f;
    const float arcProgress = std::clamp(arcAge / arcDuration, 0.0f, 1.0f);
    const float arcFade = active && arcAge >= 0.0f && arcAge < arcDuration
                              ? engine::Easing::SmoothStep01(arcProgress / 0.15f) * std::pow(1.0f - arcProgress, 1.2f)
                              : 0.0f;
    const float arcRadius = attack.radius * (secondArc ? 0.65f + 0.35f * engine::Easing::SmoothStep01(arcProgress)
                                                      : 0.42f + 0.56f * engine::Easing::SmoothStep01(arcProgress));
    PlaceMagicLayer(nightfallLances_.groundArc.get(), deltaTime, arcFade > 0.01f,
                    ground + engine::Vector3{0.0f, 0.31f, 0.0f}, {0.0f, secondArc ? 0.24f : -0.11f, 0.0f},
                    {arcRadius, 1.0f, arcRadius},
                    {1.0f, 1.0f, 1.0f, arcFade * (0.88f + 0.12f * std::sin(age * 74.0f))});

    // 接地点から六方向へ雷を走らせ、地面の放射模様が予告円に埋もれないようにします。
    for (size_t index = 0; index < nightfallLances_.groundLightning.size(); ++index) {
        const float angle = static_cast<float>(index) * kTwoPi / 6.0f + (secondArc ? 0.28f : 0.0f);
        const float halfDistance = arcRadius * 0.50f;
        const engine::Vector3 rayCenter = ground +
            engine::Vector3{std::sin(angle) * halfDistance, 0.37f, std::cos(angle) * halfDistance};
        PlaceMagicLayer(nightfallLances_.groundLightning[index].get(), deltaTime, arcFade > 0.01f,
                        rayCenter, {0.0f, angle, 0.0f}, {0.65f, 1.0f, arcRadius / 8.0f},
                        {1.0f, 1.0f, 1.0f, arcFade * 0.86f});
    }

    // 地表の輪だけに頼らず、体積のある閃光と一段高い衝撃輪を同時に広げます。
    const float blastAge = age - pulseTime;
    const float blastProgress = std::clamp(blastAge / (damageTime - pulseTime), 0.0f, 1.0f);
    const float blastFade =
        active && blastAge >= 0.0f ? std::pow(1.0f - std::clamp(blastAge / 0.58f, 0.0f, 1.0f), 1.5f) : 0.0f;
    const float blastRadius = attack.radius * (0.12f + 0.88f * engine::Easing::SmoothStep01(blastProgress));
    PlaceMagicLayer(nightfallLances_.blastShell.get(), deltaTime, blastFade > 0.01f,
                    ground + engine::Vector3{0.0f, blastRadius * 0.40f, 0.0f}, {},
                    {blastRadius, blastRadius * 0.44f, blastRadius}, {0.55f, 0.65f, 1.0f, blastFade * 0.29f});
    PlaceMagicLayer(nightfallLances_.blastRing.get(), deltaTime, blastFade > 0.01f,
                    ground + engine::Vector3{0.0f, 0.65f + blastProgress * 1.20f, 0.0f}, {0.0f, -boss_.idleTimer_ * 0.70f, 0.0f},
                    {blastRadius, 1.0f, blastRadius}, {0.95f, 0.60f, 1.0f, blastFade * 0.92f});
}
