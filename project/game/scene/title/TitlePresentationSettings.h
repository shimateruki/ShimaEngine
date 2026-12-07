#pragma once
#include "engine/utility/math/Math.h"
#include <vector>

// タイトル専用の演出設定。Load が JSON を読み、TitleScene は毎フレーム数値だけを参照する。
struct TitlePresentationSettings {
    // 接続案内を出してから消すまでの各境界を秒で持つ。
    struct Notice {
        float fadeInSeconds = 0.3f;
        float holdEndSeconds = 1.8f;
        float textOutEndSeconds = 2.1f;
        float endSeconds = 2.4f;
    } notice;

    // タイトル文字の段階表示とバウンド。遅延は文字ごとのミリ秒、移動量はピクセル。
    struct Logo {
        float glyphSeconds = 0.45f;
        float menuFadeSeconds = 0.35f;
        float glyphIntervalMs = 55.0f;
        float menuPauseSeconds = 0.2f;
        float bounceDamping = 0.35f;
        float initialScaleX = 0.68f;
        float initialScaleY = 0.55f;
        float bounceScaleX = 0.1f;
        float bounceScaleY = 0.22f;
        float entryPixels = 22.0f;
        float bouncePixels = 10.0f;
        float fadeSeconds = 0.18f;
    } logo;

    // セーブ選択画面の登場、選択の追従、起動時の拡縮と移動。
    struct Save {
        float launchSeconds = 0.7f;
        float launchFocusSeconds = 0.32f;
        float launchBounceSeconds = 0.48f;
        float titleFadeSeconds = 0.25f;
        float panelDelaySeconds = 0.12f;
        float panelFadeSeconds = 0.28f;
        float hintDelaySeconds = 0.22f;
        float hintFadeSeconds = 0.25f;
        float pulseRate = 5.0f;
        float panelTravelPixels = 24.0f;
        float titleTravelPixels = 18.0f;
        float launchLabelDelaySeconds = 0.08f;
        float launchLabelFadeSeconds = 0.24f;
        float rowDelaySeconds = 0.065f;
        float rowFadeSeconds = 0.26f;
        float selectionFollowRate = 12.0f;
        float unselectedDimming = 0.58f;
        float launchLiftPixels = 9.0f;
        float rowTravelPixels = 25.0f;
        float selectedWidthPixels = 24.0f;
        float launchWidthPixels = 18.0f;
        float launchHeightPixels = 8.0f;
        float glowWidthGainPixels = 24.0f;
        float glowHeightGainPixels = 12.0f;
    } save;

    // 背景のスライムが待機・巡回する区間と、弾みながら移動する際の補正。
    struct Hero {
        float cycleSeconds = 22.0f;
        float patrolStartSeconds = 4.8f;
        float patrolEndSeconds = 17.6f;
        float idleCycleSeconds = 2.85f;
        float idleJumpSeconds = 1.08f;
        float idleHeight = 0.48f;
        float idleStretch = 0.045f;
        float idleSquashStart = 0.78f;
        float idleSquashWindow = 0.22f;
        float idleSquash = 0.16f;
        float idleYawRate = 0.85f;
        float idleYawRadians = 0.15f;
        float idleRollRate = 2.9f;
        float idleRollRadians = 0.035f;
        float patrolHeight = 0.58f;
        float patrolStretch = 0.055f;
        float patrolSquashPower = 6.0f;
        float patrolSquash = 0.14f;
        float patrolRollRadians = 0.072f;
        float settleSeconds = 1.05f;
        float settleDamping = 0.32f;
        float settleHeight = 0.38f;
        float settleSquashStartSeconds = 0.76f;
        float settleSquashWindowSeconds = 0.34f;
        float settleYawRate = 0.72f;
        float settleYawRadians = 0.12f;
        float settleRollRate = 2.3f;
        float settleRollRadians = 0.026f;
        float horizontalStretchLoss = 0.3f;
        float verticalSquashLoss = 0.82f;
        float settleStretch = 0.035f;
        float settleSquash = 0.15f;
    } hero;

    // タイトルメニューの選択状態と操作案内の表示を調整する。
    struct Menu {
        float pulseRate = 6.0f;
        float selectedScaleGain = 0.018f;
        float cursorRate = 7.5f;
        float cursorTravelPixels = 5.0f;
        float cursorScaleGain = 0.06f;
        float cursorVerticalGain = 0.05f;
        float arrowRate = 8.0f;
        float arrowTravelPixels = 3.0f;
        float promptRate = 1.45f;
        float promptMinAlpha = 0.38f;
        float promptAlphaGain = 0.55f;
        float arrowScaleGain = 0.06f;
    } menu;

    std::vector<engine::Vector3> patrolOffsets = {
    engine::Vector3::kZero, engine::Vector3{-4.8f, 0.0f, -1.2f}, engine::Vector3{-5.6f, 0.0f, 4.1f}, engine::Vector3{-1.4f, 0.0f, 6.4f},
    engine::Vector3{4.6f, 0.0f, 4.6f}, engine::Vector3{5.2f, 0.0f, -1.8f},  engine::Vector3::kZero};

    // 最後の文字の表示が揃ってからメニュー入力を解放する時刻（秒）。
    float MenuStartSeconds(size_t glyphCount) const;
    static TitlePresentationSettings Load();
};
