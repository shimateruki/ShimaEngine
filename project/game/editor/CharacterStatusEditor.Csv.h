#pragma once

#ifdef USE_IMGUI
namespace engine { class BaseScene; }
class GameplayStatusManager;

namespace characterStatusEditor {

// 「基本ステータス」のCSV欄を描画し、敵の基礎値を適用したフレームだけtrueを返す。
bool DrawEnemyStatusCsv(engine::BaseScene* scene, GameplayStatusManager& manager);

} // namespace characterStatusEditor
#endif
