#pragma once

#include "game/system/cinematic/CinematicPlayer.h"
#include "game/system/cinematic/CinematicSequence.h"
#include "engine/utility/math/Math.h"
#include "json.hpp"
#include "game/ui/SpriteGuideLayout.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace engine { class BaseScene; }
class BaseEnemy;
class GimmickStageGate;
namespace engine { class InputManager; }
namespace engine { class Object3D; }
class Player;
namespace engine { class VideoSpritePlayer; }
namespace engine { class Sprite; }

// チュートリアルの課題、演出、練習敵、チェックポイントを進めます。
// TutorialSceneが入力・描画・保存を担当し、Directorが課題の達成条件と次の行き先を管理します。
// 主な入口：Initialize / Update / UpdatePromptVideo / DrawPromptVideo / Restart / Finalize
class TutorialDirector {
  public:
    using CompletionCallback = std::function<void()>;

    TutorialDirector();
    ~TutorialDirector();

    // シーンから受け取ったクリア状態を反映し、未指定の場合は初回として課題と案内を準備する。
    bool Initialize(engine::BaseScene* scene, Player* player, engine::InputManager* inputManager, bool alreadyCleared = false);

    /// チュートリアルの演出と借用参照を解放する。
    void Finalize();

    // 経過秒数で課題・演出・案内を進める。0 秒なら編集停止中の開始演出を起動しない。
    void Update(float deltaTime);

    // 手順確定後に案内レイアウトと動画を進める。メニューや演出で隠す区間は allowed を false にする。
    void UpdatePromptVideo(float deltaTime, bool allowed = true);
    // UI描画中に独立レイアウトを描く。従来の課題では準備できた動画フレームを重ねる。
    void DrawPromptVideo();

    // UI とロックオンの外部イベントを、現在の手順の達成条件へ反映します。
    void NotifyControlsGuideOpened();

    /// ロックオン対象を現在手順の達成条件へ通知する。
    void NotifyLockOnTarget(const engine::Object3D* target);

    /// 進行完了を保存する呼び出し側の処理を登録する。
    void SetCompletionCallback(CompletionCallback callback) { completionCallback_ = std::move(callback); }

    bool IsLoaded() const { return loaded_; }

    bool IsCompleted() const { return completed_; }

    // 最後の移動課題で、まだ到着していない間だけ案内先を返す。実体はシーンが所有する。
    engine::Object3D* GetDirectionGuideTarget() const;

    /// <summary>完了後の出口をセーブ成功時だけ開けます。</summary>
    void SetCompletionGateEnabled(bool enabled) {
        // 最後の手順を完了したときだけ、保存の成否を出口ゲートの遷移可否へ反映する。
        if (completed_)
            SetGateTransitionEnabled(enabled);
    }

    bool IsCinematicPlaying() const { return cinematicActive_; }

    // 導入ムービーの確認ボタンを出せる間だけ true を返す。
    bool IsIntroCinematicPlaying() const { return cinematicActive_ && currentStep_ == TutorialStep::kIntro; }

    // 導入演出で借りたカメラと操作を戻し、通常終了と同じ移動課題へ進む。
    void SkipIntroCinematic();

    std::int32_t GetCurrentStepIndex() const { return static_cast<std::int32_t>(currentStep_); }

    /// エディター、案内レイアウト、検証で共通の手順IDを返す。
    const std::string& GetCurrentStepId() const;

    // リプレイに必要な進行状態だけを保存・復元します。
    void CaptureReplayState(nlohmann::json& state) const;

    void RestoreReplayState(const nlohmann::json& state);

    // 最初から開始するか、編集用に指定した手順へ移動します。
    void Restart();

    // 該当 ID がなければ false。移動時は手順に応じて敵の生成状態も復元する。
    bool JumpToStep(const std::string& stepId);

#ifdef USE_IMGUI

    /// 手順移動と条件の確認用 UI を表示する。
    void DrawImGui();
#endif

  private:
    // 数値は既存リプレイの currentStepIndex と同じ。順番の変更時は以前の記録も確認する。
    enum class TutorialStep : std::int32_t {
        kNone = -1,
        kIntro = 0,
        kMove = 1,
        kJump = 2,
        kRevealThrowEnemy = 3,
        kLockOn = 4,
        kPullForThrow = 5,
        kThrow = 6,
        kWaitThrowDefeat = 7,
        kSpawnAbsorbEnemy = 8,
        kPullForAbsorb = 9,
        kAbsorb = 10,
        kOpenControlsGuide = 11,
        kRevealAbilityTargets = 12,
        kUseAbility = 13,
        kReleaseMorph = 14,
        kRevealExit = 15,
        kReachExit = 16,
        kComplete = 17,
    };

    // 課題開始時に適用する見た目・配置と、進行を待つ秒数。達成条件と行き先は各Update関数が持つ。
    struct Step {
        std::string id;
        const char* guideLayout = nullptr; // Spriteエディターで作る案内全体の相対パス。
        std::string cinematicPath;
        std::string promptLabel;
        std::string promptIcon;
        std::string promptIconGamepad;
        std::array<std::string, 3> objectiveTargets{};
        std::vector<std::string> spawnEnemyObjects;
        std::vector<std::string> despawnEnemyObjects;
        std::optional<engine::Vector3> checkpointPosition;
        float objectiveOffsetY = 0.75f;
        float minimumDisplayTime = 0.12f;
        float completionDelay = 0.0f;
        bool spawnEnemiesDormant = false;
        bool allowCarriedThrow = true;
        bool allowCarriedAbsorb = true;
    };

    static const std::array<Step, static_cast<std::size_t>(TutorialStep::kComplete)> kSteps;

    // 手順を戻した際にも同じ敵を再利用できるよう、初期状態を控えます。
    struct SpawnEnemySlot {
        std::string objectName;
        nlohmann::json initialDefinition;
        nlohmann::json initialCustomState;
        engine::Vector3 initialPosition = engine::Vector3::kZero;
        uint32_t collisionAttribute = 0;
        uint32_t collisionMask = 0;
        float maxHpOverride = -1.0f;
        float detectionRangeOverride = -1.0f;
        bool active = false;
    };

    // JSON 配置を維持したまま、手順中の表示とフェードだけ更新します。
    struct PromptVisual {
        engine::Sprite* sprite = nullptr;
        engine::Vector2 basePosition = engine::Vector2::kZero;
        engine::Vector2 baseSize = engine::Vector2::kZero;
        engine::Vector4 baseColor = engine::colors::kWhite;
        engine::Vector2 layoutSize = engine::Vector2::kZero; // Spriteの配置に保存された最大表示サイズ。
        bool requestedVisible = false;
    };

    // Replayの進行、描画、運搬、カメラはこの順に復元する。表示は手順の切替を先に反映する。
    bool RestoreStepProgress(const nlohmann::json& state);
    void RestoreStepPresentation(const nlohmann::json& state, const Step* step, bool restoredRemovedLookStep);
    void RestoreStepControl(const nlohmann::json& state, const Step* step);
    void RestoreStepCinematic(const nlohmann::json& state, const Step* step);

    // 開始前と完了後は nullptr。課題の進行設定は kSteps から借用する。
    const Step* CurrentStep() const;

    /// JSON 配列から三次元座標を読み取れたか返す。
    static bool ReadVector3(const nlohmann::json& value, engine::Vector3& destination);

    // ステップの入退場で敵、ゲート、演出の状態を切り替えます。
    void BeginFlowIfNeeded();

    /// 指定手順の敵、操作案内、演出を有効にする。
    void EnterStep(TutorialStep step);

    /// 現在手順だけで使う演出と表示を片付ける。
    void LeaveCurrentStep();

    // 達成を一度記録し、表示時間を満たしてから指定先へ進む。deltaTime は秒。
    void CompleteStepThenEnter(bool conditionMet, TutorialStep next, float deltaTime);

    // この関数群は現在の課題の達成判定と通常の行き先を並べて追うための入口。
    void UpdateIntro(float deltaTime);
    void UpdateMove(float deltaTime);
    void UpdateJump(float deltaTime);
    // 着地足場に近づいたかを調べる。足場のない編集シーンでは案内をすぐ出す。
    bool IsNearJumpLanding() const;
    void UpdateThrowEnemyReveal(float deltaTime);
    void UpdateLockOn(float deltaTime);
    void UpdatePullForThrow(float deltaTime);
    void UpdateThrow(float deltaTime);
    void UpdateWaitThrowDefeat(float deltaTime);
    void UpdateAbsorbEnemySpawn(float deltaTime);
    void UpdatePullForAbsorb(float deltaTime);
    // 指定の敵を引き寄せ、取り違えた場合は現在の練習に戻る。
    void UpdatePullPractice(std::string_view target, TutorialStep next, float deltaTime);
    void UpdateAbsorb(float deltaTime);
    void UpdateOpenControlsGuide(float deltaTime);
    void UpdateAbilityTargetReveal(float deltaTime);
    void UpdateUseAbility(float deltaTime);
    void UpdateReleaseMorph(float deltaTime);
    void UpdateExitReveal(float deltaTime);
    void UpdateReachExit(float deltaTime);

    // 実行順を表すenumで開発用の途中開始や失敗時のやり直しを行う。
    void JumpToStep(TutorialStep step);

    // 練習対象の消失または禁止した操作から、指定の課題まで戻した場合にtrue。
    bool RecoverPracticeStep(float deltaTime, TutorialStep retryStep);
    // 手元を離れた正しい練習相手が投擲状態に入ったか返す。
    bool DidThrowPracticeEnemy(const BaseEnemy* enemy) const;

    // 指定した練習敵がすべて出現済みで、倒されているか調べる。
    bool AreTargetEnemiesDefeated(std::span<const std::string> objectNames) const;

    /// 最終手順を確定し、完了コールバックを呼ぶ。
    void CompleteFlow();

    // ステップ専用の短い演出を再生し、終了時に通常操作へ戻します。
    void BeginStepCinematic(const Step& step);

    // 自然終了後も Stop でカメラトラックを解放し、通常カメラへの復帰を完了する。
    void EndStepCinematic(bool skipped);

    // 開始直後の決定入力で飛ばさないよう、短い猶予の後だけスキップを受け付ける。
    void UpdateCinematic(float deltaTime);

    // 予告表示は可能にしても、課題完了前のステージ遷移は許可しない。
    void UpdateGateStateForStep();

    // 再訪時はすでに開いた状態を復元するため、開放を知らせる発光を省ける。
    void SetGateTransitionEnabled(bool enabled, bool playUnlockReaction = true);

    void SetSpawnEnemyActive(const std::string& objectName, bool active);

    void SetSpawnEnemyDormant(const std::string& objectName, bool dormant);

    void SetStepSpawnEnemiesDormant(const Step& step, bool dormant);

    void SetAllSpawnEnemiesActive(bool active);
    // 通常は登場演出の休眠を適用し、途中再開では通過済みの手順として適用する。
    void ApplyStepEnemyChanges(const Step& step, bool playReveal);

    // 指定ステップまでの出現・消去履歴を再適用し、途中再開でも敵の状態を一致させる。
    void RestoreSpawnEnemyStateBeforeStep(std::int32_t stepIndex);

    // 名前から現在のシーン内で解決し、前回シーンのポインタを使わない。
    engine::Object3D* FindObjectByName(std::string_view name) const;

    // 操作案内と目標マーカーは JSON から取得した Sprite を更新します。
    void BindPromptSprites();

    // 固定操作表から入力機器に合う画像を選び、ゲーム内操作と案内を一致させる。
    void ApplyStepPrompt(const Step* step);
    // 手順に対応する独立レイアウトを開き、復元時は同じレイアウトを再利用する。
    void BeginStepPrompt(const Step* step);
    void CloseStepGuide();

    // 指数応答で表示と非表示を補間し、フレーム時間が変わっても速度を揃える。
    void UpdatePrompt(float deltaTime);

    void SetPromptVisible(bool visible);
    // 旧手順の取得要求を取り消し、新しい手順の映像と混在しないよう再生状態を空にする。
    void ClosePromptVideo();
    // 動画の差し替え先はSpriteエディターの独立レイアウトにある。
    void ReloadPromptVideoLayout();
    const std::string* FindPromptVideoPath() const;

    // 課題の目標名を入れ替え、シーンに実在する対象だけマーカーを表示する。
    void ApplyStepObjective(const Step* step);

    // 目標の頭上を画面座標へ投影し、背面や画面外ではマーカーを消す。
    void UpdateObjectiveMarker(float deltaTime);

    void SetObjectiveMarkerVisible(bool visible);

  private:
    // シーン上のオブジェクトは所有せず、実体の寿命はシーンに従います。
    engine::BaseScene* scene_ = nullptr;
    Player* player_ = nullptr;
    engine::InputManager* inputManager_ = nullptr;
    GimmickStageGate* exitGate_ = nullptr;

    // 読み込み済みの敵スロットと現在の手順。再生中の巻き戻しでも保持します。
    std::vector<SpawnEnemySlot> spawnEnemies_;
    TutorialStep currentStep_ = TutorialStep::kNone;

    float stepTimer_ = 0.0f;
    float conditionSatisfiedTimer_ = 0.0f;

    engine::Vector3 stepStartPosition_ = engine::Vector3::kZero;

    bool started_ = false;
    bool loaded_ = false;
    bool completed_ = false;

    bool cinematicActive_ = false;
    bool controlsGuideOpened_ = false;

    std::string lockedTargetName_;

    bool stepConditionSatisfied_ = false;
    bool morphWasActiveOnStepEntry_ = false;
    std::string carriedEnemyOnStepEntryName_;

    // ステップごとの演出再生と、操作案内・目標表示の独立した状態です。
    engine::CinematicSequence cinematicSequence_;
    engine::CinematicPlayer cinematicPlayer_;

    SpriteGuideLayout stepGuide_;
    TutorialStep guideStep_ = TutorialStep::kNone; // レイアウトの読込を試した課題。再生中の復元で毎回読まない。
    bool guideDrawAllowed_ = false; // スキップやゴールで描画を止めるための、そのフレームの許可。

    PromptVisual promptLabel_;
    engine::Sprite* promptVideoSprite_ = nullptr; // シーンが所有する動画枠。配置とサイズはSpriteエディターで調整する。
    std::unique_ptr<engine::Sprite> promptVideoCompletionSprite_; // 達成した動画に、動画枠の位置と大きさに合わせて重ねるチェック。
    std::unique_ptr<engine::VideoSpritePlayer> promptVideoPlayer_;
    std::map<std::string, std::string, std::less<>> promptVideoPaths_; // 手順IDに対応する動画の相対パス。
    TutorialStep activePromptVideoStep_ = TutorialStep::kNone; // 読込を試した手順。未再生はkNone。
    PromptVisual promptIcon_;
    float promptAlpha_ = 0.0f;
    bool promptRequestedVisible_ = false;
    bool promptGamepadMode_ = false;
    std::string promptBindingSignature_;

    std::array<PromptVisual, 3> objectiveMarkers_{};
    std::array<std::string, 3> objectiveTargetNames_{};
    float objectiveOffsetY_ = 0.75f;
    std::array<float, 3> objectiveAlphas_{};
    float objectiveAnimationTime_ = 0.0f;
    bool objectiveRequestedVisible_ = false;

    CompletionCallback completionCallback_;
};
