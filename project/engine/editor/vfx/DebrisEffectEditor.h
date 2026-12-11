#pragma once
#include <cstdint>
#include "engine/editor/assets/JsonAssetBrowser.h"

#include "DebrisEffectManager.h"
#include "IEditable.h"

#include <array>
#include <string>
#include <vector>

namespace engine { class SceneManager; }

namespace engine {

// 担当：破片のモデル・飛散・衝突設定を編集し、保存・プレビューする。
// 関連：DebrisEffectManager（実行）、DebrisEffectConfig（設定）、EffectPreviewStage（確認環境）
// 主な入口：Initialize / Update / DrawImGui
class DebrisEffectEditor : public IEditable {
public:
    // プリセットとモデル候補を揃え、最初の編集状態に岩の破片設定を用意します。
    void Initialize(engine::SceneManager* sceneManager);

        // プレビュー中の破片エフェクトを更新します。
void Update(float deltaTime);

        // 破片モデル、発生数、速度、プリセット関連のUIを描画します。
void DrawImGui() override;

    std::string GetName() override { return "Debris Effect Editor"; }

private:
    JsonAssetBrowser files_;
        // 利用可能なモデルや保存済み設定の一覧を更新します。
void RefreshLists();

    // モデル入力欄を設定へ同期してからJSONを保存し、実行時のPreset登録も更新します。
    bool Save(const std::filesystem::path& path, const std::string& name);

    // 読込成功時だけ現在の設定と入力欄を差し替えます。
    bool Load(const std::filesystem::path& path);

        // 現在の設定で破片エフェクトを発生させ、見た目を確認します。
void Preview();

    engine::Vector3 GetPreviewPosition() const;

        // 設定データからUI編集用のモデルバッファへ内容を反映します。
void SyncModelBuffersFromConfig();

    // 編集中の入力バッファを確定したときだけ、保存対象の設定に反映します。
    void SyncConfigFromModelBuffers();

    // 岩の塊向けに大きめの破片と上方向の初速を設定します。
    void ApplyQuickPresetRock();

    // 木片向けに少数の破片と横への散り方を設定します。
    void ApplyQuickPresetWood();

    // 小石向けに小粒の破片を多めに散らす設定へ戻します。
    void ApplyQuickPresetPebble();

    engine::SceneManager* sceneManager_ = nullptr; // 現在シーンの取得元。借用参照。

    DebrisEffectConfig config_;

    std::array<char, 128> modelBuffer0_ = {};
    std::array<char, 128> modelBuffer1_ = {};
    std::array<char, 128> modelBuffer2_ = {};
    std::array<char, 128> modelBuffer3_ = {};

    std::vector<std::string> modelList_;

    float previewTime_ = 0.0f;

    std::int32_t lastStagePlayRequestSerial_ = 0; // 前回処理したプレビュー再生要求の番号。
    std::int32_t lastStageStopRequestSerial_ = 0; // 前回処理したプレビュー停止要求の番号。
    std::int32_t lastStageSeekRequestSerial_ = 0; // 前回処理したプレビューシーク要求の番号。

    bool clearBeforePreview_ = true;

    bool loopPreview_ = false;
    float loopInterval_ = 1.2f;
    float loopTimer_ = 0.0f; // プレビューを繰り返す経過秒数。

    float previewDistance_ = 8.0f;
};

} // namespace engine
