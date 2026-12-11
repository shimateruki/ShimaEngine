#pragma once
#include <cstdint>

#include "SceneSerializer.h"
#include "json.hpp"
#include <string>
#include <vector>

namespace engine {

// 担当：保存予定のJSONを既存ファイルと比較し、差分と確認UIを表示する。
// 関連：SceneSerializer（保存対象の作成・書込）、DebugEditor（操作）
// 主な入口：Build / Open / Draw / Close
class SceneSavePreview {
public:
    enum class Action {
        kNone,
        kConfirm,
        kCancel
    };

    /// <summary>
    /// 保存予定のデータと既存ファイルを比較し、表示用の差分を構築します。
    /// </summary>
    /// <param name="targets">保存先と新しい JSON データの一覧。</param>
    /// <param name="title">確認ダイアログに表示する題名。</param>
    void Build(const std::vector<SceneSerializer::SaveTarget>& targets, const std::string& title);

    /// 差分確認ダイアログを開く、または閉じます。
    void Open();

    // 保存確認画面を閉じる。書込は行わない。
    void Close();

    /// 差分確認ダイアログを描画し、保存・取消・操作なしを返します。
    Action Draw();

    // 表示状態と、確認後に呼び出し元が保存する対象を公開します。
    bool IsOpen() const { return isOpen_; }

    const std::vector<SceneSerializer::SaveTarget>& GetTargets() const { return targets_; }

    const std::string& GetTitle() const { return title_; }

    const std::string& GetSavedFilesLabel() const { return savedFilesLabel_; }

private:
    enum class ChangeKind {
        kAdded,
        kRemoved,
        kModified,
        kUnchanged,
        kFileAdded,
        kFileModified,
        kFileUnchanged,
        kFileInvalid
    };

    /// 追加・削除・変更されたObject単位の差分内容を保持する。
    // 関連：SceneSavePreview（この型を使う機能の本体）
    struct ObjectChange {
        ChangeKind kind = ChangeKind::kUnchanged;
        std::string name;
        std::string category;
        std::vector<std::string> details;
    };

    /// 1つの保存先ファイルについて、旧ファイルの有無とObject差分をまとめる。
    // 関連：SceneSavePreview（この型を使う機能の本体）
    struct FileDiff {
        SceneSerializer::SaveTarget target;
        bool oldFileExists = false;
        bool oldJsonValid = true;
        bool hasObjectList = false;
        std::int32_t addedCount = 0;
        std::int32_t removedCount = 0;
        std::int32_t modifiedCount = 0;
        std::int32_t unchangedCount = 0;
        std::vector<std::string> fileDetails;
        std::vector<ObjectChange> objects;
    };

    /// ファイル単位とオブジェクト単位の件数を表示用に集計します。
    // 関連：SceneSavePreview（この型を使う機能の本体）
    struct Summary {
        std::int32_t fileCount = 0;
        std::int32_t addedFiles = 0;
        std::int32_t modifiedFiles = 0;
        std::int32_t invalidFiles = 0;
        std::int32_t addedObjects = 0;
        std::int32_t removedObjects = 0;
        std::int32_t modifiedObjects = 0;
        std::int32_t unchangedObjects = 0;

        bool HasChanges() const {
            return addedFiles > 0 || modifiedFiles > 0 || invalidFiles > 0 ||
                   addedObjects > 0 || removedObjects > 0 || modifiedObjects > 0;
        }
    };

    // 既存 JSON と保存予定 JSON を比較し、表示用データを一度だけ構築します。
    FileDiff BuildFileDiff(const SceneSerializer::SaveTarget& target) const;

    // Object一覧は名前をキーにして旧版と新版を突き合わせる。
    void BuildObjectDiff(FileDiff& diff, const nlohmann::json& oldJson, const nlohmann::json& newJson) const;

    // Object一覧を持たないメタ情報などは、ファイルのJSON全体で変更を比較する。
    void BuildFileLevelDiff(FileDiff& diff, const nlohmann::json& oldJson, const nlohmann::json& newJson) const;

    // ファイルとObjectの件数を別々に集計し、既存JSONの読込失敗も独立して数える。
    void UpdateSummary();

    // JSON の表示名と、詳細差分に使う短い文字列を生成します。
    static std::string GetObjectName(const nlohmann::json& obj, const std::string& fallback);

    static std::string GetObjectCategory(const nlohmann::json& obj);

    // 差分一覧に収まるよう短い配列は展開し、大きい配列やObjectは件数で要約する。
    static std::string JsonValueToText(const nlohmann::json& value);

    /// JSONの差分を再帰的に集め、詳細表示用の短い説明リストへ変換する。
    static void CollectJsonDiffs(const nlohmann::json& before, const nlohmann::json& after, const std::string& path, std::vector<std::string>& outDetails, std::int32_t maxDetails);

#ifdef USE_IMGUI

    // 差分データを描画する処理。比較ロジックは SceneSavePreview.cpp に置きます。
    void DrawSummaryCards() const;

    // 保存対象ごとの増減を一覧化し、意図しないファイルの更新を見つけやすくします。
    void DrawFileSummaryTable() const;

    // 変更Objectを優先表示し、必要な場合だけ未変更行も展開します。
    void DrawFileDiff(FileDiff& diff);

    // 追加・削除・変更を同じ色規則で表し、各差分表の読み方を揃えます。
    void DrawChangeBadge(ChangeKind kind) const;

    const char* GetKindLabel(ChangeKind kind) const;
#endif

    // Build() で確定したスナップショットを、利用者が判断するまで保持します。
    std::vector<SceneSerializer::SaveTarget> targets_;
    std::vector<FileDiff> fileDiffs_;
    Summary summary_;
    std::string title_;
    std::string savedFilesLabel_;
    bool isOpen_ = false;
    bool requestOpenPopup_ = false;
    bool showUnchanged_ = false;
};

} // namespace engine
