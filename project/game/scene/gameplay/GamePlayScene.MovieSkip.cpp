#define NOMINMAX
#include "game/scene/gameplay/GamePlayScene.h"
#include "game/actor/gimmick/stage/GimmickStageGate.h"
#include "game/actor/gimmick/trigger/GimmickArenaEncounter.h"
#include "game/actor/enemy/boss/false_king/EnemyFalseKingSlime.h"
#include "SceneManager.h"
#include "Fade.h"

bool GamePlayScene::CanSkipMovie() const {
    // エディター停止中や時刻指定のプレビューでは再生器の操作を奪わない。
    if (!movieSkip_ || !engine::SceneManager::GetInstance()->IsPlaying() || engine::SceneManager::GetInstance()->IsTransitioning() ||
        crownMoviePreview_.active || goalEditorPreviewMode_)
        return false;
    // フェードはUIの後に描くため、画面の覆いが外れてから表示と入力を同時に有効にする。
    const auto fade = engine::Fade::GetInstance()->GetStatus();
    if (fade != engine::Fade::Status::kNone && fade != engine::Fade::Status::kFinished) {
        return false;
    }

    // 結果が出た後はスキップ確認を重ねず、既存の結果UIに入力を渡す。
    const bool goalMovie = isGoal_ && !goalResultRevealed_ &&
        goalPresentationState_ != GoalPresentationState::kReturning && GetGoalPresentationTime() < GetGoalRewardReadyTime();
    return exitGateMovieActive_ || stageEntryPresentationActive_ || arenaBossIntroActive_ || arenaBossRewardActive_ ||
           crownDefeat_.active || crownFinale_.active || sealBarrageMovie_.active || goalMovie;
}

bool GamePlayScene::UpdateMovieSkip() {
    const bool available = CanSkipMovie();
    // シーンの再生停止などで対象を失ったら、確認画面も閉じる。
    if (!available || !inputManager_) {
        // この更新で入力を受け付けなくなったとき、前フレームの確認を残さない。
        if (movieSkip_) {
            movieSkip_->Close();
        }
        return false;
    }

    const auto result = movieSkip_->Update(*inputManager_, GetDebugEditor());
    // 開く・取消・決定のいずれも、そのフレームの戦闘操作へ流さない。
    if (result == SkipConfirmationOverlay::Result::kConfirmed) {
        movieSkip_->Close();
        CompleteSkippedMovie();
    }
    return result != SkipConfirmationOverlay::Result::kPass;
}

void GamePlayScene::FixedUpdate(float fixedDeltaTime) {
    // 確認中は衝突や移動も停止し、取消で同じ場面から続行する。
    if (movieSkip_ && movieSkip_->IsOpen()) return;
    engine::BaseScene::FixedUpdate(fixedDeltaTime);
}

void GamePlayScene::CompleteSkippedMovie() {
    // 帰還ゲートは接触したゲート自身に、通常と同じ行き先を決めてもらう。
    if (exitGateMovieActive_) {
        for (const auto& object : GetObjects()) {
            // 進行中のゲートだけが遷移先を保持している。
            if (auto* gate = dynamic_cast<GimmickStageGate*>(object.get()); gate && gate->IsEntryPresentationActive()) {
                gate->SkipSceneEntry();
                break;
            }
        }
        exitGateMovieActive_ = false;
    // 入場の終了処理がプレイヤーをゲートの外へ置き、衝突と操作を復元する。
    } else if (stageEntryPresentationActive_) {
        FinishStageEntryPresentation();
    // 封鎖中の遭遇を戦闘へ移す合図だけを補い、途中の音や粒子をまとめて発火させない。
    } else if (arenaBossIntroActive_) {
        const auto* sequence = arenaBossIntroPlayer_.GetSequence();
        for (const auto& marker : sequence->signals) {
            // 通常再生時の戦闘開始だけを補う。音・粒子の節目は対象外。
            if (marker.enabled && marker.signal == "arena.activate_boss") {
                // 実際に遭遇エリアを指している時だけ、戦闘を開始する。
                if (auto* encounter = dynamic_cast<GimmickArenaEncounter*>(arenaBossIntroPlayer_.ResolveBinding(marker.binding))) {
                    encounter->ActivateBossFromTimeline();
                }
            }
        }
        arenaBossIntroPlayer_.SetTime(arenaBossIntroPlayer_.GetDuration(), false);
        auto* king = dynamic_cast<EnemyFalseKingSlime*>(arenaBossIntroBoss_);
        FinishArenaBossIntro();
        // トラックの姿勢復元後に戦闘用の材質・当たり判定を設定する。
        if (king) king->CompleteSkippedAppearance();
    // 報酬出現後のカメラと操作は通常の終了処理に任せる。
    } else if (arenaBossRewardActive_) {
        FinishArenaBossDefeatReward();
    // 継承の最終姿勢は能力付与・床の崩落も確定してから最終闘技場へ渡す。
    } else if (crownFinale_.active) {
        UpdateCrownFinale(0.0f, crownFinale_.duration);
    // 最後の配置キーで王冠を着地させ、通常終了の取得判定を有効にする。
    } else if (crownDefeat_.active) {
        crownDefeatVfxPlayer_.SetTime(crownDefeatVfxPlayer_.GetDuration(), false);
        player_->SetMoveYaw(crownDefeat_.victoryYaw);
        player_->UpdateWorldMatrix(true);
        FinishCrownDefeat();
    // 封印公開・槍雨は視点だけを戻し、ダメージと制限時間はボスの時計に任せる。
    } else if (sealBarrageMovie_.active) {
        FinishSealBarrageMovie();
    // 保存と帰還は既存のゴール処理へ残し、この入力では結果表示まで進める。
    } else if (isGoal_) {
        // 再生中の素材だけ終端へ送る。間の通知を再実行せず、結果を出す。
        if (goalCinematicPlayer_.IsPlaying()) {
            goalCinematicPlayer_.SetTime(goalCinematicPlayer_.GetDuration(), false);
        }
        goalResultRevealed_ = true;
        goalPresentationState_ = GoalPresentationState::kReadyToReturn;
        UpdateGoalPresentationOverlay();
    }
}
