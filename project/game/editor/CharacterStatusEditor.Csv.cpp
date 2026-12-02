#define NOMINMAX
#include "game/editor/CharacterStatusEditor.Csv.h"

#ifdef USE_IMGUI
#include "game/editor/CharacterStatusEditor.h"
#include "game/system/rules/GameplayStatusManager.h"
#include "DirectXCommon.h"
#include "WinApp.h"
#include "imgui.h"
#include <commdlg.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

#pragma comment(lib, "Comdlg32.lib")

namespace {
namespace fs = std::filesystem;
using CharacterStatus = GameplayStatusManager::CharacterStatus;

// 表示名、CSVの列名、保存先のメンバー、編集可能な範囲を一組にする。
struct StatusColumn {
    const char* key;
    const char* label;
    float CharacterStatus::*member;
    float minimum;
    float maximum;
};
constexpr std::array kColumns{
    StatusColumn{"maxHp", "最大HP", &CharacterStatus::maxHp, 1.0f, 9999.0f},
    StatusColumn{"attackPower", "攻撃力倍率", &CharacterStatus::attackPower, 0.0f, 100.0f},
    StatusColumn{"speed", "移動速度", &CharacterStatus::speed, 0.0f, 100.0f},
};
constexpr size_t kFieldCount = kColumns.size() + 1;
constexpr std::streamoff kMaxCsvBytes = 1024 * 1024;
using StatusValues = std::array<float, kColumns.size()>;

// 読込元の行番号を保持して、検証エラーと差分の対応が分かるようにする。
struct CsvEnemy {
    std::string type;
    size_t line = 0;
    StatusValues values{};
};

// CSVの要求値と、確認画面を開いたときの値を照合に使う。
struct StatusChange {
    CsvEnemy row;
    StatusValues before{};
    bool operator==(const StatusChange& other) const {
        return row.type == other.row.type && row.values == other.row.values && before == other.before;
    }
};

// 引用符を使わないセルの前後から空白とタブだけを除去する。
std::string_view Trim(std::string_view field) {
    constexpr std::string_view blanks = " \t";
    const auto first = field.find_first_not_of(blanks);
    // 空欄は数値の変換側でエラーにするため、空のまま返す。
    if (first == std::string_view::npos) return {};
    return field.substr(first, field.find_last_not_of(blanks) - first + 1);
}

// この表の項目はすべて1行で表せる。Excel等が出力する引用符付きのセルも受け付ける。
bool SplitRow(std::string_view line, std::array<std::string, kFieldCount>& fields) {
    for (size_t i = 0; i < fields.size(); ++i) {
        if (line.starts_with('"')) {
            // 引用符を閉じた直後は区切りか行末。セル内の二重引用符は1つへ復元する。
            line.remove_prefix(1);
            bool closed = false;
            while (!line.empty()) {
                const char c = line.front();
                line.remove_prefix(1);
                if (c == '"') {
                    if (!line.starts_with('"')) {
                        closed = true;
                        break;
                    }
                    line.remove_prefix(1);
                }
                fields[i].push_back(c);
            }
            if (!closed) return false;
        } else {
            const auto comma = line.find(',');
            const auto field = line.substr(0, comma);
            if (field.find('"') != std::string_view::npos) return false;
            fields[i] = Trim(field);
            line.remove_prefix(field.size());
        }

        // 列の過不足を空の数値として見逃さないよう、ここで区切り数を確かめる。
        if (i + 1 == fields.size()) return line.empty();
        if (!line.starts_with(',')) return false;
        line.remove_prefix(1);
    }
    return false;
}

std::string CsvError(size_t line, std::string message) {
    return std::to_string(line) + " 行目: " + message;
}

// 全行を検証してから行データを返す。失敗したCSVから差分や保存を作らない。
std::string ReadCsv(const fs::path& path, const GameplayStatusManager& manager, std::vector<CsvEnemy>& rows) {
    // 内訳を解析する前にファイルが開けることと、調整表として扱えるサイズを確認する。
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) return "CSVを開けませんでした。";
    if (input.tellg() > kMaxCsvBytes) return "CSVが1 MiBを超えています。";
    input.seekg(0);

    // ヘッダー名で列を解決するので、シートで列を並べ替えても同じ項目へ読み込める。
    std::array<size_t, kFieldCount> fieldIndex{};
    constexpr std::array<std::string_view, kFieldCount> fieldNames{
        "enemyType", kColumns[0].key, kColumns[1].key, kColumns[2].key};
    std::unordered_set<std::string> seen;
    std::string line;
    size_t lineNumber = 0;
    while (std::getline(input, line)) {
        ++lineNumber;
        // Excel形式のBOMとCRLFを除き、区切りがないデータ行は列不足として報告する。
        if (lineNumber == 1 && line.starts_with("\xEF\xBB\xBF")) line.erase(0, 3);
        if (line.ends_with('\r')) line.pop_back();
        if (lineNumber != 1 && Trim(line).empty()) continue;
        std::array<std::string, kFieldCount> fields;
        if (!SplitRow(line, fields)) return CsvError(lineNumber, "CSVには4列が必要です。");

        if (lineNumber == 1) {
            for (size_t i = 0; i < fieldNames.size(); ++i) {
                const auto found = std::find(fields.begin(), fields.end(), fieldNames[i]);
                if (found == fields.end()) {
                    return CsvError(lineNumber, "列 " + std::string(fieldNames[i]) + " がありません。");
                }
                fieldIndex[i] = static_cast<size_t>(found - fields.begin());
            }
            continue;
        }

        // 登録済みIDと有限の数値だけを受け入れ、編集画面の対象を追加・削除しない。
        CsvEnemy row{fields[fieldIndex[0]], lineNumber};
        if (!manager.FindEnemyStatus(row.type)) return CsvError(lineNumber, "未登録の敵タイプです。");
        if (!seen.insert(row.type).second) return CsvError(lineNumber, row.type + " が重複しています。");
        for (size_t i = 0; i < kColumns.size(); ++i) {
            const std::string_view field = fields[fieldIndex[i + 1]];
            float& value = row.values[i];
            const auto [end, error] = std::from_chars(field.data(), field.data() + field.size(), value);
            if (error != std::errc{} || end != field.data() + field.size() ||
                !std::isfinite(value)) {
                return CsvError(lineNumber, std::string(kColumns[i].label) + " に数値を入力してください。");
            }
            // 手入力と同じ範囲に絞り、極端な値が戦闘や移動の計算へ流れるのを防ぐ。
            if (value < kColumns[i].minimum || value > kColumns[i].maximum) {
                return CsvError(lineNumber, std::string(kColumns[i].label) + " が有効範囲外です。");
            }
        }
        rows.push_back(std::move(row));
    }

    // 途中でI/Oが失敗した場合も、読み込めた部分だけを適用候補にしない。
    if (input.bad() || !input.eof()) return "CSVを最後まで読み込めませんでした。";
    if (rows.empty()) return "CSVに敵の行がありません。";
    return {};
}

// 同じfloatへ復元できる最短表記を使い、OSの小数点設定に依存させない。
std::string FormatValue(float value) {
    std::array<char, 64> text{};
    const auto result = std::to_chars(text.data(), text.data() + text.size(), value);
    return std::string(text.data(), result.ptr);
}

// 敵タイプ順に書き出し、調整前後のファイルを比較しやすくする。
bool WriteCsv(const fs::path& path, const GameplayStatusManager& manager) {
    auto temporary = path;
    temporary += L".tmp." + std::to_wstring(GetCurrentProcessId());
    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
    out << "\xEF\xBB\xBF" "enemyType,maxHp,attackPower,speed\r\n";
    for (const auto& type : manager.GetEnemyTypes()) {
        const auto* status = manager.FindEnemyStatus(type);
        // 列挙元と同じ管理器から引く。未登録の行を書き出さない。
        if (!status) continue;
        out << type;
        for (const auto& column : kColumns) out << ',' << FormatValue(status->*(column.member));
        out << "\r\n";
    }

    // 元のCSVは書き出しとクローズが成功した時だけ置き換える。
    out.close();
    if (out && MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return true;
    }
    std::error_code error;
    fs::remove(temporary, error);
    return false;
}

// 現在値を記録し、値が一致する敵タイプを確認対象から除く。
std::vector<StatusChange> BuildChanges(const std::vector<CsvEnemy>& rows, const GameplayStatusManager& manager) {
    std::vector<StatusChange> changes;
    for (const auto& row : rows) {
        const auto* status = manager.FindEnemyStatus(row.type);
        // 型が無効になった場合は適用候補から外し、差分の比較で検出する。
        if (!status) continue;
        StatusChange change{row};
        for (size_t i = 0; i < kColumns.size(); ++i) change.before[i] = status->*(kColumns[i].member);
        if (change.before != row.values) changes.push_back(change);
    }
    return changes;
}

// 適用直前に照合した差分だけを書き戻す。モデル、技設定、現在HPはCSVに含めない。
int ApplyChanges(BaseScene* scene, GameplayStatusManager& manager, const std::vector<StatusChange>& changes) {
    int appliedObjects = 0;
    for (const auto& change : changes) {
        auto* status = manager.FindMutableEnemyStatus(change.row.type);
        // 新しい敵を登録する操作ではないため、対応する設定があるときだけ反映する。
        if (!status) continue;
        for (size_t i = 0; i < kColumns.size(); ++i) status->*(kColumns[i].member) = change.row.values[i];
        manager.MarkDirty(change.row.type);
        appliedObjects += characterStatusEditor::Apply(scene, change.row.type);
    }
    return appliedObjects;
}

// ゲームウィンドウを親とするファイル選択を開く。キャンセル時は空のパスを返す。
fs::path ChooseCsv(bool save, std::string& message) {
    std::array<wchar_t, 32768> filename{};
    // 保存時だけ名前を提案し、読み込み時はユーザーの選択を待つ。
    constexpr wchar_t defaultName[] = L"enemy_status.csv";
    if (save) std::copy(std::begin(defaultName), std::end(defaultName), filename.begin());
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    if (const auto* window = engine::DirectXCommon::GetInstance()->GetWinApp()) dialog.hwndOwner = window->GetHwnd();
    dialog.lpstrFilter = L"CSV (*.csv)\0*.csv\0";
    dialog.lpstrFile = filename.data();
    dialog.nMaxFile = static_cast<DWORD>(filename.size());
    dialog.lpstrDefExt = L"csv";
    // 出力先の上書きはOSの確認を通す。作業ディレクトリはゲームの素材解決に使うので維持する。
    dialog.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
        (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    // 読み込みダイアログの実装がカレントディレクトリを変更した場合も、終了時に戻す。
    std::error_code error;
    const auto originalDirectory = fs::current_path(error);
    if (error) {
        message = "ゲームの作業フォルダーを取得できませんでした。";
        return {};
    }
    const bool selected = save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog);
    const DWORD dialogError = selected ? 0 : CommDlgExtendedError();
    if (fs::current_path(error) != originalDirectory || error) {
        fs::current_path(originalDirectory, error);
        if (error) {
            message = "ゲームの作業フォルダーに戻れませんでした。";
            return {};
        }
    }

    // キャンセルは編集中の差分を保ち、OSエラーだけを表示する。
    if (!selected) {
        if (dialogError != 0) message = "CSVのファイル選択を開けませんでした。";
        return {};
    }
    fs::path path(filename.data());
    // 拡張子が違う既存アセットをCSVで上書きできないよう制限する。
    if (CompareStringOrdinal(path.extension().c_str(), -1, L".csv", -1, TRUE) != CSTR_EQUAL) {
        message = ".csv のファイルを指定してください。";
        return {};
    }
    return path;
}

// 差分は敵タイプごとに並べ、数値が変わる欄だけを表示する。
void DrawChanges(const std::vector<StatusChange>& changes) {
    if (!ImGui::BeginTable("EnemyStatusCsvDiff", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) return;
    ImGui::TableSetupColumn("敵タイプ");
    ImGui::TableSetupColumn("項目");
    ImGui::TableSetupColumn("現在値 → 取込値");
    ImGui::TableHeadersRow();
    for (const auto& change : changes) {
        for (size_t i = 0; i < kColumns.size(); ++i) {
            if (change.before[i] == change.row.values[i]) continue;
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted(change.row.type.c_str());
            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted(kColumns[i].label);
            ImGui::TableSetColumnIndex(2);
            ImGui::Text("%s → %s", FormatValue(change.before[i]).c_str(), FormatValue(change.row.values[i]).c_str());
        }
    }
    ImGui::EndTable();
}
} // namespace

bool characterStatusEditor::DrawEnemyStatusCsv(BaseScene* scene, GameplayStatusManager& manager) {
    // 読み込んだ行は適用か取り消しまで保持する。プレビュー表示だけではゲームの設定を触らない。
    static std::vector<CsvEnemy> rows;
    static std::vector<StatusChange> changes;
    static std::string message;
    static bool savePending = false;
    if (!ImGui::TreeNode("敵ステータスのCSV入出力")) return false;

    // ファイル選択を確定したときだけ、登録済みタイプの現在値を書き出す。
    if (ImGui::Button("CSV書き出し")) {
        const auto path = ChooseCsv(true, message);
        if (!path.empty()) message = WriteCsv(path, manager) ? "敵の基本ステータスを書き出しました。" : "CSVの保存に失敗しました。";
    }
    ImGui::SameLine();
    // 新しい入力を選んだ時点で前回の候補を破棄し、検証結果から確認表を作る。
    if (ImGui::Button("CSV読み込み")) {
        const auto path = ChooseCsv(false, message);
        if (!path.empty()) {
            rows.clear();
            changes.clear();
            message = ReadCsv(path, manager, rows);
            if (message.empty()) {
                changes = BuildChanges(rows, manager);
                message = changes.empty() ? "変更する項目はありません。" : "差分を確認してから適用してください。";
            } else {
                rows.clear();
            }
        }
    }

    bool applied = false;
    // 読み込んだ差分を確認してから、編集中に変わった値がないか再照合する。
    if (!changes.empty()) {
        DrawChanges(changes);
        if (ImGui::Button("適用して保存")) {
            auto current = BuildChanges(rows, manager);
            if (current != changes) {
                changes = std::move(current);
                message = changes.empty() ? "現在の設定と一致しています。" : "現在値が変わったため、差分を更新しました。";
            // 表示済みの内容と一致するときだけ、配置済みの敵と永続データを更新する。
            } else {
                const int objectCount = ApplyChanges(scene, manager, changes);
                savePending = !manager.SaveIfDirty();
                message = std::to_string(changes.size()) + " 種類を適用（配置済み " + std::to_string(objectCount) + " 体）。";
                if (!savePending) message += "保存しました。";
                rows.clear();
                changes.clear();
                applied = true;
            }
        }
        ImGui::SameLine();
        // 確定前のCSVだけを破棄し、次回の取り込みに持ち越さない。
        if (ImGui::Button("取り消し")) {
            rows.clear();
            changes.clear();
            message = "取り込みを取り消しました。";
        }
    }

    // 保存に失敗した敵だけが管理器に残る。既存の自動保存やここからの再試行で完了できる。
    if (savePending) {
        if (!manager.IsDirty() || (ImGui::Button("保存を再試行") && manager.SaveIfDirty())) {
            savePending = false;
            message = "保存しました。";
        } else {
            ImGui::TextWrapped("未保存の変更があります。対象の設定ファイルを確認してください。");
        }
    }
    ImGui::TextWrapped("%s", message.c_str());
    ImGui::TreePop();
    return applied;
}
#endif // USE_IMGUI
