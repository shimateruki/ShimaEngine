#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "json.hpp"
#include "game/system/scene/RuntimePresetCatalog.h"

// 前方宣言
namespace engine { class BaseScene; }
namespace engine { class Object3D; class Object3DCommon; }

// JSON に保存されたステージ配置データを、シーン上のオブジェクトへ復元するローダー
// 関連：各Factoryで配置物を作り、BaseSceneへ追加して親子関係やゲーム用参照を接続する。
// 主な入口：BeginObjectLayoutLoad / ContinueObjectLayoutLoad / LoadSpriteLayout
class LevelLoader {
  public:
    /// <summary>
    /// 分割 JSON が一つでもあればカテゴリ別ファイルを優先して読み込む。
    /// 生成後に GUID を優先して親子関係を結び、敵の Player 参照を設定する。
    /// </summary>
    void LoadObjectLayout(engine::BaseScene* scene, const std::string& filename, bool resolveSceneAssetPath = true);

    /// <summary>ゲームシーンの配置を数フレームに分けて復元するための開始処理。</summary>
    void BeginObjectLayoutLoad(engine::BaseScene* scene, const std::string& filename, bool resolveSceneAssetPath = true);

    /// <summary>最大 maxObjects 件を生成する。全ファイルの生成と参照解決が終わると true。</summary>
    bool ContinueObjectLayoutLoad(engine::BaseScene* scene, size_t maxObjects);

    /// <summary>現在のファイルと生成済み件数から、配置復元の概算進捗を返す。</summary>
    float GetObjectLayoutLoadProgress() const;

    /// <summary>
    /// スプライト配置データを読み込む。Scene Asset の参照先へ解決してから配置する。
    /// </summary>
    void LoadSpriteLayout(engine::BaseScene* scene, const std::string& filename);

    /// <summary>Replay復元後の敵へ、Player参照と派生敵の生成Callbackを接続し直す。</summary>
    static void ConfigureEnemyRuntimeReferences(engine::BaseScene* scene);

  private:
    /// <summary>現在の配置JSONから残り件数内のObjectを生成する。</summary>
    /// <returns>現在のファイルを処理し終えたら true。件数上限で同じファイルを次回も処理する場合は false。</returns>
    bool LoadSingleJson(engine::BaseScene* scene, const std::string& filename, size_t& remainingObjects);

    /// <summary>同名Objectを再利用するか、Factoryで生成してシーンへ登録する。</summary>
    engine::Object3D* FindOrCreateLayoutObject(
        engine::BaseScene* scene, engine::Object3DCommon* object3dCommon, const std::vector<std::unique_ptr<engine::Object3D>>& objects,
        const nlohmann::json& objData, const std::string& name);

    /// <summary>生成・登録済みのObjectへコンポーネント、描画、衝突、配置値を適用する。</summary>
    static void ApplyLayoutSettings(engine::Object3D* targetObject, const nlohmann::json& objData);

    /// <summary>全配置ファイルの生成後に解決する親GUIDまたは旧形式の名前を控える。</summary>
    void QueueLayoutParent(engine::Object3D* targetObject, const nlohmann::json& objData);

  private:
    // 全 Object 生成後に親を解決する識別情報。GUID と旧形式の名前参照を保持する。
    struct PendingParentReference {
        std::string guid;
        std::string legacyName;
    };

    // 子オブジェクト読み込み後に親子関係を解決するための待機リスト。
    std::map<engine::Object3D*, PendingParentReference> parentPendingList_;
    std::vector<std::string> pendingObjectFiles_;
    size_t pendingFileIndex_ = 0;
    size_t pendingObjectIndex_ = 0;
    nlohmann::json pendingObjects_ = nlohmann::json::array();
    bool pendingFileLoaded_ = false;
    bool objectLayoutLoading_ = false;
    std::int32_t preparationStep_ = 0;
    RuntimePresetCatalog runtimePresets_;
};
