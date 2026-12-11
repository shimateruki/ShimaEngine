#pragma once
#include "Model.h"
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace engine { class DirectXCommon; }
namespace engine { class ModelCommon; }

namespace engine {

// 担当：モデルの名前解決、CPU読込、GPU生成とキャッシュを管理する。
// 関連：Model（モデル本体）、ModelCommon（共有基盤）、ScenePreloader（事前準備）
// 主な入口：Initialize / PrepareModel / LoadModel / ReloadModel / Finalize
class ModelManager {
public:
    /// <summary>共通利用するモデル管理インスタンスを取得する。</summary>
    static ModelManager* GetInstance();

    /// <summary>
    /// モデル共通情報を初期化する。
    /// </summary>
    void Initialize(engine::DirectXCommon* dxCommon);

    /// <summary>
    /// 読み込み済みモデルと共通リソースを解放する。
    /// </summary>
    void Finalize();

    /// <summary>
    /// モデル名から読み込み済みモデルを取得し、未読み込みなら読み込む。
    /// </summary>
    // 戻り値はキャッシュが所有するモデルへの借用参照です。ReloadModelやFinalizeで無効になります。
    engine::Model* LoadModel(const std::string& modelName);

    // ファイル解析とテクスチャデコードをCPU側だけ先行し、GPU生成はLoadModelまで遅延します。
    bool PrepareModel(const std::string& modelName);

    /// <summary>
    /// 指定モデルを再読み込みする。
    /// </summary>
    bool ReloadModel(const std::string& modelName);

    /// <summary>
    /// 読み込み済みのモデル名一覧を取得する。
    /// </summary>
    std::vector<std::string> GetLoadedModelNames() const;

    // GPUへ読み込まず、Resources/3DModelに存在するモデル候補を列挙します。
    std::vector<std::string> GetAvailableModelNames() const;

    /// <summary>
    /// 既定のモデルディレクトリにあるモデルを一括読み込みする。
    /// </summary>
    void LoadAllModels();

    ModelCommon* GetModelCommon() const { return modelCommon_.get(); }

private:
    /// <summary>GPUリソース作成前に読み込んだモデルのCPU側データ。</summary>
    // 関連：ModelManager（この型を使う機能の本体）
    struct PreparedModel {
        std::string directoryPath;
        std::string fileName;
        engine::Model::ModelData data;
    };

    ModelManager() = default;

    ~ModelManager() = default;

    ModelManager(const ModelManager&) = delete;

    ModelManager& operator=(const ModelManager&) = delete;

    /// <summary>
    /// モデル名からディレクトリパスとファイル名を解決する。
    /// </summary>
    bool ResolveModelPath(const std::string& modelName, std::string& directoryPath, std::string& fileName) const;

private:
    // モデル描画共通情報と読み込み済みモデルのキャッシュ。
    std::unique_ptr<ModelCommon> modelCommon_;
    std::map<std::string, std::unique_ptr<engine::Model>> models_;
    std::map<std::string, std::unique_ptr<PreparedModel>> preparedModels_;
    mutable std::recursive_mutex mutex_;

    // 既定のモデル検索パスと拡張子。
    static const std::string kDefaultBaseDirectory;
    static const std::string kDefaultModelExtension;
};

} // namespace engine
