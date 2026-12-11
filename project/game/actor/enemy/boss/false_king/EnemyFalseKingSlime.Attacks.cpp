#include "game/actor/combat/CombatGroundQuery.h"
#include "engine/graphics/3d/material/MaterialType.h"
#include <cstdint>
#include "Easing.h"
#include "game/actor/enemy/boss/false_king/EnemyFalseKingSlime.Internal.h"
#include "game/actor/enemy/boss/false_king/attacks/FalseKingAttacks.h"

using namespace enemyFalseKingSlimeImplementation;

namespace {
// 生成直後と更新中で同じ配色を使い、透明度だけを呼び出し側の時刻で決める。
engine::Vector4 RoyalShockwaveColor(std::int32_t phase, bool alternate, float alpha) {
    if (phase >= 3) {
        return alternate ? engine::Vector4{0.24f, 0.72f, 1.0f, alpha}
                         : engine::Vector4{0.94f, 0.24f, 1.0f, alpha};
    }
    return alternate ? engine::Vector4{1.0f, 0.24f, 0.72f, alpha}
                     : engine::Vector4{1.0f, 0.76f, 0.08f, alpha};
}
} // namespace

// 通常技と封印戦から使う王冠槍、衝撃波、光線の生成と更新を担当する。

void EnemyFalseKingSlime::PrepareLanceTargets(bool dominionPattern) {
    // 支配形態ではボス中心、通常形態では固定したプレイヤー位置を中心に着弾点を並べます。
    const engine::Vector3 center = dominionPattern ? FindGroundPoint(GetTranslate()) : lockedTargetPosition_;
    const float phaseOffset =
        std::fmod(idleTimer_ * 1.37f + static_cast<float>(automaticAttackSerial_) * 0.83f, kTwoPi);
    for (size_t index = 0; index < lanceTargets_.size(); ++index) {
        // 通常の槍は一発目だけ固定した狙いに直接落とし、残りを周囲へ散らします。
        if (!dominionPattern && index == 0) {
            lanceTargets_[index] = lockedTargetPosition_;
            continue;
        }

        // 六方向を一周として外側の列へ進め、列ごとに角度をずらして地表に投影します。
        const std::int32_t ring = static_cast<std::int32_t>(index) / 6;
        const std::int32_t spoke = static_cast<std::int32_t>(index) % 6;
        const float radius = dominionPattern
                                 ? 7.0f + static_cast<float>(ring) * 7.3f
                                 : 2.7f + static_cast<float>(ring) * 3.4f + static_cast<float>(spoke % 2) * 0.65f;
        const float angle =
            phaseOffset + static_cast<float>(spoke) * kPi / 3.0f + static_cast<float>(ring) * kPi / 7.0f;
        lanceTargets_[index] =
            FindGroundPoint(center + engine::Vector3{std::sin(angle) * radius, 0.0f, std::cos(angle) * radius});
    }
}

void EnemyFalseKingSlime::SpawnNextCrownLance(bool dominionPattern) {
    // 発生番号が有効なら予約済み着弾点に槍を置く。支配形態では開口を0.10秒遅らせる。
    if (actionIndex_ < 0 || actionIndex_ >= static_cast<std::int32_t>(lanceTargets_.size())) {
        return;
    }

    SpawnCrownLance(lanceTargets_[static_cast<size_t>(actionIndex_)], dominionPattern ? 0.10f : 0.0f);
}

void EnemyFalseKingSlime::SpawnCrownLance(const engine::Vector3& groundPosition, float delay, float readyDuration) {
    // 槍と射出口を別の描画物として用意し、着弾点へ向かう姿勢を先に確定します。
    CrownLance lance;
    lance.visual = CreateRoyalMesh("FalseKing_CrownLance_" + std::to_string(crownLances_.size()), kCrownLanceModel,
                                   {1.0f, 1.0f, 1.0f, 1.0f}, battlePhase_ >= 3 ? 1.95f : 1.65f);
    lance.portal =
        CreateRoyalVisual("FalseKing_CrownLancePortal_" + std::to_string(lanceSpawnSerial_), "Gimmicks/portal_surface",
                          engine::MaterialType::kGatePortal,
                          battlePhase_ >= 3 ? engine::Vector4{0.94f, 0.30f, 1.0f, 0.94f} : engine::Vector4{1.0f, 0.66f, 0.18f, 0.94f},
                          battlePhase_ >= 3 ? 2.8f : 2.5f);
    // 槍本体は毎フレーム更新に必須です。生成できなければ、射出口も登録せずに中止します。
    if (!lance.visual) {
        return;
    }

    // 指定地点を地面に合わせ、出現を遅らせる時間・射出前の待機・飛行時間を秒で保持します。
    lance.groundPosition = FindGroundPoint(groundPosition);
    lance.delay = delay;
    lance.readyDuration = (std::max)(readyDuration, 0.08f);
    lance.flightDuration = battlePhase_ >= 3 ? 0.44f : 0.54f;

    // 生成順で中央列から左右へ開き、5本ごとに後方かつ上方の段へ切り替えます。
    const std::int32_t formationIndex = lanceSpawnSerial_++;
    constexpr std::array<std::int32_t, 5> kColumnOpenOrder = {2, 1, 3, 0, 4};
    // 5で割った余りは段内で何本目かを示し、商は段番号です。3段を使い切ったら下段に戻ります。
    const std::int32_t column = kColumnOpenOrder[static_cast<size_t>(formationIndex % 5)];
    const std::int32_t row = (formationIndex / 5) % 3;
    // 列番号2を中心の0とし、左右1列につき2.35ワールド単位ずらします。
    const float sideOffset = static_cast<float>(column - 2) * 2.35f;
    // 攻撃開始時に固定した水平向きから、ボスを基準に射出口のワールド座標を求めます。
    const engine::Vector3 planarForward = NormalizePlanar(lockedDirection_);
    const engine::Vector3 planarRight = {planarForward.z, 0.0f, -planarForward.x};
    const engine::Vector3 bossCenter = GetWorldPosition();
    // 後方と上方への距離は段ごとに増やし、高さには中央列からの距離に比例する補正も加えます。
    lance.portalPosition = bossCenter - planarForward * (1.65f + static_cast<float>(row) * 0.72f) +
                           planarRight * sideOffset +
                           engine::Vector3{0.0f, 3.7f + static_cast<float>(row) * 1.72f + std::abs(sideOffset) * 0.12f, 0.0f};
    // 着弾点より少し上を狙い、射出口から槍が進む方向を決めます。
    const engine::Vector3 impactAim = lance.groundPosition + engine::Vector3{0.0f, 0.55f, 0.0f};
    // 始点と照準点が重なった場合は、正規化の代わりに真下を向けます。
    lance.flightDirection = SafeNormalize(impactAim - lance.portalPosition, {0.0f, -1.0f, 0.0f});

    // 槍の先端が進行方向を向くように姿勢を固定し、射出口の後ろに隠しておきます。
    lance.visual->SetTranslate(lance.portalPosition - lance.flightDirection * 1.25f);
    lance.visual->SetScale({1.12f, 2.35f, 1.12f});
    // 槍モデルの長手方向はローカル−Y、射出口の法線は+Zなので、それぞれ別の軸を飛行方向に合わせます。
    lance.visual->SetQuaternion(MakeAxisToDirectionQuaternion({0.0f, -1.0f, 0.0f}, lance.flightDirection));
    lance.visual->SetQuaternionMaster(true);
    lance.visual->SetIsVisible(false);
    lance.visual->UpdateWorldMatrix(true);

    // 射出口を生成できた場合は、槍の進行方向に面を向け、開口前の小さい状態で隠しておきます。
    if (lance.portal) {
        lance.portal->SetBlendMode(engine::BlendMode::kNormal);
        lance.portal->SetTranslate(lance.portalPosition);
        lance.portal->SetScale({0.16f, 0.16f, 0.16f});
        lance.portal->SetQuaternion(MakeAxisToDirectionQuaternion({0.0f, 0.0f, 1.0f}, lance.flightDirection));
        lance.portal->SetQuaternionMaster(true);
        lance.portal->SetIsVisible(false);

        // 材質パラメータを取得できた場合に、戦闘段階に応じた波と開口前のUVを設定します。
        if (engine::MeshRenderer* renderer = lance.portal->GetMeshRenderer()) {
            if (engine::MeshRenderer::WaterParamForGpu* portal = renderer->GetWaterParamData()) {
                portal->waveSpeed = battlePhase_ >= 3 ? 2.8f : 2.25f;
                portal->waveHeight = 1.18f;
                portal->waveFrequency = 19.0f;
                portal->effectSoftness = 0.56f;
                portal->effectIntensity = 0.08f;
                portal->effectScale = 1.12f;
                portal->effectScaleX = 1.0f;
                portal->effectScaleY = 1.0f;
                portal->effectScaleZ = 0.12f;
                portal->effectType = battlePhase_ >= 3 ? 2.0f : 1.0f;
                portal->flowSpeedX = 0.0f;
                portal->flowSpeedY = 0.0f;
                portal->uvOffsetX = 0.0f;
                portal->uvOffsetY = 0.0f;
                portal->billboardScale = 1.0f;
            }
        }

        lance.portal->UpdateWorldMatrix(true);
    }

    // 描画物と各段階の初期値をまとめて登録し、開口以降は UpdateCrownLances() に任せます。
    crownLances_.push_back(std::move(lance));
}

void EnemyFalseKingSlime::UpdateCrownLances(float deltaTime) {
    // 開口・待機・射出・着弾・消散を同じ局所時刻から評価します。
    auto lance = crownLances_.begin();

    while (lance != crownLances_.end()) {
        // 本体を表示できない槍は、残りの更新・着弾判定から外します。
        if (!lance->visual) {
            lance = crownLances_.erase(lance);
            continue;
        }

        lance->age += deltaTime;
        const float localAge = lance->age - lance->delay;

        // 槍ごとの発生待ち中は、経過時間だけを進めます。
        if (localAge < 0.0f) {
            ++lance;
            continue;
        }

        // ゲートの開口と槍の装填を重ね、開口と待機が済んだ時刻を射出の基準にします。
        const float launchTime = lance->portalOpenDuration + lance->readyDuration;
        // 時間を割合に変える除数は0.01秒以上にし、継続時間がほぼゼロでも割り算を成立させます。
        const float openProgress = SmoothStep01(localAge / (std::max)(lance->portalOpenDuration, 0.01f));
        // 装填は開口時間の35%を過ぎてから始め、残る65%と待機時間の合計で0から1まで進めます。
        const float loadProgress =
            SmoothStep01((localAge - lance->portalOpenDuration * 0.35f) /
                         (std::max)(lance->portalOpenDuration * 0.65f + lance->readyDuration, 0.01f));
        // 射出時刻を引いて飛行開始を0秒にし、飛行時間で割った割合を0〜1に収めます。
        const float flightProgress =
            std::clamp((localAge - launchTime) / (std::max)(lance->flightDuration, 0.01f), 0.0f, 1.0f);
        const bool launched = localAge >= launchTime;
        // 射出時刻に飛行時間を足した地点が着弾です。impactAgeが負なら、まだ着弾していません。
        const float impactAge = localAge - launchTime - lance->flightDuration;
        const float dissolveProgress =
            SmoothStep01((impactAge - lance->impactHoldDuration) / (std::max)(lance->dissolveDuration, 0.01f));
        const float glow = 0.90f + std::sin(localAge * 19.0f) * 0.10f;
        const engine::Vector3 loadedPosition =
            lance->portalPosition + lance->flightDirection * engine::Math::Lerp(-1.32f, 0.48f, loadProgress);
        const engine::Vector3 impactPosition = lance->groundPosition + engine::Vector3{0.0f, 0.72f, 0.0f};
        // 装填の終点と飛行の始点を、射出口から前方0.48ワールド単位に揃えます。
        const engine::Vector3 flightPosition = LerpVector3(lance->portalPosition + lance->flightDirection * 0.48f,
                                                   impactPosition, EaseOutCubic(flightProgress));

        // 予兆中はゲートだけを見せ、槍本体は射出フレームまで完全に隠します。
        lance->visual->SetIsVisible(launched && dissolveProgress < 1.0f);
        lance->visual->SetTranslate(launched ? flightPosition : loadedPosition);
        lance->visual->SetScale({1.10f * glow, 2.35f + (1.0f - flightProgress) * 0.18f, 1.10f * glow});

        // 着弾後の静止時間を終えたら、飛行方向に沿ったクリップで槍を消します。
        if (impactAge >= lance->impactHoldDuration) {
            // 消散率0と1で発光の加算を0にし、中間の0.5だけ加算を最大にします。
            const float edgePeak = 1.0f - std::abs(dissolveProgress * 2.0f - 1.0f);
            lance->visual->SetMaterialType(engine::MaterialType::kDissolve);
            lance->visual->SetBlendMode(engine::BlendMode::kNormal);
            lance->visual->SetEmissive(1.65f + edgePeak * 1.35f);
            lance->visual->SetColor({1.0f, 1.0f, 1.0f, 1.0f});

            {
                engine::Object3D::PortalClipSettings clipSettings;
                clipSettings.enabled = true;
                clipSettings.progress = dissolveProgress;
                clipSettings.center = impactPosition + lance->flightDirection * 0.52f;
                clipSettings.normal = lance->flightDirection;
                clipSettings.edgeWidth = 0.22f - dissolveProgress * 0.10f;
                clipSettings.dissolve = 0.72f - dissolveProgress * 0.16f;
                clipSettings.color =
                    battlePhase_ >= 3 ? engine::Vector4{0.96f, 0.34f, 1.0f, 0.96f} : engine::Vector4{1.0f, 0.66f, 0.18f, 0.96f};
                lance->visual->SetPortalClip(clipSettings);
            }
        }

        lance->visual->Update(deltaTime);
        lance->visual->UpdateWorldMatrix(true);

        // 射出を起点にゲートを閉じ、開閉の進行度をサイズ・透明度・材質にも反映します。
        const float closeProgress =
            SmoothStep01((localAge - launchTime) / (std::max)(lance->portalCloseDuration, 0.01f));
        if (lance->portal) {
            const float portalVisibility = launched ? 1.0f - closeProgress : openProgress;
            const float portalScale = engine::Math::Lerp(0.16f, battlePhase_ >= 3 ? 3.05f : 2.72f, portalVisibility);
            lance->portal->SetIsVisible(portalVisibility > 0.02f);
            lance->portal->SetScale({portalScale, portalScale, portalScale});
            lance->portal->SetColor(battlePhase_ >= 3 ? engine::Vector4{0.94f, 0.30f, 1.0f, 0.94f * portalVisibility}
                                                      : engine::Vector4{1.0f, 0.66f, 0.18f, 0.94f * portalVisibility});
            // 描画部品に開口の材質データがあるときだけ、更新済みの開閉の割合をシェーダーへ送る。
            if (engine::MeshRenderer* renderer = lance->portal->GetMeshRenderer()) {
                if (engine::MeshRenderer::WaterParamForGpu* portal = renderer->GetWaterParamData()) {
                    portal->effectIntensity = 0.08f + portalVisibility * 1.74f;
                    portal->uvOffsetY = portalVisibility;
                    portal->uvOffsetX =
                        (launched ? 1.0f - closeProgress : openProgress) * (0.42f + 0.58f * loadProgress);
                }
            }

            lance->portal->Update(deltaTime);
            lance->portal->UpdateWorldMatrix(true);
        }

        // 飛行中だけ、槍の進行方向に沿って残光を間欠的に出します。
        lance->particleTimer -= deltaTime;

        if (lance->particleTimer <= 0.0f && launched && flightProgress < 0.96f) {
            EmitDirectedPreset(kLanceTrailPreset, flightPosition, lance->flightDirection,
                               1.15f + flightProgress * 0.70f);
            // 0.08秒を代入せず加えることで、今回のフレームで間隔を過ぎた分を次の発生へ持ち越します。
            lance->particleTimer += 0.08f;
        }

        // 到達時の演出と封印破壊の試行は、槍ごとに一度だけ行います。
        if (flightProgress >= 1.0f && !lance->impactPlayed) {
            lance->impactPlayed = true;
            EmitDirectedPreset(kLanceImpactPreset, lance->groundPosition, {0.0f, 1.0f, 0.0f}, 1.35f);
            TryBreakCrownSeal(lance->groundPosition);
        }

        // 着弾ダメージは技ごとの攻撃設定を使い、着弾地点から外向きに吹き飛ばします。
        // 描画の消散完了まで待たず、飛行率が初めて1になった時点でダメージ条件を評価します。
        if (flightProgress >= 1.0f && !lance->damageApplied) {
            const EnemyAttackDefinition& attack = currentAttack_ == AttackKind::kCrownDominion
                                                      ? GetAttackDefinition(kCrownDominionAttackId)
                                                      : GetAttackDefinition(kCrownLanceRainAttackId);
            engine::Vector3 knockbackDirection =
                GetTarget() ? NormalizePlanar(GetTarget()->GetWorldPosition() - lance->groundPosition) : lockedDirection_;
            DamageTargetAt(lance->groundPosition, attack.radius + (GetTarget() ? GetTarget()->GetCollisionRadius() : 0.0f),
                           3.8f, attack.damage, DamageType::kExplosion,
                           {knockbackDirection.x * 7.0f, 7.5f, knockbackDirection.z * 7.0f});
            lance->damageApplied = true;
        }

        // 消散が終わった槍を取り除き、次の槍の更新へ進みます。
        if (localAge >= launchTime + lance->flightDuration + lance->impactHoldDuration + lance->dissolveDuration) {
            lance = crownLances_.erase(lance);
            continue;
        }

        ++lance;
    }
}

void EnemyFalseKingSlime::SpawnRoyalWaves() {
    // 三つの波に開始時刻をずらして持たせ、回避の間隔を作ります。
    const EnemyAttackDefinition& attack = GetAttackDefinition(kRoyalShockwaveAttackId);

    // 着地後は柔らかな白い波を使わず、金属質の波頭と王冠片で危険な攻撃として見せます。
    // 三発を明確に数えられる間隔で出し、等速の波として回避判断を可能にします。
    constexpr std::int32_t kWaveCount = 3;
    const float waveDelay = battlePhase_ >= 3 ? 1.00f : 1.12f;
    const float waveLifetime = battlePhase_ >= 3 ? 2.40f : 2.65f;

    for (std::int32_t index = 0; index < kWaveCount; ++index) {
        RoyalWave wave;
        // 隣り合う波を色で区別し、各波に本体と内側の発光用メッシュを作ります。
        const bool alternateColor = index % 2 != 0;
        wave.alternateColor = alternateColor;
        const engine::Vector4 waveColor = RoyalShockwaveColor(battlePhase_, alternateColor, 0.96f);
        wave.visual = CreateRoyalMesh("FalseKing_RoyalWave_" + std::to_string(index), kRoyalShockwaveWallModel,
                                      waveColor, battlePhase_ >= 3 ? 3.4f : 3.0f);
        wave.glow =
            CreateRoyalMesh("FalseKing_RoyalWaveCore_" + std::to_string(index), kRoyalShockwaveWallModel,
                            battlePhase_ >= 3 ? engine::Vector4{0.86f, 0.78f, 1.0f, 0.72f} : engine::Vector4{1.0f, 0.94f, 0.46f, 0.72f},
                            battlePhase_ >= 3 ? 5.4f : 4.8f);
        // 本体を作れなかった波だけ飛ばし、次の波の生成を続けます。
        if (!wave.visual) {
            continue;
        }

        // 本体と補助光を加算合成に揃え、照明や環境反射の影響を切ります。
        wave.visual->SetBlendMode(engine::BlendMode::kAdd);
        wave.visual->SetEnableLighting(false);
        wave.visual->SetEnableEnvMap(false);
        wave.visual->SetMetallic(0.0f);

        // 補助光を作れた波だけ、発光メッシュにも同じ加算・照明条件を設定する。
        if (wave.glow) {
            wave.glow->SetBlendMode(engine::BlendMode::kAdd);
            wave.glow->SetEnableLighting(false);
            wave.glow->SetEnableEnvMap(false);
            wave.glow->SetMetallic(0.0f);
        }

        // ボス直下を中心に各波の待機時間と半径を設定します。前の半径は初回の命中判定にも使います。
        wave.center = FindGroundPoint(GetTranslate()) + engine::Vector3{0.0f, 0.04f, 0.0f};
        wave.delay = static_cast<float>(index) * waveDelay;
        wave.lifetime = waveLifetime;
        wave.startRadius = 0.82f + static_cast<float>(index) * 0.08f;
        wave.endRadius = attack.maxRange * (0.90f + static_cast<float>(index) * 0.022f);
        wave.previousRadius = wave.startRadius;
        wave.particleTimer = static_cast<float>(index) * 0.025f;
        // 最初の波だけ表示し、後続の波はそれぞれの待機時間を過ぎるまで隠します。
        wave.visual->SetTranslate(wave.center);
        wave.visual->SetScale({wave.startRadius, 1.45f, wave.startRadius});
        wave.visual->SetIsVisible(index == 0);
        wave.visual->UpdateWorldMatrix(true);

        if (wave.glow) {
            wave.glow->SetTranslate(wave.center + engine::Vector3{0.0f, 0.025f, 0.0f});
            wave.glow->SetScale({wave.startRadius * 0.982f, 0.92f, wave.startRadius * 0.982f});
            wave.glow->SetIsVisible(index == 0);
            wave.glow->UpdateWorldMatrix(true);
        }

        // 準備した波を UpdateRoyalWaves() に渡し、生成後の拡大と命中判定を任せます。
        royalWaves_.push_back(std::move(wave));
    }
}

void EnemyFalseKingSlime::UpdateRoyalWaves(float deltaTime) {
    // 前フレームと現在の半径の間だけを命中範囲にし、波の内側を再判定しません。
    auto wave = royalWaves_.begin();

    while (wave != royalWaves_.end()) {
        // 本体が失われた波は、見えないまま命中判定が残らないようここで取り除きます。
        if (!wave->visual) {
            wave = royalWaves_.erase(wave);
            continue;
        }

        // 波ごとの待機時間を引き、拡大を始めた時点をローカル時刻のゼロにします。
        wave->age += deltaTime;
        const float localAge = wave->age - wave->delay;

        if (localAge < 0.0f) {
            ++wave;
            continue;
        }

        // 半径は時間に比例して広げ、波頭の高さと終盤の透明度だけ個別に変えます。
        const float progress = std::clamp(localAge / (std::max)(wave->lifetime, 0.01f), 0.0f, 1.0f);
        const float radius = engine::Math::Lerp(wave->startRadius, wave->endRadius, progress);
        const float crest = std::sin(progress * kPi);
        const float verticalScale = 1.45f + crest * 0.62f;
        const float waveAlpha = (1.0f - SmoothStep01((progress - 0.68f) / 0.32f)) * 0.96f;
        const float lift = 0.025f;
        wave->visual->SetIsVisible(progress < 1.0f);
        wave->visual->SetTranslate(wave->center + engine::Vector3{0.0f, lift, 0.0f});
        wave->visual->SetScale({radius, verticalScale, radius});
        wave->visual->SetRotationY(wave->age * (battlePhase_ >= 3 ? 2.2f : 1.65f));
        wave->visual->SetColor(RoyalShockwaveColor(battlePhase_, wave->alternateColor, waveAlpha));
        wave->visual->Update(deltaTime);
        wave->visual->UpdateWorldMatrix(true);

        // 発光用メッシュは本体の少し内側・上側に重ね、逆向きに回します。
        if (wave->glow) {
            wave->glow->SetIsVisible(progress < 1.0f);
            wave->glow->SetTranslate(wave->center + engine::Vector3{0.0f, lift + 0.04f, 0.0f});
            wave->glow->SetScale({radius * 0.982f, verticalScale * 0.64f, radius * 0.982f});
            wave->glow->SetRotationY(-wave->age * (battlePhase_ >= 3 ? 2.8f : 2.1f));
            wave->glow->SetColor(battlePhase_ >= 3 ? engine::Vector4{0.86f, 0.78f, 1.0f, waveAlpha * 0.72f}
                                                   : engine::Vector4{1.0f, 0.94f, 0.46f, waveAlpha * 0.72f});
            wave->glow->Update(deltaTime);
            wave->glow->UpdateWorldMatrix(true);
        }

        // 薄くなる終盤に入るまでは、波頭の周囲に粒子と破片を一定間隔で出します。
        wave->particleTimer -= deltaTime;

        if (wave->particleTimer <= 0.0f && progress < 0.88f) {
            constexpr std::int32_t kCrestPointCount = 8;
            const float rotationOffset = wave->age * 2.4f;

            for (std::int32_t pointIndex = 0; pointIndex < kCrestPointCount; ++pointIndex) {
                const float angle =
                    rotationOffset + static_cast<float>(pointIndex) * kTwoPi / static_cast<float>(kCrestPointCount);
                const engine::Vector3 direction = {std::sin(angle), 0.24f, std::cos(angle)};
                const engine::Vector3 crestPosition =
                    wave->center + engine::Vector3{direction.x * radius, 0.52f + crest * 0.38f, direction.z * radius};
                EmitDirectedPreset(kShockwaveCrestPreset, crestPosition, direction, 1.0f + crest * 0.48f);
                EmitDirectedPreset(kShockwaveShardPreset, crestPosition + engine::Vector3{0.0f, 0.12f, 0.0f}, direction,
                                   0.88f + crest * 0.36f);
            }

            wave->particleTimer += 0.09f;
        }

        // 一つの波で同じ対象に複数回当たらないよう、命中済みの波は判定を省きます。
        if (!wave->hitTarget && GetTarget()) {
            const float distance = PlanarDistance(GetTarget()->GetWorldPosition(), wave->center);
            // 球の中心だけでなく端が波に触れた場合も拾い、さらに0.82ワールド単位の余裕を両側に取ります。
            const float padding = GetTarget()->GetCollisionRadius() + 0.82f;

            // 波の上を飛び越えられるよう、接地付近だけを当たりにします。
            // 前回から今回まで波頭が通った区間を調べるので、フレーム間隔が長くても波が対象を飛び越えません。
            if (distance >= wave->previousRadius - padding && distance <= radius + padding &&
                std::abs(GetTarget()->GetWorldPosition().y - wave->center.y) <= 2.25f) {
                const EnemyAttackDefinition& attack = GetAttackDefinition(kRoyalShockwaveAttackId);
                const engine::Vector3 direction = NormalizePlanar(GetTarget()->GetWorldPosition() - wave->center);
                DamageTargetAt(GetTarget()->GetWorldPosition(), padding, 2.25f, attack.damage, DamageType::kExplosion,
                               {direction.x * 8.0f, 5.4f, direction.z * 8.0f});
                wave->hitTarget = true;
            }
        }

        // 現在半径を次フレームの内端として記録し、寿命を過ぎた波は片付けます。
        wave->previousRadius = radius;

        if (progress >= 1.0f) {
            wave = royalWaves_.erase(wave);
            continue;
        }

        ++wave;
    }
}

// 光線を初期射線と同じ本数・幅で、ボスの足元から放射状に予告する。
void EnemyFalseKingSlime::ShowRoyalBeamTelegraph(bool dominion, const EnemyAttackDefinition& attack, float progress,
                                               const engine::Vector4& warningColor) {
    const std::int32_t count = RoyalBeamCount(dominion, battlePhase_);
    const float step = kTwoPi / static_cast<float>(count);
    const float fanCenter = std::atan2(lockedDirection_.x, lockedDirection_.z) +
                            static_cast<float>(count - 1) * 0.5f * step;

    ShowAttackTelegraphLaneFan(FindGroundPoint(GetTranslate()),
                              {std::sin(fanCenter), 0.0f, std::cos(fanCenter)}, attack.maxRange,
                              RoyalBeamHalfWidth(dominion, attack.radius) * 2.0f,
                              count, 0.0f, step, progress, warningColor);
}

void EnemyFalseKingSlime::SpawnRoyalBeams(bool dominionPattern) {
    // 形態に合わせた本数を放射状に配置し、ビームごとに回転方向を交互にします。
    const EnemyAttackDefinition& attack =
        GetAttackDefinition(dominionPattern ? kCrownDominionAttackId : kRoyalCrossAttackId);
    const std::int32_t beamCount = RoyalBeamCount(dominionPattern, battlePhase_);
    const float baseAngle = std::atan2(lockedDirection_.x, lockedDirection_.z);

    for (std::int32_t index = 0; index < beamCount; ++index) {
        // 攻撃本体のメッシュに、生成できれば補助光を重ねます。
        RoyalBeam beam;
        beam.visual = CreateRoyalMesh("FalseKing_RoyalBeam_" + std::to_string(index), kRoyalBeamModel,
                                      {1.0f, 1.0f, 1.0f, 1.0f}, dominionPattern ? 2.1f : 1.75f);
        beam.glow =
            CreateRoyalVisual("FalseKing_RoyalBeamGlow_" + std::to_string(index), "Primitives/cube", engine::MaterialType::kLaser,
                              dominionPattern ? engine::Vector4{0.82f, 0.16f, 1.0f, 0.38f} : engine::Vector4{1.0f, 0.62f, 0.08f, 0.38f},
                              dominionPattern ? 2.2f : 1.8f);
        // 本体が無いビームは、描画と命中判定の対象に登録しません。
        if (!beam.visual) {
            continue;
        }

        // ボスの足元を回転の中心とし、間隔を等分して、出現時刻と回転方向をビームごとに変えます。
        beam.origin = FindGroundPoint(GetTranslate());
        beam.origin.y += dominionPattern ? 0.48f : 0.38f;
        beam.delay = static_cast<float>(index) * (dominionPattern ? 0.045f : 0.06f);
        beam.lifetime = attack.activeDuration;
        beam.angle = baseAngle + static_cast<float>(index) * kTwoPi / static_cast<float>(beamCount);
        beam.angularSpeed = (dominionPattern ? 0.56f : 0.78f) * (index % 2 == 0 ? 1.0f : -1.0f);
        beam.length = attack.maxRange;
        beam.width = RoyalBeamHalfWidth(dominionPattern, attack.radius);
        beam.damageTimer = 0.0f;
        // 本体と補助光は待機時間が明けるまで隠しておきます。
        beam.visual->SetIsVisible(false);
        beam.visual->UpdateWorldMatrix(true);

        if (beam.glow) {
            beam.glow->SetIsVisible(false);
            beam.glow->UpdateWorldMatrix(true);
        }

        // 姿勢と攻撃範囲をひとまとめにし、以降の回転と判定を UpdateRoyalBeams() へ渡します。
        royalBeams_.push_back(std::move(beam));
    }
}

void EnemyFalseKingSlime::UpdateRoyalBeams(float deltaTime) {
    // 光の立ち上がりと消え際を判定から除き、視認できる中央区間だけ攻撃します。
    auto beam = royalBeams_.begin();

    while (beam != royalBeams_.end()) {
        // 見える本体を失ったビームは、このフレーム以降の表示と命中判定から外します。
        if (!beam->visual) {
            beam = royalBeams_.erase(beam);
            continue;
        }

        // ビームごとの開始待ちを経過時間から引き、待機中は角度も進めません。
        beam->age += deltaTime;
        const float localAge = beam->age - beam->delay;

        if (localAge < 0.0f) {
            ++beam;
            continue;
        }

        // 寿命の前後だけ強度を補間し、回転方向に沿って根元から半分進んだ位置をメッシュの中心にします。
        const float progress = std::clamp(localAge / (std::max)(beam->lifetime, 0.01f), 0.0f, 1.0f);
        const float envelope = (std::min)(SmoothStep01(progress / 0.12f), SmoothStep01((1.0f - progress) / 0.14f));
        beam->angle += beam->angularSpeed * deltaTime;
        const engine::Vector3 direction = {std::sin(beam->angle), 0.0f, std::cos(beam->angle)};
        const engine::Vector3 center = beam->origin + direction * (beam->length * 0.5f);
        const float pulse = 0.92f + std::sin(localAge * 18.0f) * 0.08f;
        beam->visual->SetIsVisible(envelope > 0.01f);
        beam->visual->SetTranslate(center);
        beam->visual->SetRotationY(beam->angle);
        beam->visual->SetScale({beam->width * pulse, 0.85f + envelope * 0.15f, beam->length * 0.5f});
        beam->visual->SetColor({1.0f, 1.0f, 1.0f, 1.0f});
        beam->visual->Update(deltaTime);
        beam->visual->UpdateWorldMatrix(true);

        // 補助光があれば、本体と同じ角度で少し上に重ね、強度に合わせて透明度を変えます。
        if (beam->glow) {
            beam->glow->SetIsVisible(envelope > 0.01f);
            beam->glow->SetTranslate(center + engine::Vector3{0.0f, 0.08f, 0.0f});
            beam->glow->SetRotationY(beam->angle);
            beam->glow->SetScale({beam->width * pulse, 0.26f + envelope * 0.10f, beam->length * 0.5f});
            beam->glow->SetColor({battlePhase_ >= 3 ? 0.82f : 1.0f, battlePhase_ >= 3 ? 0.16f : 0.56f,
                                  battlePhase_ >= 3 ? 1.0f : 0.08f, envelope * 0.80f});
            beam->glow->Update(deltaTime);
            beam->glow->UpdateWorldMatrix(true);
        }

        // 明るさが閾値を超えた間だけ、ビームの範囲とダメージ間隔を判定します。
        if (envelope > 0.65f) {
            DamageTargetOnBeam(*beam, deltaTime);
        }

        // 寿命を終えたビームは、補助光を含めてリストから取り除きます。
        if (progress >= 1.0f) {
            beam = royalBeams_.erase(beam);
            continue;
        }

        ++beam;
    }
}

std::unique_ptr<engine::Object3D> EnemyFalseKingSlime::CreateRoyalVisual(const std::string& name, const std::string& model,
                                                                 engine::MaterialType materialType, const engine::Vector4& color,
                                                                 float emissive) const {
    // 特殊材質の演出物には衝突を付けず、実ダメージは攻撃側の時刻処理で管理します。
    // 描画オブジェクトの初期化に必要な共通部がない場合は生成失敗を返します。
    if (!GetObjectCommon()) {
        return nullptr;
    }

    auto visual = std::make_unique<engine::Object3D>();
    visual->Initialize(GetObjectCommon());
    visual->SetName(name);
    visual->SetClassName("EnemyVisualPart");
    visual->SetModel(model);
    visual->SetColliderType(engine::ColliderType::kNone);
    visual->SetCollisionAttribute(0);
    visual->SetCollisionMask(0);
    visual->SetMaterialType(materialType);

    // 通常描画の発光コアと特殊マテリアルの外周を重ねても暗くならないようにします。
    visual->SetBlendMode(engine::BlendMode::kAdd);
    visual->SetSelectedLighting(0);
    visual->SetEnableLighting(false);
    visual->SetEnableEnvMap(false);
    visual->SetColor(color);
    visual->SetEmissive(emissive);
    visual->SetRoughness(0.18f);
    visual->SetMetallic(0.0f);

    // 特殊材質のパラメータを取得できたときだけ、王冠と衝撃波で波や流れの強さを切り替えます。
    if (engine::MeshRenderer* renderer = visual->GetMeshRenderer()) {
        if (engine::MeshRenderer::WaterParamForGpu* parameter = renderer->GetWaterParamData()) {
            const bool shockwave = materialType == engine::MaterialType::kShockwave;
            const bool crown = materialType == engine::MaterialType::kCrownUnlock;
            parameter->waveSpeed = shockwave ? 2.0f : 3.1f;
            parameter->waveHeight = shockwave ? 0.18f : 0.34f;
            parameter->waveFrequency = shockwave ? 5.8f : 3.6f;
            parameter->flowSpeedX = crown ? 0.10f : 0.04f;
            parameter->flowSpeedY = crown ? 0.42f : 0.74f;
            parameter->effectType = shockwave ? 1.0f : 0.0f;
            parameter->effectScale = crown ? 1.18f : 0.88f;
            parameter->effectSoftness = crown ? 0.48f : 0.28f;
            parameter->effectIntensity = crown ? 1.72f : 1.62f;
            parameter->billboardScale = 1.0f;
        }
    }

    return visual;
}

std::unique_ptr<engine::Object3D> EnemyFalseKingSlime::CreateRoyalMesh(const std::string& name, const std::string& model,
                                                               const engine::Vector4& color, float emissive) const {
    // 通常 PBR で描く王冠部品を作り、光の演出物とは別に保持します。
    // 描画共通部が利用できない場合は、呼び出し側に生成失敗を返します。
    if (!GetObjectCommon()) {
        return nullptr;
    }

    auto visual = std::make_unique<engine::Object3D>();
    visual->Initialize(GetObjectCommon());
    visual->SetName(name);
    visual->SetClassName("EnemyVisualPart");
    visual->SetModel(model);
    // 王冠や槍の外見を描画専用にし、接触判定は個々の攻撃更新に任せます。
    visual->SetColliderType(engine::ColliderType::kNone);
    visual->SetCollisionAttribute(0);
    visual->SetCollisionMask(0);
    // 特殊材質の補助光と重ねる土台として、環境反射を使う金属の質感を設定します。
    visual->SetMaterialType(engine::MaterialType::kStandard);
    visual->SetBlendMode(engine::BlendMode::kNone);
    visual->SetEnableLighting(true);
    visual->SetEnableEnvMap(true);
    visual->SetEnvIntensity(0.72f);
    visual->SetColor(color);
    visual->SetEmissive(emissive);
    visual->SetRoughness(0.22f);
    visual->SetMetallic(0.55f);
    return visual;
}

engine::Vector3 EnemyFalseKingSlime::FindGroundPoint(const engine::Vector3& samplePosition) const {
    // 地形照会が失敗した場合は配置時の高さを基準にします。
    return combatGroundQuery::FindGroundPoint(samplePosition, this, {16.0f, 34.0f},
                                              authoredStateCaptured_ ? authoredPosition_.y : GetTranslate().y);
}

void EnemyFalseKingSlime::DamageTargetAt(const engine::Vector3& center, float radius, float verticalTolerance, float damage,
                                         DamageType damageType, const engine::Vector3& knockback) {
    // 水平距離と高さを両方満たした対象へ、共通のダメージイベントを送ります。
    // 対象がいない・撃破済み・非表示のいずれかなら、攻撃判定を行いません。
    if (!GetTarget() || GetTarget()->IsDead() || !GetTarget()->GetIsVisible()) {
        return;
    }

    const engine::Vector3 targetPosition = GetTarget()->GetWorldPosition();

    // 高さに余裕があっても水平範囲外なら当たらず、見下ろした距離が近くても上下に離れていれば回避できます。
    if (std::abs(targetPosition.y - center.y) > verticalTolerance || PlanarDistance(targetPosition, center) > radius) {
        return;
    }

    // 条件を満たしたときだけ、攻撃者と吹き飛ばしを含めたダメージイベントを発行します。
    DamageEvent event;
    event.target = GetTarget();
    event.attacker = this;
    event.damageAmount = damage;
    event.damageType = damageType;
    event.knockbackVelocity = knockback;
    EventManager::GetInstance()->Dispatch(event);
}

void EnemyFalseKingSlime::PrepareSealNightfallSatellites() {
    // 封印戦専用の小槍を個別の着弾時刻で準備します。
    // 前回の小槍の描画物と命中履歴を破棄してから、今回の素材を用意します。
    sealNightfallSatellites_ = {};
    // 読み込めた素材を非表示で再生待機させます。読み込めなかった層は空のまま返します。
    auto makeEffect = [this](const char* path, const std::string& name) {
        auto effect = std::make_unique<engine::EffectObject3D>();
        effect->Initialize(GetObjectCommon());
        if (!effect->LoadFromJson(path))
            return std::unique_ptr<engine::EffectObject3D>{};
        effect->SetName(name);
        effect->SetIsVisible(false);
        effect->Play(10.0f);
        return effect;
    };

    // 各槍に地面の印・槍の芯・外側の光を割り当て、着弾を0.23秒ずつずらします。
    for (size_t index = 0; index < sealNightfallSatellites_.size(); ++index) {
        auto& satellite = sealNightfallSatellites_[index];
        const std::string suffix = std::to_string(index);
        satellite.sigil = makeEffect(kNightfallLancesRingEffect, "FalseKing_SealSpearSigil_" + suffix);
        satellite.core = makeEffect(kNightfallLancesCoreEffect, "FalseKing_SealSpearCore_" + suffix);
        satellite.glow = makeEffect(kNightfallLancesGlowEffect, "FalseKing_SealSpearGlow_" + suffix);
        satellite.impactAge = 0.92f + 0.23f * static_cast<float>(index);
    }
}

void EnemyFalseKingSlime::UpdateSealNightfallSatellites(float deltaTime, bool active) {
    // 第二形態に限って周囲の小槍を順に落とし、命中は各槍一度に制限します。
    if (battlePhase_ != 2)
        return;
    // 固定した狙いを中心に、ボスから見た前と右を配置の基準にします。
    const engine::Vector3 center = lockedTargetPosition_;
    const engine::Vector3 forward = NormalizePlanar(center - GetTranslate());
    const engine::Vector3 right{forward.z, 0.0f, -forward.x};
    const float spread = CrownFinaleTuning::Get().sealSatelliteSpread;
    const float age = attacks_->nightfallLances.nightfallLances_.activeAge;

    for (size_t index = 0; index < sealNightfallSatellites_.size(); ++index) {
        auto& satellite = sealNightfallSatellites_[index];
        const float side = static_cast<float>(index) - 1.0f;
        const engine::Vector3 offset = right * (side * spread) + forward * (index == 1 ? spread * 0.85f : spread * 0.25f);
        satellite.ground = FindGroundPoint(center + offset);
        // 予兆中は槍を空中に留め、実行中は各槍の着弾時刻を基準に落下と消散を計算します。
        const float untilImpact = satellite.impactAge - age;
        const float fall = active ? engine::Easing::SmoothStep01((age - satellite.impactAge + 0.34f) / 0.34f) : 0.0f;
        const float fade = active ? std::clamp((satellite.impactAge + 0.38f - age) / 0.38f, 0.0f, 1.0f) : 1.0f;
        const float warning = active ? std::clamp(untilImpact / 0.45f, 0.0f, 1.0f) : 1.0f;
        // 地面の予兆は着弾前に薄くし、空中の芯と光は同じ位置で逆向きに回します。
        PlaceMagicLayer(satellite.sigil.get(), deltaTime, warning > 0.01f,
                        satellite.ground + engine::Vector3{0.0f, 0.23f, 0.0f}, {0.0f, idleTimer_ * 0.55f, 0.0f},
                        {1.45f, 1.0f, 1.45f}, {0.95f, 0.18f, 0.70f, warning * 0.80f});
        const engine::Vector3 spearCenter = satellite.ground + engine::Vector3{0.0f, 10.5f - fall * 7.1f, 0.0f};
        const bool spearVisible = (!active || age < satellite.impactAge + 0.38f) && fade > 0.01f;
        PlaceMagicLayer(satellite.core.get(), deltaTime, spearVisible, spearCenter, {0.0f, idleTimer_ * 2.5f, 0.0f},
                        {0.68f, 0.75f, 0.68f}, {0.08f, 0.02f, 0.16f, fade});
        PlaceMagicLayer(satellite.glow.get(), deltaTime, spearVisible, spearCenter, {0.0f, -idleTimer_ * 2.0f, 0.0f},
                        {0.78f, 0.80f, 0.78f}, {0.88f, 0.14f, 0.72f, fade * 0.55f});
        // 着弾時刻を越えた小槍だけ、衝撃とダメージを一回発生させます。
        if (active && !satellite.damageApplied && age >= satellite.impactAge) {
            satellite.damageApplied = true;
            EmitPreset(kNightfallLancesImpactPreset, satellite.ground + engine::Vector3{0.0f, 0.25f, 0.0f});
            DamageTargetAt(satellite.ground, 1.5f, 2.8f, GetAttackDefinition(kNightfallLancesAttackId).damage * 0.42f,
                           DamageType::kPhysical, {0.0f, 3.0f, 0.0f});
        }
    }
}

void EnemyFalseKingSlime::DamageTargetOnBeam(RoyalBeam& beam, float deltaTime) {
    // ビーム方向への射影と横方向の幅で判定し、命中後は短い再判定間隔を設けます。
    // 攻撃可能な対象がいるフレームだけ再判定の待ち時間を進めます。
    if (!GetTarget() || GetTarget()->IsDead() || !GetTarget()->GetIsVisible()) {
        return;
    }

    beam.damageTimer = (std::max)(0.0f, beam.damageTimer - deltaTime);

    // 前回命中後の待ち時間が残る場合は、このフレームで距離を再判定しない。
    if (beam.damageTimer > 0.0f) {
        return;
    }

    // 中心線への射影で、ビームの始点から終点までの範囲と高さを確認します。
    const engine::Vector3 direction = {std::sin(beam.angle), 0.0f, std::cos(beam.angle)};
    const engine::Vector3 toTarget = GetTarget()->GetWorldPosition() - beam.origin;
    // 根元からの変位を水平単位ベクトルへ射影します。負は背後、beam.length超過は先端より先です。
    const float projection = toTarget.x * direction.x + toTarget.z * direction.z;
    if (projection < 0.0f || projection > beam.length ||
        std::abs(GetTarget()->GetWorldPosition().y - beam.origin.y) > 3.0f) {
        return;
    }

    // 中心線に沿う成分を引き、残りの水平距離をビーム半幅と対象の半径で判定します。
    // 変位から中心線上の成分を引いた残りが横ずれです。XとZの長さをビームの半幅と比較します。
    const float lateralX = toTarget.x - direction.x * projection;
    const float lateralZ = toTarget.z - direction.z * projection;
    const float lateralDistance = std::sqrt(lateralX * lateralX + lateralZ * lateralZ);

    if (lateralDistance > beam.width + GetTarget()->GetCollisionRadius()) {
        return;
    }

    // 発動中の技から威力を選び、ビームの横へ押し出す電撃を発行します。
    const EnemyAttackDefinition& attack =
        GetAttackDefinition(currentAttack_ == AttackKind::kCrownDominion ? kCrownDominionAttackId : kRoyalCrossAttackId);
    const engine::Vector3 side = {direction.z, 0.0f, -direction.x};
    DamageEvent event;
    event.target = GetTarget();
    event.attacker = this;
    event.damageAmount = attack.damage;
    event.damageType = DamageType::kElectric;
    event.knockbackVelocity = {side.x * 7.0f, 3.8f, side.z * 7.0f};
    EventManager::GetInstance()->Dispatch(event);
    // 次の判定を0.72秒遅らせ、触れ続けたときの連続命中を防ぎます。
    beam.damageTimer = 0.72f;
}
