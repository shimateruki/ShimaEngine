#include "engine/graphics/3d/material/MaterialType.h"
#ifdef USE_IMGUI
#include <cstdint>
#include "game/editor/ActorDebugPanel.h"
#include "game/editor/EnemyAttackPreviewRegistry.h"
#include "game/editor/CopyAbilityPreviewRegistry.h"
#include "game/editor/ActorDebugPanel.Constants.h"
#include "engine/animation/BodyAnimationClip.h"
#include "game/scene/gameplay/GamePlayScene.h"
#include "game/system/scene/SceneGameplayAccess.h"
#include "game/crown/CrownFinaleTuning.h"

#include "BaseEnemy.h"
#include "BaseScene.h"
#include "Camera.h"
#include "CameraManager.h"
#include "engine/editor/graphics/camera/CameraEditor.h"
#include "game/system/combat/BulletManager.h"
#include "CollisionConfig.h"
#include "CollisionManager.h"
#include "DebrisEffectManager.h"
#include "game/actor/enemy/spawn/EnemyFactory.h"
#include "game/actor/enemy/boss/false_king/EnemyFalseKingSlime.h"
#include "game/crown/CrownBarrageCamera.h"
#include "GpuParticleManager.h"
#include "game/system/rules/GameRule.h"
#include "game/system/rules/EventManager.h"
#include "InputManager.h"
#include "MeshEffectManager.h"
#include "MeshRenderer.h"
#include "Object3D.h"
#include "ParticleSystem.h"
#include "Player.h"
#include "SceneManager.h"
#include "VfxSequencer.h"

#ifdef USE_IMGUI
#include "IconsFontAwesome5.h"
#include "imgui.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <iterator>
#include <unordered_set>

using enemyAttackPreviewConstants::kFixedPreviewStep;
using enemyAttackPreviewConstants::kPi;

namespace {
constexpr const char* kPreviewNamePrefix = "__Editor_EnemyAttackPreview_";
constexpr const char* kPreviewEnemyName = "__Editor_EnemyAttackPreview_Enemy";
constexpr const char* kPreviewTargetName = "__Editor_EnemyAttackPreview_Target";

// プレビュー専用の名前を持つシーンオブジェクトだけを識別する。
bool HasPreviewPrefix(const engine::Object3D* object) {
    return object && object->GetName().rfind(kPreviewNamePrefix, 0) == 0;
}

}

void ActorDebugPanel::SetPlayerCopyMode(bool enabled) {
    // コピー技の観測へ切り替える前に、敵攻撃用の一時オブジェクトを片付ける。
    if (sceneManager_ && sceneManager_->IsPlaying()) {
        // 本番再生中も基本値の対象は切り替え、隔離プレビューだけを止めます。
        StopPreview();
        statusTab_ = true;
    }
    // 王冠ムービーが選ばれていた場合は、その一時状態を破棄して通常プレビューへ戻す。
    if (crownMovieMode_) {
        ClearPreviewTransientState();
        RemovePreviewObjects();
        enabled_ = false;
        crownMovieMode_ = false;
    }

    // 既に同じモードなら通常の再構築は省き、切り替わった場合だけ選択中の技を読み直します。
    if (playerCopyMode_ == enabled)
        return;
    // 差し替え前に、稼働中のプレビューが保持する演出と個体を取り除く。
    if (enabled_) {
        ClearPreviewTransientState();
        RemovePreviewObjects();
    }

    playerCopyMode_ = enabled;
    authoringActorSelected_ = false;
    selectedTrack_ = -1;
    LoadSelectedProfile();
    // コピー確認の既定尺は6秒。敵攻撃では選んだ技の推奨設定を使う。
    if (enabled)
        loopDuration_ = 6.0f;
    else ApplyRecommendedSettings();
    // 現在プレビューが有効なら、新しいモードの役者を作り直す。
    if (enabled_)
        CreatePreviewObjects();
}

void ActorDebugPanel::SetCrownMovieMode() {
    // 王冠演出は通常の敵攻撃プレビューとは別の時刻とシーンを使う。
    // 王冠ムービーを選択済みか本番再生中なら、状態を再構築しない。
    if (crownMovieMode_ || (sceneManager_ && sceneManager_->IsPlaying()))
        return;
    ClearPreviewTransientState();
    RemovePreviewObjects();
    enabled_ = false;
    playing_ = false;
    playerCopyMode_ = false;
    crownMovieMode_ = true;
    loopDuration_ = GetCrownMovieDuration();
}

// 下書きの反映要求を取り消し、セッションがあれば停止して隔離プレビューを無効にする。
void ActorDebugPanel::StopPreview() {
useDraftProfile_ = false;
    draftRefreshPending_ = false;
    if (session_) session_->Stop();
    enabled_ = false;
}

void ActorDebugPanel::Initialize(engine::SceneManager* sceneManager) {
    // 現在選択中の敵の攻撃プロファイルを読み、適切な距離と再生長を初期値にする。
    sceneManager_ = sceneManager;
    LoadSelectedProfile();
    ApplyRecommendedSettings();
}

// プレビューを停止し、所有元への借用参照を外す。
void ActorDebugPanel::Finalize() {
StopPreview();
    sceneManager_ = nullptr; previewScene_ = nullptr; session_ = nullptr;
}

// 基本値の保存と監視を行い、隔離プレビューの再構築条件を確認する。時間は秒。
void ActorDebugPanel::Update(float deltaTime) {
    // 基本値エディターが保存処理を登録していれば、隔離プレビューが停止中でも保留分を処理する。
    if (const auto& save = EnemyAttackPreviewRegistry::GetStatusEditor().savePending) {
        save();
    }
#ifdef USE_IMGUI
    // 入力を終えた時点で基本値を反映し、配置の操作権を失った場合はプレビューも停止します。
    if (statusRefreshPending_ && !ImGui::IsAnyItemActive()) RefreshStatusPreview();
    // 配置操作中に編集用ビューポートを失った場合は、操作を継続せず終了する。
    if (placementPreview_ && !IsAuthoringViewportActive()) {
        StopPreview();
        return;
    }
#endif
    engine::BaseScene* currentScene = sceneManager_ ? sceneManager_->GetCurrentScene() : nullptr;

    // シーンが切り替わったフレームは、以前のシーンを前提にしたプレビューを進めません。
    if (previewScene_ != currentScene) {
        previewScene_ = currentScene;
        return;
    }


    // 隔離プレビューが有効で、現シーンの描画基盤が揃う場合だけ進行する。
    if (!enabled_ || !IsCurrentSceneReady()) {
        return;
    }

    // 本編を開始した場合は、プレビューの一時演出と複製を処分します。
    if (sceneManager_->IsPlaying()) {
        enabled_ = false;
        ClearPreviewTransientState();
        RemovePreviewObjects();
        return;
    }

    // 王冠ムービーを選んだ場合は、通常の技尺を使わず読み込んだ演出の秒数で範囲を更新する。
    if (crownMovieMode_)
        loopDuration_ = GetCrownMovieDuration();

    // 下書き更新が保留され、編集中の定義を使い、配置操作中ではない場合に待ち時間を進める。
    if (draftRefreshPending_ && useDraftProfile_ && !placementPreview_) {
        draftRefreshDelay_ += (std::max)(0.0f, deltaTime);
#ifdef USE_IMGUI
        // 編集操作を離して待ち時間が0.15秒に達したら、下書きでプレビューを組み直す。
        if (!ImGui::IsAnyItemActive() && draftRefreshDelay_ >= 0.15f)
            PreviewDraft(true);
#endif
    }

    // プレビュー一式を編集専用として扱い、通常の技確認だけダミーの姿勢を更新します。
    MarkPreviewFamilyEditorInternal();
    // 王冠ムービーの配置はシーン側が担当するため、通常プレビューだけ標的の位置を同期する。
    if (!crownMovieMode_)
        SyncTargetTransform();

    // 演技の完了前に役者がいなくなった場合は、観測対象を作り直す。
    if (!HasPreviewActor() && !previewSequenceCompleted_) {
        CreatePreviewObjects();
    }

    // 配置中は再生操作で保存済みの通常確認へ戻り、停止中はギズモ用の姿勢だけを更新する。
    if (placementPreview_) {
        if (playing_) {
            RestartPreview();
        // 停止中は保存済みの設定へ戻さず、編集中の姿勢をプレビューへ適用する。
        } else {
            UpdatePlacementPreview();
            return;
        }
    }
}

void ActorDebugPanel::BuildRuntime(bool requestCameraRecenter) {
    // 敵のプレビューでは登録情報が生成元になるため、未登録の選択では開始しない。
    if (!crownMovieMode_ && !playerCopyMode_ && !GetPreviewDescriptor()) {
        enabled_ = false;
        return;
    }
    // 描画の初期化が済んだ編集モードでだけ、確認用オブジェクトをシーンへ足す。
    if (!IsCurrentSceneReady() || sceneManager_->IsPlaying()) {
        return;
    }

    // 王冠演出は GamePlayScene が再生対象を用意するため、ここで敵や標的を生成しない。
    if (crownMovieMode_) {
        previewScene_ = sceneManager_->GetCurrentScene();
        auto* game = dynamic_cast<GamePlayScene*>(previewScene_);
        crownMoviePrepared_ = game && game->BeginCrownMoviePreview(crownDefeatMode_);
        // 対象がゲーム本編のシーンでないか、ムービーを準備できなければプレビューを無効にする。
        if (!crownMoviePrepared_)
            enabled_ = false;
        elapsedTime_ = simulationAccumulator_ = 0.0f;
        loopDuration_ = GetCrownMovieDuration();
        return;
    }

    // プレビュー用の判定と生成先を、再生の開始時点で用意する。
    engine::BaseScene* scene = sceneManager_->GetCurrentScene();
    previewScene_ = scene;
    previewRules_ = std::make_unique<GameRule>();
    previewRules_->Initialize(scene, true);
    spawnSession_ = std::make_shared<SpawnSession>();
    const engine::Vector3 ground = GetGroundPosition();

    previewPlayer_ = nullptr;

    // コピー操作やプレイヤー相手の動作を確認するときは、表示用の標的に実際の Player を使う。
    if (playerCopyMode_ || (usePlayerTarget_ && !IsGiantHookSplitPreview())) {
        auto player = std::make_unique<Player>();
        player->Initialize(
            scene->GetObject3DCommon(),
            engine::InputManager::GetInstance(),
            scene->GetParticleSystem(),
            scene->GetSpriteCommon());
        player->SetName(kPreviewTargetName);
        player->SetClassName("Player");
        player->SetEditorInternal(true);
        player->SetIsLocked(true);

        // プレビュー個体を除いたシーンの実プレイヤーがいれば、そのコライダーの形状を借りる。
        for (const auto& object : scene->GetObjects()) {
            if (auto* scenePlayer = dynamic_cast<Player*>(object.get()); scenePlayer && !HasPreviewPrefix(scenePlayer)) {
                player->SetColliderConfig(scenePlayer->GetColliderConfig());
                break;
            }
        }

        // 接触応答はmask=0で止め、共通攻撃のPhysics Queryには標的として見える状態にします。
        player->SetCollisionAttribute(engine::collisionCategories::Get("player"));
        player->SetCollisionMask(0);
        player->SetMaterialType(engine::MaterialType::kSlimeSoft);
        player->SetEnableLighting(true);
        player->SetIsControlActive(false);
        player->SetMoveYaw(kPi);
        player->SetVelocity({ 0.0f, 0.0f, 0.0f });
        player->SetGrounded(true);

        // 攻撃を受けるだけのプレイヤーは、重力で確認位置からずれないようにする。
        if (!playerCopyMode_) {
            player->SetGravity(0.0f);
            player->SetMaxFallSpeed(0.0f);
        }
        // 被弾確認用のPlayerにパラメーターがある場合は、耐久値と落下設定も確認用にそろえる。
        if (!playerCopyMode_ && player->GetParameters().has_value()) {
            player->SetParameter(&engine::EntityParameter::maxHp, 20.0f);
            player->SetParameter(&engine::EntityParameter::hp, 20.0f);
            player->SetParameter(&engine::EntityParameter::gravity, 0.0f);
            player->SetParameter(&engine::EntityParameter::maxFallSpeed, 0.0f);
        }

        previewPlayer_ = player.get();
        previewTarget_ = player.get();
        scene->AddObjectImmediate(std::move(player));
    }
    else {
        // Player の挙動が不要な場合は、当たり判定を持たない目印を標的として置く。
        auto target = std::make_unique<engine::Object3D>();
        target->Initialize(scene->GetObject3DCommon());
        target->SetName(kPreviewTargetName);
        target->SetClassName("EditorOnly");
        target->SetEditorInternal(true);
        target->SetIsLocked(true);
        target->SetModel("Primitives/cylinder");
        target->SetColliderType(engine::ColliderType::kNone);
        target->SetCollisionAttribute(0);
        target->SetCollisionMask(0);
        target->SetEnableLighting(false);
        target->SetColor({ 0.20f, 0.82f, 1.0f, 0.72f });
        target->SetEmissive(1.35f);
        target->SetScale({ 0.34f, 0.72f, 0.34f });
        previewTarget_ = target.get();
        scene->AddObjectImmediate(std::move(target));
    }

    SyncTargetTransform();

    // コピーの確認ではプレイヤーを操作対象にし、敵攻撃用の生成経路には進まない。
    if (playerCopyMode_) {
        previewPlayer_->SetTranslate(ground);
        // 未コピー時はPlayerの基本モデルを使い、コピー開始時に能力本来の見た目へ切り替えます。
        previewPlayer_->SetMoveYaw(sourceRotation_.y);
        previewPlayer_->UpdateLocalMatrix();
        previewPlayer_->UpdateWorldMatrix(true);
        previewPlayer_->SetCopyPreviewInput({});
        previewPlayer_->SetCopyPreviewGroundHeight(ground.y);

        const auto* copy = GetCopyDescriptor();
        const auto* action = GetCopyAction();
        // コピー済みから始める技だけ、指定した能力を再生前に適用する。
        if (copy && action && !action->startsUncopied)
            previewPlayer_->ApplyStoredCopy(copy->type);
        // 未保存の編集を確認するときは、コピー攻撃へ編集中の定義を渡す。
        if (useDraftProfile_)
            previewPlayer_->SetCopyPreviewProfile(draftProfile_);
        // シーケンスが有効でプレイヤーの特殊操作に割り当てられた技だけ、共通攻撃IDを渡す。
        if (const auto* attack = GetSelectedAttackDefinition(); attack && attack->sequence.enabled && attack->sequence.binding == "player_special")
            previewPlayer_->SetCopyPreviewAttackId(attack->id);
        previewBaseScale_ = previewPlayer_->GetScale();

        // 命中を見たい場合だけ耐久力の高い標的を追加し、同じ条件で繰り返し再生できるようにする。
        if (showTarget_) {
            auto dummy = EnemyFactory::GetInstance()->CreateEnemy("Slime", scene->GetObject3DCommon());

            // 標的を生成できた場合だけプレビュー用の識別と衝突属性を設定する。
            if (dummy) {
                dummy->SetName(kPreviewEnemyName);
                dummy->SetEditorInternal(true);
                dummy->SetIsLocked(true);
                dummy->SetTranslate(ground + engine::Vector3{0,0,targetDistance_});
                dummy->SetCollisionAttribute(engine::collisionCategories::Get("enemy"));
                dummy->SetCollisionMask(0);

                // HPパラメーターが利用できるときは、繰り返し命中しても倒れにくい値にする。
                if (dummy->GetParameters()) {
                    dummy->SetParameter(&engine::EntityParameter::maxHp, dummy->SetParameter(&engine::EntityParameter::hp, 100000.0f));
                }
                dummy->UpdateWorldMatrix(true);
                previewEnemy_ = dummy.get();
                scene->AddObjectImmediate(std::move(dummy));
            }
        }

        // コピー操作を時刻ゼロからやり直せるように、押下と再生の記録を初期化する。
        elapsedTime_ = simulationAccumulator_ = 0;
        copyActionTriggered_ = false;
        previewSequenceCompleted_ = false;
        playing_ = true;
        timelineSamples_.clear();
        RecordTimelineSample();
        return;
    }

    // 敵攻撃は選択中の敵型をファクトリーで生成し、既に用意した標的へ紐づける。
    std::unique_ptr<BaseEnemy> enemy = EnemyFactory::GetInstance()->CreateEnemy(GetSelectedEnemyType(), scene->GetObject3DCommon());

    // 敵を作れなかった場合は、先に追加した標的もプレビューの終了経路に渡す。
    if (!enemy) {
        RemovePreviewObjects();
        return;
    }

    ConfigureEnemy(enemy.get());
    previewBaseScale_ = enemy->GetScale();
    previewHitTriggered_ = false;
    previewEnemy_ = enemy.get();
    scene->AddObjectImmediate(std::move(enemy));

    // 初期配置の確定後に時刻ゼロの記録を取り、コマ送りの基準にする。
    elapsedTime_ = 0.0f;
    simulationAccumulator_ = 0.0f;
    previewSequenceCompleted_ = false;
    previewHitTriggered_ = false;
    playing_ = true;
    SyncTargetTransform();
    timelineSamples_.clear();
    RecordTimelineSample();
}

void ActorDebugPanel::ReleaseRuntime() {
    // Scene切替・停止・巻き戻しで、前のActorの生成先を最初に無効化します。
    spawnSession_.reset();
    previewRules_.reset();
    // Scene が所有する Object は削除要求へ渡し、先に衝突属性を無効化する。
    engine::BaseScene* currentScene = sceneManager_ ? sceneManager_->GetCurrentScene() : nullptr;

    // 継承・撃破ムービー用のシーン状態は、準備を行った元のシーン内でだけ復元します。
    if (crownMoviePrepared_ && currentScene && currentScene == previewScene_) {
        if (auto* game = dynamic_cast<GamePlayScene*>(currentScene))
            game->EndCrownMoviePreview();
    }

    crownMoviePrepared_ = false;

    // プレビューを作った同じシーンにだけ、確保した対象の削除要求を渡す。
    if (currentScene && currentScene == previewScene_) {
        // 主役・標的・増援・名前で識別できる複製を集め、同じ参照への要求を重複させない。
        std::unordered_set<engine::Object3D*> removalTargets;
        if (previewEnemy_)
            removalTargets.insert(previewEnemy_);
        if (previewTarget_)
            removalTargets.insert(previewTarget_);
        for (engine::Object3D* object : spawnedPreviewObjects_) {
            if (object)
                removalTargets.insert(object);
        }

        for (const auto& object : currentScene->GetObjects()) {
            if (HasPreviewPrefix(object.get())) {
                removalTargets.insert(object.get());
            }
        }

        // 既にシーンから消えたポインターは参照せず、残っている複製を無効化してから削除要求を出します。
        for (engine::Object3D* object : removalTargets) {
            const bool present = std::any_of(currentScene->GetObjects().begin(), currentScene->GetObjects().end(),
                [object](const auto& entry) { return entry.get() == object; });
            // 現在のシーンに実体が残っている場合だけ、その参照を使って衝突と描画を無効にする。
            if (present) {
                object->SetCollisionAttribute(0);
                object->SetCollisionMask(0);
                object->SetIsVisible(false);
                object->SetReplayRemoved(true);
            }
            currentScene->RequestRemoveObject(object);
        }
    }

    // 複製の参照に加え、再生時刻と計測履歴を消して次のプレビューへ持ち越しません。
    previewEnemy_ = nullptr;
    previewTarget_ = nullptr;
    previewPlayer_ = nullptr;
    spawnedPreviewObjects_.clear();
    previewSequenceCompleted_ = false;
    elapsedTime_ = 0.0f;
    simulationAccumulator_ = 0.0f;
    timelineSamples_.clear();
    SetEffectSimulationScale(1.0f);
}

// 有効な共通セッションがある場合だけ、準備と再生時刻を初期状態に戻す。
void ActorDebugPanel::RestartPreview() {
if (session_) session_->Restart();
}

// セッションがあれば指定秒を再生範囲へ収めて移動し、その後に演出の時間倍率を合わせる。
void ActorDebugPanel::SeekPreview(float targetTime) {
if (session_) session_->Seek(std::clamp(targetTime, 0.0f, (std::max)(loopDuration_, kFixedPreviewStep)));
    ApplyEffectPlaybackState();
}

void ActorDebugPanel::ClearPreviewTransientState() {
    // 演出用の隔離セッションを所有していない場合は、共有する管理クラスの状態を消さない。
    if (!effectsOwned_) return;

    // シークや再開時に前回の弾・破片・粒子が残らないよう各演出系を初期化する。
    StopPlacementPreview();
    SetEffectSimulationScale(1.0f);
    engine::MeshEffectManager::GetInstance()->ClearActiveEffects();
    engine::DebrisEffectManager::GetInstance()->Clear();
    BulletManager::GetInstance()->Clear();
    engine::VfxSequencer::ClearOneShots();

    engine::GpuParticleManager* gpuParticles = engine::GpuParticleManager::GetInstance();

    // 初期化済みのGPU粒子のシミュレーションを戻し、前回の再生速度を持ち越さない。
    if (gpuParticles->IsInitialized()) {
        gpuParticles->ResetSimulation();
        gpuParticles->SetTimeScale(1.0f);
    }

    // シーンのCPU粒子を参照できる場合は、GPU粒子と同様に初期状態へ戻す。
    if (previewScene_) {
        if (engine::ParticleSystem* particles = previewScene_->GetParticleSystem()) {
            particles->ResetSimulation();
            particles->SetSimulationTimeScale(1.0f);
        }
    }
}

void ActorDebugPanel::SetEffectSimulationScale(float timeScale) {
    // メッシュ、破片、GPU・CPU 粒子へ同じ時間倍率を配る。
    const float safeScale = (std::max)(0.0f, timeScale);
    engine::MeshEffectManager::GetInstance()->SetTimeScale(safeScale);
    engine::DebrisEffectManager::GetInstance()->SetTimeScale(safeScale);

    engine::GpuParticleManager* gpuParticles = engine::GpuParticleManager::GetInstance();

    // GPU粒子が初期化されていれば、他の演出と同じ倍率を適用する。
    if (gpuParticles->IsInitialized()) {
        gpuParticles->SetTimeScale(safeScale);
    }

    // シーンがCPU粒子を持つ場合は、そちらにも倍率を渡す。
    if (previewScene_) {
        if (engine::ParticleSystem* particles = previewScene_->GetParticleSystem()) {
            particles->SetSimulationTimeScale(safeScale);
        }
    }
}

void ActorDebugPanel::ApplyEffectPlaybackState() {
    // プレビュー実行中だけ演出の時計を変更し、本編側の更新設定には触れません。
    if (!enabled_ || !sceneManager_ || sceneManager_->IsPlaying()) {
        return;
    }

    // 再生速度は固定刻みの実行回数へ既に反映済みなので、演出側は再生中1、停止中0で統一します。
    // ムービーは手動の固定刻みで全管理系を進めるため、外側の実時間更新は常に止めます。
    SetEffectSimulationScale(crownMovieMode_ ? 0.0f : (playing_ ? 1.0f : 0.0f));
}

void ActorDebugPanel::StepCrownMovie(float deltaSeconds) {
    auto* game = dynamic_cast<GamePlayScene*>(previewScene_);
    // ムービー専用の役者を用意するシーンが切り替わった場合は、再生時刻を進めない。
    if (!game) {
        return;
    }

    SetEffectSimulationScale(1.0f);
    game->StepCrownMoviePreview(deltaSeconds);
    engine::VfxSequencer::UpdateOneShots(deltaSeconds);
    // 今回のムービーとVFXで発生した粒子を、同じシミュレーション刻みで進める。
    if (auto* particles = game->GetParticleSystem()) {
        particles->Update(deltaSeconds);
    }
    StepEffects(deltaSeconds);
    elapsedTime_ += deltaSeconds;
    ApplyEffectPlaybackState();
}

void ActorDebugPanel::StepEffects(float deltaSeconds) {
    engine::MeshEffectManager::GetInstance()->UpdateEditorPreviewStep(deltaSeconds);
    engine::DebrisEffectManager::GetInstance()->Update(deltaSeconds);
    // 初期化前のGPUエミッターには、明示したシミュレーション刻みを渡さない。
    if (auto* gpu = engine::GpuParticleManager::GetInstance(); gpu->IsInitialized()) {
        // 通常の技では、攻撃中に変化した時間倍率を固定刻みの直前に戻す。
        if (!crownMovieMode_) {
            gpu->SetTimeScale(1.0f);
        }
        gpu->UpdateEditorPreviewStep(deltaSeconds);
    }
}

void ActorDebugPanel::StepSimulation(float deltaTime) {
    // 王冠ムービーではシーンが役者を進めるため、技確認のAI・被弾判定は通さない。
    if (crownMovieMode_) {
        StepCrownMovie(deltaTime);
        return;
    }

    // 通常プレビューは標的と役者が揃うまで待つ。演技終了後は、残った弾や演出の更新を許す。
    if (!previewTarget_ || (!HasPreviewActor() && !previewSequenceCompleted_)) {
        return;
    }

    SetEffectSimulationScale(1.0f);

    engine::Vector3 ground = GetGroundPosition();
    // コピーで移動した位置から足元の高さを取り直し、同じ床を使って接地を判定する。
    if (playerCopyMode_ && previewPlayer_) {
        ground.y = ResolveGroundHeight(previewPlayer_->GetWorldPosition(), ground.y);
        previewPlayer_->SetCopyPreviewGroundHeight(ground.y);
    }
    BaseEnemy* primaryEnemy = playerCopyMode_ ? nullptr : previewEnemy_;

    // コピー側の敵は標的として置くため、敵固有AIを動かさず決めた距離に保つ。
    if (playerCopyMode_ && previewEnemy_) {
        previewEnemy_->BaseEnemy::Update(deltaTime);
        previewEnemy_->SetTranslate(ground + engine::Vector3{0,0,targetDistance_});
        previewEnemy_->SetVelocity({});
        previewEnemy_->SetGrounded(true);
        previewEnemy_->UpdateWorldMatrix(true);
    }

    // 通常の敵プレビューで操作する本体がある場合だけ、被弾と敵固有の更新を行う。
    if (primaryEnemy) {
        // 被弾確認を有効にした場合だけ、指定時刻に標的から離れる方向へ一度ノックバックさせる。
        if (previewHitReaction_ && !previewHitTriggered_ && elapsedTime_ >= previewHitTime_) {
            engine::Vector3 knockback = primaryEnemy->GetWorldPosition() - previewTarget_->GetWorldPosition();
            knockback.y = 0.0f;
            const float planarLength = std::sqrt(knockback.x * knockback.x + knockback.z * knockback.z);

            // 水平距離があるときは正規化して押し出す。重なって方向がないときは-Zを使う。
            if (planarLength > 0.001f) {
                knockback.x = knockback.x / planarLength * 11.0f;
                knockback.z = knockback.z / planarLength * 11.0f;
            } else {
                knockback = { 0.0f, 0.0f, -11.0f };
            }

            knockback.y = 3.2f;
            primaryEnemy->PlayDamageReaction(previewTarget_, knockback, 10.0f);
            previewHitTriggered_ = true;
        }

        // 敵の更新の前後で接地を整え、隔離環境でも技が通常の接地条件を参照できるようにする。
        MaintainGrounding(primaryEnemy, ground.y);
        primaryEnemy->Update(deltaTime);
        MaintainGrounding(primaryEnemy, ground.y);

        // 敵固有の操作が必要な場合は、登録された処理にその固定フレームの入力を渡す。
        const auto* descriptor = GetPreviewDescriptor();
        // 登録された操作があり、実行結果が完了を示す場合は記録を残して本体の観測を終える。
        if (descriptor && descriptor->updateInteraction &&
            descriptor->updateInteraction(*primaryEnemy, deltaTime, GetEnemyPreviewContext())) {
            RecordTimelineSample();
            previewSequenceCompleted_ = true;
            // 本番の分裂処理がSceneへ加えた子も、共通の削除対象へ取り込みます。
            for (const auto& object : previewScene_->GetObjects()) {
                // 分裂などで生成された別個体を、既存の役者と標的を除いて削除対象へ加える。
                if (!object || object.get() == primaryEnemy || object.get() == previewTarget_ || !HasPreviewPrefix(object.get()))
                    continue;
                if (std::find(spawnedPreviewObjects_.begin(), spawnedPreviewObjects_.end(), object.get()) == spawnedPreviewObjects_.end())
                    spawnedPreviewObjects_.push_back(object.get());
            }
            previewEnemy_ = nullptr;
        }
    }

    // 更新中の再召喚でvectorが伸びても、反復子を無効化しません。追加分は次の固定刻みから更新します。
    const size_t spawnedCount = spawnedPreviewObjects_.size();
    for (size_t index = 0; index < spawnedCount; ++index) {
        auto* raw = spawnedPreviewObjects_[index];
        const bool present = std::any_of(previewScene_->GetObjects().begin(), previewScene_->GetObjects().end(),
            [raw](const auto& object) { return object.get() == raw; });
        BaseEnemy* spawnedEnemy = present ? dynamic_cast<BaseEnemy*>(raw) : nullptr;

        // 現在もシーンに存在する敵型の増援だけ、接地と固有処理を進める。
        if (spawnedEnemy) {
            MaintainGrounding(spawnedEnemy, ground.y);
            spawnedEnemy->Update(deltaTime);
            MaintainGrounding(spawnedEnemy, ground.y);
        }
    }

    // 敵の更新で生成した弾を先に進め、更新後の位置で命中を解決する。
    BulletManager::GetInstance()->Update(deltaTime);

    // コピー確認で敵の標的がいるときは、生存中のプレイヤー攻撃弾のうち敵を対象とするものを調べる。
    if (playerCopyMode_ && previewEnemy_) {
        for (const auto& bullet : BulletManager::GetInstance()->GetBullets()) {
            if (!bullet || bullet->IsDead() ||
                !(bullet->GetCollisionAttribute() & engine::collisionCategories::Get("player_attack")) ||
                !(bullet->GetCollisionMask() & engine::collisionCategories::Get("enemy"))) continue;

            // 標的は衝突マスク0で隔離しているため、双方の実形状が存在し接触する場合だけ命中として扱う。
            if (!bullet->GetCollider() || !previewEnemy_->GetCollider() ||
                !bullet->GetCollider()->CheckCollision(previewEnemy_->GetCollider()).isColliding) continue;
            DamageEvent event;
            event.target = previewEnemy_;
            event.attacker = previewPlayer_;
            event.damageAmount = bullet->GetDamage();
            event.damageType = bullet->GetDamageType();
            event.statusEffect = bullet->GetStatusEffect();
            EventManager::GetInstance()->Dispatch(event);
            bullet->Expire(true);
        }
    }

    // 敵攻撃の弾はコピー側の命中処理と分け、専用の標的との接触を解決する。
    if (!playerCopyMode_)
        ResolvePreviewProjectileHits();

    // 通常の敵プレビューでシーンに紐づく専用ルールがあれば、弾の命中処理後に更新する。
    if (previewScene_ && !playerCopyMode_) {
        if (GameRule* gameRule = previewRules_.get()) {
            gameRule->Update(deltaTime);
        }
    }

    // 実Playerを役者か標的に使っている場合にだけ、プレイヤー側の固定刻みを進める。
    if (previewPlayer_) {
        if (playerCopyMode_) {
            // コピー操作では簡易床を下回りそうな場合に接地を確定し、地上で使える技の入力を正しく判定させる。
            engine::Vector3 previewPosition = previewPlayer_->GetTranslate();
            engine::Vector3 previewVelocity = previewPlayer_->GetVelocity();
            const bool touchingPreviewGround =
                previewPosition.y <= ground.y + 0.001f && previewVelocity.y <= 0.0f;
            if (touchingPreviewGround) {
                previewPosition.y = ground.y;
                previewVelocity.y = 0.0f;
                previewPlayer_->SetTranslate(previewPosition);
                previewPlayer_->SetVelocity(previewVelocity);
            }

            previewPlayer_->SetGrounded(touchingPreviewGround);

            // プレビューの経過時刻から初回押下と押し続けを組み立て、通常入力の代わりに渡す。
            PlayerCopyAbilityInput input{};
            const auto* action = GetCopyAction();
            const auto* copy = GetCopyDescriptor();
            // 能力と技の登録が両方あるときに、経過秒から入力を作る。
            if (copy && action) {
                CopyAbilityPreviewFrame frame{elapsedTime_, deltaTime, copyHoldTime_, action->startTime,
                    !copyActionTriggered_ && elapsedTime_ >= action->startTime};
                // 初回発動時刻を過ぎた場合は、一度だけ開始処理を呼ぶ。入力生成コールバックは登録済みの場合だけ使う。
                if (frame.triggered) {
                    if (action->onTrigger) action->onTrigger(*previewPlayer_, copy->type);
                    copyActionTriggered_ = true;
                }
                if (action->buildInput) input = action->buildInput(frame);
            }
            previewPlayer_->SetCopyPreviewInput(input);
        }

        // コピー側だけ重力を使い、標的のプレイヤーは落下させずその場で反応を確認する。
        previewPlayer_->SetGravity(playerCopyMode_ ? 50.0f : 0.0f);
        previewPlayer_->SetMaxFallSpeed(playerCopyMode_ ? 60.0f : 0.0f);
        previewPlayer_->SetIsControlActive(false);
        previewPlayer_->Update(deltaTime);
        // コピー確認だけは、技が所有する弾や対象物も同じ固定刻みで進める。
        if (playerCopyMode_)
            previewPlayer_->StepCopyPreviewObjects(deltaTime, ground.y);
        // 固定フレームの移動で床を通り抜けた分を戻し、次の入力判定へ接地状態を渡す。
        if (previewPlayer_->GetTranslate().y < ground.y) {
            engine::Vector3 playerPosition = previewPlayer_->GetTranslate();
            playerPosition.y = ground.y;
            previewPlayer_->SetTranslate(playerPosition);
            engine::Vector3 velocity = previewPlayer_->GetVelocity();
            velocity.y = 0;
            previewPlayer_->SetVelocity(velocity);
        }

        previewPlayer_->SetGrounded(previewPlayer_->GetTranslate().y <= ground.y + 0.001f && previewPlayer_->GetVelocity().y <= 0.0f);
        previewPlayer_->UpdateWorldMatrix(true);

        // 敵攻撃の確認でのみ、実Playerへ敵本体の命中を再現する。
        if (!playerCopyMode_) {
            // 隔離中の敵・プレイヤーだけ一時的に接続し、ゲームと同じ本体命中処理を通します。
            // シーン全体の衝突判定には参加させず、通常接触もこの共通経路で無害化されます。
            const auto resolveBodyHit = [this](BaseEnemy* enemy) {
                // 敵が存在し、本体攻撃のダメージが有効な固定刻みだけ衝突通知を送る。
                if (!enemy || enemy->GetActiveBodyAttackDamage() <= 0.0f)
                    return;
                const auto playerAttribute = previewPlayer_->GetCollisionAttribute();
                const auto playerMask = previewPlayer_->GetCollisionMask();
                const auto enemyAttribute = enemy->GetCollisionAttribute();
                const auto enemyMask = enemy->GetCollisionMask();
                previewPlayer_->SetCollisionAttribute(engine::collisionCategories::Get("player"));
                previewPlayer_->SetCollisionMask(engine::collisionCategories::Get("enemy"));
                enemy->SetCollisionAttribute(engine::collisionCategories::Get("enemy"));
                enemy->SetCollisionMask(engine::collisionCategories::Get("player"));
                previewPlayer_->OnCollision(enemy);
                previewPlayer_->SetCollisionAttribute(playerAttribute);
                previewPlayer_->SetCollisionMask(playerMask);
                enemy->SetCollisionAttribute(enemyAttribute);
                enemy->SetCollisionMask(enemyMask);
            };

            resolveBodyHit(previewEnemy_);

            for (engine::Object3D* object : spawnedPreviewObjects_) {
                resolveBodyHit(dynamic_cast<BaseEnemy*>(object));
            }
        }
    }

    // シーンにCPU粒子があるときは、今回の固定刻みで発生した分も更新する。
    if (previewScene_) {
        if (engine::ParticleSystem* particles = previewScene_->GetParticleSystem()) {
            particles->Update(deltaTime);
        }
    }

    // 通常の技確認では従来通りCPU粒子の後でVFXを進め、メッシュ・破片・GPU粒子へ同じ刻みを渡す。
    engine::VfxSequencer::UpdateOneShots(deltaTime);
    StepEffects(deltaTime);

    // 更新がすべて終わった時点でプレビュー時刻と視点を確定し、タイムラインに記録する。
    elapsedTime_ += deltaTime;
    ApplySealBarrageMovieCamera();
    MarkPreviewFamilyEditorInternal();
    RecordTimelineSample();
}

// 封印失敗プレビューで自動カットを使い、敵・標的・時刻・主カメラが揃う場合にだけ構図を変える。
void ActorDebugPanel::ApplySealBarrageMovieCamera() {
    if (!IsSealBarragePreview() || !sealBarrageMovieCameraPreview_ || !previewEnemy_ || !previewTarget_)
        return;

    // Reveal と詠唱を省略しない。実戦と同じ失敗確定時刻からカメラを切り替えます。
    const float movieTime = elapsedTime_ - 1.25f - CrownFinaleTuning::Get().sealCastTime;
    // 出現と詠唱の時間を除き、槍雨の再生区間でだけカメラへ演出姿勢を渡す。
    if (movieTime < 0.0f || movieTime >= CrownFinaleTuning::Get().sealBarrageMovieDuration)
        return;
    engine::Camera* camera = engine::CameraManager::GetInstance()->GetMainCamera();
    // 主カメラを取得できないフレームは姿勢を適用しない。
    if (!camera)
        return;
    // 編集側と実戦のカットを共通計算で求め、通常の追従を外して視点と画角を直接反映します。
    const auto& tuning = CrownFinaleTuning::Get();
    const CrownBarrageCameraPose pose = EvaluateCrownBarrageCamera(
        movieTime, previewEnemy_->GetWorldPosition(), previewTarget_->GetWorldPosition(), tuning);
    const engine::Vector3 direction = pose.target - pose.eye;
    const float horizontal = std::sqrt(direction.x * direction.x + direction.z * direction.z);
    camera->SetFollowTarget(nullptr);
    camera->SetEye(pose.eye);
    camera->SetTarget(pose.target);
    camera->SetRotation({-std::atan2(direction.y, horizontal), std::atan2(direction.x, direction.z), 0.0f});
    camera->SetFovY(pose.fov);
    camera->Update();
}

void ActorDebugPanel::ResolvePreviewProjectileHits() {
    // プレイヤー役が不在か撃破済みなら、プレビュー弾の被弾を処理しません。
    if (!previewPlayer_ || previewPlayer_->IsDead()) {
        return;
    }

    const engine::Vector3 targetPosition = previewPlayer_->GetTranslate();

    for (const auto& bulletPtr : BulletManager::GetInstance()->GetBullets()) {
        Bullet* bullet = bulletPtr.get();
        // 生存中の敵攻撃弾で、マスクにプレイヤーを含むものだけ判定する。
        if (!bullet || bullet->IsDead() ||
            !(bullet->GetCollisionAttribute() & engine::collisionCategories::Get("enemy_attack")) ||
            !(bullet->GetCollisionMask() & engine::collisionCategories::Get("player"))) {
            continue;
        }

        const engine::Vector3 difference = targetPosition - bullet->GetTranslate();

        // Bullet::UpdateのSphereCastと同じ実Colliderで命中を確認します。
        // 原点中心の簡易球だと、中心がずれた標的の手前で弾だけが停止し、ダメージが発生しません。
        // 標的のmask=0は隔離用のため、Object3D::CheckCollisionによる応答除外は適用しません。
        if (!bullet->GetCollider() || !previewPlayer_->GetCollider() ||
            !bullet->GetCollider()->CheckCollision(previewPlayer_->GetCollider()).isColliding) {
            continue;
        }

        // 水平の弾速から押し出す向きを求め、停止した弾では標的との位置関係に置き換えます。
        engine::Vector3 hitDirection = bullet->GetVelocity();
        hitDirection.y = 0.0f;

        if (engine::Math::Length(hitDirection) <= 0.001f) {
            hitDirection = difference;
            hitDirection.y = 0.0f;
        }

        // 位置関係からも水平の向きが定まらなければ+Zを採用する。
        if (engine::Math::Length(hitDirection) <= 0.001f) {
            hitDirection = { 0.0f, 0.0f, 1.0f };
        }

        hitDirection = engine::Math::Normalize(hitDirection);

        // 実戦と同じ通知に弾の威力・属性・状態異常を載せ、被弾後は弾を消費します。
        DamageEvent event;
        event.target = previewPlayer_;
        event.attacker = bullet;
        event.damageAmount = bullet->GetDamage();
        event.damageType = bullet->GetDamageType();
        event.statusEffect = bullet->GetStatusEffect();
        event.knockbackVelocity = { hitDirection.x * 9.5f, 4.2f, hitDirection.z * 9.5f };
        EventManager::GetInstance()->Dispatch(event);
        bullet->Expire(true);
    }
}

// プレビューの敵からPlayerへ、選択した技を基に被弾確認用のイベントを送る。
void ActorDebugPanel::TriggerPreviewPlayerDamage() {
    // 攻撃者と標的が揃わない場合はイベントを作らない。
    if (!previewPlayer_ || !previewEnemy_) {
        return;
    }

    // 攻撃側から標的へ向かう水平の向きを基準にし、重なっていれば既定の方向で試します。
    engine::Vector3 direction = previewPlayer_->GetTranslate() - previewEnemy_->GetTranslate();
    direction.y = 0.0f;

    if (engine::Math::Length(direction) <= 0.001f) {
        direction = { 0.0f, 0.0f, 1.0f };
    }

    direction = engine::Math::Normalize(direction);

    const EnemyAttackDefinition* attack = GetSelectedAttackDefinition();
    DamageEvent event;
    event.target = previewPlayer_;
    event.attacker = previewEnemy_;
    event.damageAmount = attack ? attack->damage : 1.0f;
    event.damageType = GetPreviewDamageType();
    event.statusEffect = GetPreviewStatusEffect();

    // 技の局所座標で指定した吹き飛びをワールド速度へ変換し、未指定なら既存の確認用速度を使います。
    if (attack && engine::Math::Length(attack->knockbackVelocity) > 0.001f) {
        const engine::Vector3 right = { direction.z, 0.0f, -direction.x };
        event.knockbackVelocity =
            right * attack->knockbackVelocity.x +
            engine::Vector3{ 0.0f, attack->knockbackVelocity.y, 0.0f } +
            direction * attack->knockbackVelocity.z;
    } else {
        // 旧プロファイルのプレビュー用速度を維持します。
        event.knockbackVelocity = { direction.x * 9.5f, 4.2f, direction.z * 9.5f };
    }

    // 実戦と同じ購読先で被弾を処理できるよう、無敵時間も含めたダメージ通知を送ります。
    event.invincibilityDuration = attack && attack->invincibilityDuration > 0.0f
        ? attack->invincibilityDuration
        : 1.0f;
    EventManager::GetInstance()->Dispatch(event);
}

DamageType ActorDebugPanel::GetPreviewDamageType() const {
    // 観測対象の属性から、ダミーへの命中試験で使うダメージ種別を選ぶ。
    const auto* descriptor = GetPreviewDescriptor();
    return descriptor ? descriptor->damageType : DamageType::kPhysical;
}

StatusEffectApplication ActorDebugPanel::GetPreviewStatusEffect() const {
    // 選択中の攻撃定義に状態異常がある場合だけ、持続時間と VFX を再現する。
    StatusEffectApplication status;
    const EnemyAttackDefinition* attack = GetSelectedAttackDefinition();

    // 技がないか状態異常の指定が空なら、既定の状態異常なしを返す。
    if (!attack || attack->statusEffectType.empty()) {
        return status;
    }

    // 現在型を割り当てるのは燃焼指定だけ。持続時間などは技の定義から取る。
    if (attack->statusEffectType == "burning") {
        status.type = StatusEffectType::kBurning;
    }

    status.duration = attack->statusDuration;
    status.tickInterval = attack->statusTickInterval;
    status.tickDamage = attack->statusTickDamage;
    status.vfxPreset = attack->statusVfx;
    return status;
}

void ActorDebugPanel::RecordTimelineSample() {
    // 実際のプレビュー対象から速度・高さ・変形量・演出数を取得し、同時刻の標本は置換する。
    engine::Object3D* actor = playerCopyMode_ ? static_cast<engine::Object3D*>(previewPlayer_) : static_cast<engine::Object3D*>(previewEnemy_);

    // 観測する役者が消えていれば、現在時刻の記録は作れない。
    if (!actor) {
        return;
    }

    const engine::Vector3 velocity = playerCopyMode_ ? previewPlayer_->GetVelocity() : previewEnemy_->GetVelocity();
    const engine::Vector3 position = actor->GetTranslate();
    const float groundY = GetGroundPosition().y;

    TimelineSample sample;
    sample.time = elapsedTime_;
    // 速度は上下も含む三次元の大きさ。高さはプレビューの基準地面を0として表示する。
    sample.speed = std::sqrt(
        velocity.x * velocity.x +
        velocity.y * velocity.y +
        velocity.z * velocity.z);
    sample.height = (std::max)(0.0f, position.y - groundY);
    engine::Vector3 scaleMultiplier = {
        std::abs(previewBaseScale_.x) > 0.0001f ? std::abs(actor->GetScale().x / previewBaseScale_.x) : 1.0f,
        std::abs(previewBaseScale_.y) > 0.0001f ? std::abs(actor->GetScale().y / previewBaseScale_.y) : 1.0f,
        std::abs(previewBaseScale_.z) > 0.0001f ? std::abs(actor->GetScale().z / previewBaseScale_.z) : 1.0f
    };

    // 本体Transformに加え、描画だけの伸縮を掛けてから最も変形した軸を記録します。
    if (const engine::MeshRenderer* renderer = actor->GetMeshRenderer()) {
        const engine::Vector3& visualScale = renderer->GetVisualScale();
        scaleMultiplier.x *= std::abs(visualScale.x);
        scaleMultiplier.y *= std::abs(visualScale.y);
        scaleMultiplier.z *= std::abs(visualScale.z);
    }

    // 基準と同じ大きさを0とし、縮みと伸びのうち変化が最も大きい軸の割合を記録する。
    sample.deformation = (std::max)({
        std::abs(scaleMultiplier.x - 1.0f),
        std::abs(scaleMultiplier.y - 1.0f),
        std::abs(scaleMultiplier.z - 1.0f)
    });
    sample.hitReaction = previewEnemy_ ? previewEnemy_->GetDamageReactionWeight() : 0.0f;
    sample.gpuParticleSystems = static_cast<float>(engine::GpuParticleManager::GetInstance()->GetActiveSystemCount());

    // CPU粒子のあるシーンだけ、観測時点の個数も記録する。
    if (previewScene_) {
        if (const engine::ParticleSystem* particles = previewScene_->GetParticleSystem()) {
            sample.cpuParticles = static_cast<float>(particles->GetActiveParticleCount());
        }
    }

    sample.meshEffects = static_cast<float>(engine::MeshEffectManager::GetInstance()->GetActiveEffects().size());
    sample.debrisPieces = static_cast<float>(engine::DebrisEffectManager::GetInstance()->GetActivePieceCount());
    sample.phase = GetCurrentPhaseName();

    // 時刻差が固定刻みの4分の1未満なら同じ観測点として上書きし、グラフに点を重ねない。
    if (!timelineSamples_.empty() && std::abs(timelineSamples_.back().time - sample.time) < kFixedPreviewStep * 0.25f) {
        timelineSamples_.back() = std::move(sample);
    } else {
        timelineSamples_.push_back(std::move(sample));
    }
}

const char* ActorDebugPanel::GetCurrentPhaseName() const {
    // 観測対象の種類ごとに実行中の状態を取得し、タイムラインの段階名へ使う。
    if (playerCopyMode_ && previewPlayer_)
        return previewPlayer_->GetCopyAbilityStateLabel();
    // 主役が分裂などで退場し動作を完了した場合は、完了後の段階を返す。
    if (previewSequenceCompleted_ && !previewEnemy_)
        return "分裂後";
    const auto* descriptor = GetPreviewDescriptor();
    // 敵の登録が個別の段階名を返せる場合に優先する。
    if (previewEnemy_ && descriptor && descriptor->phaseName)
        if (const char* label = descriptor->phaseName(*previewEnemy_)) return label;

    return previewEnemy_ ? "攻撃シミュレーション" : "未生成";
}

bool ActorDebugPanel::IsGiantHookSplitPreview() const {
    // 巨大スライムの分裂プレビューは通常攻撃と距離・再生長が異なる。
    return !playerCopyMode_ && GetPreviewOption() &&
        (previewOptionId_ == "hook_split_ground" || previewOptionId_ == "hook_split_air");
}

void ActorDebugPanel::MaintainGrounding(BaseEnemy* enemy, float groundY) {
    // 敵が存在するときは、その真下にある地面の高さを取り直す。
    if (enemy) groundY = ResolveGroundHeight(enemy->GetWorldPosition(), groundY);

    // 敵が不在なら接地処理を行わない。接地の基準はレイで取得した地面の高さ。
    if (!enemy) {
        return;
    }

    engine::Vector3 position = enemy->GetTranslate();
    engine::Vector3 velocity = enemy->GetVelocity();

    // 床以下で上昇していない場合は、床へ戻してY速度をゼロにする。
    if (position.y <= groundY && velocity.y <= 0.0f) {
        position.y = groundY;
        velocity.y = 0.0f;
        enemy->SetTranslate(position);
        enemy->SetVelocity(velocity);
        enemy->SetGrounded(true);
    } else if (position.y > groundY + 0.001f) {
        // 床との高さに差がある場合は、空中として次の固定刻みへ渡す。
        enemy->SetGrounded(false);
    }
}

void ActorDebugPanel::SyncTargetTransform() {
    // 標的距離の操作をシーン内のダミーへ反映し、実プレイヤー型でも移動入力を止める。
    // コピーでは標的の配置を別の分岐で管理するため、この同期は行わない。
    if (playerCopyMode_)
        return;
    // 敵攻撃プレビューの標的が未生成なら位置を設定できない。
    if (!previewTarget_) {
        return;
    }

    const engine::Vector3 ground = GetGroundPosition();
    const float targetY = previewPlayer_ ? ground.y : ground.y + 0.72f;
    previewTarget_->SetTranslate({ground.x + std::sin(sourceRotation_.y) * targetDistance_,
        targetY, ground.z + std::cos(sourceRotation_.y) * targetDistance_});
    previewTarget_->SetIsVisible(showTarget_);

    // 実Player型の標的なら、落下と入力を止めて配置位置にとどめる。
    if (previewPlayer_) {
        previewPlayer_->SetGravity(0.0f);
        previewPlayer_->SetMaxFallSpeed(0.0f);
        previewPlayer_->SetIsControlActive(false);
        previewPlayer_->SetGrounded(true);
    }

    previewTarget_->UpdateLocalMatrix();
    previewTarget_->UpdateWorldMatrix();
}

void ActorDebugPanel::MarkPreviewFamilyEditorInternal() {
    // 観測用 Object を保存・選択対象から外し、必要な衝突属性だけ残す。
    // プレビュー先シーンがなければ、対象の名前を調べられない。
    if (!previewScene_) {
        return;
    }

    for (const auto& object : previewScene_->GetObjects()) {
        // 専用の接頭辞に一致する複製だけを内部専用にし、通常の個体は変更しない。
        if (!HasPreviewPrefix(object.get())) {
            continue;
        }

        object->SetEditorInternal(true);
        object->SetIsLocked(true);
        const uint32_t attribute = object.get() == previewPlayer_ ? engine::collisionCategories::Get("player")
            : (playerCopyMode_ && object.get() == previewEnemy_ ? engine::collisionCategories::Get("enemy") : 0);
        object->SetCollisionAttribute(attribute);
        object->SetCollisionMask(0);
    }
}

void ActorDebugPanel::ConfigureEnemy(BaseEnemy* enemy) {
    // 本番用の敵型を使いながら、編集用の名前・判定・標的へ差し替える。
    if (!enemy) {
        return;
    }

    const engine::Vector3 ground = GetGroundPosition();
    PreparePreviewMetadata(*enemy, std::string(kPreviewEnemyName) + "_" + GetSelectedEnemyType());
    // 下書きを再生する場合だけ、保存済み設定に代わって編集値を役者へ渡す。
    if (useDraftProfile_) enemy->SetEditorPreviewProfile(draftProfile_);
    enemy->SetTranslate(ground);
    enemy->SetRotation(sourceRotation_);
    enemy->SetScale(sourceScale_);
    enemy->SetVelocity({ 0.0f, 0.0f, 0.0f });
    enemy->SetGrounded(true);
    enemy->SetDetectionRange(30.0f);

    // Profileの攻撃IDと追加確認IDを、ゲーム側で登録した実際の敵APIへ渡します。
    const auto* descriptor = GetPreviewDescriptor();
    const auto* attack = GetSelectedAttackDefinition();
    const auto* option = GetPreviewOption();
    if (descriptor && !descriptor->selectAttack(*enemy,
        option ? option->id : (attack ? attack->id : std::string{})))
        profileStatus_ = "敵とプレビュー登録の型が一致しません。";

    // 個別の準備処理が登録されていたら、生成の接続を行う前に現在の観測条件を渡す。
    if (descriptor && descriptor->prepare) descriptor->prepare(*enemy, GetEnemyPreviewContext());
    ConnectPreviewSpawns(*enemy);
}

// 登録された技の確認に必要な標的・粒子・地面・追加プレビューの選択をまとめて返す。
EnemyAttackPreviewContext ActorDebugPanel::GetEnemyPreviewContext() const {
    return {previewTarget_, previewScene_ ? previewScene_->GetParticleSystem() : nullptr,
        GetGroundPosition(), previewOptionId_, prismChantOnly_};
}

// 確認用の敵を保存対象から外して衝突を無効にし、隔離した標的をセットする。
void ActorDebugPanel::PreparePreviewMetadata(BaseEnemy& enemy, const std::string& name) {
    enemy.SetName(name);
    enemy.SetClassName("EditorOnly");
    enemy.SetEditorInternal(true);
    enemy.SetIsLocked(true);
    enemy.SetCollisionAttribute(0);
    enemy.SetCollisionMask(0);
    enemy.SetTarget(previewTarget_);
}

// 増援を出す処理が登録された敵だけ、隔離プレビュー内への生成先を設定する。
void ActorDebugPanel::ConnectPreviewSpawns(BaseEnemy& enemy) {
    if (const auto* entry = EnemyAttackPreviewRegistry::Find(enemy.GetEnemyType()); entry && entry->connectSpawns)
        entry->connectSpawns(enemy, MakePreviewSpawnCallback());
}

// 現在のセッション中にだけ有効な、増援を隔離シーンへ送るコールバックを作る。
std::function<void(std::unique_ptr<BaseEnemy>)> ActorDebugPanel::MakePreviewSpawnCallback() {
    const std::weak_ptr<SpawnSession> session = spawnSession_;
    return [this, session](std::unique_ptr<BaseEnemy> enemy) {
        // トークン失効後はthisもSceneも参照しません。停止後の古いコールバックを安全に捨てます。
        if (session.expired()) return;
        AddPreviewSpawn(std::move(enemy));
    };
}

void ActorDebugPanel::AddPreviewSpawn(std::unique_ptr<BaseEnemy> enemy) {
    // 停止済みの再生や切替前のシーンから届いた生成要求は、現在のシーンへ追加しません。
    if (!enemy || !spawnSession_ || !sceneManager_ || sceneManager_->GetCurrentScene() != previewScene_) return;
    PreparePreviewMetadata(*enemy, std::string(kPreviewNamePrefix) + "Spawned_" + std::to_string(spawnedPreviewObjects_.size()));
    // 増援がさらに増援を出す場合も同じ隔離経路へつなぎ、削除処理で見つけられるよう参照を記録します。
    ConnectPreviewSpawns(*enemy);
    auto* raw = enemy.get();
    spawnedPreviewObjects_.push_back(raw);
    previewScene_->AddObject(std::move(enemy));
}

void ActorDebugPanel::ApplyRecommendedSettings() {
    // 選択攻撃の推奨距離と長さを UI の初期値に戻す。
    targetDistance_ = GetRecommendedTargetDistance();
    loopDuration_ = GetRecommendedLoopDuration();
}

void ActorDebugPanel::LoadSelectedProfile() {
    // 攻撃の切り替え時は Undo と下書き選択を初期化し、最新の JSON を読む。
    authoringUndo_.clear();
    authoringRedo_.clear();
    authoringGestureOpen_ = false;
    profileAttackIndex_ = 0;
    previewOptionId_.clear();
    // コピー確認では、選択技が新しい能力に含まれない場合に最初の技を選び直す。
    if (playerCopyMode_) {
        const auto* copy = GetCopyDescriptor();
        if (copy && !copy->FindAction(copyActionId_)) copyActionId_ = copy->actions.front().id;
    }
    // 前回の実行時キャッシュを無効にし、この種類の保存済みデータを読みます。
    const std::string enemyType = GetSelectedEnemyType();
    EnemyAttackProfile::InvalidateCache(enemyType);
    const bool loaded = editableProfile_.LoadForEnemy(enemyType, &profileStatus_);

    // コピー確認では、プレイヤー能力へ割り当てられた最初の共通攻撃を選びます。
    if (playerCopyMode_) {
        for (std::int32_t i = 0; i < static_cast<std::int32_t>(editableProfile_.attacks.size()); ++i) {
            if (GetCopyProfileActionId(editableProfile_.attacks[i])) {
                profileAttackIndex_ = i;
                SelectCopyProfileAction();
                break;
            }
        }
    }

    // 編集できる技が空なら対象外と表示し、有効な設定を読み込めた場合には保存先を示す。
    if (editableProfile_.attacks.empty()) {
        profileStatus_ = enemyType + " は攻撃プロファイル編集の対象外です。";
    } else if (loaded) {
        profileStatus_ = "読み込みました。保存先: " + EnemyAttackProfile::GetDefaultPath(enemyType);
    }

    profileDirty_ = false;
}

// 攻撃シーケンスと本体アニメーションの参照を検証し、有効なデータを保存する。
void ActorDebugPanel::SaveSelectedProfile(bool restartPreview) {
    // 編集する攻撃が一つもなければ空のファイルを保存しない。
    if (editableProfile_.attacks.empty()) {
        return;
    }

    // 調整中の不正なキーを補正で隠さず、保存前に問題を表示します。
    for (const auto& attack : editableProfile_.attacks) {
        if (!attack.sequence.Validate(&profileStatus_))
            return;
        // 無効なシーケンスは必須素材の検証から除く。
        if (!attack.sequence.enabled)
            continue;
        for (const auto& track : attack.sequence.tracks) {
            // 有効な本体アニメーショントラックだけ、参照先のクリップを開けるか確認する。
            if (!track.enabled || track.type != "body_animation")
                continue;
            engine::BodyAnimationClip clip;

            if (!clip.Load(engine::BodyAnimationClip::ResolveAssetPath(track.preset))) {
                profileStatus_ = "本体アニメーションを読み込めません: " + track.preset;
                return;
            }
        }
    }

    // 技が外部シーケンスを参照する場合は、その素材も保存できたときだけプロフィールの保存へ進みます。
    if (const auto* selected = GetSelectedAttackDefinition(); selected && !selected->sequence.assetPath.empty()) {
        if (!EnemyAttackProfile::SaveSequenceAsset(selected->sequence.assetPath, selected->sequence, &profileStatus_))
            return;
        EnemyAttackProfile::InvalidateCache();
    }

    editableProfile_.Sanitize();
    const std::string path = EnemyAttackProfile::GetDefaultPath(editableProfile_.enemyType);

    // 保存が成功したときだけ種類のキャッシュと編集済み状態を更新し、必要なら保存後の設定で再生を再構築します。
    if (editableProfile_.SaveToFile(path, &profileStatus_)) {
        EnemyAttackProfile::InvalidateCache(editableProfile_.enemyType);
        profileStatus_ = "保存しました: " + path;
        profileDirty_ = false;
        ApplyRecommendedSettings();

        // プレビューが有効で呼び出し元が再開を指定した場合だけ、保存内容で作り直す。
        if (enabled_ && restartPreview) {
            useDraftProfile_ = false;
            draftRefreshPending_ = false;
            RestartPreview();
        }
    }
}

void ActorDebugPanel::ResetSelectedProfile() {
    // 既定値への復帰は編集メモリ内だけで行い、保存ボタンまで JSON を触らない。
    editableProfile_ = EnemyAttackProfile::CreateDefault(GetSelectedEnemyType());
    profileAttackIndex_ = 0;
    profileDirty_ = !editableProfile_.attacks.empty();
    profileStatus_ = "既定値へ戻しました。保存するまでJSONには反映されません。";
    ApplyRecommendedSettings();
}

const EnemyAttackDefinition* ActorDebugPanel::GetSelectedAttackDefinition() const {
    // 通常プロファイルを抑止する確認項目か空の攻撃一覧ならnullptr。それ以外は範囲内に収めた添字を使う。
    const auto* option = GetPreviewOption();
    if ((option && option->suppressProfile) || editableProfile_.attacks.empty()) {
        return nullptr;
    }

    const std::int32_t clampedIndex = std::clamp(profileAttackIndex_, 0, static_cast<std::int32_t>(editableProfile_.attacks.size()) - 1);
    return &editableProfile_.attacks[clampedIndex];
}

EnemyAttackDefinition* ActorDebugPanel::GetSelectedAttackDefinition() {
    // 読み取り版と同じ境界確認を使い、編集可能な参照へ変換する。
    return const_cast<EnemyAttackDefinition*>(static_cast<const ActorDebugPanel*>(this)->GetSelectedAttackDefinition());
}

float ActorDebugPanel::GetRecommendedTargetDistance() const {
    // 追加確認項目、保存済みProfile、登録時の既定値の順に採用します。
    if (const auto* option = GetPreviewOption()) return option->targetDistance;
    if (const auto* attack = GetSelectedAttackDefinition()) return attack->recommendedTargetDistance;
    const auto* descriptor = GetPreviewDescriptor();
    return descriptor ? descriptor->targetDistance : 6.0f;
}

// 再生長は秒。追加確認の計算値、技の設定、敵の既定値の順で取得する。
float ActorDebugPanel::GetRecommendedLoopDuration() const {
    if (const auto* option = GetPreviewOption()) return option->duration();
    if (const auto* attack = GetSelectedAttackDefinition()) return attack->previewDuration;
    const auto* descriptor = GetPreviewDescriptor();
    return descriptor ? descriptor->duration : 4.6f;
}

// 現在の選択に対応する敵型のプレビュー登録を参照する。
const EnemyAttackPreviewDescriptor* ActorDebugPanel::GetPreviewDescriptor() const {
    return EnemyAttackPreviewRegistry::Find(GetSelectedEnemyType());
}

// 敵の追加確認項目を返す。コピー確認には敵の追加項目を使わない。
const EnemyAttackPreviewOption* ActorDebugPanel::GetPreviewOption() const {
    return playerCopyMode_ ? nullptr : EnemyAttackPreviewRegistry::FindOption(enemyType_, previewOptionId_);
}

// 登録上の追加確認項目が存在し、封印失敗の項目が選択中かを返す。
bool ActorDebugPanel::IsSealBarragePreview() const {
    return GetPreviewOption() && previewOptionId_ == "seal_barrage_preview";
}

// 空中のフック分裂が有効な追加確認項目として選択されているかを返す。
bool ActorDebugPanel::IsAirHookSplitPreview() const {
    return GetPreviewOption() && previewOptionId_ == "hook_split_air";
}

const char* ActorDebugPanel::GetSelectedEnemyType() const {
    // コピー技の候補と敵攻撃の候補で別の一覧を使う。
    if (playerCopyMode_) {
        const auto* copy = GetCopyDescriptor();
        return copy ? copy->profileType.c_str() : "Slime";
    }

    return enemyType_.c_str();
}

bool ActorDebugPanel::IsCurrentSceneReady() const {
    // 現シーンと描画基盤が揃うまで観測用 Object を生成しない。
    return sceneManager_ && sceneManager_->GetCurrentScene() && sceneManager_->GetCurrentScene()->GetObject3DCommon();
}

// 撃破と継承で別の演出尺を秒で返す。本編のシーンが取得できない場合はそれぞれの既定尺。
float ActorDebugPanel::GetCrownMovieDuration() const {
    const auto* game=sceneManager_?dynamic_cast<GamePlayScene*>(sceneManager_->GetCurrentScene()):nullptr;
    if (!game) {
        return crownDefeatMode_ ? 12.0f : 18.0f;
    }
    return crownDefeatMode_ ? game->GetCrownDefeatDuration() : game->GetCrownFinaleTiming().movieDuration;
}

// 現在選んだ能力のコピー技プレビュー登録を参照する。
const CopyAbilityPreviewDescriptor* ActorDebugPanel::GetCopyDescriptor() const {
    return CopyAbilityPreviewRegistry::Find(copyType_);
}

// 能力の登録から、選択中の操作IDに一致する技を探す。
const CopyAbilityPreviewAction* ActorDebugPanel::GetCopyAction() const {
    const auto* copy = GetCopyDescriptor();
    return copy ? copy->FindAction(copyActionId_) : nullptr;
}

// 借用する文字列はコピー能力の登録が保持する。共通の特殊攻撃と個別実装の両方に対応する。
const std::string* ActorDebugPanel::GetCopyProfileActionId(const EnemyAttackDefinition& attack) const {
    const auto* copy = GetCopyDescriptor();
    if (!copy || attack.sequence.binding != "player_special") return nullptr;

    for (const auto& [attackId, actionId] : copy->profileActions)
        if (attackId == attack.id) return &actionId;

    return attack.sequence.enabled && copy->FindAction(copy->profileActionId) ? &copy->profileActionId : nullptr;
}

void ActorDebugPanel::SelectCopyProfileAction() {
    const auto* attack = GetSelectedAttackDefinition();
    if (attack) {
        if (const auto* action = GetCopyProfileActionId(*attack)) copyActionId_ = *action;
    }
}

// 基本値を反映するため先頭から役者を作り直し、再生・一時停止の選択を保つ。
void ActorDebugPanel::RefreshStatusPreview() {
    statusRefreshPending_ = false;
    // 隔離再生が無効か本番再生中なら、更新要求の解除だけ行う。
    if (!enabled_ || !IsCurrentSceneReady() || sceneManager_->IsPlaying()) return;
    const bool wasPlaying = playing_;
    // 初期値から再生成し、ダミーの耐久値やコピー状態を通常Sceneの一括適用から保護します。
    RestartPreview();
    playing_ = wasPlaying;
    ApplyEffectPlaybackState();
}

// 基本値の表示対象を切り替える。typeが空ならプレイヤー、指定があれば該当の敵型。
void ActorDebugPanel::SelectStatusTarget(const std::string& type) {
    StopPreview();
    statusTab_ = true;
    SetPlayerCopyMode(type.empty());
    if (!type.empty()) {
        enemyType_ = type;
        LoadSelectedProfile();
        ApplyRecommendedSettings();
    }
    authoringActorSelected_ = false;
    selectedTrack_ = -1;
}


// UIから呼ぶ入口を共通セッションへ集約する。実体生成はゲーム側のコールバックのみで行う。
void ActorDebugPanel::CreatePreviewObjects(bool) { if (session_) enabled_ = session_->Begin(); }
void ActorDebugPanel::RemovePreviewObjects() { if (session_) session_->Stop(); }

void ActorDebugPanel::BeginEffects() {
    // 自動カットだけ元の視点を戻す。通常確認中の手動カメラ操作はそのまま残す。
    restoreMovieCamera_ = {};
    if (IsSealBarragePreview() && sealBarrageMovieCameraPreview_) {
        // 自動で動かすカメラが現在存在する場合に復元用の値を保存する。
        if (auto* camera = engine::CameraManager::GetInstance()->GetMainCamera()) {
            const auto eye = camera->GetEye(), target = camera->GetTargetPoint(), rotation = camera->GetRotation();
            const auto generation = sceneManager_->GetSceneGeneration();
            const auto followId = camera->GetFollowTarget() ? camera->GetFollowTarget()->EnsureReplayId() : 0;
            auto* manager = sceneManager_;
            // 同じシーン内で終了した場合に限り、位置・回転と追従対象を復元します。対象は古いポインターではなくIDから探します。
            restoreMovieCamera_ = [manager, generation, eye, target, rotation, followId] {
                if (!manager || manager->GetSceneGeneration() != generation) return;
                auto* restored = engine::CameraManager::GetInstance()->GetMainCamera();
                // 終了時に主カメラを取得できない場合は復元を行わない。
                if (!restored) return;
                engine::Object3D* follow = nullptr;
                // 元の追従対象IDがあれば現シーン内を検索し、既にいない対象は接続し直さない。
                if (followId && manager->GetCurrentScene())
                    for (const auto& object : manager->GetCurrentScene()->GetObjects())
                        if (object && object->GetReplayId() == followId) follow = object.get();
                restored->SetFollowTarget(follow); restored->SetEye(eye); restored->SetTarget(target); restored->SetRotation(rotation); restored->Update();
            };
        }
    }

    // エディター用セッションを開くのは一度だけにし、各エフェクト管理のプレビューと本編を分けます。
    if (effectsOwned_) return;
    BulletManager::GetInstance()->BeginEditorSession();
    engine::GpuParticleManager::GetInstance()->BeginEditorSession();
    engine::MeshEffectManager::GetInstance()->BeginEditorSession();
    engine::DebrisEffectManager::GetInstance()->BeginEditorSession();
    engine::VfxSequencer::BeginEditorSession();
    // CPU粒子を持つシーンでだけ、CPU粒子にも編集専用セッションを開く。
    if (auto* scene = sceneManager_->GetCurrentScene())
        if (auto* particles = scene->GetParticleSystem()) particles->BeginEditorSession();
    effectsOwned_ = true;
}
void ActorDebugPanel::EndEffects() {
    // このパネルが演出セッションを開いていなければ、共有の演出管理には触れない。
    if (!effectsOwned_) return;
    // OneShotの停止で他の管理系へ終了通知が出るため、依存先より先に閉じる。
    engine::VfxSequencer::EndEditorSession();
    BulletManager::GetInstance()->EndEditorSession();
    engine::GpuParticleManager::GetInstance()->EndEditorSession();
    engine::MeshEffectManager::GetInstance()->EndEditorSession();
    engine::DebrisEffectManager::GetInstance()->EndEditorSession();
    // 現在のシーンがCPU粒子を持つ場合は、そちらの編集セッションも閉じる。
    if (auto* scene = sceneManager_->GetCurrentScene())
        if (auto* particles = scene->GetParticleSystem()) particles->EndEditorSession();
    // 各管理系を閉じ終えてから、必要な場合だけ退避していたカメラを復元します。
    effectsOwned_ = false;
    if (restoreMovieCamera_) restoreMovieCamera_();
    restoreMovieCamera_ = {};
}
float ActorDebugPanel::ResolveGroundHeight(const engine::Vector3& position, float fallback) const {
    // プレビューの複製を床として拾わないよう、実シーンの地面にだけ下向きのレイを飛ばします。
    engine::PhysicsQueryFilter filter;
    filter.mask = engine::collisionCategories::Get("ground");
    filter.acceptsObject = [](const engine::Object3D* object) { return object && !object->IsEditorInternal(); };
    const auto hit = engine::CollisionManager::GetInstance()->Raycast(position + engine::Vector3{0,2,0}, {0,-1,0}, 80, filter);
    // 対象が地形のない位置に置かれた場合も、表示確認を続けられるよう元の高さを使う。
    return hit.isHit && hit.normal.y > .2f ? hit.hitPoint.y : fallback;
}
#endif
