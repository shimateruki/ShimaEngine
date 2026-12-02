#pragma once
#include <cstdint>
#include <string>
class BaseScene;

// 基本値の編集・保存と通常Sceneへの適用をゲーム側で担当します。
namespace characterStatusEditor {
void Register();
#ifdef USE_IMGUI
// ゲーム設定のInspectorから、敵タイプの一覧と選択した基本値を表示する。
void DrawEnemyList(BaseScene* scene);
// スナップショット復元後に、Play中にこの一覧で変更した敵タイプを再適用する。
// 元シーンを再ロードする場合はnullptrを渡し、再適用の予約だけ破棄する。
void FinishEnemyListPlayEdits(BaseScene* restoredScene);
#endif
// 空のtypeはPlayer、"*"は全種類。Editor内部のダミーや複製には適用しません。
std::int32_t Apply(BaseScene* scene, const std::string& type);
}
