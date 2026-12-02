#include "TitlePresentationSettings.h"
#include "DebugConsole.h"
#include "externals/nlohmann/json.hpp"
#include <cmath>
#include <fstream>

namespace {
using Json = nlohmann::json;

// キーを省略した設定は初期値を引き継ぐ。負値、巨大値、ゼロ除算につながる入力は採用しない。
void ReadNumber(const Json& section, const char* key, float& value, bool positive = false) {
    const auto it = section.find(key);
    // 省略したキーや数値以外の値では、現在の既定値を使う。
    if (it == section.end() || !it->is_number()) {
        return;
    }
    const double number = it->get<double>();
    // 秒数と倍率を有限の範囲に収め、除数として使う設定には正の値を要求する。
    if (std::isfinite(number) && number >= (positive ? 0.000001 : 0.0) && number <= 100000.0) {
        value = static_cast<float>(number);
    }
}
} // namespace

TitlePresentationSettings TitlePresentationSettings::Load() {
    TitlePresentationSettings settings;
    std::ifstream stream("Resources/json/title/presentation.json");
    const auto document = Json::parse(stream, nullptr, false);
    // 欠落・破損時にもタイトルを開けるよう、従来の演出値をまとめて返す。
    if (!document.is_object()) {
        DebugConsole::GetInstance()->AddLog("[Title] Invalid or missing presentation.json");
        return settings;
    }
    // 案内表示のフェードを読み込む。未指定の区画は初期値を使う。
    if (const auto section = document.find("notice"); section != document.end() && section->is_object()) {
        ReadNumber(*section, "fadeInSeconds", settings.notice.fadeInSeconds, true);
        ReadNumber(*section, "holdEndSeconds", settings.notice.holdEndSeconds);
        ReadNumber(*section, "textOutEndSeconds", settings.notice.textOutEndSeconds);
        ReadNumber(*section, "endSeconds", settings.notice.endSeconds);
    }
    // ロゴ各文字の登場を読み込む。未指定の区画は初期値を使う。
    if (const auto section = document.find("logo"); section != document.end() && section->is_object()) {
        ReadNumber(*section, "glyphSeconds", settings.logo.glyphSeconds, true);
        ReadNumber(*section, "menuFadeSeconds", settings.logo.menuFadeSeconds, true);
        ReadNumber(*section, "glyphIntervalMs", settings.logo.glyphIntervalMs);
        ReadNumber(*section, "menuPauseSeconds", settings.logo.menuPauseSeconds);
        ReadNumber(*section, "bounceDamping", settings.logo.bounceDamping);
        ReadNumber(*section, "initialScaleX", settings.logo.initialScaleX);
        ReadNumber(*section, "initialScaleY", settings.logo.initialScaleY);
        ReadNumber(*section, "bounceScaleX", settings.logo.bounceScaleX);
        ReadNumber(*section, "bounceScaleY", settings.logo.bounceScaleY);
        ReadNumber(*section, "entryPixels", settings.logo.entryPixels);
        ReadNumber(*section, "bouncePixels", settings.logo.bouncePixels);
        ReadNumber(*section, "fadeSeconds", settings.logo.fadeSeconds, true);
    }
    // セーブ選択の入場と決定を読み込む。未指定の区画は初期値を使う。
    if (const auto section = document.find("save"); section != document.end() && section->is_object()) {
        ReadNumber(*section, "launchSeconds", settings.save.launchSeconds);
        ReadNumber(*section, "launchFocusSeconds", settings.save.launchFocusSeconds, true);
        ReadNumber(*section, "launchBounceSeconds", settings.save.launchBounceSeconds, true);
        ReadNumber(*section, "titleFadeSeconds", settings.save.titleFadeSeconds, true);
        ReadNumber(*section, "panelDelaySeconds", settings.save.panelDelaySeconds);
        ReadNumber(*section, "panelFadeSeconds", settings.save.panelFadeSeconds, true);
        ReadNumber(*section, "hintDelaySeconds", settings.save.hintDelaySeconds);
        ReadNumber(*section, "hintFadeSeconds", settings.save.hintFadeSeconds, true);
        ReadNumber(*section, "pulseRate", settings.save.pulseRate);
        ReadNumber(*section, "panelTravelPixels", settings.save.panelTravelPixels);
        ReadNumber(*section, "titleTravelPixels", settings.save.titleTravelPixels);
        ReadNumber(*section, "launchLabelDelaySeconds", settings.save.launchLabelDelaySeconds);
        ReadNumber(*section, "launchLabelFadeSeconds", settings.save.launchLabelFadeSeconds, true);
        ReadNumber(*section, "rowDelaySeconds", settings.save.rowDelaySeconds);
        ReadNumber(*section, "rowFadeSeconds", settings.save.rowFadeSeconds, true);
        ReadNumber(*section, "selectionFollowRate", settings.save.selectionFollowRate);
        ReadNumber(*section, "unselectedDimming", settings.save.unselectedDimming);
        ReadNumber(*section, "launchLiftPixels", settings.save.launchLiftPixels);
        ReadNumber(*section, "rowTravelPixels", settings.save.rowTravelPixels);
        ReadNumber(*section, "selectedWidthPixels", settings.save.selectedWidthPixels);
        ReadNumber(*section, "launchWidthPixels", settings.save.launchWidthPixels);
        ReadNumber(*section, "launchHeightPixels", settings.save.launchHeightPixels);
        ReadNumber(*section, "glowWidthGainPixels", settings.save.glowWidthGainPixels);
        ReadNumber(*section, "glowHeightGainPixels", settings.save.glowHeightGainPixels);
    }
    // 主人公の移動と着地姿勢を読み込む。未指定の区画は初期値を使う。
    if (const auto section = document.find("hero"); section != document.end() && section->is_object()) {
        ReadNumber(*section, "cycleSeconds", settings.hero.cycleSeconds, true);
        ReadNumber(*section, "patrolStartSeconds", settings.hero.patrolStartSeconds);
        ReadNumber(*section, "patrolEndSeconds", settings.hero.patrolEndSeconds);
        ReadNumber(*section, "idleCycleSeconds", settings.hero.idleCycleSeconds, true);
        ReadNumber(*section, "idleJumpSeconds", settings.hero.idleJumpSeconds, true);
        ReadNumber(*section, "idleHeight", settings.hero.idleHeight);
        ReadNumber(*section, "idleStretch", settings.hero.idleStretch);
        ReadNumber(*section, "idleSquashStart", settings.hero.idleSquashStart);
        ReadNumber(*section, "idleSquashWindow", settings.hero.idleSquashWindow, true);
        ReadNumber(*section, "idleSquash", settings.hero.idleSquash);
        ReadNumber(*section, "idleYawRate", settings.hero.idleYawRate);
        ReadNumber(*section, "idleYawRadians", settings.hero.idleYawRadians);
        ReadNumber(*section, "idleRollRate", settings.hero.idleRollRate);
        ReadNumber(*section, "idleRollRadians", settings.hero.idleRollRadians);
        ReadNumber(*section, "patrolHeight", settings.hero.patrolHeight);
        ReadNumber(*section, "patrolStretch", settings.hero.patrolStretch);
        ReadNumber(*section, "patrolSquashPower", settings.hero.patrolSquashPower, true);
        ReadNumber(*section, "patrolSquash", settings.hero.patrolSquash);
        ReadNumber(*section, "patrolRollRadians", settings.hero.patrolRollRadians);
        ReadNumber(*section, "settleSeconds", settings.hero.settleSeconds, true);
        ReadNumber(*section, "settleDamping", settings.hero.settleDamping);
        ReadNumber(*section, "settleHeight", settings.hero.settleHeight);
        ReadNumber(*section, "settleSquashStartSeconds", settings.hero.settleSquashStartSeconds);
        ReadNumber(*section, "settleSquashWindowSeconds", settings.hero.settleSquashWindowSeconds, true);
        ReadNumber(*section, "settleYawRate", settings.hero.settleYawRate);
        ReadNumber(*section, "settleYawRadians", settings.hero.settleYawRadians);
        ReadNumber(*section, "settleRollRate", settings.hero.settleRollRate);
        ReadNumber(*section, "settleRollRadians", settings.hero.settleRollRadians);
        ReadNumber(*section, "horizontalStretchLoss", settings.hero.horizontalStretchLoss);
        ReadNumber(*section, "verticalSquashLoss", settings.hero.verticalSquashLoss);
        ReadNumber(*section, "settleStretch", settings.hero.settleStretch);
        ReadNumber(*section, "settleSquash", settings.hero.settleSquash);
    }
    // メニューの選択表示を読み込む。未指定の区画は初期値を使う。
    if (const auto section = document.find("menu"); section != document.end() && section->is_object()) {
        ReadNumber(*section, "pulseRate", settings.menu.pulseRate);
        ReadNumber(*section, "selectedScaleGain", settings.menu.selectedScaleGain);
        ReadNumber(*section, "cursorRate", settings.menu.cursorRate);
        ReadNumber(*section, "cursorTravelPixels", settings.menu.cursorTravelPixels);
        ReadNumber(*section, "cursorScaleGain", settings.menu.cursorScaleGain);
        ReadNumber(*section, "cursorVerticalGain", settings.menu.cursorVerticalGain);
        ReadNumber(*section, "arrowRate", settings.menu.arrowRate);
        ReadNumber(*section, "arrowTravelPixels", settings.menu.arrowTravelPixels);
        ReadNumber(*section, "promptRate", settings.menu.promptRate);
        ReadNumber(*section, "promptMinAlpha", settings.menu.promptMinAlpha);
        ReadNumber(*section, "promptAlphaGain", settings.menu.promptAlphaGain);
        ReadNumber(*section, "arrowScaleGain", settings.menu.arrowScaleGain);
    }

    // フェードの終点が逆転すると途中の区間長が負かゼロになるため、案内の時刻を一組で戻す。
    const auto& n = settings.notice;
    if (!(n.fadeInSeconds <= n.holdEndSeconds && n.holdEndSeconds < n.textOutEndSeconds && n.textOutEndSeconds < n.endSeconds)) {
        settings.notice = {};
    }
    auto& hero = settings.hero;
    // 待機ジャンプが周期をまたぐ設定では、周期境界で姿勢が跳ぶため関連する秒数を戻す。
    if (hero.idleJumpSeconds > hero.idleCycleSeconds) {
        const Hero defaults;
        hero.idleJumpSeconds = defaults.idleJumpSeconds;
        hero.idleCycleSeconds = defaults.idleCycleSeconds;
    }
    // 一周期に巡回を収められない場合は、三つの時刻だけを既定の組に戻す。
    if (!(hero.patrolStartSeconds < hero.patrolEndSeconds && hero.patrolEndSeconds < hero.cycleSeconds)) {
        const Hero defaults;
        hero.patrolStartSeconds = defaults.patrolStartSeconds;
        hero.patrolEndSeconds = defaults.patrolEndSeconds;
        hero.cycleSeconds = defaults.cycleSeconds;
    }

    // 経路は基準位置からの XZ オフセット。全点が有効なときだけ一括して切り替える。
    const auto path = document.find("patrolOffsetsXZ");
    if (path != document.end() && path->is_array() && path->size() >= 2 && path->size() <= 1024) {
        std::vector<engine::Vector3> offsets;
        for (const auto& point : *path) {
            // 欠けた経路の前半だけを再生すると終点が変わるため、既定経路を保持する。
            if (!point.is_array() || point.size() != 2 || !point[0].is_number() || !point[1].is_number()) {
                return settings;
            }
            const auto x = point[0].get<double>();
            const auto z = point[1].get<double>();
            // 極端な座標は行列や補間の計算範囲を外れるため、経路を差し替えない。
            if (!(std::abs(x) <= 100000.0 && std::abs(z) <= 100000.0)) {
                return settings;
            }
            offsets.push_back({static_cast<float>(x), 0.0f, static_cast<float>(z)});
        }
        // 待機・復帰は配置位置から始まるため、巡回の両端を原点につないでおく。
        const auto& first = offsets.front();
        const auto& last = offsets.back();
        if (first.x == 0.0f && first.z == 0.0f && last.x == 0.0f && last.z == 0.0f) {
            settings.patrolOffsets = std::move(offsets);
        }
    }
    return settings;
}

float TitlePresentationSettings::MenuStartSeconds(size_t glyphCount) const {
    const auto intervals = glyphCount > 0 ? glyphCount - 1 : 0;
    return static_cast<float>(intervals) * logo.glyphIntervalMs / 1000.0f + logo.glyphSeconds + logo.menuPauseSeconds;
}
