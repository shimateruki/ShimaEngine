#pragma once

#ifdef USE_IMGUI

#include <cstdint>
#include "engine/editor/scene/placement/TerrainPlacementGeometry.h"
#include <optional>
#include <string>
#include <vector>

namespace engine { class BaseScene; }
namespace engine { class DebugEditor; }
namespace engine { class Object3D; }

namespace engine {

// 担当：選択地形への道の作成と、指定範囲へのプリセット配置を編集・確認する。
// 関連：DebugEditor（選択・Undo・シーン保存）、TerrainRoadMesh（道モデルの書き出し）。
// 主な入口：Open / Update。設定は確定したオブジェクトの components に記録する。
class TerrainPlacementEditor final {
public:
    void Open(DebugEditor& editor);
    bool Update(DebugEditor& editor);
    bool IsCapturingInput() const { return open_ && input_ != Input::kNone; }

private:
    enum class Input { kNone, kRoad, kArea };

    // Game Viewの操作と接地は同じ地形に絞り、床の上下にある別の面へは移さない。
    engine::Object3D* ResolveGround(DebugEditor& editor) const;
    std::optional<engine::RayResult> Project(DebugEditor& editor, const engine::Object3D& ground,
        const engine::Vector3& position) const;
    void UpdatePoints(DebugEditor& editor, const engine::Object3D& ground);
    void DrawOverlay(DebugEditor& editor) const;

    // 散布のプレビューは現在の種・プリセット・範囲に対応する確定候補を保持する。
    bool PreviewScatter(DebugEditor& editor);
    bool ApplyRoad(DebugEditor& editor);
    bool ApplyScatter(DebugEditor& editor);
    bool LoadSelected(DebugEditor& editor);
    void SetGround(DebugEditor& editor, engine::Object3D& ground);

    engine::BaseScene* scene_ = nullptr; // 入力を開始したシーン。現在の所有シーンと照合するだけに使う。
    std::string sceneFilename_;
    bool open_ = false;
    Input input_ = Input::kNone;
    std::int32_t dragIndex_ = -1; // 編集中の点。負ならマウスを捕捉していない。
    std::string groundGuid_;
    std::string roadGuid_;
    std::string scatterGuid_;
    std::vector<engine::Vector3> roadPoints_; // 選択地形上のワールド座標。
    std::vector<engine::Vector3> areaPoints_; // 配置対象の外周を順に記録したワールド座標。
    std::vector<terrainPlacementGeometry::ScatterPoint> candidates_;
    float roadWidth_ = 5.0f; // ワールド単位の全幅。
    float feather_ = 1.5f; // 道の片側に足す、境界のぼかし幅。
    std::string primaryPreset_;
    std::string secondaryPreset_;
    std::int32_t seed_ = 413;
    std::int32_t targetCount_ = 45;
    float spacing_ = 1.25f; // 配置物の中心同士に設けるワールド単位の最小間隔。
    float secondaryRate_ = 0.25f;
    float primaryRadius_ = 0.0f;
    float secondaryRadius_ = 0.0f;
    bool previewReady_ = false;
    std::string status_;
};

} // namespace engine

#endif
