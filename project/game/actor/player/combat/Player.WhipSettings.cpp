#define NOMINMAX
#include "Player.h"
#include "json.hpp"

#include <Windows.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

#ifdef USE_IMGUI
#include "imgui.h"
#endif

namespace {
constexpr const char* kSettingsPath = "Resources/json/player/whip.json";

// 一つの保存キーと設定項目、その項目を使える範囲。読み込み・保存・入力補正から参照する。
struct WhipField {
    const char* key;
    float PlayerWhipSettings::* value;
    float minimum;
    float maximum;
    float fallback; // ファイルに非有限値がある場合だけ使う。旧ファイルのキー省略には構造体の既定値を使う。
};

constexpr WhipField kWhipFields[] = {
    {"maxDistance", &PlayerWhipSettings::maxDistance, 1.0f, 200.0f, 8.0f},
    {"shootSpeed", &PlayerWhipSettings::shootSpeed, 30.0f, 1000.0f, 450.0f},
    {"returnSpeed", &PlayerWhipSettings::returnSpeed, 30.0f, 1500.0f, 650.0f},
    {"hitRadius", &PlayerWhipSettings::hitRadius, 0.1f, 3.0f, 0.65f},
    {"windupDuration", &PlayerWhipSettings::windupDuration, 0.02f, 0.4f, 0.08f},
    {"sweepDuration", &PlayerWhipSettings::sweepDuration, 0.06f, 0.8f, 0.18f},
    {"recoverDuration", &PlayerWhipSettings::recoverDuration, 0.04f, 0.6f, 0.14f},
    {"sweepAngleDegrees", &PlayerWhipSettings::sweepAngleDegrees, 30.0f, 170.0f, 140.0f},
    {"bendDegrees", &PlayerWhipSettings::bendDegrees, 0.0f, 45.0f, 28.0f},
    {"bodyTwistDegrees", &PlayerWhipSettings::bodyTwistDegrees, 0.0f, 65.0f, 32.0f},
    {"bodySquash", &PlayerWhipSettings::bodySquash, 0.0f, 0.35f, 0.18f},
    {"tipDelay", &PlayerWhipSettings::tipDelay, 0.0f, 0.12f, 0.045f},
    {"bindBlendDuration", &PlayerWhipSettings::bindBlendDuration, 0.04f, 0.4f, 0.16f},
    {"pullBendRatio", &PlayerWhipSettings::pullBendRatio, 0.0f, 0.3f, 0.10f},
    {"thickness", &PlayerWhipSettings::thickness, 0.1f, 1.5f, 0.65f},
    {"groundSkimTolerance", &PlayerWhipSettings::groundSkimTolerance, 0.0f, 1.0f, 0.30f},
    {"bodyShear", &PlayerWhipSettings::bodyShear, 0.0f, 1.0f, 0.55f},
    {"bodyStretch", &PlayerWhipSettings::bodyStretch, 0.0f, 0.6f, 0.28f},
    {"captureBrace", &PlayerWhipSettings::captureBrace, 0.0f, 0.8f, 0.40f},
    {"bodyRebound", &PlayerWhipSettings::bodyRebound, 0.0f, 0.3f, 0.12f},
    {"surfaceRootAngle", &PlayerWhipSettings::surfaceRootAngle, 35.0f, 65.0f, 55.0f},
    {"surfaceLift", &PlayerWhipSettings::surfaceLift, 0.8f, 1.8f, 1.25f},
    {"tipRoundness", &PlayerWhipSettings::tipRoundness, 0.0f, 0.4f, 0.22f},
    {"contactSquash", &PlayerWhipSettings::contactSquash, 0.0f, 0.8f, 0.55f},
    {"contactDuration", &PlayerWhipSettings::contactDuration, 0.06f, 0.35f, 0.16f},
    {"returnBulge", &PlayerWhipSettings::returnBulge, 0.0f, 0.8f, 0.30f},
    {"returnReceive", &PlayerWhipSettings::returnReceive, 0.0f, 0.4f, 0.22f},
    {"returnSettleDuration", &PlayerWhipSettings::returnSettleDuration, 0.08f, 0.4f, 0.20f},
    {"launchMound", &PlayerWhipSettings::launchMound, 0.0f, 0.35f, 0.18f},
    {"launchDraw", &PlayerWhipSettings::launchDraw, 0.0f, 0.2f, 0.10f},
    {"launchFlow", &PlayerWhipSettings::launchFlow, 0.0f, 0.5f, 0.24f},
};

} // namespace

void PlayerWhipSettings::Sanitize() {
    // 秒・角度・倍率を項目別の範囲へ収め、動作時間の分母に0秒を渡さないようにする。
    for (const auto& field : kWhipFields) {
        float& value = this->*field.value;
        value = std::isfinite(value) ? std::clamp(value, field.minimum, field.maximum) : field.fallback;
    }
}

void Player::LoadWhipSettings() {
    // 読み込みだけで保存は行わず、ファイルがない場合は既定値で遊べます。
    whipSettings_ = {};
    try {
        std::ifstream stream(kSettingsPath);
        // 設定を開けなければ、初期化済みの既定値で動かす。
        if (!stream) return;
        // 保存されたキーを既定値へ重ねます。旧ファイルに含まれないキーは既定値のままです。
        const auto json = nlohmann::json::parse(stream);
        for (const auto& field : kWhipFields) {
            float& value = whipSettings_.*field.value;
            value = json.value(field.key, value);
        }

    // 設定に不正なJSONや型があった場合は、途中まで読み込んだ値も既定値へ戻す。
    } catch (const nlohmann::json::exception&) {
        whipSettings_ = {};
    }
    whipSettings_.Sanitize();
}

bool Player::SaveWhipSettings() const {
    // 書き終えた一時ファイルを置き換え、保存失敗で前回の設定を空にしません。
    std::error_code error;
    const std::filesystem::path destination(kSettingsPath);
    std::filesystem::create_directories(destination.parent_path(), error);
    // 親ディレクトリを準備できなければ、保存を開始しない。
    if (error) return false;
    // 書き込み途中に正式な設定を参照できるよう、同じフォルダーにプロセスID付きの一時ファイルを用意します。
    const std::filesystem::path temporary = destination.wstring() + L".tmp." + std::to_wstring(GetCurrentProcessId());
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        // 一時ファイルを開けない場合は、元の設定を保持して終了する。
        if (!stream) return false;
        nlohmann::json json = nlohmann::json::object();
        for (const auto& field : kWhipFields) {
            json[field.key] = whipSettings_.*field.value;
        }
        stream << json.dump(2);
        stream.flush();
        // 一時ファイルを最後まで書けなければ、そのファイルを消し置換しない。
        if (!stream) {
            stream.close();
            std::filesystem::remove(temporary, error);
            return false;
        }
    }
    // 一時ファイルから設定を置換できた場合だけ、保存成功を返す。
    if (MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    // ファイルの置換が失敗した場合は、残った一時出力を削除して失敗を返します。
    std::filesystem::remove(temporary, error);
    return false;
}

void Player::DrawWhipEditor() {
#ifdef USE_IMGUI
    // ウィップ欄が閉じている場合は、調整用ウィジェットを描画しない。
    if (!ImGui::CollapsingHeader("スライムウィップ（通常形態）")) return;
    // 同じ項目名でも、選んでいるプレイヤーごとに編集ウィジェットのIDを分ける。
    ImGui::PushID(this);
    ImGui::DragFloat("射程", &whipSettings_.maxDistance, 0.5f, 1.0f, 200.0f);
    ImGui::TextUnformatted("右から左へ薙ぎ払い、最初に触れた対象を捕獲します。");
    ImGui::DragFloat("鞭の判定半径（太さ以上）", &whipSettings_.hitRadius, 0.02f, 0.1f, 3.0f);
    // 動作の時間と角度に続けて、先端や本体の見た目を調整する。
    ImGui::DragFloat("振りかぶり時間（秒）", &whipSettings_.windupDuration, 0.01f, 0.02f, 0.4f);
    ImGui::DragFloat("薙ぎ払い時間（秒）", &whipSettings_.sweepDuration, 0.01f, 0.06f, 0.8f);
    ImGui::DragFloat("復帰時間（秒）", &whipSettings_.recoverDuration, 0.01f, 0.04f, 0.6f);
    ImGui::DragFloat("薙ぎ払い角度", &whipSettings_.sweepAngleDegrees, 0.5f, 30.0f, 170.0f);
    ImGui::DragFloat("しなり角度", &whipSettings_.bendDegrees, 0.5f, 0.0f, 45.0f);
    ImGui::DragFloat("体のひねり角度", &whipSettings_.bodyTwistDegrees, 0.5f, 0.0f, 65.0f);
    ImGui::DragFloat("体の潰れ量", &whipSettings_.bodySquash, 0.01f, 0.0f, 0.35f);
    ImGui::DragFloat("鞭の根元の太さ", &whipSettings_.thickness, 0.01f, 0.1f, 1.5f);
    ImGui::DragFloat("先端の遅れ（秒）", &whipSettings_.tipDelay, 0.005f, 0.0f, 0.12f);
    // ここからは接触や引き寄せの曲線、本体の受け止め方を調整する。
    ImGui::DragFloat("命中後のなじみ時間（秒）", &whipSettings_.bindBlendDuration, 0.01f, 0.04f, 0.4f);
    ImGui::DragFloat("引き寄せ中のしなり比率", &whipSettings_.pullBendRatio, 0.01f, 0.0f, 0.3f);
    ImGui::DragFloat("上半身のしなり", &whipSettings_.bodyShear, 0.01f, 0.0f, 1.0f);
    ImGui::DragFloat("薙ぎ払いの横伸び", &whipSettings_.bodyStretch, 0.01f, 0.0f, 0.6f);
    ImGui::DragFloat("捕獲時の踏ん張り", &whipSettings_.captureBrace, 0.01f, 0.0f, 0.8f);
    ImGui::DragFloat("本体の戻り反動", &whipSettings_.bodyRebound, 0.01f, 0.0f, 0.3f);
    ImGui::DragFloat("体表から伸びる範囲", &whipSettings_.surfaceRootAngle, 0.5f, 35.0f, 65.0f);
    ImGui::DragFloat("先端の丸み", &whipSettings_.tipRoundness, 0.01f, 0.0f, 0.4f);
    ImGui::DragFloat("接触時の潰れ量", &whipSettings_.contactSquash, 0.01f, 0.0f, 0.8f);
    ImGui::DragFloat("先端の密着時間（秒）", &whipSettings_.contactDuration, 0.01f, 0.06f, 0.35f);
    ImGui::DragFloat("戻りの膨らみ", &whipSettings_.returnBulge, 0.01f, 0.0f, 0.8f);
    ImGui::DragFloat("本体の受け止め量", &whipSettings_.returnReceive, 0.01f, 0.0f, 0.4f);
    ImGui::DragFloat("戻りの余韻時間（秒）", &whipSettings_.returnSettleDuration, 0.01f, 0.08f, 0.4f);
    ImGui::DragFloat("振り始めの盛り上がり", &whipSettings_.launchMound, 0.01f, 0.0f, 0.35f);
    ImGui::DragFloat("本体の引き締め", &whipSettings_.launchDraw, 0.01f, 0.0f, 0.2f);
    ImGui::DragFloat("送り出す厚み", &whipSettings_.launchFlow, 0.01f, 0.0f, 0.5f);
    ImGui::DragFloat("付け根の上寄せ", &whipSettings_.surfaceLift, 0.01f, 0.8f, 1.8f);
    ImGui::DragFloat("床をかすめる許容量", &whipSettings_.groundSkimTolerance, 0.01f, 0.0f, 1.0f);
    ImGui::TextWrapped("0で床接触も停止。床上面の浅い接触だけを許容し、実効値は判定半径の75%%以内です。");
    // UI操作で入力された値を、次の鞭の動作に使う前に補正する。
    whipSettings_.Sanitize();
    ImGui::TextWrapped("次の一振りから反映。保存すると次回生成するPlayerにも適用します。");
    // 保存ボタンを押した場合だけ設定を書き、結果に応じたポップアップを予約する。
    if (ImGui::Button("鞭設定を保存")) {
        ImGui::OpenPopup(SaveWhipSettings() ? "保存完了" : "保存失敗");
    }
    ImGui::SameLine();
    // 再読込ボタンを押した場合だけ、保存済み設定を取り込む。
    if (ImGui::Button("鞭設定を再読込")) LoadWhipSettings();
    for (const char* popup : {"保存完了", "保存失敗"}) {
        // 今開いている結果ポップアップだけを表示する。
        if (ImGui::BeginPopup(popup)) { ImGui::TextUnformatted(popup); ImGui::EndPopup(); }
    }
    ImGui::TextUnformatted("保存先: Resources/json/player/whip.json");
    ImGui::PopID();
#endif
}
