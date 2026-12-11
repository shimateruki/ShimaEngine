#pragma once
#include <cstdint>
#ifdef USE_IMGUI
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace engine {

// 担当：Editor専用のショートカット・表示状態と保存を管理する。
// 関連：EditorCommandRegistry（コマンド）、GameEditorController（登録）、KeyConfig（ゲーム入力とは別）
// 主な入口：Get / Load / Save / HandleShortcuts / DrawToolsMenu
class EditorToolSettings {
public:
    // 補助表示の分類。保存時は従来どおり項目のIDだけを使う。
    enum class VisibilityGroup { kCollisionEvents, kSceneEditing, kCamera, kAnimationEffects, kDiagnostics };

    static EditorToolSettings& Get();

    // 登録したEditorツールと表示状態の管理情報を初期化する。
    void Clear();

    // ツールを表示・ショートカット対象として登録する。コールバックの所有権は移す。
    void AddTool(const std::string& id, const std::string& name, const std::string& category,
        std::function<void()> open, std::function<bool()> available);

    // value は登録中ずっと有効である必要がある。所有先が短命ならポインタなし版を使う。
    void AddVisibility(VisibilityGroup group, const std::string& id, const std::string& name, bool* value);

    // 可視性フラグをこの設定オブジェクト内で所有する。
    void AddVisibility(VisibilityGroup group, const std::string& id, const std::string& name);

    // 描画時にも確認し、別パネルからの変更で一時非表示が解除されるのを防ぎます。
    bool IsVisible(const std::string& id) const;

    bool IsTemporarilyHidden() const { return hidden_; }

    // 保存済み設定を読み込む。保存ファイルがない場合は現在の登録値を使う。
    void Load();

    // キー競合を検査してから一時ファイル経由で保存する。
    void Save();

    // ツール設定ウィンドウを開く。
    void Open() { open_ = true; }

    // ショートカット設定の編集画面。実際のキー受付は HandleShortcuts で行う。
    void DrawWindow();

    // 登録ツールの操作メニューを描画する。
    void DrawToolsMenu();

    // Editorウィンドウの表示切替メニューを描画する。
    void DrawVisibilityMenu();

    // 編集可能な状態だけで登録キーを処理する。文字入力・ポップアップ中は実行しない。
    void HandleShortcuts(bool editing);

private:
    // コマンド識別子と編集用ショートカット。ゲーム操作の KeyConfig とは別に保存する。
    // 関連：EditorToolSettings（この型を使う機能の本体）
    struct Tool {
        std::string id, name, category;
        std::int32_t key = 0;
        bool ctrl = false, shift = false, alt = false;
    };

    // 外部の表示フラグを借用し、一括非表示の解除時に beforeHide へ戻す。
    // 関連：EditorToolSettings（この型を使う機能の本体）
    struct Visibility {
        VisibilityGroup group;
        std::string id, name;
        bool* value;
        bool beforeHide = false;
    };

    std::string Label(const Tool& tool) const;

    std::string Conflict(const Tool& tool) const;

    // ツール設定を共通コマンド登録へ反映する。
    void RefreshCommand(const Tool& tool);

    std::string Snapshot() const;

    // 一括非表示の前に控えた表示状態へ戻す。
    void RestoreHidden();

    void SetAllVisible(bool visible);

    std::vector<Tool> tools_;
    std::vector<Visibility> visibility_;
    std::map<std::string, bool> ownedVisibility_;
    bool open_ = false, hidden_ = false;
    char filter_[128] = {};
    std::string status_, saved_;
};

} // namespace engine
#endif
