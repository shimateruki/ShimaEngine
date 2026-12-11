#pragma once

#include "json.hpp"
#include <filesystem>
#include <string>
#include <unordered_set>
#include <vector>

namespace engine {

// シーンと編集用素材の自動採用範囲。範囲外でも明示参照される素材は依存として保持します。
enum class RuntimeSceneRoots {
    kAllSceneAssets,
    kGameSceneAssets,
    kCompactGameSceneAssets,
    kSubmissionProjectAssets
};

// 配布するResourcesの依存関係を収集します。元の素材と保存データは読み取りだけに使います。
// ExecutablePackageWindowは、この結果を既存のコピー処理へ渡して実行セットを作成します。
struct RuntimeResourcePlan {
    /// <summary>選別中に参照したファイルのパス・サイズ・更新日時を記録し、コピー後に変更を検出する。</summary>
    struct Input {
        std::filesystem::path path;
        std::uintmax_t bytes = 0;
        std::filesystem::file_time_type modified;
    };
    // Resourcesからの相対パス。コピー処理と同じ小文字表記で照合します。
    std::unordered_set<std::wstring> excludedPaths;
    // 明示されたテクスチャの実ファイル。PNG/DDSの優先モードで除外しないResources相対パスです。
    std::unordered_set<std::wstring> explicitTexturePaths;
    // 含めた根拠、除外理由、解決できなかった指定と容量を記録します。
    nlohmann::json report;
    // 解析中やコピー中に編集された入力を検出し、古い依存一覧で配布を確定しないための記録。
    std::vector<Input> inputs;
};

// ゲーム用ソースとsceneRootsで選んだシーンから依存をたどります。提出用projectではエディターとテストの明示パスも集めます。
// additionalKeepは改行区切りの素材・フォルダー指定です。失敗時はfalseを返し、errorへ原因を格納します。
bool BuildRuntimeResourcePlan(const std::filesystem::path& projectRoot,
                              const std::string& additionalKeep, RuntimeSceneRoots sceneRoots,
                              RuntimeResourcePlan& result, std::string& error);

// コピー終了後に呼びます。解析に使ったソース・JSON・モデルが変わっていれば再作成を求めます。
bool ValidateRuntimeResourcePlan(const RuntimeResourcePlan& plan, std::string& error);

} // namespace engine
