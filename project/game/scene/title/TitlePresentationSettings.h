#pragma once
#include <cstddef>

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

    // 中央のスライムが上に跳ね、同じ場所へ着地する周期。
    struct Hero {
        float jumpPeriodSeconds = 2.25f; // 次に跳び始めるまでの秒数。
        float airTimeSeconds = 0.85f; // 離陸してから接地するまでの秒数。
        float jumpHeight = 1.35f; // 床面から頂点までのワールド単位。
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

    // 最後の文字の表示が揃ってからメニュー入力を解放する時刻（秒）。
    float MenuStartSeconds(size_t glyphCount) const;
    static TitlePresentationSettings Load();
};
