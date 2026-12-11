#pragma once

#include "json.hpp"

#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace engine {

/// <summary>シーン初期化前に必要なアセットを列挙します。</summary>
// 関連：ScenePreloader（準備）、SceneManager / BaseScene（結果利用）
struct SceneLoadManifest {
    /// <summary>画像パスと、線形色空間で扱うかどうかの指定です。</summary>
    // 関連：ScenePreloader（準備）、SceneManager / BaseScene（結果利用）
    struct TextureRequest {
        std::string path;
        bool linear = false;
    };

    // レイアウト、明示的な依存アセットを種類ごとに保持します。Add 系関数は重複を除きます。
    std::vector<std::string> objectLayoutPaths;
    std::vector<std::string> spriteLayoutPaths;
    std::vector<std::string> additionalJsonPaths;
    std::vector<std::string> modelNames;
    std::vector<TextureRequest> textures;
    std::vector<std::string> audioPaths;

    // タイトルのように配置物が参照する粒子画像だけを読む場合は false にする。
    bool includeSharedParticleTextures = true;

    /// <summary>オブジェクトレイアウトを追加します。分割 JSON も読み込み候補になります。</summary>
    void AddObjectLayout(const std::string& path);

    /// <summary>スプライトレイアウトを追加します。</summary>
    void AddSpriteLayout(const std::string& path);

    /// <summary>追加の JSON 依存ファイルを登録します。</summary>
    void AddJson(const std::string& path);

    /// <summary>事前準備するモデル名を登録します。</summary>
    void AddModel(const std::string& modelName);

    /// <summary>事前デコードする画像と色空間を登録します。</summary>
    void AddTexture(const std::string& path, bool linear = false);

    /// <summary>事前ロードする音声ファイルを登録します。</summary>
    void AddAudio(const std::string& path);
};

/// <summary>事前読み込みで調べる依存アセットの種類。</summary>
enum class SceneDependencyType {
    kJson,
    kModel,
    kTexture,
    kAudio,
    kOther,
};

/// <summary>検出した依存アセットの種類、パス、存在状態です。</summary>
// 関連：ScenePreloader（準備）、SceneManager / BaseScene（結果利用）
struct SceneDependencyRecord {
    SceneDependencyType type = SceneDependencyType::kOther;
    std::string path;
    bool exists = true;
};

/// <summary>依存アセットと見つからなかったパスをまとめます。</summary>
// 関連：ScenePreloader（準備）、SceneManager / BaseScene（結果利用）
struct SceneDependencyReport {
    std::vector<SceneDependencyRecord> assets;
    std::vector<std::string> missingPaths;

    /// <summary>指定種類の依存アセット数を返します。</summary>
    std::size_t Count(SceneDependencyType type) const;
};

// 担当：ワーカーの進行状況を、スレッド間で安全に共有する。
// 関連：ScenePreloaderが進捗を更新し、SceneManagerが段階と割合をまとめて読み取る。
class ScenePreloadProgress {
public:
    enum class Phase {
        kDiscoveringDependencies,
        kPreparingAssets,
        kComplete,
    };

    struct Snapshot {
        Phase phase;
        float ratio; // 現在の段階内での進み具合。0から1。
    };

    // 最初に分かっているJSONの件数を探索の目安として保存する。
    void Begin(std::size_t initialJsonCount);

    // 探索を終えて確定した素材の件数を設定し、素材の完了数をゼロから数える。
    void BeginAssetPreparation(std::size_t totalAssets);

    // 現在の段階で処理を試みた一件を数え、直近のパスを記録する。
    void Advance(const std::string& currentTask);

    // 先読みから戻れる状態を通知する。失敗時に空の結果で続ける場合も含む。
    void Finish();

    // 段階の変更と同じロックで割合を取得し、異なる段階の値が混ざらないようにする。
    Snapshot GetSnapshot() const;

    // 最後に処理したパスのコピーを返す。
    std::string GetCurrentTask() const;

private:
    mutable std::mutex taskMutex_;
    Phase phase_ = Phase::kDiscoveringDependencies;
    std::size_t initialJsonCount_ = 1; // 探索開始時の目安。後から見つけたJSONは加えない。
    std::size_t totalAssets_ = 0; // 探索完了時に確定した画像・モデル・音声の総数。
    std::size_t completedTasks_ = 0; // 現在の段階で処理した件数。
    std::string currentTask_;
};

// 担当：事前準備したJSONとアセット一覧を、シーン初期化へ引き渡す。
// 関連：ScenePreloader（生成）、BaseScene（利用）、SceneManager（保持）
// 主な入口：TakeJson
struct ScenePreloadData {
public:
    /// <summary>読み込み済み JSON を取り出し、保持領域から削除します。</summary>
    /// <param name="path">読み込み時と同じ正規化対象のパス。</param>
    /// <param name="destination">見つかった JSON の移動先。</param>
    /// <returns>該当 JSON があれば true。</returns>
    bool TakeJson(const std::string& path, nlohmann::json& destination);

    // JSON は TakeJson で消費されます。その他の一覧はシーン側の段階的な初期化に渡します。
    std::unordered_map<std::string, nlohmann::json> jsonDocuments;
    std::vector<std::string> modelNames;
    std::vector<SceneLoadManifest::TextureRequest> textures;
    std::vector<std::string> audioPaths;

    // 配置JSONから参照された GPU パーティクルのプリセット名。
    std::vector<std::string> gpuParticlePresetNames;
    SceneDependencyReport dependencyReport;
    std::vector<std::string> warnings;
};

// 担当：シーンの依存ファイルを調べ、ワーカーで可能なCPU側準備を行う。
// 関連：SceneLoadManifest（要求）、ScenePreloadData（結果）、ModelManager / TextureManager
// 主な入口：Prepare / Inspect
// GPU資源の最終生成・転送の確定はメインスレッド側で行う。
class ScenePreloader {
public:
    /// <summary>JSON の解析から参照アセットを辿り、画像・モデル・音声を事前準備します。</summary>
    /// <param name="manifest">シーンが明示した依存ファイル。</param>
    /// <param name="progress">進行状況の共有先。不要なら nullptr。</param>
    /// <returns>シーン初期化へ引き渡すデータと不足アセットの報告。</returns>
    static std::shared_ptr<ScenePreloadData> Prepare(
        const SceneLoadManifest& manifest,
        const std::shared_ptr<ScenePreloadProgress>& progress);

    /// <summary>依存ファイルを調べてCPU側の事前準備を行い、存在状態を報告します。</summary>
    /// <param name="manifest">調査対象の依存ファイル。</param>
    /// <returns>検出した依存アセットの一覧。</returns>
    /// <remarks>Prepareと同じ経路で画像・モデル・音声も準備するため、読み取りだけの検査ではありません。</remarks>
    static SceneDependencyReport Inspect(const SceneLoadManifest& manifest);
};

} // namespace engine
