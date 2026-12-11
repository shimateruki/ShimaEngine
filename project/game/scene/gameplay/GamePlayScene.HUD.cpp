#define NOMINMAX
#include <cstdint>
#include "game/scene/gameplay/GamePlayScene.h"
#include "Easing.h"
#include <numbers>
#include "game/ui/SaveIndicatorOverlay.h"
#include "game/ui/ControlsGuideOverlay.h"
#include "game/ui/PauseMenuOverlay.h"
#include "game/ui/SettingsMenuOverlay.h"
#include "Player.h"

#include "CameraManager.h"
#include "game/actor/enemy/boss/false_king/EnemyFalseKingSlime.h"
#include "game/actor/enemy/boss/magma/EnemyMagmaSlime.h"
#include "game/actor/enemy/boss/prism/EnemyPrismSlime.h"
#include "game/system/progress/GameDataManager.h"
#include "game/system/scene/LevelLoader.h"
#include "Log.h"
#include "Sprite.h"
#include "engine/graphics/2d/SpriteLayoutScaler.h"
#include "game/system/progress/StageManager.h"
#include "TextureManager.h"
#include "WinApp.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace {
constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kLifeGainPulseDuration = 0.62f;
constexpr float kCoinPulseDuration = 0.24f;


engine::Vector2 Lerp(const engine::Vector2& a, const engine::Vector2& b, float t) {
    // HUDの二点間移動に共通の補間率を使う。
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}

engine::Vector2 QuadraticBezier(const engine::Vector2& start, const engine::Vector2& control, const engine::Vector2& end, float t) {
    // 取得した星を画面上で弧を描かせ、HUDの枠へ導く。
    return Lerp(Lerp(start, control, t), Lerp(control, end, t), t);
}

void SetFullTextureRect(engine::Sprite* sprite, uint32_t textureHandle) {
    // 有効なSpriteと画像ハンドルが揃ったときに画像全体へ差し替え、旧画像のUV領域を残さない。
    if (!sprite || textureHandle == 0) {
        return;
    }

    sprite->SetTextureHandle(textureHandle);
    const DirectX::TexMetadata& metadata = engine::TextureManager::GetInstance()->GetMetadata(textureHandle);
    sprite->SetTextureRect({0.0f, 0.0f}, {static_cast<float>(metadata.width), static_cast<float>(metadata.height)});
}


} // namespace

// HUD はシーンの現在状態を読み取って更新します。収集演出とボス表示はゲーム進行の判定を書き換えません。

void GamePlayScene::UpdateUi(float deltaTime) {
    // ゲーム進行に合わせて通常HUDとボスHUDの表示を更新する。
    UpdateGameplayHUD(deltaTime);
    UpdateLifeLostPresentation(deltaTime);
    UpdateDashSpeedLines(deltaTime);

    // セーブ通知を初期化済みなら、通常HUDとは別に表示時間を進める。
    if (saveIndicatorOverlay_) {
        saveIndicatorOverlay_->Update(deltaTime);
    }
}

// 加速と水平速度から表示量を求め、HUDの奥に描く二枚の位置と色を更新する。
void GamePlayScene::UpdateDashSpeedLines(float deltaTime) {
    // 時間が進まないフレームや非有限値では、位相や透明度を更新しない。
    if (deltaTime <= 0.0f || !std::isfinite(deltaTime))
        return;

    // 通常操作に集中する表示なので、ポーズ・死亡・シネマティックに入った時点で強制的に消す。
    const bool hidden = !player_ || player_->IsDead() || lifeLostState_.IsActive() || lifeLostState_.HoldsBlack() ||
                        isGoal_ || stageEntryPresentationActive_ || arenaBossIntroActive_ || arenaBossRewardActive_ ||
                        sealBarrageMovie_.active || crownFinale_.active || crownDefeat_.active || pausePageSliding_ ||
                        (controlsGuideOverlay_ && controlsGuideOverlay_->IsActive()) ||
                        (pauseMenuOverlay_ && pauseMenuOverlay_->IsActive()) ||
                        (settingsOverlay_ && settingsOverlay_->IsActive());
    // 通常の移動速度を基準とした水平速度の倍率で濃さを決め、ダッシュパネル加速中だけ目標値を上げる。
    const float baseSpeed = player_ ? (std::max)(player_->GetMoveSpeed(), 0.01f) : 1.0f;
    const auto velocity = player_ ? player_->GetVelocity() : engine::Vector3{};
    const float speedRatio = std::hypot(velocity.x, velocity.z) / baseSpeed;
    const float strength = std::clamp((speedRatio - 1.10f) / 0.90f, 0.0f, 1.0f);
    const bool boosted = !hidden && player_->IsDashPanelBoostActive();
    const float targetAlpha = boosted ? strength * dashSpeedLineMaxAlpha_ : 0.0f;
    // 非表示条件では残像を消し、次回に向けて流れの位相も戻す。
    if (hidden) {
        dashSpeedLineAlpha_ = 0.0f;
        dashSpeedLinePhase_ = 0.0f;
    } else {
        // 立ち上がりを素早くし、加速が切れた後は短く残して急な点滅を避ける。
        const float response = targetAlpha > dashSpeedLineAlpha_ ? 28.0f : 14.0f;
        dashSpeedLineAlpha_ = std::lerp(dashSpeedLineAlpha_, targetAlpha, 1.0f - std::exp(-response * deltaTime));
    }
    // 見えない濃さまで下がったら、作成済みの画像を隠し、位置・大きさの更新も止める。
    if (dashSpeedLineAlpha_ <= 0.005f) {
        dashSpeedLineAlpha_ = 0.0f;
        for (auto& line : dashSpeedLineSprites_)
            if (line)
                line->SetVisible(false);
        return;
    }

    // 半周期ずつずらした二枚を交互に拡大し、画面端へ流れ続けるように見せる。
    dashSpeedLinePhase_ = std::fmod(dashSpeedLinePhase_ + (1.8f + strength * 1.6f) * deltaTime, 1.0f);
    const float width = static_cast<float>(engine::WinApp::GetClientWidth());
    const float height = static_cast<float>(engine::WinApp::GetClientHeight());
    for (size_t i = 0; i < dashSpeedLineSprites_.size(); ++i) {
        auto& line = dashSpeedLineSprites_[i];
        // 片方の画像しかなければ、存在する側だけを更新する。
        if (!line)
            continue;
        const float phase = std::fmod(dashSpeedLinePhase_ + static_cast<float>(i) * 0.5f, 1.0f);
        // 拡大するほど外へ流れ、次の画像と交差して一周期の境目が見えなくなる。
        const float zoom = (0.94f + phase * 0.30f) * dashSpeedLineScale_;
        const float alpha = dashSpeedLineAlpha_ * (1.0f - std::abs(phase * 2.0f - 1.0f));
        line->SetPosition({width * 0.5f, height * 0.5f});
        line->SetSize({width * zoom, height * zoom});
        line->SetColor({1.0f, 1.0f, 1.0f, alpha});
        line->SetVisible(true);
        line->Update();
    }
}

GamePlayScene::HudSpriteState GamePlayScene::BindHud(const std::string& name) {
    // 配置データから名前で参照を取得し、位置・大きさ・色を後続のアニメーションの基準として保持する。
    engine::Sprite* sprite = GetSpriteByName(name);
    if (!sprite) {
        // 配置漏れを静かに隠さず、Editorで修正できるよう名前をログに残す。
        LOG_ERROR("gameplayHUD.json: Sprite '{}' was not found", name);
        return {};
    }

    sprite->SetVisible(true);
    sprite->Update();

    return {sprite, sprite->GetPosition(), sprite->GetSize(), sprite->GetColor()};
}

void GamePlayScene::DrawGameplayHUDSprite(const HudSpriteState& state) {
    // 参照がある部品を Draw() に渡し、可視性やリプレイ上の除外はSprite側で判定する。
    if (state.sprite) {
        state.sprite->Draw();
    }
}

bool GamePlayScene::IsGameplayHUDSprite(const engine::Sprite* sprite) const {
    // 通常シーンのSpriteとHUD管理下のSpriteを区別し、二重描画を防ぐ。
    // 参照がなければ名前でHUDの部品かを判別できない。
    if (!sprite) {
        return false;
    }

    const std::string& name = sprite->GetName();
    return name.rfind("hud_", 0) == 0 || name.rfind("life_lost_", 0) == 0;
}

void GamePlayScene::InitializeGameplayHUD() {
    // ローダーがあるときは画像・配置・色を読み込み、続けて演出用の参照を結び付ける。
    if (levelLoader_) {
        levelLoader_->LoadSpriteLayout(this, "Resources/json/sprite/gameplayHUD.json");
    }

    // HPとコピー表示は既存の描画部品を渡し、プレイヤー状態に応じた更新を各HUDに任せる。
    healthHud_.Bind(BindHud("hud_hp_icon").sprite, BindHud("hud_hp_damage_fill").sprite,
                    BindHud("hud_hp_fill").sprite, BindHud("hud_hp_highlight").sprite,
                    BindHud("hud_hp_frame").sprite, player_, PlayerHealthHud::Style::kAnimated);
    hudCopyStyle_ = BindHud("hud_copy_style");
    copyStyleHud_.Bind(hudCopyStyle_.sprite);

    // ボスHUDは共通の表示部品を使い、戦闘相手に応じて後から色と名前を替える。
    prismBossHudGlow_ = BindHud("hud_boss_prism_glow");
    prismBossHudBack_ = BindHud("hud_boss_prism_back");
    prismBossHudTrack_ = BindHud("hud_boss_prism_track");
    prismBossHudDamageFill_ = BindHud("hud_boss_prism_damage_fill");
    prismBossHudFill_ = BindHud("hud_boss_prism_fill");
    prismBossHudHighlight_ = BindHud("hud_boss_prism_highlight");
    prismBossHudFrameTop_ = BindHud("hud_boss_prism_frame_top");
    prismBossHudFrameBottom_ = BindHud("hud_boss_prism_frame_bottom");
    prismBossHudShardLeft_ = BindHud("hud_boss_prism_shard_left");
    prismBossHudShardRight_ = BindHud("hud_boss_prism_shard_right");
    prismBossHudName_ = BindHud("hud_boss_prism_name");

    // 装飾はJSONの基準位置を保持し、更新時に揺れを加算する。
    for (size_t i = 0; i < prismBossHudGlints_.size(); ++i) {
        prismBossHudGlints_[i] = BindHud("hud_boss_prism_glint_" + std::to_string(i));
    }

    // 偽王専用の段階表示も先に生成し、他のボスでは非表示にする。
    for (size_t i = 0; i < falseKingBossHudPhaseCrowns_.size(); ++i) {
        falseKingBossHudPhaseCrowns_[i] = BindHud("hud_boss_false_king_phase_crown_" + std::to_string(i));
    }

    for (size_t i = 0; i < falseKingBossHudPhaseDividers_.size(); ++i) {
        falseKingBossHudPhaseDividers_[i] = BindHud("hud_boss_false_king_phase_divider_" + std::to_string(i));
    }


    // 残機・コインは数字を桁ごとに持ち、収集スターは保存済み状態と今回の取得を合わせて初期化する。
    hudLifeIcon_ = BindHud("hud_life_icon");
    hudLifeXIcon_ = BindHud("hud_life_x");

    for (size_t i = 0; i < hudLifeDigits_.size(); ++i) {
        hudLifeDigits_[i] = BindHud("hud_life_digit_" + std::to_string(i));
    }

    hudCoinIcon_ = BindHud("hud_coin_icon");
    hudCoinXIcon_ = BindHud("hud_coin_x");
    for (size_t i = 0; i < hudCoinDigits_.size(); ++i) {
        hudCoinDigits_[i] = BindHud("hud_coin_digit_" + std::to_string(i));
    }

    const std::int32_t stageIndex = StageManager::GetInstance()->GetCurrentStageIndex();

    for (size_t i = 0; i < hudStageStarSlots_.size(); ++i) {
        hudStageStarSlots_[i] = BindHud("hud_stage_star_slot_" + std::to_string(i));
        hudStageStarVisualCollected_[i] = sessionStarCoins_[i] || GameDataManager::GetInstance()->IsStarCoinCollected(
                                                                      stageIndex, static_cast<std::int32_t>(i));
        hudStageStarPulseTimers_[i] = 0.0f;
    }

    hudStageStarFlyParticles_.clear();
    hudPreviousLives_ = GameDataManager::GetInstance()->GetLives();
    hudPreviousCoins_ = GameDataManager::GetInstance()->GetCoins();
    hudLifeGainPulseTimer_ = 0.0f;
    hudCoinPulseTimer_ = 0.0f;

    // 残機減少の演出は通常HUDと独立した全画面レイヤーとして用意する。
    lifeLostIcon_ = BindHud("life_lost_icon");
    lifeLostXIcon_ = BindHud("life_lost_x");
    for (size_t i = 0; i < lifeLostDigits_.size(); ++i) {
        lifeLostDigits_[i] = BindHud("life_lost_digit_" + std::to_string(i));
    }

    lifeLostBackdrop_ = BindHud("life_lost_backdrop");
    InitializeLifeLostPresentationObjects();

    // 最初のフレームでダメージ演出が発生しないよう、比較に使う前回値を現在値へ揃える。
    lifeLostState_.Reset();

    // ボスHUDは入場後に表示対象が見つかるまでは非表示にし、初回更新前に被弾や段階移行の計測を戻す。
    prismBossHudPhase_ = PrismBossHudPhase::kHidden;
    prismBossHudTimer_ = 0.0f;
    prismBossHudDisplayedRate_ = 0.0f;
    prismBossHudDelayedRate_ = 0.0f;
    prismBossHudPreviousHp_ = 0.0f;
    prismBossHudDamagePulseTimer_ = 0.0f;
    prismBossHudDamageHoldTimer_ = 0.0f;
    prismBossHudAnimationTimer_ = 0.0f;
    prismBossHudTheme_ = BossHudTheme::kPrism;
    falseKingBossHudPreviousPhase_ = 1;
    falseKingBossHudPhasePulseTimer_ = 0.0f;
    UpdateGameplayHUD(0.0f);
}

void GamePlayScene::SetGameplayHUDNumber(std::array<HudSpriteState, 2>& digits, std::int32_t value,
                                         const engine::Vector2& rightAlignedPosition, float digitHeight, const engine::Vector4& color,
                                         bool visible) {
    // 一桁・二桁の数字を右揃えで描き、値の桁数で他のHUD要素を動かさない。
    value = std::clamp(value, 0, 99);

    // 十の位と一の位を分け、表示する桁数に合わせて数字全体の左端を求める。
    const std::array<std::int32_t, 2> digitValues = {value / 10, value % 10};
    const std::int32_t digitCount = value >= 10 ? 2 : 1;
    const float digitWidth = digitHeight * 0.68f;
    const float spacing = digitWidth * 0.82f;
    const float totalWidth = digitCount == 2 ? spacing + digitWidth : digitWidth;
    const float startX = rightAlignedPosition.x - totalWidth + digitWidth * 0.5f;

    for (std::int32_t i = 0; i < 2; ++i) {
        engine::Sprite* sprite = digits[i].sprite;
        // この桁の配置Spriteがなければ、他の桁だけ処理する。
        if (!sprite)
            continue;

        // 一桁では十の位だけを隠し、右端の位置を変えずに同じ部品を使う。
        const bool digitVisible = visible && (digitCount == 2 || i == 1);
        sprite->SetVisible(digitVisible);

        // HUDが非表示か一桁の十の位なら、隠した部品の画像は差し替えない。
        if (!digitVisible) {
            continue;
        }

        const std::int32_t sourceIndex = digitCount == 2 ? i : 1;
        const std::int32_t digit = digitValues[sourceIndex];
        const uint32_t handle = engine::Sprite::LoadTexture("number/" + std::to_string(digit) + ".png");
        sprite->SetTextureHandle(handle);
        sprite->SetPosition({startX + (sourceIndex - (2 - digitCount)) * spacing, rightAlignedPosition.y});
        sprite->SetSize({digitWidth, digitHeight});
        sprite->SetColor(color);
        sprite->Update();
    }
}

void GamePlayScene::CollectStarCoin(std::int32_t coinIndex) {
    // 演出位置が無い取得ではセッション状態を即時反映し、該当枠を短く光らせる。
    if (coinIndex < 0 || coinIndex >= 3) {
        return;
    }

    sessionStarCoins_[coinIndex] = true;
    hudStageStarVisualCollected_[coinIndex] = true;
    hudStageStarPulseTimers_[coinIndex] = 0.45f;
}

void GamePlayScene::CollectStarCoin(std::int32_t coinIndex, const engine::Vector3& worldPosition) {
    // 初回取得だけワールド位置からHUDへ飛ばし、再取得は即時表示にする。
    if (coinIndex < 0 || coinIndex >= 3) {
        return;
    }

    const std::int32_t stageIndex = StageManager::GetInstance()->GetCurrentStageIndex();
    const bool alreadyCollected =
        sessionStarCoins_[coinIndex] || GameDataManager::GetInstance()->IsStarCoinCollected(stageIndex, coinIndex);

    sessionStarCoins_[coinIndex] = true;

    // 既に取得済みの星は飛行を再開せず、取得表示を短く強調する。
    if (alreadyCollected) {
        hudStageStarVisualCollected_[coinIndex] = true;
        hudStageStarPulseTimers_[coinIndex] = 0.45f;
        return;
    }

    hudStageStarVisualCollected_[coinIndex] = false;
    StartStageStarHUDCollectEffect(coinIndex, worldPosition);
}

engine::Vector2 GamePlayScene::ProjectWorldToScreen(const engine::Vector3& worldPosition) const {
    // ワールド上の取得位置を画面座標へ変換し、カメラ不在や異常値では中央を使う。
    engine::Camera* camera = engine::CameraManager::GetInstance()->GetActiveCamera();
    const float screenW = static_cast<float>(engine::WinApp::GetClientWidth());
    const float screenH = static_cast<float>(engine::WinApp::GetClientHeight());

    // カメラがなければワールド位置を投影できないため、画面中央を返す。
    if (!camera) {
        return {screenW * 0.5f, screenH * 0.5f};
    }

    engine::Vector3 ndc = engine::Math::Transform(worldPosition, camera->GetViewProjectionMatrix());

    // 横・縦のどちらかが非有限値なら、演出位置に使えないため中央へ戻す。
    if (!std::isfinite(ndc.x) || !std::isfinite(ndc.y)) {
        return {screenW * 0.5f, screenH * 0.5f};
    }

    // 出発点が画面の端に重ならないよう、投影位置は24ピクセル内側に収める。
    return {std::clamp((ndc.x + 1.0f) * 0.5f * screenW, 24.0f, screenW - 24.0f),
            std::clamp((1.0f - ndc.y) * 0.5f * screenH, 24.0f, screenH - 24.0f)};
}

void GamePlayScene::StartStageStarHUDCollectEffect(std::int32_t starIndex, const engine::Vector3& worldPosition) {
    // 星本体と火花を取得位置からHUD枠へ飛ばし、到着時に取得済み表示へ切り替える。
    // 描画部品を作れない場合も、有効な枠の取得表示は即時反映して取りこぼさない。
    if (starIndex < 0 || starIndex >= static_cast<std::int32_t>(hudStageStarSlots_.size()) || !GetSpriteCommon()) {
        // 演出を作れなくても、取得状態を記録できる0～2番の星はその場で表示する。
        if (starIndex >= 0 && starIndex < 3) {
            hudStageStarVisualCollected_[starIndex] = true;
            hudStageStarPulseTimers_[starIndex] = 0.45f;
        }

        return;
    }

    // 取得地点を画面に投影し、到着先にはJSONで決めた枠の位置を使う。
    const engine::Vector2 start = ProjectWorldToScreen(worldPosition);
    const engine::Vector2 end = hudStageStarSlots_[starIndex].sprite
                            ? hudStageStarSlots_[starIndex].basePosition
                            : engine::Vector2{52.0f + 48.0f * static_cast<float>(starIndex), 214.0f};

    // 表示部品と飛行軌道を組にして保存し、毎フレームの進行をUpdateStageStarHUDへ引き渡す。
    auto addParticle = [&](const std::string& texturePath, const engine::Vector2& particleStart, const engine::Vector2& particleEnd,
                           const engine::Vector2& control, float duration, float baseSize, float rotationSpeed,
                           bool fillsSlot) {
        StageStarUiFlyParticle particle;
        particle.sprite = std::make_unique<engine::Sprite>();
        particle.sprite->Initialize(GetSpriteCommon(), texturePath);
        particle.sprite->SetAnchorPoint({0.5f, 0.5f});
        particle.sprite->SetPosition(particleStart);
        particle.sprite->SetSize({baseSize, baseSize});
        particle.sprite->SetColor({1.0f, 1.0f, 1.0f, 1.0f});
        particle.sprite->SetVisible(true);
        particle.sprite->Update();
        particle.start = particleStart;
        particle.control = control;
        particle.end = particleEnd;
        particle.duration = duration;
        particle.baseSize = baseSize;
        particle.rotationSpeed = rotationSpeed;
        particle.starIndex = starIndex;
        particle.fillsSlot = fillsSlot;
        hudStageStarFlyParticles_.push_back(std::move(particle));
    };

    // 中央が上に膨らむ軌道を作り、星本体だけが到着時に枠を取得済みへ切り替える。
    const engine::Vector2 mainControl = {(start.x + end.x) * 0.5f,
                                 std::min(start.y, end.y) - 135.0f - 18.0f * static_cast<float>(starIndex)};
    addParticle("Resources/sprite/ui/hud/stage_star_filled.png", start, end, mainControl, 0.72f, 44.0f, 5.6f, true);

    // 火花は星本体の周りから散らし、経路や寿命を少しずつ変えて一斉に消えないようにする。
    for (std::int32_t i = 0; i < 10; ++i) {
        const float angle = static_cast<float>(i) / 10.0f * kPi * 2.0f;
        const float radius = 18.0f + static_cast<float>((i % 3) * 7);
        const engine::Vector2 startOffset = {static_cast<float>(std::cos(angle) * radius),
                                     static_cast<float>(std::sin(angle) * radius)};
        const engine::Vector2 endOffset = {static_cast<float>(std::cos(angle + 0.9f) * 14.0f),
                                   static_cast<float>(std::sin(angle + 0.9f) * 14.0f)};
        const float lane = static_cast<float>(i - 5);
        const engine::Vector2 control = {(start.x + end.x) * 0.5f + lane * 14.0f,
                                 std::min(start.y, end.y) - 82.0f - std::abs(lane) * 4.0f};
        addParticle("Resources/sprite/ui/hud/stage_star_spark.png", {start.x + startOffset.x, start.y + startOffset.y},
                    {end.x + endOffset.x, end.y + endOffset.y}, control, 0.48f + 0.035f * static_cast<float>(i % 4),
                    14.0f + static_cast<float>(i % 3) * 3.0f, 6.5f + static_cast<float>(i % 5), false);
    }
}

void GamePlayScene::UpdateStageStarHUD(float deltaTime, bool visible) {
    // 飛行中の星を進め、到着後は保存済みの取得状態と枠の表示を同期する。
    visible = visible && StageManager::GetInstance()->GetCurrentStage().hasStarCoins;
    const std::int32_t stageIndex = StageManager::GetInstance()->GetCurrentStageIndex();

    // 同じ曲線補間で星と火花を進め、星本体の形は保ちつつ火花だけ途中から薄くする。
    for (auto it = hudStageStarFlyParticles_.begin(); it != hudStageStarFlyParticles_.end();) {
        StageStarUiFlyParticle& particle = *it;
        particle.timer += deltaTime;
        const float t = particle.duration > 0.0f ? std::clamp(particle.timer / particle.duration, 0.0f, 1.0f) : 1.0f;
        const float eased = engine::Easing::SmoothStep01(t);
        const engine::Vector2 position = QuadraticBezier(particle.start, particle.control, particle.end, eased);
        const float fade = particle.fillsSlot ? 1.0f : std::clamp(1.0f - (t - 0.62f) / 0.38f, 0.0f, 1.0f);
        const float size = particle.baseSize * (particle.fillsSlot ? (1.0f + (1.0f - t) * 0.20f) : (1.0f - t * 0.38f));

        // 描画用Spriteが作成済みなら飛行位置と色を反映する。到着判定は参照の有無に関わらず行う。
        if (particle.sprite) {
            particle.sprite->SetVisible(visible && fade > 0.0f);
            particle.sprite->SetPosition(position);
            particle.sprite->SetSize({size, size});
            particle.sprite->SetRotation(particle.rotationSpeed * particle.timer);
            particle.sprite->SetColor({1.0f, 1.0f, 1.0f, visible ? fade : 0.0f});
            particle.sprite->Update();
        }

        // 星本体が枠に到着したフレームで取得表示と脈動を始め、寿命を過ぎた部品は取り除く。
        if (t >= 1.0f) {
            // 取得枠を埋めるのは、0～2番の枠に対応した星本体だけ。火花はそのまま破棄する。
            if (particle.fillsSlot && particle.starIndex >= 0 && particle.starIndex < 3) {
                hudStageStarVisualCollected_[particle.starIndex] = true;
                hudStageStarPulseTimers_[particle.starIndex] = 0.65f;
            }

            it = hudStageStarFlyParticles_.erase(it);
        } else {
            // 飛行中の粒子は次の更新に残し、次の要素へ進む。
            ++it;
        }
    }

    // 星本体がまだ飛んでいる枠だけは、セッションの取得フラグを即座に画面へ反映しない。
    for (std::int32_t i = 0; i < static_cast<std::int32_t>(hudStageStarSlots_.size()); ++i) {
        bool hasActiveFill = false;

        for (const auto& particle : hudStageStarFlyParticles_) {
            // 同じ枠へ向かう星本体を調べる。火花は到着待ちの対象外。
            if (particle.fillsSlot && particle.starIndex == i) {
                hasActiveFill = true;
                break;
            }
        }

        // 今回取得済みで対応する飛行が残っていなければ、未反映の枠を埋める。
        if (sessionStarCoins_[i] && !hasActiveFill && !hudStageStarVisualCollected_[i]) {
            hudStageStarVisualCollected_[i] = true;
        }

        // セーブ済みの取得状態は、今回の演出に関係なく反映する。
        if (GameDataManager::GetInstance()->IsStarCoinCollected(stageIndex, i)) {
            hudStageStarVisualCollected_[i] = true;
        }

        HudSpriteState& slot = hudStageStarSlots_[i];

        // 枠の配置Spriteがなければ、この枠の描画更新を省く。
        if (!slot.sprite) {
            continue;
        }

        // 配置の大きさを基準に、取得時の脈動だけ一時的に加える。
        hudStageStarPulseTimers_[i] = std::max(0.0f, hudStageStarPulseTimers_[i] - deltaTime);
        const bool collected = hudStageStarVisualCollected_[i];
        const uint32_t handle =
            engine::Sprite::LoadTexture(collected ? "ui/hud/stage_star_filled.png" : "ui/hud/stage_star_empty.png");
        const float pulseT = hudStageStarPulseTimers_[i] > 0.0f ? hudStageStarPulseTimers_[i] / 0.65f : 0.0f;
        const float scale = 1.0f + std::sin((1.0f - pulseT) * kPi) * pulseT * 0.28f;
        const float alpha = visible ? (collected ? slot.baseColor.w : slot.baseColor.w * 0.78f) : 0.0f;

        slot.sprite->SetTextureHandle(handle);
        slot.sprite->SetVisible(visible);
        slot.sprite->SetPosition(slot.basePosition);
        slot.sprite->SetSize({slot.baseSize.x * scale, slot.baseSize.y * scale});
        slot.sprite->SetRotation(collected ? std::sin(hudStageStarPulseTimers_[i] * 12.0f) * pulseT * 0.10f : 0.0f);
        slot.sprite->SetColor({slot.baseColor.x, slot.baseColor.y, slot.baseColor.z, alpha});
        slot.sprite->Update();
    }
}

// 数値の即時更新と、被弾・獲得時に少し遅れて追う表示を分けて更新します。
void GamePlayScene::UpdateGameplayHUD(float deltaTime) {
    deltaTime = (std::max)(0.0f, deltaTime);
    copyStyleHud_.Update(player_, deltaTime);
    const bool visible = player_ != nullptr;
    healthHud_.Update(player_, deltaTime);
    const std::int32_t lives = GameDataManager::GetInstance()->GetLives();
    const std::int32_t coins = GameDataManager::GetInstance()->GetCoins();

    // HUD表示中だけ数値の反応を開始する。残機は増加時、コインは増減の両方を対象にする。
    if (visible && lives > hudPreviousLives_) {
        hudLifeGainPulseTimer_ = kLifeGainPulseDuration;
    }

    if (visible && coins != hudPreviousCoins_) {
        hudCoinPulseTimer_ = kCoinPulseDuration;
    }

    hudPreviousLives_ = lives;
    hudPreviousCoins_ = coins;

    hudLifeGainPulseTimer_ = std::max(0.0f, hudLifeGainPulseTimer_ - deltaTime);
    hudCoinPulseTimer_ = std::max(0.0f, hudCoinPulseTimer_ - deltaTime);
    const float lifeGainRate =
        hudLifeGainPulseTimer_ > 0.0f ? hudLifeGainPulseTimer_ / kLifeGainPulseDuration : 0.0f;
    const float lifeGainWave = std::sin((1.0f - lifeGainRate) * kPi * 2.0f) * lifeGainRate;
    const float lifeCountScaleX = 1.0f + lifeGainWave * 0.28f + lifeGainRate * 0.06f;
    const float lifeCountScaleY = 1.0f - lifeGainWave * 0.18f + lifeGainRate * 0.03f;
    const float coinPulseRate = hudCoinPulseTimer_ > 0.0f ? hudCoinPulseTimer_ / kCoinPulseDuration : 0.0f;
    const float coinPulsePhase = 1.0f - coinPulseRate;
    const float coinBounce = std::sin(coinPulsePhase * kPi) * coinPulseRate;
    const float coinPulseScaleX = 1.0f + coinBounce * 0.20f;
    const float coinPulseScaleY = 1.0f + coinBounce * 0.28f;
    const float coinCountScale = 1.0f + coinBounce * 0.14f;
    const float coinBounceOffsetY = -12.0f * coinBounce;

    // 配置に含まれるアイコンへ取得反応を反映し、数字は SetGameplayHUDNumber() で更新する。
    if (hudLifeIcon_.sprite) {
        hudLifeIcon_.sprite->SetVisible(visible);
        hudLifeIcon_.sprite->SetPosition(hudLifeIcon_.basePosition);
        hudLifeIcon_.sprite->SetSize(
            {hudLifeIcon_.baseSize.x * lifeCountScaleX, hudLifeIcon_.baseSize.y * lifeCountScaleY});
        hudLifeIcon_.sprite->SetColor({hudLifeIcon_.baseColor.x, hudLifeIcon_.baseColor.y, hudLifeIcon_.baseColor.z,
                                       visible ? hudLifeIcon_.baseColor.w : 0.0f});
        hudLifeIcon_.sprite->Update();
    }

    // 配置済みの残機の掛け記号は、位置を固定したまま縦横同じ倍率で拡大する。
    if (hudLifeXIcon_.sprite) {
        hudLifeXIcon_.sprite->SetVisible(visible);
        hudLifeXIcon_.sprite->SetPosition(hudLifeXIcon_.basePosition);
        hudLifeXIcon_.sprite->SetSize({hudLifeXIcon_.baseSize.x * (1.0f + lifeGainRate * 0.08f),
                                       hudLifeXIcon_.baseSize.y * (1.0f + lifeGainRate * 0.08f)});
        hudLifeXIcon_.sprite->SetColor({hudLifeXIcon_.baseColor.x, hudLifeXIcon_.baseColor.y, hudLifeXIcon_.baseColor.z,
                                        visible ? hudLifeXIcon_.baseColor.w : 0.0f});
        hudLifeXIcon_.sprite->Update();
    }

    const engine::Vector2 lifeNumberRight = hudLifeDigits_[1].sprite ? hudLifeDigits_[1].basePosition : engine::Vector2{162.0f, 100.0f};
    const float lifeDigitHeight = hudLifeDigits_[1].baseSize.y > 0.0f ? hudLifeDigits_[1].baseSize.y : 40.0f;
    SetGameplayHUDNumber(hudLifeDigits_, lives, lifeNumberRight, lifeDigitHeight * (1.0f + lifeGainRate * 0.12f),
                         hudLifeDigits_[1].baseColor, visible);

    // コインは残機の伸縮と別に、アイコンを跳ねさせ、掛け記号と数字はその半分ほど追従させる。
    if (hudCoinIcon_.sprite) {
        hudCoinIcon_.sprite->SetVisible(visible);
        hudCoinIcon_.sprite->SetPosition(
            {hudCoinIcon_.basePosition.x, hudCoinIcon_.basePosition.y + coinBounceOffsetY});
        hudCoinIcon_.sprite->SetSize(
            {hudCoinIcon_.baseSize.x * coinPulseScaleX, hudCoinIcon_.baseSize.y * coinPulseScaleY});
        hudCoinIcon_.sprite->SetColor({hudCoinIcon_.baseColor.x, hudCoinIcon_.baseColor.y, hudCoinIcon_.baseColor.z,
                                       visible ? hudCoinIcon_.baseColor.w : 0.0f});
        hudCoinIcon_.sprite->Update();
    }

    // 配置済みのコインの掛け記号は、アイコンの跳ね上がりの55%だけ追従する。
    if (hudCoinXIcon_.sprite) {
        hudCoinXIcon_.sprite->SetVisible(visible);
        hudCoinXIcon_.sprite->SetPosition(
            {hudCoinXIcon_.basePosition.x, hudCoinXIcon_.basePosition.y + coinBounceOffsetY * 0.55f});
        hudCoinXIcon_.sprite->SetSize(
            {hudCoinXIcon_.baseSize.x * coinCountScale, hudCoinXIcon_.baseSize.y * coinCountScale});
        hudCoinXIcon_.sprite->SetColor({hudCoinXIcon_.baseColor.x, hudCoinXIcon_.baseColor.y, hudCoinXIcon_.baseColor.z,
                                        visible ? hudCoinXIcon_.baseColor.w : 0.0f});
        hudCoinXIcon_.sprite->Update();
    }

    const engine::Vector2 coinNumberRight = hudCoinDigits_[1].sprite ? hudCoinDigits_[1].basePosition : engine::Vector2{162.0f, 154.0f};
    const float coinDigitHeight = hudCoinDigits_[1].baseSize.y > 0.0f ? hudCoinDigits_[1].baseSize.y : 40.0f;
    SetGameplayHUDNumber(hudCoinDigits_, coins, {coinNumberRight.x, coinNumberRight.y + coinBounceOffsetY * 0.55f},
                         coinDigitHeight * coinCountScale, hudCoinDigits_[1].baseColor, visible);
    // 通常の数値を反映した後、飛行中の星と戦闘中のボス表示を進める。
    UpdateStageStarHUD(deltaTime, visible);
    UpdateBossHud(FindBossHudDisplay(), deltaTime);
}

namespace {
template<class Boss>
Boss* FindActiveHudBoss(ObjectManager* manager) {
    // 検索先の管理クラスがなければ、対象なしとして返す。
    if (!manager) return nullptr;

    // 指定した型で戦闘HUDが有効なボスを選ぶ。同じ種類が複数いれば一覧の先頭側を優先する。
    for (const auto& object : manager->GetObjects()) {
        if (auto* boss = dynamic_cast<Boss*>(object.get()); boss && boss->IsEncounterHudActive()) {
            return boss;
        }
    }
    return nullptr;
}
} // namespace

EnemyPrismSlime* GamePlayScene::FindPrismBossForHUD() {
    return FindActiveHudBoss<EnemyPrismSlime>(objectManager_.get());
}

EnemyMagmaSlime* GamePlayScene::FindMagmaBossForHUD() {
    return FindActiveHudBoss<EnemyMagmaSlime>(objectManager_.get());
}

EnemyFalseKingSlime* GamePlayScene::FindFalseKingBossForHUD() {
    return FindActiveHudBoss<EnemyFalseKingSlime>(objectManager_.get());
}

GamePlayScene::BossHudDisplay GamePlayScene::FindBossHudDisplay() {
    // 全ボスで共通のHPと登場進捗を、表示側に渡す値へ変換する。
    const auto makeDisplay = [](const auto& boss, BossHudTheme theme) {
        BossHudDisplay display;
        display.theme = theme;
        display.visible = true;
        display.maximumHp = boss.GetEncounterMaximumHp();
        display.currentHp = (std::clamp)(boss.GetEncounterCurrentHp(), 0.0f, display.maximumHp);
        display.appearanceProgress = boss.GetEncounterAppearanceProgress();
        return display;
    };

    // 一度に表示するのは一体。既存のプリズム、マグマ、偽王の優先順を保つ。
    if (const auto* boss = FindPrismBossForHUD()) return makeDisplay(*boss, BossHudTheme::kPrism);
    if (const auto* boss = FindMagmaBossForHUD()) return makeDisplay(*boss, BossHudTheme::kMagma);
    // 偽王が選ばれたときだけ、戦闘段階と移行演出の進捗も渡す。
    if (const auto* boss = FindFalseKingBossForHUD()) {
        auto display = makeDisplay(*boss, BossHudTheme::kFalseKing);
        display.falseKingPhase = (std::clamp)(boss->GetBattlePhase(), 1, 3);
        display.falseKingPhaseTransition = boss->GetPhaseTransitionProgress();
        return display;
    }
    // 三種類とも見つからなければ既定の非表示データを返す。
    return {};
}

// ボスの表示要求・HP・戦闘段階を読み、出現から消去までの表示を更新する。deltaTimeは秒。
void GamePlayScene::UpdateBossHud(const BossHudDisplay& display, float deltaTime) {
    constexpr float kIntroDuration = 1.62f;
    constexpr float kDismissDuration = 0.38f;
    deltaTime = (std::max)(0.0f, deltaTime);
    prismBossHudAnimationTimer_ = std::fmod(prismBossHudAnimationTimer_ + deltaTime, 1000.0f);

    const auto requestedTheme = display.theme;
    const bool usesMagmaTheme = requestedTheme == BossHudTheme::kMagma;
    const bool usesFalseKingTheme = requestedTheme == BossHudTheme::kFalseKing;
    const bool requestedVisible = display.visible;
    const float currentHp = display.currentHp;
    // 現在HPを最大HPで割って表示幅の割合にする。装飾の出現率とは独立して保持する。
    const float actualRate = (std::clamp)(currentHp / display.maximumHp, 0.0f, 1.0f);
    const std::int32_t falseKingPhase = display.falseKingPhase;
    const float falseKingPhaseTransition = display.falseKingPhaseTransition;

    // テーマが切り替わったときだけ名前と左右の装飾テクスチャを差し替える。
    if (requestedVisible && prismBossHudTheme_ != requestedTheme) {
        prismBossHudTheme_ = requestedTheme;
        const char* nameTexture = usesFalseKingTheme ? "ui/hud/boss/false_king_slime_name.png"
                                                     : (usesMagmaTheme ? "ui/hud/boss/magma_slime_name.png"
                                                                       : "ui/hud/boss/prism_slime_name.png");
        const char* sideDecorationTexture = usesMagmaTheme ? "particle/flame_soft.png" : "particle/diamond_shard.png";
        SetFullTextureRect(prismBossHudName_.sprite, engine::Sprite::LoadTexture(nameTexture));
        const uint32_t sideDecorationHandle = engine::Sprite::LoadTexture(sideDecorationTexture);
        SetFullTextureRect(prismBossHudShardLeft_.sprite, sideDecorationHandle);
        SetFullTextureRect(prismBossHudShardRight_.sprite, sideDecorationHandle);
    }

    // 出現・消滅を検知して表示状態を遷移させる。再出現時はHPアニメーションの基準も初期化する。
    if (requestedVisible &&
        (prismBossHudPhase_ == PrismBossHudPhase::kHidden || prismBossHudPhase_ == PrismBossHudPhase::kDismissing)) {
        prismBossHudPhase_ = PrismBossHudPhase::kIntroducing;
        prismBossHudTimer_ = 0.0f;
        prismBossHudDisplayedRate_ = 0.0f;
        prismBossHudDelayedRate_ = 0.0f;
        prismBossHudPreviousHp_ = currentHp;
        prismBossHudDamagePulseTimer_ = 0.0f;
        prismBossHudDamageHoldTimer_ = 0.0f;
        falseKingBossHudPreviousPhase_ = falseKingPhase;
        falseKingBossHudPhasePulseTimer_ = 0.0f;
    } else if (!requestedVisible && prismBossHudPhase_ != PrismBossHudPhase::kHidden &&
               prismBossHudPhase_ != PrismBossHudPhase::kDismissing) {
        // 出現中または表示中に表示要求が消えたら、消去フェードを始める。
        prismBossHudPhase_ = PrismBossHudPhase::kDismissing;
        prismBossHudTimer_ = 0.0f;
    }

    // 状態ごとに枠・名前・HP・全体透明度の進み方を分ける。
    float frameReveal = 0.0f;
    float nameReveal = 0.0f;
    float visualAlpha = 0.0f;

    switch (prismBossHudPhase_) {
    case PrismBossHudPhase::kHidden:
        // 非表示中は枠や名前の公開率をゼロのままにして、その値で後段の部品を隠す。
        break;

    case PrismBossHudPhase::kIntroducing: {
        // ボス本体の登場進捗も枠の開きに反映し、HPバーは名前より遅れて見せる。
        prismBossHudTimer_ += deltaTime;
        const float appearanceProgress = display.appearanceProgress;
        frameReveal = (std::max)(engine::Easing::SmoothStep01(prismBossHudTimer_ / 0.34f), engine::Easing::SmoothStep01(appearanceProgress * 1.25f));
        nameReveal = engine::Easing::SmoothStep01((prismBossHudTimer_ - 0.08f) / 0.32f);
        prismBossHudDisplayedRate_ = engine::Easing::SmoothStep01((prismBossHudTimer_ - 0.42f) / 1.06f);
        prismBossHudDelayedRate_ = prismBossHudDisplayedRate_;
        prismBossHudPreviousHp_ = currentHp;
        visualAlpha = 1.0f;

        // 登場ゲージの演出が終わったら、両方の帯を実HPに戻して被弾追従へ切り替える。
        if (prismBossHudTimer_ >= kIntroDuration) {
            prismBossHudPhase_ = PrismBossHudPhase::kActive;
            prismBossHudTimer_ = 0.0f;
            prismBossHudDisplayedRate_ = actualRate;
            prismBossHudDelayedRate_ = actualRate;
        }

        break;
    }

    case PrismBossHudPhase::kActive: {
        frameReveal = 1.0f;
        nameReveal = 1.0f;
        visualAlpha = 1.0f;

        // HP減少直後は旧HPの帯を短時間残し、その後に遅れて現在HPまで縮める。
        const bool tookDamage = currentHp < prismBossHudPreviousHp_ - 0.01f;

        // 前回から0.01を超えてHPが減ったときは、旧HPの位置を遅延帯に残す。
        if (tookDamage) {
            const float previousRate = (std::clamp)(prismBossHudPreviousHp_ / display.maximumHp, 0.0f, 1.0f);
            prismBossHudDamagePulseTimer_ = 0.44f;
            prismBossHudDamageHoldTimer_ = 0.20f;
            prismBossHudDelayedRate_ = (std::max)(prismBossHudDelayedRate_, previousRate);
        }

        prismBossHudPreviousHp_ = currentHp;
        // 経過秒から求めた追従率で現在HPへ寄せ、フレームレートで追いつく速さが変わりにくくする。
        const float follow = 1.0f - std::exp(-deltaTime * 13.0f);
        prismBossHudDisplayedRate_ += (actualRate - prismBossHudDisplayedRate_) * follow;

        // 実HPの比率が遅延帯に追いついたら位置をそろえる。下回っていれば保持時間の後で帯を縮める。
        if (actualRate >= prismBossHudDelayedRate_) {
            prismBossHudDelayedRate_ = actualRate;
            prismBossHudDamageHoldTimer_ = 0.0f;
        } else if (prismBossHudDamageHoldTimer_ > 0.0f) {
            // 保持中は残り時間だけ減らし、幅を保つ。
            prismBossHudDamageHoldTimer_ = (std::max)(0.0f, prismBossHudDamageHoldTimer_ - deltaTime);
        } else {
            // 保持が終わったら毎秒0.36ずつ縮め、実HPの比率を下限にする。
            prismBossHudDelayedRate_ = (std::max)(actualRate, prismBossHudDelayedRate_ - deltaTime * 0.36f);
        }

        break;
    }

    case PrismBossHudPhase::kDismissing:
        // 対象が消えたときは急に非表示にせず、全体の透明度を落とす。
        prismBossHudTimer_ += deltaTime;
        frameReveal = 1.0f;
        nameReveal = 1.0f;
        visualAlpha = 1.0f - engine::Easing::SmoothStep01(prismBossHudTimer_ / kDismissDuration);

        // 消去フェードが0.38秒に達したら、表示状態を非表示に切り替える。
        if (prismBossHudTimer_ >= kDismissDuration) {
            prismBossHudPhase_ = PrismBossHudPhase::kHidden;
            visualAlpha = 0.0f;
        }

        break;
    }

    // 被弾とフェーズ移行の光り方は別タイマーで管理する。
    prismBossHudDamagePulseTimer_ = (std::max)(0.0f, prismBossHudDamagePulseTimer_ - deltaTime);
    falseKingBossHudPhasePulseTimer_ = (std::max)(0.0f, falseKingBossHudPhasePulseTimer_ - deltaTime);

    // 偽王の戦闘段階が変わったフレームで、段階表示の強調タイマーを始める。
    if (usesFalseKingTheme && falseKingPhase != falseKingBossHudPreviousPhase_) {
        falseKingBossHudPreviousPhase_ = falseKingPhase;
        falseKingBossHudPhasePulseTimer_ = 0.82f;
    }

    // 状態から描画に渡す共通の揺れ・拡大・低HP点滅の係数を作る。
    const bool hudVisible = visualAlpha > 0.001f && prismBossHudPhase_ != PrismBossHudPhase::kHidden;
    const float damagePulseRate = (std::clamp)(prismBossHudDamagePulseTimer_ / 0.44f, 0.0f, 1.0f);
    const float damageImpact = std::sin((1.0f - damagePulseRate) * kPi) * damagePulseRate;
    const float barShake = damagePulseRate > 0.0f ? std::sin(prismBossHudDamagePulseTimer_ * 96.0f) *
                                                        engine::spriteLayoutScaler::ScaleDesignX(4.0f) * damagePulseRate
                                                  : 0.0f;
    const float barScale = 0.12f + frameReveal * 0.88f;
    const float displayedRate = (std::clamp)(prismBossHudDisplayedRate_, 0.0f, 1.0f);
    // 遅延帯には現在帯以上の割合を使い、回復時などに前後が逆転しないようにする。
    const float delayedRate = (std::clamp)(prismBossHudDelayedRate_, displayedRate, 1.0f);
    const float lowHpRate = (std::clamp)((0.34f - displayedRate) / 0.34f, 0.0f, 1.0f);
    const float lowHpPulse = lowHpRate * (0.5f + 0.5f * std::sin(prismBossHudAnimationTimer_ * 7.0f));

    // 各部品の可視性・位置・大きさ・色を同じ手順で反映する。
    auto updateSprite = [](HudSpriteState& state, bool visible, const engine::Vector2& position, const engine::Vector2& size,
                           const engine::Vector4& color, float rotation = 0.0f) {
        // 配置にない部品は更新できないため、この呼び出しだけ終了する。
        if (!state.sprite) {
            return;
        }

        state.sprite->SetVisible(visible);
        state.sprite->SetPosition(position);
        state.sprite->SetSize(size);
        state.sprite->SetRotation(rotation);
        state.sprite->SetColor(color);
        state.sprite->Update();
    };

    // 三種類のボスと偽王の戦闘段階に応じて、同じ表示部品の配色を決める。
    const float phasePulseRate = (std::clamp)(falseKingBossHudPhasePulseTimer_ / 0.82f, 0.0f, 1.0f);
    const float phaseImpact = std::sin((1.0f - phasePulseRate) * kPi) * phasePulseRate;
    const float glowPulse = 0.82f + std::sin(prismBossHudAnimationTimer_ * 3.6f) * 0.18f + phaseImpact * 0.34f;
    engine::Vector3 glowColor{0.34f + lowHpPulse * 0.30f, 0.58f, 1.0f};
    engine::Vector3 fillColor{0.16f + lowHpPulse * 0.58f, 0.84f - lowHpPulse * 0.34f, 1.0f};
    engine::Vector3 frameTopColor{0.54f + lowHpPulse * 0.30f, 0.94f, 1.0f};
    engine::Vector3 frameBottomColor{0.66f + lowHpPulse * 0.24f, 0.44f, 1.0f};
    engine::Vector3 damageFillColor{1.0f, 0.24f + lowHpPulse * 0.12f, 0.88f};
    engine::Vector3 highlightColor{1.0f, 1.0f, 1.0f};
    engine::Vector3 shardLeftColor{0.42f + lowHpPulse * 0.35f, 0.90f, 1.0f};
    engine::Vector3 shardRightColor{0.76f + lowHpPulse * 0.20f, 0.42f, 1.0f};
    engine::Vector3 nameColor{1.0f, 1.0f, 1.0f};
    engine::Vector3 glintColor{0.72f + lowHpPulse * 0.20f, 0.96f, 1.0f};
    // 偽王の配色を優先し、戦闘段階で変わる発光・HP帯・枠だけを内側で切り替える。
    if (usesFalseKingTheme) {
        if (falseKingPhase >= 3) {
            glowColor = {0.72f, 0.22f + phaseImpact * 0.28f, 1.0f};
            fillColor = {0.72f + phaseImpact * 0.22f, 0.16f, 1.0f};
            frameTopColor = {0.88f, 0.52f, 1.0f};
            frameBottomColor = {0.32f, 0.72f, 1.0f};
        } else if (falseKingPhase == 2) {
            glowColor = {1.0f, 0.28f + phaseImpact * 0.22f, 0.72f};
            fillColor = {1.0f, 0.34f, 0.72f + phaseImpact * 0.20f};
            frameTopColor = {1.0f, 0.54f, 0.86f};
            frameBottomColor = {0.72f, 0.20f, 1.0f};
        } else {
            glowColor = {1.0f, 0.54f + lowHpPulse * 0.22f, 0.18f};
            fillColor = {1.0f, 0.72f - lowHpPulse * 0.32f, 0.12f + lowHpPulse * 0.18f};
            frameTopColor = {1.0f, 0.90f, 0.42f};
            frameBottomColor = {0.62f + lowHpPulse * 0.20f, 0.22f, 0.92f};
        }
        damageFillColor = {1.0f, 0.28f, 0.52f};
        highlightColor = {1.0f, 0.96f, 0.72f};
        shardLeftColor = {1.0f, 0.68f, 0.18f};
        shardRightColor = {0.72f, 0.24f, 1.0f};
        nameColor = {1.0f, 0.96f, 0.84f};
        glintColor = {1.0f, 0.78f, 0.28f};
    } else if (usesMagmaTheme) {
        glowColor = {1.0f, 0.26f + lowHpPulse * 0.14f, 0.025f};
        fillColor = {1.0f, 0.48f - lowHpPulse * 0.30f, 0.035f};
        frameTopColor = {1.0f, 0.88f, 0.32f};
        frameBottomColor = {0.62f + lowHpPulse * 0.30f, 0.045f, 0.015f};
        damageFillColor = {1.0f, 0.10f, 0.025f};
        highlightColor = {1.0f, 0.86f, 0.36f};
        shardLeftColor = {1.0f, 0.31f, 0.025f};
        shardRightColor = {1.0f, 0.66f, 0.08f};
        nameColor = {1.0f, 0.96f, 0.78f};
        glintColor = {1.0f, 0.58f, 0.12f};
    }

    // 背景と枠は出現率で横幅を開き、被弾時だけ短く揺らす。
    updateSprite(prismBossHudGlow_, hudVisible,
                 {prismBossHudGlow_.basePosition.x + barShake, prismBossHudGlow_.basePosition.y},
                 {prismBossHudGlow_.baseSize.x * barScale * (1.0f + damageImpact * 0.025f),
                  prismBossHudGlow_.baseSize.y * (0.78f + frameReveal * 0.22f)},
                 {glowColor.x, glowColor.y, glowColor.z, prismBossHudGlow_.baseColor.w * visualAlpha * glowPulse});
    updateSprite(prismBossHudBack_, hudVisible,
                 {prismBossHudBack_.basePosition.x + barShake, prismBossHudBack_.basePosition.y},
                 {prismBossHudBack_.baseSize.x * barScale, prismBossHudBack_.baseSize.y},
                 {prismBossHudBack_.baseColor.x, prismBossHudBack_.baseColor.y, prismBossHudBack_.baseColor.z,
                  prismBossHudBack_.baseColor.w * visualAlpha});
    updateSprite(prismBossHudTrack_, hudVisible,
                 {prismBossHudTrack_.basePosition.x + barShake, prismBossHudTrack_.basePosition.y},
                 {prismBossHudTrack_.baseSize.x * barScale, prismBossHudTrack_.baseSize.y},
                 {prismBossHudTrack_.baseColor.x, prismBossHudTrack_.baseColor.y, prismBossHudTrack_.baseColor.z,
                  prismBossHudTrack_.baseColor.w * visualAlpha});

    // 現在HPと遅延帯は左端を共有し、それぞれの割合だけ横幅を縮める。
    const float fullFillWidth = prismBossHudFill_.baseSize.x * barScale;
    const float fullFillLeft =
        prismBossHudFill_.basePosition.x + (prismBossHudFill_.baseSize.x - fullFillWidth) * 0.5f + barShake;
    const float damageFillWidth = prismBossHudDamageFill_.baseSize.x * barScale;
    const float damageFillLeft = prismBossHudDamageFill_.basePosition.x +
                                 (prismBossHudDamageFill_.baseSize.x - damageFillWidth) * 0.5f + barShake;
    const float highlightWidth = prismBossHudHighlight_.baseSize.x * barScale;
    const float highlightLeft =
        prismBossHudHighlight_.basePosition.x + (prismBossHudHighlight_.baseSize.x - highlightWidth) * 0.5f + barShake;
    updateSprite(prismBossHudDamageFill_, hudVisible && delayedRate > 0.001f,
                 {damageFillLeft, prismBossHudDamageFill_.basePosition.y},
                 {damageFillWidth * delayedRate, prismBossHudDamageFill_.baseSize.y},
                 {damageFillColor.x, damageFillColor.y, damageFillColor.z,
                  prismBossHudDamageFill_.baseColor.w * visualAlpha});
    updateSprite(prismBossHudFill_, hudVisible && displayedRate > 0.001f,
                 {fullFillLeft, prismBossHudFill_.basePosition.y},
                 {fullFillWidth * displayedRate, prismBossHudFill_.baseSize.y * (1.0f + damageImpact * 0.09f)},
                 {fillColor.x, fillColor.y, fillColor.z, prismBossHudFill_.baseColor.w * visualAlpha});
    updateSprite(prismBossHudHighlight_, hudVisible && displayedRate > 0.001f,
                 {highlightLeft, prismBossHudHighlight_.basePosition.y},
                 {highlightWidth * displayedRate, prismBossHudHighlight_.baseSize.y},
                 {highlightColor.x, highlightColor.y, highlightColor.z,
                  prismBossHudHighlight_.baseColor.w * visualAlpha * (0.74f + glowPulse * 0.26f)});
    // HP表示の外側は実HPによる幅変更を受けず、開く途中の枠の幅と被弾の揺れだけを共有する。
    updateSprite(prismBossHudFrameTop_, hudVisible,
                 {prismBossHudFrameTop_.basePosition.x + barShake, prismBossHudFrameTop_.basePosition.y},
                 {prismBossHudFrameTop_.baseSize.x * barScale, prismBossHudFrameTop_.baseSize.y},
                 {frameTopColor.x, frameTopColor.y, frameTopColor.z, prismBossHudFrameTop_.baseColor.w * visualAlpha});
    updateSprite(prismBossHudFrameBottom_, hudVisible,
                 {prismBossHudFrameBottom_.basePosition.x + barShake, prismBossHudFrameBottom_.basePosition.y},
                 {prismBossHudFrameBottom_.baseSize.x * barScale, prismBossHudFrameBottom_.baseSize.y},
                 {frameBottomColor.x, frameBottomColor.y, frameBottomColor.z,
                  prismBossHudFrameBottom_.baseColor.w * visualAlpha});

    // 左右装飾と名前は枠より遅れて現れ、被弾時だけ少し拡大する。
    const float shardScale = (0.55f + frameReveal * 0.45f) * (1.0f + damageImpact * 0.13f);
    const float shardAlpha = visualAlpha * frameReveal;
    updateSprite(prismBossHudShardLeft_, hudVisible,
                 {prismBossHudShardLeft_.basePosition.x + barShake, prismBossHudShardLeft_.basePosition.y},
                 {prismBossHudShardLeft_.baseSize.x * shardScale, prismBossHudShardLeft_.baseSize.y * shardScale},
                 {shardLeftColor.x, shardLeftColor.y, shardLeftColor.z,
                  prismBossHudShardLeft_.baseColor.w * shardAlpha},
                 -0.18f + std::sin(prismBossHudAnimationTimer_ * 2.8f) * 0.025f);
    updateSprite(prismBossHudShardRight_, hudVisible,
                 {prismBossHudShardRight_.basePosition.x + barShake, prismBossHudShardRight_.basePosition.y},
                 {prismBossHudShardRight_.baseSize.x * shardScale, prismBossHudShardRight_.baseSize.y * shardScale},
                 {shardRightColor.x, shardRightColor.y, shardRightColor.z,
                  prismBossHudShardRight_.baseColor.w * shardAlpha},
                 0.18f - std::sin(prismBossHudAnimationTimer_ * 2.8f) * 0.025f);

    // 名前は装飾と別の登場率で上から定位置へ下ろし、被弾の揺れは弱めに引き継ぐ。
    const float nameScale = 0.82f + nameReveal * 0.18f + damageImpact * 0.035f;
    updateSprite(prismBossHudName_, hudVisible && nameReveal > 0.001f,
                 {prismBossHudName_.basePosition.x + barShake * 0.45f,
                  prismBossHudName_.basePosition.y - engine::spriteLayoutScaler::ScaleDesignY((1.0f - nameReveal) * 11.0f)},
                 {prismBossHudName_.baseSize.x * nameScale, prismBossHudName_.baseSize.y * nameScale},
                 {nameColor.x, nameColor.y, nameColor.z,
                  prismBossHudName_.baseColor.w * visualAlpha * nameReveal});

    // 偽王だけに段階境界と王冠を重ね、現在・通過済み・未到達を色と動きで区別する。
    const bool showFalseKingPhases = hudVisible && usesFalseKingTheme && frameReveal > 0.10f;

    for (HudSpriteState& divider : falseKingBossHudPhaseDividers_) {
        const float dividerGlow = 0.72f + std::sin(prismBossHudAnimationTimer_ * 4.2f) * 0.18f;
        updateSprite(divider, showFalseKingPhases, {divider.basePosition.x + barShake, divider.basePosition.y},
                     {divider.baseSize.x * (1.0f + phaseImpact * 0.42f), divider.baseSize.y * frameReveal},
                     {1.0f, falseKingPhase >= 3 ? 0.54f : 0.84f, falseKingPhase >= 3 ? 1.0f : 0.28f,
                      visualAlpha * frameReveal * dividerGlow});
    }

    for (size_t i = 0; i < falseKingBossHudPhaseCrowns_.size(); ++i) {
        HudSpriteState& crown = falseKingBossHudPhaseCrowns_[i];
        const std::int32_t markerPhase = static_cast<std::int32_t>(i) + 1;
        const bool currentPhase = markerPhase == falseKingPhase;
        const bool clearedPhase = markerPhase < falseKingPhase;
        const float markerPulse = currentPhase ? 0.5f + 0.5f * std::sin(prismBossHudAnimationTimer_ * 5.6f) : 0.0f;
        const float transitionPulse = currentPhase ? phaseImpact + (1.0f - falseKingPhaseTransition) * 0.12f : 0.0f;
        const float markerScale = (currentPhase ? 1.0f + markerPulse * 0.10f + transitionPulse * 0.26f : 0.76f) *
                                  (0.72f + nameReveal * 0.28f);
        engine::Vector4 markerColor;

        // 現在の段階を明るく点滅させ、最終段階では紫、それ以前は金にする。
        if (currentPhase) {
            markerColor = falseKingPhase >= 3
                              ? engine::Vector4{0.88f, 0.48f, 1.0f, visualAlpha * (0.86f + markerPulse * 0.14f)}
                              : engine::Vector4{1.0f, 0.82f, 0.24f, visualAlpha * (0.86f + markerPulse * 0.14f)};
        } else if (clearedPhase) {
            // 通過済みの段階は薄い紫で残す。
            markerColor = {0.72f, 0.44f, 0.92f, visualAlpha * 0.54f};
        } else {
            // これから到達する段階は暗く描く。
            markerColor = {0.22f, 0.10f, 0.34f, visualAlpha * 0.46f};
        }

        updateSprite(crown, showFalseKingPhases,
                     {crown.basePosition.x + barShake,
                      crown.basePosition.y - markerPulse * engine::spriteLayoutScaler::ScaleDesignY(2.5f)},
                     {crown.baseSize.x * markerScale, crown.baseSize.y * markerScale}, markerColor,
                     currentPhase ? std::sin(prismBossHudAnimationTimer_ * 4.2f) * 0.035f : 0.0f);
    }

    // 最後の光点だけHPバーの現在値末端を追い、残りは固定位置で明滅させる。
    for (size_t i = 0; i < prismBossHudGlints_.size(); ++i) {
        HudSpriteState& glint = prismBossHudGlints_[i];
        const float phase =
            prismBossHudAnimationTimer_ * (3.2f + static_cast<float>(i) * 0.17f) + static_cast<float>(i) * 1.31f;
        const float sparkle = std::pow((std::max)(0.0f, std::sin(phase)), 7.0f);
        engine::Vector2 position = glint.basePosition;

        // 最後の光点だけは固定位置を外し、現在表示しているHP帯の末端へ合わせる。
        if (i == prismBossHudGlints_.size() - 1) {
            position.x = fullFillLeft + fullFillWidth * displayedRate;
            position.y = prismBossHudFill_.basePosition.y;
        }

        position.x += barShake;
        const float glintScale = 0.55f + sparkle * 1.15f + (i == prismBossHudGlints_.size() - 1 ? 0.30f : 0.0f);
        const float glintAlpha = visualAlpha * frameReveal * (0.08f + sparkle * 0.92f);
        updateSprite(glint, hudVisible && frameReveal > 0.1f, position,
                     {glint.baseSize.x * glintScale, glint.baseSize.y * glintScale},
                     {glintColor.x, glintColor.y, glintColor.z, glint.baseColor.w * glintAlpha},
                     phase * 0.18f);
    }
}

void GamePlayScene::DrawGameplayHUD() {
    // 残機喪失中は専用演出へ描画を譲り、通常HUDを隠す。
    if (lifeLostState_.IsActive() || lifeLostState_.HoldsBlack()) {
        DrawLifeLostPresentation();
        return;
    }

    // 収集数、スター、ボス表示を先に描き、プレイヤーHPとコピー表示を上に重ねる。
    DrawGameplayHUDSprite(hudLifeIcon_);
    DrawGameplayHUDSprite(hudLifeXIcon_);

    for (auto& digit : hudLifeDigits_) {
        DrawGameplayHUDSprite(digit);
    }

    DrawGameplayHUDSprite(hudCoinIcon_);
    DrawGameplayHUDSprite(hudCoinXIcon_);

    for (auto& digit : hudCoinDigits_) {
        DrawGameplayHUDSprite(digit);
    }

    DrawStageStarHUD();
    DrawBossHud();

    // HPは枠の上へ遅延帯・現在値・光を順に重ねる。
    healthHud_.Draw();
    DrawGameplayHUDSprite(hudCopyStyle_);

    DrawLifeLostPresentation();
}

void GamePlayScene::DrawBossHud() {
    // UpdateBossHudで各Spriteの可視性と色を決め、ここでは重ね順だけ管理する。
    DrawGameplayHUDSprite(prismBossHudGlow_);
    DrawGameplayHUDSprite(prismBossHudBack_);
    DrawGameplayHUDSprite(prismBossHudTrack_);

    // 遅延ダメージ帯の上に現在HPを置き、光と枠で輪郭を作る。
    DrawGameplayHUDSprite(prismBossHudDamageFill_);
    DrawGameplayHUDSprite(prismBossHudFill_);
    DrawGameplayHUDSprite(prismBossHudHighlight_);
    DrawGameplayHUDSprite(prismBossHudFrameTop_);
    DrawGameplayHUDSprite(prismBossHudFrameBottom_);
    DrawGameplayHUDSprite(prismBossHudShardLeft_);
    DrawGameplayHUDSprite(prismBossHudShardRight_);
    DrawGameplayHUDSprite(prismBossHudName_);

    // 偽王専用の段階表示は、共通の名前・HPバーより前面に置く。
    for (const HudSpriteState& divider : falseKingBossHudPhaseDividers_) {
        DrawGameplayHUDSprite(divider);
    }

    for (const HudSpriteState& crown : falseKingBossHudPhaseCrowns_) {
        DrawGameplayHUDSprite(crown);
    }


    // 光点はすべての表示部品の最後に描き、ゲージ末端も隠れないようにする。
    for (const HudSpriteState& glint : prismBossHudGlints_) {
        DrawGameplayHUDSprite(glint);
    }
}

void GamePlayScene::DrawStageStarHUD() {
    // 取得済みの星と飛行演出を同じHUD層へ描く。
    for (const auto& slot : hudStageStarSlots_) {
        DrawGameplayHUDSprite(slot);
    }

    for (const auto& particle : hudStageStarFlyParticles_) {
        // 飛行粒子の描画用Spriteがあれば描く。
        if (particle.sprite) {
            particle.sprite->Draw();
        }
    }
}
