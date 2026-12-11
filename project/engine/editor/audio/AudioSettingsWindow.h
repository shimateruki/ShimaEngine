#pragma once

#include "IEditable.h"
#include "AudioPlayer.h"

#include <string>

namespace engine { class DebugEditor; }

namespace engine {

// 担当：SE・BGM音量と音声イベント設定を編集する。
// 関連：AudioPlayer（音量）、AudioEventSystem（SE定義）
// 主な入口：Initialize / DrawImGui
class AudioSettingsWindow : public IEditable {
public:
    /// エディタから開くための参照を保持し、音声設定表示の初期状態を整える。
    void Initialize(DebugEditor* editor);

    /// 音声一覧、検索、音量調整、設定保存などのUIを描画する。
    void DrawImGui() override;

    std::string GetName() override { return "音声設定 (Audio Settings)"; }

private:
    /// 入力中の検索文字列に一致する音声項目だけを表示するための判定。
    bool MatchesSearch(const std::string& text) const;

    // 音源ファイルとイベント設定を分けて扱い、イベント側の調整値を編集します。
    void DrawAudioEventEditor();

    DebugEditor* editor_ = nullptr;
    char searchBuffer_[128] = "";
    char newAudioId_[128] = "";
    char newAudioName_[128] = "";
    char newAudioPath_[260] = "";
    bool newAudioBgm_ = false;
    std::string statusText_ = "音声を登録するとSE/BGMの音量を調整できます。";
    char audioEventFileName_[128] = "new_audio_event.json";
    char audioEventClipPath_[260] = "";
    AudioEventDefinition audioEventDefinition_{};
};

} // namespace engine
