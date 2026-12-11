#pragma once

#include <nlohmann/json_fwd.hpp>

// 担当：Editorで共有するImGuiとギズモ関連のインクルードをまとめる。
// 関連：各Editorの実装、ImGui / ImGuizmo（UI・操作）

namespace engine {

// エディタ全体で使う共通の列挙型
enum class SaveMode {
    kAll,
    kPlayer,
    kEnemy,
    kObject,
    kCamera
};

} // namespace engine

namespace engine { class Object3D; }

namespace engine {

namespace editorCommon {
// シーン保存とUndoで親の名前とGUIDを同じ形式で記録する。必要なら親にGUIDを発行する。
void WriteObjectParentReference(nlohmann::json& data, const engine::Object3D& object);
}

} // namespace engine

#ifdef USE_IMGUI
#include "engine/utility/math/Math.h"
namespace engine {

namespace editorCommon {
// worldを位置・ラジアン回転・スケールへ分解する。出力はすべてワールド基準。
void DecomposeWorldPose(const engine::Matrix4x4& world, engine::Vector3& position,
    engine::Vector3& rotation, engine::Vector3& scale);
}

} // namespace engine
#endif
