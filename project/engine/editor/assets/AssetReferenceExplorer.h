#pragma once

#ifdef USE_IMGUI

#include "AssetDatabase.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace engine { class DebugEditor; }

namespace engine {

// 担当：資産の参照元と欠損を索引化し、修復候補を提示・適用する。
// 関連：AssetDatabase（GUID・パス解決）、DebugEditor（対象選択）
// 主な入口：Initialize / Open / Draw / Finalize
class AssetReferenceExplorer {
public:
    /// エディターへの参照を設定します。所有権は受け取りません。
    void Initialize(DebugEditor* editor);

    /// 検索用にパス区切りと大文字小文字を正規化します。
    static std::string Normalize(std::string value);

    // Editor への参照と探索結果をまとめて破棄し、再オープン時に古い一覧を見せない。
    void Finalize();

    /// 指定資産を選択して開き、次回描画時の再走査を予約します。
    void Open(const std::string& assetPath = {});

    /// 参照結果と修復 UI を描画します。
    void Draw();

    bool IsOpen() const { return open_; }

private:
    enum class UsageKind {
        kDirect,
        kDynamicCandidate,
    };

    /// JSON 内の値と参照元位置を保持します。
    // 関連：AssetReferenceExplorer（この型を使う機能の本体）
    struct Usage {
        std::string ownerPath;
        std::string jsonPointer;
        std::string value;
        std::string ownerCategory;
        UsageKind kind = UsageKind::kDirect;
    };

    /// 解決できなかった値と、修復候補の GUID を保持します。
    // 関連：AssetReferenceExplorer（この型を使う機能の本体）
    struct MissingReference {
        std::string ownerPath;
        std::string jsonPointer;
        std::string key;
        std::string value;
        std::vector<std::string> candidateGuids;
        std::int32_t selectedCandidate = 0;
    };

    // 参照索引の構築。AssetDatabase の世代が変わったときに再実行します。
    void RefreshIndex();

    // 同一資産を GUID、パス、Resources 相対パスで引けるようにします。
    void BuildAliasIndex();

    // 壊れたJSON一件で探索全体を止めず、そのアセットだけを読み飛ばす。
    void ScanJsonAsset(const EditorAssetRecord& owner);

    // JSON Pointer を更新しながら葉の文字列へ降り、修復時に同じ値だけを安全に書き換えます。
    void VisitJson(
        const nlohmann::json& value,
        const std::string& ownerPath,
        const std::string& pointer,
        const std::string& key,
        std::unordered_map<std::string, std::vector<Usage>>& destination,
        bool collectMissing);

    // パス・名前などの別名から候補を解決し、欠損参照の修復候補を絞ります。
    std::vector<std::size_t> ResolveCandidates(const std::string& value, const std::string& key) const;

    std::vector<std::size_t> FindRepairCandidates(const MissingReference& missing) const;

    // モデル参照のキーにはモデルルートからのフォルダ名を、それ以外は元パスを返す。
    std::string MakeReferenceValue(const EditorAssetRecord& asset, const std::string& key) const;

    // 選んだ修復先へ参照を書き換え、結果をメッセージで返す。
    bool RepairMissingReference(MissingReference& missing, std::string& message);

    // 指定パスのAssetを選択し、詳細表示の対象にする。
    void SelectAssetByPath(const std::string& path);

    // 参照索引の表示と利用者が選んだ修復先の入力を扱います。
    void DrawAssetBrowser();

    // GUIDを索引へ引き直し、更新で消えたAssetの古いポインタは使いません。
    void DrawSelectedAssetDetails();

    // 選択Objectをその場でJSON化して、保存前のAsset参照も確認します。
    void DrawSelectedObjectReferences();

    // 未解決候補には名前参照も含むため、修復は自動一括ではなく個別に提示します。
    void DrawMissingReferences();

    // 参照元とJSON Pointerを併記し、同名Assetのどの設定か追えるようにします。
    void DrawUsageList(const std::vector<Usage>& usages, UsageKind kind) const;

    // JSON Pointerの特別文字は規約の順にエスケープして参照先を一意にする。
    static std::string EscapeJsonPointerToken(const std::string& token);

    static std::string GetOwnerCategory(const std::string& path);

    static bool IsReferenceLikeKey(const std::string& key);

    static bool IsDirectReferenceValue(const std::string& value);

private:
    // UI の選択状態と、AssetDatabase の世代に対応する参照索引。
    DebugEditor* editor_ = nullptr;
    bool open_ = false;

    bool rescanRequested_ = false;
    std::uint64_t indexedGeneration_ = 0; // 参照索引を作成したAsset世代。

    std::string requestedAssetPath_; // 次に詳細を表示するAssetのパス。
    std::string selectedGuid_;

    std::unordered_map<std::string, std::vector<std::size_t>> aliasToAssetIndices_;
    std::unordered_map<std::string, std::vector<Usage>> usagesByGuid_;
    std::vector<MissingReference> missingReferences_;

    char assetFilter_[192] = {};

    char renameBuffer_[260] = {};
    std::string renameBufferGuid_;

    std::string statusMessage_;
    bool requestDeleteConfirm_ = false;
};

} // namespace engine

#endif
