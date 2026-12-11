#pragma once
#include <cstdint>
#include <filesystem>
#include "Object3D.h"
#include "engine/utility/math/Math.h"
#include "IEditable.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace engine { class SceneManager; }

namespace engine {

// ゴースト再生用の1サンプル分のTransformとイベントを保持する。再生時は60サンプルを1秒として扱う。
// 関連：GhostRecorder（この型を使う機能の本体）
struct GhostFrame {
    engine::Vector3 position;
    engine::Vector3 rotation;
    engine::Vector3 scale = { 1.0f, 1.0f, 1.0f };
    std::int32_t eventId = 0; // 0はイベントなし。非0なら通過時に対象のOnRecordEventへ渡す。
};


// 担当：Objectやカメラの動きを記録し、経路生成・保存・再生確認を行う。
// 関連：GhostFrame（サンプル）、Object3D（借用する対象）、SceneManager（生存確認）
// 主な入口：Initialize / Update / Play / Stop / Save / Load
// 対象とSceneManagerは借用する。シーンから対象が消えた場合は参照を解除する。
class GhostRecorder : public IEditable {
public:
    enum class State {
        kIdle,       // 待機中
        kRecording,  // 録画中
        kPlaying     // 再生中
    };

    // 始終点と中継点から記録フレームを生成する設定。相対生成の基準と区間補間方式も保持する。
    // 関連：GhostRecorder（この型を使う機能の本体）
    struct GenerationParams {
        engine::Vector3 startPos = engine::Vector3::kZero;
        engine::Vector3 startRot = engine::Vector3::kZero;
        engine::Vector3 startScale = { 1.0f, 1.0f, 1.0f };

        std::int32_t startEventId = 0;
        // 始点の姿勢のまま待機する秒数です。移動にかかる秒数には含めません。
        float startWaitTime = 0.0f;
        float startDurationToNext = 1.0f; // 始点から次点へ移動する秒数。
        std::int32_t startEasingToNext = 0;

        engine::Vector3 endPos = engine::Vector3::kZero;
        engine::Vector3 endRot = engine::Vector3::kZero;
        engine::Vector3 endScale = { 1.0f, 1.0f, 1.0f };

        std::int32_t endEventId = 0;
        float endWaitTime = 0.0f;

        engine::Vector3 anchorOffsetPos = engine::Vector3::kZero;
        engine::Vector3 anchorOffsetRot = engine::Vector3::kZero;

        // 経路生成の中継点。waitTime はその点での待機秒、durationToNext は次点までの移動秒。
        // 関連：GhostRecorder（この型を使う機能の本体）
        struct Waypoint {
            engine::Vector3 pos;
            engine::Vector3 rot;
            engine::Vector3 scale = { 1.0f, 1.0f, 1.0f };
            std::int32_t eventId = 0;
            float waitTime = 0.0f;
            float durationToNext = 1.0f; // 次の中継点へ移動する秒数。
            std::int32_t easingToNext = 0;
        };

        std::vector<Waypoint> waypoints;

        bool generateRelative = false;
        bool useSpline = true;
    };

public:
    /// <summary>記録内容と再生状態を初期化する。既存のメモリ上の記録は破棄される。</summary>
    void Initialize(engine::SceneManager* sceneManager);

    // 記録・再生を進め、参照中の対象がシーンから消えた場合は解除する。
    void Update(float deltaTime = 1.0f / 60.0f);

    // 記録、再生、軌跡編集の操作画面を描画する。
    void DrawImGui() override;

    std::string GetName() override { return "Ghost Recorder (Cinematic/Path)"; }

    // 記録済み経路を指定した画面領域へ重ねて描画する。読み取り専用では編集操作を受け付けない。
    void DrawPreview(const engine::Matrix4x4& viewProjection, const engine::Vector2& offset, const engine::Vector2& size, bool isReadOnly = false);

    // 軌跡上にObjectの姿勢を複製表示する。
    void DrawObjectGhostPreview(ID3D12Resource* pointLightResource, ID3D12Resource* spotLightResource);

    /// <summary>記録・再生するシーン内Objectを指定する。所有権は移さない。</summary>
    void SetTarget(engine::Object3D* target);

    // 対象への借用参照を解除する。
    void ClearTarget();

    engine::Object3D* GetTarget() const { return target_; }

    void SetSceneManager(engine::SceneManager* sceneManager) { sceneManager_ = sceneManager; }

    // 軌跡プレビューへ渡せる記録があるかを返す。
    bool HasPreviewData() const;

    State GetState() const { return state_; }

    /// <summary>Resources/json/animation内の記録を読み込み、対象へ再生する。</summary>
    /// <param name="fileName">拡張子を除いたJSONファイル名。</param>
    /// <param name="loop">終端の次に先頭へ戻す場合はtrue。</param>
    /// <param name="isRelative">開始時の対象位置を基準に軌跡を適用する場合はtrue。</param>
    /// <param name="isCinematic">対象を非表示にし、演出カメラとして再生する場合はtrue。</param>
    void Play(const std::string& fileName, bool loop, bool isRelative, bool isCinematic);

    /// <summary>再生を止める。相対再生中にautoResetがtrueなら開始時の姿勢へ戻す。</summary>
    void Stop(bool autoReset = true);

    /// <summary>メモリ上の記録と生成パラメータをResources/json/animationへ保存する。</summary>
    /// <remarks>記録が空、またはファイルを開けない場合は保存しない。</remarks>
    bool SaveFile(const std::filesystem::path& path) const;

    /// <summary>同じ場所のJSONを読み込む。ファイルがなければ現在の記録を維持する。</summary>
    void Load(const std::string& fileName);

    // 読み込み成功時だけ再生フレームと経路設定を差し替える。
    bool LoadFile(const std::filesystem::path& path);

    std::int32_t GetTotalFrames() const { return static_cast<std::int32_t>(frames_.size()); }

    /// <summary>60サンプルを1秒として、最初から最後のサンプルまでの秒数を返す。</summary>
    float GetDurationSeconds() const;

    // 指定サンプルの姿勢を対象に反映する。
    void EvaluateAtFrame(std::int32_t frameIndex);

    /// <summary>指定時刻の姿勢を補間して適用する。時刻は記録範囲に丸める。</summary>
    /// <param name="dispatchEvents">trueならpreviousTimeSecondsからtimeSecondsまでに通過したイベントを通知する。</param>
    /// <param name="previousTimeSeconds">イベント検出区間の始点。逆方向の評価では通知しない。</param>
    void EvaluateAtTime(float timeSeconds, bool dispatchEvents = false, float previousTimeSeconds = 0.0f);

    // 対象または相対生成アンカーから再生の基準姿勢を取得する。
    void CaptureBasePose();

    // 保存した対象姿勢を復元する。
    void RestoreBasePose();

    // 経路編集の履歴を一段戻す／進める。
    void PerformUndo();

    // エディター共通の履歴へ委譲し、他ツールとの操作順を維持する。
    void PerformRedo();

    // 現在選択しているピンのイベントIDを返す。
    std::int32_t GetCurrentEventId() const;
    // 接地結果だけを受け取り、EngineからPlayer型へ依存しない。
    void SetPlayerRiding(bool riding) { playerRiding_ = riding; }

    bool IsPinSelected() const { return selectedPinType_ != SelectedPinType::kNone; }

    // 選択中の経路ピンを削除する。
    void DeleteSelectedPin();

    // ピンの選択状態だけを解除する。
    void DeselectPin();

    // ファイルを読み直さず、現在の記録を再生する。
    void PlayFromMemory(bool loop, bool isCinematic);

private:
    // 対象の動きのサンプル採取を開始／終了する。
    void StartRecording();

    // 収録済みフレームは保持し、状態だけ待機へ戻す。
    void StopRecording();

    // 読み込み済みフレームを再生状態へ移す。
    void StartPlayingInternal();

    // フレームのTransformを対象へ適用する。
    void ApplyFrameTransform(const GhostFrame& frame);

    // 演出カメラ用の対象表示と視点を切り替える。
    void StartCinematicPlayback();

    // 再生終了時は CameraEditor が退避した投影条件へ戻す。
    void StopCinematicPlayback();

    // 編集パラメータの履歴を記録し、Undo/Redo へ渡す。
    void SaveHistory();

    // 操作前の退避値がある場合だけ一件のトランザクションとして登録する。
    void CommitHistory(const std::string& label);

    // 実際に値が変わった操作だけ登録し、破棄後に Undo が走っても触れないよう寿命を監視する。
    void RegisterHistory(const GenerationParams& before, const GenerationParams& after, const std::string& label);

    // 経路の曲線補間とプレビュー用サンプル生成。
    engine::Vector3 CatmullRom(const engine::Vector3& p0, const engine::Vector3& p1, const engine::Vector3& p2, const engine::Vector3& p3, float t);

    engine::Vector3 GetSplinePoint(const std::vector<engine::Vector3>& points, float t);

    // 透視除算を含む座標変換を行い、経路の画面投影に使う。
    engine::Vector3 TransformCoord(const engine::Vector3& vec, const engine::Matrix4x4& mat);

    // 録画済みならフレームを補間し、未録画なら編集用ウェイポイントから見本を作る。
    std::vector<GhostFrame> BuildPreviewSamples(std::int32_t sampleCount);

    // 借用中の対象が現在のシーンに残っているか検査する。
    bool IsTargetInCurrentScene() const;

    // シーン切り替え後の対象とアンカーの古いポインタを破棄する。
    void ClearTargetIfMissingFromScene();

private:
    engine::SceneManager* sceneManager_ = nullptr; // 現在シーンの取得元。借用参照。
    engine::Object3D* target_ = nullptr; // 記録・再生するObject。借用参照。

    std::vector<GhostFrame> frames_;
    State state_ = State::kIdle;

    size_t currentFrameIndex_ = 0; // 現在評価中の記録サンプル番号。
    float playbackTimeSeconds_ = 0.0f; // 経路の再生位置（秒）。
    // 開始予定時刻の姿勢を一度置くまで経過秒を加算しないためのフラグです。
    bool firstPlaybackFramePending_ = false;
    bool playerRiding_ = false;
    // 最初の乗車を済ませたかを保持し、RideToEndで降りた後も終点まで進めます。
    bool ridePlaybackStarted_ = false;
    bool isLoop_ = false;
    bool isRelative_ = true;
    bool isLocalSpace_ = false;
    bool wasEditorPaused_ = false;


    GenerationParams genParams_;
    bool isShowPreview_ = true;
    bool isShowObjectPreview_ = true;
    std::int32_t objectPreviewSampleCount_ = 6;
    float objectPreviewAlpha_ = 0.24f;

    bool isOverrideCamera_ = false;
    engine::Vector3 basePosition_ = engine::Vector3::kZero;
    engine::Vector3 baseRotation_ = engine::Vector3::kZero;
    engine::Vector3 baseScale_ = { 1.0f, 1.0f, 1.0f };
    bool isScrubbing_ = false; // Scrubbing中かどうかのフラグ
    engine::Object3D* anchor_ = nullptr;
    std::string anchorName_ = "";

    // 相対生成の基準に使うアンカーObjectをシーンから探す。
    void FindAnchor();

    enum class SelectedPinType {
        kNone,
        kStart,
        kWaypoint,
        kEnd
    };

    SelectedPinType selectedPinType_ = SelectedPinType::kNone;
    std::int32_t selectedWaypointIndex_ = -1; // 選択中継点。-1は未選択。
    std::optional<GenerationParams> pendingHistoryState_; // 確定待ちの経路編集履歴。
    GenerationParams uiEditStartState_; // 連続編集を開始した時点の経路設定。
    bool hasUiEditStart_ = false;
    bool historyRegisteredThisFrame_ = false;
    // Undo・Redoが借りる寿命の目印です。録画器の破棄後は履歴からこのインスタンスへ触れません。
    std::shared_ptr<std::int32_t> historyLifetime_ = std::make_shared<std::int32_t>(0);
    bool isDraggingGizmo_ = false;
};

} // namespace engine
