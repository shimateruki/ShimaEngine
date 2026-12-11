#pragma once
#include <cstdint>

#include "IEditable.h"
#include "engine/utility/math/Math.h"
#include <cstddef>
#include <string>
#include <vector>

namespace engine { class DirectXCommon; }
namespace engine { class Object3D; }
namespace engine { class SceneManager; }

namespace engine {

// 担当：VFX確認用の床・照明・カメラと、再生操作・計測表示を管理する。
// 関連：各VFX Editor（利用）、CameraEditor / LightManager（環境）、SceneManager（配置）
// 主な入口：Initialize / Update / DrawImGui / EnableForToolPreview / ReturnToScene
class EffectPreviewStage : public IEditable {
public:
    enum class ToolKind {
        kNone,
        kCpuParticle,
        kGpuParticle,
        kMeshEffect,
        kVfxSequence,
        kDebris,
        kTrail
    };

    // プレビュー時間軸へ表示する区間と色。これ自体はゲームのイベントを発火しない。
    // 関連：EffectPreviewStage（この型を使う機能の本体）
    struct TimelineEvent {
        std::string label;

        // プレビュー開始からの秒数。終了時刻は開始時刻以上を想定する。
        float startTime = 0.0f;
        float endTime = 0.0f;
        engine::Vector4 color = { 0.35f, 0.75f, 1.0f, 1.0f };
    };

    // 呼出元が提供したプレビュー計測値。CPU/GPU はミリ秒、frameDeltaSeconds は秒。
    // 関連：EffectPreviewStage（この型を使う機能の本体）
    struct PerformanceMetrics {
        // falseのとき測定値は呼び出し元から提供されていない。
        bool available = false;
        std::int32_t particleCount = 0;
        float cpuTimeMs = 0.0f; // 呼出元から渡されたCPU計測値（ミリ秒）。
        float gpuTimeMs = 0.0f; // 呼出元から渡されたGPU計測値（ミリ秒）。
        float frameDeltaSeconds = 0.0f; // 対象フレームの経過秒数。
        float fps = 0.0f;
        size_t memoryBytes = 0;
    };

    /// 各エフェクトツールから共有して使うプレビューStageのシングルトンを返す。
    static EffectPreviewStage* GetInstance();

    /// プレビュー用Object生成に必要なシーンと描画共通参照を保持する。
    void Initialize(engine::SceneManager* sceneManager, engine::DirectXCommon* dxCommon);

    // プレビュー空間と再生状態を更新する。
    void Update();

    // 床、カメラ、照明などのプレビュー設定画面を描画する。
    void DrawImGui() override;

    // 各ツールが報告したイベントと再生操作を時間軸に表示する。
    void DrawTimelineWindow();

    std::string GetName() override { return "Effect Preview Stage"; }

    bool IsEnabled() const { return enabled_; }
#ifdef USE_IMGUI

    bool* GetGridVisiblePtr() { return &showGrid_; }

    bool* GetAxesVisiblePtr() { return &showAxes_; }
#endif

    bool IsLoopEnabled() const { return loopPreview_; }

    // 停止中は進行量を 0 にする。表示欄に出す設定倍率が必要なときは GetConfiguredPlaybackSpeed を使う。
    float GetPlaybackSpeed() const { return transportPlaying_ ? playbackSpeed_ : 0.0f; }

    float GetConfiguredPlaybackSpeed() const { return playbackSpeed_; }

    bool IsTransportPlaying() const { return transportPlaying_; }

    /// 床、グリッド、接地型プレビューが共有する基準位置を返す。
    engine::Vector3 GetGroundPosition() const;

    /// Mesh EffectやParticleを半分埋めずに確認するため、床から中心高さを加えた位置を返す。
    engine::Vector3 GetPreviewPosition() const;

    // 各番号は対応する操作要求のたびに増える。ツール側は前回見た番号との差で新しい要求を検出する。
    std::int32_t GetPlayRequestSerial() const { return playRequestSerial_; }

    std::int32_t GetStopRequestSerial() const { return stopRequestSerial_; }

    std::int32_t GetSeekRequestSerial() const { return seekRequestSerial_; }

    /// シーク要求先の時刻。単位は秒。
    float GetSeekTargetTime() const { return seekTargetTime_; }

    /// <summary>ツールの現在状態をタイムラインへ報告する。時刻・長さは秒、性能時間はミリ秒。</summary>
    /// <remarks>ツールまたはタイトルが変わると計測結果と重複シーク判定をリセットする。</remarks>
    void ReportToolState(
        ToolKind toolKind,
        const std::string& title,
        float currentTime,
        float duration,
        bool isPlaying,
        std::int32_t activeCount,
        const std::vector<TimelineEvent>& events = {},
        const PerformanceMetrics& performance = {});

    /// プレビュー中だけカメラを見やすい位置へ移動し、終了時に戻せるようにする。
    void ApplyCameraOverride();

    // 次の更新でプレビューカメラを中央へ戻すよう予約する。
    void RequestCameraRecenter() { recenterCameraRequested_ = true; }

    /// <summary>隔離プレビューを開始する。初回入場時だけシーンのカメラ状態を退避する。</summary>
    void EnableForToolPreview();

    /// 隔離プレビューを終了し、開始前のカメラ・照明・Skyboxへ直ちに戻す。
    void ReturnToScene();

private:
    EffectPreviewStage() = default;

    ~EffectPreviewStage() override = default;

    EffectPreviewStage(const EffectPreviewStage&) = delete;

    EffectPreviewStage& operator=(const EffectPreviewStage&) = delete;

private:
    /// エフェクトの接地感や大きさを確認するための床Objectを作成する。
    void CreateFloor();

    // プレビュー空間の終了時に専用床を除去する。
    void RemoveFloor();

    // 専用床と環境Objectを名前から探す。見つからない場合は nullptr。
    engine::Object3D* FindFloor() const;

    // 通常 Scene の Object と区別するため、編集環境の固定名で探す。
    engine::Object3D* FindEnvironmentObject(const std::string& name) const;

    // 背景用Objectの生成、姿勢・色・表示状態の反映。
    void CreateEnvironmentObject(const std::string& name);

    // 環境の配置と色だけを更新し、モデルや材質設定は生成時の共通値を保つ。
    void UpdateEnvironmentObject(const std::string& name, const engine::Vector3& translate, const engine::Vector3& scale, const engine::Vector4& color);

    void SetEnvironmentObjectVisible(const std::string& name, bool visible);

    // 選択したスタジオ背景と照明のプリセットを反映する。
    void ApplyStudioPreset(std::int32_t presetIndex);

    // プレビュー用照明を適用し、終了時には退避した照明へ戻す。
    void ApplyStudioLighting();

    // プレビュー開始前に保存した光と空の設定へ一度だけ戻す。
    void RestoreStudioLighting();

    // プレビュー背景色を描画基盤へ反映する。
    void ApplyBackgroundColor();

    // シーンのカメラ状態をプレビュー入場時に保存する。
    void CaptureCameraState();

    /// プレビュー開始前に保存したカメラ状態へ戻す。
    void RestoreCameraState();

    // プレビュー対象が見える位置と方向へカメラを置く。
    void PlaceCameraAtPreview();

    // ツールが報告した計測値を蓄積／リセットする。
    void UpdatePerformanceMeasurement(const PerformanceMetrics& performance);

    // 計測を止める操作では結果を残せるよう、実行状態と表示結果を分けて初期化する。
    void ResetPerformanceMeasurement(bool clearResult);

private:
    engine::SceneManager* sceneManager_ = nullptr; // 現在シーンの取得元。借用参照。
    engine::DirectXCommon* dxCommon_ = nullptr;

    bool enabled_ = false;
    bool isolatedSpace_ = true;
    bool moveCameraOnEnter_ = true;

    bool showFloor_ = true;
    bool showGrid_ = true;
    bool showAxes_ = true;

    bool studioLighting_ = true;
    bool loopPreview_ = true;

    bool wasEnabled_ = false;

    bool hasCapturedCamera_ = false;
    bool hasPlacedCamera_ = false;
    bool recenterCameraRequested_ = false;

    bool studioLightingApplied_ = false;
    bool hasCapturedLighting_ = false;

    bool transportPlaying_ = true;
    float playbackSpeed_ = 1.0f;

    float floorSize_ = 20.0f;
    float gridSpacing_ = 1.0f;
    float stageRadius_ = 35.0f;
    float previewCenterHeight_ = 1.0f;

    float cameraDistance_ = 14.0f;
    float cameraHeight_ = 5.5f;
    float cameraAzimuthDegrees_ = 35.0f;
    float cameraTargetHeight_ = 1.5f;

    float studioLightIntensity_ = 1.35f;
    float studioAmbientIntensity_ = 0.42f;

    engine::Vector3 origin_ = engine::Vector3::kZero;
    engine::Vector3 isolatedBase_ = { 2048.0f, 2048.0f, 2048.0f };

    engine::Vector3 storedEye_ = engine::Vector3::kZero;
    engine::Vector3 storedTarget_ = engine::Vector3::kZero;
    engine::Vector3 storedRotation_ = engine::Vector3::kZero;

    engine::Vector4 backgroundColor_ = { 0.095f, 0.105f, 0.125f, 1.0f };
    engine::Vector4 floorColor_ = { 0.20f, 0.215f, 0.24f, 1.0f };
    engine::Vector4 minorGridColor_ = { 0.30f, 0.32f, 0.35f, 1.0f };
    engine::Vector4 majorGridColor_ = { 0.46f, 0.49f, 0.54f, 1.0f };

    engine::Vector4 xAxisColor_ = { 0.82f, 0.22f, 0.20f, 1.0f };
    engine::Vector4 yAxisColor_ = { 0.32f, 0.75f, 0.32f, 1.0f };
    engine::Vector4 zAxisColor_ = { 0.22f, 0.42f, 0.88f, 1.0f };

    engine::Vector4 studioLightColor_ = { 1.0f, 0.965f, 0.90f, 1.0f };
    engine::Vector3 studioLightDirection_ = { -0.45f, -1.0f, 0.35f };

    engine::Vector4 storedDirectionalColor_ = {};
    engine::Vector3 storedDirectionalDirection_ = {};
    engine::Vector3 storedAmbientColor_ = {};
    float storedDirectionalIntensity_ = 0.0f;
    float storedVolumetricIntensity_ = 0.0f;

    std::int32_t storedEnableFog_ = 0;
    bool storedSkyboxEnabled_ = false;

    std::int32_t studioPresetIndex_ = 0;

    std::int32_t playRequestSerial_ = 0; // 再生要求の番号。各ツールが処理済み番号と比較する。
    std::int32_t stopRequestSerial_ = 0; // 停止要求の番号。
    std::int32_t seekRequestSerial_ = 0; // シーク要求の番号。

    std::int32_t storedCameraMode_ = 0;

    ToolKind activeToolKind_ = ToolKind::kNone;
    std::string activeToolTitle_ = "プレビュー未選択";

    float reportedCurrentTime_ = 0.0f;
    float reportedDuration_ = 1.0f; // 現在確認している演出の長さ（秒）。

    float seekTargetTime_ = 0.0f;
    float timelineScrubTime_ = 0.0f;

    bool reportedPlaying_ = false;
    bool timelineScrubbing_ = false;

    float lastDispatchedSeekTarget_ = -1.0f; // 直近に通知したシーク秒数。負値は未通知。
    double lastSeekDispatchTimestamp_ = -1.0;

    std::int32_t reportedActiveCount_ = 0;
    float timelinePixelsPerSecond_ = 220.0f;
    std::vector<TimelineEvent> reportedEvents_;

    PerformanceMetrics reportedPerformance_{};
    PerformanceMetrics measuredPerformance_{};

    bool performanceMeasurementRunning_ = false;
    bool performanceMeasurementValid_ = false;

    std::int32_t performanceWarmupFrames_ = 30;
    std::int32_t performanceSampleFrames_ = 120;

    std::int32_t performanceWarmupProgress_ = 0;
    std::int32_t performanceSampleProgress_ = 0;

    double performanceCpuTimeAccumMs_ = 0.0;
    double performanceGpuTimeAccumMs_ = 0.0;
    double performanceElapsedSeconds_ = 0.0; // 計測開始からの経過秒数。
    double performanceParticleCountAccum_ = 0.0;

    ToolKind performanceMeasurementTool_ = ToolKind::kNone;
};

} // namespace engine
