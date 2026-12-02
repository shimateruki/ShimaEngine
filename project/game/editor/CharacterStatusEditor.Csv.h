#pragma once

#ifdef USE_IMGUI
class BaseScene;
class GameplayStatusManager;

namespace characterStatusEditor {

// 「基本ステータス」のCSV欄を描画し、敵の基礎値を適用したフレームだけtrueを返す。
bool DrawEnemyStatusCsv(BaseScene* scene, GameplayStatusManager& manager);

} // namespace characterStatusEditor
#endif
