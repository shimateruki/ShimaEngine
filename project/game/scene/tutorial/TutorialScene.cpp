#define NOMINMAX
#include <cstdint>
#include "game/scene/tutorial/TutorialScene.h"
#include "engine/graphics/3d/light/SceneLighting.h"
#include "game/scene/GameSceneDrawing.h"
#include "GimmickStageGate.h"
#include "ScenePreloader.h"
#include "InputManager.h"
#include "AudioPlayer.h"
#include "Object3DCommon.h"
#include "SpriteCommon.h"
#include "Object3D.h"
#include "Sprite.h"
#include "ModelManager.h"
#include "TextureManager.h"
#include "CameraManager.h"
#include "CollisionManager.h"
#include "ParticleSystem.h"
#include "imgui.h"
#include "LightManager.h"
#include <game/system/rules/EventManager.h>
#include "SceneManager.h"
#include "Fade.h"
#include "DebugConsole.h"
#include "ProfilerManager.h"
#include "RenderStats.h"
#include <cassert>
#include "game/system/combat/BulletManager.h"
#include "MoveStrategy3D.h"
#include "MoveStrategy2D.h"
#include "game/system/scene/LevelLoader.h"
#include "game/system/combat/LockOnSystem.h"
#include "game/system/rules/GameRule.h"
#include "game/system/scene/ObjectManager.h"
#include "DebrisEffectManager.h"
#include "MeshEffectManager.h"
#include "VfxSequencer.h"
#include "WinApp.h"
#include "IconsFontAwesome5.h"
#ifdef _DEBUG
#include "ParticleEditor.h"
#endif

#include <fstream>
#include <string>
#include "json.hpp"
#include <numbers>
#include "engine/editor/graphics/camera/CameraEditor.h"
#include <BaseEnemy.h>
#include <game/actor/enemy/spawn/EnemyFactory.h>
#include <game/actor/enemy/spawn/EnemySpawner.h>
#include <LightEditor.h>
#include <ParticleManager.h>
#include <GpuParticleManager.h>
#include <SrvManager.h>
#include <PostEffect.h>
#include "game/system/progress/StageManager.h"
#include "game/system/progress/GameDataManager.h"
#include "DirectXCommon.h"
#include "game/scene/PlayerCameraLook.h"
#include "game/system/tutorial/TutorialDirector.h"

#include <algorithm>
#include <iterator>

namespace {
constexpr const char* kExitGuideName = "Tutorial_ExitGuideArrow";
constexpr const char* kExitGuideModel = "Stages/tutorial_gate_arrow/tutorial_gate_arrow.obj";
constexpr const char* kExitGuideSettings = "Resources/json/navigation/tutorial_exit_guide.json";
constexpr const char* kTutorialObjectLayout = "Resources/json/3Dobject/tutorial.json";
constexpr const char* kTutorialSpriteLayout = "Resources/json/sprite/tutorialScene.json";
constexpr const char* kTutorialControlsLayout = "Resources/json/sprite/controlsGuide.json";

// シーンで管理する出口案内の描画物を探す。リプレイ上で除去済みのものは除く。
engine::Object3D* FindExitGuideArrow(const engine::BaseScene& scene) {
    for (const auto& object : scene.GetObjects())
        // 名前が一致し、現在も有効な目印だけを返す。
        if (object && object->GetName() == kExitGuideName && !object->IsReplayRemoved())
            return object.get();
    return nullptr;
}

constexpr const char* kTutorialMeshEffectsToPreload[] = {
    "Resources/json/effect/shared/effect_pink_slime_charge_pulse_ring.json",
    "Resources/json/effect/player/copy/pink/effect_pink_slime_charge_core_flash.json",
    "Resources/json/effect/player/copy/pink/effect_pink_slime_charge_vortex_streak.json",
    "Resources/json/effect/player/copy/pink/effect_pink_slime_launch_kick_ring.json",
    "Resources/json/effect/player/copy/pink/effect_pink_slime_apex_focus_flash.json",
    "Resources/json/effect/shared/effect_pink_slime_dive_streak.json",
    "Resources/json/effect/shared/effect_pink_slime_landing_burst_ring.json",
    "Resources/json/effect/player/copy/pink/effect_pink_slime_landing_core_flash.json",
    "Resources/json/effect/player/copy/pink/effect_pink_slime_landing_shock_arc.json",
    "Resources/json/effect/player/copy/pink/effect_player_pink_straight_arc.json",
    "Resources/json/effect/player/copy/pink/effect_player_pink_straight_impact.json",
    "Resources/json/effect/player/copy/pink/effect_player_pink_bounce_launch.json",
    "Resources/json/effect/player/copy/pink/effect_player_pink_bounce_land.json",
    "Resources/json/effect/player/base/effect_player_base_bash_arc.json",
    "Resources/json/effect/player/base/effect_player_base_bash_impact.json",
    "Resources/json/effect/player/base/effect_player_base_press_impact.json",
    "Resources/json/effect/player/copy/pink/effect_player_pink_guard_start.json",
    "Resources/json/effect/player/copy/pink/effect_player_pink_guard_shell.json",
    "Resources/json/effect/player/copy/pink/effect_player_pink_guard_release.json"};

constexpr const char* kTutorialGpuParticlePresetsToPreload[] = {"shared/hit_pull_bind",
                                                                "shared/hit_pull_catch",
                                                                "shared/hit_slime_elastic",
                                                                "player/base/player_base_bash_droplets",
                                                                "player/base/player_base_press_splash",
                                                                "shared/hit_throw_slam_dust",
                                                                "shared/hit_enemy_ability",
                                                                "player/base/player_jump_dust",
                                                                "shared/player_land_dust",
                                                                "player/copy/pink/player_pink_straight_splash",
                                                                "player/copy/pink/player_pink_bounce_droplets"};

constexpr const char* kTutorialVfxSequencesToPreload[] = {"player/base/player_base_bash_hit_cue",
                                                          "player/base/player_base_press_enemy_hit_cue",
                                                          "player/base/player_base_press_land_cue",
                                                          "player/copy/pink/player_pink_bounce_slam_cue",
                                                          "shared/slime_elastic_hit_cue",
                                                          "shared/pull_bind_cue",
                                                          "shared/pull_catch_cue",
                                                          "shared/throw_slam_cue",
                                                          "shared/enemy_ability_hit_cue"};

constexpr const char* kTutorialDebrisPresetsToPreload[] = {"shared/throw_slam_pebble_burst", "player/copy/pink/pink_slime_charge_pebble_pull",
                                                           "player/copy/pink/pink_slime_landing_pebble_burst"};

constexpr const char* kTutorialPromptTexturesToPreload[] = {
    "Resources/sprite/ui/tutorial/tutorial_move.png",
    "Resources/sprite/ui/tutorial/tutorial_jump.png",    "Resources/sprite/ui/tutorial/tutorial_lock_on.png",
    "Resources/sprite/ui/tutorial/tutorial_pull.png",    "Resources/sprite/ui/tutorial/tutorial_throw.png",
    "Resources/sprite/ui/tutorial/tutorial_absorb.png",  "Resources/sprite/ui/tutorial/tutorial_ability.png",
    "Resources/sprite/ui/tutorial/tutorial_release.png", "Resources/sprite/ui/tutorial/tutorial_controls.png",
    "Resources/sprite/ui/tutorial/tutorial_exit.png",    "Resources/sprite/ui/tutorial/tutorial_objective_marker.png",
};
} // namespace

// チュートリアルのシーン側は入力・描画と手順管理の接続役です。課題の達成判定は TutorialDirector に委ねます。

TutorialScene::TutorialScene() {
    // 描画基盤の取得はシーン初期化まで遅らせる。
}

TutorialScene::~TutorialScene() {
    // シーン固有の解放はFinalizeへ集約する。
}

void TutorialScene::SetIsGoal(bool isGoal) {
    // 再挑戦などでゴール状態が解除されたら、保存済みフラグも戻す。
    // ゴール状態が変わっていなければ、保存の再試行状態もそのまま保持する。
    if (isGoal_ == isGoal) {
        return;
    }

    isGoal_ = isGoal;

    // ゴールを解除した場合は、次の挑戦で保存とエラー通知をやり直せるようにする。
    if (!isGoal_) {
        goalSavePerformed_ = false;
        goalSaveErrorShown_ = false;
        goalSaveRetryTimer_ = 0.0f;
    }
}

void TutorialScene::CollectReplaySprites(std::vector<engine::Sprite*>& replaySprites) {
    // チュートリアル専用の案内と保存表示もリプレイの描画対象へ加える。
    engine::BaseScene::CollectReplaySprites(replaySprites);

    // 照準の表示物を生成済みなら、そのスプライトもリプレイ描画へ渡す。
    if (lockOnSprite_) {
        replaySprites.push_back(lockOnSprite_.get());
    }

    // 操作案内がある場合は、その表示物の登録を案内側へ任せる。
    if (controlsGuideOverlay_) {
        controlsGuideOverlay_->CollectReplaySprites(replaySprites);
    }

    // 保存通知がある場合は、その表示物も通知側から登録する。
    if (saveIndicatorOverlay_) {
        saveIndicatorOverlay_->CollectReplaySprites(replaySprites);
    }
}

void TutorialScene::CaptureReplaySceneState(json& state) const {
    // シーン進行だけでなく、案内画面と保存演出の表示状態も記録する。
    json tutorialState = json::object();
    json controlsGuideState = json::object();
    json saveIndicatorState = json::object();
    // 進行管理が利用できる場合だけ、その課題の達成状態を控える。
    if (tutorialDirector_)
        tutorialDirector_->CaptureReplayState(tutorialState);
    // 操作案内が存在する場合は、開閉やページの状態も記録する。
    if (controlsGuideOverlay_)
        controlsGuideOverlay_->CaptureReplayState(controlsGuideState);
    // 保存通知が存在する場合は、表示の進行状態を記録する。
    if (saveIndicatorOverlay_)
        saveIndicatorOverlay_->CaptureReplayState(saveIndicatorState);

    // シーンが持つゴール・ムービー・取得物・HUDと、委譲先の記録を一つのJSONへまとめる。
    state = {{"goal", {{"active", isGoal_}, {"savePerformed", goalSavePerformed_}}},
             {"movie",
              {{"state", static_cast<std::int32_t>(movieState_)},
               {"timer", movieTimer_},
               {"startCameraEye", {movieStartCameraEye_.x, movieStartCameraEye_.y, movieStartCameraEye_.z}},
               {"startCameraTarget", {movieStartCameraTarget_.x, movieStartCameraTarget_.y, movieStartCameraTarget_.z}},
               {"bridgeDropped", hasBridgeDropped_}}},
             {"sessionStarCoins", {sessionStarCoins_[0], sessionStarCoins_[1], sessionStarCoins_[2]}},
             {"healthHud", {{"previousHp", healthHud_.State().previousHp},
                            {"previousRate", healthHud_.State().previousRate},
                            {"hpDamageHoldTimer", healthHud_.State().damageHoldTimer},
                            {"hpDelayedRate", healthHud_.State().delayedRate}}},
             {"tutorial", std::move(tutorialState)},
             {"overlays",
              {{"controlsGuide", std::move(controlsGuideState)}, {"saveIndicator", std::move(saveIndicatorState)}}}};
}

void TutorialScene::RestoreReplaySceneState(const json& state) {
    // 任意項目を含む過去の記録でも復元できるよう、存在を確かめてから読む。
    // シーン固有の記録がオブジェクトでなければ、現在値を保つ。
    if (!state.is_object()) {
        return;
    }
    // 残量だけでなく被弾表示の保持時間も戻し、同じ時点のHPバーを再現します。
    if (const auto found = state.find("healthHud"); found != state.end() && found->is_object()) {
        auto& hp = healthHud_.State();
        hp.previousHp = found->value("previousHp", hp.previousHp);
        hp.previousRate = found->value("previousRate", hp.previousRate);
        hp.damageHoldTimer = found->value("hpDamageHoldTimer", hp.damageHoldTimer);
        hp.delayedRate = found->value("hpDelayedRate", hp.delayedRate);
    }


    auto restoreVector3 = [](const json& object, const char* key, engine::Vector3& value) {
        const auto found = object.find(key);

        // 添字0〜2を読み出せる配列だけを使い、項目が欠ける場合は現在値のままにする。
        if (found != object.end() && found->is_array() && found->size() >= 3) {
            value = {(*found)[0].get<float>(), (*found)[1].get<float>(), (*found)[2].get<float>()};
        }
    };

    // ゴールの記録が存在する場合だけ、進行中かと保存済みかを戻す。
    if (const auto found = state.find("goal"); found != state.end() && found->is_object()) {
        isGoal_ = found->value("active", false);
        goalSavePerformed_ = found->value("savePerformed", false);
    }

    // 演出の種類・時間・視点を記録から戻し、橋を落とした後の進行を保持します。
    if (const auto found = state.find("movie"); found != state.end() && found->is_object()) {
        const std::int32_t movieState = (std::clamp)(found->value("state", 0), 0, 1);
        movieState_ = static_cast<MovieState>(movieState);
        movieTimer_ = (std::max)(0.0f, found->value("timer", 0.0f));
        restoreVector3(*found, "startCameraEye", movieStartCameraEye_);
        restoreVector3(*found, "startCameraTarget", movieStartCameraTarget_);
        hasBridgeDropped_ = found->value("bridgeDropped", false);
    }

    // 記録と現在の配列で重なる範囲だけ、今回拾ったスターの目印を復元します。
    if (const auto found = state.find("sessionStarCoins"); found != state.end() && found->is_array()) {
        for (size_t index = 0; index < 3 && index < found->size(); ++index) {
            sessionStarCoins_[index] = (*found)[index].get<bool>();
        }
    }

    // 手順管理と記録が両方ある場合だけ、課題の状態を戻す。
    if (tutorialDirector_ && state.contains("tutorial")) {
        tutorialDirector_->RestoreReplayState(state["tutorial"]);
    }

    // 案内と通知の記録がオブジェクトとして存在する場合だけ、各UIへ引き渡す。
    if (const auto found = state.find("overlays"); found != state.end() && found->is_object()) {
        // 操作案内の実体と対応する記録が両方ある場合に復元する。
        if (controlsGuideOverlay_ && found->contains("controlsGuide")) {
            controlsGuideOverlay_->RestoreReplayState((*found)["controlsGuide"]);
        }

        // 保存通知の実体と対応する記録が両方ある場合に復元する。
        if (saveIndicatorOverlay_ && found->contains("saveIndicator")) {
            saveIndicatorOverlay_->RestoreReplayState((*found)["saveIndicator"]);
        }
    }
}

engine::SceneLoadManifest TutorialScene::BuildAsyncLoadManifest() const {
    // 操作案内とプレイヤー演出を初回表示前に読み込み、描画中の遅延を抑える。
    engine::SceneLoadManifest manifest;
    manifest.AddModel(kExitGuideModel);
    manifest.AddObjectLayout(HasSceneAssetContext() && !GetSceneLoadContext().objectLayoutPath.empty()
                                 ? GetSceneLoadContext().objectLayoutPath
                                 : kTutorialObjectLayout);
    manifest.AddSpriteLayout(HasSceneAssetContext() && !GetSceneLoadContext().spriteLayoutPath.empty()
                                 ? GetSceneLoadContext().spriteLayoutPath
                                 : kTutorialSpriteLayout);
    manifest.AddSpriteLayout(kTutorialControlsLayout);
    manifest.AddSpriteLayout(GimmickStageGate::kEntryPromptLayout);

    // 操作ガイドとコピー能力HUDの画像はcontrolsGuide.jsonの参照から収集します。
    manifest.AddTexture("Resources/sprite/common/circle2.png");
    manifest.AddTexture("Resources/sprite/common/white.png");
    manifest.AddSpriteLayout("Resources/json/sprite/tutorialSkip.json");
    manifest.AddSpriteLayout(SkipConfirmationOverlay::kMovieLayoutPath);


    manifest.AddTexture("Resources/sprite/ui/settings/settings_footer_button_selected.png");
    manifest.AddTexture("Resources/sprite/ui/hud/lockOn.png");

    for (const char* path : kTutorialPromptTexturesToPreload) {
        manifest.AddTexture(path);
    }

    manifest.AddTexture(GetSceneLoadContext().skyboxPath.empty() ? "Resources/output_skybox.dds"
                                                                 : GetSceneLoadContext().skyboxPath);
    // シーン資産のBGMを優先し、未指定の場合は現在ステージの登録値を先読み対象にします。
    std::string preloadBgmPath = GetSceneLoadContext().bgmPath;

    // シーンにBGMが指定されていない場合だけ、現在選ばれているステージの設定を調べる。
    if (preloadBgmPath.empty()) {
        const auto& preloadStages = StageManager::GetInstance()->GetStages();
        const std::int32_t preloadStageIndex = StageManager::GetInstance()->GetCurrentStageIndex();

        // ステージ番号が登録の範囲内なら、そのBGMを代替として先読みする。
        if (preloadStageIndex >= 0 && preloadStageIndex < static_cast<std::int32_t>(preloadStages.size())) {
            preloadBgmPath = preloadStages[preloadStageIndex].bgmPath;
        }
    }

    // シーン側またはステージ側からBGMパスを得られた場合だけ登録する。
    if (!preloadBgmPath.empty()) {
        manifest.AddAudio(preloadBgmPath);
    }

    return manifest;
}

void TutorialScene::Initialize() {
    // 同じ段階初期化を同期呼び出しでも使い、読込画面の有無で処理を分けない。
    BeginLoadingInitialize();

    // 同期ロードでは、分割初期化が完了を返すまで順に進める。
    while (!InitializeLoadingStep()) {
    }
}

void TutorialScene::BeginLoadingInitialize() {
    // 各段階の完了に加え、個別に準備する素材も一件ずつ進捗へ反映する。
    loadingInitializePhase_ = LoadingPhase::kInputAndCamera;
    loadingSceneObjectsStarted_ = false;
    loadingInitializeItemIndex_ = 0;
    loadingInitializeCompletedUnits_ = 0;
    loadingInitializeTotalUnits_ =
        static_cast<size_t>(LoadingPhase::kComplete) + std::size(kTutorialGpuParticlePresetsToPreload) +
        std::size(kTutorialMeshEffectsToPreload) + std::size(kTutorialDebrisPresetsToPreload) +
        std::size(kTutorialVfxSequencesToPreload);
}

// 素材の先読みとステージ配置は途中で制御を返し、ロード画面の描画を挟む。
bool TutorialScene::InitializeLoadingStep() {
    const auto preloadNext = [this](const auto& paths, auto preload) {
        // 一覧を消化したときは実作業がないため、呼び出し元で次の段階へ進む。
        if (loadingInitializeItemIndex_ == std::size(paths)) {
            return false;
        }

        preload(paths[loadingInitializeItemIndex_++]);
        ++loadingInitializeCompletedUnits_;
        return true;
    };

    for (;;) {
        switch (loadingInitializePhase_) {
        case LoadingPhase::kInputAndCamera:
            // 入力を先に接続し、カメラと後続のロックオンで同じ参照を使う。
            inputManager_ = engine::InputManager::GetInstance();
            LOG("Tutorial Scene Initialized!");
            engine::CameraManager::GetInstance()->Initialize();
            engine::CameraManager::GetInstance()->SetInputManager(inputManager_);
            break;

        case LoadingPhase::kSceneSystems:
            // シーンが描画基盤を所有し、各マネージャーには借用参照を渡す。
            particleSystem_ = std::make_unique<engine::ParticleSystem>();
            particleSystem_->Initialize(GetParticleCommon(), "Resources/sprite/common/circle2.png");
            engine::ParticleManager::GetInstance()->Initialize(particleSystem_.get());
            gameRule_ = std::make_unique<GameRule>();
            gameRule_->Initialize(this);
            engine::LightEditor::GetInstance()->SetObject3DCommon(GetObject3DCommon());
            break;

        case LoadingPhase::kCombatSystems: {
            // 対象集合を先に作り、ロックオン表示と弾の衝突管理を準備する。
            objectManager_ = std::make_unique<ObjectManager>();
            lockOnSystem_ = std::make_unique<LockOnSystem>();
            lockOnSystem_->Initialize(inputManager_);
            const uint32_t lockOnTex = engine::TextureManager::GetInstance()->Load("Resources/sprite/ui/hud/lockOn.png");
            lockOnSprite_ = std::make_unique<engine::Sprite>();
            lockOnSprite_->Initialize(GetSpriteCommon(), lockOnTex);
            lockOnSprite_->SetAnchorPoint({0.5f, 0.5f});
            lockOnSprite_->SetSize({64.0f, 64.0f});
            BulletManager::GetInstance()->Initialize(GetObject3DCommon(), engine::CollisionManager::GetInstance());
            break;
        }

        case LoadingPhase::kGpuParticles:
            // 個別プリセットより先に管理器と共有テクスチャを用意する。
            PrepareGpuParticles();
            gpuParticleTexHandle_ = engine::TextureManager::GetInstance()->Load("Resources/sprite/common/white.png");
            break;

        case LoadingPhase::kGpuParticlePresets:
            // 一件を処理した回はロード画面へ戻り、続きは次の更新で準備する。
            if (preloadNext(kTutorialGpuParticlePresetsToPreload, [](const char* name) {
                    engine::GpuParticleManager::GetInstance()->PreloadPresetSystem(name);
                })) {
                return false;
            }
            AdvanceLoadingPhase();
            continue;

        case LoadingPhase::kMeshEffects:
            // メッシュと関連素材の準備を一件ずつ進め、同じ更新に詰め込まない。
            if (preloadNext(kTutorialMeshEffectsToPreload, [](const char* path) {
                    engine::MeshEffectManager::GetInstance()->PreloadEffect(path);
                })) {
                return false;
            }
            AdvanceLoadingPhase();
            continue;

        case LoadingPhase::kDebrisManager:
            // 破片用の描画基盤を先に接続する。設定は次の段階で必要な名前から読む。
            engine::DebrisEffectManager::GetInstance()->Initialize(GetObject3DCommon());
            break;

        case LoadingPhase::kDebrisPresets:
            // このシーンが先読みする破片だけを、最新のファイルから一件ずつ準備する。
            if (preloadNext(kTutorialDebrisPresetsToPreload, [](const char* name) {
                    engine::DebrisEffectManager::GetInstance()->ReloadAndPrewarmPreset(name);
                })) {
                return false;
            }
            AdvanceLoadingPhase();
            continue;

        case LoadingPhase::kVfxSequences:
            // 一件ずつ既存キャッシュを準備し、初回発動での読込を減らす。
            if (preloadNext(kTutorialVfxSequencesToPreload, [](const char* name) {
                    engine::VfxSequencer sequence;
                    sequence.Load(name);
                })) {
                return false;
            }
            AdvanceLoadingPhase();
            continue;

        case LoadingPhase::kSkybox:
            // 配置の生成前に、このシーンの背景を準備する。
            skyboxTextureHandle_ =
                engine::TextureManager::GetInstance()->Load(ResolveSceneSkyboxPath("Resources/output_skybox.dds"));
            skybox_ = std::make_unique<engine::Skybox>();
            skybox_->Initialize(GetObject3DCommon(), skyboxTextureHandle_);
            break;

        case LoadingPhase::kSceneObjects:
            // 配置と親子参照が揃うまで、プレイヤーを参照するHUDの初期化を待つ。
            if (!AdvanceSceneObjectLoad()) {
                return false;
            }
            break;

        case LoadingPhase::kHud:
            // 配置済みプレイヤーと、シーンのスプライトを結び付ける。
            InitializeHud();
            break;

        case LoadingPhase::kTutorialGuides:
            // 表示先を用意してから手順管理を初期化する。
            InitializeTutorialGuides();
            break;

        case LoadingPhase::kView:
            // 最後に視点と照明をそろえ、通常更新へ移れる状態にする。
            InitializeTutorialView();
            break;

        case LoadingPhase::kComplete:
            // 完了後は再度呼ばれても初期化を実行しない。
            return true;
        }

        AdvanceLoadingPhase();
        return loadingInitializePhase_ == LoadingPhase::kComplete;
    }
}

void TutorialScene::AdvanceLoadingPhase() {
    // 宣言順に進め、個別先読みの索引を次の段階へ持ち越さない。
    loadingInitializePhase_ =
        static_cast<LoadingPhase>(static_cast<std::uint8_t>(loadingInitializePhase_) + 1);
    loadingInitializeItemIndex_ = 0;
    ++loadingInitializeCompletedUnits_;
}

bool TutorialScene::AdvanceSceneObjectLoad() {
    // 最初の呼び出しだけ配置を開き、以降は同じローダーで作業を続ける。
    if (!loadingSceneObjectsStarted_) {
        levelLoader_ = std::make_unique<LevelLoader>();
        levelLoader_->BeginObjectLayoutLoad(this, kTutorialObjectLayout);
        loadingSceneObjectsStarted_ = true;
    }

    return levelLoader_->ContinueObjectLayoutLoad(this, 4);
}

void TutorialScene::InitializeHud() {
    // スプライトを生成してから、コピー能力表示とHP表示の参照先を確定する。
    levelLoader_->LoadSpriteLayout(this, kTutorialSpriteLayout);
    copyStyleHud_.Bind(GetSpriteByName("hud_copy_style"));
    healthHud_.Bind(GetSpriteByName("hud_hp_icon"), GetSpriteByName("hud_hp_damage_fill"),
                    GetSpriteByName("hud_hp_fill"), GetSpriteByName("hud_hp_highlight"),
                    GetSpriteByName("hud_hp_frame"), player_);

    // 練習中のプレイヤーにだけチュートリアル用の被害防止を設定する。
    if (player_) {
        player_->SetTutorialSafetyEnabled(true);
    }
}

void TutorialScene::InitializeTutorialGuides() {
    // 非同期先読みで解析した案内レイアウトを消費する。同期初期化では案内側で開く。
    json controlsLayout;
    const bool hasPreparedControlsLayout = TakePreparedJson(kTutorialControlsLayout, controlsLayout);
    controlsGuideOverlay_ = std::make_unique<ControlsGuideOverlay>();
    controlsGuideOverlay_->Initialize(GetSpriteCommon(), player_, kTutorialControlsLayout,
                                      hasPreparedControlsLayout ? &controlsLayout : nullptr);

    // 保存表示と出口の目印を用意し、手順進行が表示先を参照できるようにする。
    saveIndicatorOverlay_ = std::make_unique<SaveIndicatorOverlay>();
    saveIndicatorOverlay_->Initialize(GetSpriteCommon());
    InitializeExitGuide();
    InitializeSkipUi();
    tutorialDirector_ = std::make_unique<TutorialDirector>();

    // タイトルと同じクリア記録を渡し、再訪では完了状態から自由に動けるようにする。
    const bool alreadyCleared = GameDataManager::GetInstance()->IsStageCleared(-1);
    // 手順管理が初期化できた場合だけ、既存の保存状態と新規達成時の通知を結び付ける。
    if (tutorialDirector_->Initialize(this, player_, inputManager_, alreadyCleared)) {
        goalSavePerformed_ = alreadyCleared;
        tutorialDirector_->SetCompletionCallback([this]() { HandleTutorialFlowCompleted(); });
    }
}

void TutorialScene::InitializeTutorialView() {
    // シーンの照明と、浜辺から進む方向が見えるチュートリアル専用の追従カメラを読み込む。
    engine::LightManager::GetInstance()->LoadState(ResolveSceneLightPath("Resources/json/light/light_layout.json"));
    engine::CameraEditor::GetInstance()->Initialize();
    engine::CameraEditor::GetInstance()->LoadFile(ResolveSceneCameraPath("Resources/json/camera/tutorial_game_camera.json"));
    engine::CameraEditor::GetInstance()->SetMode(engine::CameraEditor::Mode::kGame);

    // メインカメラが作られていれば、前シーンからの追従補間を消す。
    if (engine::Camera* camera = engine::CameraManager::GetInstance()->GetMainCamera()) {
        camera->ResetFollowSmoothing();
    }
}

float TutorialScene::GetLoadingInitializeProgress() const {
    // 分割中だけ配置進捗の端数を加える。完了後は段階の一件分に置き換わる。
    const float objectProgress = loadingInitializePhase_ == LoadingPhase::kSceneObjects &&
            loadingSceneObjectsStarted_ && levelLoader_
        ? levelLoader_->GetObjectLayoutLoadProgress()
        : 0.0f;
    const float completed = static_cast<float>(loadingInitializeCompletedUnits_) + objectProgress;

    // 初期化前の分母ゼロは完了扱いにし、進捗表示を有効範囲に収める。
    return loadingInitializeTotalUnits_ == 0 ? 1.0f
        : std::clamp(completed / static_cast<float>(loadingInitializeTotalUnits_), 0.0f, 1.0f);
}

void TutorialScene::Finalize() {
    // 配置の管理を破棄する前に、出口とゲートが持つ一時状態を解除します。
    HideExitGuide();
    exitGuide_.Reset();
    exitGuideRequested_ = false;
    GimmickStageGate::ResetSceneEntries(*this);
    // Directorを先に終了し、演出が参照する共有Managerをその後に片付ける。
    if (tutorialDirector_) {
        tutorialDirector_->Finalize();
    }

    tutorialDirector_.reset();

    // 操作案内を作成していた場合は、その専用の終了処理を先に呼ぶ。
    if (controlsGuideOverlay_) {
        controlsGuideOverlay_->Finalize();
    }

    controlsGuideOverlay_.reset();
    engine::MeshEffectManager::GetInstance()->Clear();
    engine::VfxSequencer::ClearOneShots();
    engine::GpuParticleManager::GetInstance()->ClearSceneRuntime();
    engine::DebrisEffectManager::GetInstance()->Clear();
    engine::CollisionManager::GetInstance()->ClearObjects();
    BulletManager::GetInstance()->Finalize();
    // このシーンが所有する表示資源を解放します。HP表示の借用参照はSpriteを消す前に外します。
    saveIndicatorOverlay_.reset();
    skipOverlay_ = {};
    introMovieSkipOverlay_ = {};
    particleSystem_.reset();
    healthHud_.Reset();
    sprites_.clear();
    objectManager_.reset();
    lockOnSystem_.reset();
}

void TutorialScene::FixedUpdate(float fixedDeltaTime) {
    // どちらの確認中も物理を止め、取消で同じ場面から再開する。
    if (!skipOverlay_.IsOpen() && !introMovieSkipOverlay_.IsOpen()) {
        engine::BaseScene::FixedUpdate(fixedDeltaTime);
    }
}

bool TutorialScene::WantsMouseLook() const {
    // ムービー、全体スキップの確認、操作ガイドの間はUI用のポインターを使う。
    return player_ && !player_->IsCinematicLocked() && !isGoal_ && !skipOverlay_.IsOpen() &&
        !(tutorialDirector_ && tutorialDirector_->IsCinematicPlaying()) &&
        !(controlsGuideOverlay_ && controlsGuideOverlay_->IsActive());
}

void TutorialScene::Update(float deltaTime) {
    auto closePromptVideo = [this]() {
        // シーンの案内を隠すフレームで、準備中の動画も無効にします。
        if (tutorialDirector_) {
            tutorialDirector_->UpdatePromptVideo(0.0f, false);
        }
    };

    // 途中ムービーや操作案内も、全体スキップの確認を開いている間は一時停止する。
    if (UpdateSkipUi()) {
        closePromptVideo();
        return;
    }
    // ゲート演出が時間を引き受ける間は、案内を隠し、通常のゲーム更新を行いません。
    if (GimmickStageGate::UpdateSceneEntry(*this, deltaTime)) {
        closePromptVideo();
        HideExitGuide();
        // ゲート演出に切り替わっても、保存の表示が存在する場合は進める。
        if (saveIndicatorOverlay_) saveIndicatorOverlay_->Update(deltaTime);
        UpdateUi();
        return;
    }
    RetryTutorialCompletionSave(deltaTime);

    // ゴール後は保存通知の時計だけ進め、シーン側の時間を止める。
    if (isGoal_) {
        closePromptVideo();
        // 保存完了後に確認入力が成立したフレームはステージ選択へ移る。
        if (UpdateGoalSaveAndReturn(deltaTime)) {
            return;
        }
        deltaTime = 0.0f;
    }

    // 操作ガイドが入力を受け持ったフレームは、保存通知の表示だけを進めます。
    if (HandleControlsGuideOverlay(deltaTime)) {
        closePromptVideo();
        HideExitGuide();
        // 操作案内の表示でも、保存通知が存在する場合は更新する。
        if (saveIndicatorOverlay_) {
            saveIndicatorOverlay_->Update(deltaTime);
        }

        return;
    }

    // 完了保存で出口が開いた後だけ入力を受け、このフレームの通常ジャンプを止める。
    if (!isGoal_ && inputManager_ && GimmickStageGate::UpdateSceneEntryInput(*this, *inputManager_) ==
        GimmickStageGate::EntryInputResult::kTransitionStarted) {
        closePromptVideo();
        HideExitGuide();
        UpdateUi();
        return;
    }

    // ゴール前のフレームだけ、経過秒数をプレイ記録に足す。
    if (!isGoal_) {
        GameDataManager::GetInstance()->AdvancePlayTime(deltaTime);
    }

    // 描画のポストエフェクトとライトを更新し、現在の投影に合わせる。
    engine::PostEffect::GetInstance()->Update(deltaTime);
    engine::Camera* activeCamera = engine::CameraManager::GetInstance()->GetActiveCamera();

    // 投影を取得できる場合だけ、画面効果の深度逆変換へ渡す。
    if (activeCamera) {
        engine::PostEffect::GetInstance()->GetParams()->projectionInverse = engine::Math::Inverse(activeCamera->GetProjectionMatrix());
    }

    static engine::Math sMath;
    engine::LightEditor::GetInstance()->Update();

    engine::Camera* camera = engine::CameraManager::GetInstance()->GetMainCamera();

    lockOnSystem_->Update(objectManager_->GetObjects(), camera, player_, deltaTime);
    engine::CameraEditor::GetInstance()->Update(player_, lockOnSystem_->IsLockingOn());

    engine::Object3D* target = lockOnSystem_->GetTarget();

    // ロックオン先の当たり判定中心を投影し、奥行きに応じて印の大きさを変えます。
    if (target && lockOnSystem_->IsLockingOn()) {
        isDrawLockOn_ = true;
        engine::Aabb aabb = target->GetAabb();

        engine::Vector3 targetCenter;
        targetCenter.x = (aabb.min.x + aabb.max.x) * 0.5f;
        targetCenter.y = (aabb.min.y + aabb.max.y) * 0.5f;
        targetCenter.z = (aabb.min.z + aabb.max.z) * 0.5f;

        engine::Matrix4x4 viewProj = sMath.Multiply(camera->GetViewMatrix(), camera->GetProjectionMatrix());
        float w = targetCenter.x * viewProj.m[0][3] + targetCenter.y * viewProj.m[1][3] +
                  targetCenter.z * viewProj.m[2][3] + viewProj.m[3][3];

        // 透視除算の分母が正で十分大きい場合だけ、対象を画面へ投影する。
        if (w > 0.001f) {
            engine::Vector3 ndc;
            ndc.x = (targetCenter.x * viewProj.m[0][0] + targetCenter.y * viewProj.m[1][0] +
                     targetCenter.z * viewProj.m[2][0] + viewProj.m[3][0]) /
                    w;
            ndc.y = (targetCenter.x * viewProj.m[0][1] + targetCenter.y * viewProj.m[1][1] +
                     targetCenter.z * viewProj.m[2][1] + viewProj.m[3][1]) /
                    w;

            float screenWidth = static_cast<float>(::engine::WinApp::GetClientWidth());
            float screenHeight = static_cast<float>(::engine::WinApp::GetClientHeight());
            float screenX = (ndc.x + 1.0f) * 0.5f * screenWidth;
            float screenY = (1.0f - ndc.y) * 0.5f * screenHeight;

            lockOnSprite_->SetPosition({screenX, screenY});

            float objSizeX = aabb.max.x - aabb.min.x;
            float objSizeY = aabb.max.y - aabb.min.y;
            float objSizeZ = aabb.max.z - aabb.min.z;
            float maxObjSize = std::max({objSizeX, objSizeY, objSizeZ});

            float baseSize = maxObjSize * 25.0f;
            float distanceScale = 20.0f / w;

            float finalSize = baseSize * distanceScale;
            finalSize = std::max(32.0f, std::min(finalSize, 256.0f));

            lockOnSprite_->SetSize({finalSize, finalSize});
            lockOnSprite_->SetRotation(lockOnSprite_->GetRotation() + 2.0f * deltaTime);
            lockOnSprite_->Update();
        // 対象が視点の後ろか投影できないほど近い場合はマーカーを隠す。
        } else {
            isDrawLockOn_ = false;
        }
    // 対象を取得できないかロック中でない場合もマーカーを隠す。
    } else {
        isDrawLockOn_ = false;
    }

    // カメラを通常操作に使えるフレームだけ、ガイド構図へ見回しを渡す。
    playerCameraLook::Update(*camera, *inputManager_, deltaTime, WantsMouseLook());

    engine::ProfilerManager::GetInstance()->SetObjectList(&objectManager_->GetObjects());
    engine::CameraManager::GetInstance()->Update(deltaTime);
    particleSystem_->Update(deltaTime);

    // 現在の対象を通知して手順を進め、以降で配置物とルールの更新を行います。
    if (tutorialDirector_) {
        tutorialDirector_->NotifyLockOnTarget(lockOnSystem_->IsLockingOn() ? lockOnSystem_->GetTarget() : nullptr);
        tutorialDirector_->Update(deltaTime);
        tutorialDirector_->UpdatePromptVideo(deltaTime, !isGoal_);
    }

    objectManager_->Update(deltaTime);

    // ルールが用意できていれば、配置物の更新後に進行判定を動かす。
    if (gameRule_) {
        gameRule_->Update(deltaTime);
    }

    engine::GpuParticleManager::GetInstance()->Update(deltaTime);
    copyStyleHud_.Update(player_, deltaTime);
    healthHud_.Update(player_, deltaTime);

    for (auto& sprite : sprites_) {
        sprite->Update();
    }

    // 保存通知があれば、通常のUI更新でも表示の時計を進める。
    if (saveIndicatorOverlay_) {
        saveIndicatorOverlay_->Update(deltaTime);
    }

    BulletManager::GetInstance()->Update(deltaTime);
    engine::CollisionManager::GetInstance()->Update();
    // 接地・衝突で修正された最新の足元へ追従し、移動に対する一フレームの遅れを作らない。
    UpdateExitGuide(deltaTime);
    UpdateUi();
}

// 出口の手前に留まり、チュートリアル完了の保存が通るまで待つ。
void TutorialScene::RetryTutorialCompletionSave(float deltaTime) {
    // 手順完了後に保存できなければ出口を閉じたまま、一定間隔で再試行する。
    if (!isGoal_ && tutorialDirector_ && tutorialDirector_->IsCompleted() && !goalSavePerformed_) {
        goalSaveRetryTimer_ = (std::max)(0.0f, goalSaveRetryTimer_ - deltaTime);
        // 再試行の残り時間がゼロに達したとき、それまで閉じていた出口の保存を試す。
        if (goalSaveRetryTimer_ <= 0.0f)
            HandleTutorialFlowCompleted();
    }
}

// 保存の再試行を進め、ステージ選択への遷移を要求した場合はtrueを返す。
bool TutorialScene::UpdateGoalSaveAndReturn(float deltaTime) {
    goalSaveRetryTimer_ = (std::max)(0.0f, goalSaveRetryTimer_ - deltaTime);

    // ゴール済みで保存が未完了なら、再試行の待ちが終わった時点で書き込む。
    if (!goalSavePerformed_ && goalSaveRetryTimer_ <= 0.0f) {
        // ステージ番号-1で保存が成功した場合だけ、保存完了の状態にする。
        if (GameDataManager::GetInstance()->CommitStageClear(-1, {})) {
            goalSavePerformed_ = true;
        // 保存に失敗したときは進行を保留し、5秒後へ再試行を予約する。
        } else {
            goalSaveRetryTimer_ = 5.0f;

            // 同じ失敗で毎回通知しないよう、まだ表示していない場合だけダイアログを開く。
            if (!goalSaveErrorShown_) {
                ::MessageBoxW(nullptr, L"セーブに失敗しました。保存先を確認してください。5秒後に再試行します。",
                              L"セーブエラー", MB_OK | MB_ICONERROR);
                goalSaveErrorShown_ = true;
            }
        }
    }

    // エディターでプレビューした表示は、ゴール中も通常の経過秒で進める。
    if (saveIndicatorOverlay_) {
        saveIndicatorOverlay_->Update(deltaTime);
    }

    // 保存に成功していれば、確定入力でステージ選択へ進む。
    if (goalSavePerformed_ &&
        (inputManager_->IsKeyTriggered(DIK_SPACE) || inputManager_->IsGamepadButtonTriggered(XINPUT_GAMEPAD_A))) {
        engine::SceneManager::GetInstance()->ChangeScene("SELECT");
        return true;
    }
    return false;
}

void TutorialScene::Draw() {
    // カメラがプレイヤーに接近したら身体と子パーツを各3Dパスから除き、視界を確保します。
    // チュートリアルは専用の演出パスを持たず、通常モデル→半透明→深度参照表現の順です。
    engine::Camera* camera = engine::CameraManager::GetInstance()->GetActiveCamera();
    const bool isFirstPerson = IsCameraNearViewActor(camera, player_);

    // この描画で使う点光源とスポットライトを一度借り、後続の描画に渡す。
    const auto lighting = engine::SceneLighting::Capture();

    auto& objects = objectManager_->GetObjects();

    // 背景と不透明モデルで深度を確定してから、弾と半透明を描画します。
    BeginWorldObjectDrawing(skybox_.get(), camera);
    GetObject3DCommon()->SetPipelineState(engine::BlendMode::kNone);

    DrawSceneObjectPass(objects, engine::materialRenderPolicy::Pass::kOpaque, lighting,
        player_, isFirstPerson, true, [this](engine::Object3D* object) { return IsVisible(object); });

    // 身体を隠した近距離でも、操作の目印であるフックマーカーは残します。
    if (player_ && player_->GetHookMarker()) {
        lighting.Draw(*player_->GetHookMarker(), &engine::Object3D::Draw);
    }

    DrawEnemyTelegraphs(*this, lighting);
    lighting.Draw(*BulletManager::GetInstance(), &BulletManager::Draw);
    engine::LightEditor::GetInstance()->Draw3D();

    // 半透明は不透明パスから外しておき、地形の後に重ねます。
    DrawSceneObjectPass(objects, engine::materialRenderPolicy::Pass::kTransparent, lighting,
        player_, isFirstPerson, true, {});
    particleSystem_->Draw();

    // 霧と特殊材質は画面色・深度を読むため、通常のObject描画とは分けます。
    DrawLocalFogObjects(objects, player_, isFirstPerson);

    bool hasGpuParticles = !engine::GpuParticleManager::GetInstance()->IsEmpty();
    bool grabUpdated =
        DrawSpecialMaterialObjects(objects, BulletManager::GetInstance(), player_, isFirstPerson);
    // GPU粒子の描画対象がある場合だけ、特殊材質が準備した画面コピーの有無を渡して描く。
    if (hasGpuParticles) {
        DrawGpuParticles(camera, gpuParticleTexHandle_, grabUpdated);
    }
}

void TutorialScene::DrawUi() {
    // 背景Sprite→照準→プレイヤーUI→操作案内→保存通知の順で重ねます。
    // 案内と保存通知はゲーム本体のSpriteより手前に置き、表示中に読めるようにします。
    BeginSpriteDrawing();

    // ムービー中は通常HUDを隠し、導入演出で使えるスキップだけを描く。
    if (tutorialDirector_ && tutorialDirector_->IsCinematicPlaying()) {
        DrawSkipUi();
        return;
    }

    for (auto& sprite : sprites_) {
        // HP部品と動画枠は専用の描画で扱い、読込待ちの動画枠を白く表示しない。
        if (!healthHud_.Owns(sprite.get()) && sprite->GetName() != "tutorial_prompt_video") {
            sprite->Draw();
        }
    }
    healthHud_.Draw();
    // ロックオンが投影可能で照準の実体がある場合に照準を重ねる。
    if (isDrawLockOn_ && lockOnSprite_)
        lockOnSprite_->Draw();
    // プレイヤーが存在する場合は、プレイヤー側にUIの描画機会を渡す。
    if (player_)
        player_->DrawUi();
    // 案内や確認画面の入力を優先する間は、出口のボタンを重ねない。
    if (!isGoal_ && !skipOverlay_.IsOpen() && !(controlsGuideOverlay_ && controlsGuideOverlay_->IsActive())) {
        GimmickStageGate::DrawSceneEntryPrompt(*this, engine::CameraManager::GetInstance()->GetActiveCamera());
    }
    // 動画は課題の案内と一緒に表示し、確認画面や操作ガイドは手前に重ねます。
    if (tutorialDirector_) {
        tutorialDirector_->DrawPromptVideo();
    }

    // 操作案内が開いている間だけ、通常UIより前に重ねる。
    if (controlsGuideOverlay_ && controlsGuideOverlay_->IsActive()) {
        controlsGuideOverlay_->Draw();
    }

    // 保存通知が表示中の場合だけ、最後に重ねて読めるようにする。
    if (saveIndicatorOverlay_ && saveIndicatorOverlay_->IsActive())
        saveIndicatorOverlay_->Draw();

    DrawSkipUi();
}

void TutorialScene::InitializeSkipUi() {
    skipOverlay_.Initialize(*this, "Resources/json/sprite/tutorialSkip.json");
    introMovieSkipOverlay_.Initialize(*this, SkipConfirmationOverlay::kMovieLayoutPath);
}

SkipConfirmationOverlay* TutorialScene::GetActiveSkipOverlay() {
    // 編集中とゴール後には、スキップのボタンも操作も出さない。
    if (!engine::SceneManager::GetInstance()->IsPlaying() || isGoal_ || !inputManager_) {
        return nullptr;
    }

    // 導入ムービーでは全体スキップを隠す。暗転が明けたら演出用のボタンを出す。
    if (tutorialDirector_ && tutorialDirector_->IsCinematicPlaying()) {
        const auto fade = engine::Fade::GetInstance()->GetStatus();
        const bool fadeClear = fade == engine::Fade::Status::kNone || fade == engine::Fade::Status::kFinished;
        return fadeClear && tutorialDirector_->IsIntroCinematicPlaying() ? &introMovieSkipOverlay_ : nullptr;
    }
    return &skipOverlay_;
}

bool TutorialScene::UpdateSkipUi() {
    auto* activeOverlay = GetActiveSkipOverlay();
    // ムービー終了や編集停止で非表示になった確認は、選択状態ごと閉じる。
    if (activeOverlay != &skipOverlay_) {
        skipOverlay_.Close();
    }
    if (activeOverlay != &introMovieSkipOverlay_) {
        introMovieSkipOverlay_.Close();
    }
    if (!activeOverlay) {
        return false;
    }

    // 確定前の操作は確認画面だけで受け取り、通常の更新に決定入力を流さない。
    const auto result = activeOverlay->Update(*inputManager_, GetDebugEditor());
    if (result != SkipConfirmationOverlay::Result::kConfirmed) {
        return result != SkipConfirmationOverlay::Result::kPass;
    }

    // 導入ムービーの確定は、クリアを保存せず移動課題へ引き渡す。
    if (activeOverlay == &introMovieSkipOverlay_) {
        introMovieSkipOverlay_.Close();
        tutorialDirector_->SkipIntroCinematic();
        return true;
    }

    // 全体スキップは完了を保存してからステージ選択へ進む。保存に失敗した場合はその場で再試行できる。
    auto* data = GameDataManager::GetInstance();
    if (!data->IsStageCleared(-1) && !data->CommitStageClear(-1, {})) {
        skipOverlay_.ShowSaveError();
    } else {
        engine::SceneManager::GetInstance()->ChangeScene("SELECT");
    }
    return true;
}

void TutorialScene::DrawSkipUi() {
    // 入力側と同じ条件で、現在使えるボタンと確認画面を描く。
    if (auto* activeOverlay = GetActiveSkipOverlay()) {
        activeOverlay->Draw();
    }
}

void TutorialScene::DrawShadow() {
    // 動的物体の影はObjectManagerに登録された描画対象から作る。
    if (objectManager_)
        objectManager_->DrawShadow();
}

void TutorialScene::UpdateUi() {
    // 専用のUI更新はUpdate内で行うため、共通フックでは追加処理をしない。
}

void TutorialScene::DrawImGui() {
#ifdef USE_IMGUI
    // 開発時だけ進行手順と保存演出を直接確認できるようにする。
    ImGui::Text(ICON_FA_INFO_CIRCLE " Scene: Tutorial");
    ImGui::Separator();

    // 開発画面から選択画面へのボタンを押した場合、直ちに遷移を要求する。
    if (ImGui::Button("Back to SELECT")) {
        engine::SceneManager::GetInstance()->ChangeScene("SELECT");
    }

    // 保存通知が用意され、設定欄も開いている場合は調整画面を描く。
    if (saveIndicatorOverlay_ && ImGui::CollapsingHeader("Save Indicator", ImGuiTreeNodeFlags_DefaultOpen)) {
        saveIndicatorOverlay_->DrawImGui();
    }

    // 手順管理が用意され、進行タブを開いた場合は達成状態の調整を委譲する。
    if (tutorialDirector_ && ImGui::CollapsingHeader("Tutorial Flow", ImGuiTreeNodeFlags_DefaultOpen)) {
        tutorialDirector_->DrawImGui();
    }

    // 出口案内の項目を開いた場合だけ、矢印の設定を描く。
    if (ImGui::CollapsingHeader("出口への矢印", ImGuiTreeNodeFlags_DefaultOpen)) {
        exitGuide_.DrawImGui(kExitGuideSettings);
        ImGui::TextDisabled("最後の移動課題 reach_exit_gate で表示します。");
    }

    ImGui::Separator();
    ImGui::TextDisabled("※この項目は TutorialScene::DrawImGui() で編集可能です");
#endif
}

void TutorialScene::StartBridgeDropMovie() {
    // 橋の演出開始を固定の手順IDへ変換し、進行管理に委ねる。
    if (tutorialDirector_) {
        tutorialDirector_->JumpToStep("path_reveal");
    }
}

bool TutorialScene::HandleControlsGuideOverlay(float deltaTime) {
    // 操作案内を開いている間は通常ゲーム更新を止め、案内への入力を優先する。
    if (controlsGuideOverlay_ && controlsGuideOverlay_->IsActive()) {
        controlsGuideOverlay_->SetPlayer(player_);
        controlsGuideOverlay_->Update(deltaTime);
        return true;
    }

    // ガイドを開く入力がなければ、このフレームを通常更新に返す。
    if (!IsControlsGuideOpenTriggered()) {
        return false;
    }

    // 案内の実体がある場合は、現在のプレイヤーを渡して表示を有効にする。
    if (controlsGuideOverlay_) {
        controlsGuideOverlay_->SetPlayer(player_);
        controlsGuideOverlay_->SetActive(true);
    }

    // 進行管理がある場合は、操作案内を開く課題へ通知する。
    if (tutorialDirector_) {
        tutorialDirector_->NotifyControlsGuideOpened();
    }

    return true;
}

bool TutorialScene::IsControlsGuideOpenTriggered() const {
    // エディターがキー入力を受け取っている間は案内を開かない。
    // 入力基盤の未初期化時とゴール後は、案内を開かない。
    if (!inputManager_ || isGoal_) {
        return false;
    }

#ifdef USE_IMGUI
    ImGuiIO& io = ImGui::GetIO();

    // ImGuiがキーボードや文字入力を使っている場合は、ページを開くキーを奪わない。
    if (io.WantCaptureKeyboard || io.WantTextInput) {
        return false;
    }
#endif

    return inputManager_->IsKeyTriggered(DIK_TAB) || inputManager_->IsGamepadButtonTriggered(XINPUT_GAMEPAD_BACK);
}

// 案内の調整値を読み込み、描画用モデルを非表示でシーンへ登録する。
void TutorialScene::InitializeExitGuide() {
    exitGuide_.Initialize({});
    exitGuide_.LoadSettings(kExitGuideSettings);
    exitGuideRequested_ = false;
    auto arrow = std::make_unique<engine::Object3D>();
    arrow->Initialize(GetObject3DCommon());
    arrow->SetModel(kExitGuideModel);
    arrow->SetName(kExitGuideName);
    // 実行中に作る案内をシーン保存へ混ぜず、衝突・影にも参加させない。
    arrow->SetEditorInternal(true);
    arrow->SetCollisionAttribute(0);
    arrow->SetCollisionMask(0);
    arrow->SetCastShadow(false);
    arrow->SetEnableLighting(true);
    arrow->SetEmissive(1.15f);
    arrow->SetIsVisible(false);
    AddObjectImmediate(std::move(arrow));
}

void TutorialScene::HideExitGuide() {
    // シーンに案内の実体が残っている場合だけ、表示を消す。
    if (auto* arrow = objectManager_ ? FindExitGuideArrow(*this) : nullptr)
        exitGuide_.Hide(*arrow);
}

void TutorialScene::UpdateExitGuide(float deltaTime) {
    auto* arrow = FindExitGuideArrow(*this);
    // シーンから案内の表示物を取得できなければ、追従の更新は不要。
    if (!arrow)
        return;
    auto* target = tutorialDirector_ ? tutorialDirector_->GetDirectionGuideTarget() : nullptr;
    const bool alive = player_ && player_->GetParameters() && player_->GetParameters()->hp > 0.0f;
    // 手順が誘導先を指定し、生存して動ける場面に限って矢印を出します。
    const bool requested = target && alive && !isGoal_ && !player_->IsCinematicLocked();
    // 誘導条件を満たさなくなったら表示を消し、次回の開始で状態を初期化できるようにする。
    if (!requested) {
        exitGuide_.Hide(*arrow);
        exitGuideRequested_ = false;
        return;
    }
    if (!std::isfinite(deltaTime) || deltaTime <= 0.0f) {
        // Editor停止中は非表示にし、到着済みの状態は維持する。
        exitGuide_.Hide(*arrow);
        return;
    }
    // 誘導開始時にだけ到着状態をリセットし、その後はプレイヤーの足元へ追従させます。
    if (!exitGuideRequested_) {
        exitGuide_.Reset();
        exitGuideRequested_ = true;
    }
    auto anchor = player_->GetWorldPosition();
    // ワールド境界箱の下端を矢印の基準にし、プレイヤー原点や形態の違いで足元から浮くのを防ぐ。
    anchor.y = player_->GetModelWorldAabb().min.y;
    exitGuide_.Update(*arrow, anchor, target->GetWorldPosition(), deltaTime);
}

void TutorialScene::HandleTutorialFlowCompleted() {
    // 進行達成による保存をゴール接触時の保存と重複させない。
    if (goalSavePerformed_) {
        return;
    }

    // 保存に成功した場合だけ出口を通れるようにし、失敗時は閉じたまま再試行を予約します。
    // チュートリアルはステージ番号-1で保存する。終了時にスターコインは加算しない。
    // クリアの書き込みに成功したときだけ、出口を開けて重複保存を防ぐ。
    if (GameDataManager::GetInstance()->CommitStageClear(-1, {})) {
        // 進行管理がある場合は、保存後に出口の通行許可を渡す。
        if (tutorialDirector_)
            tutorialDirector_->SetCompletionGateEnabled(true);
        engine::DebugConsole::GetInstance()->AddLog("Tutorial flow completed. Exit gate unlocked.");
        goalSavePerformed_ = true;
    // 保存できない場合は、出口を閉じて再試行を予約する。
    } else {
        // 進行管理がある場合は、まだクリア扱いで出口を通過できないようにする。
        if (tutorialDirector_)
            tutorialDirector_->SetCompletionGateEnabled(false);
        goalSaveRetryTimer_ = 5.0f;

        // 最初の失敗だけ通知し、次の再試行でも同じ警告を続けて出さない。
        if (!goalSaveErrorShown_) {
            ::MessageBoxW(nullptr, L"セーブに失敗しました。保存先を確認してください。ゴールで再試行します。",
                          L"セーブエラー", MB_OK | MB_ICONERROR);
            goalSaveErrorShown_ = true;
        }
    }
}

// 現在の描画カメラで、対象の境界が視錐台に入るかを共通処理へ問い合わせる。
bool TutorialScene::IsVisible(engine::Object3D* obj) {
    return IsSceneObjectVisibleByFrustum(obj, engine::CameraManager::GetInstance()->GetActiveCamera());
}
