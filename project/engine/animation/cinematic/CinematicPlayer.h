#pragma once
#include <cstdint>

#include "engine/animation/cinematic/CinematicSequence.h"
#include "engine/animation/BodyAnimationClip.h"
#include "VfxSequencer.h"
#include "Camera.h"
#include "engine/utility/time/Timer.h"

#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>
#include <unordered_set>
#include <span>

namespace engine { class BaseScene; }
namespace engine { class Object3D; }
namespace engine { class SceneManager; }

namespace engine {

class Sprite;

// 担当：一本の再生時刻からカットシーンの全トラックを評価する。
// 関連：CinematicSequence（定義）、Object3D / Camera（対象）、GhostDirector（編集）
// 主な入口：Load / Prepare / Play / Update。EditorはSetSequenceで編集中の設定を借用する。
class CinematicPlayer {
  public:
    // ゲームの音声ID表は起動時に一度だけ接続する。再生器からゲーム層へ依存しない。
    // 関連：CinematicPlayer（この型を使う機能の本体）
    struct AudioEntry { std::string id, displayName; };
    static void SetAudioServices(std::function<void(const std::string&, float, bool)> play,
                                 std::function<void(const std::string&)> stop,
                                 std::function<std::vector<AudioEntry>()> entries);
    static std::vector<AudioEntry> GetAudioEntries();
    ~CinematicPlayer();
    using AnimationCallback =
        std::function<void(engine::Object3D*, const CinematicAnimationClipData&, float localTime, bool isPreview)>;
    using SignalCallback = std::function<void(engine::Object3D*, const CinematicSignalMarker&, bool isPreview)>;

    // SceneManager を借用し、再生・プレビュー状態を初期化する。
    void Initialize(engine::SceneManager* sceneManager);

    // ゲーム用：前回を停止してJSONを所有する。対象はまだ生成せず、失敗時は未読込に戻る。
    bool Load(const std::string& path, engine::SceneManager* sceneManager);

    // Initialize済みのシーンと設定を使って読み込み、再生器の時計を貸し出す。
    bool Load(const std::string& path, TimerView& timeView);

    // Resolver設定後に対象を準備し、共通検証を行う。失敗理由をログへ出し、生成物を復元する。
    bool Prepare();

    // 読込済み設定への読み取り専用参照。Load失敗・Initialize後はnullptr。
    const CinematicSequence* GetSequence() const { return sequence_; }

    // Editor用：外部で編集する系列を借用する。Loadで所有した系列は切替時に解放する。
    // 再生中の系列を切り替える際は姿勢を戻し、新しい系列の対象を解決する。
    // sequence の所有権は受け取らず、再生中は呼び出し側が保持する。
    void SetSequence(CinematicSequence* sequence);
    // 待機の経過秒、次の発生までの秒数と巡回位置をReplayに保持する。
    struct StandbyState { float time = 0, remaining = 0; size_t pattern = 0; };
    // ゲームで決まる対象集合と外観差し替えだけを供給する。未指定なら素材の対象名を解決する。
    void SetStandbySubjects(std::function<void(std::vector<Object3D*>&)> resolver,
                            std::function<bool()> alternate) {
        standbySubjects_ = std::move(resolver);
        standbyAlternate_ = std::move(alternate);
    }
    void PlayStandby(bool initializeMaterial = true);
    // 接触前の距離判定ではまだ起点が決まらないため、現在の観察者を待機中だけ取得する。
    void SetStandbyObserver(std::function<Object3D*()> observer) { standbyObserver_ = std::move(observer); }
    // 制作空間でも同じ待機素材を試せるよう、開始時の材質適用を共有する。
    void ApplyStandbyMaterial(Object3D& subject, bool alternate) const;
    StandbyState& GetStandbyState() { return standbyState_; }
    const StandbyState& GetStandbyState() const { return standbyState_; }
    void UpdateStandby(float dt, std::span<Object3D* const> subjects, Object3D* observer, bool alternate, StandbyState& state);
    bool Trigger(const std::string& event, TimerView& clock);
    // Game UIパスで、現在の演出時刻に該当する投影画像を描画する。
    void DrawScreenSprites();
    void SetPlaybackYaw(float yaw) { playbackYaw_ = yaw; }

    // 制作空間では実シーンの対象ではなく、役割に対応する仮Objectへ解決する。
    void SetBindingResolver(std::function<engine::Object3D*(const CinematicObjectBinding&)> resolver) {
        bindingResolver_ = std::move(resolver);
        bindingsReady_ = false;
    }

    // Objectを持たない演出地点も、VFX開始時にワールド位置へ解決する。
    void SetPositionResolver(std::function<std::optional<engine::Vector3>(const CinematicObjectBinding&)> resolver) {
        positionResolver_ = std::move(resolver);
    }

    /// アニメーションクリップを適用する呼び出し側の処理を登録する。
    void SetAnimationCallback(AnimationCallback callback) { animationCallback_ = std::move(callback); }

    /// シグナル発火を受け取る呼び出し側の処理を登録する。
    // 実行時に選ぶ素材と、開始姿勢を採取する直前の処理を登録する。
    void SetAlternateVfxCondition(std::function<bool()> condition) { alternateVfx_ = std::move(condition); }
    void SetBeforePlay(std::function<void()> prepare) { beforePlay_ = std::move(prepare); }
    // 実行時に求めた開始位置と床の高低差を、指定の役へローカル距離で渡す。
    void SetGroundingOffset(const std::string& role, float offset) { groundingOffsets_[role] = offset; }

    void SetSignalCallback(SignalCallback callback) { signalCallback_ = std::move(callback); }

    // 現在のシーンから対象を再解決する。シーン切替後や対象の作り直し後に呼ぶ。
    void RefreshBindings();

    /// <summary>再生前に対象・キー・カメラの共通条件を調べ、問題点を返す。</summary>
    std::vector<std::string> ValidateBindings() const;

    /// <summary>JSONの対象指定を、現在のシーンのObjectへ解決する。</summary>
    engine::Object3D* ResolveBinding(const CinematicObjectBinding& binding) const { return ResolveTarget(binding); }

    // 描画と同じ式で指定秒の部品位置を求める。イベントや再生時刻は変更しない。
    std::optional<engine::Vector3> SampleObjectPosition(const std::string& name, float timeSeconds) const;


    // 指定部品の位置・回転・大きさだけを適用。秒指定で、材質・表示・イベント・時計は変えない。
    // 未準備、部品名・基準点・対象の欠落時はfalseを返し、対象を変更しない。
    bool ApplyObjectTransform(const std::string& name, float timeSeconds);

    // Directorの選択と本番再生で、ID優先・名前による対象探索を共有する。
    static engine::Object3D* ResolveSceneTarget(engine::BaseScene* scene, const CinematicObjectBinding& binding);

    // 先頭から再生し、時刻0のイベントも一度評価する。
    // timeViewは任意の出力先。成功時に時計へ接続し、失敗時は無効にする。
    void Play(bool loop, TimerView* timeView = nullptr);
    // 単発再生を開始する。UIが同期するときだけ戻り値を保持し、開始失敗時には空の時計を返す。
    TimerView Play();

    // プレビュー中なら現在時刻から再生し、それ以外は先頭から開始する。
    void Resume(bool loop);

    // 時刻と姿勢を保って再生を止め、音とVFXは停止する。
    void Pause();

    // restorePose が true なら再生開始前の姿勢に戻す。
    void Stop(bool restorePose = true);

    // 再生時間を秒で進め、通過したイベントを評価する。
    void Update(float deltaTime);

    // 時刻は秒で範囲内に丸める。通常のシークではイベントを再発火させない。
    // prepareは評価前に対象を準備する任意処理（前回秒、今回秒）。falseなら評価を中断する。
    using FramePreparation = std::function<bool(float, float)>;
    void SetTime(float timeSeconds, bool dispatchEvents = false, const FramePreparation& prepare = {});

    // 編集プレビューも指定秒だけ進める。0秒なら現在姿勢のみ再評価し、イベントは発火しない。
    // 終端は保持し、自動停止しない。通常の自動完走・ループにはUpdateを使う。
    void Step(float deltaTime, const FramePreparation& prepare = {});

    // 現在姿勢を退避して編集用シークを開始する。再生中は開始しない。
    void BeginPreview();

    // プレビューを閉じる。restorePose=true なら退避した姿勢へ戻す。
    void EndPreview(bool restorePose = true);

    // 通常のキャラクター更新後、イベントを再発火せず身体姿勢だけを保持する。
    void ApplyBodyPose();

    bool IsPlaying() const { return playbackTimer_.IsRunning(); }

    bool IsPreviewing() const { return isPreviewing_; }

    bool IsFinished() const { return finished_; }

    // 演出素材が所有する部品だけを描画する。生成・並び順・寿命は再生器側で管理する。
    void DrawPresentation(ID3D12Resource* pointLight, ID3D12Resource* spotLight);

    // リプレイ復元後も同じ再生秒を参照する。ビュー自体は時計を進めない。
    TimerView GetClock() const { return playbackTimer_.GetView(); }
    float GetCurrentTime() const { return playbackTimer_.Elapsed(); }

    /// 現在シーケンスの再生尺を秒で返す。
    float GetDuration() const;

    // 再生開始時に記録した姿勢を返す。対象が記録されていなければ false。
    bool GetBasePose(engine::Object3D* object, engine::Vector3& position, engine::Vector3& rotation, engine::Vector3& scale) const;

    // アンカーのワールド位置と Y 回転（ラジアン）を返す。親付き・未解決なら false。
    bool GetAnchorPose(engine::Vector3& position, float& yaw) const;

    std::int32_t GetLastEventId() const { return lastEventId_; }

    engine::Object3D* GetLastEventTarget() const { return lastEventTarget_; }

    // 記録・復元用の値コピー。再生中の状態を外から直接書き換える参照は公開しない。
    struct SpringState {
        engine::Vector3 position{}, velocity{}, rotation{}, angularVelocity{};
        bool initialized = false;
    };
    SpringState GetSpringState(const std::string& name) const;
    void RestoreSpringState(const std::string& name, const SpringState& state);

    // 基準位置はワールド座標。forward/rightは水平の単位ベクトル、回転差はラジアン。
    struct SpringInput {
        engine::Vector3 targetPosition{}, baseRotation{}, sourceRotationDelta{};
        engine::Vector3 forward{0, 0, 1}, right{1, 0, 0};
        float motionEnergy = 0.0f; // 0～1の運動量。跳ねる動きの追従幅を少し広げる。
    };
    // 呼出側は装着先を計算するだけ。戻り値は位置・回転と、元サイズへ掛ける倍率。
    CinematicTransformKey UpdateSpringAttachment(const std::string& name, const SpringInput& input, float deltaTime);
    void ResetSpringAttachment(const std::string& name) { springStates_.erase(name); }

    // 再生中に使用している演出カメラを参照する。

    Camera* GetPresentationCamera() const { return presentationCamera_.get(); }
    // 借りた視点だけを戻し、オブジェクトの姿勢と再生時刻は維持する。
    void RestorePresentationCamera();

    // UI用の余白を空けて指定のカメラ構図を調整する。
    void FrameCameraForOverlay(std::span<const Vector3> points, float fov, float aspect, float margin,
        float reveal, float uiCenterX, float subjectOffset, Vector3& eye, Vector3& target) const;
    // 実投影比率とワールド座標の包囲点から、両対象を収めるeye/targetを更新する。
    // margin/topMarginは画面寸法に対する割合。centerOffsetでUIを避ける中心補正を渡す。
    static void FitCameraToPoints(std::span<const engine::Vector3> points, float fov, float aspect,
        float margin, float topMargin, const engine::Vector3& centerOffset,
        const engine::Vector3& fallbackForward, engine::Vector3& eye, engine::Vector3& target);

  private:
    std::unordered_map<std::string, SpringState> springStates_;

    // 演出で所有・借用するObjectと、停止時に戻す姿勢・材質。
    // 関連：CinematicPlayer（この型を使う機能の本体）
    struct PresentationObject {
        std::unique_ptr<engine::Object3D> owned; // 演出で生成した場合だけ所有するObject。
        engine::Object3D* target = nullptr; // 操作対象への借用参照。
        engine::Object3D* source = nullptr; // 演出の基準となる元Objectへの借用参照。
        engine::Vector3 origin{}, rotation{}, scale{1, 1, 1}, pivot{}, radial{};
        CinematicVisualKey before;
        engine::Object3D::MaterialState material{};
        engine::Object3D* mountSubject = nullptr;
        Vector3 mountStart{}, mountScale{1, 1, 1};
        float mountSubjectYaw = 0.0f;
        std::array<std::string, 2> mountEffects;
    };
    // 演出専用Objectを用意し、既存Objectを使う部品は借用先を解決する。
    void PreparePresentation();
    // 再生直前の姿勢・材質・可視状態と、カメラ／帯の復元用状態を退避する。
    void CapturePresentation();
    // 一時Objectを破棄する。restore 時は生存中の借用対象とカメラ状態を戻す。
    void ReleasePresentation(bool restore);
    // 指定秒の見た目・視点を評価する。対象が失われた場合は再生を止めて復元する。
    void EvaluatePresentation(float time, float previous, bool dispatch);
    void EvaluatePoseConstraints(float time);
    void EvaluateBoundsMount(const CinematicObjectClip& clip, PresentationObject& state, float time);
    void EvaluatePresentationView(float time, const std::unordered_set<engine::Object3D*>& live);
    // 現在シーンと自分が所有する部品から、参照してよいObjectの集合を作る。
    std::unordered_set<engine::Object3D*> GetLiveTargets() const;
    // 対象不足や名前重複、視点キーとCamera Shotの競合を診断結果へ追記する。
    void AddPresentationIssues(std::vector<std::string>& issues) const;
    // 有効な部品を指定秒で評価します。対象や基準位置を解決できない場合は nullopt を返します。
    std::optional<engine::Vector3> SampleObjectPosition(size_t index, float timeSeconds,
        const std::unordered_set<engine::Object3D*>& live) const;
    // 位置を解決できた部品だけ位置・回転・拡縮を更新します。材質や行列の更新は呼び出し側で行います。
    bool ApplyPresentationTransform(size_t index, float timeSeconds,
        const std::unordered_set<engine::Object3D*>& live);
    // 外部の位置解決を優先し、シーンの対象でも解決できなければ nullopt を返します。
    std::optional<engine::Vector3> PresentationPosition(const std::string& name,
        const std::unordered_set<engine::Object3D*>& live) const;
    std::unordered_map<std::string, Vector3> mountAnchors_; // 装着トラックが評価したワールド座標。
    std::unordered_map<std::string, float> groundingOffsets_; // 役ごとの開始時の床からの差。
    std::vector<PresentationObject> presentationObjects_;
    // 配置に合わせた再生用のカメラキー。元の編集用キーを保ち、シークでも同じ構図を使う。
    std::vector<CinematicViewKey> biasedView_;
    std::vector<std::pair<engine::Object3D*, bool>> presentationHidden_;
    std::unique_ptr<engine::Camera> presentationCamera_;
    struct CameraBlendOrigin {
        Vector3 eye, target; // 演出へ入る前のワールド座標。
        float fov; // 垂直画角、ラジアン。
    };
    std::optional<CameraBlendOrigin> presentationCameraOrigin_;
    engine::Camera* presentationPreviousCamera_ = nullptr; // 演出開始前の有効カメラ。借用参照。
    engine::Vector3 presentationOrigin_{}, presentationLookAt_{}, presentationScale_{1, 1, 1};
    std::optional<float> playbackYaw_;
    float presentationYaw_ = 0.0f, presentationBars_ = 0.0f;
    void PrepareScreenSprites();
    bool waiting_ = false;
    StandbyState standbyState_{};
    std::vector<Object3D*> standbyTargets_;
    std::function<void(std::vector<Object3D*>&)> standbySubjects_;
    std::function<bool()> standbyAlternate_;
    std::vector<std::shared_ptr<Sprite>> screenSprites_;
    bool presentationCaptured_ = false, finished_ = false, bindingsReady_ = false;

    static std::function<void(const std::string&, float, bool)> kPlayAudio;
    static std::function<void(const std::string&)> kStopAudio;
    static std::function<std::vector<AudioEntry>()> sAudioEntries;
    // 演出開始前の Transform と対象の借用参照。相対トラックの基準と停止時の復元に使う。
    // 関連：CinematicPlayer（この型を使う機能の本体）
    struct TransformRuntime {
        engine::Object3D* target = nullptr; // 操作対象への借用参照。
        engine::Vector3 basePosition = engine::Vector3::kZero;
        engine::Vector3 baseRotation = engine::Vector3::kZero;
        engine::Vector3 baseScale = {1.0f, 1.0f, 1.0f};
        bool captured = false;
    };

    // トラックが借用する対象と、トラック自身が持つ Sequencer。started は再発火の制御に使う。
    // 関連：CinematicPlayer（この型を使う機能の本体）
    struct VfxRuntime {
        engine::Object3D* target = nullptr; // 操作対象への借用参照。
        VfxSequencer sequencer;
        bool started = false;
    };

    // 音声クリップの発火済み状態。音声バッファや再生 Voice をここで所有するわけではない。
    // 関連：CinematicPlayer（この型を使う機能の本体）
    struct AudioRuntime {
        bool started = false;
    };

    // 演出開始前の見た目と Animator 再生位置。restoreOnStop に応じた復元に使い、対象は借用する。
    // 関連：CinematicPlayer（この型を使う機能の本体）
    struct AnimationRuntime {
        engine::Object3D* target = nullptr; // 操作対象への借用参照。
        BodyAnimationClip bodyClip;
        BodyAnimationClip::Sample baseVisual;
        bool bodyCaptured = false;
        bool restoreOnStop = true; // 停止時に開始前の姿勢を戻すか。
        AnimatorControllerRuntime::Snapshot animatorSnapshot;
        std::string legacyAnimationName;
        float legacyAnimationTime = 0.0f;
        bool legacyLoop = true;
        bool captured = false;
    };

    // 現在シーンの同期通知から、接触連携を使用する素材の二役だけを取得する。
    void CaptureActiveContact();
    // 対象を再構築する内部停止。外部からのStopは、復元後に接触情報も外す。
    void ResetPlayback(bool restorePose);
    // 待機用の候補集合と固定Objectを、材質初期化・毎フレームで同じ規則で取得する。
    void CollectStandbyTargets(const std::string& role);
    Object3D* ResolveStandbyTarget(const std::string& role) const;
    /// バインディングから現在シーンの対象を解決する。所有権は移さない。
    engine::Object3D* ResolveTarget(const CinematicObjectBinding& binding) const;

    /// 指定変形トラックの終端時刻を返す。
    float GetTransformTrackDuration(size_t index) const;

    /// 再生前の各対象の姿勢を退避する。
    void CaptureBasePoses();

    /// 退避した各対象の姿勢を戻す。
    void RestoreBasePoses();

    /// イベントの発火済み状態を再生開始時に戻す。
    void ResetRuntimeEvents();

    /// 指定時刻の全トラックを評価し、必要なイベントを発火する。
    void Evaluate(float timeSeconds, float previousTimeSeconds, bool dispatchEvents);

    /// 指定した変形トラックの姿勢を時刻から評価する。
    void EvaluateTransformTrack(size_t index, float timeSeconds, float previousTimeSeconds, bool dispatchEvents);

    /// アニメーションクリップを評価する。bodyOnly は身体姿勢だけを適用する。
    void EvaluateAnimationClips(float timeSeconds, bool bodyOnly = false);

    /// 前回時刻から通過したシグナルを発火する。
    void DispatchSignals(float timeSeconds, float previousTimeSeconds);

    /// VFX トラックの開始と進行を現在時刻へ同期する。
    void UpdateVFXTracks(float timeSeconds, float previousTimeSeconds);

    /// 音声クリップの開始位置を現在時刻から判定する。
    void UpdateAudioClips(float timeSeconds, float previousTimeSeconds);

    /// このシーケンスで開始した音声を止める。
    void StopAudioClips();

    /// 現在のカメラショットを実カメラへ反映する。
    void UpdateCameraTrack(float timeSeconds);

    /// シーケンスのカメラ制御を終了する。
    void StopCameraTrack(bool switchingToNextShot = false);

    // 接触相手の破棄後も再生器から解放済みObjectを返さないよう、所属シーンと永続IDを記録する。
    engine::BaseScene* contactScene_ = nullptr;
    // 検索済みの配置順を使い回し、削除や並び替えの時だけ同じGUIDを探し直す。
    struct ContactSubject {
        std::string guid;
        mutable size_t slot = 0;
        Object3D* Resolve(const engine::BaseScene& scene) const;
    };
    std::array<ContactSubject, 2> contactSubjects_;
    std::function<Object3D*()> standbyObserver_;
    engine::SceneManager* sceneManager_ = nullptr; // シーン取得元。借用参照。
    engine::BaseScene* boundScene_ = nullptr; // 対象を解決したシーン。切替後は再解決する。
    std::unique_ptr<CinematicSequence> ownedSequence_; // Loadで読んだ設定。Editorから借用するときは空。
    CinematicSequence* sequence_ = nullptr; // 所有またはEditorから借用する、現在の設定。
    std::vector<TransformRuntime> transformRuntime_;
    std::vector<VfxRuntime> vfxRuntime_;
    std::vector<AudioRuntime> audioRuntime_;
    std::vector<AnimationRuntime> animationRuntime_;
    engine::Object3D* activeCameraObject_ = nullptr;
    std::int32_t activeCameraShotIndex_ = -1; // 現在のカメラカット。-1は適用なし。

    AnimationCallback animationCallback_;
    std::function<engine::Object3D*(const CinematicObjectBinding&)> bindingResolver_;
    std::function<std::optional<engine::Vector3>(const CinematicObjectBinding&)> positionResolver_;
    std::function<bool()> alternateVfx_;
    std::function<void()> beforePlay_;
    SignalCallback signalCallback_;

    Timer playbackTimer_; // 共通再生時刻と進行状態。外部には読み取り専用ビューを渡す。
    bool isPreviewing_ = false;
    bool isLooping_ = false;
    bool anchorCaptured_ = false;
    engine::Vector3 anchorPosition_ = {};
    float anchorYaw_ = 0.0f; // 相対演出の基準ヨー角（ラジアン）。
    std::int32_t lastEventId_ = 0;
    engine::Object3D* lastEventTarget_ = nullptr; // 直近のイベント対象。借用参照。
};

} // namespace engine

// 既存呼び出しとの互換名。新規コードは engine:: の正式名を使用する。
