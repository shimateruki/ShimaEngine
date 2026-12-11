#define NOMINMAX
#include "engine/graphics/3d/material/MaterialType.h"
#include <cstdint>
#include "game/scene/select/GameSelectScene.h"
#include "ParticleSystem.h"
#include "DebugConsole.h"
#include "game/system/progress/StageManager.h"
#include "GpuParticleManager.h"
#include "ParticleSystem.h"
#include "MeshEffectManager.h"
#include "game/system/settings/GameAudioSettings.h"
#include "CollisionConfig.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <sstream>
#include "game/scene/select/GameSelectScene.Internal.h"
using namespace stageSelectDetail;

// レイアウトが揃った直後に、見える地面と判定専用の床を区別して有効にする。
void GameSelectScene::InitializeStageTerrain() {
    auto configureFloor = [](engine::Object3D* object, bool visible) {
        // 旧レイアウトで使わない床や、配置していない島の判定は設定しない。
        if (!object) {
            return;
        }
        object->SetIsVisible(visible);
        object->SetCollisionAttribute(engine::collisionCategories::Get("ground"));
        object->SetCollisionMask(kStageSelectSolidMask);
    };

    const auto& stages = StageManager::GetInstance()->GetStages();
    for (std::int32_t stageIndex = 0; stageIndex < static_cast<std::int32_t>(stages.size()); ++stageIndex) {
        // 島と橋は配置した材質で描き、通れる地面として登録する。
        const std::string index = std::to_string(stageIndex);
        configureFloor(FindObjectByName("StageIsland_" + index), true);
        configureFloor(FindObjectByName("StageSelect_Bridge_" + index), true);

        // 島の短冊判定と、旧レイアウトの十字判定は表示を消して接地だけに使う。
        const std::string floorPrefix = "StageIslandCollision_" + index + "_";
        for (std::int32_t strip = 0; strip < kStageIslandCollisionStripCount; ++strip) {
            configureFloor(FindObjectByName(floorPrefix + std::to_string(strip)), false);
        }
        for (const char* axis : {"X", "Z"}) {
            configureFloor(FindObjectByName(floorPrefix + axis), false);
        }
    }
}

// 選択中の目印とクリア報酬を、このフレームの選択・記録から描き分ける。
void GameSelectScene::UpdateStageSelectDecorations(float deltaTime) {
    const auto& stages = StageManager::GetInstance()->GetStages();
    const float pulse = (std::sin(stageSelectTime_ * 5.0f) + 1.0f) * 0.5f;
    engine::Object3D* crown = FindObjectByName("StageSelect_CrownCore");

    // 広場の王冠は全三面をクリアした時点で表示し、通常の待機アニメーションを再生する。
    const auto* save = GameDataManager::GetInstance();
    const bool showCentralCrown = save && save->IsStageCleared(0) && save->IsStageCleared(1) &&
                                  save->IsStageCleared(2);
    if (crown) {
        crown->SetIsVisible(showCentralCrown);
        // まだ報酬を獲得していない間は、隠れている王冠の姿勢を更新しない。
        if (showCentralCrown) {
            crown->SetEulerY(crown->GetRotation().y + deltaTime * 0.55f);
            crown->SetQuaternionMaster(false);
            crown->SetColor({1.0f, 0.72f, 0.18f, 1.0f});
            crown->SetEmissive(1.5f + pulse * 0.45f);
        }
    }

    for (std::int32_t stageIndex = 0; stageIndex < static_cast<std::int32_t>(stages.size()); ++stageIndex) {
        const std::string index = std::to_string(stageIndex);
        const bool selected = stageIndex == selectedStageIndex_;

        // 旧配置の島は既存の選択色を使い、庭園は配置時の材質で描く。
        if (auto* island = FindObjectByName("StageIsland_" + index);
            island && island->GetMaterialType() != engine::MaterialType::kGardenProp) {
            island->SetColor(GetStageIslandColor(stageIndex, selected));
            island->SetEmissive(GetStageIslandEmissive(selected, pulse));
        }

        // ゲートの場所を追いやすくするため、配置済みの台座で現在の選択を強調する。
        if (auto* pad = FindObjectByName("StageMarkerPad_" + index)) {
            pad->SetIsVisible(true);
            pad->SetColor(selected ? engine::Vector4{0.86f, 0.92f, 1.0f, 1.0f}
                                   : engine::Vector4{0.45f, 0.66f, 0.88f, 1.0f});
            pad->SetEmissive(selected ? 1.45f + pulse * 0.35f : 1.05f);
        }
    }

    UpdateStarCoinDisplays();
    UpdateStageClearCrownDisplays(deltaTime);
}

void GameSelectScene::UpdateStarCoinDisplays() {
    // ステージごとの取得記録を、島上の三つのスター表示へ反映する。
    const auto& stages = StageManager::GetInstance()->GetStages();
    auto* save = GameDataManager::GetInstance();

    for (std::int32_t stageIndex = 0; stageIndex < static_cast<std::int32_t>(stages.size()); ++stageIndex) {
        // ボス専用ステージには収集枠そのものを表示しない。
        const bool hasStarCoins = stages[stageIndex].hasStarCoins;

        for (std::int32_t coinIndex = 0; coinIndex < 3; ++coinIndex) {
            std::ostringstream name;
            name << "StageCoin_" << stageIndex << "_" << coinIndex;
            engine::Object3D* coin = FindObjectByName(name.str());

            // レイアウトに対応するスター表示がない場合は、その枠だけ飛ばす。
            if (!coin) {
                continue;
            }

            // 収集状況を示す置物なので、表示中も拾えるコインとしては扱いません。
            coin->SetIsVisible(hasStarCoins);
            coin->SetCollisionAttribute(0);
            coin->SetCollisionMask(0);

            // 収集枠のないステージでは、非表示にした後の色更新を省く。
            if (!hasStarCoins) {
                continue;
            }

            // 取得している枠は金色にして光らせる。
            if (save->IsStarCoinCollected(stageIndex, coinIndex)) {
                coin->SetColor({1.0f, 0.85f, 0.12f, 1.0f});
                coin->SetEmissive(2.2f);
            // 未取得の表示枠は暗くして、まだ獲得していないことを示す。
            } else {
                coin->SetColor({0.32f, 0.34f, 0.38f, 0.78f});
                coin->SetEmissive(0.35f);
            }
        }
    }
}

engine::Object3D* GameSelectScene::EnsureStageClearCrown(std::int32_t stageIndex) {
    // 保存レイアウトに王冠がない場合だけ演出用モデルを生成し、重複を避ける。
    if (!objectManager_ || !GetObject3DCommon()) {
        return nullptr;
    }

    const std::string name = MakeStageClearCrownName(stageIndex);

    // 元のシーンに配置済みの王冠があれば、現在の実体を再利用する。
    if (engine::Object3D* existing = FindObjectByName(name)) {
        return existing;
    }

    // 保存レイアウトに無い場合だけ、接触しない表示専用の王冠を作ります。
    auto crown = std::make_unique<engine::Object3D>();
    crown->Initialize(GetObject3DCommon());
    crown->SetModel(kStageClearCrownModel);
    crown->SetName(name);
    crown->SetClassName("EditorOnly");
    crown->SetSaveCategory("Object");
    crown->SetIsLocked(true);
    crown->SetTargetId(stageIndex);
    crown->SetColliderType(engine::ColliderType::kNone);
    crown->SetCollisionAttribute(0);
    crown->SetCollisionMask(0);
    crown->SetScale({kStageClearCrownBaseScale, kStageClearCrownBaseScale, kStageClearCrownBaseScale});

    crown->SetEnableLighting(false);
    crown->SetColor({1.18f, 1.10f, 0.94f, 1.0f});
    crown->SetEmissive(2.0f);
    crown->SetGpuParticleName(kCrownIdleParticlePreset);
    crown->SetMeshEffect1Name("");
    crown->SetMeshEffect2Name("");
    crown->SetTranslate(GetStageClearCrownPosition(stageIndex));
    crown->UpdateLocalMatrix();
    crown->UpdateWorldMatrix();

    // 即時登録してこのフレームから演出を更新できるよう、所有先をシーンへ渡します。
    engine::Object3D* raw = crown.get();
    AddObjectImmediate(std::move(crown));
    return raw;
}

void GameSelectScene::UpdateStageClearCrownDisplays(float deltaTime) {
    // 通常時は回転・上下動、クリア直後は専用の落下演出へ切り替える。
    const auto& stages = StageManager::GetInstance()->GetStages();
    auto* save = GameDataManager::GetInstance();
    const float pulse = (std::sin(stageSelectTime_ * 4.2f) + 1.0f) * 0.5f;

    for (std::int32_t stageIndex = 0; stageIndex < static_cast<std::int32_t>(stages.size()); ++stageIndex) {
        engine::Object3D* crown = EnsureStageClearCrown(stageIndex);

        // 王冠が見つからず生成もできなければ、そのステージの表示を更新しない。
        if (!crown) {
            continue;
        }

        const bool cleared = save->IsStageCleared(stageIndex);
        crown->SetEnableLighting(false);
        crown->SetIsVisible(cleared);
        crown->SetCollisionAttribute(0);
        crown->SetCollisionMask(0);

        // 未クリアの王冠は非表示と接触無効まで設定し、姿勢や演出の更新を省く。
        if (!cleared) {
            continue;
        }

        // 報酬対象の王冠だけ通常の浮遊から落下へ切り替えます。
        if (crownCountPresentationActive_ && stageIndex == crownCountPresentationStageIndex_) {
            UpdateStageClearRewardCrown(crown, stageIndex, deltaTime);
            continue;
        }

        // 報酬対象以外はゲート上の定位置を基準に、島ごとに位相の異なる揺れを付けます。
        const float bob = std::sin(stageSelectTime_ * 2.6f + static_cast<float>(stageIndex) * 0.75f) * 0.10f;
        engine::Vector3 targetPos = GetStageClearCrownPosition(stageIndex);
        targetPos.y += bob;
        crown->SetTranslate(targetPos);
        crown->SetEulerY(crown->GetRotation().y + deltaTime * 1.15f);
        crown->SetEulerZ(std::sin(stageSelectTime_ * 2.0f + static_cast<float>(stageIndex)) * 0.08f);
        crown->SetQuaternionMaster(false);

        const float scale = kStageClearCrownBaseScale * (1.0f + pulse * 0.08f);
        crown->SetScale({scale, scale, scale});
        crown->SetColor({1.18f, 1.06f + pulse * 0.08f, 0.90f + pulse * 0.08f, 1.0f});
        crown->SetEmissive(1.9f + pulse * 0.65f);
        crown->SetGpuParticleName(kCrownIdleParticlePreset);
        crown->SetMeshEffect1Name("");
        crown->SetMeshEffect2Name("");
        crown->UpdateLocalMatrix();
        crown->UpdateWorldMatrix();
    }
}

// クリア後の王冠数変化を表示対象ステージに固定して演出を開始します。
void GameSelectScene::StartStageClearRewardPresentation(const GameDataManager::StageClearRewardPresentation& request) {
    // 保存済みの報酬要求が有効なステージを指す場合だけ演出を開始する。
    const auto& stages = StageManager::GetInstance()->GetStages();

    // 無効な要求や範囲外のステージには、報酬表示や選択の変更を始めない。
    if (!request.active || request.stageIndex < 0 || request.stageIndex >= static_cast<std::int32_t>(stages.size())) {
        return;
    }

    crownCountPresentationActive_ = true;
    crownCountPresentationImpactDone_ = false;
    crownCountPresentationStageIndex_ = request.stageIndex;
    crownCountPresentationFrom_ = std::clamp(request.previousCrownCount, 0, 999);
    crownCountPresentationTo_ = std::clamp(request.newCrownCount, 0, 999);
    crownCountPresentationTimer_ = 0.0f;
    crownCountPresentationParticleTimer_ = 0.0f;
    selectedStageIndex_ = crownCountPresentationStageIndex_;

    engine::DebugConsole::GetInstance()->AddLog("Stage Select: crown count presentation start.");
}

// 王冠の着地を境に粒子と音を切り替え、終了後に次のステージ解放演出へつなぎます。
void GameSelectScene::UpdateStageClearRewardPresentation(float deltaTime) {
    // 王冠数の表示を進め、演出終了まで通常の選択表示との重なりを管理する。
    if (!crownCountPresentationActive_) {
        return;
    }

    crownCountPresentationTimer_ += deltaTime;
    crownCountPresentationParticleTimer_ -= deltaTime;
    selectedStageIndex_ = crownCountPresentationStageIndex_;

    engine::Object3D* crown = EnsureStageClearCrown(crownCountPresentationStageIndex_);
    const engine::Vector3 targetPos = GetStageClearCrownPosition(crownCountPresentationStageIndex_);
    const engine::Vector3 crownPos = crown ? crown->GetWorldPosition() : targetPos;
    const engine::Vector3 burstPos =
        (crownCountPresentationTimer_ < kCrownCountImpactTime ? crownPos : targetPos) + engine::Vector3{0.0f, 1.05f, 0.0f};

    // 着地前は移動中の王冠、着地後は据え付け位置から一定間隔で粒子を出します。
    if (crownCountPresentationParticleTimer_ <= 0.0f) {
        crownCountPresentationParticleTimer_ = kCrownCountParticleInterval;
        engine::GpuParticleManager::GetInstance()->Emit(kCrownRewardFountainParticlePreset, burstPos);

        // 着地時刻に到達した後は、噴き上がる粒子へ余韻の粒子を重ねる。
        if (crownCountPresentationTimer_ >= kCrownCountImpactTime) {
            engine::GpuParticleManager::GetInstance()->Emit(kCrownRewardAfterglowParticlePreset, burstPos);
        }
    }

    // 着地の瞬間を一度だけ確定し、数字が変わるのと同じタイミングで衝撃を出します。
    if (!crownCountPresentationImpactDone_ && crownCountPresentationTimer_ >= kCrownCountImpactTime) {
        crownCountPresentationImpactDone_ = true;
        engine::MeshEffectManager::GetInstance()->SpawnEffectAt(kCrownRewardFlashRingEffectPath,
                                                        targetPos + engine::Vector3{0.0f, 0.45f, 0.0f}, {0.0f, 0.0f, 0.0f},
                                                        {1.15f, 1.0f, 1.15f});
        engine::MeshEffectManager::GetInstance()->SpawnEffectAt(kCrownRewardRayFlashEffectPath, burstPos, {0.0f, 0.0f, 0.0f},
                                                        {1.05f, 1.05f, 1.05f});
        engine::GpuParticleManager::GetInstance()->Emit(kCrownRewardParticlePreset, burstPos);
        engine::GpuParticleManager::GetInstance()->Emit(kCrownRewardRayParticlePreset, burstPos);
        engine::GpuParticleManager::GetInstance()->Emit(kCrownRewardAfterglowParticlePreset, burstPos);

        // CPU 粒子が使える場合に、着地の GPU 演出へ飛沫を加える。
        if (particleSystem_) {
            engine::Vector3 up = {0.0f, 1.0f, 0.0f};
            particleSystem_->SpawnParticles(burstPos, 12, 6.0f, &up, 1.35f, {1.0f, 0.88f, 0.24f, 1.0f},
                                            {1.0f, 0.98f, 0.58f, 0.0f}, 0.34f, 0.82f, 0.58f, 0.04f);
        }
    }

    // 王冠の着地が済んだら、報酬表示の一時状態を解放してゲート選択へ戻す。
    if (crownCountPresentationTimer_ >= kCrownCountPresentationDuration) {
        crownCountPresentationActive_ = false;
        crownCountPresentationStageIndex_ = -1;
        crownCountPresentationTimer_ = 0.0f;
        crownCountPresentationParticleTimer_ = 0.0f;
        crownCountPresentationImpactDone_ = false;
    }
}

void GameSelectScene::UpdateStageClearRewardCrown(engine::Object3D* crown, std::int32_t stageIndex, float deltaTime) {
    // 獲得王冠が落下して跳ね返る時刻を、HUD の数字更新と揃える。
    // 対象王冠が存在しない場合は、表示姿勢を計算しない。
    if (!crown) {
        return;
    }

    const engine::Vector3 targetPos = GetStageClearCrownPosition(stageIndex);

    engine::Vector3 position = targetPos;
    float scale = kStageClearCrownBaseScale;
    float emissive = 3.1f;
    float silverFlash = 0.0f;
    const float t = crownCountPresentationTimer_;

    // 着地までは上空から定位置へ寄せ、着地後は反発と発光を短時間で減衰させます。
    if (t < kCrownCountImpactTime) {
        const float p = SelectClamp01(t / kCrownCountImpactTime);
        const float e = SelectEaseOutCubic(p);
        const engine::Vector3 startPos = targetPos + engine::Vector3{0.0f, 4.35f, 0.0f};
        position = SelectLerp(startPos, targetPos, e);
        // 0から1の間だけ正になる半波を高さに足し、始点・着地点を保ったまま軌道に弧を付ける。
        position.y += std::sin(p * std::numbers::pi_v<float>) * 0.62f;
        scale = kStageClearCrownBaseScale * (0.18f + SelectEaseOutBack(p) * 0.92f);
        emissive = 2.6f + p * 2.8f;
        silverFlash = p;
        crown->SetEulerY(crown->GetRotation().y + deltaTime * (8.0f + (1.0f - p) * 7.5f));
        crown->SetEulerZ(std::sin(p * std::numbers::pi_v<float>) * 0.42f);
    // 着地時刻以降は、据え付け位置からの反発だけを進める。
    } else {
        const float p = t - kCrownCountImpactTime;
        // 着地から1.35秒で跳ね返りの振幅をゼロへ戻し、常時表示の王冠へつなぐ。
        const float decay = std::max(0.0f, 1.0f - p / 1.35f);
        // 正弦の絶対値で反動の高さを常に正にし、据え付け位置より下に揺れないようにする。
        const float bounce = std::abs(std::sin(p * 11.0f)) * 0.24f * decay;
        const float pop = std::sin(SelectClamp01(p / 0.42f) * std::numbers::pi_v<float>);
        position.y += bounce;
        scale = kStageClearCrownBaseScale * (1.0f + pop * 0.34f + std::sin(p * 14.0f) * 0.08f * decay);
        emissive = 2.55f + pop * 2.2f + decay * 0.9f;
        silverFlash = std::max(pop, decay * 0.45f);
        crown->SetEulerY(crown->GetRotation().y + deltaTime * (2.0f + decay * 4.5f));
        crown->SetEulerZ(std::sin(stageSelectTime_ * 5.0f) * 0.12f * std::max(0.25f, decay));
    }

    // 位置・姿勢・発光をまとめて反映してから、描画用行列を確定します。
    crown->SetTranslate(position);
    crown->SetScale({scale, scale, scale});
    crown->SetQuaternionMaster(false);
    crown->SetIsVisible(true);
    silverFlash = SelectClamp01(silverFlash);
    crown->SetColor({1.0f, 0.94f + silverFlash * 0.06f, 0.76f + silverFlash * 0.20f, 1.0f});
    crown->SetEmissive(emissive);
    crown->SetGpuParticleName(kCrownIdleParticlePreset);
    crown->SetMeshEffect1Name("");
    crown->SetMeshEffect2Name("");
    crown->UpdateLocalMatrix();
    crown->UpdateWorldMatrix();
}

void GameSelectScene::UpdateStageSelectCrownHudReward() {
    // 着地前は控えめな予告、着地後は王冠アイコンと数字を一斉に弾ませる。
    auto applySprite = [this](const StageSelectHudSprite& state, float scale, const engine::Vector4& color, float rotation) {
        // 毎回基準配置から変形して、演出後に位置や大きさを持ち越さない。
        engine::Sprite* sprite = ResolveStageSelectHUDSprite(state);
        // 配置から対応する Sprite を解決できない場合は、その一枚を更新しない。
        if (!sprite) {
            return;
        }

        sprite->SetPosition(state.basePosition);
        sprite->SetSize({state.baseSize.x * scale, state.baseSize.y * scale});
        sprite->SetColor(color);
        sprite->SetRotation(rotation);
        sprite->Update();
    };

    // 演出が終わった次のフレームには、アイコンと桁を配置時の大きさと色へ戻します。
    if (!crownCountPresentationActive_) {
        applySprite(stageSelectCrownIcon_, 1.0f, stageSelectCrownIcon_.baseColor, 0.0f);
        applySprite(stageSelectCrownXIcon_, 1.0f, stageSelectCrownXIcon_.baseColor, 0.0f);

        for (StageSelectHudSprite& digit : stageSelectCrownDigits_) {
            applySprite(digit, 1.0f, digit.baseColor, 0.0f);
        }

        return;
    }

    const float t = crownCountPresentationTimer_;
    // 着地からの時間だけを反発と発光に使い、着地前は反発を加えません。
    // 王冠数が切り替わった時点から時間を測り直し、拡大を0.52秒、光の余韻を1.15秒で収める。
    const float impactAge = std::max(0.0f, t - kCrownCountImpactTime);
    const float prePulse = std::sin(stageSelectTime_ * 11.0f) * 0.035f;
    const float pop = crownCountPresentationImpactDone_
                          ? std::sin(SelectClamp01(impactAge / 0.52f) * std::numbers::pi_v<float>) * 0.42f
                          : 0.0f;
    const float glow = crownCountPresentationImpactDone_ ? std::max(0.0f, 1.0f - impactAge / 1.15f) : 0.0f;
    const engine::Vector4 hotCrown = {1.0f, 0.88f + glow * 0.10f, 0.22f + glow * 0.34f, 1.0f};
    const engine::Vector4 hotNumber = {1.0f, 0.92f + glow * 0.08f, 0.36f + glow * 0.32f, 1.0f};

    applySprite(stageSelectCrownIcon_, 1.0f + prePulse + pop * 0.62f, hotCrown,
                std::sin(stageSelectTime_ * 7.0f) * 0.06f * (1.0f + glow));
    applySprite(stageSelectCrownXIcon_, 1.0f + pop * 0.24f, hotNumber, 0.0f);

    for (StageSelectHudSprite& digit : stageSelectCrownDigits_) {
        applySprite(digit, 1.0f + pop, hotNumber, 0.0f);
    }
}

std::int32_t GameSelectScene::GetDisplayedCrownCount() const {
    // 着地の瞬間まで旧個数を見せ、演出と数字の変化を一致させる。
    if (crownCountPresentationActive_ && !crownCountPresentationImpactDone_ &&
        crownCountPresentationTimer_ < kCrownCountImpactTime) {
        return crownCountPresentationFrom_;
    }

    return crownCountPresentationActive_ ? crownCountPresentationTo_
                                         : GameDataManager::GetInstance()->GetClearedStageCount();
}

engine::Vector3 GameSelectScene::GetStageClearCrownPosition(std::int32_t stageIndex) const {
    // ゲートモデルの上端を優先し、Aabb が無効ならノード基準の高さへ戻す。
    engine::Vector3 fallback = GetStageNodePosition(stageIndex) + engine::Vector3{0.0f, 3.0f, 0.0f};

    // 配置一覧が使えなければ、選択画面のノードから求めた代替位置を返す。
    if (!objectManager_) {
        return fallback;
    }

    for (const auto& object : objectManager_->GetObjects()) {
        // 対象の番号と一致するステージゲート以外は照合を続ける。
        if (!object || !IsStageGateObject(object.get()) || GetStageGateIndex(object.get()) != stageIndex) {
            continue;
        }

        // 対象ゲートの範囲が使える場合だけ、上面の中心に高さの余白を付けます。
        engine::Aabb gateAabb = object->GetModelWorldAabb();
        const bool validAabb = std::isfinite(gateAabb.min.x) && std::isfinite(gateAabb.min.y) &&
                               std::isfinite(gateAabb.min.z) && std::isfinite(gateAabb.max.x) &&
                               std::isfinite(gateAabb.max.y) && std::isfinite(gateAabb.max.z) &&
                               gateAabb.max.y > gateAabb.min.y;
        // 境界の成分が有限でないか上下の幅が無い場合は、モデルの上端を使わない。
        if (!validAabb) {
            return fallback;
        }

        return {(gateAabb.min.x + gateAabb.max.x) * 0.5f, gateAabb.max.y + kStageClearCrownHeightOffset,
                (gateAabb.min.z + gateAabb.max.z) * 0.5f};
    }

    return fallback;
}
