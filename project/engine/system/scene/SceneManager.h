#pragma once
#include "AbstractSceneFactory.h"
#include "BaseScene.h"
#include "SceneLoadContext.h"
#include "ScenePreloader.h"
#include <atomic>
#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <vector>

namespace engine { class DebugEditor; }

namespace engine {

// 担当：現在シーンを所有し、更新描画・事前ロード・フェード付き遷移を管理する。
// 関連：BaseScene（所有）、AbstractSceneFactory（生成）、ScenePreloader（準備）、Fade（遷移演出）
// 主な入口：Initialize / ChangeScene / Update / Draw / Finalize
class SceneManager {
public:
    /// <summary>エンジン全体で共有するシーン管理インスタンスを返す。</summary>
    static SceneManager* GetInstance();

    /// <summary>シーン遷移の初期状態を作る。</summary>
    SceneManager();

    /// <summary>保留中の非同期処理を終了し、保持するシーンを破棄する。</summary>
    ~SceneManager();

    /// <summary>シーン生成ファクトリを登録し、最初のシーンを作って初期化する。</summary>
    void Initialize(AbstractSceneFactory* factory, const std::string& firstSceneName);

    /// <summary>現在シーンを終了し、ロード中のタスクとリソースを片付ける。</summary>
    void Finalize();

    /// <summary>Framework所有の共通描画基盤を借用する。Sceneを生成する前に設定する。</summary>
    void SetRenderCommonResources(engine::RenderCommonResources* resources) { renderCommonResources_ = resources; }
    engine::RenderCommonResources* GetRenderCommonResources() const { return renderCommonResources_; }

    /// <summary>現在シーンの更新と、フェード付きシーン遷移を進める。</summary>
    void Update(float deltaTime);

    /// <summary>現在シーンまたはローディングシーンを描画する。</summary>
    void Draw();

    /// <summary>現在シーンのUI描画を委譲する。</summary>
    void DrawUi();

    /// <summary>現在シーンの影マップ描画を委譲する。</summary>
    void DrawShadow();

    /// <summary>
    /// 次シーンインスタンスを直接予約する。主に特殊な内部用途向け。
    /// </summary>
    void SetNextScene(std::unique_ptr<BaseScene> nextScene);

    /// <summary>シーン名を指定し、ロード画面を挟む遷移を開始する。</summary>
    void ChangeScene(const std::string& sceneName);

    /// <summary>ロード画面を挟まず、暗転中にシーンを直接作り直す。</summary>
    /// <param name="destinationHandlesReveal">遷移先がアイリスなどの明転を担当する場合はtrue。</param>
    void ChangeSceneWithoutLoading(const std::string& sceneName, bool destinationHandlesReveal = false);

    /// <summary>呼び出し元がフェードアウトを終えた状態から遷移を開始する。</summary>
    void ChangeSceneAfterFade(const std::string& sceneName);

    /// <summary>現在のシーンを再読み込みする。</summary>
    // 遷移中または現在のシーン名が空なら false。Scene Asset を開いている場合は同じ配置設定を引き継ぐ。
    bool ReloadCurrentScene();

    /// <summary>ファクトリに登録済みのシーン名を返す。</summary>
    std::vector<std::string> GetRegisteredSceneNames() const;

    /// <summary>指定名のシーンを生成できるか返す。</summary>
    bool IsSceneRegistered(const std::string& sceneName) const;

    /// <summary>ユーザー設定から最後に使用したシーン名を読み込む。</summary>
    std::string LoadLastSceneName();

    /// <summary>最後に使用したシーン名をユーザー設定へ保存する。</summary>
    void SaveLastSceneName(const std::string& sceneName);

    /// <summary>現在の実行時シーン名を返す。未設定なら空文字列。</summary>
    const std::string& GetCurrentSceneName() const { return currentSceneName_; }

    /// <summary>現在のシーンを返す。未設定ならnullptr。</summary>
    // 返すSceneはManager所有の借用参照。遷移後は持ち越さず、必要なら世代番号も照合する。
    BaseScene* GetCurrentScene() const;

    /// <summary>シーンインスタンスの差し替えごとに増える世代番号を返す。</summary>
    /// <remarks>ポインターのアドレスが再利用されてもシーン変更を判定できる。</remarks>
    uint64_t GetSceneGeneration() const { return sceneGeneration_; }

    /// <summary>シーン管理と連携するEditorを登録する。所有権は受け取らない。</summary>
    void SetDebugEditor(DebugEditor* editor) { debugEditor_ = editor; }

    /// <summary>ゲームを再生中か取得・設定する。</summary>
    bool IsPlaying() const { return isPlaying_; }

    // エディターがプレイ中かの状態を同期する。
    void SetIsPlaying(bool isPlaying) { isPlaying_ = isPlaying; }

    /// <summary>シーン遷移のいずれかの段階を実行中か返す。</summary>
    // 待機段階以外なら遷移中とし、暗転・ロード・ロード画面からの暗転を含める。
    bool IsTransitioning() const { return transitionPhase_ != TransitionPhase::kIdle; }

    /// <summary>メインスレッドで段階的なシーン初期化が進行中か返す。</summary>
    bool IsSceneInitializingAsync() const {
        return sceneInitializationStarted_ && !sceneInitializationFinished_;
    }

    /// <summary>Editorの3D・Spriteレイアウトと実行時シーン名を組にして開く。</summary>
    /// <returns>再生中・遷移中・未登録のシーン名ならfalse。</returns>
    bool OpenSceneAsset(
        const std::string& objectLayoutPath,
        const std::string& spriteLayoutPath,
        const std::string& runtimeSceneName);

    /// <summary>SceneLoadContextに指定されたScene Assetを開く。</summary>
    /// <returns>指定を受理して遷移を始めた場合はtrue。</returns>
    bool OpenSceneAsset(const SceneLoadContext& context);

    /// <summary>実行時シーン名をSCENE_EDITORに固定してレイアウトを開く。</summary>
    bool OpenEditorSceneAsset(const std::string& objectLayoutPath, const std::string& spriteLayoutPath);

    /// <summary>編集対象のパスだけを更新する。シーンの再読込と保存はしない。</summary>
    void SetEditorSceneAssetPaths(const std::string& objectLayoutPath, const std::string& spriteLayoutPath);

    /// <summary>現在のScene Assetの3D配置パスを返す。</summary>
    const std::string& GetEditorSceneAssetObjectPath() const { return activeSceneLoadContext_.objectLayoutPath; }

    /// <summary>現在のScene AssetのSprite配置パスを返す。</summary>
    const std::string& GetEditorSceneAssetSpritePath() const { return activeSceneLoadContext_.spriteLayoutPath; }

    /// <summary>現在のScene Assetに結び付く実行時シーン名を返す。</summary>
    const std::string& GetActiveSceneAssetRuntimeScene() const { return activeSceneLoadContext_.runtimeScene; }

    /// <summary>現在のScene Asset読み込み設定を返す。</summary>
    const SceneLoadContext& GetActiveSceneLoadContext() const { return activeSceneLoadContext_; }

    /// <summary>開いているScene Assetがあるか返す。</summary>
    bool HasActiveSceneAsset() const { return activeSceneLoadContext_.IsSceneAsset(); }

    /// <summary>現在のScene Asset指定を解除する。</summary>
    void ClearActiveSceneAsset();

private:
    /// <summary>必要範囲を準備する。incremental時は一段だけ進める。</summary>
    bool PrepareRenderCommons(BaseScene* scene, bool incremental = false);

    // 全Sceneより長く生存するFrameworkからの借用参照。
    engine::RenderCommonResources* renderCommonResources_ = nullptr;

    /// <summary>暗転、ロード、切替で進むシーン遷移の内部段階。</summary>
    enum class TransitionPhase {
        kIdle,
        kFadingOutCurrent,
        kLoading,
        kFadingOutLoading
    };

    /// <summary>ロード画面を開始し、次シーンの非同期準備へ移る。</summary>
    void BeginLoadingTransition();

    /// <summary>遷移先とフェード・ロードの方式を内部キューへ登録する。</summary>
    void QueueSceneChange(const std::string& sceneName, bool startFadeOut, bool skipLoading = false, bool destinationHandlesReveal = false);

    /// <summary>次シーンを現在のスレッドで作り、マニフェストのCPU先読みを非同期タスクに依頼する。</summary>
    void StartAsyncSceneCreate();

    /// <summary>マニフェストのCPU先読みが完了したか、待機せずに返す。</summary>
    bool IsAsyncSceneReady() const;

    /// <summary>生成済みシーンをメインスレッドで初期化する。</summary>
    void PrepareLoadedSceneOnMainThread();

    /// <summary>先読み分のアセット生成とGPU転送を待たずに確認し、揃ったらtrueを返す。</summary>
    bool PreparePreloadedAssets();

    /// <summary>共通描画リソースとシーンの分割初期化を進め、CPU側の初期化完了でtrueを返す。</summary>
    bool AdvancePreparedSceneInitialization();

    /// <summary>記録した転送を提出し、転送が不要かGPUで完了した場合にtrueを返す。</summary>
    bool SubmitAndPollTextureUploads();

    /// <summary>事前抽出した素材の読み込みを非同期で開始する。</summary>
    void StartPreparedAssetsAsync();

    /// <summary>シーン生成と素材準備を合わせたロード進捗を返す。</summary>
    float CalculateLoadingProgress() const;

    /// <summary>準備済みシーンを現在シーンへ差し替える。</summary>
    void SwapToPreparedScene();

    // 旧シーンを終了した後に、渡された所有権を現在シーンへ移す。
    void ReplaceCurrentScene(std::unique_ptr<BaseScene>&& incomingScene);

    /// <summary>ロード画面を経ない次シーンを現在シーンへ差し替える。</summary>
    void SwapToDirectNextScene();

    /// <summary>ロード画面に表示する進捗値を更新する。</summary>
    void SetLoadingProgress(float progress);

    /// <summary>ロード・フェードを含む遷移が進行中か返す。</summary>
    bool IsTransitionBusy() const;

private:
    // GetInstanceが参照する共有インスタンス。
    static SceneManager* sInstance;

    // 現在表示中、次に切り替える候補、ロード済み候補の各Sceneを所有する。
    std::unique_ptr<BaseScene> currentScene_;
    std::unique_ptr<BaseScene> nextScene_;
    std::unique_ptr<BaseScene> preparedScene_;

    // 背景で進む配置データ読込と素材準備の完了待ち。
    std::future<std::shared_ptr<ScenePreloadData>> loadingFuture_;
    std::future<void> assetCreationFuture_;

    // 次Sceneへ受け渡す事前読込結果と、ロード画面へ表示する進捗。
    std::shared_ptr<ScenePreloadData> preparedLoadData_;
    std::shared_ptr<ScenePreloadProgress> preloadProgress_;

    // Scene生成の登録表とEditorは外部所有。SceneManagerは借用する。
    AbstractSceneFactory* sceneFactory_ = nullptr;
    DebugEditor* debugEditor_ = nullptr;

    // 起動シーンなどユーザー設定を読むファイル。
    const std::string kUserConfigPath = "Resources/json/user_config.json";

    // 実行中かどうかと、Scene切替を識別する世代番号。
    bool isPlaying_ = false;
    uint64_t sceneGeneration_ = 0;
    TransitionPhase transitionPhase_ = TransitionPhase::kIdle;

    // 要求、現在、切替直前、ロード中のScene名を段階ごとに分けて保持する。
    std::string nextSceneName_ = "";
    std::string currentSceneName_;
    std::string pendingSceneNameForSwap_;
    std::string loadingTargetSceneName_;

    // ロード画面の表示秒数。短時間でも最小表示時間は維持する。
    float loadingElapsed_ = 0.0f;
    float minLoadingDisplayTime_ = 0.45f;

    // 事前生成したSceneのメインスレッド初期化が済んだかどうか。
    bool preparedSceneInitialized_ = false;

    // テクスチャ/モデルを段階転送する現在の要素番号。非同期側とも共有する。
    std::atomic<std::size_t> preparedTextureIndex_ = 0;
    std::atomic<std::size_t> preparedModelIndex_ = 0;

    // GPUアップロードの開始・送信、素材作成、Scene初期化の完了段階。
    bool asyncUploadBatchStarted_ = false;
    bool asyncUploadBatchSubmitted_ = false;
    bool assetCreationStarted_ = false;
    bool assetCreationFinished_ = false;
    bool preparedAssetsReady_ = false;
    bool sceneInitializationStarted_ = false;
    bool sceneInitializationFinished_ = false;

    // 現在開いているScene Assetの読込設定と、次回切替への引継ぎ指定。
    SceneLoadContext activeSceneLoadContext_;
    bool preserveSceneAssetForNextChange_ = false;

    // ロード画面を省いた直接切替の予約と、行き先側で暗転解除を担うかどうか。
    bool directTransitionPending_ = false;
    bool directDestinationHandlesReveal_ = false;
};

} // namespace engine
