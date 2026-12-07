#include "game/system/progress/GameDataManager.h"

bool GameDataManager::Save() {
    // 置換が済むまで未保存扱いにし、途中で失敗しても次回の保存対象に残す。
    dirty_ = true;
    nlohmann::json data;
    const std::filesystem::path savePath(GetSaveFilePath());
    const std::filesystem::path tempPath = savePath.wstring() + L".tmp";
    const std::filesystem::path backupPath = savePath.wstring() + L".bak";
    std::error_code ec;
    const bool hasPrimary = std::filesystem::exists(savePath, ec);
    // 本体の有無を確認する段階でファイルシステムのエラーがあれば、作成や置換を試さない。
    if (ec)
        return false;

    // 本体が既にあり、どの読込元からも既存JSONを回収できない場合は、復旧用に本体を保つ。
    if (!ReadSaveJson(activeSlot_, data) && hasPrimary)
        return false;
    // 有効なJSONオブジェクトを読めなかった新規保存などでは、進行項目を書ける空のオブジェクトを使う。
    if (!data.is_object())
        data = nlohmann::json::object();

    // 読めたJSONを土台にし、このクラスが管理する進行状況だけを書き換える。
    data["lives"] = lives_;
    data["coins"] = coins_;
    data["playTimeSeconds"] = playTimeSeconds_;
    data["clearedStages"] = clearedStages_; // クリア済みステージのインデックス。
    data["seenUnlockedStages"] = seenUnlockedStages_;

    // スターコイン取得状況を保存する
    nlohmann::json coinData;
    for (auto& [stageIdx, coins] : stageStarCoins_) {
        coinData[std::to_string(stageIdx)] = coins;
    }
    data["starCoins"] = coinData;

    try {
        std::filesystem::create_directories(savePath.parent_path());

        // 同じディレクトリの一時ファイルへ書き、完了した内容だけ本体へ置換する。
        std::ofstream outFile(tempPath, std::ios::binary | std::ios::trunc);
        // 一時ファイルを開けなければ、既存の本体を触る前に失敗を返す。
        if (!outFile)
            return false;
        outFile << data.dump(4);
        outFile.flush();
        // 一時ファイルへの書き込みやフラッシュが失敗した場合は、本体の置換へ進まない。
        if (!outFile.good())
            return false;
        outFile.close();
        // ファイルを閉じるときに書き込みエラーが出た場合も、本体は置き換えない。
        if (outFile.fail())
            return false;
        // 一時ファイルを閉じた後、Windows側の書き込みも確定させてから本体を触る。
        HANDLE tempHandle = ::CreateFileW(tempPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        // OSの書き込みを確定するためのハンドルを取得できなければ、置換を中止する。
        if (tempHandle == INVALID_HANDLE_VALUE)
            return false;
        const bool flushed = ::FlushFileBuffers(tempHandle) != 0;
        ::CloseHandle(tempHandle);
        // OS側の書き込み確定に失敗したら、正常なセーブとして本体へ移さない。
        if (!flushed)
            return false;

        nlohmann::json primary;
        // 本体が存在し、正常なJSONとして読める場合だけ、直前の世代をバックアップへコピーする。
        if (hasPrimary && ReadJsonFile(savePath, primary)) {
            std::filesystem::copy_file(savePath, backupPath, std::filesystem::copy_options::overwrite_existing, ec);
            // 有効な本体をバックアップに保存できなければ、直前の世代を失わないよう本体の置換を止める。
            if (ec)
                return false;
        }
        // バックアップの準備を終えた後で本体を置き換える。未保存フラグを下げるのは成功時だけ。
        if (!::MoveFileExW(tempPath.c_str(), savePath.c_str(),
                           MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return false;
        }
        dirty_ = false;
        saveDelaySeconds_ = 0.0f;
        return true;
    // ディレクトリ準備やJSONの書き出しで例外が起きた場合も、未保存フラグを残して失敗にする。
    } catch (const std::exception&) {
        return false;
    }
}

void GameDataManager::Load() {
    // 前のスロットの保存待ちと記録を消し、本体・バックアップ・旧形式のどれも読めなければ既定値で開始する。
    dirty_ = false;
    saveDelaySeconds_ = 0.0f;
    playTimeRemainder_ = 0.0f;
    lives_ = kStartingLives;
    coins_ = 0;
    playTimeSeconds_ = 0;
    clearedStages_.clear();
    seenUnlockedStages_.clear();
    stageStarCoins_.clear();

    nlohmann::json data;
    // 読み込めなかったスロットに以前の記録を持ち越さない。
    if (!ReadSaveJson(activeSlot_, data)) {
        return;
    }

    const auto counters = ReadSaveCounters(data);
    lives_ = counters.lives;
    coins_ = counters.coins;
    playTimeSeconds_ = counters.playTimeSeconds;
    clearedStages_ = ReadStageIndices(data, "clearedStages");
    seenUnlockedStages_ = ReadStageIndices(data, "seenUnlockedStages");

    // スターコインのステージ別項目は、保存値がJSONオブジェクトの場合だけ読む。
    if (data.contains("starCoins") && data["starCoins"].is_object()) {
        // ステージ番号と各コインの真偽を検証し、壊れた項目だけ読み飛ばす。
        for (auto it = data["starCoins"].begin(); it != data["starCoins"].end(); ++it) {
            std::int32_t stageIdx = 0;
            const std::string& key = it.key();
            const auto result = std::from_chars(key.data(), key.data() + key.size(), stageIdx);
            // キー全体をステージ番号にできない場合や、コインの値が配列でない項目は飛ばす。
            if (result.ec != std::errc{} || result.ptr != key.data() + key.size() || !it.value().is_array()) {
                continue;
            }
            std::vector<bool> starCoins(kStarCoinsPerStage, false);
            for (size_t index = 0; index < starCoins.size() && index < it.value().size(); ++index) {
                // 真偽値として読めたコインだけ、既定の未取得状態から書き換える。
                if (it.value()[index].is_boolean()) {
                    starCoins[index] = it.value()[index].get<bool>();
                }
            }
            stageStarCoins_[stageIdx] = std::move(starCoins);
        }
    }
}

// 型違いや欠損のある個別項目だけを既定値へ戻す。時間は秒単位。
GameDataManager::SaveSlotSummary GameDataManager::ReadSaveCounters(const nlohmann::json& data) {
    SaveSlotSummary summary;
    summary.exists = true;
    summary.lives = std::clamp(ReadInteger(data, "lives", kStartingLives), 0, kMaxLives);
    summary.coins = std::clamp(ReadInteger(data, "coins", 0), 0, kMaxCoins);
    summary.playTimeSeconds = (std::max)(0, ReadInteger(data, "playTimeSeconds", 0));
    return summary;
}

// 旧データの負の番号や重複番号は保持し、呼び出し側で意味を決める。
std::vector<std::int32_t> GameDataManager::ReadStageIndices(const nlohmann::json& data, const char* key) {
    const auto stages = data.find(key);
    std::vector<std::int32_t> indices;
    // 指定された配列がない場合は、空の記録として扱う。
    if (stages == data.end() || !stages->is_array()) {
        return indices;
    }
    for (const auto& value : *stages) {
        std::int32_t index = 0;
        // 32ビット整数として表現できない要素は、件数にも進行記録にも含めない。
        if (TryReadInteger(value, index)) {
            indices.push_back(index);
        }
    }
    return indices;
}

GameDataManager::SaveSlotSummary GameDataManager::GetSlotSummary(std::int32_t slotIndex) const {
    SaveSlotSummary summary;
    nlohmann::json data;
    // 本体・バックアップなどを読めない場合は、スロット未作成として既定の概要を返す。
    if (!ReadSaveJson(slotIndex, data)) {
        return summary;
    }

    summary = ReadSaveCounters(data);

    for (const auto stageIndex : ReadStageIndices(data, "clearedStages")) {
        // -1 はチュートリアル。0以上の番号だけを通常ステージのクリア件数に含める。
        if (stageIndex == -1) {
            summary.tutorialCleared = true;
        } else if (stageIndex >= 0) {
            summary.clearedStageCount++;
        }
    }

    // ステージごとの有効な三枠だけを数え、旧ファイルの余分な要素を一覧の件数に含めません。
    if (data.contains("starCoins") && data["starCoins"].is_object()) {
        for (auto it = data["starCoins"].begin(); it != data["starCoins"].end(); ++it) {
            // ステージの値が配列でなければ、そのグループを集計しない。
            if (!it.value().is_array())
                continue;
            const auto count = (std::min)(it.value().size(), static_cast<size_t>(kStarCoinsPerStage));
            for (size_t index = 0; index < count; ++index) {
                const auto& coin = it.value()[index];
                // 真偽値の true だけを取得済みとして数える。
                if (coin.is_boolean() && coin.get<bool>()) {
                    summary.collectedStarCoins++;
                }
            }
        }
    }

    return summary;
}

bool GameDataManager::ReadSaveJson(std::int32_t slotIndex, nlohmann::json& outData) const {
    const std::string path = GetSaveFilePath(slotIndex);
    // 現在のスロット本体が有効なら、ほかの世代を使わずその内容を返す。
    if (ReadJsonFile(path, outData))
        return true;
    // 本体を読めない場合でも、バックアップを読めたらその内容を復元に使う。
    if (ReadJsonFile(path + ".bak", outData))
        return true;
    // 旧形式の単一ファイルは、最初のスロットを読み込む場合だけ候補にする。
    return slotIndex == 0 && ReadJsonFile(GetLegacySaveFilePath(), outData);
}
