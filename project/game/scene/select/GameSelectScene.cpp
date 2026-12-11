#define NOMINMAX
#include "game/scene/select/GameSelectScene.h"
#include "Easing.h"
#include "engine/system/scene/SceneEngineIncludes.h"
#include "engine/graphics/3d/light/SceneLighting.h"
#include "game/scene/GameSceneDrawing.h"
#include "game/ui/PauseMenuOverlay.h"
#include "game/ui/SettingsMenuOverlay.h"
#include "ScenePreloader.h"

#include <algorithm>
#include <cmath>
#include "ParticleCommon.h"
#include "Player.h"
#include "Skybox.h"
#include "Text.h"
#include "imgui.h"
#include <game/system/rules/EventManager.h>
#include "DebugConsole.h"
#include <cassert>
#include "game/system/combat/BulletManager.h"
#include "MoveStrategy3D.h"
#include "MoveStrategy2D.h"
#include "game/system/scene/LevelLoader.h"
#include "game/system/combat/LockOnSystem.h"
#include "game/system/rules/GameRule.h"
#include "game/system/scene/ObjectManager.h"
#include "MeshEffectManager.h"
#include "VfxSequencer.h"
#include "WinApp.h"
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
#include "game/system/settings/GameAudioSettings.h"
#include "game/scene/PlayerCameraLook.h"
#include "GimmickStageGate.h"
#include "CollisionConfig.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <cstdint>
#include <sstream>

#include "game/scene/select/GameSelectScene.Internal.h"
using namespace stageSelectDetail;

namespace {
constexpr size_t kWorldLayoutObjectsPerFrame = 12;
constexpr size_t kWorldLayoutLoadingUnits = 6; // 広場の配置生成は複数フレームにまたがるため、他の段階より広く取る。
} // namespace

// ステージ選択のゲート表示は保存済み進行を基準に決めます。入場操作と解放演出を同じフレームで競合させません。

GameSelectScene::GameSelectScene() {
    // 共有システムの初期化は先読み段階まで遅らせる。
}

GameSelectScene::~GameSelectScene() {
    // シーン固有のリソース解放は Finalize にまとめる。
}

engine::SceneLoadManifest GameSelectScene::BuildAsyncLoadManifest() const {
    // ゲート名とスターを先読みし、入場時の画像読み込み停止を避ける。
    engine::SceneLoadManifest manifest;
    manifest.AddObjectLayout(HasSceneAssetContext() && !GetSceneLoadContext().objectLayoutPath.empty()
                                 ? GetSceneLoadContext().objectLayoutPath
                                 : "Resources/json/3Dobject/stageSelect.json");
    manifest.AddSpriteLayout(HasSceneAssetContext() && !GetSceneLoadContext().spriteLayoutPath.empty()
                                 ? GetSceneLoadContext().spriteLayoutPath
                                 : "Resources/json/sprite/stageSelect_sprite.json");
    manifest.AddTexture("Resources/sprite/common/circle2.png");
    manifest.AddTexture("Resources/sprite/common/white.png");
    manifest.AddTexture("Resources/sprite/ui/hud/lockOn.png");
    manifest.AddTexture("Resources/sprite/ui/stage_select/stage1_gate_name.png");
    manifest.AddTexture("Resources/sprite/ui/stage_select/stage2_gate_name.png");
    manifest.AddTexture("Resources/sprite/ui/stage_select/stage3_gate_name.png");
    manifest.AddTexture("Resources/sprite/ui/stage_select/tutorial_gate_name.png");
    manifest.AddSpriteLayout(GimmickStageGate::kEntryPromptLayout);
    manifest.AddTexture("Resources/sprite/ui/hud/stage_star_filled.png");
    manifest.AddTexture("Resources/sprite/ui/hud/stage_star_empty.png");
    manifest.AddTexture(GetSceneLoadContext().skyboxPath.empty() ? "Resources/output_skybox.dds"
                                                                 : GetSceneLoadContext().skyboxPath);
    return manifest;
}

void GameSelectScene::Initialize() {
    // 同期初期化でも段階ロードと同じ順序を使用する。
    BeginLoadingInitialize();

    // 通常の同期初期化では、段階ロードを呼び出し内で完了させます。
    while (!InitializeLoadingStep()) {
    }
}

void GameSelectScene::BeginLoadingInitialize() {
    // 同じシーンを再初期化する場合も、配置の読み込みを先頭から始める。
    levelLoader_.reset();
    loadingInitializePhase_ = LoadingPhase::kProgressAndInput;
    loadingInitializeCompletedUnits_ = 0;
    loadingInitializeTotalUnits_ = 8 + kWorldLayoutLoadingUnits;
}

bool GameSelectScene::InitializeLoadingStep() {
    // リソース生成を段階に分け、先読み時に一フレームへ集中させない。
    auto completeUnit = [this](size_t units = 1) { loadingInitializeCompletedUnits_ += units; };

    switch (loadingInitializePhase_) {
    // 最初の段階で進行データと入力を準備し、前回の演出の状態をリセットします。
    case LoadingPhase::kProgressAndInput:
        inputManager_ = engine::InputManager::GetInstance();
        LOG("Game Select Initialized!");
        StageManager::GetInstance()->Initialize();
        // 最後に入ったステージを初期選択にする。ゲートの実体は配置を読んだ後に確認する。
        selectedStageIndex_ = StageManager::GetInstance()->GetCurrentStageIndex();
        // 保存中の選択番号がステージ一覧外なら、初期ステージを候補にします。
        if (selectedStageIndex_ < 0 ||
            selectedStageIndex_ >= static_cast<std::int32_t>(StageManager::GetInstance()->GetStages().size())) {
            selectedStageIndex_ = 0;
        }

        // 再入場時に前回のゲート操作や演出の参照を持ち越さないよう、選択以外の進行状態を戻す。
        previousSelectedStageIndex_ = -1;
        stageDecisionCooldown_ = 0.0f;
        isChangingStage_ = false;
        crownCountPresentationActive_ = false;
        crownCountPresentationImpactDone_ = false;
        crownCountPresentationStageIndex_ = -1;
        crownCountPresentationFrom_ = 0;
        crownCountPresentationTo_ = 0;
        crownCountPresentationTimer_ = 0.0f;
        crownCountPresentationParticleTimer_ = 0.0f;
        gateReturnPresentationActive_ = false;
        gateReturnPresentationTimer_ = 0.0f;
        gateReturnStageIndex_ = -1;
        gateReturnTargetGate_ = nullptr;
        pendingStageClearRewardPresentation_ = {};
        loadingInitializePhase_ = LoadingPhase::kSceneSystems;
        completeUnit();
        return false;

    case LoadingPhase::kSceneSystems:
        // 配置を読む前に、カメラ入力とパーティクル、ステージ選択のルールを準備する。
        engine::CameraManager::GetInstance()->Initialize();
        engine::CameraManager::GetInstance()->SetInputManager(inputManager_);
        particleSystem_ = std::make_unique<engine::ParticleSystem>();
        particleSystem_->Initialize(GetParticleCommon(), "Resources/sprite/common/circle2.png");
        engine::ParticleManager::GetInstance()->Initialize(particleSystem_.get());
        gameRule_ = std::make_unique<GameRule>();
        gameRule_->Initialize(this);
        engine::LightEditor::GetInstance()->SetObject3DCommon(GetObject3DCommon());
        loadingInitializePhase_ = LoadingPhase::kCombatSystems;
        completeUnit();
        return false;

    case LoadingPhase::kCombatSystems: {
        // 配置とゲート判定に使う管理クラスを作り、ロックオンと案内の描画部品も確保する。
        objectManager_ = std::make_unique<ObjectManager>();
        lockOnSystem_ = std::make_unique<LockOnSystem>();
        lockOnSystem_->Initialize(inputManager_);
        const uint32_t lockOnTex = engine::TextureManager::GetInstance()->Load("Resources/sprite/ui/hud/lockOn.png");
        lockOnSprite_ = std::make_unique<engine::Sprite>();
        lockOnSprite_->Initialize(GetSpriteCommon(), lockOnTex);
        lockOnSprite_->SetAnchorPoint({0.5f, 0.5f});
        lockOnSprite_->SetSize({64.0f, 64.0f});
        BulletManager::GetInstance()->Initialize(GetObject3DCommon(), engine::CollisionManager::GetInstance());
        loadingInitializePhase_ = LoadingPhase::kGpuParticles;
        completeUnit();
        return false;
    }

    case LoadingPhase::kGpuParticles:
        // GPU 側を初期化してから、鍵とゲートで使用するプリセットを先読みする。
        PrepareGpuParticles();
        engine::GpuParticleManager::GetInstance()->PreloadPresetSystems(
            {kCrownRewardParticlePreset, kCrownRewardAfterglowParticlePreset, kGateEntryCoreParticlePreset,
             kGateEntrySparkParticlePreset});
        gpuParticleTexHandle_ = engine::TextureManager::GetInstance()->Load("Resources/sprite/common/white.png");
        loadingInitializePhase_ = LoadingPhase::kSkybox;
        completeUnit();
        return false;

    case LoadingPhase::kSkybox:
        // このシーンの空の設定を優先し、個別指定がなければ既定の DDS を使う。
        skyboxTextureHandle_ =
            engine::TextureManager::GetInstance()->Load(ResolveSceneSkyboxPath("Resources/output_skybox.dds"));
        skybox_ = std::make_unique<engine::Skybox>();
        skybox_->Initialize(GetObject3DCommon(), skyboxTextureHandle_);
        loadingInitializePhase_ = LoadingPhase::kWorldLayout;
        completeUnit();
        return false;

    case LoadingPhase::kWorldLayout:
        // 最初のフレームは読み込み一覧だけを準備し、次のフレームから同じローダーで生成を進める。
        if (!levelLoader_) {
            levelLoader_ = std::make_unique<LevelLoader>();
            levelLoader_->BeginObjectLayoutLoad(this, "Resources/json/3Dobject/stageSelect.json");
            return false;
        }

        // 配置と親子参照が揃うまで、地面の判定やゲートの確認を後回しにする。
        if (!levelLoader_->ContinueObjectLayoutLoad(this, kWorldLayoutObjectsPerFrame)) {
            return false;
        }

        // 編集用ステージなど、セレクトに入口がない番号で戻った場合は最初のゲートへ選択を戻す。
        if (!FindStageGateByIndex(selectedStageIndex_)) {
            selectedStageIndex_ = 0;
        }

        // 足場と外周は配置から作り、通常更新ではゲートや報酬の表示だけを切り替える。
        InitializeStageTerrain();

        // 旧配置から読み込んだ中央の王冠の常時エフェクトも解除する。
        if (auto* crown = FindObjectByName("StageSelect_CrownCore")) {
            crown->RemoveParticleEmitterComponent();
            crown->RemoveMeshEffectComponent();
        }

        // 旧形式のSceneでPlayerが静的保存されていても、床との衝突解決対象に戻します。
        if (player_) {
            player_->SetStatic(false);
        }

        loadingInitializePhase_ = LoadingPhase::kHudAndMenus;
        completeUnit(kWorldLayoutLoadingUnits);
        return false;

    case LoadingPhase::kHudAndMenus:
        // HUD の元になる Sprite 配置を読み込み、実行時に使用する部品を紐づける。
        levelLoader_->LoadSpriteLayout(this, "Resources/json/sprite/stageSelect_sprite.json");
        // 旧レイアウトに保存された固定案内の部品も実行時の一覧から除く。
        std::erase_if(sprites_, [](const auto& sprite) {
            return sprite && sprite->GetName().starts_with("stage_gate_info_");
        });
        InitializeStageSelectHUD();
        InitializeStageGateNameLabels();
        LoadStageGateNameSettings();
        // ステージ選択用ポーズ画面と、そこから開く共通設定画面を準備する。
        pauseMenuOverlay_ = std::make_unique<PauseMenuOverlay>();
        pauseMenuOverlay_->Initialize(GetSpriteCommon(), "Resources/json/sprite/selectPauseMenu.json",
                                      PauseMenuOverlay::Mode::kStageSelect);
        settingsOverlay_ = std::make_unique<SettingsMenuOverlay>();
        settingsOverlay_->Initialize(GetSpriteCommon());
        loadingInitializePhase_ = LoadingPhase::kCamera;
        completeUnit();
        return false;

    case LoadingPhase::kCamera:
        // カメラ編集データを初期化し、配置に対応する保存済みカメラを適用する。
        engine::CameraEditor::GetInstance()->Initialize();
        engine::CameraEditor::GetInstance()->LoadFile(ResolveSceneCameraPath("game_camera.json"));
        loadingInitializePhase_ = LoadingPhase::kPendingPresentations;
        completeUnit();
        return false;

    // 最後に保存データから出迎えと報酬の要求を取り出し、必要なゲート表示を設定します。
    case LoadingPhase::kPendingPresentations: {
        auto* gameData = GameDataManager::GetInstance();
        // クリア報酬を受け取り、帰還演出がなければ続けて報酬演出を始める。
        pendingStageClearRewardPresentation_ = gameData->ConsumeStageClearRewardPresentation();
        const bool startedReturnPresentation =
            StartStageReturnPresentation(gameData->ConsumeStageSelectReturnPresentation());
        // 帰還演出が始まらなかった場合は、保留した報酬演出をすぐに試して要求を消費します。
        if (!startedReturnPresentation) {
            StartStageClearRewardPresentation(pendingStageClearRewardPresentation_);
            pendingStageClearRewardPresentation_ = {};
        }

        ApplyStageGateStates();
        UpdateStageSelectDecorations(0.0f);
        loadingInitializePhase_ = LoadingPhase::kComplete;
        completeUnit();
        return true;
    }

    // 全段階を終えた後に呼ばれた場合は、追加ロードをせず完了を返します。
    case LoadingPhase::kComplete:
        return true;
    }
    return true;
}

float GameSelectScene::GetLoadingInitializeProgress() const {
    // 段階ロード未開始時は進捗を待つ必要がないため、完了として返す。
    if (loadingInitializeTotalUnits_ == 0) {
        return 1.0f;
    }

    // 配置の分割生成中だけ、ローダーの完了割合を配置工程の作業量へ換算して加える。
    const float worldLayoutUnits = loadingInitializePhase_ == LoadingPhase::kWorldLayout && levelLoader_
        ? levelLoader_->GetObjectLayoutLoadProgress() * static_cast<float>(kWorldLayoutLoadingUnits)
        : 0.0f;
    const float completedUnits = static_cast<float>(loadingInitializeCompletedUnits_) + worldLayoutUnits;
    return std::clamp(completedUnits / static_cast<float>(loadingInitializeTotalUnits_), 0.0f, 1.0f);
}

void GameSelectScene::OnActivated() {
    // 共有ライト状態は先読み中ではなく、ステージセレクトが有効になった時点で適用する。
    engine::LightManager::GetInstance()->LoadState(ResolveSceneLightPath("Resources/json/light/stageSelect.json"));
    engine::BaseScene::OnActivated();
}

void GameSelectScene::Finalize() {
    // シーンをまたいで入場演出や画面の帯が残らないよう解除する。
    gateEntryPresentation_.Reset();
    ResetGateCinematicBars();
    GimmickStageGate::ResetSceneEntries(*this);
    // 共有カメラへ広場の見回し角度を持ち越さない。
    if (auto* camera = engine::CameraManager::GetInstance()->GetMainCamera()) {
        camera->ResetGuidedPeek();
    }
    // 共有マネージャーのシーン固有状態を消してから所有リソースを解放する。
    engine::MeshEffectManager::GetInstance()->Clear();
    engine::VfxSequencer::ClearOneShots();
    engine::GpuParticleManager::GetInstance()->ClearSceneRuntime();
    engine::CollisionManager::GetInstance()->ClearObjects();
    BulletManager::GetInstance()->Finalize();
    particleSystem_.reset();
    sprites_.clear();
    stageGateNameLabels_.clear();
    stageGateStarIcons_.clear();

    // 両オーバーレイに終了処理を通してから、シーンのオブジェクト管理を破棄する。
    // 設定ツールが作成済みなら、その終了処理を呼んでから破棄します。
    if (settingsOverlay_) {
        settingsOverlay_->Finalize();
        settingsOverlay_.reset();
    }

    // ポーズ画面が作成済みなら、同様に終了処理を済ませます。
    if (pauseMenuOverlay_) {
        pauseMenuOverlay_->Finalize();
        pauseMenuOverlay_.reset();
    }

    objectManager_.reset();
    lockOnSystem_.reset();
}

bool GameSelectScene::WantsMouseLook() const {
    // ステージ選択は移動できる3Dシーン。ポーズとゲートでカメラを預ける間は視点入力を受け付けない。
    return player_ && !player_->IsCinematicLocked() && !gateEntryCinematicActive_ &&
        !gateReturnPresentationActive_ &&
        !(pauseMenuOverlay_ && pauseMenuOverlay_->IsActive());
}

void GameSelectScene::Update(float deltaTime) {
    // 編集モードへ戻ったらゲート演出の対象と遷移予約を破棄し、帯表示を片付ける。
    if (gateEntryCinematicActive_ && !engine::SceneManager::GetInstance()->IsPlaying()) {
        gateEntryPresentation_.Reset();
        gateEntryCinematicActive_ = false;
        gateEntryTargetGate_ = nullptr;
        isChangingStage_ = false;
        ResetGateCinematicBars();
    }
    engine::Camera* camera = engine::CameraManager::GetInstance()->GetMainCamera();

    // ゲート進入やポーズが処理を引き受けている間は、広場の見回しを終了する。
    if (GimmickStageGate::UpdateSceneEntry(*this, deltaTime) || HandlePauseOverlay(deltaTime)) {
        if (camera) camera->ResetGuidedPeek();
        return;
    }

    GameDataManager::GetInstance()->AdvancePlayTime(deltaTime);

    // 演出のポスト効果を進め、現在描画に使う視点があれば逆投影行列を反映します。
    engine::PostEffect::GetInstance()->Update(deltaTime);
    engine::Camera* activeCamera = engine::CameraManager::GetInstance()->GetActiveCamera();

    // アクティブカメラがある場合に、深度を復元するポスト効果の投影データを更新します。
    if (activeCamera) {
        engine::PostEffect::GetInstance()->GetParams()->projectionInverse = engine::Math::Inverse(activeCamera->GetProjectionMatrix());
    }

    engine::LightEditor::GetInstance()->Update();

    // 通常カメラを更新する前に、現在のロックオン対象を評価します。
    lockOnSystem_->Update(objectManager_->GetObjects(), camera, player_, deltaTime);

    engine::CameraEditor::GetInstance()->Update(player_, lockOnSystem_->IsLockingOn());

    // ロックオンアイコン更新
    engine::Object3D* target = lockOnSystem_->GetTarget();

    // 対象が取得でき、ロックオンが有効な場合に画面上の照準位置を求めます。
    if (target && lockOnSystem_->IsLockingOn()) {
        isDrawLockOn_ = true;
        const engine::Aabb aabb = target->GetAabb();
        const engine::Vector3 targetCenter = (aabb.min + aabb.max) * 0.5f;
        const auto projection = ProjectSceneHudPoint(*camera, targetCenter);

        // ステージ選択ではカメラ前方の点を使い、画面端の切り取りは描画に任せる。
        if (projection) {
            const float screenWidth = static_cast<float>(::engine::WinApp::GetClientWidth());
            const float screenHeight = static_cast<float>(::engine::WinApp::GetClientHeight());
            lockOnSprite_->SetPosition(projection->ToPixels(screenWidth, screenHeight));

            // 対象の大きさと奥行きからアイコンを拡縮し、近すぎても遠すぎても視認できる範囲に収める。
            float objSizeX = aabb.max.x - aabb.min.x;
            float objSizeY = aabb.max.y - aabb.min.y;
            float objSizeZ = aabb.max.z - aabb.min.z;
            float maxObjSize = std::max({objSizeX, objSizeY, objSizeZ});

            float baseSize = maxObjSize * 25.0f;
            float distanceScale = 20.0f / projection->clipW;
            float finalSize = std::max(32.0f, std::min(baseSize * distanceScale, 256.0f));

            lockOnSprite_->SetSize({finalSize, finalSize});
            lockOnSprite_->SetRotation(lockOnSprite_->GetRotation() + 2.0f * deltaTime);
            lockOnSprite_->Update();
        // 透視除算の分母が閾値以下なら、手前に描けない対象として照準を隠します。
        } else {
            isDrawLockOn_ = false;
        }
    // ロック対象を取得できないか、ロックオンが解除された場合も照準を隠します。
    } else {
        isDrawLockOn_ = false;
    }

    // 広場が操作を受け付ける間だけ、通常構図に見回しを重ねる。
    playerCameraLook::Update(*camera, *inputManager_, deltaTime, WantsMouseLook());

    // 入場または帰還の演出が進行している場合に、その演出の時間と姿勢を先に更新します。
    if (gateEntryCinematicActive_) {
        UpdateGateEntryCinematic(deltaTime);
    }

    // ゲートからの帰還演出が進行中なら、通常カメラやワールドの更新前に時刻を進めます。
    if (gateReturnPresentationActive_) {
        UpdateStageReturnPresentation(deltaTime);
    }

    engine::CameraManager::GetInstance()->Update(deltaTime);
    particleSystem_->Update(deltaTime);
    UpdateStageGateSelection(deltaTime);
    objectManager_->Update(deltaTime);

    // ワールド更新後の戻り位置をカメラへ反映する。時刻は0秒更新で据え置き、演出を二度進めない。
    if (gateReturnPresentationActive_) {
        UpdateStageReturnPresentation(0.0f);
        engine::CameraManager::GetInstance()->Update(0.0f);
    }

    engine::GpuParticleManager::GetInstance()->Update(deltaTime);

    for (auto& sprite : sprites_)
        sprite->Update();
    BulletManager::GetInstance()->Update(deltaTime);
    engine::CollisionManager::GetInstance()->Update();
    UpdateUi();
    UpdateStageGateNameLabels();
    UpdateGateCinematicBars(deltaTime);

    // アニメーションの確認用キューブが存在するときだけ、その時間を進めます。
    if (animatedCube_)
        animatedCube_->Update(deltaTime);
}

bool GameSelectScene::HandlePauseOverlay(float deltaTime) {
    // 入場・帰還・報酬が進行している間の新規ポーズを防ぎ、ImGui の文字入力も奪わない。
    // 設定画面が開いている間は設定を更新し、通常のゲーム更新を抑止します。
    if (settingsOverlay_ && settingsOverlay_->IsActive()) {
        settingsOverlay_->Update(deltaTime);
        return true;
    }

    // ポーズ画面が開いている間は、その操作の結果だけを処理します。
    if (pauseMenuOverlay_ && pauseMenuOverlay_->IsActive()) {
        const auto action = pauseMenuOverlay_->Update(deltaTime);

        // 設定とタイトルへの操作は共有し、背面のステージ選択には入力を渡さない。
        if (HandleSharedPauseAction(action, *pauseMenuOverlay_, settingsOverlay_.get())) {
            return true;
        }

        // 選択画面から再開する場合は、ポーズを閉じて次のフレームに操作を戻す。
        if (action == PauseMenuOverlay::Action::kResume) {
            pauseMenuOverlay_->SetActive(false);
        }

        return true;
    }

    // 入力を捕捉できない場合やステージ遷移・各種演出が進行中の場合は、新規ポーズを受け付けません。
    if (!inputManager_ || isChangingStage_ || gateEntryCinematicActive_ || gateReturnPresentationActive_ ||
        crownCountPresentationActive_) {
        return false;
    }
#ifdef USE_IMGUI
    ImGuiIO& io = ImGui::GetIO();

    // ImGuiがキーを捕捉しているか文字入力中なら、同じ入力でポーズを開きません。
    if (io.WantCaptureKeyboard || io.WantTextInput) {
        return false;
    }
#endif
    // キーボードのTabかゲームパッドのStartが押されたフレームにポーズを開きます。
    if (inputManager_->IsKeyTriggered(DIK_TAB) ||
        inputManager_->IsGamepadButtonTriggered(XINPUT_GAMEPAD_START)) {
        pauseMenuOverlay_->SetActive(true);
        return true;
    }

    return false;
}

void GameSelectScene::Draw() {
    // ゲートとプレイヤーを通常の3Dパスに描き、半透明・霧・特殊材質を後段へ回します。
    // 各パスで近距離のプレイヤーと子パーツを同じ条件で除外します。
    engine::Camera* camera = engine::CameraManager::GetInstance()->GetActiveCamera();
    const bool isFirstPerson = IsCameraNearViewActor(camera, player_);

    // この描画で使う点光源とスポットライトを一度借り、後続の描画に渡す。
    const auto lighting = engine::SceneLighting::Capture();

    BeginWorldObjectDrawing(skybox_.get(), camera);

    auto& objects = objectManager_->GetObjects();

    // 背景の後で不透明物の深度を先に決め、霧と特殊材質はここでは描きません。
    DrawSceneObjectPass(objects, engine::materialRenderPolicy::Pass::kOpaque, lighting,
        player_, isFirstPerson, true, [](engine::Object3D* object) { return object->GetIsVisible(); });

    // 確認用のアニメーション実体がある場合だけ、同じライトで描きます。
    if (animatedCube_) {
        lighting.Draw(*animatedCube_, &engine::Object3D::Draw);
    }

    // ゲート等の不透明物が済んでから、弾・予兆・編集用3Dガイドを描きます。
    DrawEnemyTelegraphs(*this, lighting);
    lighting.Draw(*BulletManager::GetInstance(), &BulletManager::Draw);
    engine::LightEditor::GetInstance()->Draw3D();

    // 半透明と通常粒子は不透明物の後に重ねます。
    DrawSceneObjectPass(objects, engine::materialRenderPolicy::Pass::kTransparent, lighting,
        player_, isFirstPerson, true, [](engine::Object3D* object) { return object->GetIsVisible(); });
    particleSystem_->Draw();

    // 霧の後、GrabTextureと深度を使う材質を描きます。GPU粒子はその画面コピーを再利用します。
    DrawLocalFogObjects(objects, player_, isFirstPerson);

    const bool grabUpdated =
        DrawSpecialMaterialObjects(objects, BulletManager::GetInstance(), player_, isFirstPerson);

    DrawGpuParticles(camera, gpuParticleTexHandle_, grabUpdated);
}

void GameSelectScene::DrawUi() {
    // ゲートの名札と収集済みスターは、3Dの投影後に画面座標へ重ねます。
    // 操作Spriteと照準の後、設定画面をポーズより前面に出します。
    BeginSpriteDrawing();

    // ゲート入退場と解放演出は、黒帯が閉じ終わるまで通常の案内を隠します。
    if (gateCinematicBarOverrideActive_) {
        return;
    }

    for (auto& sprite : sprites_)
        sprite->Draw();
    for (auto& label : stageGateNameLabels_) {
        // JSON に名札のないステージのスロットは空なので、描画対象から除きます。
        if (label) {
            label->Draw();
        }
    }

    for (auto& stars : stageGateStarIcons_) {
        for (auto& star : stars) {
            // 画像を用意した星だけを描き、未配置のスロットを飛ばします。
            if (star) {
                star->Draw();
            }
        }
    }

    // メニューと報酬演出の間は前の入場案内を描かない。
    if (!crownCountPresentationActive_ && !(settingsOverlay_ && settingsOverlay_->IsActive()) &&
        !(pauseMenuOverlay_ && pauseMenuOverlay_->IsActive())) {
        GimmickStageGate::DrawSceneEntryPrompt(*this, engine::CameraManager::GetInstance()->GetActiveCamera());
    }

    // 照準を描く条件を満たし、照準の画像が用意されている場合に重ねます。
    if (isDrawLockOn_ && lockOnSprite_)
        lockOnSprite_->Draw();
    // 設定画面が開いていれば、ポーズより前にそちらの表示を優先します。
    if (settingsOverlay_ && settingsOverlay_->IsActive()) {
        settingsOverlay_->Draw();
    // 設定画面が閉じていてポーズが開いている場合に、ポーズ画面を描きます。
    } else if (pauseMenuOverlay_ && pauseMenuOverlay_->IsActive()) {
        pauseMenuOverlay_->Draw();
    }
}

void GameSelectScene::DrawShadow() {
    // 配置オブジェクトのうち、影を落とす対象の選別は ObjectManager に委ねる。
    // オブジェクト管理を使用できる場合に、影を描く対象の選別を委ねます。
    if (objectManager_)
        objectManager_->DrawShadow();
}

void GameSelectScene::DrawImGui() {
    // ゲート名札の調整と入場演出の確認を提供する。
#ifdef USE_IMGUI
    ImGui::Text("ステージセレクト設定");
    ImGui::Separator();

    // 名札はその場で調整し、保存ボタンを押したときだけ設定ファイルへ書き出します。
    if (ImGui::CollapsingHeader("ゲート名札")) {
        ImGui::DragFloat("完全表示する距離 (m)", &gateNameShowDistance_, 0.5f, 5.0f, 150.0f);
        ImGui::DragFloat("フェード幅 (m)", &gateNameFadeDistance_, 0.5f, 1.0f, 40.0f);
        ImGui::DragFloat("ゲート上の余白 (m)", &gateNameHeightOffset_, 0.1f, 0.0f, 10.0f);
        ImGui::TextDisabled("近くでも表示し、指定距離より遠くでフェードアウトします。");
        // 保存ボタンを押したときにだけ現在の名札設定を書き出し、成否を表示します。
        if (ImGui::Button("名札の表示設定を保存")) {
            engine::DebugConsole::GetInstance()->AddLog(SaveStageGateNameSettings()
                ? "ゲート名札の表示設定を保存しました。" : "ゲート名札の表示設定を保存できませんでした。");
        }
    }

    // ゲート演出のデバッグ欄を展開した場合に、最寄りのゲートと試せる操作を表示します。
    if (ImGui::CollapsingHeader("ゲート演出デバッグ", ImGuiTreeNodeFlags_DefaultOpen)) {
        // 現在のプレイヤー位置から突入先を選び、他の演出と競合しないか確認します。
        float nearestDistance = std::numeric_limits<float>::max();
        engine::Object3D* nearestGate = FindNearestStageGate(&nearestDistance);
        const std::int32_t nearestGateStageIndex = GetStageGateIndex(nearestGate);
        const auto& stages = StageManager::GetInstance()->GetStages();
        const bool hasValidGate = player_ && nearestGate && nearestGateStageIndex >= 0 &&
                                  nearestGateStageIndex < static_cast<std::int32_t>(stages.size());
        const bool canPlayDebug = hasValidGate && !gateEntryCinematicActive_ && !gateReturnPresentationActive_ &&
                                  !crownCountPresentationActive_;

        // キーとボタンを同じ操作へ集約し、通常の接近と押下を待たず演出だけ試せるようにする。
        if (hasValidGate) {
            ImGui::Text("対象ゲート: Stage %d", nearestGateStageIndex + 1);
            ImGui::Text("プレイヤーからの距離: %.2f", nearestDistance);
            ImGui::TextDisabled("接近と押下を待たず、同じゲート突入演出を強制再生します。");
        // 有効なゲートが見つからない場合は、強制再生の対象が無いことを案内します。
        } else {
            ImGui::TextDisabled("対象ゲート: なし");
            ImGui::TextDisabled("プレイヤーまたはステージゲートが見つからないため再生できません。");
        }

        ImGui::TextDisabled("ショートカット: G キー");

        const auto playDebugGateEntry = [&]() {
            selectedStageIndex_ = nearestGateStageIndex;
            StageManager::GetInstance()->SetCurrentStage(selectedStageIndex_);
            engine::DebugConsole::GetInstance()->AddLog("Stage Select: debug gate entry cinematic.");
            StartGateEntryCinematic(selectedStageIndex_);
        };

        // テキスト入力中の G キーを、突入ショートカットとして拾わないようにします。
        const bool shortcutPressed =
            canPlayDebug && !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_G, false);

        // 入力条件を満たしたGキーなら、ボタンと同じ演出開始処理を呼びます。
        if (shortcutPressed) {
            playDebugGateEntry();
        }

        // 対象が不適切か別演出中なら、ボタンを表示したまま入力だけ止めます。
        if (!canPlayDebug) {
            ImGui::BeginDisabled();
        }

        // 強制再生ボタンが押された場合は、選択を最寄りゲートへ移してから演出を始めます。
        if (ImGui::Button("最寄りゲートで突入演出を強制再生", ImVec2(-1.0f, 34.0f))) {
            playDebugGateEntry();
        }

        // ボタンを無効化した場合にだけ、その無効化スコープを閉じます。
        if (!canPlayDebug) {
            ImGui::EndDisabled();
        }

        // 入場演出がアクティブなら、専用演出の再生中表示を出します。
        if (gateEntryCinematicActive_) {
            ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.25f, 1.0f), "ゲート突入演出を再生中です。");
        }
    }

#endif
}

void GameSelectScene::UpdateStageGateSelection(float deltaTime) {
    // 報酬・帰還・入場の演出中はゲートの進入入力を受け付けない。
    stageSelectTime_ += deltaTime;

    // 入場の再受付待ちが残っている場合に、フレームの経過秒を差し引きます。
    if (stageDecisionCooldown_ > 0.0f) {
        stageDecisionCooldown_ -= deltaTime;
        // 差し引いた値が負になったらゼロに揃え、以降は受付可能とします。
        if (stageDecisionCooldown_ < 0.0f)
            stageDecisionCooldown_ = 0.0f;
    }

    // 報酬演出の進行を確定してから、ゲートの進入入力を受け付けるか決める。
    UpdateStageClearRewardPresentation(deltaTime);

    const bool blocksGateSelection = gateEntryCinematicActive_ || gateReturnPresentationActive_ ||
                                     crownCountPresentationActive_;

    engine::Object3D* entryGate = nullptr;
    // 演出中は新しい入口を選び直さず、演出が指定したゲートの見た目を維持する。
    if (!blocksGateSelection) {
        entryGate = UpdateNearestGateSelection();
    }

    ApplyStageGateStates();
    UpdateStageSelectDecorations(deltaTime);

    // 演出中も表示は更新するが、選択ログと新しい入場要求は発行しない。
    if (blocksGateSelection) {
        return;
    }

    // 同じゲートに近付いたままのフレームで、選択ログを繰り返さない。
    if (selectedStageIndex_ != previousSelectedStageIndex_) {
        const auto& stages = StageManager::GetInstance()->GetStages();

        // 選択先がステージ一覧にある場合だけ、名前をログへ記録する。
        if (selectedStageIndex_ >= 0 && selectedStageIndex_ < static_cast<std::int32_t>(stages.size())) {
            const StageData& stage = stages[selectedStageIndex_];
            engine::DebugConsole::GetInstance()->AddLog("Stage Select: " + stage.name);
        }

        previousSelectedStageIndex_ = selectedStageIndex_;
    }

    // 近くで押された入口だけ決定する。チュートリアルへの口はゲート側が直接開始する。
    if (inputManager_ && GimmickStageGate::UpdateSceneEntryInput(
            *this, *inputManager_, stageDecisionCooldown_ <= 0.0f ? entryGate : nullptr) ==
        GimmickStageGate::EntryInputResult::kSelectedStage) {
        EnterSelectedStage();
    }
}

engine::Object3D* GameSelectScene::UpdateNearestGateSelection() {
    float nearestDistance = std::numeric_limits<float>::max();
    engine::Object3D* nearestGate = FindNearestStageGate(&nearestDistance);

    // 選択半径の外からは選択中のステージを切り替えない。
    if (!nearestGate || !(nearestDistance <= gateSelectRadius_)) {
        return nullptr;
    }

    const std::int32_t stageIndex = GetStageGateIndex(nearestGate);

    // 有効なステージ番号を持つゲートだけを選択へ反映する。
    if (stageIndex < 0 || stageIndex >= static_cast<std::int32_t>(StageManager::GetInstance()->GetStages().size())) {
        return nullptr;
    }

    // 選択と入場判定が同じゲートを参照するよう、番号と実体を揃える。
    selectedStageIndex_ = stageIndex;
    return nearestGate;
}

void GameSelectScene::ApplyStageGateStates() {
    // 配置済みの入口を使える状態にし、選択とクリア表示を更新する。
    if (!objectManager_) {
        return;
    }

    // チュートリアルのクリア記録は通常ステージと別の -1。入口も同じ青い状態へ反映します。
    if (auto* tutorialGate = dynamic_cast<GimmickStageGate*>(FindObjectByName("TutorialArrivalGate"))) {
        const bool tutorialCleared = GameDataManager::GetInstance()->IsStageCleared(-1);
        tutorialGate->SetGateState(false, true, tutorialCleared);
        tutorialGate->SetGateActivation(1.0f);
    }

    float pulse = (std::sin(stageSelectTime_ * 5.0f) + 1.0f) * 0.5f;

    for (auto& object : objectManager_->GetObjects()) {
        // 無効な参照やゲート以外の配置には、ステージの表示と判定を適用しません。
        if (!object || !IsStageGateObject(object.get())) {
            continue;
        }

        auto* gate = dynamic_cast<GimmickStageGate*>(object.get());
        std::int32_t stageIndex = GetStageGateIndex(object.get());

        // 番号がステージ定義の範囲外なら、進行データに対応付けられないため飛ばします。
        if (stageIndex < 0 || stageIndex >= static_cast<std::int32_t>(StageManager::GetInstance()->GetStages().size())) {
            continue;
        }

        const bool cleared = GameDataManager::GetInstance()->IsStageCleared(stageIndex);
        bool selected = stageIndex == selectedStageIndex_;
        float gateActivation = 0.0f;

        // プレイヤーがいる場合は、水平距離から通常時のゲートの発光量を求めます。
        if (player_) {
            const engine::Vector3 playerPos = player_->GetWorldPosition();
            const engine::Vector3 gatePos = object->GetWorldPosition();
            const float dx = gatePos.x - playerPos.x;
            const float dz = gatePos.z - playerPos.z;
            const float distance = std::sqrt(dx * dx + dz * dz);
            const float nearRadius = gateSelectRadius_ * 0.55f;
            const float wakeRadius = gateSelectRadius_ * 1.55f;
            gateActivation =
                1.0f - engine::Math::Clamp((distance - nearRadius) / std::max(wakeRadius - nearRadius, 0.001f), 0.0f, 1.0f);
            gateActivation = engine::Easing::SmoothStep(gateActivation);
        }

        // 現在の入場または帰還演出が指定した門は、距離の結果にかかわらず最大の活性にします。
        if ((gateEntryCinematicActive_ && object.get() == gateEntryTargetGate_) ||
            (gateReturnPresentationActive_ && object.get() == gateReturnTargetGate_)) {
            gateActivation = 1.0f;
            selected = true;
        }

        // 専用クラスのゲートには、種類ごとの表示とコライダー制御を任せます。
        if (gate) {
            gate->SetGateState(selected, true, cleared);
            gate->SetGateActivation(gateActivation);
            continue;
        }

        // 汎用の旧ゲートもコライダーを取り付け、選択とクリア状態から色を決める。
        object->SetIsVisible(true);
        object->SetCollisionAttribute(engine::collisionCategories::Get("trigger"));
        object->SetCollisionMask(engine::collisionCategories::Get("player"));
        object->SetColliderType(engine::ColliderType::kSphere);
        object->SetCollisionRadius(gateSelectRadius_ * 0.55f);
        object->SetColor(GetStageGateModelColor(selected, cleared));
        object->SetEmissive(GetStageGateModelEmissive(selected, cleared, pulse));
    }
}

void GameSelectScene::RefreshProgressDisplays() {
    // セーブ編集中は時間を進めず、変更された記録だけを表示に反映する。
    ApplyStageGateStates();
    UpdateStageSelectDecorations(0.0f);
    UpdateUi();
    UpdateStageGateNameLabels();
}

engine::Object3D* GameSelectScene::FindObjectByName(const std::string& name) const {
    // 配置 JSON で名前を変更した演出部品は見つからないものとして扱う。
    // シーンの配置を管理する一覧が無い場合は名前で探せません。
    if (!objectManager_) {
        return nullptr;
    }

    for (const auto& object : objectManager_->GetObjects()) {
        // 指定の名前と一致した有効なオブジェクトを見つけたら、その実体を返します。
        if (object && object->GetName() == name) {
            return object.get();
        }
    }

    return nullptr;
}

engine::Vector3 GameSelectScene::GetStageNodePosition(std::int32_t stageIndex) const {
    // 実際に配置したゲート位置を優先し、未配置時だけ旧レイアウトの座標を使う。
    if (objectManager_) {
        for (const auto& object : objectManager_->GetObjects()) {
            // ステージ番号が一致する有効なゲートの実位置を優先して返します。
            if (object && IsStageGateObject(object.get()) && GetStageGateIndex(object.get()) == stageIndex) {
                return object->GetWorldPosition();
            }
        }
    }

    static const engine::Vector3 kFallbackPositions[] = {
        {-8.0f, 1.4f, 3.0f},
        {0.0f, 1.4f, -4.2f},
        {8.0f, 1.4f, 3.0f},
    };

    constexpr std::int32_t kFallbackCount = static_cast<std::int32_t>(sizeof(kFallbackPositions) / sizeof(kFallbackPositions[0]));

    // 固定の代替座標が定義された番号であれば、その位置を使います。
    if (stageIndex >= 0 && stageIndex < kFallbackCount) {
        return kFallbackPositions[stageIndex];
    }

    return {0.0f, 1.4f, 0.0f};
}

void GameSelectScene::EnterSelectedStage() {
    // 二重入場を防ぎ、進行記録と選択ステージを確定してから入場演出を始める。
    if (isChangingStage_ || stageDecisionCooldown_ > 0.0f) {
        return;
    }

    const auto& stages = StageManager::GetInstance()->GetStages();

    // ステージ番号が一覧外なら、遷移先を指定できないため入場しません。
    if (selectedStageIndex_ < 0 || selectedStageIndex_ >= static_cast<std::int32_t>(stages.size())) {
        return;
    }

    const StageData& stage = stages[selectedStageIndex_];

    StageManager::GetInstance()->SetCurrentStage(selectedStageIndex_);
    engine::DebugConsole::GetInstance()->AddLog("Stage Select: enter " + stage.name);
    StartGateEntryCinematic(selectedStageIndex_);
}

bool GameSelectScene::IsStageGateObject(const engine::Object3D* object) const {
    // 新しい Gimmick 型と旧レイアウトの名前・モデル名の両方をゲートとして認識する。
    // 実体が無い場合はゲートとみなしません。
    if (!object) {
        return false;
    }

    // 専用のゲート型の場合は、ステージセレクトでの入口モードかを調べます。
    if (const auto* gate = dynamic_cast<const GimmickStageGate*>(object)) {
        return gate->IsStageSelectNodeMode();
    }

    // 旧配置でギミック種がStageGateなら、選択用の動作モードか判定します。
    if (object->GetGimmickType() == "StageGate") {
        // 旧データの個体パラメーターが無ければ、選択用のゲートとして扱います。
        if (!object->GetParameters().has_value()) {
            return true;
        }

        return object->GetParameters()->actionMode == 0;
    }

    const std::string& modelName = object->GetModelName();
    const std::string& objectName = object->GetName();
    return modelName.find("portal_gate") != std::string::npos ||
           modelName.find("portal_surface") != std::string::npos ||
           objectName.find("portal_gate") != std::string::npos ||
           objectName.find("portal_surface") != std::string::npos || objectName.find("StageGate") != std::string::npos;
}


std::int32_t GameSelectScene::GetStageGateIndex(const engine::Object3D* object) const {
    // 新型は専用フィールド、旧型は汎用 TargetID からステージ番号を読む。
    // 参照が無効なら、選択可能なステージ番号が無いことを -1 で返します。
    if (!object) {
        return -1;
    }

    // 専用型の実体であれば、通常のイベント対象番号ではなくステージ専用番号を返します。
    if (const auto* gate = dynamic_cast<const GimmickStageGate*>(object)) {
        return gate->GetStageIndex();
    }

    return object->GetTargetId();
}

engine::Object3D* GameSelectScene::FindStageGateByIndex(std::int32_t stageIndex) const {
    // 入場や帰還で使うゲートを、配置済みのステージ番号から探す。
    // 配置の管理一覧が無ければ、ステージ番号から実体を特定できません。
    if (!objectManager_) {
        return nullptr;
    }

    for (const auto& object : objectManager_->GetObjects()) {
        // 配置が無いかゲート以外なら、ステージ番号を調べません。
        if (!object || !IsStageGateObject(object.get())) {
            continue;
        }

        // 要求番号に対応するゲートを見つけた時点で、そのポインターを返します。
        if (GetStageGateIndex(object.get()) == stageIndex) {
            return object.get();
        }
    }

    return nullptr;
}

engine::Object3D* GameSelectScene::FindNearestStageGate(float* outDistance) const {
    // 高低差ではなく水平距離で選び、画面上の近いゲートと選択を合わせる。
    // 距離の出力先が渡された場合は、見つからなかったときに使う最大値で初期化します。
    if (outDistance) {
        *outDistance = std::numeric_limits<float>::max();
    }

    // 配置の管理かプレイヤーが無ければ、距離を比べるための情報がありません。
    if (!objectManager_ || !player_) {
        return nullptr;
    }

    const engine::Vector3 playerPos = player_->GetWorldPosition();
    engine::Object3D* nearestGate = nullptr;
    float nearestDistanceSq = std::numeric_limits<float>::max();

    for (const auto& object : objectManager_->GetObjects()) {
        // 有効な選択用ゲート以外は距離の比較から外します。
        if (!object || !IsStageGateObject(object.get())) {
            continue;
        }

        // 有効なステージを持たない負の番号は、最近傍の候補にしません。
        if (GetStageGateIndex(object.get()) < 0) {
            continue;
        }

        const engine::Vector3 gatePos = object->GetWorldPosition();
        float dx = gatePos.x - playerPos.x;
        float dz = gatePos.z - playerPos.z;
        float distanceSq = dx * dx + dz * dz;

        // 既知の最小水平距離より近い場合にだけ、最近傍を差し替えます。
        if (distanceSq < nearestDistanceSq) {
            nearestDistanceSq = distanceSq;
            nearestGate = object.get();
        }
    }

    // 距離を要求され、最近傍が見つかった場合に、二乗値からワールド単位の距離を返します。
    if (outDistance && nearestGate) {
        *outDistance = std::sqrt(nearestDistanceSq);
    }

    return nearestGate;
}
