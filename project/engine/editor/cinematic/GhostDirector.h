#pragma once
#include <cstdint>
#include "engine/editor/assets/JsonAssetBrowser.h"

#include "engine/animation/cinematic/CinematicPlayer.h"
#include "engine/animation/cinematic/CinematicSequence.h"
#include "IEditable.h"

#include <memory>
#include <string>
#include <vector>

namespace engine { class DebugEditor; }
namespace engine { class Object3D; }
namespace engine { class SceneManager; }
namespace engine { class BaseScene; }

namespace engine {

// 再生中に直近で発火したイベント ID と対象。対象 Object は所有しません。
// 関連：GhostDirector（この型を使う機能の本体）
struct ActiveEvent {
    std::int32_t id = 0;
    engine::Object3D* targetObject = nullptr;
};


// 担当：複数Object・カメラ・VFXを一つの時間軸で編集し、再生確認する。
// 関連：CinematicSequence（定義）、CinematicPlayer（再生）、DebugEditor（対象選択）
// 主な入口：Initialize / Update / DrawImGui / PlayScenario / StopScenario
class GhostDirector : public IEditable {
  public:
    /// <summary>シーンと編集 UI を接続し、再生状態を初期化します。</summary>
    /// <param name="editor">編集用オブジェクト。再生だけなら nullptr を指定できます。</param>
    void Initialize(engine::SceneManager* sceneManager, DebugEditor* editor = nullptr);

    /// 演出の再生時刻と編集プレビューを進める。
    void Update(float deltaTime);

    /// 現在時刻の Body 姿勢を対象へ反映する。
    void ApplyBodyPose() { player_.ApplyBodyPose(); }

    // カットシーン再生器が持つ演出用Objectを描画する。
    void DrawScreenPreview() { player_.DrawScreenSprites(); }
    void DrawSceneObjects(ID3D12Resource* pointLight, ID3D12Resource* spotLight) { player_.DrawPresentation(pointLight, spotLight); }

    /// 演出トラックの編集 UI を描画する。
    void DrawImGui() override;

    /// 再生位置と各トラックのキーをタイムライン上に描く。
    void DrawTimelinePanel();

    std::string GetName() override { return "演出タイムライン"; }

    /// 制作空間を閉じ、カメラと一時オブジェクトを元に戻す。
    void EndStudio();

    /// <summary>読み込み済みの演出を先頭から再生します。</summary>
    /// <param name="isLoop">末尾に達したら先頭へ戻すか</param>
    void PlayScenario(bool isLoop = false);

    /// 演出の再生を止め、必要な姿勢を復元する。
    void StopScenario();

    /// 選択トラックの演出ガイドを Game View に描画する。
    void DrawPreview(const engine::Matrix4x4& viewProjection, const engine::Vector2& offset, const engine::Vector2& size);

    // 読込後は再生器と選択状態を新しいシーケンスへ合わせ、古いプレビューを残さない。
    void LoadScenario(const std::string& fileName);

    /// 読み込み済みシナリオの再生が終わったか返す。
    bool IsFinished() const;

    /// 直近に発火したイベントの ID を返す。
    std::int32_t GetActiveEventId() const;

    /// 直近に発火したイベントと非所有の対象参照を返す。
    ActiveEvent GetActiveEvent() const;

    /// 再生時刻だけを指定秒数進める。
    void AdvanceTime(float deltaTime);

    // 現在時刻の位置・回転・拡縮をトラックへ記録します。
    void RecordTransformKey(engine::Object3D* object, bool force = false);

    bool IsAutoKeyEnabled() const { return autoKeyEnabled_; }

    float GetCurrentTime() const { return currentScrubTime_; }
#ifdef USE_IMGUI

    bool* GetTrackPreviewPtr() { return &showSelectedTrackPreview_; }

    bool* GetOrientationPreviewPtr() { return &showPreviewOrientation_; }
#endif

  private:
    static constexpr float kKeyTimeEpsilon = 1.0f / 120.0f;

    // 対象 Object とトラックの対応を調べ、必要な場合だけ新規トラックを作ります。
    std::int32_t FindTransformTrack(engine::Object3D* object) const;

    // 重複トラックを避け、対象の現在姿勢を新しい移動トラックの初期値にする。
    std::int32_t AddTransformTrack(engine::Object3D* object);

    /// Editor で選択中の Object を変形トラックへ追加する。
    void AddSelectedObjectsAsTracks();

    /// 選択中の演出トラックを削除する。
    void RemoveSelectedTrack();

    // 編集内容をプレイヤーへ反映し、プレビュー時刻を維持するか選びます。
    void BeginStandbyPreview();
    void StopStandbyPreview();
    engine::Object3D* standbyPreview_ = nullptr; // 制作空間が所有する仮モデル。
    engine::Vector3 standbyPosition_{}, standbyRotation_{};
    engine::Vector4 standbyColor_{};
    std::string standbyTexture_;
    float standbyMetallic_ = 0, standbyRoughness_ = 0;
    bool standbyEnvMap_ = false;
    float standbyEmissive_ = 0;
    bool standbyTriggered_ = false; // 本編停止後に制作モデルを待機開始前の姿勢へ戻す。
    bool standbyAlternate_ = false;
    CinematicPlayer::StandbyState standbyState_{};

    void RefreshPlayer(bool preservePreview);

    /// 現在のスクラブ時刻で演出を評価する。
    void EvaluatePreviewAtCurrentTime();

    /// 選択したトラックの対象 Object を Editor でも選択する。
    void SelectTrackTarget(std::int32_t trackIndex);

    /// 保存済みの対象識別子から現在シーンの Object を探す。
    engine::Object3D* ResolveTrackTarget(const CinematicObjectBinding& binding) const;

    /// 同じ時刻のキーを更新し、なければ追加する。
    void UpsertTransformKey(CinematicTransformTrack& track, const CinematicTransformKey& key);

    /// 指定トラックの最後のキー時刻を返す。
    float GetTransformTrackDuration(std::int32_t trackIndex) const;

    /// シナリオ全体の再生尺を返す。
    float GetScenarioDuration() const;

    // 時間軸 UI を操作・トラック編集・キー描画の単位に分けます。
    /// 再生、停止、ループ操作を描画する。
    void DrawTransportControls();

    /// 選択中トラックとキーの編集欄を描画する。
    void DrawInspectorContents();

    /// 制作空間を開始・終了する操作を描画する。
    void DrawStudioControls();

    /// 演出編集用の専用空間を開けたか返す。
    bool BeginStudio();

    /// 制作空間に演出確認用の Object を配置する。
    void CreateStudioObjects();

    /// 制作空間に合わせてカメラを移す。
    void PlaceStudioCamera();

    /// 制作空間で指定役割の Object を探す。
    engine::Object3D* FindStudioObject(std::int32_t role) const;

    /// Object 名から制作空間内の役割番号を求める。
    static std::int32_t GetRoleIndex(const std::string& name);

    /// 演出制作の操作案内を描画する。
    void DrawAuthoringGuide();

    /// 演出の基準となる Actor と Camera の割当てを編集する。
    void DrawAnchorTemplateEditor();

    /// Object の位置・回転・拡縮トラックを編集する。
    void DrawTransformTrackEditor();

    // 演出部品・カメラ・粒子の編集項目を描画する。
    void DrawPresentationEditor();
    std::int32_t selectedVisualObject_ = 0, selectedVisualKey_ = 0, selectedViewKey_ = 0;

    /// VFX の時刻付き再生トラックを編集する。
    void DrawVfxTrackEditor();

    /// カメラショットの切替トラックを編集する。
    void DrawCameraShotEditor();

    /// ボディアニメーションの再生トラックを編集する。
    void DrawAnimationWorkbench();

    /// 音声クリップの再生トラックを編集する。
    void DrawAudioClipEditor();

    /// イベント通知トラックを編集する。
    void DrawSignalEditor();

    /// トラック、キー、現在時刻を編集するキャンバスを描画する。
    void DrawTimelineCanvas();
    void DrawTimelineVfxPalette();
    void AddVfxTrack(const std::string& assetKey, float startTime);
    bool showTimelineVfxPalette_ = false;
    char timelineVfxSearch_[128]{};
    std::vector<std::string> timelineVfxAssets_;

    /// 演出対象の参照先を選ぶ UI を描画し、変更があれば true を返す。
    bool DrawObjectBindingEditor(const char* label, CinematicObjectBinding& binding, bool cameraOnly, bool allowWorld);

    // Scene と Editor は非所有参照。studioScene_ も SceneManager 側が所有します。
    engine::SceneManager* sceneManager_ = nullptr;
    engine::BaseScene* studioScene_ = nullptr; // 編集スタジオを作成したシーン。借用参照。
    bool studioEnabled_ = false;
    bool studioCameraSaved_ = false;
    engine::Vector3 studioStoredEye_ = {}, studioStoredTarget_ = {}, studioStoredRotation_ = {};
    float studioStoredFov_ = 0.45f, studioStoredNear_ = 0.1f, studioStoredFar_ = 1000.0f;
    std::int32_t studioStoredMode_ = 0, studioStoredFollowMode_ = 0;
    engine::Object3D* studioStoredFollow_ = nullptr;
    DebugEditor* editor_ = nullptr;

    // 編集中の演出データとその再生インスタンスです。
    CinematicSequence sequence_;
    CinematicObjectBinding templateActor_;
    CinematicObjectBinding templateCamera_;
    float templateDuration_ = 2.7f; // 演出テンプレートの長さ（秒）。
    float templateDistance_ = 5.0f;
    float templateHeight_ = 2.0f;
    CinematicPlayer player_;
    JsonAssetBrowser scenarioFiles_;
    void DrawScenarioFiles();
    bool LoadScenarioFile(const std::filesystem::path& path, const std::filesystem::path& relative);
    void ResetScenarioDocument();

    // プレビュー時刻とタイムラインの UI 状態は、演出データには保存しません。
    float currentScrubTime_ = 0.0f;
    // キーはマウスを離すまで移動先だけを表示し、確定時に履歴へ記録する。
    struct TimelineKeyDrag {
        std::int32_t track = -1;
        std::int32_t key = -1;
        float pixelsPerSecond = 0.0f;
        float proposedTime = 0.0f;
        float originalTime = 0.0f;
        bool moved = false;
        std::int32_t clipKind = 0; // 0は移動キー。1、2、4はVFX、カメラ、音。
    } timelineKeyDrag_;
    bool timelineScrubbing_ = false;
    std::shared_ptr<std::int32_t> timelineDocument_ = std::make_shared<std::int32_t>(0);
    void ResetTimelineInteraction();
    void CommitTimelineKeyDrag();
    float* GetEditableClipStart(std::int32_t kind, std::int32_t index);
    void CaptureSavedDocument();
    void UpdateDocumentDirty();
    std::string savedDocumentJson_;
    double nextDirtyCheck_ = 0.0; // 次の比較を許可するImGui時刻（秒）。
    bool documentDirty_ = false;

    float timelinePixelsPerSecond_ = 100.0f;
    bool isLooping_ = false;
    bool autoKeyEnabled_ = false;
    bool showSelectedTrackPreview_ = true;
    bool showPreviewOrientation_ = true;
    std::string fileOperationStatus_;
    std::int32_t selectedTrackKind_ = 0;
    std::int32_t selectedTrackIndex_ = -1; // 選択トラック。-1は未選択。
    std::int32_t selectedKeyIndex_ = -1; // 選択キー。-1は未選択。
};

} // namespace engine
