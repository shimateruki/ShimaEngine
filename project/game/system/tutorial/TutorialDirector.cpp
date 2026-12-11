#define NOMINMAX
#include <cstdint>
#include "game/system/tutorial/TutorialDirector.h"

#include "BaseScene.h"
#include "BaseEnemy.h"
#include "game/actor/enemy/spawn/EnemyFactory.h"
#include "CollisionManager.h"
#include "CollisionConfig.h"
#include "Camera.h"
#include "CameraManager.h"
#include "DebugConsole.h"
#include "GimmickStageGate.h"
#include "InputManager.h"
#include "game/ui/InputGlyphResolver.h"
#include "engine/graphics/2d/SpriteLayoutScaler.h"
#include "Player.h"
#include "SceneManager.h"
#include "Sprite.h"
#include "SpriteCommon.h"
#include "engine/graphics/2d/SpriteLayoutVideo.h"
#include "TextureManager.h"
#include "WinApp.h"

#include <fstream>
#include <utility>

#ifdef USE_IMGUI
#include "imgui.h"
#endif

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>

using json = nlohmann::json;

namespace {
constexpr float kPromptFadeResponse = 9.0f;
constexpr float kPromptVideoCompletionSeconds = 0.6f;
constexpr float kPromptVideoCheckHeightRatio = 0.4f;
constexpr const char* kPromptVideoCompletionTexture = "ui/tutorial/tutorial_prompt_complete.png";
constexpr float kObjectiveFadeResponse = 10.0f;
constexpr float kObjectiveScreenMargin = 54.0f;
constexpr char kExitGateName[] = "Gimmick_StageGate";

const std::array<std::string, 1> kThrowEnemy{"Tutorial_PinkSlime_Throw"};
const std::string kAbsorbEnemy = "Tutorial_PinkSlime_Absorb";
const std::array<std::string, 3> kAbilityEnemies{
    "Tutorial_AbilityTarget_0", "Tutorial_AbilityTarget_1", "Tutorial_AbilityTarget_2"};


// リプレイの手順番号2は廃止した視点操作。以降の保存番号は既存データと揃える。
constexpr std::int32_t kRemovedLookReplayIndex = 2;
constexpr const char* kJumpLandingName = "TutorialCoast_JumpLanding";
constexpr float kJumpHintDistance = 17.0f; // 着地足場の中心から案内を出す水平距離。
constexpr float kPracticeFallLimitY = -18.0f; // プレイヤーと同じワールド座標の落下復帰ライン。

// 落下しても生存したままの練習相手だけを、再配置の対象にする。
bool HasPracticeEnemyFallen(const BaseEnemy* enemy) {
    return enemy && !enemy->IsDead() && !enemy->IsReplayRemoved() &&
        (!enemy->GetParameters() || enemy->GetParameters()->hp > 0.0f) &&
        enemy->GetWorldPosition().y < kPracticeFallLimitY;
}

// プレイヤーを既存の復帰地点へ戻し、移動速度と追従カメラの補間を消す。
void ReturnPlayerToPracticeCheckpoint(Player& player) {
    player.SetTranslate(player.GetRespawnPosition());
    player.SetVelocity({});
    player.UpdateWorldMatrix(true);

    // カメラがある場合は、島の反対側から復帰した直後に長く追いかけさせない。
    if (auto* camera = engine::CameraManager::GetInstance()->GetMainCamera()) {
        camera->ResetFollowSmoothing();
    }
}

// 旧レイアウトの動画だけを既存枠へ描画する。返す寸法は達成アイコンの配置に使う画面ピクセル。
std::optional<engine::Vector2> DrawLegacyPromptVideoFrame(engine::VideoSpritePlayer& player, engine::Sprite& sprite) {
    const engine::Vector2 frameSize = sprite.GetSize();
    constexpr float kVideoWidth = static_cast<float>(engine::VideoSpritePlayer::kWidth);
    constexpr float kVideoHeight = static_cast<float>(engine::VideoSpritePlayer::kHeight);
    const float scale = (std::min)(frameSize.x / kVideoWidth, frameSize.y / kVideoHeight);
    // 配置による非表示も尊重し、正の寸法を持つ枠にだけ動画を描く。
    if (!std::isfinite(scale) || scale <= 0.0f) {
        return std::nullopt;
    }

    // 配置したアンカーと位置を使い、画面サイズや枠編集によって映像が縦横に伸びないよう収める。
    const auto authoredTexture = sprite.GetTextureHandle();
    const bool authoredVisibility = sprite.IsVisible();
    const engine::Vector2 videoSize{kVideoWidth * scale, kVideoHeight * scale};
    // 先頭フレームの準備中は動画も達成表示も描かず、操作案内を残す。
    if (!player.ApplyFrameTo(sprite)) {
        return std::nullopt;
    }

    sprite.SetSize(videoSize);
    sprite.SetVisible(true);
    sprite.Update();
    sprite.Draw();

    // 描画コマンドへ記録した後、通常のSprite描画とエディターで使う配置値へ戻す。
    sprite.SetVisible(authoredVisibility);
    sprite.SetTextureHandle(authoredTexture);
    engine::spriteLayoutVideo::SetTexture(sprite, authoredTexture);
    sprite.SetSize(frameSize);
    return videoSize;
}

float HorizontalDistance(const engine::Vector3& a, const engine::Vector3& b) {
    // 移動課題の進捗には段差の高さを含めず、地面上の距離を使う。
    const float dx = a.x - b.x;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

void SetFullTextureRect(engine::Sprite* sprite, const std::string& texturePath, const engine::Vector2& maxSize) {
    // Spriteと画像パスが揃う場合、画像全体を使い枠内に縦横比を保って収める。maxSizeは画面ピクセル。
    if (!sprite || texturePath.empty()) {
        return;
    }

    const uint32_t handle = engine::Sprite::LoadTexture(texturePath);

    // 画像を取得できない場合は手元のUVとサイズを維持する。
    if (handle == 0) {
        return;
    }

    sprite->SetTextureHandle(handle);
    sprite->SetTextureName(texturePath);
    const auto& metadata = engine::TextureManager::GetInstance()->GetMetadata(handle);
    sprite->SetTextureRect({0.0f, 0.0f}, {static_cast<float>(metadata.width), static_cast<float>(metadata.height)});

    const float textureWidth = static_cast<float>((std::max)(metadata.width, size_t{1}));
    const float textureHeight = static_cast<float>((std::max)(metadata.height, size_t{1}));
    const float fitScale = (std::min)(maxSize.x / textureWidth, maxSize.y / textureHeight);
    sprite->SetSize({textureWidth * fitScale, textureHeight * fitScale});
}
} // namespace

// 課題の切り替えに合わせ、案内、練習敵、短いカメラ演出を同期します。

TutorialDirector::TutorialDirector() = default;
TutorialDirector::~TutorialDirector() = default;

// シーン・Player・入力を借用し、手順と表示を準備できた場合にtrueを返す。過去の実行状態は先に終了する。
bool TutorialDirector::Initialize(engine::BaseScene* scene, Player* player, engine::InputManager* inputManager, bool alreadyCleared) {
    Finalize();
    scene_ = scene;
    player_ = player;
    inputManager_ = inputManager;

    // シーン、プレイヤー、入力を借用できる場合だけ課題と案内を準備する。
    if (!scene_ || !player_ || !inputManager_) {
        engine::DebugConsole::GetInstance()->AddLog("[Tutorial] 進行を初期化できませんでした。");
        return false;
    }

    // UI参照とゲートを結んでから、練習敵の初期状態を退避する。
    BindPromptSprites();
    ReloadPromptVideoLayout();
    exitGate_ = dynamic_cast<GimmickStageGate*>(FindObjectByName(kExitGateName));

    // クリア済みで再訪した場合は導入前に完了状態へ戻し、開放時の発光なしで出口を使えるようにする。
    if (alreadyCleared) {
        started_ = true;
        completed_ = true;
        currentStep_ = TutorialStep::kComplete;
    }
    SetGateTransitionEnabled(alreadyCleared, false);

    const std::array practiceEnemies{kThrowEnemy.front(), kAbsorbEnemy, kAbilityEnemies[0], kAbilityEnemies[1], kAbilityEnemies[2]};
    for (const auto& objectName : practiceEnemies) {
        auto* enemy = dynamic_cast<BaseEnemy*>(FindObjectByName(objectName));

        // 名前で見つからないか敵型ではない対象は登録せず、名前をログに残す。
        if (!enemy) {
            engine::DebugConsole::GetInstance()->AddLog("[Tutorial] Spawn enemy not found: " + objectName);
            continue;
        }

        SpawnEnemySlot slot;
        slot.objectName = objectName;
        slot.initialDefinition = enemy->ExportToJson();
        slot.initialCustomState = enemy->CaptureReplayState().custom;
        slot.initialPosition = enemy->GetTranslate();

        // 衝突属性とマスクは配置値を利用する。値が0なら、出現時に使う既定の敵カテゴリと対象を補う。
        slot.collisionAttribute = enemy->GetCollisionAttribute() != 0 ? enemy->GetCollisionAttribute() : engine::collisionCategories::Get("enemy");
        slot.collisionMask = enemy->GetCollisionMask() != 0
                                 ? enemy->GetCollisionMask()
                                 : (engine::collisionCategories::Get("player") | engine::collisionCategories::Get("ground") | engine::collisionCategories::Get("player_bullet") | engine::collisionCategories::Get("player_attack"));
        // 再出現時も通常配置と同じ最大HPまで回復させるため、敵別設定の適用後の値を控える。
        if (const auto& parameters = enemy->GetParameters()) {
            slot.maxHpOverride = parameters->maxHp;
        }
        slot.detectionRangeOverride = 0.1f;

        spawnEnemies_.push_back(std::move(slot));
    }

    // 最初の更新より前に描画されても、チュートリアル用の敵が見えない状態にします。
    SetAllSpawnEnemiesActive(false);

    // 未クリアの開始とエディターでの手順確認に備え、演出の再生器を接続する。
    cinematicPlayer_.Initialize(engine::SceneManager::GetInstance());
    cinematicPlayer_.SetSequence(&cinematicSequence_);
    cinematicPlayer_.SetBeforePlay([this]() {
        // 独自視点の演出では、操作ロックでPlayerを表示し直してから演出側に表示状態を退避させる。
        if (player_ && !cinematicSequence_.presentation.view.empty()) {
            player_->BeginCinematicLock(true);
        }
    });
    loaded_ = true;
    return true;
}

void TutorialDirector::Finalize() {
    // 演出中のカメラ拘束と操作制限を先に戻し、次のシーンへ持ち越さない。
    if (cinematicActive_) {
        EndStepCinematic(true);
    }

    // Playerへの参照が残る場合は、練習用に制限した投擲・吸収を通常の許可状態へ戻す。
    if (player_) {
        player_->SetTutorialCarryActionPermissions(true, true);
    }

    // 表示要求を消した後、シーン内Objectへの参照と課題の経過状態をすべて破棄します。
    CloseStepGuide();
    SetPromptVisible(false);
    promptVideoPlayer_.reset();
    promptVideoCompletionSprite_.reset();
    promptVideoSprite_ = nullptr;
    SetObjectiveMarkerVisible(false);
    promptVideoPaths_.clear();
    currentStep_ = TutorialStep::kNone;
    scene_ = nullptr;
    player_ = nullptr;
    inputManager_ = nullptr;
    exitGate_ = nullptr;
    spawnEnemies_.clear();
    started_ = false;
    loaded_ = false;
    completed_ = false;
    cinematicActive_ = false;
    controlsGuideOpened_ = false;
    lockedTargetName_.clear();
    stepConditionSatisfied_ = false;
    conditionSatisfiedTimer_ = 0.0f;
    morphWasActiveOnStepEntry_ = false;
    carriedEnemyOnStepEntryName_.clear();
    promptLabel_ = {};
    promptIcon_ = {};
    promptAlpha_ = 0.0f;
    promptRequestedVisible_ = false;
    promptGamepadMode_ = false;
    promptBindingSignature_.clear();
    objectiveMarkers_ = {};
    objectiveTargetNames_ = {};
    objectiveOffsetY_ = 0.75f;
    objectiveAlphas_ = {};
    objectiveAnimationTime_ = 0.0f;
    objectiveRequestedVisible_ = false;
    completionCallback_ = {};
    cinematicSequence_.Clear();
}

// Play中の手順、案内表示と演出を進め、条件達成後も最短表示時間と待機時間を満たしてから次へ進みます。
void TutorialDirector::Update(float deltaTime) {
    // 読込前、完了後、またはPlayer不在なら、手順を進めず残った画面表示だけを更新する。
    if (!loaded_ || completed_ || !player_) {
        UpdatePrompt(deltaTime);
        UpdateObjectiveMarker(deltaTime);
        return;
    }

    // 編集停止中は最初のシネマティックを開始せず、自由カメラを維持する。
    if (!started_ && deltaTime <= 0.0f) {
        UpdatePrompt(0.0f);
        UpdateObjectiveMarker(0.0f);
        return;
    }

    // Play開始まで敵を出さず、最初の有効な更新でステップ0へ入ります。
    BeginFlowIfNeeded();

    const Step* step = CurrentStep();
    // 開始できる課題がないフレームには、条件を評価しない。
    if (!step) {
        return;
    }

    // ステップの経過と演出を先に進め、演出の完了を同じフレームの達成判定で参照できるようにする。
    stepTimer_ += (std::max)(0.0f, deltaTime);
    UpdateCinematic(deltaTime);

    // 手順が続いている間も、最後に使用した入力方式へ案内を切り替えます。
    if (!stepGuide_.IsOpen() && inputManager_ &&
        (promptGamepadMode_ != inputManager_->IsGamepadMode() ||
         promptBindingSignature_ != GetInputGlyphBindingSignature())) {
        // 達成後のフェード中も説明を揃え、切替によって消した案内を再表示しません。
        const bool wasVisible = promptRequestedVisible_;
        ApplyStepPrompt(step);
        SetPromptVisible(wasVisible);
    }

    UpdatePrompt(deltaTime);
    UpdateObjectiveMarker(deltaTime);

    // 達成条件と次の行き先は、現在の課題の担当関数で確定する。
    switch (currentStep_) {
    // 開始演出のあとで最初の移動案内へ進む。
    case TutorialStep::kIntro:
        return UpdateIntro(deltaTime);
    // 開始地点からの移動距離を測る。
    case TutorialStep::kMove:
        return UpdateMove(deltaTime);
    // ジャンプ入力のあとで投げ練習の敵を紹介する。
    case TutorialStep::kJump:
        return UpdateJump(deltaTime);
    // 敵紹介の終了後にロックオンを許す。
    case TutorialStep::kRevealThrowEnemy:
        return UpdateThrowEnemyReveal(deltaTime);
    // 投げ練習の相手をロックオンしたか確認する。
    case TutorialStep::kLockOn:
        return UpdateLockOn(deltaTime);
    // 指定の敵を手元まで引き寄せる。
    case TutorialStep::kPullForThrow:
        return UpdatePullForThrow(deltaTime);
    // 運んだ敵を実際に投げたか確認する。
    case TutorialStep::kThrow:
        return UpdateThrow(deltaTime);
    // 投げた敵の撃破を待つ。
    case TutorialStep::kWaitThrowDefeat:
        return UpdateWaitThrowDefeat(deltaTime);
    // 次の練習相手が現れる時間を確保する。
    case TutorialStep::kSpawnAbsorbEnemy:
        return UpdateAbsorbEnemySpawn(deltaTime);
    // 吸収する相手の引き寄せを確認する。
    case TutorialStep::kPullForAbsorb:
        return UpdatePullForAbsorb(deltaTime);
    // 吸収で実際にコピー形態へ入るまで待つ。
    case TutorialStep::kAbsorb:
        return UpdateAbsorb(deltaTime);
    // 操作ガイドを開いた通知を待つ。
    case TutorialStep::kOpenControlsGuide:
        return UpdateOpenControlsGuide(deltaTime);
    // コピー能力の練習相手を紹介する。
    case TutorialStep::kRevealAbilityTargets:
        return UpdateAbilityTargetReveal(deltaTime);
    // コピー能力の練習相手をすべて倒すまで待つ。
    case TutorialStep::kUseAbility:
        return UpdateUseAbility(deltaTime);
    // コピーの解除演出が終わるまで待つ。
    case TutorialStep::kReleaseMorph:
        return UpdateReleaseMorph(deltaTime);
    // 出口の開放演出が終わるまで待つ。
    case TutorialStep::kRevealExit:
        return UpdateExitReveal(deltaTime);
    // 出口への接近を確認して進行を完了する。
    case TutorialStep::kReachExit:
        return UpdateReachExit(deltaTime);
    // 課題が無い番号は上のCurrentStep()で除外する。
    case TutorialStep::kNone:
    case TutorialStep::kComplete:
        break;
    }
}

void TutorialDirector::NotifyControlsGuideOpened() {
    // 操作案内を開く課題の達成は、Sceneから通知された事実で判定する。
    controlsGuideOpened_ = true;
}

void TutorialDirector::NotifyLockOnTarget(const engine::Object3D* target) {
    // 生ポインタの寿命に依存せず、目標名だけを課題判定へ渡す。
    lockedTargetName_ = target ? target->GetName() : std::string{};
}

const TutorialDirector::Step* TutorialDirector::CurrentStep() const {
    const auto index = GetCurrentStepIndex();
    return index >= 0 && index < static_cast<std::int32_t>(kSteps.size())
        ? &kSteps[static_cast<std::size_t>(index)]
        : nullptr;
}

const std::string& TutorialDirector::GetCurrentStepId() const {
    // 開始前・完了後にも参照可能な固定IDを返す。
    static const std::string kNone = "none";
    const Step* step = CurrentStep();
    return step ? step->id : kNone;
}

// 出口へ向かう課題の進行中だけ、解放済みで入場演出のないゲートを方向表示の対象として借用する。
engine::Object3D* TutorialDirector::GetDirectionGuideTarget() const {
    if (!loaded_ || completed_ || cinematicActive_ || stepConditionSatisfied_ ||
        currentStep_ != TutorialStep::kReachExit)
        return nullptr;
    // Editorで削除・差し替えられたゲートへの古いポインターを持ち越さない。
    auto* gate = dynamic_cast<GimmickStageGate*>(FindObjectByName(kExitGateName));
    return gate && gate->IsUnlocked() && !gate->IsEntryPresentationActive() ? gate : nullptr;
}

void TutorialDirector::CaptureReplayState(json& state) const {
    // 対象物はポインタでなく名前を保存し、復元時に現シーンから解決する。
    const auto objectName = [this](const engine::Object3D* object) {
        for (const auto& candidate : scene_->GetObjects())
            if (candidate && candidate.get() == object) return candidate->GetName();
        return std::string{};
    };

    // 出現状態が有効の練習敵だけ、名前を記録する。
    json activeEnemies = json::array();
    for (const auto& slot : spawnEnemies_) if (slot.active) activeEnemies.push_back(slot.objectName);
    // 実行順は連続番号で持ち、保存するときだけ廃止した課題番号を飛ばす。
    const auto index = GetCurrentStepIndex();
    const auto replayIndex = index >= kRemovedLookReplayIndex ? index + 1 : index;
    state = {{"currentStepIndex", replayIndex},
             {"activeSpawnEnemies", std::move(activeEnemies)},
             {"stepTimer", stepTimer_},
             {"conditionSatisfiedTimer", conditionSatisfiedTimer_},
             {"stepStartPosition", {stepStartPosition_.x, stepStartPosition_.y, stepStartPosition_.z}},
             {"started", started_},
             {"completed", completed_},
             {"cinematicActive", cinematicActive_},
             {"cinematicTime", cinematicPlayer_.GetCurrentTime()},
             {"controlsGuideOpened", controlsGuideOpened_},
             {"stepConditionSatisfied", stepConditionSatisfied_},
             {"morphWasActiveOnStepEntry", morphWasActiveOnStepEntry_},
             {"carriedEnemyOnStepEntry", carriedEnemyOnStepEntryName_},
             {"playerCarriedEnemy", player_ ? objectName(player_->GetCarriedEnemy()) : std::string{}},
             {"promptAlpha", promptAlpha_},
             {"promptRequestedVisible", promptRequestedVisible_},
             {"objectiveTargetNames", objectiveTargetNames_},
             {"objectiveOffsetY", objectiveOffsetY_},
             {"objectiveAlphas", objectiveAlphas_},
             {"objectiveAnimationTime", objectiveAnimationTime_},
             {"objectiveRequestedVisible", objectiveRequestedVisible_}};
}

// 手順の状態を復元し、有効な手順と記録が揃う場合だけ編集前後の参照と表示を組み直す。
void TutorialDirector::RestoreReplayState(const json& state) {
    // 復元先の手順設定が未読込か記録がオブジェクトでなければ、現在値を保持する。
    if (!loaded_ || !state.is_object()) {
        return;
    }

    // 独自視点の演出では、借用した表示とカメラを戻してから記録の秒位置を組み直す。
    cinematicPlayer_.Stop(!cinematicSequence_.presentation.view.empty());
    cinematicActive_ = false;

    // Playerがまだ演出で拘束されている場合は、以前の再生の操作ロックも解除する。
    if (player_ && player_->IsCinematicLocked()) {
        player_->EndCinematicLock(true);
    }

    const bool restoredRemovedLookStep = RestoreStepProgress(state);

    // 記録の手順を確定してから案内・運搬相手を戻し、最後に復元した演出で操作を再ロックする。
    const Step* currentStep = CurrentStep();
    RestoreStepPresentation(state, currentStep, restoredRemovedLookStep);
    RestoreStepControl(state, currentStep);
    RestoreStepCinematic(state, currentStep);
}

bool TutorialDirector::RestoreStepProgress(const json& state) {
    // 手順番号を有効範囲へ収め、開始前と完了後も区別したまま経過時間を読み戻します。
    const auto maxStepIndex = static_cast<std::int32_t>(TutorialStep::kComplete);
    const auto replayIndex = std::clamp(state.value("currentStepIndex", -1), -1, maxStepIndex + 1);
    const bool restoredRemovedLookStep = replayIndex == kRemovedLookReplayIndex;
    currentStep_ = static_cast<TutorialStep>(replayIndex > kRemovedLookReplayIndex ? replayIndex - 1 : replayIndex);

    // 旧視点操作の経過や達成はジャンプの判定に持ち込まない。
    stepTimer_ = restoredRemovedLookStep ? 0.0f : (std::max)(0.0f, state.value("stepTimer", 0.0f));
    conditionSatisfiedTimer_ = restoredRemovedLookStep ? 0.0f : (std::max)(0.0f, state.value("conditionSatisfiedTimer", 0.0f));

    // 開始位置を記録した項目がある場合だけ、座標を復元する。
    if (const auto found = state.find("stepStartPosition"); found != state.end()) {
        ReadVector3(*found, stepStartPosition_);
    }

    // 記録された名前を照合し、練習敵スロットの出現フラグを現在の構成へ戻します。
    if (state.contains("activeSpawnEnemies") && state["activeSpawnEnemies"].is_array()) {
        const auto& active = state["activeSpawnEnemies"];
        for (auto& slot : spawnEnemies_)
            slot.active = std::find(active.begin(), active.end(), slot.objectName) != active.end();
    }
    started_ = state.value("started", false);
    completed_ = state.value("completed", false);
    controlsGuideOpened_ = state.value("controlsGuideOpened", false);
    stepConditionSatisfied_ = !restoredRemovedLookStep && state.value("stepConditionSatisfied", false);
    morphWasActiveOnStepEntry_ = state.value("morphWasActiveOnStepEntry", false);
    carriedEnemyOnStepEntryName_ = state.value("carriedEnemyOnStepEntry", std::string{});
    return restoredRemovedLookStep;
}

void TutorialDirector::RestoreStepPresentation(const json& state, const Step* currentStep, bool restoredRemovedLookStep) {
    // 現在の手順から表示の内容を作り、その後で記録時点の透明度や表示要求を戻します。
    BeginStepPrompt(currentStep);
    ApplyStepObjective(currentStep);

    // 旧視点操作の記録だけは、ジャンプ用に作った表示要求を使う。
    promptAlpha_ = restoredRemovedLookStep ? 0.0f : std::clamp(state.value("promptAlpha", 0.0f), 0.0f, 1.0f);
    if (!restoredRemovedLookStep) {
        promptRequestedVisible_ = state.value("promptRequestedVisible", false);
    }
    stepGuide_.SetCompletionShown(stepConditionSatisfied_);
    objectiveOffsetY_ = state.value("objectiveOffsetY", objectiveOffsetY_);
    objectiveAnimationTime_ = (std::max)(0.0f, state.value("objectiveAnimationTime", 0.0f));
    objectiveRequestedVisible_ = state.value("objectiveRequestedVisible", false);

    // 目標名の配列は既存の表示枠の数まで読み、文字列の要素だけを上書きする。
    if (const auto found = state.find("objectiveTargetNames"); found != state.end() && found->is_array()) {
        for (size_t index = 0; index < objectiveTargetNames_.size() && index < found->size(); ++index) {
            if ((*found)[index].is_string()) {
                objectiveTargetNames_[index] = (*found)[index].get<std::string>();
            }
        }
    }

    // 透明度の配列があれば記録できた枠まで読み、0～1に収める。
    if (const auto found = state.find("objectiveAlphas"); found != state.end() && found->is_array()) {
        for (size_t index = 0; index < objectiveAlphas_.size() && index < found->size(); ++index) {
            const auto& alpha = (*found)[index];
            // 壊れた要素では初期化済みの表示を保ち、他の枠の復元を続ける。
            if (alpha.is_number() && std::isfinite(alpha.get<float>())) {
                objectiveAlphas_[index] = (std::clamp)(alpha.get<float>(), 0.0f, 1.0f);
            }
        }
    }
}

void TutorialDirector::RestoreStepControl(const json& state, const Step* currentStep) {
    // 対象を借用できない場合は、運搬や操作許可を変更しない。
    if (!player_) {
        return;
    }

    // Play In Editorを停止した場合は、編集前の操作と運搬状態へ戻す。
    if (!started_) {
        player_->ResetTutorialCarryActionState();
        player_->SetTutorialCarryActionPermissions(true, true);
        return;
    }

    // 開始済みでも有効な手順がないときは、手順専用の操作制限を解除する。
    if (!currentStep) {
        player_->SetTutorialCarryActionPermissions(true, true);
        return;
    }

    player_->SetTutorialCarryActionPermissions(currentStep->allowCarriedThrow, currentStep->allowCarriedAbsorb);
    const std::string carriedEnemyName = state.value("playerCarriedEnemy", std::string{});
    // 運搬参照は現在のシーンで見つかったObjectだけに接続する。
    if (auto* savedCarriedEnemy = FindObjectByName(carriedEnemyName)) {
        player_->SetCarriedEnemy(savedCarriedEnemy);
    // 記録の相手が消えている場合は、以前の運搬だけを解除する。
    } else if (player_->GetCarriedEnemy()) {
        player_->ReleaseCarriedEnemy(true);
    }
}

void TutorialDirector::RestoreStepCinematic(const json& state, const Step* currentStep) {
    // 保存時点で演出を再生中だった手順だけ再構築し、同じ秒位置へ移動して操作を再ロックします。
    const bool shouldRestoreCinematic =
        currentStep && !currentStep->cinematicPath.empty() && state.value("cinematicActive", false);
    cinematicSequence_.Clear();

    // 記録時点で未再生、または素材を読めない場合は、入口で解除した操作とカメラを維持する。
    if (!shouldRestoreCinematic || !cinematicSequence_.Load(currentStep->cinematicPath)) {
        return;
    }

    cinematicPlayer_.SetSequence(&cinematicSequence_);
    cinematicPlayer_.Play(false);
    cinematicPlayer_.SetTime((std::max)(0.0f, state.value("cinematicTime", 0.0f)), false);
    cinematicActive_ = cinematicPlayer_.IsPlaying();

    // 復元した演出が実際に再生中で、Playerがまだ拘束されていなければ操作を止める。
    if (cinematicActive_ && player_ && !player_->IsCinematicLocked()) {
        player_->BeginCinematicLock(true);
    }
}

void TutorialDirector::Restart() {
    // 再挑戦では敵の出現、ゲート、運搬状態を手順開始前へ戻す。
    // 手順を未読込なら再挑戦できないため、現在の状態に触れない。
    if (!loaded_) {
        return;
    }

    // 現在のカメラ演出と操作制限を解除してから、開始前の課題状態と安全設定へ戻します。
    LeaveCurrentStep();
    player_->ResetTutorialCarryActionState();
    player_->SetTutorialSafetyEnabled(true);
    player_->SetTutorialCarryActionPermissions(true, true);
    completed_ = false;
    started_ = false;
    currentStep_ = TutorialStep::kNone;
    stepTimer_ = 0.0f;
    stepStartPosition_ = player_->GetWorldPosition();
    controlsGuideOpened_ = false;
    stepConditionSatisfied_ = false;
    conditionSatisfiedTimer_ = 0.0f;
    morphWasActiveOnStepEntry_ = false;
    carriedEnemyOnStepEntryName_.clear();
    promptAlpha_ = 0.0f;
    objectiveAlphas_ = {};
    objectiveAnimationTime_ = 0.0f;
    // 次の有効な更新で手順を開始できるよう、出口と練習敵はこの時点では無効にしておきます。
    SetGateTransitionEnabled(false);
    SetAllSpawnEnemiesActive(false);
}

bool TutorialDirector::JumpToStep(const std::string& stepId) {
    // 初期化されていないシーンへの操作から、Playerの借用参照を守る。
    if (!loaded_) {
        return false;
    }

    const auto it = std::find_if(kSteps.begin(), kSteps.end(),
                                [&stepId](const Step& step) { return step.id == stepId; });

    // 過去のIDや値の取り違えがあれば、進行と表示を現在のまま保つ。
    if (it == kSteps.end()) {
        return false;
    }

    JumpToStep(static_cast<TutorialStep>(std::distance(kSteps.begin(), it)));
    return true;
}

void TutorialDirector::JumpToStep(TutorialStep step) {
    // 途中再開と練習のやり直しでは、先行手順の敵の出現を再現してから開く。
    if (!loaded_) {
        return;
    }
    LeaveCurrentStep();
    started_ = true;
    completed_ = false;
    RestoreSpawnEnemyStateBeforeStep(static_cast<std::int32_t>(step));
    EnterStep(step);
}

bool TutorialDirector::ReadVector3(const json& value, engine::Vector3& destination) {
    // 3成分未満なら既存値を保持し、壊れた座標で復元しない。
    if (!value.is_array() || value.size() < 3) {
        return false;
    }

    destination = {value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
    return true;
}

void TutorialDirector::BeginFlowIfNeeded() {
    // 最初の更新までは敵を隠し、Play開始時だけ手順0へ入る。
    // 開始済みなら最初の手順を二重に開かない。
    if (started_) {
        return;
    }

    SetAllSpawnEnemiesActive(false);
    started_ = true;
    EnterStep(TutorialStep::kIntro);
}

// 手順開始時の状態を記録し、敵・ゲート・案内・カメラ演出をこの手順の設定へ切り替えます。
void TutorialDirector::EnterStep(TutorialStep stepId) {
    // 最後の課題を終えた場合や操作対象を失った場合は、次の手順に入れない。
    if (stepId == TutorialStep::kComplete || !player_) {
        CompleteFlow();
        return;
    }

    // 達成条件に使う「開始時」の姿勢と運搬対象は、敵の出現を切り替える前に保存する。
    currentStep_ = stepId;
    stepTimer_ = 0.0f;
    conditionSatisfiedTimer_ = 0.0f;
    stepConditionSatisfied_ = false;
    stepStartPosition_ = player_->GetWorldPosition();
    morphWasActiveOnStepEntry_ = player_->IsEnemyMorphed();
    carriedEnemyOnStepEntryName_.clear();
    for (const auto& object : scene_->GetObjects())
        if (object && object.get() == player_->GetCarriedEnemy()) carriedEnemyOnStepEntryName_ = object->GetName();

    const Step& step = kSteps[static_cast<std::size_t>(stepId)];

    // ガイドを開く課題へ入った場合は、手順前の開閉通知を達成に数えない。
    if (stepId == TutorialStep::kOpenControlsGuide) {
        controlsGuideOpened_ = false;
    }

    // 課題に合わせて投げと吸収の許可を切り替え、必要なら失敗後の復帰地点も変更します。
    player_->SetTutorialCarryActionPermissions(step.allowCarriedThrow, step.allowCarriedAbsorb);

    // 新しい復活座標が指定された場合だけ、今後の落下復帰地点を上書きする。
    if (step.checkpointPosition) {
        player_->SetRespawnPosition(*step.checkpointPosition);
    }

    UpdateGateStateForStep();
    ApplyStepEnemyChanges(step, true);

    // 案内文と目標を更新し、演出が指定された手順だけカメラ再生を開始します。
    BeginStepPrompt(&step);
    ApplyStepObjective(&step);

    if (!step.cinematicPath.empty()) {
        BeginStepCinematic(step);
    }

    engine::DebugConsole::GetInstance()->AddLog("[Tutorial] Step: " + step.id);
}

void TutorialDirector::LeaveCurrentStep() {
    // ステップ固有のシネマティックと案内表示を次へ持ち越さない。
    // 演出が再生中なら強制終了してカメラと操作権を戻す。
    if (cinematicActive_) {
        EndStepCinematic(true);
    }

    CloseStepGuide();
    SetPromptVisible(false);
    ApplyStepObjective(nullptr);
}

void TutorialDirector::CompleteStepThenEnter(bool conditionMet, TutorialStep next, float deltaTime) {
    // まだ条件を満たしていないフレームでは、案内を表示したまま待つ。
    if (!stepConditionSatisfied_ && !conditionMet) {
        return;
    }

    const Step& step = *CurrentStep();
    const bool showVideoCompletion = promptRequestedVisible_ &&
        (stepGuide_.IsOpen() ? stepGuide_.HasCompletionLayer()
                             : (promptVideoSprite_ && FindPromptVideoPath()));
    const bool completedThisFrame = !stepConditionSatisfied_;

    // 達成を一度だけ記録し、動画付きの課題は静止した動画にチェックを重ねる。
    if (completedThisFrame) {
        stepConditionSatisfied_ = true;
        conditionSatisfiedTimer_ = 0.0f;
        stepGuide_.ShowCompletion();

        // 動画のない案内は、条件を満たした時点で閉じて通常の待機時間だけ数える。
        if (!showVideoCompletion) {
            SetPromptVisible(false);
        }
    }

    // チェック付きの課題は、最初に表示した次のフレームから待機時間を数える。
    if (!showVideoCompletion || !completedThisFrame) {
        conditionSatisfiedTimer_ += (std::max)(0.0f, deltaTime);
    }
    const float holdSeconds = showVideoCompletion
        ? (std::max)(step.completionDelay, kPromptVideoCompletionSeconds)
        : step.completionDelay;

    // 課題の最低表示時間と達成後の待機時間を両方経過してから、次の手順を開く。
    if (stepTimer_ < step.minimumDisplayTime || conditionSatisfiedTimer_ < holdSeconds) {
        return;
    }

    // 開放予告から出口案内に移る際、案内の矢印が使えるよう開放済みの見た目にする。
    if (currentStep_ == TutorialStep::kRevealExit) {
        SetGateTransitionEnabled(true);
    }
    LeaveCurrentStep();
    EnterStep(next);
}

void TutorialDirector::SkipIntroCinematic() {
    // 確認が届く前に演出が終わった場合は、現在の課題をそのまま続ける。
    if (!IsIntroCinematicPlaying()) {
        return;
    }

    // 見せ場用の表示とカメラを復元してから、完走時と同じ達成処理に渡す。
    EndStepCinematic(true);
    UpdateIntro(0.0f);
}

void TutorialDirector::UpdateIntro(float deltaTime) {
    // 演出の完走・スキップが済んだら移動案内へ。
    CompleteStepThenEnter(!cinematicActive_, TutorialStep::kMove, deltaTime);
}

void TutorialDirector::UpdateMove(float deltaTime) {
    // ジャンプの高さを含めず、課題開始地点から8ワールド単位の水平移動を確認する。
    const bool moved = stepConditionSatisfied_ ||
        HorizontalDistance(player_->GetWorldPosition(), stepStartPosition_) >= 8.0f;
    CompleteStepThenEnter(moved, TutorialStep::kJump, deltaTime);
}

bool TutorialDirector::IsNearJumpLanding() const {
    // 足場の位置はシーンで調整できる。代替レイアウトに足場がなければ、案内を待たせない。
    const auto* landing = FindObjectByName(kJumpLandingName);
    return !landing || HorizontalDistance(player_->GetWorldPosition(), landing->GetWorldPosition()) <= kJumpHintDistance;
}

void TutorialDirector::UpdateJump(float deltaTime) {
    const bool jumped = inputManager_->IsActionTriggered("Jump");

    // 足場が見える距離で案内を出す。先にジャンプした場合も操作を受け付け、手順を待たせない。
    if (!promptRequestedVisible_ && !stepConditionSatisfied_ && (jumped || IsNearJumpLanding())) {
        SetPromptVisible(true);
    }

    // ジャンプの達成条件は入力のままとし、次に練習相手を紹介する。
    CompleteStepThenEnter(jumped, TutorialStep::kRevealThrowEnemy, deltaTime);
}

void TutorialDirector::UpdateThrowEnemyReveal(float deltaTime) {
    // 練習相手の出現から短い間を置き、ロックオンの案内へ進む。
    CompleteStepThenEnter(!cinematicActive_, TutorialStep::kLockOn, deltaTime);
}

void TutorialDirector::UpdateLockOn(float deltaTime) {
    // 練習相手がいなくなったら、同じ相手を戻してロックオンをやり直す。
    if (RecoverPracticeStep(deltaTime, TutorialStep::kLockOn)) {
        return;
    }
    CompleteStepThenEnter(lockedTargetName_ == kThrowEnemy.front(), TutorialStep::kPullForThrow, deltaTime);
}

void TutorialDirector::UpdatePullForThrow(float deltaTime) {
    UpdatePullPractice(kThrowEnemy.front(), TutorialStep::kThrow, deltaTime);
}

void TutorialDirector::UpdateThrow(float deltaTime) {
    // 投げる前に相手を失った場合は、引き寄せに戻してやり直す。
    if (RecoverPracticeStep(deltaTime, TutorialStep::kPullForThrow)) {
        return;
    }

    // 達成済みなら、新たに敵を探さず終了待ちだけを更新する。
    if (stepConditionSatisfied_) {
        CompleteStepThenEnter(true, TutorialStep::kWaitThrowDefeat, deltaTime);
        return;
    }

    // はじめに運んでいた相手が手元を離れ、投擲中の実体になったことを確認する。
    const std::string& name = carriedEnemyOnStepEntryName_.empty() ? kThrowEnemy.front() : carriedEnemyOnStepEntryName_;
    CompleteStepThenEnter(DidThrowPracticeEnemy(dynamic_cast<BaseEnemy*>(FindObjectByName(name))),
                          TutorialStep::kWaitThrowDefeat, deltaTime);
}

// 通常の撃破で吸収練習へ進み、相手が生きたまま海へ落ちた場合だけ引き寄せからやり直す。
void TutorialDirector::UpdateWaitThrowDefeat(float deltaTime) {
    const bool defeated = stepConditionSatisfied_ || AreTargetEnemiesDefeated(kThrowEnemy);

    // 撃破済みの相手を復活させたり、エディターの停止中に手順を巻き戻したりしない。
    if (!defeated && deltaTime > 0.0f) {
        const auto* enemy = dynamic_cast<const BaseEnemy*>(FindObjectByName(kThrowEnemy.front()));
        // 着地する余地がある間は待ち、落下限界を越えたときにだけ練習を再開する。
        if (HasPracticeEnemyFallen(enemy)) {
            // 運搬と照準を片付け、プレイヤーを投げ練習に入ったときの復帰地点へ戻す。
            player_->ResetTutorialCarryActionState();
            lockedTargetName_.clear();
            ReturnPlayerToPracticeCheckpoint(*player_);

            // 敵の位置・HP・投擲状態の復元は既存の手順切り替えに任せる。
            JumpToStep(TutorialStep::kPullForThrow);
            return;
        }
    }

    // 通常の撃破後は従来の待ち時間を経て吸収練習へ進む。
    CompleteStepThenEnter(defeated, TutorialStep::kSpawnAbsorbEnemy, deltaTime);
}

void TutorialDirector::UpdateAbsorbEnemySpawn(float deltaTime) {
    // 吸収相手の出現を見せるため、手順開始から0.9秒間は引き寄せ案内を待つ。
    CompleteStepThenEnter(stepTimer_ >= 0.9f, TutorialStep::kPullForAbsorb, deltaTime);
}

void TutorialDirector::UpdatePullForAbsorb(float deltaTime) {
    UpdatePullPractice(kAbsorbEnemy, TutorialStep::kAbsorb, deltaTime);
}

void TutorialDirector::UpdatePullPractice(std::string_view target, TutorialStep next, float deltaTime) {
    // 練習相手を失ったり操作を取り違えたりしたら、同じ引き寄せ課題を開始し直す。
    if (RecoverPracticeStep(deltaTime, currentStep_)) {
        return;
    }

    // 他の敵を運んでいる場合は、指定の相手を引き寄せるまで次に進めない。
    const auto* carried = player_->GetCarriedEnemy();
    CompleteStepThenEnter(stepConditionSatisfied_ || (carried && carried == FindObjectByName(target)), next, deltaTime);
}

void TutorialDirector::UpdateAbsorb(float deltaTime) {
    // 吸収前に相手がいなくなったら、引き寄せに戻す。
    if (RecoverPracticeStep(deltaTime, TutorialStep::kPullForAbsorb)) {
        return;
    }
    // 入力だけでは進めず、コピー形態に変わったのを確認して操作ガイドへ。
    CompleteStepThenEnter(player_->IsEnemyMorphed(), TutorialStep::kOpenControlsGuide, deltaTime);
}

void TutorialDirector::UpdateOpenControlsGuide(float deltaTime) {
    // ガイドを閉じてシーン更新に戻ったら、開いた通知を使って達成を表示する。
    CompleteStepThenEnter(controlsGuideOpened_, TutorialStep::kRevealAbilityTargets, deltaTime);
}

void TutorialDirector::UpdateAbilityTargetReveal(float deltaTime) {
    // 登場演出が解け、練習用の敵が行動できるようになってから能力案内へ。
    CompleteStepThenEnter(!cinematicActive_, TutorialStep::kUseAbility, deltaTime);
}

// ３体の撃破を待つ間に落下した生存中の相手を補充し、済んだ撃破を保持する。
void TutorialDirector::UpdateUseAbility(float deltaTime) {
    const bool defeated = stepConditionSatisfied_ || AreTargetEnemiesDefeated(kAbilityEnemies);

    // 練習中だけ、落下限界を越えた相手を配置した場所へ戻す。
    if (!defeated && deltaTime > 0.0f) {
        for (const auto& name : kAbilityEnemies) {
            const auto* enemy = dynamic_cast<const BaseEnemy*>(FindObjectByName(name));
            // ３体をまとめて再配置すると撃破済みの記録も戻るため、落下した生存中の１体だけ戻す。
            if (HasPracticeEnemyFallen(enemy)) {
                SetSpawnEnemyActive(name, true);
            }
        }
    }

    // ３体すべてを倒したら、従来どおり解除の案内へ進む。
    CompleteStepThenEnter(defeated, TutorialStep::kReleaseMorph, deltaTime);
}

void TutorialDirector::UpdateReleaseMorph(float deltaTime) {
    // 解除演出も終えて通常形態に戻ったら、出口の開放演出を見せる。
    const bool released = !player_->IsEnemyMorphed() && !player_->IsEnemyMorphReleasing();
    CompleteStepThenEnter(released, TutorialStep::kRevealExit, deltaTime);
}

void TutorialDirector::UpdateExitReveal(float deltaTime) {
    // 開放演出を見終えたら、実際の出口まで歩く案内へ。
    CompleteStepThenEnter(!cinematicActive_, TutorialStep::kReachExit, deltaTime);
}

void TutorialDirector::UpdateReachExit(float deltaTime) {
    // 達成後は出口から離れても成功を取り消さず、チェックの表示を終えてから保存する。
    if (stepConditionSatisfied_) {
        CompleteStepThenEnter(true, TutorialStep::kComplete, deltaTime);
        return;
    }

    // 配置変更に追従してゲートの世界座標を使う。実体がない場合は元の配置座標で判定する。
    const auto* gate = FindObjectByName(kExitGateName);
    const auto target = gate ? gate->GetWorldPosition() : engine::Vector3{44.0f, -0.54f, 15.0f};
    const bool reached = HorizontalDistance(player_->GetWorldPosition(), target) <= 4.0f;
    CompleteStepThenEnter(reached, TutorialStep::kComplete, deltaTime);
}

bool TutorialDirector::AreTargetEnemiesDefeated(std::span<const std::string> objectNames) const {
    // 出現済みの対象について、HP切れ・吸収・消去を倒し方によらず達成へ数える。
    for (const std::string& objectName : objectNames) {
        const auto slot = std::find_if(spawnEnemies_.begin(), spawnEnemies_.end(),
                                      [&](const SpawnEnemySlot& value) { return value.objectName == objectName; });
        // まだ出現していない対象を、名前がないだけで撃破済みにしない。
        if (slot == spawnEnemies_.end() || !slot->active) {
            return false;
        }

        const auto* object = FindObjectByName(objectName);
        // すでに出現済みと分かっている対象がシーンから消えていれば、残りの対象を確認する。
        if (!object) {
            continue;
        }

        const auto* enemy = dynamic_cast<const BaseEnemy*>(object);
        // 同名の対象が敵型でないか、生存した実体なら全体の達成を待つ。
        if (!enemy || (!enemy->IsDead() && !enemy->IsReplayRemoved() &&
                       (!enemy->GetParameters() || enemy->GetParameters()->hp > 0.0f))) {
            return false;
        }
    }
    return true;
}

bool TutorialDirector::DidThrowPracticeEnemy(const BaseEnemy* enemy) const {
    return enemy && enemy->IsThrownPhysics() && !player_->GetCarriedEnemy() && !player_->IsEnemyMorphed();
}

bool TutorialDirector::RecoverPracticeStep(float deltaTime, TutorialStep retryStep) {
    const Step& step = *CurrentStep();
    const std::string& targetName = step.objectiveTargets.front();
    const bool absorbed = player_->IsEnemyMorphed();

    // 達成する前の課題だけ、対象を消失した場合の復帰を判定する。
    // コピー成立済みの吸収は、対象が消えていてもそのまま達成として扱う。
    if (deltaTime > 0.0f && !stepConditionSatisfied_ && !cinematicActive_ &&
        !(currentStep_ == TutorialStep::kAbsorb && absorbed)) {
        const auto* enemy = dynamic_cast<BaseEnemy*>(FindObjectByName(targetName));
        const bool lost = !enemy || enemy->IsReplayRemoved() || enemy->IsDead() ||
            (enemy->GetParameters() && enemy->GetParameters()->hp <= 0.0f);
        const bool throwingStep = currentStep_ == TutorialStep::kThrow;
        const bool thrown = throwingStep && DidThrowPracticeEnemy(enemy);
        const bool lostCarry = throwingStep && player_->GetCarriedEnemy() != enemy;
        const bool fallen = HasPracticeEnemyFallen(enemy);

        // 通常の投擲は達成判定へ渡し、落下して回収できない場合は投擲中でもやり直す。
        if (fallen || (!thrown && (lost || lostCarry))) {
            player_->ResetTutorialCarryActionState();
            lockedTargetName_.clear();

            // 島の端から練習位置まで戻れるよう、落下時だけプレイヤーも復帰地点へ戻す。
            if (fallen) {
                ReturnPlayerToPracticeCheckpoint(*player_);
            }

            JumpToStep(retryStep);
            return true;
        }
    }

    const bool absorbedDuringThrowPractice = !step.allowCarriedAbsorb && absorbed;
    bool thrownDuringAbsorbPractice = false;

    // 投げ禁止の吸収練習でだけ、はじめにいた相手の投擲状態を照合する。
    if (!step.allowCarriedThrow) {
        const auto& name = carriedEnemyOnStepEntryName_.empty() ? targetName : carriedEnemyOnStepEntryName_;
        const auto* enemy = dynamic_cast<BaseEnemy*>(FindObjectByName(name));
        thrownDuringAbsorbPractice = DidThrowPracticeEnemy(enemy);
    }

    // 許可されていない操作が成立した時だけ、運搬とコピーを片付けてやり直す。
    if (!absorbedDuringThrowPractice && !thrownDuringAbsorbPractice) {
        return false;
    }
    player_->ResetTutorialCarryActionState();
    engine::DebugConsole::GetInstance()->AddLog("[Tutorial] 異なる操作を検出したため工程を再試行します: " + step.id);
    JumpToStep(retryStep);
    return true;
}


void TutorialDirector::CompleteFlow() {
    // 完了通知と出口解放を一度だけ行い、操作制限を解除する。
    if (completed_) {
        return;
    }

    completed_ = true;
    currentStep_ = TutorialStep::kComplete;

    // Playerがいて練習用の許可状態を持つ場合は、投げと吸収を通常どおり許可する。
    if (player_) {
        player_->SetTutorialCarryActionPermissions(true, true);
    }

    SetPromptVisible(false);
    SetGateTransitionEnabled(true);

    // シーンが完了コールバックを登録している場合に、ゲート解放後の完了を知らせる。
    if (completionCallback_) {
        completionCallback_();
    }

    engine::DebugConsole::GetInstance()->AddLog("[Tutorial] Flow completed.");
}

void TutorialDirector::BeginStepCinematic(const Step& step) {
    // 手順ごとの演出を読み、再生中はプレイヤーの操作を拘束する。
    cinematicSequence_.Clear();

    // 指定された演出素材を読めなければ、操作を拘束せず戻る。
    if (!cinematicSequence_.Load(step.cinematicPath)) {
        engine::DebugConsole::GetInstance()->AddLog("[Tutorial] Cinematicの読み込みに失敗しました: " + step.cinematicPath);
        cinematicActive_ = false;
        return;
    }

    cinematicPlayer_.SetSequence(&cinematicSequence_);
    cinematicPlayer_.Play(false);
    cinematicActive_ = cinematicPlayer_.IsPlaying();

    // 再生前にロックを掛けていない従来の演出は、開始成功後にコピーを保持したまま操作を止める。
    if (cinematicActive_ && player_ && !player_->IsCinematicLocked()) {
        player_->BeginCinematicLock(true);
    }

    SetPromptVisible(false);
}

void TutorialDirector::EndStepCinematic(bool skipped) {
    // 独自視点を使う演出は、完走・スキップの両方で借用した表示と通常カメラを戻す。
    // 従来のカメラトラックだけの演出では終端姿勢を引き継ぐ。
    cinematicPlayer_.Stop(!cinematicSequence_.presentation.view.empty());
    cinematicActive_ = false;

    // 演出で操作を拘束したPlayerが残っていれば解除する。
    if (player_ && player_->IsCinematicLocked()) {
        player_->EndCinematicLock(true);
    }

    // 登場演出中だけ休眠していた練習敵を、通常の操作に戻る前に起こす。
    if (const auto* step = CurrentStep(); step && step->spawnEnemiesDormant) {
        SetStepSpawnEnemiesDormant(*step, false);
    }

    // 入力スキップや強制終了として呼ばれた場合だけログを残す。
    if (skipped) {
        engine::DebugConsole::GetInstance()->AddLog("[Tutorial] Cinematic skipped.");
    }
}

void TutorialDirector::UpdateCinematic(float deltaTime) {
    // 開始直後の決定入力で飛ばさないよう、短い猶予の後だけスキップを受け付ける。
    // 演出を実行していないときは、再生器もスキップ入力も更新しない。
    if (!cinematicActive_) {
        return;
    }

    cinematicPlayer_.Update((std::max)(0.0f, deltaTime));
    const bool canSkip = stepTimer_ >= 0.18f;

    // 手順開始から0.18秒以上たちJumpが押された場合に、通常の終了処理でスキップする。
    if (canSkip && inputManager_ && inputManager_->IsActionTriggered("Jump")) {
        EndStepCinematic(true);
        return;
    }

    // 入力によるスキップと自然終了のどちらでも、共通の終了処理でカメラと操作を戻します。
    if (!cinematicPlayer_.IsPlaying()) {
        EndStepCinematic(false);
    }
}

void TutorialDirector::UpdateGateStateForStep() {
    // ゲートを借用できない手順では、入場許可も見た目も更新しない。
    if (!exitGate_) {
        return;
    }

    // 最後の案内では扉の開いた見た目を保ち、チェック表示と進行保存が済むまで入場演出を止める。
    if (currentStep_ == TutorialStep::kReachExit) {
        exitGate_->SetTransitionEnabled(false);
    }

    // 照明や開放率を切り替えるのは、開放を予告するシネマティックに入るときだけ。
    if (currentStep_ != TutorialStep::kRevealExit) {
        return;
    }

    exitGate_->SetTransitionEnabled(false);
    exitGate_->SetGateState(false, false, false, true);
    exitGate_->SetGateActivation(0.72f);
}

void TutorialDirector::SetGateTransitionEnabled(bool enabled, bool playUnlockReaction) {
    // 遷移可否と門の見た目を同時に更新する。通常進行での解放では発光も起動する。
    // 出口ゲートを借用できない場合は表示や遷移の状態を変更しない。
    if (!exitGate_) {
        return;
    }

    exitGate_->SetTransitionEnabled(enabled);
    exitGate_->SetGateState(false, enabled, false, false);
    exitGate_->SetGateActivation(enabled ? 1.0f : 0.0f);

    // 今回の進行で解放したときだけ発光させ、保存済み状態の復元では出さない。
    if (enabled && playUnlockReaction) {
        exitGate_->TriggerEntryReaction();
    }
}

// 課題用の敵を初期位置と物理状態へ戻してから表示を切り替え、運搬中なら先に手放します。
void TutorialDirector::SetSpawnEnemyActive(const std::string& objectName, bool active) {
    const auto it = std::find_if(spawnEnemies_.begin(), spawnEnemies_.end(),
                                 [&objectName](const SpawnEnemySlot& slot) { return slot.objectName == objectName; });
    // 指定名が練習敵の登録に含まれない場合は、通常配置の敵を変更しない。
    if (it == spawnEnemies_.end()) {
        return;
    }

    SpawnEnemySlot& slot = *it;
    auto* enemy = dynamic_cast<BaseEnemy*>(FindObjectByName(objectName));
    if (!enemy && active) {
        // 通常の撃破処理で実体が削除されても、配置時の定義から同じ練習対象を作り直す。
        auto created = EnemyFactory::GetInstance()->CreateEnemy(slot.initialDefinition.value("enemyType", "Slime"), scene_->GetObject3DCommon());
        // ファクトリーが敵を作れたら保存済みの定義を戻し、現シーンに所有権を渡す。
        if (created) {
            created->ImportFromJson(slot.initialDefinition);
            created->SetName(slot.objectName);
            enemy = dynamic_cast<BaseEnemy*>(scene_->AddObjectImmediate(std::move(created)));
        }
    }
    // 出現フラグを先に記録する。実体がなく更新できない場合は終了し、Playerが同じ敵を保持中なら先に手放す。
    slot.active = active;
    if (!enemy) return;
    if (player_ && player_->GetCarriedEnemy() == enemy) player_->ReleaseCarriedEnemy(true);
    if (active) {
        // 消滅演出・潰れ・投擲速度も戻し、再出現直後に再び消える状態を持ち越さない。
        enemy->ImportFromJson(slot.initialDefinition);
        auto state = enemy->CaptureReplayState();
        state.custom = slot.initialCustomState;
        state.dead = false;
        state.replayRemoved = false;
        enemy->RestoreReplayState(state);
        enemy->SetTarget(player_);
    }
    enemy->SetDead(false);
    enemy->SetCarried(false);
    enemy->SetTranslate(slot.initialPosition);
    enemy->SetVelocity({0.0f, 0.0f, 0.0f});
    // 出現先にパラメーターがある場合だけ練習用の値を重ねる。HPは正の指定、索敵距離は0以上を使う。
    if (active && enemy->GetParameters()) {
        if (slot.maxHpOverride > 0.0f) enemy->SetParameter(&engine::EntityParameter::hp, enemy->SetParameter(&engine::EntityParameter::maxHp, slot.maxHpOverride));
        if (slot.detectionRangeOverride >= 0.0f) {
            enemy->SetParameter(&engine::EntityParameter::detectionRange, slot.detectionRangeOverride);
            enemy->SetDetectionRange(slot.detectionRangeOverride);
        }
    }
    // 出現状態と休眠・表示・衝突を揃え、非表示の練習敵が接触を起こさないようにします。
    enemy->SetDormant(!active);
    enemy->SetIsVisible(active);
    enemy->SetCollisionAttribute(active ? slot.collisionAttribute : 0);
    enemy->SetCollisionMask(active ? slot.collisionMask : 0);
    enemy->UpdateWorldMatrix(true);
    // 有効化した場合だけ衝突管理へ登録し、表示と判定を再開する。
    if (active) {
        engine::CollisionManager::GetInstance()->AddObject(enemy);
        engine::DebugConsole::GetInstance()->AddLog("[Tutorial] Enemy spawned: " + slot.objectName);
    }
}

void TutorialDirector::SetSpawnEnemyDormant(const std::string& objectName, bool dormant) {
    // 登場演出中のみ敵AIを止め、位置や表示状態は変えない。
    const auto it = std::find_if(spawnEnemies_.begin(), spawnEnemies_.end(),
                                 [&objectName](const SpawnEnemySlot& slot) { return slot.objectName == objectName; });
    // 登録外の名前に休眠設定を適用しない。
    if (it == spawnEnemies_.end()) {
        return;
    }

    BaseEnemy* enemy = dynamic_cast<BaseEnemy*>(FindObjectByName(objectName));

    // 同名の敵型オブジェクトを取得できた場合だけ、AIの休眠を切り替える。
    if (enemy) {
        enemy->SetDormant(dormant);
    }
}

void TutorialDirector::SetStepSpawnEnemiesDormant(const Step& step, bool dormant) {
    // 登場演出で出した対象だけに休眠状態を適用する。
    for (const std::string& objectName : step.spawnEnemyObjects) {
        SetSpawnEnemyDormant(objectName, dormant);
    }
}

void TutorialDirector::SetAllSpawnEnemiesActive(bool active) {
    // 最初のPlay前やリスタート時に、管理対象の敵を一括で隠す。
    for (const SpawnEnemySlot& slot : spawnEnemies_) {
        SetSpawnEnemyActive(slot.objectName, active);
    }
}

void TutorialDirector::ApplyStepEnemyChanges(const Step& step, bool playReveal) {
    // 同じ場所を使う次の練習敵と重ならないよう、退場を先に適用する。
    for (const std::string& objectName : step.despawnEnemyObjects) {
        SetSpawnEnemyActive(objectName, false);
    }
    for (const std::string& objectName : step.spawnEnemyObjects) {
        SetSpawnEnemyActive(objectName, true);
    }

    // 途中再開で通過済みの手順を再現する場合は、登場演出の休眠を残さない。
    if (step.spawnEnemiesDormant) {
        SetStepSpawnEnemiesDormant(step, playReveal);
    }
}

void TutorialDirector::RestoreSpawnEnemyStateBeforeStep(std::int32_t stepIndex) {
    // 指定手順の直前までを再適用し、エディターから途中開始した場合も敵を同じ状態に揃える。
    SetAllSpawnEnemiesActive(false);
    for (std::int32_t index = 0; index < stepIndex; ++index) {
        ApplyStepEnemyChanges(kSteps[static_cast<std::size_t>(index)], false);
    }
}

engine::Object3D* TutorialDirector::FindObjectByName(std::string_view name) const {
    // シーンと検索名が揃う場合に、実在する最初の同名Objectを借用して返す。
    if (!scene_ || name.empty()) {
        return nullptr;
    }

    for (const auto& object : scene_->GetObjects()) {
        if (object && object->GetName() == name) {
            return object.get();
        }
    }

    return nullptr;
}

void TutorialDirector::BindPromptSprites() {
    // Sceneが所有するSpriteの初期位置・色・大きさを退避して、手順ごとに再利用する。
    // シーンがなければ、配置された表示部品を探せないので終了する。
    if (!scene_) {
        return;
    }

    auto bind = [this](const std::string& name) {
        PromptVisual visual;
        visual.sprite = scene_->GetSpriteByName(name);

        // 指定の画像が配置されていれば、基準値を控えてから手順開始まで隠す。
        if (visual.sprite) {
            visual.basePosition = visual.sprite->GetPosition();
            visual.layoutSize = visual.sprite->GetSize();
            visual.baseSize = visual.layoutSize;
            visual.baseColor = visual.sprite->GetColor();
            visual.sprite->SetVisible(false);
        }

        return visual;
    };

    promptLabel_ = bind("tutorial_prompt_label");
    promptVideoSprite_ = bind("tutorial_prompt_video").sprite;

    // チェックの配置は描画時に動画枠から求める。動画枠とSpriteの描画環境がある場合だけ画像を準備する。
    auto* spriteCommon = scene_->GetSpriteCommon();
    if (promptVideoSprite_ && spriteCommon) {
        const auto handle = engine::Sprite::LoadTexture(kPromptVideoCompletionTexture);

        // 画像を読めなかった場合は、代替画像が動画を覆わないようチェックを作らない。
        if (handle != 0) {
            promptVideoCompletionSprite_ = std::make_unique<engine::Sprite>();
            promptVideoCompletionSprite_->Initialize(spriteCommon, handle);
            promptVideoCompletionSprite_->SetAnchorPoint({0.5f, 0.5f});
        }
    }

    promptIcon_ = bind("tutorial_prompt_icon_0");

    objectiveMarkers_[0] = bind("tutorial_objective_marker");

    for (size_t index = 1; index < objectiveMarkers_.size(); ++index) {
        objectiveMarkers_[index] = bind("tutorial_objective_marker_" + std::to_string(index));
    }
}

void TutorialDirector::BeginStepPrompt(const Step* step) {
    // 同じ手順を記録から繰り返し復元する場合は、編集中のレイアウトを毎フレーム読み直さない。
    if (guideStep_ != currentStep_) {
        CloseStepGuide();
        guideStep_ = currentStep_;

        // 独立レイアウトがある手順だけ、JSONの配置を使って従来の案内を差し替える。
        if (step && step->guideLayout) {
            const bool gamepadMode = inputManager_ && inputManager_->IsGamepadMode();
            guideDrawAllowed_ = stepGuide_.Show(scene_->GetSpriteCommon(), step->guideLayout, gamepadMode);
        }
    }

    // 読込に失敗した手順と、従来方式の手順では既存の案内を使う。
    if (!stepGuide_.IsOpen()) {
        ApplyStepPrompt(step);
        // ジャンプの案内を出す最初のタイミングは足場で決める。入力機器の切り替えでは判定し直さない。
        if (currentStep_ == TutorialStep::kJump && !IsNearJumpLanding()) {
            SetPromptVisible(false);
        }
        return;
    }

    // 前の手順の動画とSpriteを残さず、独立レイアウトだけを表示する。
    ClosePromptVideo();
    for (auto* visual : {&promptLabel_, &promptIcon_}) {
        // 元のレイアウトで省略されている画像の参照には触れない。
        if (visual->sprite) {
            visual->sprite->SetVisible(false);
        }
    }
    SetPromptVisible(true);
}

void TutorialDirector::CloseStepGuide() {
    stepGuide_.Close();
    guideStep_ = TutorialStep::kNone;
    guideDrawAllowed_ = false;
}

void TutorialDirector::ApplyStepPrompt(const Step* step) {
    // キーの割り当てや入力機器が変わったときだけ、案内画像を選び直す。
    promptGamepadMode_ = inputManager_ && inputManager_->IsGamepadMode();
    promptBindingSignature_ = GetInputGlyphBindingSignature();
    promptLabel_.requestedVisible = false;
    promptIcon_.requestedVisible = false;

    // 開始前や完了後のリプレイ状態では、課題固有の案内を出さない。
    if (!step) {
        SetPromptVisible(false);
        return;
    }

    // キー割り当てに合う画像を優先し、変換先がない画像は課題のパッド画像に差し替える。
    InputGlyphSpec glyph = step->promptIcon == "ui/input/combo/combo_wasd.png"
        ? InputGlyphSpec{step->promptIcon}
        : ResolveInputGlyph(step->promptIcon, promptGamepadMode_);
    // WASDのまとまりなど、入力対応表で変換できない場合だけ個別指定を使う。
    if (promptGamepadMode_ && glyph.path == step->promptIcon && !step->promptIconGamepad.empty()) {
        glyph = {step->promptIconGamepad};
    }

    // 動作名は入力機器で共用し、変わるボタンだけ差し替える。
    const auto& labelPath = step->promptLabel;
    const bool usesGlyph = !glyph.path.empty();
    const bool hasLabel = !labelPath.empty() && promptLabel_.sprite;
    const bool hasIcon = usesGlyph && promptIcon_.sprite;
    SetPromptVisible(usesGlyph || !labelPath.empty());

    // 短い操作名を、エディターで設定した表示枠に縦横比を保って収める。
    if (hasLabel) {
        promptLabel_.requestedVisible = true;
        SetFullTextureRect(promptLabel_.sprite, labelPath, promptLabel_.layoutSize);
        promptLabel_.baseSize = promptLabel_.sprite->GetSize();
    }

    // 能力を使う課題など、アイコンを持たない手順では以前の画像をすぐに外す。
    // 表示先と画像が揃うときだけ、使用するテクスチャ範囲を更新する。
    if (!hasIcon) {
        return;
    }
    promptIcon_.requestedVisible = true;
    SetFullTextureRect(promptIcon_.sprite, glyph.path, promptIcon_.layoutSize);

    // コントローラーのアトラスから一部を使う場合も、表示枠内に切り出しの比率を保つ。
    if (glyph.useCrop) {
        promptIcon_.sprite->SetTextureRect({glyph.cropX, glyph.cropY}, {glyph.width, glyph.height});
        const auto size = promptIcon_.layoutSize;
        const float fit = (std::min)(size.x / glyph.width, size.y / glyph.height);
        promptIcon_.sprite->SetSize({glyph.width * fit, glyph.height * fit});
    }
    promptIcon_.baseSize = promptIcon_.sprite->GetSize();
}

void TutorialDirector::UpdatePrompt(float deltaTime) {
    // 指数応答で表示と非表示を補間し、フレーム時間が変わっても速度を揃える。
    const float targetAlpha = promptRequestedVisible_ ? 1.0f : 0.0f;
    // 応答係数に経過秒を掛け、そのフレームで残りの透明度差を何割詰めるか求める。
    const float response = 1.0f - std::exp(-kPromptFadeResponse * (std::max)(0.0f, deltaTime));
    promptAlpha_ += (targetAlpha - promptAlpha_) * response;

    // 目標との透明度差が0.002未満なら、その値にそろえて補間を終える。
    if (std::abs(targetAlpha - promptAlpha_) < 0.002f) {
        promptAlpha_ = targetAlpha;
    }

    // 次の旧式案内への切り替えに備えて透明度は更新したが、独立レイアウトの座標には触れない。
    if (stepGuide_.IsOpen()) {
        return;
    }

    // 動画と説明の間隔を保つため、保存された位置を使い、表示の切り替えは透明度だけで行う。
    const bool visible = promptAlpha_ > 0.002f;
    auto updateVisual = [this, visible](PromptVisual& visual) {
        // 配置されなかった案内部品はフェードや位置の更新を省く。
        if (!visual.sprite) {
            return;
        }

        visual.sprite->SetVisible(visible && visual.requestedVisible);
        engine::Vector4 color = visual.baseColor;
        color.w *= promptAlpha_;
        visual.sprite->SetColor(color);
        visual.sprite->SetPosition(visual.basePosition);
        visual.sprite->SetSize(visual.baseSize);
    };

    updateVisual(promptLabel_);
    updateVisual(promptIcon_);
}

void TutorialDirector::ReloadPromptVideoLayout() {
    // 再生中の動画を閉じ、変更済みの同じ手順でも次回の更新で開き直せるようにする。
    ClosePromptVideo();
    promptVideoPaths_.clear();

    std::ifstream file("Resources/json/sprite/tutorialPromptVideos.json");
    // 動画レイアウトが無ければ、文字と操作アイコンの案内だけで続行する。
    if (!file) {
        return;
    }

    const auto layout = json::parse(file, nullptr, false);
    const auto sprites = layout.find("sprites");
    // レイアウトが壊れている場合は動画設定の取得を見送る。
    if (sprites == layout.end() || !sprites->is_array()) {
        return;
    }

    // Spriteエディターが保存した名前と動画だけを使い、ゲーム内の動画枠は既存配置を使う。
    for (const auto& sprite : *sprites) {
        auto stepId = engine::spriteLayoutScaler::ReadString(sprite, "name", "");
        auto videoPath = engine::spriteLayoutScaler::ReadString(sprite, "video", "");
        // どちらかが空欄なら課題への動画割り当てを作らない。
        if (!stepId.empty() && !videoPath.empty()) {
            promptVideoPaths_.try_emplace(std::move(stepId), std::move(videoPath));
        }
    }
}

const std::string* TutorialDirector::FindPromptVideoPath() const {
    const auto it = promptVideoPaths_.find(GetCurrentStepId());
    return it == promptVideoPaths_.end() ? nullptr : &it->second;
}

void TutorialDirector::UpdatePromptVideo(float deltaTime, bool allowed) {
    const bool showGuide =
        allowed && started_ && !completed_ && !cinematicActive_ && promptRequestedVisible_ && CurrentStep();

    // 独立レイアウトは入力機器の切替と動画再生を自身で更新する。
    if (stepGuide_.IsOpen()) {
        guideDrawAllowed_ = showGuide;
        // スキップ確認などで隠している間は動画の取得を止め、課題の配置は再開時まで持つ。
        if (showGuide) {
            stepGuide_.Update(deltaTime, inputManager_ && inputManager_->IsGamepadMode());
        } else {
            stepGuide_.SuspendVideo();
        }
        return;
    }

    // 案内を抑制する区間は、旧映像のデコードと表示を停止する。
    if (!showGuide || !promptVideoSprite_) {
        ClosePromptVideo();
        return;
    }

    // 動画は手順が変わったときだけ開く。読めない素材の毎フレーム再試行も避ける。
    if (activePromptVideoStep_ != currentStep_) {
        const auto* relativePath = FindPromptVideoPath();
        const auto path = relativePath ? engine::spriteLayoutVideo::Resolve(*relativePath) : std::filesystem::path{};
        // 有効な新動画がない場合は前の手順の動画だけを閉じる。
        if (path.empty()) {
            ClosePromptVideo();
        } else {
            // 有効な次の動画を開く際、再生器が旧要求も同時に取り消す。
            if (!promptVideoPlayer_) {
                promptVideoPlayer_ = std::make_unique<engine::VideoSpritePlayer>();
            }
            promptVideoPlayer_->RequestOpen(path);
        }
        activePromptVideoStep_ = currentStep_;
    }

    // 達成後は再生時刻を止める。ガイドを閉じた直後でも先頭フレームは受け取れる。
    if (promptVideoPlayer_) {
        promptVideoPlayer_->Update(stepConditionSatisfied_ ? 0.0f : deltaTime);
    }
}

void TutorialDirector::DrawPromptVideo() {
    // 独立レイアウトは動画、説明、チェックを登録順に重ねる。
    if (stepGuide_.IsOpen()) {
        // メニューやリプレイで隠している案内は描画しない。
        if (guideDrawAllowed_ && promptRequestedVisible_ && !cinematicActive_) {
            stepGuide_.Draw();
        }
        return;
    }

    // 手順切替直後や編集中の復元直後も、旧映像を次の課題に重ねない。
    if (!promptVideoSprite_ || !promptVideoPlayer_ || !promptRequestedVisible_ ||
        activePromptVideoStep_ == TutorialStep::kNone || activePromptVideoStep_ != currentStep_) {
        return;
    }

    auto& sprite = *promptVideoSprite_;
    const auto videoSize = DrawLegacyPromptVideoFrame(*promptVideoPlayer_, sprite);
    // 描画した動画がなければ、達成のチェックだけを重ねない。
    if (!videoSize) {
        return;
    }

    // 達成した動画の上だけにチェックを重ねる。中心は編集枠の左上ではなく、実際に描いた映像の範囲から求める。
    if (stepConditionSatisfied_ && promptVideoCompletionSprite_) {
        const auto& position = sprite.GetPosition();
        const auto& anchor = sprite.GetAnchorPoint();
        const float checkSize = videoSize->y * kPromptVideoCheckHeightRatio;
        auto& check = *promptVideoCompletionSprite_;
        check.SetPosition({position.x + (0.5f - anchor.x) * videoSize->x,
                           position.y + (0.5f - anchor.y) * videoSize->y});
        check.SetSize({checkSize, checkSize});
        check.Update();
        check.Draw();
    }
}

void TutorialDirector::ClosePromptVideo() {
    // 動画を開かなかった手順でも手順番号は持つ。Closeは再生器がある場合だけ発行する。
    if (activePromptVideoStep_ != TutorialStep::kNone && promptVideoPlayer_) {
        promptVideoPlayer_->Close();
    }
    activePromptVideoStep_ = TutorialStep::kNone;
}

void TutorialDirector::SetPromptVisible(bool visible) {
    // フェードアウト中は即座に非表示にせず、透明になってからSpriteを隠す。
    promptRequestedVisible_ = visible;

    // 独立レイアウトの表示要求だけを切り替え、旧Spriteの位置と色には触れない。
    if (stepGuide_.IsOpen()) {
        // 案内を消す場合は、再生要求も取り消して動画を描かない。
        if (!visible) {
            stepGuide_.SuspendVideo();
        }
        return;
    }

    // 次の手順や演出へ切り替わったときは、説明がフェードで残る間も旧動画を描かない。
    if (!visible) {
        ClosePromptVideo();
    }

    // 消す指定で透明度が閾値以下なら、説明と入力アイコンを隠す。
    if (!visible && promptAlpha_ <= 0.002f) {
        if (promptLabel_.sprite)
            promptLabel_.sprite->SetVisible(false);
        if (promptIcon_.sprite) {
            promptIcon_.sprite->SetVisible(false);
        }
    }
}

void TutorialDirector::ApplyStepObjective(const Step* step) {
    // 課題の目標名を入れ替え、シーンに実在する対象だけマーカーを表示する。
    objectiveTargetNames_ = {};
    objectiveAlphas_ = {};
    objectiveOffsetY_ = 0.75f;
    objectiveAnimationTime_ = 0.0f;

    // 現手順がある場合は目標の高さと名前を読み直す。
    if (step) {
        objectiveOffsetY_ = step->objectiveOffsetY;
        objectiveTargetNames_ = step->objectiveTargets;
    }

    const bool hasTarget =
        std::any_of(objectiveTargetNames_.begin(), objectiveTargetNames_.end(), [this](const std::string& targetName) {
            return !targetName.empty() && FindObjectByName(targetName) != nullptr;
        });
    SetObjectiveMarkerVisible(hasTarget);
}

void TutorialDirector::UpdateObjectiveMarker(float deltaTime) {
    // 目標の頭上を画面座標へ投影し、背面や画面外ではマーカーを消す。
    objectiveAnimationTime_ += (std::max)(0.0f, deltaTime);
    const float response = 1.0f - std::exp(-kObjectiveFadeResponse * (std::max)(0.0f, deltaTime));
    // 演出中はゲームの目標を映さないため、投影に使うカメラを取得しません。
    engine::Camera* camera =
        objectiveRequestedVisible_ && !cinematicActive_ ? engine::CameraManager::GetInstance()->GetActiveCamera() : nullptr;
    const engine::Matrix4x4 viewProjection = camera ? camera->GetViewProjectionMatrix() : engine::Matrix4x4{};

    for (size_t index = 0; index < objectiveMarkers_.size(); ++index) {
        PromptVisual& marker = objectiveMarkers_[index];

        // 配置のないマーカーは投影と描画を省く。
        if (!marker.sprite) {
            continue;
        }

        // オブジェクトの消失や撃破を反映できるよう、保存した名前から現在の実体を探します。
        engine::Object3D* target =
            objectiveTargetNames_[index].empty() ? nullptr : FindObjectByName(objectiveTargetNames_[index]);
        bool canShow = camera && target && target->GetIsVisible();

        // 対象が死亡した敵なら、配置が残っていても表示しない。
        if (const auto* enemy = dynamic_cast<const BaseEnemy*>(target); enemy && enemy->IsDead()) {
            canShow = false;
        }

        engine::Vector2 screenPosition = marker.basePosition;

        // カメラと可視の対象が揃った場合だけ、対象の境界上端を投影する。
        if (canShow) {
            const engine::Aabb bounds = target->GetModelWorldAabb();
            const engine::Vector3 markerWorld = {(bounds.min.x + bounds.max.x) * 0.5f, bounds.max.y + objectiveOffsetY_,
                                         (bounds.min.z + bounds.max.z) * 0.5f};
            // 投影の分母が正のときだけ画面位置を計算し、カメラ背面にある点は棄却します。
            const float w = markerWorld.x * viewProjection.m[0][3] + markerWorld.y * viewProjection.m[1][3] +
                            markerWorld.z * viewProjection.m[2][3] + viewProjection.m[3][3];

            if (!std::isfinite(w) || w <= 0.001f) {
                canShow = false;
            // 分母が有効な場合に正規化座標を求め、画面周辺の許容範囲に入るか確認する。
            } else {
                const float ndcX = (markerWorld.x * viewProjection.m[0][0] + markerWorld.y * viewProjection.m[1][0] +
                                    markerWorld.z * viewProjection.m[2][0] + viewProjection.m[3][0]) /
                                   w;
                const float ndcY = (markerWorld.x * viewProjection.m[0][1] + markerWorld.y * viewProjection.m[1][1] +
                                    markerWorld.z * viewProjection.m[2][1] + viewProjection.m[3][1]) /
                                   w;

                canShow = std::isfinite(ndcX) && std::isfinite(ndcY) && ndcX >= -1.10f && ndcX <= 1.10f &&
                          ndcY >= -1.10f && ndcY <= 1.10f;
                // 描画領域の少し外までを候補として、表示位置を画面内の余白に収めます。
                if (canShow) {
                    const float screenWidth = static_cast<float>(engine::WinApp::GetClientWidth());
                    const float screenHeight = static_cast<float>(engine::WinApp::GetClientHeight());
                    // 中央が0の投影座標を左上原点の画素へ変換する。上が正の投影Yは、下が正の画面Yへ反転する。
                    screenPosition.x = (ndcX + 1.0f) * 0.5f * screenWidth;
                    screenPosition.y = (1.0f - ndcY) * 0.5f * screenHeight;
                    screenPosition.x =
                        (std::clamp)(screenPosition.x, kObjectiveScreenMargin, screenWidth - kObjectiveScreenMargin);
                    screenPosition.y =
                        (std::clamp)(screenPosition.y, kObjectiveScreenMargin, screenHeight - kObjectiveScreenMargin);
                }
            }
        }

        // 表示できる目標には透明度を追従させ、投影できなくなった場合は画面から外します。
        const float targetAlpha = canShow ? 1.0f : 0.0f;
        float& alpha = objectiveAlphas_[index];
        alpha += (targetAlpha - alpha) * response;

        // 透明度が目標へ十分近づいたら、目標値へそろえる。
        if (std::abs(targetAlpha - alpha) < 0.002f) {
            alpha = targetAlpha;
        }

        const bool visible = alpha > 0.002f && canShow;
        marker.sprite->SetVisible(visible);

        // 薄すぎるか投影条件を満たさない場合は表示と姿勢の更新を止める。
        if (!visible) {
            continue;
        }

        // 複数のマーカーが同期して動かないよう位相をずらし、上下の揺れと拡縮を加えます。
        const float phaseOffset = static_cast<float>(index) * 0.45f;
        const float bounce = std::sin(objectiveAnimationTime_ * 4.8f + phaseOffset);
        const float pulse = 1.0f + std::sin(objectiveAnimationTime_ * 3.6f + phaseOffset) * 0.045f;
        marker.sprite->SetPosition({screenPosition.x, screenPosition.y - 8.0f - bounce * 7.0f});
        marker.sprite->SetSize({marker.baseSize.x * pulse, marker.baseSize.y * pulse});
        engine::Vector4 color = marker.baseColor;
        color.w *= alpha;
        marker.sprite->SetColor(color);
    }
}

void TutorialDirector::SetObjectiveMarkerVisible(bool visible) {
    // 配置済みのマーカーに対して、表示要求があり透明度が閾値を超える場合だけ表示を許可する。
    objectiveRequestedVisible_ = visible;

    for (size_t index = 0; index < objectiveMarkers_.size(); ++index) {
        PromptVisual& marker = objectiveMarkers_[index];

        if (marker.sprite) {
            marker.sprite->SetVisible(visible && objectiveAlphas_[index] > 0.002f);
        }
    }
}

// 動画以外の素材と課題中の配置。実行順のTutorialStepに対応し、リプレイ番号は保存・復元時に変換する。
const std::array<TutorialDirector::Step, static_cast<std::size_t>(TutorialDirector::TutorialStep::kComplete)>
    TutorialDirector::kSteps{{
    Step{
        .id = "spawn_checkpoint",
        .cinematicPath = "Resources/json/scenario/tutorial/tutorial_intro_crown.json",
        .checkpointPosition = engine::Vector3{-80.0f, -0.54f, -23.0f},
        .minimumDisplayTime = 0.0f,
        .completionDelay = 0.0f,
    },
    Step{
        .id = "move",
        .guideLayout = "Resources/json/sprite/tutorial/move.json",
        .promptLabel = "ui/tutorial/tutorial_move.png",
        .promptIcon = "ui/input/combo/combo_wasd.png",
        .promptIconGamepad = "ui/input/controller/pad_l_stick.png",
        .minimumDisplayTime = 0.8f,
        .completionDelay = 0.45f,
    },
    Step{
        .id = "jump",
        .promptLabel = "ui/tutorial/tutorial_jump.png",
        .promptIcon = "ui/input/keyboard/key_space.png",
        .promptIconGamepad = "ui/input/controller/pad_a.png",
        .minimumDisplayTime = 0.65f,
        .completionDelay = 0.55f,
    },
    Step{
        .id = "throw_enemy_spawn",
        // ジャンプ後の移動を続けられるよう、追従カメラと操作権を保ったまま練習相手を出す。
        .spawnEnemyObjects = {kThrowEnemy.front()},
        .checkpointPosition = engine::Vector3{-17.0f, -0.54f, -5.0f},
        .minimumDisplayTime = 0.6f,
        .completionDelay = 0.25f,
    },
    Step{
        .id = "lock_on_throw_slime",
        .promptLabel = "ui/tutorial/tutorial_lock_on.png",
        .promptIcon = "ui/input/keyboard/key_q.png",
        .promptIconGamepad = "ui/input/controller/pad_r3.png",
        .objectiveTargets = {kThrowEnemy.front()},
        .objectiveOffsetY = 0.85f,
        .minimumDisplayTime = 0.6f,
        .completionDelay = 0.45f,
    },
    Step{
        .id = "pull_throw_slime",
        .promptLabel = "ui/tutorial/tutorial_pull.png",
        .promptIcon = "ui/input/mouse/mouse_right.png",
        .promptIconGamepad = "ui/input/controller/pad_lb.png",
        .objectiveTargets = {kThrowEnemy.front()},
        .objectiveOffsetY = 0.85f,
        .minimumDisplayTime = 0.5f,
        .completionDelay = 0.45f,
        .allowCarriedAbsorb = false,
    },
    Step{
        .id = "throw_slime",
        .promptLabel = "ui/tutorial/tutorial_throw.png",
        .promptIcon = "ui/input/mouse/mouse_left.png",
        .promptIconGamepad = "ui/input/controller/pad_x.png",
        .objectiveTargets = {kThrowEnemy.front()},
        .objectiveOffsetY = 0.85f,
        .minimumDisplayTime = 0.5f,
        .completionDelay = 0.3f,
        .allowCarriedAbsorb = false,
    },
    Step{
        .id = "wait_throw_defeat",
        .minimumDisplayTime = 0.5f,
        .completionDelay = 0.55f,
    },
    Step{
        .id = "absorb_enemy_spawn",
        .spawnEnemyObjects = {kAbsorbEnemy},
        .despawnEnemyObjects = {kThrowEnemy.front()},
        .checkpointPosition = engine::Vector3{10.0f, -0.54f, 1.0f},
        .minimumDisplayTime = 0.9f,
        .completionDelay = 0.25f,
    },
    Step{
        .id = "pull_absorb_slime",
        .promptLabel = "ui/tutorial/tutorial_pull.png",
        .promptIcon = "ui/input/mouse/mouse_right.png",
        .promptIconGamepad = "ui/input/controller/pad_lb.png",
        .objectiveTargets = {kAbsorbEnemy},
        .objectiveOffsetY = 0.85f,
        .minimumDisplayTime = 0.5f,
        .completionDelay = 0.45f,
        .allowCarriedThrow = false,
    },
    Step{
        .id = "absorb_slime",
        .promptLabel = "ui/tutorial/tutorial_absorb.png",
        .promptIcon = "ui/input/keyboard/key_e.png",
        .promptIconGamepad = "ui/input/controller/pad_y.png",
        .objectiveTargets = {kAbsorbEnemy},
        .objectiveOffsetY = 0.85f,
        .minimumDisplayTime = 0.55f,
        .completionDelay = 0.55f,
        .allowCarriedThrow = false,
    },
    Step{
        .id = "open_controls_guide",
        .promptLabel = "ui/tutorial/tutorial_controls.png",
        .promptIcon = "ui/input/keyboard/key_tab.png",
        .promptIconGamepad = "ui/input/controller/pad_view.png",
        .minimumDisplayTime = 0.6f,
        .completionDelay = 0.45f,
    },
    Step{
        .id = "ability_targets_spawn",
        .cinematicPath = "Resources/json/scenario/tutorial/tutorial_ability_targets_reveal.json",
        .spawnEnemyObjects = {kAbilityEnemies[0], kAbilityEnemies[1], kAbilityEnemies[2]},
        .checkpointPosition = engine::Vector3{23.0f, -0.54f, 7.0f},
        .minimumDisplayTime = 0.75f,
        .completionDelay = 0.3f,
        .spawnEnemiesDormant = true,
    },
    Step{
        .id = "use_ability",
        .promptLabel = "ui/tutorial/tutorial_ability.png",
        .objectiveTargets = {kAbilityEnemies[0], kAbilityEnemies[1], kAbilityEnemies[2]},
        .minimumDisplayTime = 0.8f,
        .completionDelay = 0.65f,
    },
    Step{
        .id = "release_morph",
        .promptLabel = "ui/tutorial/tutorial_release.png",
        .promptIcon = "ui/input/keyboard/key_r.png",
        .promptIconGamepad = "ui/input/controller/pad_b.png",
        .minimumDisplayTime = 0.65f,
        .completionDelay = 0.55f,
    },
    Step{
        .id = "gate_unlock_cinematic",
        .cinematicPath = "Resources/json/scenario/tutorial/tutorial_gate_unlock.json",
        .checkpointPosition = engine::Vector3{34.0f, -0.54f, 13.0f},
        .minimumDisplayTime = 0.75f,
        .completionDelay = 0.3f,
    },
    Step{
        .id = "reach_exit_gate",
        .promptLabel = "ui/tutorial/tutorial_exit.png",
        .promptIcon = "ui/input/combo/combo_wasd.png",
        .promptIconGamepad = "ui/input/controller/pad_l_stick.png",
        .objectiveTargets = {"Gimmick_StageGate"},
        .checkpointPosition = engine::Vector3{34.0f, -0.54f, 13.0f},
        .objectiveOffsetY = 0.9f,
        .minimumDisplayTime = 0.6f,
        .completionDelay = 0.35f,
    },
    }};

#ifdef USE_IMGUI
void TutorialDirector::DrawImGui() {
    // 実行中の手順と演出を確認し、開発時は任意の手順へ移動できる。
    // 押し込みが届いているかを、対象選択の成否とは分けて確認できます。
    if (inputManager_) {
        ImGui::Text("押し込み状態: L3 %s / R3 %s",
                    inputManager_->IsGamepadButtonPressed(XINPUT_GAMEPAD_LEFT_THUMB) ? "ON" : "OFF",
                    inputManager_->IsGamepadButtonPressed(XINPUT_GAMEPAD_RIGHT_THUMB) ? "ON" : "OFF");
        ImGui::TextDisabled("R3: ロックオン/解除、L3: 対象切替");
    }

    ImGui::Text("Flow: %s", loaded_ ? "Ready" : "Load Failed");
    ImGui::Text("Step: %d / %d", GetCurrentStepIndex() + 1, static_cast<std::int32_t>(kSteps.size()));
    ImGui::Text("ID: %s", GetCurrentStepId().c_str());
    ImGui::Text("Time: %.2f sec", stepTimer_);
    ImGui::Text("Cinematic: %s", cinematicActive_ ? "Playing" : "Stopped");
    ImGui::Text("Gate: %s", completed_ ? "Unlocked" : "Locked");

    // 先頭からの操作が押された場合、練習対象とゲートを開始前へ戻す。
    if (ImGui::Button("Flowを最初から")) {
        Restart();
    }

    ImGui::SameLine();

    // 前後ボタンでは開始前・完了後でも有効な手順番号を選ぶ。
    if (ImGui::Button("前のStep")) {
        const auto previous = (std::max)(0, GetCurrentStepIndex() - 1);
        JumpToStep(static_cast<TutorialStep>(previous));
    }

    ImGui::SameLine();

    // 最後の課題で次へ進もうとした場合は、最後の課題を開き直す。
    if (ImGui::Button("次のStep")) {
        const auto next = (std::min)(static_cast<std::int32_t>(kSteps.size()) - 1, GetCurrentStepIndex() + 1);
        JumpToStep(static_cast<TutorialStep>(next));
    }

    // Spriteエディターで保存した動画を、現在の進行を保ったまま取り込む。
    if (ImGui::Button("案内レイアウトを再読み込み")) {
        ReloadPromptVideoLayout();
        // 表示中の独立レイアウトも作り直し、手順や達成表示の状態は引き継ぐ。
        const Step* step = CurrentStep();
        if (step && step->guideLayout) {
            const bool wasVisible = promptRequestedVisible_;
            CloseStepGuide();
            BeginStepPrompt(step);
            SetPromptVisible(wasVisible);
            stepGuide_.SetCompletionShown(stepConditionSatisfied_);
        }
    }

    // 直接移動の一覧を開いた場合だけIDを列挙し、選択された手順へ移る。
    if (ImGui::BeginCombo("Stepへ移動", GetCurrentStepId().c_str())) {
        for (const Step& step : kSteps) {
            if (ImGui::Selectable(step.id.c_str(), step.id == GetCurrentStepId())) {
                JumpToStep(step.id);
            }
        }

        ImGui::EndCombo();
    }
}
#endif
