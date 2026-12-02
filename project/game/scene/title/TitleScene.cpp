#include <cstdint>
#include "game/ui/MenuControls.h"
#include "Easing.h"
#include "TitlePresentationSettings.h"
#include <numbers>
#define NOMINMAX
#include "game/scene/title/TitleScene.h"
#include "engine/system/scene/SceneEngineIncludes.h"
#include "Camera.h"
#include "ParticleCommon.h"
#include "Player.h"
#include "Skybox.h"
#include "game/ui/SettingsMenuOverlay.h"
#include "engine/graphics/3d/light/SceneLighting.h"
#include "game/scene/GameSceneDrawing.h"
#include "ScenePreloader.h"
#include "engine/system/scene/LoadingProfiler.h"
#include "imgui.h"
#include "DebugConsole.h"
#include "game/system/combat/BulletManager.h"
#include "game/system/scene/LevelLoader.h"
#include "game/system/rules/GameRule.h"
#include "engine/editor/graphics/camera/CameraEditor.h"
#include "LightEditor.h"
#include "ParticleManager.h"
#include "GpuParticleManager.h"
#include "game/system/progress/GameDataManager.h"
#include "WinApp.h"
#include "Fade.h"

#include <algorithm>
#include <cmath>

namespace {
// 配置が省略されたSpriteを許容し、見つかった部品だけ可視性を揃える。
void SetSaveUiVisible(engine::Sprite* sprite, bool visible) {
    if (sprite) sprite->SetVisible(visible);
}

void SetSaveUiAppearance(engine::Sprite* sprite, bool visible, const engine::Vector4& color) {
    // 部品がある場合だけ可視性と色を反映する。省略されたレイアウトでも共通で呼べる。
    if (!sprite) return;
    sprite->SetVisible(visible);
    sprite->SetColor(color);
}

void SetSaveUiPose(engine::Sprite* sprite, bool visible, const engine::Vector2& position, const engine::Vector4& color) {
    // 位置も更新する部品はこの経路を使う。未配置の部品には触れない。
    if (!sprite) return;
    sprite->SetVisible(visible);
    sprite->SetPosition(position);
    sprite->SetColor(color);
}

// 画像を差し替えて使用範囲を更新する。文字素材は余白の除外と必要に応じた倍率補正も行う。
void SetFullSaveUiTexture(engine::Sprite* sprite, uint32_t handle, bool keepTextScale = false) {
    const auto& metadata = engine::TextureManager::GetInstance()->GetMetadata(handle);

    // 文字の表示尺度を維持する指定で画像が変わった場合、元の画像寸法が有効なら新旧の比率で表示寸法を直す。
    if (keepTextScale && sprite->GetTextureHandle() != handle) {
        const auto& previous = engine::TextureManager::GetInstance()->GetMetadata(sprite->GetTextureHandle());

        if (previous.width > 0 && previous.height > 0) {
            const engine::Vector2 size = sprite->GetSize();
            sprite->SetSize({size.x * static_cast<float>(metadata.width) / static_cast<float>(previous.width),
                             size.y * static_cast<float>(metadata.height) / static_cast<float>(previous.height)});
        }
    }

    sprite->SetTextureHandle(handle);

    if (keepTextScale) {
        // 生成文字は上下に大きな透明余白がある。文字部分を使い、縮小表示でも読める大きさにする。
        sprite->SetTextureRect({16.0f, 34.0f},
                               {static_cast<float>(metadata.width) - 32.0f, static_cast<float>(metadata.height) - 68.0f});
    } else {
        // 通常画像は余白の切り抜きを行わず、画像の全範囲を使用する。
        sprite->SetTextureRect({0.0f, 0.0f}, {static_cast<float>(metadata.width), static_cast<float>(metadata.height)});
    }
}

constexpr const char* kTextFile1 = "Resources/sprite/generated/text/text_1_3c19efbf.png";
constexpr const char* kTextFile2 = "Resources/sprite/generated/text/text_2_3d19f152.png";
constexpr const char* kTextFile3 = "Resources/sprite/generated/text/text_3_3e19f2e5.png";
constexpr const char* kTextStartFromBeginning = "Resources/sprite/ui/menu_hints/save_beginning.png";
constexpr const char* kTextDeleteFile = "Resources/sprite/generated/text/text_text_1f05b6eb.png";
constexpr const char* kTextDeleteQuestion = "Resources/sprite/ui/title/save_delete_question.png";
constexpr const char* kTextYes = "Resources/sprite/generated/text/text_text_a214f5c6.png";
constexpr const char* kTextBack = "Resources/sprite/generated/text/text_text_70188c3d.png";
constexpr const char* kTextPlayTime = "Resources/sprite/generated/text/text_text_46271c76.png";
constexpr const char* kCrownIcon = "Resources/sprite/ui/title/crown_progress_icon.png";
constexpr const char* kStarIcon = "Resources/sprite/ui/hud/stage_star_filled.png";
constexpr const char* kLivesLabel = "Resources/sprite/ui/title/save_lives_label.png";
constexpr const char* kXIcon = "Resources/sprite/ui/hud/xUi.png";
constexpr const char* kWhite = "Resources/sprite/common/white.png";
constexpr const char* kSaveSlotCard = "ui/title/save_slot_card.png";
constexpr const char* kSaveSlotCardSelected = "ui/title/save_slot_card_selected.png";
constexpr const char* kSaveSlotCardEmpty = "ui/title/save_slot_card_empty.png";
constexpr const char* kSaveDeleteButton = "ui/title/save_delete_button.png";
constexpr const char* kSaveDeleteButtonSelected = "ui/title/save_delete_button_selected.png";
constexpr const char* kTitleHeroSlimeName = "TitleHeroSlime";
constexpr const char* kTitleBackgroundLayoutPath = "Resources/json/3Dobject/titleBackground_object.json";
constexpr const char* kTitleSkyboxPath = "Resources/output_skybox.dds";
constexpr const char* kTitleLightPath = "Resources/json/light/stageSelect.json";
// プロセス内で一度だけ案内する。セーブデータへは保存しない。
bool controllerNoticeCompleted = false;

constexpr const char* kTitleSpriteLayoutPath = "Resources/json/sprite/titleScene.json";
constexpr float kTitleIntroPi = std::numbers::pi_v<float>;
const engine::Vector2 kMenuStartFramePosition = {1536.0f, 712.0f};
const engine::Vector2 kMenuSettingFramePosition = {1536.0f, 818.0f};
const engine::Vector2 kMenuCursorTextureLeftTop = {115.0f, 218.0f};
const engine::Vector2 kMenuCursorTextureSize = {1024.0f, 827.0f};
const engine::Vector3 kTitleHeroDefaultPosition = {0.0f, -0.42f, 5.5f};
const engine::Vector3 kTitleHeroDefaultScale = {3.0f, 3.0f, 3.0f};

const std::array<const char*, 3> kFileTextPaths = {kTextFile1, kTextFile2, kTextFile3};

bool IsFadePlayingForSceneIntro() {
    // シーン遷移のフェード中はタイトル演出の開始時刻を進めない。
    const Fade::Status status = Fade::GetInstance()->GetStatus();
    return status == Fade::Status::kFadeIn || status == Fade::Status::kFadeOut || status == Fade::Status::kIrisIn ||
           status == Fade::Status::kIrisOut;
}

engine::Object3D* FindObjectByName(BaseScene* scene, const std::string& name) {
    // 配置 JSON に主人公がない場合は、呼び出し元が実行時モデルを生成できる。
    if (!scene)
        return nullptr;
    for (auto& object : scene->GetObjects()) {
        if (object && object->GetName() == name) {
            return object.get();
        }
    }

    return nullptr;
}

} // namespace

TitleScene::TitleScene() = default;
TitleScene::~TitleScene() = default;

// タイトル演出、メニュー、セーブ枠選択を順に扱います。選択した枠を確定してからシーン遷移を要求します。

SceneLoadManifest TitleScene::BuildAsyncLoadManifest() const {
    // 保存選択へ入る前に必要な 3D 背景と Sprite レイアウトを先読みする。
    SceneLoadManifest manifest;
    manifest.AddObjectLayout(kTitleBackgroundLayoutPath);
    manifest.AddSpriteLayout(HasSceneAssetContext() && !GetSceneLoadContext().spriteLayoutPath.empty()
                                 ? GetSceneLoadContext().spriteLayoutPath
                                 : kTitleSpriteLayoutPath);
    manifest.AddModel("Characters/slime");
    manifest.AddTexture(kTitleSkyboxPath);
    manifest.includeSharedParticleTextures = false;
    return manifest;
}

void TitleScene::Initialize() {
    StartupProfileScope titleProfile("TitleScene::Initialize");

    // 配置と演出設定を分け、タイトルに入り直すたびに最新の調整値を読み込む。
    presentation_ = std::make_unique<TitlePresentationSettings>(TitlePresentationSettings::Load());

    // --- 1. システム基盤の取得 ---
    inputManager_ = engine::InputManager::GetInstance();

    // --- 2. タイトル演出で使うモデルのプリロード ---
    {
        StartupProfileScope phase("title initial models");
        ModelManager::GetInstance()->LoadModel("Characters/slime");
    }

    LOG("TitleScene Initialized!");

    // CPU先読みと共有描画基盤の準備はSceneManagerが完了させている。
    // ここからはカメラ、発生中の粒子、配置ObjectなどScene固有の状態を用意する。

    // --- 3. シーンで使用するカメラ・粒子の初期化 ---
    CameraManager::GetInstance()->Initialize();
    CameraManager::GetInstance()->SetInputManager(inputManager_);

    // 粒子の発生状態はSceneが所有し、描画基盤だけをエンジンから借りる。
    particleSystem_ = std::make_unique<engine::ParticleSystem>();
    particleSystem_->Initialize(GetParticleCommon(), "Resources/sprite/common/white.png");

    // SkyboxはObject3d共通基盤へ結び付け、背景配置より先に利用可能にします。
    skyboxTextureHandle_ = engine::TextureManager::GetInstance()->Load(kTitleSkyboxPath);
    skybox_ = std::make_unique<Skybox>();
    skybox_->Initialize(GetObject3DCommon(), skyboxTextureHandle_);

    // シングルトンのParticleManagerに今のシーンのシステムを紐づける
    ParticleManager::GetInstance()->Initialize(particleSystem_.get());

    LightEditor::GetInstance()->SetObject3DCommon(GetObject3DCommon());

    // --- 4. サブシステムの生成 ---
    objectManager_ = std::make_unique<ObjectManager>();
    levelLoader_ = std::make_unique<LevelLoader>();
    gameRule_ = std::make_unique<GameRule>();
    gameRule_->Initialize(this);

    BulletManager::GetInstance()->Initialize(GetObject3DCommon(), engine::CollisionManager::GetInstance());

    // --- 6. レイアウトの読み込み (LevelLoaderへ委譲) ---
    // タイトル用の背景配置を読み込む。配置はステージセレクトを元に、道案内の番号を除いたもの。
#ifndef USE_IMGUI
    if (auto data = GetPreparedLoadData()) {
        // タイトルでは操作キャラクターがいない。背景に含まれる当たり判定専用の
        // InvisibleBoxだけをメモリ上で除き、元の配置JSONと編集用ビルドは維持する。
        auto layout = data->jsonDocuments.find(kTitleBackgroundLayoutPath);
        // 先読み済み背景の objects を配列として取得できた場合だけ、別の配列へ選別する。
        if (layout != data->jsonDocuments.end() && layout->second.contains("objects") &&
            layout->second["objects"].is_array()) {
            auto& objects = layout->second["objects"];
            nlohmann::json visibleObjects = nlohmann::json::array();
            for (auto& object : objects) {
                if (object.value("type", std::string{}) != "InvisibleBox") {
                    visibleObjects.push_back(std::move(object));
                }
            }
            objects = std::move(visibleObjects);
        }
    }
#endif

    {
        StartupProfileScope phase("title GPU particle presets");
        PrepareGpuParticles(GpuParticlePresetScope::kPreparedScene);
    }

    // パーティクルの描画用テクスチャを確保してから、配置JSONの実体化へ進みます。
    gpuParticleTexHandle_ = engine::TextureManager::GetInstance()->Load("Resources/sprite/common/white.png");

    {
        StartupProfileScope phase("title object layout");
        levelLoader_->LoadObjectLayout(this, kTitleBackgroundLayoutPath, false);
    }

    {
        StartupProfileScope phase("title sprite layout");
        levelLoader_->LoadSpriteLayout(this, kTitleSpriteLayoutPath);
    }

    // 背景配置を作った後、タイトル固有の光とカメラ設定を適用します。
    engine::LightManager::GetInstance()->LoadState(kTitleLightPath);
    CameraEditor::GetInstance()->Initialize();
    CameraEditor::GetInstance()->LoadFile(ResolveSceneCameraPath("title_camera.json"));
    CameraEditor::GetInstance()->SetMode(CameraEditor::Mode::kGame);

    // JSONから作られたSpriteとヒーローを名前で取得し、後続の演出で操作します。
    titleTextSprite_ = GetSpriteByName("titleText.png");
    startTextSprite_ = GetSpriteByName("gameStartText.png");
    settingTextSprite_ = GetSpriteByName("setting.png");
    titleHeroSlime_ = FindObjectByName(this, kTitleHeroSlimeName);

    // 配置JSONに演出用ヒーローがない場合だけ補い、二重生成を防ぎます。
    if (!titleHeroSlime_) {
        auto hero = std::make_unique<engine::Object3D>();
        hero->Initialize(GetObject3DCommon());
        hero->SetName(kTitleHeroSlimeName);
        hero->SetClassName("Model");
        hero->SetSaveCategory("Object");
        hero->SetModel("Characters/slime");
        hero->SetColor({1.0f, 1.0f, 1.0f, 1.0f});
        hero->SetCollisionAttribute(0);
        hero->SetCollisionMask(0);
        hero->SetTranslate(kTitleHeroDefaultPosition);
        hero->SetScale(kTitleHeroDefaultScale);
        hero->UpdateLocalMatrix();
        hero->UpdateWorldMatrix();
        titleHeroSlime_ = hero.get();
        objectManager_->AddObject(std::move(hero));
    }

    // 初期姿勢を保存し、演出中に動いても戻せる基準とカメラ追従点を作ります。
    if (titleHeroSlime_) {
        titleHeroBasePosition_ = titleHeroSlime_->GetTranslate();
        titleHeroBaseScale_ = titleHeroSlime_->GetScale();
        titleHeroBaseRotation_ = titleHeroSlime_->GetRotation();
        titleHeroBaseCaptured_ = true;

        titleCameraAnchor_ = std::make_unique<engine::Object3D>();
        titleCameraAnchor_->Initialize(GetObject3DCommon());
        titleCameraAnchor_->SetName("TitleCameraAnchor");
        titleCameraAnchor_->SetTranslate(titleHeroBasePosition_);
        titleCameraAnchor_->UpdateLocalMatrix();
        titleCameraAnchor_->UpdateWorldMatrix();
    }

    // 3D演出の時刻を初期化した後、メニューとセーブ選択のUIを組み立てます。
    titleHeroSequenceTime_ = 0.0f;
    titleIntroTime_ = 0.0f;
    titleIntroComplete_ = false;
    InitializeMainMenuUi();

    // メニューの文字は存在するものだけ、位置と拡大の復帰先を保存する。
    if (startTextSprite_) {
        startTextBaseSize_ = startTextSprite_->GetSize();
        startTextBasePosition_ = startTextSprite_->GetPosition();
    }

    if (settingTextSprite_) {
        settingTextBaseSize_ = settingTextSprite_->GetSize();
        settingTextBasePosition_ = settingTextSprite_->GetPosition();
    }

    InitializeTitleLogoUi();
    settingsOverlay_ = std::make_unique<SettingsMenuOverlay>();
    settingsOverlay_->Initialize(GetSpriteCommon());
    InitializeSaveSlotUi();
    UpdateSaveSlotUi(0.0f);
    InitializeControllerNotice();
    SetPreparedLoadData(nullptr);
}

void TitleScene::Finalize() {
    // シーン内の物体や弾が消える前に、衝突管理への登録を解除します。
    engine::CollisionManager::GetInstance()->ClearObjects();
    BulletManager::GetInstance()->Finalize();

    // 衝突の登録を外した後、3D配置と追加生成したタイトルUIの所有物を解放します。
    objectManager_.reset();
    titleUiSprites_.clear();
    // 破棄したUIを指す参照を一括で初期化し、再入場時に新しいレイアウトから結び直します。
    controllerNoticeSprites_.fill(nullptr);
    controllerNoticeActive_ = false;
    saveSlotCards_.fill(nullptr);

    for (auto& frame : saveSlotFrames_) {
        frame.fill(nullptr);
    }

    saveSlotNumberSprites_.fill(nullptr);
    saveSlotFileNameTexts_.fill(nullptr);
    saveSlotStatusTexts_.fill(nullptr);
    saveSlotLifeIcons_.fill(nullptr);
    saveSlotLifeXIcons_.fill(nullptr);

    for (auto& digits : saveSlotLifeDigits_) {
        digits.fill(nullptr);
    }

    saveSlotCrownIcons_.fill(nullptr);
    saveSlotCrownXIcons_.fill(nullptr);

    for (auto& digits : saveSlotCrownDigits_) {
        digits.fill(nullptr);
    }

    saveSlotStarIcons_.fill(nullptr);
    saveSlotStarXIcons_.fill(nullptr);

    for (auto& digits : saveSlotStarDigits_) {
        digits.fill(nullptr);
    }

    saveSlotPlayTimeLabels_.fill(nullptr);

    for (auto& digits : saveSlotPlayTimeDigits_) {
        digits.fill(nullptr);
    }

    saveSelectHeader_ = nullptr;
    saveSelectBackdrop_ = nullptr;
    saveDeleteButtonBack_ = nullptr;
    saveDeleteButtonText_ = nullptr;
    savePromptBubble_ = nullptr;
    saveSelectionGlow_ = nullptr;
    saveHintBackdrop_ = nullptr;
    saveDetailEmptyLabel_ = nullptr;
    saveLaunchLabel_ = nullptr;
    saveDeleteQuestionText_ = nullptr;
    saveConfirmYesText_ = nullptr;
    saveConfirmBackText_ = nullptr;
    titleTextSprite_ = nullptr;
    startTextSprite_ = nullptr;
    settingTextSprite_ = nullptr;
    mainMenuStartFrameSprite_ = nullptr;
    mainMenuSettingFrameSprite_ = nullptr;
    mainMenuArrowSprite_ = nullptr;
    mainMenuCursorSprite_ = nullptr;
    mainMenuPromptSprite_ = nullptr;
    // 背景のモデルとカメラの基準点、ロゴ演出の経過を次のタイトルへ持ち越しません。
    titleHeroSlime_ = nullptr;
    titleCameraAnchor_.reset();
    titleHeroBaseCaptured_ = false;
    titleHeroSequenceTime_ = 0.0f;

    for (auto& glyph : titleLogoGlyphs_) {
        glyph = {};
    }

    titleIntroTime_ = 0.0f;
    titleIntroComplete_ = false;
    settingsOverlay_.reset();
    sprites_.clear();
    skybox_.reset();
    skyboxTextureHandle_ = 0;
    particleSystem_.reset();
}

void TitleScene::Update(float deltaTime) {
    // 設定・メインメニュー・セーブ選択の入力を分けつつ、背景の演出は継続する。
    // フェードやコントローラー案内中はロゴの時間を進めず、表示開始から演出を見せます。
    const float sceneDeltaTime = IsFadePlayingForSceneIntro() ? 0.0f : deltaTime;
    const bool waitingForNotice = UpdateControllerNotice(sceneDeltaTime);
    const float introDeltaTime = waitingForNotice ? 0.0f : sceneDeltaTime;
    titleUiTime_ += introDeltaTime;
    UpdateTitleLogoIntro(introDeltaTime);

    const bool isSettingsOpen = settingsOverlay_ && settingsOverlay_->IsActive();

    // 設定画面へ入力を渡す間、背後のメニューの選択は進めません。
    if (isSettingsOpen) {
        settingsOverlay_->Update(deltaTime);
    } else if (titleMode_ == TitleMode::kMainMenu) {
        // メニュー入力の解禁時刻に達するまでは、背景と描画データのみ更新する。
        if (!titleIntroComplete_) {
            UpdateSaveSlotUi(deltaTime);
            LightEditor::GetInstance()->Update();
            objectManager_->Update(deltaTime);
            UpdateTitleHeroAnimation(introDeltaTime);
            CameraEditor::GetInstance()->Update(titleCameraAnchor_ ? titleCameraAnchor_.get() : titleHeroSlime_, false);
            CameraManager::GetInstance()->Update(deltaTime);
            particleSystem_->Update(deltaTime);

            for (auto& sprite : sprites_) {
                sprite->Update();
            }

            // 配置されたメニュー部品だけを更新し、ロゴ登場中でも非表示状態を描画へ反映する。
            if (mainMenuStartFrameSprite_)
                mainMenuStartFrameSprite_->Update();
            if (mainMenuSettingFrameSprite_)
                mainMenuSettingFrameSprite_->Update();
            if (mainMenuArrowSprite_)
                mainMenuArrowSprite_->Update();
            if (mainMenuCursorSprite_)
                mainMenuCursorSprite_->Update();
            if (mainMenuPromptSprite_)
                mainMenuPromptSprite_->Update();
            for (auto& sprite : titleUiSprites_) {
                sprite->Update();
            }

            BulletManager::GetInstance()->Update(deltaTime);
            engine::CollisionManager::GetInstance()->Update();
            return;
        }

        UpdateMainMenu();
    } else {
        // 設定が閉じていてメインメニューでもなければ、セーブ選択の状態へ入力を渡す。
        UpdateSaveSelect(deltaTime);
    }

    UpdateSaveSlotUi(deltaTime);

    // 入力先がどの画面でも、背景のライト・ヒーロー・視点と粒子の更新を進める。
    LightEditor::GetInstance()->Update();

    // オブジェクト一括更新 (ObjectManagerに委譲)
    objectManager_->Update(deltaTime);
    UpdateTitleHeroAnimation(introDeltaTime);
    CameraEditor::GetInstance()->Update(titleCameraAnchor_ ? titleCameraAnchor_.get() : titleHeroSlime_, false);
    CameraManager::GetInstance()->Update(deltaTime);
    particleSystem_->Update(deltaTime);

    for (auto& sprite : sprites_) {
        sprite->Update();
    }

    // 背景のSpriteに続き、任意配置のメニュー部品と追加生成した部品の描画値も確定する。
    if (mainMenuStartFrameSprite_)
        mainMenuStartFrameSprite_->Update();
    if (mainMenuSettingFrameSprite_)
        mainMenuSettingFrameSprite_->Update();
    if (mainMenuArrowSprite_)
        mainMenuArrowSprite_->Update();
    if (mainMenuCursorSprite_)
        mainMenuCursorSprite_->Update();
    if (mainMenuPromptSprite_)
        mainMenuPromptSprite_->Update();
    for (auto& sprite : titleUiSprites_) {
        sprite->Update();
    }

    // 物体の姿勢と弾を更新してから、そのフレームの衝突を処理する。
    BulletManager::GetInstance()->Update(deltaTime);
    engine::CollisionManager::GetInstance()->Update();
}

void TitleScene::InitializeControllerNotice() {
    // 一度案内を閉じていた場合は、タイトルに戻っても表示し直しません。
    controllerNoticeTime_ = 0.0f;
    controllerNoticeActive_ = !controllerNoticeCompleted;

    // 暗幕を最初に描き、残りの部品を案内として重ねる。
    constexpr std::array names{
        "controllerNoticeBackdrop",
        "controllerNoticeIcon",
        "controllerNoticeText",
        "controllerNoticeKeyboard",
        "controllerNoticeSkip",
    };
    static_assert(names.size() == std::tuple_size_v<decltype(controllerNoticeSprites_)>);
    for (size_t i = 0; i < names.size(); ++i) {
        auto* sprite = GetSpriteByName(names[i]);
        controllerNoticeSprites_[i] = sprite;
        // 配置漏れの部品を記録し、残りの案内部品は初期化する。
        if (!sprite) {
            DebugConsole::GetInstance()->AddLog(std::string("[Title] Missing controller notice sprite: ") + names[i]);
            continue;
        }
        auto color = sprite->GetColor();
        color.w = i == 0 ? 1.0f : 0.0f;
        sprite->SetColor(color);
        sprite->SetVisible(controllerNoticeActive_);
        sprite->Update();
    }
}

bool TitleScene::UpdateControllerNotice(float deltaTime) {
    const auto& settings = presentation_->notice;
    // 案内中はタイトル側の時間を止めるため true を返す。案内が無ければ通常の時計を進められる。
    if (!controllerNoticeActive_)
        return false;

    controllerNoticeTime_ += (std::max)(0.0f, deltaTime);
    // 押下直後だけで閉じ、接続直後の状態や長押しでタイトル決定まで連鎖させない。
    constexpr WORD kSkipButtons = XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_X | XINPUT_GAMEPAD_Y |
                             XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_BACK;
    bool skip = inputManager_->IsMouseButtonTriggered(0) || inputManager_->IsMouseButtonTriggered(1) ||
                inputManager_->IsKeyTriggered(DIK_SPACE) || inputManager_->IsKeyTriggered(DIK_RETURN) ||
                inputManager_->IsKeyTriggered(DIK_ESCAPE);
    for (WORD button = 1; button != 0; button = static_cast<WORD>(button << 1)) {
        if ((kSkipButtons & button) && inputManager_->IsGamepadButtonTriggered(button))
            skip = true;
    }
    // フェードインが終わった後だけスキップを受け、案内を即座に消さずフェードアウトへ進めます。
    if (deltaTime > 0.0f && controllerNoticeTime_ >= settings.fadeInSeconds &&
        controllerNoticeTime_ < settings.holdEndSeconds && skip) {
        controllerNoticeTime_ = settings.holdEndSeconds;
    }

    // 文字とアイコンを先に消し、暗幕はその後で薄くして背景へ切り替えます。
    const float textAlpha = Easing::SmoothStep01(std::clamp(controllerNoticeTime_ / settings.fadeInSeconds, 0.0f, 1.0f)) *
        (1.0f - Easing::SmoothStep01(std::clamp((controllerNoticeTime_ - settings.holdEndSeconds) /
                                             (settings.textOutEndSeconds - settings.holdEndSeconds), 0.0f, 1.0f)));
    const float backdropAlpha = 1.0f - Easing::SmoothStep01(std::clamp(
        (controllerNoticeTime_ - settings.textOutEndSeconds) / (settings.endSeconds - settings.textOutEndSeconds), 0.0f, 1.0f));
    for (size_t i = 0; i < controllerNoticeSprites_.size(); ++i) {
        auto* sprite = controllerNoticeSprites_[i];
        if (!sprite) {
            continue;
        }
        auto color = sprite->GetColor();
        color.w = i == 0 ? backdropAlpha : textAlpha;
        sprite->SetColor(color);
        sprite->SetVisible(controllerNoticeTime_ < settings.endSeconds);
        sprite->Update();
    }
    // 暗幕の消失まで進んだら表示を終了し、このプロセスでは案内済みとする。
    if (controllerNoticeTime_ >= settings.endSeconds) {
        controllerNoticeActive_ = false;
        controllerNoticeCompleted = true;
    }
    // 終了したフレームも待ち、スキップに使った入力をメニューへ渡さない。
    return true;
}

void TitleScene::InitializeTitleLogoUi() {
    const auto& settings = presentation_->logo;
    // JSONの配置を登場アニメーションの基準にする。
    // 一枚絵の旧ロゴがある場合は隠し、文字別の登場表示に切り替える。
    if (titleTextSprite_) {
        titleTextSprite_->SetVisible(false);
    }

    for (size_t i = 0; i < titleLogoGlyphs_.size(); ++i) {
        const std::string name = "titleLogoChar_" + std::to_string(i);
        auto* sprite = GetSpriteByName(name);
        auto& glyph = titleLogoGlyphs_[i];
        glyph.sprite = sprite;
        if (!sprite) {
            DebugConsole::GetInstance()->AddLog("[Title] Missing logo sprite: " + name);
            continue;
        }

        sprite->SetAnchorPoint({0.5f, 0.5f});
        sprite->SetColor({1.0f, 1.0f, 1.0f, 0.0f});
        sprite->SetVisible(false);
        glyph.basePosition = sprite->GetPosition();
        glyph.baseSize = sprite->GetSize();
        glyph.delay = static_cast<float>(i) * settings.glyphIntervalMs / 1000.0f;
    }
}

void TitleScene::InitializeMainMenuUi() {
    // ボタン枠を基準に、文字・カーソルの相対位置を保存する。
    if (startTextSprite_) {
        startTextSprite_->SetAnchorPoint({0.5f, 0.5f});
        SetFullSaveUiTexture(startTextSprite_, engine::Sprite::LoadTexture("ui/menu_hints/title_start.png"));
        startTextSprite_->SetColor({0.41f, 0.91f, 1.0f, 0.0f});
    }

    if (settingTextSprite_) {
        settingTextSprite_->SetAnchorPoint({0.5f, 0.5f});
        SetFullSaveUiTexture(settingTextSprite_, engine::Sprite::LoadTexture("ui/menu_hints/title_setting.png"));
        settingTextSprite_->SetColor({0.62f, 0.74f, 0.82f, 0.0f});
    }

    // 配置名で部品を取得し、レイアウトで部品が省略されていれば既存の残りだけを初期化します。
    mainMenuStartFrameSprite_ = GetSpriteByName("mainMenuStartFrame");
    mainMenuSettingFrameSprite_ = GetSpriteByName("mainMenuSettingFrame");
    mainMenuArrowSprite_ = GetSpriteByName("mainMenuArrow");
    mainMenuCursorSprite_ = GetSpriteByName("mainMenuCursor");
    mainMenuPromptSprite_ = GetSpriteByName("mainMenuPrompt");

    if (mainMenuStartFrameSprite_) {
        mainMenuStartFrameSprite_->SetAnchorPoint({0.5f, 0.5f});
        mainMenuStartFrameSprite_->SetColor({1.0f, 1.0f, 1.0f, 0.0f});
    }

    if (mainMenuSettingFrameSprite_) {
        mainMenuSettingFrameSprite_->SetAnchorPoint({0.5f, 0.5f});
        mainMenuSettingFrameSprite_->SetColor({1.0f, 1.0f, 1.0f, 0.0f});
    }

    if (mainMenuArrowSprite_) {
        mainMenuArrowSprite_->SetAnchorPoint({0.5f, 0.5f});
        mainMenuArrowBaseSize_ = mainMenuArrowSprite_->GetSize();
        mainMenuArrowSprite_->SetColor({1.0f, 1.0f, 1.0f, 0.0f});
    }

    if (mainMenuCursorSprite_) {
        mainMenuCursorSprite_->SetAnchorPoint({0.5f, 0.5f});
        mainMenuCursorBaseSize_ = mainMenuCursorSprite_->GetSize();
        mainMenuCursorSprite_->SetTextureRect(kMenuCursorTextureLeftTop, kMenuCursorTextureSize);
        mainMenuCursorSprite_->SetColor({1.0f, 1.0f, 1.0f, 0.0f});
    }

    if (mainMenuPromptSprite_) {
        mainMenuPromptSprite_->SetAnchorPoint({0.5f, 0.5f});
        mainMenuPromptBasePosition_ = mainMenuPromptSprite_->GetPosition();
        mainMenuPromptBaseSize_ = mainMenuPromptSprite_->GetSize();
        mainMenuPromptSprite_->SetColor({1.0f, 1.0f, 1.0f, 0.0f});
    }

    // 矢印とカーソルは開始枠に対する差を記録し、選択中の枠へ同じ間隔で移せるようにします。
    const engine::Vector2 startFramePosition =
        mainMenuStartFrameSprite_ ? mainMenuStartFrameSprite_->GetPosition() : kMenuStartFramePosition;
    if (mainMenuArrowSprite_) {
        const engine::Vector2 arrowPosition = mainMenuArrowSprite_->GetPosition();
        mainMenuArrowOffset_ = {arrowPosition.x - startFramePosition.x, arrowPosition.y - startFramePosition.y};
    }

    if (mainMenuCursorSprite_) {
        const engine::Vector2 cursorPosition = mainMenuCursorSprite_->GetPosition();
        mainMenuCursorOffset_ = {cursorPosition.x - startFramePosition.x, cursorPosition.y - startFramePosition.y};
    }
}

void TitleScene::UpdateTitleLogoIntro(float deltaTime) {
    const auto& settings = presentation_->logo;
    // 文字ごとの遅延を使い、全体ロゴを一度に表示しない。
    if (titleTextSprite_) {
        titleTextSprite_->SetVisible(false);
    }

    const bool settingsOpen = settingsOverlay_ && settingsOverlay_->IsActive();
    const bool showLogo = titleMode_ == TitleMode::kMainMenu && !settingsOpen;

    // 設定やセーブ選択に移った間はロゴの部品を隠し、登場の時計を止めます。
    if (!showLogo) {
        for (auto& glyph : titleLogoGlyphs_) {
            if (glyph.sprite) {
                glyph.sprite->SetVisible(false);
            }
        }

        return;
    }

    titleIntroTime_ += deltaTime;

    // メニュー入力を解放する時刻は各文字の表示完了と分け、全体の登場時間で判断します。
    if (!titleIntroComplete_) {
        if (titleIntroTime_ >= presentation_->MenuStartSeconds(titleLogoGlyphs_.size())) {
            titleIntroComplete_ = true;
        }
    }

    for (auto& glyph : titleLogoGlyphs_) {
        engine::Sprite* sprite = glyph.sprite;
        if (!sprite)
            continue;

        const float localTime = titleIntroTime_ - glyph.delay;

        // 文字ごとの開始時刻に達するまでは、その文字の描画も姿勢更新も行わない。
        if (localTime < 0.0f) {
            sprite->SetVisible(false);
            continue;
        }

        // 文字ごとの表示開始から、配置位置へ戻る動きと跳ね返り・透明度を計算します。
        const float appearT = std::clamp(localTime / settings.glyphSeconds, 0.0f, 1.0f);
        const float smooth = Easing::SmoothStep01(appearT);
        // 補間の途中だけ正になる半波で文字を縦に伸ばし、最後は位置と倍率を配置値へ戻す。
        const float bounce = std::sin(appearT * kTitleIntroPi) * (1.0f - appearT * settings.bounceDamping);
        const float scaleX = settings.initialScaleX + (1.0f - settings.initialScaleX) * smooth + bounce * settings.bounceScaleX;
        const float scaleY = settings.initialScaleY + (1.0f - settings.initialScaleY) * smooth + bounce * settings.bounceScaleY;
        const float yOffset = (1.0f - smooth) * settings.entryPixels - bounce * settings.bouncePixels;
        // 形の動きとは独立して、各文字の表示開始から指定のフェード時間で不透明にする。
        const float alpha = std::clamp(localTime / settings.fadeSeconds, 0.0f, 1.0f);

        sprite->SetVisible(true);
        sprite->SetPosition({glyph.basePosition.x, glyph.basePosition.y + yOffset});
        sprite->SetSize({glyph.baseSize.x * scaleX, glyph.baseSize.y * scaleY});
        sprite->SetColor({1.0f, 1.0f, 1.0f, alpha});
    }
}

void TitleScene::UpdateTitleHeroAnimation(float deltaTime) {
    const auto& settings = presentation_->hero;
    // 配置済み位置を基準に、待機・巡回・復帰を一つの周期で繰り返す。
    // 参照が未登録なら配置名で再検索し、初めて見つかった時点の姿勢を基準にする。
    if (!titleHeroSlime_) {
        titleHeroSlime_ = FindObjectByName(this, kTitleHeroSlimeName);

        if (titleHeroSlime_ && !titleHeroBaseCaptured_) {
            titleHeroBasePosition_ = titleHeroSlime_->GetTranslate();
            titleHeroBaseScale_ = titleHeroSlime_->GetScale();
            titleHeroBaseRotation_ = titleHeroSlime_->GetRotation();
            titleHeroBaseCaptured_ = true;
        }
    }

    // 演出対象と配置基準の両方が揃ってから、周期でのアニメーションを開始する。
    if (!titleHeroSlime_ || !titleHeroBaseCaptured_) {
        return;
    }

    // 経過を一周期の秒数へ折り返し、毎フレーム元の配置姿勢から計算します。
    titleHeroSequenceTime_ = std::fmod(titleHeroSequenceTime_ + std::max(0.0f, deltaTime), settings.cycleSeconds);
    const float time = titleHeroSequenceTime_;

    engine::Vector3 position = titleHeroBasePosition_;
    engine::Vector3 scale = titleHeroBaseScale_;
    engine::Vector3 rotation = titleHeroBaseRotation_;
    float squash = 0.0f;
    float airborneStretch = 0.0f;

    // 巡回を始めるまでは同じ場所で小さく跳ね、視線と体の揺れだけを加えます。
    if (time < settings.patrolStartSeconds) {
        const float idleCycle = std::fmod(time, settings.idleCycleSeconds);

        // 待機周期のジャンプ区間だけ、位置と姿勢に小さな跳ねを加える。
        if (idleCycle < settings.idleJumpSeconds) {
            const float jumpT = idleCycle / settings.idleJumpSeconds;
            const float jump = std::sin(jumpT * kTitleIntroPi);
            position.y += jump * settings.idleHeight;
            airborneStretch = jump * settings.idleStretch;
            squash = std::sin(std::clamp((jumpT - settings.idleSquashStart) / settings.idleSquashWindow, 0.0f, 1.0f) * kTitleIntroPi) * settings.idleSquash;
        }

        rotation.y += std::sin(time * settings.idleYawRate) * settings.idleYawRadians;
        rotation.z += std::sin(time * settings.idleRollRate) * settings.idleRollRadians;
    } else if (time < settings.patrolEndSeconds) {
        // 巡回中は経路全体の進行率から今の区間を選び、区間の向きへ体を回しながら弾みます。
        const float patrolT =
            std::clamp((time - settings.patrolStartSeconds) / (settings.patrolEndSeconds - settings.patrolStartSeconds), 0.0f, 1.0f);
        const size_t segmentCount = presentation_->patrolOffsets.size() - 1;
        // 経路全体の割合に区間数を掛け、整数部で区間、端数でその区間内の位置を決める。
        const float segmentProgress = patrolT * static_cast<float>(segmentCount);
        const size_t segmentIndex = std::min(static_cast<size_t>(segmentProgress), segmentCount - 1);
        const float localT = segmentProgress - static_cast<float>(segmentIndex);
        const engine::Vector3& fromOffset = presentation_->patrolOffsets[segmentIndex];
        const engine::Vector3& toOffset = presentation_->patrolOffsets[segmentIndex + 1];
        const engine::Vector3 routeOffset = engine::Math::Lerp(fromOffset, toOffset, Easing::SmoothStep01(localT));

        position.x += routeOffset.x;
        position.z += routeOffset.z;

        // 一つの区間で正弦の絶対値を使って二度跳ねる。高さが低いときだけべき乗で押しつぶしを強調する。
        const float hopPhase = localT * kTitleIntroPi * 2.0f;
        const float hop = std::abs(std::sin(hopPhase));
        position.y += hop * settings.patrolHeight;
        airborneStretch = hop * settings.patrolStretch;
        squash = std::pow(1.0f - hop, settings.patrolSquashPower) * settings.patrolSquash;

        const float directionX = toOffset.x - fromOffset.x;
        const float directionZ = toOffset.z - fromOffset.z;
        // XZ平面の進行方向へ向けるため、Zを正面にした角度をラジアンで算出する。
        rotation.y += std::atan2(directionX, directionZ);
        rotation.z += std::sin(hopPhase) * settings.patrolRollRadians;
    } else {
        // 巡回を終えた後は配置位置で小さな跳ねを入れ、次の周期へつなぎます。
        const float settleTime = time - settings.patrolEndSeconds;
        const float settleT = std::clamp(settleTime / settings.settleSeconds, 0.0f, 1.0f);
        const float settleJump = std::sin(settleT * kTitleIntroPi) * (1.0f - settleT * settings.settleDamping);
        position.y += settleJump * settings.settleHeight;
        airborneStretch = settleJump * settings.settleStretch;
        squash = std::sin(std::clamp((settleTime - settings.settleSquashStartSeconds) / settings.settleSquashWindowSeconds, 0.0f, 1.0f) * kTitleIntroPi) * settings.settleSquash;
        rotation.y += std::sin(settleTime * settings.settleYawRate) * settings.settleYawRadians;
        rotation.z += std::sin(settleTime * settings.settleRollRate) * settings.settleRollRadians;
    }

    // 接地時は横へつぶし、空中では縦へ伸ばしてから姿勢と位置を一括で反映します。
    scale.x *= 1.0f + squash - airborneStretch * settings.horizontalStretchLoss;
    scale.y *= 1.0f - squash * settings.verticalSquashLoss + airborneStretch;
    scale.z *= 1.0f + squash - airborneStretch * settings.horizontalStretchLoss;

    titleHeroSlime_->SetIsVisible(true);
    titleHeroSlime_->SetTranslate(position);
    titleHeroSlime_->SetScale(scale);
    titleHeroSlime_->SetRotation(rotation);
    titleHeroSlime_->UpdateLocalMatrix();
    titleHeroSlime_->UpdateWorldMatrix();
}

void TitleScene::UpdateMainMenu() {
    const auto& settings = presentation_->menu;
    // 枠の編集位置に文字とカーソルを追従させ、選択時だけ強調する。
    engine::InputManager* input = engine::InputManager::GetInstance();
    const auto menu = menuControls::Read(menuControls::Screen::kTitle, *input);

    // 上下の選択は端で折り返し、開始と設定の間を循環させます。
    if (menu.up) {
        currentMenuIndex_--;
        if (currentMenuIndex_ < 0)
            currentMenuIndex_ = (std::int32_t)MenuIndex::kMax - 1;
    }

    if (menu.down) {
        currentMenuIndex_++;
        if (currentMenuIndex_ >= (std::int32_t)MenuIndex::kMax)
            currentMenuIndex_ = 0;
    }

    const float pulse = 0.5f + 0.5f * std::sin(titleUiTime_ * settings.pulseRate);
    const float selectedScale = 1.0f + pulse * settings.selectedScaleGain;
    const float menuAlpha =
        std::clamp((titleIntroTime_ - presentation_->MenuStartSeconds(titleLogoGlyphs_.size())) / presentation_->logo.menuFadeSeconds, 0.0f, 1.0f);
    engine::Vector4 normalColor = {0.07f, 0.17f, 0.21f, menuAlpha};
    engine::Vector4 selectColor = normalColor;
    const engine::Vector2 startFramePosition =
        mainMenuStartFrameSprite_ ? mainMenuStartFrameSprite_->GetPosition() : kMenuStartFramePosition;
    const engine::Vector2 settingFramePosition =
        mainMenuSettingFrameSprite_ ? mainMenuSettingFrameSprite_->GetPosition() : kMenuSettingFramePosition;

    if (startTextSprite_) {
        const bool selected = currentMenuIndex_ == (std::int32_t)MenuIndex::kGameStart;

        // エディタでボタンを移動しても文字は常に枠の中心へ追従する。
        startTextSprite_->SetPosition(startFramePosition);
        startTextSprite_->SetColor(selected ? selectColor : normalColor);
        startTextSprite_->SetSize({startTextBaseSize_.x * (selected ? selectedScale : 0.98f),
                                   startTextBaseSize_.y * (selected ? selectedScale : 0.98f)});
    }

    if (settingTextSprite_) {
        const bool selected = currentMenuIndex_ == (std::int32_t)MenuIndex::kSetting;
        settingTextSprite_->SetPosition(settingFramePosition);
        settingTextSprite_->SetColor(selected ? selectColor : normalColor);
        settingTextSprite_->SetSize({settingTextBaseSize_.x * (selected ? selectedScale : 0.98f),
                                     settingTextBaseSize_.y * (selected ? selectedScale : 0.98f)});
    }

    // 選択状態に対応する枠画像を使い、文字と同じフェード時間で表示します。
    const bool startSelected = currentMenuIndex_ == (std::int32_t)MenuIndex::kGameStart;
    const uint32_t selectedFrame = engine::Sprite::LoadTexture("ui/title/title_menu_button_blue.png");
    const uint32_t normalFrame = engine::Sprite::LoadTexture("ui/title/title_menu_button_beige.png");

    if (mainMenuStartFrameSprite_) {
        mainMenuStartFrameSprite_->SetTextureHandle(startSelected ? selectedFrame : normalFrame);
        mainMenuStartFrameSprite_->SetColor({1.0f, 1.0f, 1.0f, (startSelected ? 1.0f : 0.98f) * menuAlpha});
        mainMenuStartFrameSprite_->Update();
    }

    if (mainMenuSettingFrameSprite_) {
        mainMenuSettingFrameSprite_->SetTextureHandle(startSelected ? normalFrame : selectedFrame);
        mainMenuSettingFrameSprite_->SetColor({1.0f, 1.0f, 1.0f, (startSelected ? 0.98f : 1.0f) * menuAlpha});
        mainMenuSettingFrameSprite_->Update();
    }

    // カーソルと矢印は保存した相対位置を保ったまま、選択中の枠へ移します。
    const engine::Vector2 selectedFramePosition = startSelected ? startFramePosition : settingFramePosition;

    if (mainMenuCursorSprite_) {
        const float bob = std::sin(titleUiTime_ * settings.cursorRate) * settings.cursorTravelPixels;
        const float squash = 1.0f + pulse * settings.cursorScaleGain;
        mainMenuCursorSprite_->SetPosition({selectedFramePosition.x + mainMenuCursorOffset_.x,
                                            selectedFramePosition.y + mainMenuCursorOffset_.y + bob});
        mainMenuCursorSprite_->SetSize(
            {mainMenuCursorBaseSize_.x * squash, mainMenuCursorBaseSize_.y * (1.0f + settings.cursorVerticalGain - pulse * settings.cursorVerticalGain)});
        mainMenuCursorSprite_->SetColor({1.0f, 1.0f, 1.0f, menuAlpha});
        mainMenuCursorSprite_->Update();
    }

    if (mainMenuArrowSprite_) {
        const float arrowPulse = 1.0f + pulse * settings.arrowScaleGain;
        mainMenuArrowSprite_->SetPosition(
            {selectedFramePosition.x + mainMenuArrowOffset_.x + std::sin(titleUiTime_ * settings.arrowRate) * settings.arrowTravelPixels,
             selectedFramePosition.y + mainMenuArrowOffset_.y});
        mainMenuArrowSprite_->SetSize({mainMenuArrowBaseSize_.x * arrowPulse, mainMenuArrowBaseSize_.y * arrowPulse});
        mainMenuArrowSprite_->SetColor({1.0f, 1.0f, 1.0f, menuAlpha});
        mainMenuArrowSprite_->Update();
    }

    if (mainMenuPromptSprite_) {
        const float promptPulse = 0.5f + 0.5f * std::sin(titleUiTime_ * settings.promptRate);
        const float promptAlpha = (settings.promptMinAlpha + promptPulse * settings.promptAlphaGain) * menuAlpha;
        // 元画像の字形・縁・発光を保ち、使用中の入力機器に必要な部分だけを並べる。
        const auto crop = menuControls::TitlePrompt(menu.gamepad);
        const float firstPixels = crop.firstWidth;
        const float lastOrigin = crop.suffixOrigin;
        const float lastPixels = 707.0f - lastOrigin;
        const auto& metadata = engine::TextureManager::GetInstance()->GetMetadata(mainMenuPromptSprite_->GetTextureHandle());
        const float scale = mainMenuPromptBaseSize_.x / static_cast<float>(metadata.width);
        const float firstWidth = firstPixels * scale;
        const float lastWidth = lastPixels * scale;
        const float left = mainMenuPromptBasePosition_.x - (firstWidth + lastWidth) * 0.5f;
        mainMenuPromptSprite_->SetTextureRect({40.0f, 0.0f}, {firstPixels, 75.0f});
        mainMenuPromptSprite_->SetPosition({left + firstWidth * 0.5f, mainMenuPromptBasePosition_.y});
        mainMenuPromptSprite_->SetSize({firstWidth, mainMenuPromptBaseSize_.y});
        // 共通語尾の部品が配置されている場合は、入力機器別の前半の右に連結する。
        if (auto* suffix = GetSpriteByName("mainMenuPromptSuffix")) {
            suffix->SetTextureRect({lastOrigin, 0.0f}, {lastPixels, 75.0f});
            suffix->SetPosition({left + firstWidth + lastWidth * 0.5f, mainMenuPromptBasePosition_.y});
            suffix->SetSize({lastWidth, mainMenuPromptBaseSize_.y});
            suffix->SetColor({1.0f, 1.0f, 1.0f, promptAlpha});
            suffix->Update();
        }
        mainMenuPromptSprite_->SetColor({1.0f, 1.0f, 1.0f, promptAlpha});
        mainMenuPromptSprite_->Update();
    }

    // 開始は枠選択を開く段階まで進め、設定はタイトル上にオーバーレイを開きます。
    if (menu.confirm) {
        if (currentMenuIndex_ == (std::int32_t)MenuIndex::kGameStart) {
            titleMode_ = TitleMode::kSaveSelect;
            saveSelectMode_ = SaveSelectMode::kBrowse;
            deleteConfirmIndex_ = 1;
            currentSaveSlotIndex_ = std::clamp(currentSaveSlotIndex_, 0, GameDataManager::kSaveSlotCount - 1);
            saveSelectFocusIndex_ = currentSaveSlotIndex_;
            saveSelectOpenTime_ = 0.0f;
            saveLaunchTime_ = 0.0f;
            saveLaunchTransitionRequested_ = false;
            saveSelectionGlowY_ = saveSlotCardBasePositions_[currentSaveSlotIndex_].y;
            saveSlotSelectionWeights_.fill(0.0f);
            DebugConsole::GetInstance()->AddLog("[Title] Open save slot select.");
        } else if (currentMenuIndex_ == (std::int32_t)MenuIndex::kSetting) {
            DebugConsole::GetInstance()->AddLog("[Title] Open settings overlay.");

            // 設定UIの生成が済んでいる場合だけ、タイトルの上に開く。
            if (settingsOverlay_) {
                settingsOverlay_->SetActive(true);
            }
        }
    }
}

void TitleScene::UpdateSaveSelect(float deltaTime) {
    // 削除確認と起動演出中は通常の枠移動を受け付けない。
    engine::InputManager* input = engine::InputManager::GetInstance();

    if (saveSelectMode_ == SaveSelectMode::kLaunching) {
        // 決定後の演出中は選択を固定し、既存のシーン遷移を一度だけ要求する。
        saveLaunchTime_ += std::max(deltaTime, 0.0f);

        if (saveLaunchTime_ >= presentation_->save.launchSeconds && !saveLaunchTransitionRequested_) {
            saveLaunchTransitionRequested_ = true;
            StartSelectedSaveSlot();
        }

        return;
    }

    const auto menu = menuControls::Read(menuControls::Screen::kSaveSelect, *input);
    const bool moveUp = menu.up, moveDown = menu.down;
    const bool moveLeft = menu.left, moveRight = menu.right;

    // 削除確認の入力は確認画面だけで使い、選択中のセーブ枠は動かさない。
    if (saveSelectMode_ == SaveSelectMode::kDeleteConfirm) {
        // 左右入力は確認の肯定・戻るだけを切り替える。
        if (moveLeft || moveRight) {
            deleteConfirmIndex_ = 1 - deleteConfirmIndex_;
        }

        // 取消入力は削除せず一覧へ戻し、次に確認を開くときの初期位置を「戻る」にする。
        if (menu.cancel) {
            saveSelectMode_ = SaveSelectMode::kBrowse;
            deleteConfirmIndex_ = 1;
            DebugConsole::GetInstance()->AddLog("[Title] Cancel save delete.");
            return;
        }

        // 決定時は肯定が選ばれている場合だけ削除し、どちらの選択でも確認を閉じる。
        if (menu.confirm) {
            if (deleteConfirmIndex_ == 0) {
                DeleteSelectedSaveSlot();
            }

            saveSelectMode_ = SaveSelectMode::kBrowse;
            deleteConfirmIndex_ = 1;
            return;
        }

        return;
    }

    // 縦の移動は端まで行ったら反対端へ戻し、全枠を循環して選べるようにする。
    if (moveUp) {
        saveSelectFocusIndex_--;

        if (saveSelectFocusIndex_ < 0) {
            saveSelectFocusIndex_ = GameDataManager::kSaveSlotCount - 1;
        }
    }

    if (moveDown) {
        saveSelectFocusIndex_++;

        if (saveSelectFocusIndex_ >= GameDataManager::kSaveSlotCount) {
            saveSelectFocusIndex_ = 0;
        }
    }

    // セーブ枠にフォーカスがあるときだけ、横移動と現在選択している枠を同期する。
    if (saveSelectFocusIndex_ < GameDataManager::kSaveSlotCount) {
        if (moveLeft) {
            saveSelectFocusIndex_--;

            if (saveSelectFocusIndex_ < 0) {
                saveSelectFocusIndex_ = GameDataManager::kSaveSlotCount - 1;
            }
        }

        if (moveRight) {
            saveSelectFocusIndex_++;

            if (saveSelectFocusIndex_ >= GameDataManager::kSaveSlotCount) {
                saveSelectFocusIndex_ = 0;
            }
        }

        currentSaveSlotIndex_ = std::clamp(saveSelectFocusIndex_, 0, GameDataManager::kSaveSlotCount - 1);
    }

    // 通常の一覧から戻る場合だけタイトルへ切り替え、次に開いたときも選択していた枠を初期位置にします。
    if (menu.cancel) {
        titleMode_ = TitleMode::kMainMenu;
        saveSelectMode_ = SaveSelectMode::kBrowse;
        saveSelectFocusIndex_ = currentSaveSlotIndex_;
        deleteConfirmIndex_ = 1;
        DebugConsole::GetInstance()->AddLog("[Title] Close save slot select.");
        return;
    }

    // 既存データがある枠にだけ削除確認を出し、空き枠での削除入力は無視する。
    const GameDataManager::SaveSlotSummary summary =
        GameDataManager::GetInstance()->GetSlotSummary(currentSaveSlotIndex_);
    const bool requestDelete =
        (menu.remove) && summary.exists;

    if (requestDelete) {
        saveSelectMode_ = SaveSelectMode::kDeleteConfirm;
        deleteConfirmIndex_ = 1;
        DebugConsole::GetInstance()->AddLog("[Title] Open save delete confirm.");
        return;
    }

    // 枠を決定したら直接シーンを切り替えず、起動演出の開始時刻と遷移フラグを初期化する。
    if (saveSelectFocusIndex_ < GameDataManager::kSaveSlotCount &&
        (menu.confirm)) {
        saveSelectMode_ = SaveSelectMode::kLaunching;
        saveLaunchTime_ = 0.0f;
        saveLaunchTransitionRequested_ = false;
        DebugConsole::GetInstance()->AddLog("[Title] Confirm save slot.");
    }
}

void TitleScene::InitializeSaveSlotUi() {
    // セーブ枠の部品を配置 JSON の名前から結び、未配置分だけ補う。
    // シーンの再初期化では補完した部品を作り直すため、古い所有物と借用参照をリセットします。
    titleUiSprites_.clear();
    saveSlotCards_.fill(nullptr);

    for (auto& frame : saveSlotFrames_) {
        frame.fill(nullptr);
    }

    saveSlotNumberSprites_.fill(nullptr);
    saveSlotFileNameTexts_.fill(nullptr);
    saveSlotStatusTexts_.fill(nullptr);
    saveSlotLifeIcons_.fill(nullptr);
    saveSlotLifeXIcons_.fill(nullptr);

    for (auto& digits : saveSlotLifeDigits_) {
        digits.fill(nullptr);
    }

    saveSlotCrownIcons_.fill(nullptr);
    saveSlotCrownXIcons_.fill(nullptr);

    for (auto& digits : saveSlotCrownDigits_) {
        digits.fill(nullptr);
    }

    saveSlotStarIcons_.fill(nullptr);
    saveSlotStarXIcons_.fill(nullptr);

    for (auto& digits : saveSlotStarDigits_) {
        digits.fill(nullptr);
    }

    saveSlotPlayTimeLabels_.fill(nullptr);

    for (auto& digits : saveSlotPlayTimeDigits_) {
        digits.fill(nullptr);
    }

    saveSelectHeader_ = nullptr;
    saveSelectBackdrop_ = nullptr;
    saveDetailPanel_ = nullptr;
    saveDetailFileName_ = nullptr;
    saveDetailEmptyLabel_ = nullptr;
    saveLaunchLabel_ = nullptr;
    saveSelectTitle_ = nullptr;
    saveSelectionGlow_ = nullptr;
    saveHintBackdrop_ = nullptr;
    saveKeyboardHint_ = nullptr;
    saveGamepadHint_ = nullptr;
    saveDeleteButtonBack_ = nullptr;
    saveDeleteButtonText_ = nullptr;
    savePromptBubble_ = nullptr;
    saveDeleteQuestionText_ = nullptr;
    saveConfirmYesText_ = nullptr;
    saveConfirmBackText_ = nullptr;

    const float screenW = static_cast<float>(WinApp::GetClientWidth());
    const float screenH = static_cast<float>(WinApp::GetClientHeight());
    const float centerX = screenW * 0.50f;
    const float firstY = screenH * 0.21f;
    const float slotStep = 172.0f;

    auto bindSprite = [&](engine::Sprite*& target, const std::string& name, const std::string& texture, const engine::Vector2& position,
                          const engine::Vector2& size, const engine::Vector4& color) {
        target = GetSpriteByName(name);

        if (!target) {
            // 既存レイアウトにない部品だけ C++ の既定配置で補い、Editor で置いた値は上書きしない。
            const std::string fullTexture =
                texture.rfind("Resources/", 0) == 0 ? texture : "Resources/sprite/" + texture;
            target = CreateUiSprite(fullTexture, position, size, color);
            target->SetName(name);
            target->SetTextureName(texture);
        }

        // 生成文字だけは透明余白を除いた範囲を使い、現在の表示倍率は引き継ぐ。
        if (texture.find("generated/text/") != std::string::npos) {
            SetFullSaveUiTexture(target, target->GetTextureHandle(), true);
        }

        target->SetVisible(false);
    };

    saveSelectHeader_ = GetSpriteByName("saveSelectHeaderLine");

    if (saveSelectHeader_) {
        saveSelectHeader_->SetVisible(false);
    }

    bindSprite(saveSelectBackdrop_, "saveSelectBackdrop", kWhite, {screenW * 0.5f, screenH * 0.5f}, {screenW, screenH},
               {0.04f, 0.08f, 0.13f, 0.42f});
    bindSprite(saveDetailPanel_, "saveDetailPanel", "ui/title/save_detail_panel.png", {1375.0f, 475.0f},
               {900.0f, 550.0f}, {1.0f, 1.0f, 1.0f, 1.0f});
    bindSprite(saveDetailFileName_, "saveDetailFileName", kTextFile1, {1430.0f, 290.0f}, {290.0f, 70.0f},
               {0.20f, 0.26f, 0.38f, 1.0f});
    bindSprite(saveDetailEmptyLabel_, "saveDetailEmptyLabel", "ui/menu_hints/save_beginning.png",
               {1375.0f, 550.0f}, {310.0f, 64.0f}, {0.20f, 0.32f, 0.48f, 1.0f});
    bindSprite(saveLaunchLabel_, "saveLaunchLabel", "ui/title/save_launch_label.png",
               {1375.0f, 672.0f}, {340.0f, 70.0f}, {0.17f, 0.39f, 0.65f, 1.0f});
    bindSprite(saveSelectTitle_, "saveSelectTitle", "ui/title/save_select_title.png", {960.0f, 120.0f},
               {670.0f, 95.0f}, {1.0f, 1.0f, 1.0f, 1.0f});
    bindSprite(saveSelectionGlow_, "saveSelectionGlow", kSaveSlotCardSelected, {495.0f, 320.0f},
               {790.0f, 160.0f}, {1.0f, 1.0f, 1.0f, 0.35f});
    bindSprite(saveHintBackdrop_, "saveHintBackdrop", kWhite, {960.0f, 965.0f},
               {1250.0f, 82.0f}, {0.02f, 0.07f, 0.14f, 0.68f});
    bindSprite(saveKeyboardHint_, "saveKeyboardHint", menuControls::Get(menuControls::Screen::kSaveSelect).footerHint.keyboard, {960.0f, 970.0f},
               {1120.0f, 54.0f}, {1.0f, 1.0f, 1.0f, 1.0f});
    bindSprite(saveGamepadHint_, "saveGamepadHint", menuControls::Get(menuControls::Screen::kSaveSelect).footerHint.gamepad, {960.0f, 970.0f},
               {1120.0f, 54.0f}, {1.0f, 1.0f, 1.0f, 1.0f});
    // 既存の枠を左右端と中央に分け、長い帯でも丸い端や縁の太さを変えない。
    saveHintBackdrop_->SetTextureRect({110.0f, 0.0f}, {340.0f, 110.0f});
    if (auto* left = GetSpriteByName("saveHintFrame_left"))
        left->SetTextureRect({0.0f, 0.0f}, {110.0f, 110.0f});
    if (auto* right = GetSpriteByName("saveHintFrame_right"))
        right->SetTextureRect({450.0f, 0.0f}, {110.0f, 110.0f});

    saveDetailPanelBasePosition_ = saveDetailPanel_->GetPosition();
    saveSelectTitleBasePosition_ = saveSelectTitle_->GetPosition();

    // 各枠の初期値を結び、選択演出で拡縮・移動しても戻せる基準座標を残す。
    for (std::int32_t i = 0; i < GameDataManager::kSaveSlotCount; ++i) {
        const engine::Vector2 pos = {centerX, firstY + slotStep * static_cast<float>(i)};
        const std::string suffix = "_" + std::to_string(i);

        bindSprite(saveSlotCards_[i], "saveSlotCard" + suffix, kSaveSlotCard, pos, {1120.0f, 162.0f},
                   {1.0f, 1.0f, 1.0f, 0.92f});
        saveSlotCardBaseSizes_[i] = saveSlotCards_[i]->GetSize();
        saveSlotCardBasePositions_[i] = saveSlotCards_[i]->GetPosition();
        bindSprite(saveSlotNumberSprites_[i], "saveSlotNumber" + suffix, "number/big1.png",
                   {pos.x - 470.0f, pos.y - 2.0f}, {72.0f, 106.0f}, {1.0f, 0.98f, 0.78f, 1.0f});
        saveSlotNumberBasePositions_[i] = saveSlotNumberSprites_[i]->GetPosition();
        bindSprite(saveSlotFileNameTexts_[i], "saveSlotFileName" + suffix, kFileTextPaths[i],
                   {pos.x - 260.0f, pos.y - 43.0f}, {226.0f, 87.0f}, {1.0f, 1.0f, 1.0f, 1.0f});
        saveSlotFileNameBasePositions_[i] = saveSlotFileNameTexts_[i]->GetPosition();
        bindSprite(saveSlotStatusTexts_[i], "saveSlotStatus" + suffix, kTextStartFromBeginning,
                   {pos.x - 260.0f, pos.y + 38.0f}, {210.0f, 92.0f}, {1.0f, 1.0f, 1.0f, 1.0f});
        saveSlotStatusBasePositions_[i] = saveSlotStatusTexts_[i]->GetPosition();
        bindSprite(saveSlotCrownIcons_[i], "saveSlotCrownIcon" + suffix, kCrownIcon, {pos.x + 65.0f, pos.y - 38.0f},
                   {58.0f, 58.0f}, {1.0f, 1.0f, 1.0f, 1.0f});
        bindSprite(saveSlotCrownXIcons_[i], "saveSlotCrownX" + suffix, kXIcon, {pos.x + 114.0f, pos.y - 38.0f},
                   {36.0f, 36.0f}, {1.0f, 0.98f, 0.70f, 1.0f});
        for (std::int32_t digit = 0; digit < 2; ++digit) {
            bindSprite(saveSlotCrownDigits_[i][digit], "saveSlotCrownDigit" + std::to_string(digit) + suffix,
                       "number/0.png", {pos.x + 153.0f + digit * 31.0f, pos.y - 38.0f}, {28.0f, 42.0f},
                       {1.0f, 0.95f, 0.55f, 1.0f});
        }

        bindSprite(saveSlotStarIcons_[i], "saveSlotStarIcon" + suffix, kStarIcon, {pos.x + 65.0f, pos.y + 28.0f},
                   {54.0f, 54.0f}, {1.0f, 1.0f, 1.0f, 1.0f});
        bindSprite(saveSlotStarXIcons_[i], "saveSlotStarX" + suffix, kXIcon, {pos.x + 114.0f, pos.y + 28.0f},
                   {36.0f, 36.0f}, {1.0f, 0.98f, 0.70f, 1.0f});
        for (std::int32_t digit = 0; digit < 2; ++digit) {
            bindSprite(saveSlotStarDigits_[i][digit], "saveSlotStarDigit" + std::to_string(digit) + suffix,
                       "number/0.png", {pos.x + 153.0f + digit * 31.0f, pos.y + 28.0f}, {28.0f, 42.0f},
                       {1.0f, 0.95f, 0.55f, 1.0f});
        }

        bindSprite(saveSlotLifeIcons_[i], "saveSlotLifeIcon" + suffix, kLivesLabel, {pos.x + 355.0f, pos.y + 28.0f},
                   {110.0f, 48.0f}, {1.0f, 1.0f, 1.0f, 0.95f});
        bindSprite(saveSlotLifeXIcons_[i], "saveSlotLifeX" + suffix, kXIcon, {pos.x + 404.0f, pos.y + 28.0f},
                   {36.0f, 36.0f}, {1.0f, 0.95f, 0.58f, 0.95f});
        for (std::int32_t digit = 0; digit < 2; ++digit) {
            bindSprite(saveSlotLifeDigits_[i][digit], "saveSlotLifeDigit" + std::to_string(digit) + suffix,
                       "number/0.png", {pos.x + 443.0f + digit * 31.0f, pos.y + 28.0f}, {28.0f, 42.0f},
                       {1.0f, 0.94f, 0.56f, 1.0f});
        }

        bindSprite(saveSlotPlayTimeLabels_[i], "saveSlotPlayTimeLabel" + suffix, kTextPlayTime,
                   {pos.x + 325.0f, pos.y - 38.0f}, {150.0f, 54.0f}, {1.0f, 1.0f, 1.0f, 0.86f});
        for (std::int32_t digit = 0; digit < 5; ++digit) {
            const char* texture = digit == 2 ? "number/colon.png" : "number/0.png";
            bindSprite(saveSlotPlayTimeDigits_[i][digit], "saveSlotPlayTimeDigit" + std::to_string(digit) + suffix,
                       texture, {pos.x + 418.0f + digit * 24.0f, pos.y - 38.0f},
                       digit == 2 ? engine::Vector2{13.0f, 38.0f} : engine::Vector2{21.0f, 38.0f}, {1.0f, 0.95f, 0.70f, 0.95f});
        }
    }

    // 通常一覧の部品とは別に、削除確認を開いた時だけ使う暗幕上の選択肢を結びます。
    bindSprite(saveDeleteButtonBack_, "saveDeleteButtonBack", kSaveDeleteButton, {screenW * 0.25f, screenH * 0.82f},
               {430.0f, 86.0f}, {1.0f, 1.0f, 1.0f, 0.88f});
    bindSprite(saveDeleteButtonText_, "saveDeleteButtonText", kTextDeleteFile, {screenW * 0.25f, screenH * 0.82f},
               {278.0f, 74.0f}, {1.0f, 1.0f, 1.0f, 0.96f});
    bindSprite(savePromptBubble_, "savePromptBubble", "ui/title/save_prompt_bubble.png",
               {screenW * 0.70f, screenH * 0.82f}, {720.0f, 190.0f}, {1.0f, 1.0f, 1.0f, 0.92f});
    bindSprite(saveDeleteQuestionText_, "saveDeleteQuestionText", kTextDeleteQuestion,
               {screenW * 0.70f, screenH * 0.76f}, {300.0f, 92.0f}, {0.28f, 0.20f, 0.14f, 1.0f});
    bindSprite(saveConfirmYesText_, "saveConfirmYesText", kTextYes, {screenW * 0.64f, screenH * 0.85f}, {92.0f, 72.0f},
               {0.28f, 0.20f, 0.14f, 1.0f});
    bindSprite(saveConfirmBackText_, "saveConfirmBackText", kTextBack, {screenW * 0.77f, screenH * 0.85f},
               {132.0f, 74.0f}, {0.28f, 0.20f, 0.14f, 1.0f});
}

void TitleScene::SetNumberSprites(std::array<engine::Sprite*, 2>& digits, std::int32_t value, const engine::Vector4& color, bool visible) {
    // 保存値を二桁表示へ丸め、桁ごとの Sprite を再利用する。
    value = std::clamp(value, 0, 99);

    std::array<std::int32_t, 2> digitValues = {value / 10, value % 10};
    const std::int32_t digitCount = value >= 10 ? 2 : 1;

    for (std::int32_t i = 0; i < 2; ++i) {
        engine::Sprite* sprite = digits[i];
        if (!sprite)
            continue;

        // 一桁では右の数字だけ表示し、十の位に先頭ゼロを描きません。
        const bool digitVisible = visible && (digitCount == 2 || i == 1);
        sprite->SetVisible(digitVisible);

        if (!digitVisible) {
            continue;
        }

        const std::int32_t sourceIndex = digitCount == 2 ? i : 1;
        const std::int32_t digit = digitValues[sourceIndex];
        const uint32_t handle = engine::Sprite::LoadTexture("number/" + std::to_string(digit) + ".png");
        sprite->SetTextureHandle(handle);
        sprite->SetColor(color);
    }
}

engine::Sprite* TitleScene::CreateUiSprite(const std::string& texturePath, const engine::Vector2& position, const engine::Vector2& size,
                                   const engine::Vector4& color) {
    // 配置に不足していたUIを、非表示の状態で準備します。
    auto sprite = std::make_unique<engine::Sprite>();
    sprite->Initialize(GetSpriteCommon(), texturePath);
    sprite->SetPosition(position);
    sprite->SetSize(size);
    sprite->SetColor(color);
    sprite->SetAnchorPoint({0.5f, 0.5f});
    sprite->SetVisible(false);
    sprite->Update();

    // 追加した部品はタイトル専用リストが所有し、戻り値は配置を操作するための借用参照です。
    engine::Sprite* raw = sprite.get();
    titleUiSprites_.push_back(std::move(sprite));
    return raw;
}

void TitleScene::UpdateSaveSlotUi(float deltaTime) {
    const auto& settings = presentation_->save;
    // セーブ記録と選択状態を基準配置へ毎フレーム反映し、画面の再開閉でもずれを残さない。
    // 入場の時間差と起動中の強調を先に数値化し、個々のSpriteへ同じ進捗を配る。
    const bool inSaveSelect = titleMode_ == TitleMode::kSaveSelect;
    const bool deleteConfirm = inSaveSelect && saveSelectMode_ == SaveSelectMode::kDeleteConfirm;
    const bool launching = inSaveSelect && saveSelectMode_ == SaveSelectMode::kLaunching;
    // 選択カードの持ち上げと周囲の減光を先に進め、カードの拡大と発光は半波で元へ戻す。
    const float launchFocus = Easing::SmoothStep01(std::clamp(saveLaunchTime_ / settings.launchFocusSeconds, 0.0f, 1.0f));
    const float launchBounce = launching ? std::sin(kTitleIntroPi * std::clamp(saveLaunchTime_ / settings.launchBounceSeconds, 0.0f, 1.0f)) : 0.0f;
    saveSelectOpenTime_ = inSaveSelect ? saveSelectOpenTime_ + std::max(deltaTime, 0.0f) : 0.0f;
    // 画面が開いてからタイトル、詳細パネル、操作案内の順にフェードを開始する。
    const float titleReveal = Easing::SmoothStep01(std::clamp(saveSelectOpenTime_ / settings.titleFadeSeconds, 0.0f, 1.0f));
    const float panelReveal = Easing::SmoothStep01(std::clamp((saveSelectOpenTime_ - settings.panelDelaySeconds) / settings.panelFadeSeconds, 0.0f, 1.0f));
    const float hintReveal = Easing::SmoothStep01(std::clamp((saveSelectOpenTime_ - settings.hintDelaySeconds) / settings.hintFadeSeconds, 0.0f, 1.0f));
    const bool settingsOpen = settingsOverlay_ && settingsOverlay_->IsActive();
    const bool showMainMenu = !settingsOpen && !inSaveSelect && titleIntroComplete_;

    // メインメニューとセーブ選択画面を同時に見せないよう、共通部品の可視性を揃える。
    SetSaveUiVisible(titleTextSprite_, false);
    for (auto* sprite : {startTextSprite_, settingTextSprite_, mainMenuStartFrameSprite_, mainMenuSettingFrameSprite_,
                         mainMenuArrowSprite_, mainMenuCursorSprite_, mainMenuPromptSprite_}) {
        SetSaveUiVisible(sprite, showMainMenu);
    }
    SetSaveUiVisible(GetSpriteByName("mainMenuPromptSuffix"), showMainMenu);
    SetSaveUiVisible(saveSelectHeader_, false);

    const float pulse = 0.5f + 0.5f * std::sin(titleUiTime_ * settings.pulseRate);

    // 暗幕は削除確認で濃くし、起動中は選択カードを目立たせる。
    engine::Vector4 backdropColor{0.04f, 0.08f, 0.13f, 0.58f};
    if (deleteConfirm) {
        backdropColor = {0.03f, 0.05f, 0.08f, 0.82f};
    } else if (launching) {
        backdropColor.w += 0.08f * launchFocus;
    }
    SetSaveUiAppearance(saveSelectBackdrop_, inSaveSelect, backdropColor);

    // 詳細パネル、タイトル、操作ガイドは異なる遅延で現れる。
    const bool gamepadHints = engine::InputManager::GetInstance()->IsGamepadMode();

    SetSaveUiPose(saveDetailPanel_, inSaveSelect && panelReveal > 0.0f,
                  {saveDetailPanelBasePosition_.x, saveDetailPanelBasePosition_.y + settings.panelTravelPixels * (1.0f - panelReveal)},
                  {1.0f, 1.0f, 1.0f, panelReveal});

    SetSaveUiPose(saveSelectTitle_, inSaveSelect && titleReveal > 0.0f,
                  {saveSelectTitleBasePosition_.x, saveSelectTitleBasePosition_.y - settings.titleTravelPixels * (1.0f - titleReveal)},
                  {1.0f, 1.0f, 1.0f, titleReveal});

    // 操作が多いファイル選択では、設定画面と共通の配色で一つのガイド帯にまとめる。
    const bool showHint = inSaveSelect && !deleteConfirm && !launching && hintReveal > 0.0f;
    SetSaveUiAppearance(saveHintBackdrop_, showHint, {1.0f, 1.0f, 1.0f, hintReveal});

    for (const char* name : {"saveHintFrame_left", "saveHintFrame_right"}) {
        SetSaveUiAppearance(GetSpriteByName(name), showHint, {1.0f, 1.0f, 1.0f, hintReveal});
    }

    SetSaveUiAppearance(saveKeyboardHint_, showHint && !gamepadHints, {1.0f, 1.0f, 1.0f, hintReveal});

    SetSaveUiAppearance(saveGamepadHint_, showHint && gamepadHints, {1.0f, 1.0f, 1.0f, hintReveal});

    // 選択中スロットのファイル番号と空欄表示は保存要約から毎フレーム更新する。
    // ファイル名は既存データがあるときに出し、空き枠では代わりに開始案内を出す。
    if (saveDetailFileName_) {
        const auto summary = GameDataManager::GetInstance()->GetSlotSummary(currentSaveSlotIndex_);
        SetSaveUiAppearance(saveDetailFileName_, inSaveSelect && summary.exists && panelReveal > 0.0f,
                            {0.20f, 0.26f, 0.38f, panelReveal});
        const std::string fileTexture = kFileTextPaths[currentSaveSlotIndex_];
        SetFullSaveUiTexture(saveDetailFileName_,
                             engine::Sprite::LoadTexture(fileTexture.substr(std::string("Resources/sprite/").size())), true);
    }

    if (saveDetailEmptyLabel_) {
        const auto summary = GameDataManager::GetInstance()->GetSlotSummary(currentSaveSlotIndex_);
        saveDetailEmptyLabel_->SetVisible(inSaveSelect && !summary.exists && panelReveal > 0.0f);
        if (saveDetailPanel_)
            saveDetailEmptyLabel_->SetPosition(saveDetailPanel_->GetPosition());
        saveDetailEmptyLabel_->SetColor({0.20f, 0.32f, 0.48f, panelReveal});
    }

    // 起動表示が配置されていれば、確定後の遅延を経て透明度を上げる。
    if (saveLaunchLabel_) {
        const float reveal = Easing::SmoothStep01(std::clamp((saveLaunchTime_ - settings.launchLabelDelaySeconds) / settings.launchLabelFadeSeconds, 0.0f, 1.0f));
        SetSaveUiAppearance(saveLaunchLabel_, launching && reveal > 0.0f, {0.17f, 0.39f, 0.65f, reveal});
    }

    // 各行の登場時間、選択強調、起動時の減光を計算してからカードと文字へ反映する。
    for (std::int32_t i = 0; i < GameDataManager::kSaveSlotCount; ++i) {
        const float rowReveal = Easing::SmoothStep01(std::clamp((saveSelectOpenTime_ - i * settings.rowDelaySeconds) / settings.rowFadeSeconds, 0.0f, 1.0f));
        const bool selected = inSaveSelect && !deleteConfirm && saveSelectFocusIndex_ == i;
        const float selectionTarget = selected ? 1.0f : 0.0f;
        saveSlotSelectionWeights_[i] += (selectionTarget - saveSlotSelectionWeights_[i]) *
                                        std::clamp(deltaTime * settings.selectionFollowRate, 0.0f, 1.0f);
        const float launchDim = launching && !selected ? 1.0f - settings.unselectedDimming * launchFocus : 1.0f;
        const float launchLift = launching && selected ? -settings.launchLiftPixels * launchFocus : 0.0f;
        const float launchScale = launching && selected ? launchBounce : 0.0f;
        const bool deleteTarget = inSaveSelect && deleteConfirm && i == currentSaveSlotIndex_;
        const GameDataManager::SaveSlotSummary summary = GameDataManager::GetInstance()->GetSlotSummary(i);
        const bool emphasized = selected || deleteTarget;
        const engine::Vector4 cardColor = emphasized ? engine::Vector4{1.0f, 1.0f, 1.0f, 0.98f + pulse * 0.02f}
                                             : engine::Vector4{1.0f, 1.0f, 1.0f, summary.exists ? 0.98f : 1.0f};
        const engine::Vector4 iconColor = summary.exists ? engine::Vector4{1.0f, 1.0f, 1.0f, emphasized ? 1.0f : 0.96f}
                                                 : engine::Vector4{0.95f, 0.95f, 0.95f, emphasized ? 0.86f : 0.72f};

        // 淡いカード上では明るい黄色の数字が埋もれるため、選択状態ごとに濃い色を使う。
        const engine::Vector4 numberColor = emphasized ? engine::Vector4{0.48f, 0.24f, 0.08f, 1.0f}
                                               : engine::Vector4{0.20f, 0.34f, 0.52f, summary.exists ? 1.0f : 0.82f};
        const engine::Vector4 textColor = emphasized ? engine::Vector4{0.32f, 0.16f, 0.20f, 1.0f} : engine::Vector4{0.16f, 0.25f, 0.38f, 1.0f};

        const engine::Vector2 cardPosition = {saveSlotCardBasePositions_[i].x,
                                              saveSlotCardBasePositions_[i].y + settings.rowTravelPixels * (1.0f - rowReveal) + launchLift};

        // カードがある行では、強調中・保存済み・空の順に画像を選び、登場量と起動時の減光を掛ける。
        if (saveSlotCards_[i]) {
            saveSlotCards_[i]->SetVisible(inSaveSelect && rowReveal > 0.0f);
            const char* cardTexture = kSaveSlotCardEmpty;
            if (emphasized) {
                cardTexture = kSaveSlotCardSelected;
            } else if (summary.exists) {
                cardTexture = kSaveSlotCard;
            }
            SetFullSaveUiTexture(saveSlotCards_[i], engine::Sprite::LoadTexture(cardTexture));

            // 選択枠だけ左右へ広げる。基準値は配置JSONに残す。
            const engine::Vector2 baseSize = saveSlotCardBaseSizes_[i];
            saveSlotCards_[i]->SetSize({baseSize.x + settings.selectedWidthPixels * saveSlotSelectionWeights_[i] + settings.launchWidthPixels * launchScale,
                                       baseSize.y + settings.launchHeightPixels * launchScale});

            // JSON の基準位置から毎フレーム再計算し、開閉を繰り返しても座標がずれないようにする。
            saveSlotCards_[i]->SetPosition(cardPosition);
            saveSlotCards_[i]->SetColor({cardColor.x, cardColor.y, cardColor.z, cardColor.w * rowReveal * launchDim});
        }

        // 古いフレーム部品は表示せず、カード画像を選択状態に合わせて差し替える。
        for (auto* frame : saveSlotFrames_[i]) {
            SetSaveUiVisible(frame, false);
        }

        // 番号部品がある場合に一から始まる表示番号へ差し替え、行の登場と上下移動に追従させる。
        if (saveSlotNumberSprites_[i]) {
            const uint32_t handle = engine::Sprite::LoadTexture("number/big" + std::to_string(i + 1) + ".png");
            saveSlotNumberSprites_[i]->SetTextureHandle(handle);
            SetSaveUiPose(saveSlotNumberSprites_[i], inSaveSelect && rowReveal > 0.0f,
                          {saveSlotNumberBasePositions_[i].x, saveSlotNumberBasePositions_[i].y + settings.rowTravelPixels * (1.0f - rowReveal) + launchLift},
                          {numberColor.x, numberColor.y, numberColor.z, numberColor.w * rowReveal * launchDim});
        }

        SetSaveUiPose(saveSlotFileNameTexts_[i], inSaveSelect && summary.exists && rowReveal > 0.0f,
                      cardPosition,
                      {textColor.x, textColor.y, textColor.z, textColor.w * rowReveal * launchDim});

        if (saveSlotStatusTexts_[i]) {
            // 空の枠だけ初回開始を示し、保存済みの枠はファイル名だけ表示する。
            const std::string statusTexture = kTextStartFromBeginning;
            SetFullSaveUiTexture(saveSlotStatusTexts_[i],
                                 engine::Sprite::LoadTexture(statusTexture.substr(std::string("Resources/sprite/").size())));
            SetSaveUiPose(saveSlotStatusTexts_[i], inSaveSelect && !summary.exists && rowReveal > 0.0f,
                          cardPosition,
                          {textColor.x, textColor.y, textColor.z, textColor.w * rowReveal * launchDim});
        }

        // 詳細欄は実データがある選択行だけに出し、王冠・スター・残機を同じ透明度で見せる。
        const bool showDetails = inSaveSelect && panelReveal > 0.0f && summary.exists && i == currentSaveSlotIndex_;
        const engine::Vector4 detailIconColor = {iconColor.x, iconColor.y, iconColor.z, iconColor.w * panelReveal};
        const engine::Vector4 detailNumberColor = {numberColor.x, numberColor.y, numberColor.z, numberColor.w * panelReveal};
        const engine::Vector4 detailTextColor = {textColor.x, textColor.y, textColor.z, textColor.w * panelReveal};

        // 王冠・星・残機は、Spriteと値だけを差し替えて同じ手順で更新する。
        auto updateDetailNumber = [&](engine::Sprite* icon, engine::Sprite* multiplier,
                                      std::array<engine::Sprite*, 2>& digits, std::int32_t value) {
            SetSaveUiAppearance(icon, showDetails, detailIconColor);
            SetSaveUiAppearance(multiplier, showDetails, detailNumberColor);
            SetNumberSprites(digits, value, detailNumberColor, showDetails);
        };
        updateDetailNumber(saveSlotCrownIcons_[i], saveSlotCrownXIcons_[i], saveSlotCrownDigits_[i], summary.clearedStageCount);
        updateDetailNumber(saveSlotStarIcons_[i], saveSlotStarXIcons_[i], saveSlotStarDigits_[i], summary.collectedStarCoins);
        updateDetailNumber(saveSlotLifeIcons_[i], saveSlotLifeXIcons_[i], saveSlotLifeDigits_[i], summary.lives);

        SetSaveUiAppearance(saveSlotPlayTimeLabels_[i], showDetails, detailTextColor);

        // 秒を分に落として時:分に変換します。二桁では表示できない時間は99:59で止めます。
        const std::int32_t totalMinutes = std::clamp(summary.playTimeSeconds / 60, 0, 99 * 60 + 59);
        const std::int32_t hours = totalMinutes / 60;
        const std::int32_t minutes = totalMinutes % 60;
        const std::array<std::int32_t, 4> timeDigits = {hours / 10, hours % 10, minutes / 10, minutes % 10};
        std::int32_t digitIndex = 0;

        for (std::int32_t part = 0; part < 5; ++part) {
            engine::Sprite* sprite = saveSlotPlayTimeDigits_[i][part];
            // 未配置の桁は省き、詳細欄を隠す場合は画像の差し替えを行わない。
            if (!sprite)
                continue;

            const bool visible = showDetails;
            sprite->SetVisible(visible);
            if (!visible)
                continue;

            // 中央の一枚だけ区切り文字にし、残り四枚を時と分の数字に割り当てます。
            if (part == 2) {
                sprite->SetTextureHandle(engine::Sprite::LoadTexture("number/colon.png"));
            } else {
                const std::int32_t value = timeDigits[digitIndex++];
                sprite->SetTextureHandle(engine::Sprite::LoadTexture("number/" + std::to_string(value) + ".png"));
            }

            sprite->SetColor(detailNumberColor);
        }
    }

    // 選択枠はキー入力で行が変わっても瞬間移動させず、現在の行へ滑らかに追従する。
    const std::int32_t focusedRow = std::clamp(saveSelectFocusIndex_, 0, GameDataManager::kSaveSlotCount - 1);
    const float follow = std::clamp(deltaTime * settings.selectionFollowRate, 0.0f, 1.0f);
    saveSelectionGlowY_ += (saveSlotCardBasePositions_[focusedRow].y - saveSelectionGlowY_) * follow;

    // 発光枠がある場合は補間済み位置を使い、一覧が閉じているか削除確認中なら隠す。
    if (saveSelectionGlow_) {
        const float reveal = Easing::SmoothStep01(std::clamp((saveSelectOpenTime_ - focusedRow * settings.rowDelaySeconds) / settings.rowFadeSeconds, 0.0f, 1.0f));
        saveSelectionGlow_->SetVisible(inSaveSelect && !deleteConfirm && reveal > 0.0f);
        saveSelectionGlow_->SetPosition({saveSlotCardBasePositions_[focusedRow].x,
                                         saveSelectionGlowY_ - (launching ? settings.launchLiftPixels * launchFocus : 0.0f)});
        saveSelectionGlow_->SetSize({saveSlotCardBaseSizes_[focusedRow].x + 42.0f + settings.glowWidthGainPixels * launchBounce,
                                     saveSlotCardBaseSizes_[focusedRow].y + 20.0f + settings.glowHeightGainPixels * launchBounce});
        saveSelectionGlow_->SetColor({1.0f, 1.0f, 1.0f, (0.38f + 0.36f * launchBounce) * reveal});
    }

    SetSaveUiVisible(saveDeleteButtonBack_, false);

    SetSaveUiVisible(saveDeleteButtonText_, false);

    // 削除確認中だけ確認Popupを出し、Yes/Backの選択側を点滅させる。
    SetSaveUiAppearance(savePromptBubble_, deleteConfirm, {1.0f, 0.86f, 0.64f, 0.94f});

    SetSaveUiVisible(saveDeleteQuestionText_, deleteConfirm);

    const engine::Vector4 confirmSelectedColor = {0.08f, 0.44f + pulse * 0.18f, 0.96f, 1.0f};
    const engine::Vector4 confirmOtherColor = {0.28f, 0.20f, 0.14f, 0.70f};
    SetSaveUiAppearance(saveConfirmYesText_, deleteConfirm, deleteConfirmIndex_ == 0 ? confirmSelectedColor : confirmOtherColor);
    SetSaveUiAppearance(saveConfirmBackText_, deleteConfirm, deleteConfirmIndex_ == 1 ? confirmSelectedColor : confirmOtherColor);
}

// 空スロットは初期データで開始します。チュートリアルの完了記録がない場合は選択画面を飛ばします。
void TitleScene::StartSelectedSaveSlot() {
    auto* sceneManager = SceneManager::GetInstance();
    if (sceneManager->IsTransitioning()) {
        return; // 遷移中の再入力で、先に確定したスロットを変更しない。
    }

    // 確定した枠を有効化し、チュートリアルのクリア記録で開始シーンを決める。
    GameDataManager* saveData = GameDataManager::GetInstance();
    const GameDataManager::SaveSlotSummary summary = saveData->GetSlotSummary(currentSaveSlotIndex_);

    saveData->SetActiveSlot(currentSaveSlotIndex_);
    if (saveData->GetActiveSlot() != currentSaveSlotIndex_) {
        return; // 前のスロットの保存に失敗し、枠が切り替わらなかった場合は開始しない。
    }

    // 空の枠だけ新規データで始め、既存の枠は読み込んだ進行を使います。
    if (!summary.exists) {
        saveData->ResetAll();
    }

    // チュートリアルを表すステージID -1 がクリア済みならSELECT、未完了ならTUTORIALへ移る。
    const bool tutorialCleared = saveData->IsStageCleared(-1);
    DebugConsole::GetInstance()->AddLog(tutorialCleared ? "[Title] Start from stage select."
                                                        : "[Title] Start tutorial.");
    sceneManager->ChangeScene(tutorialCleared ? "SELECT" : "TUTORIAL");
}

void TitleScene::DeleteSelectedSaveSlot() {
    // 空枠の削除を避け、実際の削除結果をデバッグログへ残す。
    GameDataManager* saveData = GameDataManager::GetInstance();
    const GameDataManager::SaveSlotSummary summary = saveData->GetSlotSummary(currentSaveSlotIndex_);

    if (!summary.exists) {
        DebugConsole::GetInstance()->AddLog("[Title] Delete skipped: save slot is empty.");
        return;
    }

    const bool deleted = saveData->DeleteSlot(currentSaveSlotIndex_);
    DebugConsole::GetInstance()->AddLog(deleted ? "[Title] Save slot deleted." : "[Title] Save slot delete failed.");
}

void TitleScene::DrawSaveSlotUi() {
    // 暗幕は DrawUi で先に描くため、ここではカードと文字だけを重ねる。
    for (auto& sprite : titleUiSprites_) {
        if (sprite.get() != saveSelectBackdrop_) {
            sprite->Draw();
        }
    }
}

void TitleScene::Draw() {
    // 背景と配置物を描く。非Debug構成の一人称では、追従中の本体を描画パスから除く。
    bool isFirstPerson = false;
    engine::Camera* camera = CameraManager::GetInstance()->GetActiveCamera();
#ifndef _DEBUG
    if (camera->GetFollowTarget() && camera->GetFollowMode() == engine::Camera::FollowMode::kFirstPerson) {
        isFirstPerson = true;
    }
#endif

    // この描画で使う点光源とスポットライトを一度借り、後続の描画に渡す。
    const auto lighting = engine::SceneLighting::Capture();

    BeginWorldObjectDrawing(skybox_.get(), camera);

    auto& objects = objectManager_->GetObjects();

    // 不透明物体を先に描き、透明・霧・特殊材質はそれぞれ後段のパスへ回す。
    DrawSceneObjectPass(objects, materialRenderPolicy::Pass::kOpaque, lighting,
        player_, isFirstPerson, false, {});

    // 不透明物で深度を作った後に、地面の攻撃予告と弾、ライトの確認表示を描く。
    DrawEnemyTelegraphs(*this, lighting);
    lighting.Draw(*BulletManager::GetInstance(), &BulletManager::Draw);
    LightEditor::GetInstance()->Draw3D();

    // 透明物体と粒子の後、霧・GrabTextureを使う特殊材質を描画する。
    DrawSceneObjectPass(objects, materialRenderPolicy::Pass::kTransparent, lighting,
        player_, isFirstPerson, false, {});
    particleSystem_->Draw();

    DrawLocalFogObjects(objects, player_, isFirstPerson);
    const bool grabUpdated =
        DrawSpecialMaterialObjects(objects, BulletManager::GetInstance(), player_, isFirstPerson);
    DrawGpuParticles(camera, gpuParticleTexHandle_, grabUpdated);
}

// タイトルとセーブ選択の2D部品を、暗幕から設定画面まで順に重ねる。
void TitleScene::DrawUi() {
    BeginSpriteDrawing();

    // 初回案内を表示している間は専用のUIまで描き、タイトルメニューと設定画面は重ねません。
    if (controllerNoticeActive_) {
#ifdef USE_IMGUI
        // 編集停止中は案内の時間が進まないため、暗幕と案内を描かず背景を確認できるようにする。
        // 案内の状態は保持し、Playを押したフレームから通常の演出を表示する。
        const auto* sceneManager = GetSceneManager();
        if (sceneManager && !sceneManager->IsPlaying()) {
            return;
        }
#endif
        for (auto* sprite : controllerNoticeSprites_) {
            if (sprite) {
                sprite->Draw();
            }
        }
        return;
    }

    // 背景用の暗幕は、JSON配置と実行時生成のどちらでもカード・文字より先に一度だけ描画します。
    if (saveSelectBackdrop_) {
        saveSelectBackdrop_->Draw();
    }

    for (auto& sprite : sprites_) {
        if (sprite.get() != saveSelectBackdrop_) {
            sprite->Draw();
        }
    }

    DrawSaveSlotUi();

    // 設定画面が初期化済みなら、カードやメニューの上に描く処理を委ねる。
    if (settingsOverlay_) {
        settingsOverlay_->Draw();
    }
}

// シャドウマップ描画の実装
void TitleScene::DrawShadow() {
    // 背景の 3D 配置を ObjectManager の影描画へ委ねる。
    if (objectManager_) {
        objectManager_->DrawShadow();
    }
}
