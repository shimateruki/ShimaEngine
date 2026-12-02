#pragma once
#ifdef USE_IMGUI
#include "engine/editor/core/IEditable.h"
#include "engine/utility/math/Math.h"
#include <optional>
#include <unordered_map>
#include <vector>

class BaseScene;
class SceneManager;
class DebugEditor;

// 担当：シーン別のデバッグ移動地点をEditor設定へ保存し、選んだ地点を再生側へ渡す。
// 関連：SceneManager（現在Scene）、DebugEditor（選択Object）、Binding（ゲーム側の移動処理）。
// 主な入口：Configure / Initialize / DrawImGui / Finalize
class DebugTeleportEditor final : public IEditable {
public:
    struct Point {
        std::string name;
        engine::Vector3 position{}; // プレイヤーの配置位置。ワールド座標。
        float yawRadians = 0.0f; // 移動後の水平向き。
    };

    struct Checkpoint {
        std::string id; // 再描画後も選択を引き継ぐ配置の識別子。
        Point start;
        bool isVolume = false;
    };

    struct Binding {
        std::string (*sceneKey)(const BaseScene&) = nullptr;
        std::vector<Point> (*defaults)(BaseScene&) = nullptr;
        std::optional<Point> (*playerPoint)(BaseScene&) = nullptr;
        bool (*request)(BaseScene&, const Point&) = nullptr;
        std::vector<Checkpoint> (*checkpoints)(BaseScene&) = nullptr;
        bool (*moveToCheckpoint)(BaseScene&, const std::string& id) = nullptr;
        std::optional<Point> (*currentRespawn)(BaseScene&) = nullptr;
    };

    static DebugTeleportEditor& GetInstance();
    void Configure(Binding binding);
    void Initialize(SceneManager* scenes, DebugEditor* editor);
    void Finalize();
    void DrawImGui() override;
    // 停止中の Game View に表示する、現在選択中の復活位置（ワールド座標）。
    std::optional<engine::Vector3> GetSelectedCheckpointPosition() const;
    std::string GetName() override { return "デバッグ移動エディター"; }

private:
    std::vector<Point>& GetPoints(const std::string& key, BaseScene& scene);
    bool SavePoints(const std::string& key, const std::vector<Point>& points);

    Binding binding_{};
    SceneManager* scenes_ = nullptr;
    DebugEditor* editor_ = nullptr;
    std::unordered_map<std::string, std::vector<Point>> pointsByScene_;
    std::string activeKey_;
    std::string status_;
    std::vector<Checkpoint> checkpoints_;
    std::string selectedCheckpointId_;
    BaseScene* checkpointScene_ = nullptr; // 一覧を取得したシーン。参照の一致確認にだけ使う。
    int lastDrawFrame_ = -2; // 閉じた Inspector を開き直したときの一覧更新に使う。

    void DrawCheckpoints(BaseScene& scene, bool refresh);
};

#endif
