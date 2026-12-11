#include "game/system/progress/StageCatalog.h"

#include "json.hpp"

#include <fstream>
#include <unordered_set>
#include <utility>

bool StageCatalog::LoadFromJson(const std::string& path, std::vector<StageData>& output) {
    // 壊れた要素を除いてから一括反映し、失敗時は既存の一覧を維持します。
    std::ifstream file(path);

    // 一覧ファイルを開けない場合は、新しいステージ一覧を作れない。
    if (!file.is_open()) {
        return false;
    }

    // ファイルが開けても解析できない場合は失敗を返し、現在のカタログは保持します。
    nlohmann::json root;
    try {
        file >> root;
    } catch (const nlohmann::json::exception&) {
        return false;
    }

    // ルートがオブジェクトで、stagesを配列として読める形式だけ受け付ける。
    if (!root.is_object() || !root.contains("stages") || !root["stages"].is_array()) {
        return false;
    }

    // 各項目を型ごとに読み、旧データで欠けている項目には呼び出し側の既定値を使います。
    auto readString = [](const nlohmann::json& value, const char* key, const std::string& fallback) {
        return value.contains(key) && value[key].is_string() ? value[key].get<std::string>() : fallback;
    };

    auto readBool = [](const nlohmann::json& value, const char* key, bool fallback) {
        return value.contains(key) && value[key].is_boolean() ? value[key].get<bool>() : fallback;
    };

    std::vector<StageData> loadedStages;
    std::unordered_set<std::string> usedIds;

    // 配置元やIDが欠けた行と重複IDを除き、残った一覧だけを最後にまとめて反映する。
    for (const auto& stageJson : root["stages"]) {
        // 配列の中でオブジェクト以外の要素は、ステージの設定として解釈しない。
        if (!stageJson.is_object()) {
            continue;
        }

        StageData data;
        data.id = readString(stageJson, "id", "");
        data.name = readString(stageJson, "name", data.id);
        data.levelPath = readString(stageJson, "levelPath", "");
        data.spritePath = readString(stageJson, "spritePath", "Resources/json/sprite/stage1_sprite.json");
        data.bgmPath = readString(stageJson, "bgmPath", "");
        data.description = readString(stageJson, "description", "");
        data.lightPath = readString(stageJson, "lightPath", "");
        data.skyboxPath = readString(stageJson, "skyboxPath", "");
        data.gateNameTexturePath = readString(stageJson, "gateNameTexturePath", "");
        data.hasStarCoins = readBool(stageJson, "hasStarCoins", data.id != "stage3");
        data.cameraPath = readString(stageJson, "cameraPath", "");

        // IDか配置先が空の行と、すでに採用したIDが出てきた行を飛ばす。
        if (data.id.empty() || data.levelPath.empty() || !usedIds.insert(data.id).second) {
            continue;
        }

        loadedStages.push_back(std::move(data));
    }

    // 有効なステージが一件もなければ一覧を入れ替えません。
    if (loadedStages.empty()) {
        return false;
    }

    output = std::move(loadedStages);
    return true;
}

std::vector<StageData> StageCatalog::CreateFallback() {
    // カタログ JSON が読めない場合も、同じ順序で各ステージを参照できるようにする。
    return {
        {.id = "stage1",
         .name = "Stage 1",
         .levelPath = "Resources/json/3Dobject/stage1.json",
         .spritePath = "Resources/json/sprite/stage1_sprite.json"},
        {.id = "stage2",
         .name = "Stage 2",
         .levelPath = "Resources/json/3Dobject/stage2.json",
         .spritePath = "Resources/json/sprite/stage2_sprite.json"},
        {.id = "stage3",
         .name = "Stage 3",
         .levelPath = "Resources/json/3Dobject/stage3.json",
         .spritePath = "Resources/json/sprite/stage3_sprite.json",
         .hasStarCoins = false},
        {.id = "stage4",
         .name = "Stage 4",
         .levelPath = "Resources/json/3Dobject/stage4.json",
         .spritePath = "Resources/json/sprite/stage4_sprite.json"},
        {.id = "stage5",
         .name = "Stage 5",
         .levelPath = "Resources/json/3Dobject/stage5.json",
         .spritePath = "Resources/json/sprite/stage5_sprite.json"},
    };
}
