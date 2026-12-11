#pragma once

#include "engine/utility/math/Math.h"

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace engine {

// 担当：道の曲線を選択地形へ投影し、シーンが通常モデルとして再読込できる形で保存する。
// 関連：DebugEditor（投影先・編集状態・シーンへの登録）、ModelManager（OBJの読込）。
// 主な入口：Bake。
namespace terrainRoadMesh {

struct BakedRoad {
    std::string modelName;   // Resources/3DModelからの相対モデル名。
    std::string texturePath; // プロジェクトからの相対テクスチャパス。
    engine::Vector3 origin;  // 道モデルを置くワールド原点。
};

// ワールド座標の曲線と幅を、projectで得た地形面に沿う装飾モデルに変換する。
// halfWidthとfeatherは片側のワールド長。stableIdは新規モデル用の英数・ハイフン・アンダースコア。
// 投影先がない区画は面を張らない。全体が配置できない場合はファイルを公開せず、理由をerrorに返す。
std::optional<BakedRoad> Bake(
    std::span<const engine::Vector3> samples, float halfWidth, float feather,
    const std::function<std::optional<engine::RayResult>(const engine::Vector3&)>& project,
    std::string_view stableId, std::string& error);

} // namespace terrainRoadMesh

} // namespace engine
