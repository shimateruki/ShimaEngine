#pragma once
#include "Camera.h"
#include "IEditable.h"
#include "engine/utility/math/Math.h"
#include "Object3D.h"
#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace engine { class Object3D; }
namespace engine { class Object3DCommon; }
namespace engine { class PrimitiveDrawer; }
struct ID3D12GraphicsCommandList;

namespace engine { class DebugEditor; }

namespace engine {

// 担当：編集カメラの操作・設定保存と、Camera Objectのガイド・プレビューを管理する。
// 関連：Camera / CameraManager（視点）、SceneCameraSettings（保存設定）、DebugEditor（選択）
// 主な入口：Initialize / Update / DrawImGui / SaveSettings / PreparePreviewCamera
class CameraEditor : public IEditable {
public:
    enum class Mode {
        kGame,  // ゲーム用カメラ。
        kEditor // WASD操作の自由カメラ。
    };

    // 編集画面のカメラモード別設定。各モードの値を保持し、切替時に使用する設定を選ぶ。
    // 関連：CameraEditor（この型を使う機能の本体）
    struct Settings {
        Mode currentMode = Mode::kGame;
        engine::Camera::FollowMode gameFollowMode = engine::Camera::FollowMode::kAimable;

        engine::Camera::GameplayStyle gameplayStyle = engine::Camera::GameplayStyle::kFree;
        engine::Camera::ObstacleResponse obstacleResponse = engine::Camera::ObstacleResponse::kPreserveComposition;
        float guidedYawLimit = 10.0f;
        float guidedPitchLimit = 5.0f;
        float guidedReturnResponse = 5.0f;
        float guidedFov = 0.65f;
        float guidedLookAhead = 6.0f;
        float guidedDeadZoneWidth = .10f, guidedDeadZoneHeight = .10f;
        float guidedFramingResponse = 3.0f;

        // Gameモード用パラメータ。
        engine::Camera::BossFramingSettings bossFraming; // 対象ボスが指定された戦闘中だけ使用する。
        float distance = 15.0f;
        float height = 5.0f;
        bool stabilizeJumpHeight = true;
        float jumpHeightAllowance = 8.0f;
        CameraVisibilitySettings visibility;
        engine::Vector3 angle = { 25.0f, 0.0f, 0.0f };
        engine::Vector3 lockOnOffset = { 0.0f, 4.0f, -12.0f };

        // Orbitモード用パラメータ。
        float orbitRadius = 15.0f;
        engine::Vector3 orbitCenterOffset = engine::Vector3::kZero;
        float orbitCenterHeight = 5.0f;
        float orbitHeight = 5.0f;
        float orbitSpeed = 0.005f;
        float orbitStartAngleDeg = 0.0f;

        bool orbitGuideVisible = true;
        bool orbitCenterGizmoVisible = true;
        float orbitGuideMarkerSize = 0.45f;

        std::int32_t cameraSensitivity = 0;

        bool cameraGuideVisible = true;
        bool cameraBodyVisible = true;

        bool cameraPreviewVisible = false;
        std::int32_t cameraPreviewFps = 15;
        float cameraPreviewResolutionScale = 0.5f;

        float cameraGuideSize = 0.65f;
        float cameraFrustumLength = 6.0f;

        float cameraPreviewHeight = 180.0f;

        // Editorモード用パラメータ。
        float moveSpeed = 0.5f;
        float boostSpeed = 2.0f;
        float mouseSensitivity = 0.003f;
        engine::Vector3 fixedPointPos = { 0.0f, 5.0f, -15.0f };
        engine::Vector3 fixedPointAngle = engine::Vector3::kZero;

        // Editorカメラの保存用状態。
        engine::Vector3 editorCameraPos = { 0.0f, 5.0f, -15.0f };
        engine::Vector3 editorCameraAngle = engine::Vector3::kZero;
    };

public:
    /// カメラ編集の共有インスタンスを返す。
    static CameraEditor* GetInstance();

    /// 設定と自由カメラの保存状態を読み込む。
    void Initialize();

    /// 現在のカメラモードに応じて追従または自由移動を更新する。
    // boss はこの更新の構図調整に使う借用参照。省略時は通常の構図に戻す。isLockingOn は別の追従条件。
    void Update(engine::Object3D* player, bool isLockingOn, engine::Object3D* boss = nullptr);
    const engine::Camera::BossFramingSettings& GetBossFramingSettings() const { return settings_.bossFraming; }

    /// モード、視点、演出 Override の編集 UI を描画する。
    void DrawImGui() override;

    std::string GetName() override { return "Camera Editor"; }

    /// 現在のゲームカメラ設定と演出用OverrideをJSONへ保存する。
    void SaveSettings();

    /// 選択中のJSONからカメラ設定と演出用Overrideを復元する。
    void LoadSettings();

    /// 名前が入力バッファに収まれば編集対象を切り替える。未作成の設定は現在のモードを保った既定値で保存する。
    void LoadFile(const std::string& fileName);

    /// カメラ設定フォルダ内のJSON一覧を再収集する。
    void RefreshFileList();

    /// 自由カメラの位置・角度だけをEditor専用ファイルへ保存する。
    void SaveEditorState();

    /// Editor専用ファイルから自由カメラの位置・角度を復元する。
    void LoadEditorState();

    bool IsEditorMode() const { return settings_.currentMode == Mode::kEditor; }

    /// ゲーム視点と自由カメラを切り替える。
    void SetMode(Mode mode);

    Mode GetMode() const { return settings_.currentMode; }

    // 自由カメラのワールド位置と回転を設定する。変更時は保存を予約し、ブロック中は予約しない。
    void SetEditorCameraTransform(const engine::Vector3& position, const engine::Vector3& rotation);

    // 現在シーンにある Object の見た目、なければ当たり判定の範囲へ視点を合わせる。
    // 対象が無効または有効な範囲を持たなければ false。
    bool FocusSceneObject(engine::Object3D* object);

    /// 選択中の Camera Object に Editor 視点を合わせられたか返す。
    bool FocusSelectedCameraObject();

    // Game View にマウスがあるかを受け取り、自由カメラと周回ギズモの操作対象を判定する。
    void SetGameViewHovered(bool hovered) { isGameViewHovered_ = hovered; }

    // blocker のビットを有効・無効化し、編集中の自由カメラ状態の自動保存を抑制する。
    void SetEditorStateSaveBlocker(uint32_t blocker, bool enabled);

    // どれかの保存抑止フラグが立っている間は、自由カメラの状態を自動保存しない。
    bool IsEditorStateSaveBlocked() const { return editorStateSaveBlockers_ != 0; }

    /// <summary>
    /// 保存済みの名前を指定して、カメラの一時上書き演出を再生する。
    /// </summary>
    bool PlayOverrideCamera(engine::Camera* camera, const std::string& cameraName);

    // Camera ObjectをGhostRecorderなどから実カメラとして再生する。
    /// Camera Object の保存済み視点を実カメラで再生する。
    bool PlaySceneObjectCamera(engine::Camera* camera, engine::Object3D* cameraObject);

    /// Camera Object の切替と復帰の時間を秒で指定し、ブレンド方式も選ぶ。
    bool PlaySceneObjectCamera(
        engine::Camera* camera,
        engine::Object3D* cameraObject,
        float blendInDuration,
        float blendOutDuration,
        std::int32_t easing);

    /// <summary>Camera Object内で参照するEye・注視対象も含めて再生可能か検証する。</summary>
    bool ValidateSceneObjectCamera(const engine::Object3D* cameraObject, std::string& issue) const;

    /// Camera Object の上書きを解除する。次のカットへ移る場合は画角と開始前の控えを保持する。
    void StopSceneObjectCamera(engine::Camera* camera, bool switchingToNextShot = false);

    /// Inspector で選択中の Camera Object を設定する。所有権は移さない。
    void SetSelectedCameraObject(engine::Object3D* cameraObject);

    /// 現在選択中の Camera Object を返す。
    engine::Object3D* GetSelectedCameraObject() const;
    // Camera Object の発火範囲をギズモで編集するか返す。
    bool IsEditingRegionGizmo() const { return editRegionGizmo_; }
    void SetEditingRegionGizmo(bool enabled) { editRegionGizmo_ = enabled; }
    // 領域ギズモを拡縮操作にするかを、UIから編集する参照で返す。
    bool& RegionGizmoScaleMode() { return regionGizmoScale_; }
    /// 範囲だけを動かす。trueなら通常のTransformギズモを同時に描画しない。
    bool DrawRegionGizmo(const engine::Vector2& offset, const engine::Vector2& size,
        bool snapEnabled, float snap, DebugEditor* editor);

    // Camera Objectの保存済み設定から、実際の視点と注視点を解決します。
    bool ResolveSceneCameraPose(const engine::Object3D* cameraObject, engine::Vector3& eye, engine::Vector3& target) const;

    // 保存設定にあるゲーム用カメラの感度値を返す。
    std::int32_t GetCameraSensitivity() const { return settings_.cameraSensitivity; }
#ifdef USE_IMGUI

    // この一連のポインターは ImGui から表示・ギズモ設定を編集するための借用参照。
    bool* GetCameraGuideVisiblePtr() { return &settings_.cameraGuideVisible; }

    bool* GetCameraPreviewVisiblePtr() { return &settings_.cameraPreviewVisible; }

    bool* GetCameraBodyVisiblePtr() { return &settings_.cameraBodyVisible; }

    bool* GetOrbitGuideVisiblePtr() { return &settings_.orbitGuideVisible; }

    bool* GetOrbitGizmoVisiblePtr() { return &settings_.orbitCenterGizmoVisible; }
#endif

    void SetCameraSensitivity(std::int32_t val) {
        settings_.cameraSensitivity = val;
        // 感度は変更と同時に保存する。自由カメラの姿勢に使う保存予約とは別の経路。
        SaveSettings();
    }

    /// Orbit 視点の軌道ガイドを描画し、描画数を上限内で加算する。
    void DrawOrbitGuide(PrimitiveDrawer& primitiveDrawer, ID3D12GraphicsCommandList* commandList, std::int32_t& instanceCount, std::int32_t maxDrawLimit);

    /// カメラ本体と視錐台のガイドを描画する。
    void DrawCameraGuide(PrimitiveDrawer& primitiveDrawer, ID3D12GraphicsCommandList* commandList, std::int32_t& instanceCount, std::int32_t maxDrawLimit);

    /// カメラ表示モデルの生成に使う共通描画情報を設定する。
    void SetObject3DCommon(engine::Object3DCommon* common);

    /// シーン上のカメラ位置にモデルギズモを描画する。
    void DrawCameraModelGizmos(ID3D12Resource* pointLightResource, ID3D12Resource* spotLightResource);

    /// Game View 内で Orbit 中心を編集するギズモを描画する。
    void DrawOrbitCenterGizmo(const engine::Vector2& gameViewOffset, const engine::Vector2& gameViewSize, bool snapEnabled, float snapValue);

    // ImGui上で実際に見えているプレビューだけを、指定FPSで更新します。
    void BeginPreviewUiFrame();

    /// Scene Camera プレビューウィンドウの表示状態を通知する。
    void SetSceneCameraPreviewWindowVisible(bool visible);

    /// 選択中の Scene Camera がプレビュー可能か返す。
    bool HasSceneCameraPreviewTarget() const;
#ifdef USE_IMGUI
    // 経路付きカメラを選んでいるとき、既存の選択カメラ映像ウィンドウに表示する。
    void DrawRailPreviewControls();
    // プレビューで使った仮のプレイヤー位置を、画像のスクリーン座標へ重ねる。
    void DrawRailPreviewMarker(const engine::Vector2& imageOrigin, const engine::Vector2& imageSize) const;
#endif

    /// フレームレート制限を踏まえ、通常カメラの再描画が必要か返す。
    bool ShouldRenderCameraPreview() const;

#ifdef USE_IMGUI
    // Game Viewを描く前に、選択カメラのプレビューと模型に共通の回転を用意する。
    void PrepareSceneCameraPreviewForFrame(float aspectRatio);
    engine::Camera* GetPreparedSceneCameraPreview() const { return preparedSceneCameraPreview_; }
    // 配置模型と軸表示の向きを求める。映像を表示中なら、その映像の回転を優先する。
    bool ResolveSceneCameraDisplayBasis(const engine::Object3D& object, engine::Matrix4x4& basis) const;
#endif

    /// プレビュー描画の時刻と対象種別を記録する。
    void NotifyCameraPreviewRendered(bool sceneCameraPreview);

    // Scene差し替え時に、破棄済みObjectへの選択とPreview更新履歴を無効化します。
    void InvalidatePreviewForSceneChange();

    /// 現在設定を用いたプレビューカメラを指定アスペクト比で準備する。
    engine::Camera* PreparePreviewCamera(float aspectRatio);

    /// 演出用 Camera Object のプレビューカメラを準備する。
    engine::Camera* PrepareCinematicPreviewCamera(float aspectRatio);

private:
    /// WASD とマウス入力で自由カメラを移動する。
    void UpdateFreeCamera(engine::Camera* camera);

    /// 保存した開始角を Orbit カメラへ適用する。
    void ApplyOrbitStartAngle(engine::Camera* camera, bool resetSmoothing);

    /// 現在視点から Orbit の開始角を取得する。
    void CaptureOrbitStartFromCurrentCamera(engine::Camera* camera);

    /// ワールド座標から Orbit 中心設定を更新する。
    void SetOrbitCenterFromWorld(const engine::Vector3& center);

    /// ワールド座標から Orbit 開始視点の設定を更新する。
    void SetOrbitStartFromWorld(const engine::Vector3& startEye);

    /// Orbit 設定から中心と開始視点を復元する。
    engine::Vector3 GetOrbitCenter() const;

    engine::Vector3 GetOrbitStartEye() const;

    /// 編集中のカメラ設定から視点と向きを解決する。
    engine::Vector3 GetConfiguredCameraEye() const;

    engine::Vector3 GetConfiguredCameraForward() const;

    /// 表示中のプレビューで用いる視点と向きを返す。
    engine::Vector3 GetPreviewCameraEye() const;

    engine::Vector3 GetPreviewCameraForward() const;

    const char* GetPreviewCameraLabel() const;

    // 保存済みの名前から現シーンの実体を探し、シーン切り替え後の古いポインタを使わない。
    engine::Object3D* FindSceneObjectByName(const std::string& name) const;

    /// 保存済み Override の参照先 Object を実行時参照へ解決する。
    engine::Camera::CameraOverrideParams MakeRuntimeOverrideParams(
        const engine::Camera::CameraOverrideParams& params,
        engine::Object3D* fallbackEyeObject = nullptr) const;

    /// 演出用視点の位置と注視点をプレビュー向けに求める。
    bool ResolveCinematicPreviewPose(engine::Vector3& eye, engine::Vector3& target) const;

    /// Camera Object の設定から実行時 Override を構築する。
    engine::Camera::CameraOverrideParams MakeRuntimeOverrideParams(const engine::Object3D* cameraObject) const;

    /// Override の参照先を含めて視点と注視点を解決する。
    engine::Vector3 ResolveOverrideEye(const engine::Camera::CameraOverrideParams& params) const;

    // ターゲットの種類に応じて追従対象・視点前方・固定点を選ぶ。
    engine::Vector3 ResolveOverrideTarget(const engine::Camera::CameraOverrideParams& params) const;

    engine::Vector3 GetConfiguredCameraRight(const engine::Vector3& forward) const;

    engine::Vector3 GetConfiguredCameraUp(const engine::Vector3& forward, const engine::Vector3& right) const;

    /// 線ガイドを細い箱として描くための変換行列を作る。
    engine::Matrix4x4 MakeLineBoxMatrix(const engine::Vector3& start, const engine::Vector3& end, float thickness) const;

    /// カメラのモデルギズモがなければ生成する。
    void EnsureCameraModelGizmo(std::unique_ptr<engine::Object3D>& gizmo, const std::string& name);

    /// ギズモへ視点、向き、大きさ、色を反映する。
    void ApplyCameraModelGizmo(engine::Object3D* gizmo, const engine::Vector3& eye, const engine::Vector3& forward, float sizeScale, const engine::Vector4& color);

    /// 視野角とクリップ距離を指定してプレビューカメラを構成する。
    engine::Camera* ConfigurePreviewCamera(
        const engine::Vector3& eye,
        const engine::Vector3& target,
        float aspectRatio,
        float fovY,
        float nearClip,
        float farClip);

#ifdef USE_IMGUI
    // 表示中の選択カメラに対してだけ、映像が使うビュー行列の逆変換を返す。
    const engine::Matrix4x4* GetSceneCameraPreviewToWorld(const engine::Object3D& object) const;
    bool ShouldRenderSceneCameraPreview() const;
    engine::Camera* preparedSceneCameraPreview_ = nullptr; // そのフレームの映像描画へ渡す借用参照。
    engine::Matrix4x4 sceneCameraPreviewToWorld_{}; // 間引き中も直前に表示した映像の回転を保持する。

    struct RailPreviewPath {
        engine::Vector3 subjectStart{}, subjectEnd{}; // 道として保存された始点・終点。
        engine::Vector3 seekStart{}, seekEnd{};       // 補間の手前・先を含む確認範囲。
        engine::Vector3 eyeStart{}, eyeEnd{};         // 配置カメラを結ぶ基準レール。
    };
    bool ResolveRailPreviewPath(RailPreviewPath& path) const;
    engine::Camera* PrepareRailPreviewCamera(float aspectRatio, const RailPreviewPath& path);

    bool railPreviewEnabled_ = true; // 選択カメラの映像を、経路プレビューとして表示する。
    float railPreviewSeek_ = 0.0f; // 保存しない位置。0〜1は確認範囲の手前から先まで。
    std::unique_ptr<engine::Object3D> railPreviewSubject_; // 描画や衝突管理に登録しない仮の追従対象。
    std::string railPreviewStatus_; // 最後に描画した映像のカメラと補間割合。
    engine::Vector3 railPreviewMarkerNdc_{}; // 最後に描画した映像内での仮プレイヤー位置。
#endif

    // 選択中カメラのプレビュー表示と操作パネルを描画する。
    void DrawCameraPreviewPanel();

    /// 保存済み設定の位置と向きをプレビューカメラへ反映する。
    void ApplyConfiguredCameraPreview(engine::Camera* camera) const;

    /// 指定時刻からプレビューの更新周期が経過したか返す。
    bool IsPreviewUpdateDue(
        const std::chrono::steady_clock::time_point& lastRenderTime,
        bool hasRenderedFrame) const;

    /// 通常・演出用のプレビュー描画履歴を無効にする。
    void InvalidateCameraPreviews();

private:
    CameraEditor() = default;

    ~CameraEditor() = default;

    CameraEditor(const CameraEditor&) = delete;

    const CameraEditor& operator=(const CameraEditor&) = delete;

    Settings settings_;
    char fileNameBuffer_[64] = "camera_settings.json";

    const std::string kDirectoryPath_ = "Resources/json/camera/";
    const std::string kEditorStatePath_ = "output/editor_state/editor_camera_state.json";
    std::vector<std::string> fileList_;

    bool isGameViewHovered_ = false;
    bool isDraggingOrbitCenterGizmo_ = false;
    bool editRegionGizmo_ = false;
    bool regionGizmoScale_ = false;
    nlohmann::json regionGizmoBefore_;
    std::string regionGizmoObjectId_;
    std::int32_t orbitEditGizmoTarget_ = 1; // 周回ギズモの編集対象。

    std::map<std::string, engine::Camera::CameraOverrideParams> overrideParamsMap_;

    uint32_t editorStateSaveBlockers_ = 0;
    bool editorStateDirty_ = false;
    std::chrono::steady_clock::time_point editorStateSaveReadyAt_{};

    std::string selectedOverrideName_ = "";
    engine::Object3D* selectedCameraObject_ = nullptr;

    float activeSceneCameraExitDuration_ = 0.30f; // プレビュー終了時の復帰ブレンド秒数。
    bool activeSceneCameraBlendFov_ = false;
    bool hasSceneCameraProjectionBackup_ = false;
    float sceneCameraBackupFovY_ = 0.45f;
    float sceneCameraBackupNearClip_ = 0.1f;
    float sceneCameraBackupFarClip_ = 1000.0f;

    char newOverrideNameBuffer_[64] = "";

    engine::Object3D* targetPlayer_ = nullptr;

    engine::Camera previewCamera_;
    bool previewCameraInitialized_ = false;

    bool cameraPreviewPanelVisibleThisFrame_ = false;
    bool sceneCameraPreviewWindowVisibleThisFrame_ = false;

    bool hasRenderedCameraPreview_ = false;
    bool hasRenderedSceneCameraPreview_ = false;

    std::chrono::steady_clock::time_point lastCameraPreviewRenderTime_{};
    std::chrono::steady_clock::time_point lastSceneCameraPreviewRenderTime_{};

    engine::Object3DCommon* object3dCommon_ = nullptr;
    std::unique_ptr<engine::Object3D> gameCameraModelGizmo_;
};

} // namespace engine
