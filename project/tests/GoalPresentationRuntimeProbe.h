#pragma once
#include <cstdint>
#ifdef USE_IMGUI
#include "game/scene/gameplay/GamePlayScene.h"
#include "game/system/progress/StageManager.h"
#include "game/system/rules/EventManager.h"
#include "game/system/progress/GameDataManager.h"
#include "game/system/scene/SceneGameplayAccess.h"
#include "tests/GateEntryRuntimeProbe.h"
#include "MeshEffectManager.h"
#include "GpuParticleManager.h"
#include "SceneManager.h"
#include "WinApp.h"
#include "CollisionManager.h"
#include "CollisionConfig.h"
#include <fstream>
#include <stdexcept>

// 専用worktreeの明示起動で、実モデル・実カメラ・GPU描画とプレビュー復元を検証する。
namespace goalPresentationRuntimeProbe {
inline bool Enabled() { return GetEnvironmentVariableA("CG2_GOAL_PRESENTATION_TEST",nullptr,0)>0; }
/// <summary>通常ゴールのプレビューを開始・停止し、検証用にカメラ、経過時間、王冠を取得する。</summary>
struct Access {
    // 同じ素材のまま接触ペアを入れ替え、通常再生や別の通知へ対象が漏れないかを調べる。
    static bool CheckContactRouting(GamePlayScene* scene, engine::Object3D* first, engine::Object3D* second) {
        engine::CinematicSequence sequence;
        engine::CinematicPlayer player;
        player.Initialize(scene->GetSceneManager());
        player.SetSequence(&sequence);
        const engine::BaseScene::ContactScope outer(scene, first, second);
        player.Play();
        // 既定の素材は接触中でもシーン配置の指定を尊重する。
        if (player.ResolveBinding({"$Gate", -1})) return false;
        sequence.useContactSubjects = true;
        {
            const engine::BaseScene::ContactScope inner(scene, second, first);
            player.Play();
        }
        // 内側の通知が終了したあとも、その再生では開始時のペアを保つ。
        if (player.ResolveBinding({"$Actor", -1}) != second || player.ResolveBinding({"$Gate", -1}) != first) return false;
        player.Play();
        // 再生し直すと、復帰した外側の接触に切り替わる。
        if (player.ResolveBinding({"$Gate", -1}) != second) return false;
        player.Stop(true);
        return !player.ResolveBinding({"$Gate", -1});
    }
    // 待機を30秒経過させても本編の時計は停止し、別のイベントで本編へ移らないことを確認する。
    static bool CheckStandby(GamePlayScene* game, engine::Object3D* crown) {
        auto& player = game->goalCinematicPlayer_;
        const auto* sequence = player.GetSequence();
        if (!sequence || !sequence->presentation.standby || sequence->presentation.screenSprites.size() != 4) return false;
        const auto& standby = *sequence->presentation.standby;
        // セーブを書き換えずに同じ配置で金銀を試し、検証前の材質へ戻す。
        const auto color = crown->GetColor();
        const auto texture = crown->GetTexturePath();
        const float metallic = crown->GetMetallic(), roughness = crown->GetRoughness(), emissive = crown->GetEmissive();
        const bool environment = crown->GetEnableEnvMap();
        player.ApplyStandbyMaterial(*crown, false);
        const bool gold = std::abs(crown->GetColor().y - 0.78f) < 0.001f;
        player.ApplyStandbyMaterial(*crown, true);
        const bool silver = !crown->GetEnableEnvMap() && std::abs(crown->GetMetallic() - 0.38f) < 0.001f;
        crown->SetColor(color); crown->SetTexture(texture); crown->SetMetallic(metallic);
        crown->SetRoughness(roughness); crown->SetEmissive(emissive); crown->SetEnableEnvMap(environment);
        if (!gold || !silver) return false;
        const float before = player.GetStandbyState().time;
        const float y = crown->GetTranslate().y;
        const float yaw = crown->GetRotation().y;
        engine::TimerView unrelated;
        if (player.Trigger("other", unrelated)) return false;
        player.Update(30.0f);
        const float bob = standby.bob * (std::sin((before+30.0f)*standby.angularSpeed) - std::sin(before*standby.angularSpeed));
        return !player.IsPlaying() && player.GetCurrentTime() == 0 &&
               std::abs(crown->GetTranslate().y - y - bob) < 0.001f &&
               std::abs(crown->GetRotation().y - yaw - 30.0f*standby.yawSpeed) < 0.001f;
    }
    static void Begin(GamePlayScene* game, Player* actor, engine::Object3D* crown, bool dispatchContact) {
        // 1面ではEditorの入口、2面では実ゲームと同じイベント購読から再生を始める。
        if (!dispatchContact) {
            game->StartGoalPresentationPreview();
            return;
        }
        // 保存だけを抑止し、本物のGameRuleによる接触の受理と対象の引き継ぎを検証する。
        game->goalEditorPreviewMode_ = true;
        EventManager::GetInstance()->Dispatch(PlayerHitEvent{actor, crown});
        game->goalSavePerformed_ = true;
    }
    // 実ステージの再生が視点トラックを読めたか調べる。
    static void LogPlaybackFailure(GamePlayScene* game, std::ostream& log) {
        if (game->goalCinematicPlayer_.IsPlaying()) return;
        log << "Sequence loaded: " << (game->goalCinematicPlayer_.GetSequence() != nullptr) << std::endl;
        for (const auto& issue : game->goalCinematicPlayer_.ValidateBindings()) log << issue << std::endl;
    }
    static bool HasView(GamePlayScene* game) { return game->goalCinematicPlayer_.GetSequence()->presentation.view.size() == 8; }
    static bool HasJump(GamePlayScene* game) { const auto& tracks = game->goalCinematicPlayer_.GetSequence()->transformTracks; return !tracks.empty() && tracks.back().name == "GoalClearJump" && !tracks.back().keys.empty(); }
    // 旧来の独立した上昇・横移動・下降を、実モデルの参照点で評価した区間と照合する。
    static bool CheckCrownFlight(GamePlayScene* game) {
        const float start = game->goalCinematicPlayer_.GetSequence()->GetSignalTime("goal.crown_move_start");
        const float end = game->goalCinematicPlayer_.GetSequence()->GetSignalTime("goal.crown_land");
        const auto& player = game->goalCinematicPlayer_;
        const float topTime = std::lerp(start, end, 0.68f);
        const auto from = player.SampleObjectPosition("$Gate", start);
        const auto top = player.SampleObjectPosition("$Actor", topTime);
        const auto to = player.SampleObjectPosition("$Gate", end);
        if (!from || !top || !to) return false;
        const auto origin = *from, over = *top, seat = *to;
        const auto ease = [](float x) {
            x = std::clamp(x, 0.0f, 1.0f);
            return x * x * (3.0f - 2.0f * x);
        };
        for (std::int32_t i = 0; i <= 24; ++i) {
            const float move = i / 24.0f;
            auto expected = engine::Math::Lerp(origin, over, ease((move - 0.27f) / 0.41f));
            expected.y = std::lerp(origin.y, over.y, ease(move / 0.36f));
            if (move >= 0.68f) {
                expected = engine::Math::Lerp(over, seat, ease((move - 0.68f) / 0.32f));
            }
            const float time = std::lerp(start, end, move);
            const auto horizontal = game->goalCinematicPlayer_.SampleObjectPosition("$Gate", time);
            const auto vertical = game->goalCinematicPlayer_.SampleObjectPosition("$Actor", time);
            if (!horizontal || !vertical ||
                engine::Math::Length(engine::Vector3{horizontal->x,vertical->y,horizontal->z} - expected) > 0.002f) {
                return false;
            }
        }
        return true;
    }
    // 実際の素材で合図の編集がキー表示と再生の両方向に効くことを照合する。
    static bool CheckJumpBindings(GamePlayScene* game) {
        auto sequence = *game->goalCinematicPlayer_.GetSequence();
        const auto& track = sequence.transformTracks.back();
        const auto* player = game->player_;
        const bool actorsBound =
            game->goalCinematicPlayer_.ResolveBinding(track.binding) == player &&
            game->goalCinematicPlayer_.ResolveBinding({"$Gate", -1}) == game->goalCrownObject_;
        if (!actorsBound || sequence.presentation.viewWorldSpace || track.timingSignals.size() != 5) {
            return false;
        }

        const float originalTime = sequence.GetSignalTime("goal.apex");
        for (auto& signal : sequence.signals) {
            if (signal.signal == "goal.apex") signal.time += 0.05f;
        }
        const float editedTime = originalTime + 0.05f;
        return std::abs(sequence.GetTransformTimelineTime(track, 0.80f) - editedTime) < 0.0001f &&
               std::abs(sequence.GetTransformKeyTime(track, editedTime) - 0.80f) < 0.0001f;
    }
    // JSONを使えない場合と対象を解決できない場合を別々に試し、プレビュー内で記録を守る。
    static bool CheckUnavailableTimeline(GamePlayScene* game, bool missingFile) {
        game->StartGoalPresentationPreview();
        auto invalid = *game->goalCinematicPlayer_.GetSequence();
        if (missingFile) {
            game->goalCinematicPlayer_.Load("Resources/json/scenario/shared/__missing_goal_probe__.json", game->goalTimelineClock_);
        } else {
            invalid.presentation.reference = "$MissingTestTarget";
            game->goalCinematicPlayer_.SetSequence(&invalid);
            // 接触役を正しく供給し、意図的に欠落させた参照だけで失敗することを確認する。
            const engine::BaseScene::ContactScope contact(game, game->player_, game->goalCrownObject_);
            game->goalTimelineClock_ = game->goalCinematicPlayer_.Play();
        }

        const bool skipped = game->UpdateGoalClearIfActive(1.0f / 60.0f) &&
            game->goalPresentationState_ == GamePlayScene::GoalPresentationState::kReadyToReturn &&
            game->goalResultRevealed_ && !game->goalCinematicPlayer_.IsPlaying();
        game->StopGoalPresentationPreview();
        // 失敗ケースが意図的に破棄した所有データを戻し、次の試行を独立させる。
        engine::TimerView unused;
        if (!game->goalCinematicPlayer_.Load("Resources/json/scenario/shared/goal_clear_timeline.json", unused)) return false;
        return skipped;
    }
    // ディレクターと同じSaveで編集結果を書き、同じ実ステージの再生器へ読み直す。
    static bool CheckEditedTimeline(GamePlayScene* game, const std::string& path) {
        game->StartGoalPresentationPreview();
        auto edited = *game->goalCinematicPlayer_.GetSequence();
        auto& placement = edited.presentation.objects.front();
        // 最初の王冠キーとジャンプ頂点の時刻を変え、保存後の再生へ両方が届くか確認する。
        if (placement.name != "CrownPlacement" || placement.motions.empty()) {
            game->StopGoalPresentationPreview();
            return false;
        }
        placement.motions.front().to.rotation.y += 0.4f;
        const float editedApex = edited.GetSignalTime("goal.apex") + 0.05f;
        for (auto& signal : edited.signals) {
            if (signal.signal == "goal.apex") {
                signal.time = editedApex;
            }
        }
        for (auto& signal : edited.signals) {
            if (signal.signal == "goal.title_start") signal.time = 2.71f;
        }
        game->goalCinematicPlayer_.SetTime(0.2f);
        const float originalYaw = game->goalCrownObject_->GetRotation().y;
        const bool loaded = edited.Save(path) && game->goalCinematicPlayer_.Load(path, game->goalTimelineClock_);
        std::error_code fileError;
        std::filesystem::remove(path, fileError);
        bool editApplied = false;
        // 保存した素材を解決できた場合だけ、同じ時刻で実体の姿勢を比べる。
        if (loaded) {
            // 新しく読み込んだ素材にも、本番と同じ入口から今回の接触相手を渡す。
            const engine::BaseScene::ContactScope contact(game, game->player_, game->goalCrownObject_);
            game->goalTimelineClock_ = game->goalCinematicPlayer_.Play();
            if (game->goalCinematicPlayer_.IsPlaying()) {
                game->goalCinematicPlayer_.SetTime(0.2f);
                const auto* sequence = game->goalCinematicPlayer_.GetSequence();
                const auto& jump = sequence->transformTracks.back();
                editApplied = game->goalCinematicPlayer_.ResolveBinding({"$Actor", -1}) == game->player_ &&
                    game->goalCinematicPlayer_.ResolveBinding({"$Gate", -1}) == game->goalCrownObject_ &&
                    sequence->presentation.standby && sequence->presentation.framing &&
                    sequence->presentation.cameraBlendEndSignal == "goal.crown_focus_end" &&
                    sequence->vfxTracks.front().alternateSequenceName == "shared/crown_get_clear_silver_cue" &&
                    sequence->presentation.standby->alternateMaterial.environment == 0 &&
                    sequence->presentation.screenSprites.size() == edited.presentation.screenSprites.size() &&
                    sequence->presentation.screenSprites.back().rect == edited.presentation.screenSprites.back().rect &&
                    std::abs(game->goalCrownObject_->GetRotation().y - originalYaw) > 0.1f &&
                    std::abs(sequence->GetTransformTimelineTime(jump, 0.80f) - editedApex) < 0.0001f &&
                    std::abs(game->GetGoalResultTitleStartTime() - 2.71f) < 0.0001f &&
                    std::abs(game->goalTimelineClock_.Elapsed() - 0.2f) < 0.0001f;
            }
        }
        game->StopGoalPresentationPreview();
        return editApplied;
    }
    // 撃破完了から結果へ直接入るときは、専用の結果カメラから勝利カットの視点へ戻す。
    static bool CheckDefeatResultCamera(GamePlayScene* game) {
        auto* cameras = engine::CameraManager::GetInstance();
        auto* original = cameras->GetActiveCameraOverride();
        auto* post = engine::PostEffect::GetInstance()->GetParams();
        const float originalBars = post->cinemaBarHeight;
        game->goalCameraRestoreOverride_ = original;
        game->goalDefeatResultBars_ = 0.10f;
        game->SetIsGoal(true);
        game->goalTimelineClock_ = game->goalPresentationTimer_.GetView();
        game->goalPresentationTimer_.Seek(game->GetGoalResultTitleStartTime());
        game->SetupGoalPresentationCamera();
        const auto* result = game->goalPresentationCamera_.get();
        const bool framed = result && cameras->GetActiveCamera() == result &&
            std::abs(result->GetFovY() - game->goalPresentationTuning_.resultFov) < 0.001f &&
            std::abs(post->cinemaBarHeight) < 0.001f;
        game->SetIsGoal(false);
        post->cinemaBarHeight = originalBars;
        return framed && cameras->GetActiveCameraOverride() == original;
    }
    static void End(GamePlayScene* game) { game->StopGoalPresentationPreview(); }
    static bool HasSceneOwnedCamera(GamePlayScene* game) { return game->goalPresentationCamera_ != nullptr; }
    static float Time(GamePlayScene* game) { return game->GetGoalPresentationTime(); }
    static float TitleStart(GamePlayScene* game) { return game->GetGoalResultTitleStartTime(); }
    static float Ready(GamePlayScene* game) { return game->GetGoalRewardReadyTime(); }
    static engine::Object3D* Crown(GamePlayScene* game) { return game->FindGoalCrownObject(); }
};
inline void Require(bool value,const char* error) { if (!value) throw std::runtime_error(error); }
inline void CheckFrame(engine::Object3D* object,engine::Camera* camera,float rightEdge) {
    const auto lo=object->GetModel()->GetLocalAabbMin(),hi=object->GetModel()->GetLocalAabbMax();
    for(std::int32_t i=0;i<8;++i) {
        const auto world=engine::Math::Transform({(i&1)?hi.x:lo.x,(i&2)?hi.y:lo.y,(i&4)?hi.z:lo.z},object->GetWorldMatrix());
        const auto view=engine::Math::Transform(world,camera->GetViewMatrix());
        Require(view.z>0.05f,"subject went behind camera");
        const auto ndc=engine::Math::Transform(world,camera->GetViewProjectionMatrix());
        Require(std::isfinite(ndc.x) && std::isfinite(ndc.y),"invalid projection");
        if(!(ndc.x>=-0.90f && ndc.x<=rightEdge && ndc.y>=-0.90f && ndc.y<=0.90f))
            throw std::runtime_error(object->GetName()+" ndc="+std::to_string(ndc.x)+","+std::to_string(ndc.y)+" eye="+std::to_string(camera->GetEye().x)+","+std::to_string(camera->GetEye().y)+","+std::to_string(camera->GetEye().z));
    }
}
inline float FootHeight(Player* p) {
    const auto lo=p->GetModel()->GetLocalAabbMin(),hi=p->GetModel()->GetLocalAabbMax();
    return engine::Math::Transform({(lo.x+hi.x)*0.5f,lo.y,(lo.z+hi.z)*0.5f},p->GetWorldMatrix()).y;
}
inline void AfterDraw(engine::SceneManager* manager,const std::string& path) {
    static std::ofstream log(path,std::ios::trunc);
    static ULONGLONG sStarted=GetTickCount64();
    static std::int32_t sPhase=0,sStage=0,sFrames=0;
    static bool sDone=false,sLanding=false,sRipple=false,sApex=false,sResult=false;
    static std::int32_t sCleared=0;
    static engine::Vector3 sCrownPos{},sCrownScale{},sCrownRotation{},sPlayerPos{},sPlayerRotation{};
    static engine::Camera* sOriginalCamera=nullptr;
    static engine::Camera* sPlaybackCamera=nullptr;
    static std::string idle1,sIdle2;
    static float sSettledFoot=0,sBaseRoughness=0,sBaseEnvIntensity=0;
    static bool sBaseEnvMap=false,sFootCaptured=false;
    if(sDone || !manager)return;
    auto finish=[&](const std::string& message){log<<message<<std::endl;sDone=true;engine::WinApp::CloseNow();};
    try {
        Require(GetTickCount64()-sStarted<360000,"goal presentation test timeout");
        if(manager->IsTransitioning())return;
        if(sPhase==0) {
            StageManager::GetInstance()->SetCurrentStageById(sStage==0?"stage1":"stage2");
            manager->ChangeScene("GAMEPLAY");sPhase=1;sFrames=0;return;
        }
        auto* game=dynamic_cast<GamePlayScene*>(manager->GetCurrentScene());
        if(!game)return;
        auto* player=GetScenePlayer(game);auto* crown=Access::Crown(game);
        if(sPhase==1) {
            if(++sFrames<5 || !player || !player->IsControlActive() || player->IsCinematicLocked())return;
            Require(player && crown && player->GetModel() && crown->GetModel(),"missing goal scene models");
            Require(Access::CheckContactRouting(game, player, crown), "cinematic contact routing failed");
            Require(Access::CheckStandby(game,crown),"standby did not loop independently of acquisition time");
            sCrownPos=crown->GetTranslate();sCrownScale=crown->GetScale();sCrownRotation=crown->GetRotation();
            idle1=crown->GetMeshEffect1Name();sIdle2=crown->GetMeshEffect2Name();
            sBaseRoughness=crown->GetRoughness();sBaseEnvIntensity=crown->GetEnvIntensity();sBaseEnvMap=crown->GetEnableEnvMap();
            sOriginalCamera=engine::CameraManager::GetInstance()->GetActiveCameraOverride();
            // 空中取得を再現し、配置サイズ1と2.8の両方を実アセットで通す。
            auto toward=player->GetWorldPosition()-crown->GetWorldPosition();toward.y=0;
            toward=engine::Math::Length(toward)>0.01f?engine::Math::Normalize(toward):engine::Vector3{-1,0,0};
            auto pickupPosition=crown->GetWorldPosition()+toward*2.0f;
            engine::PhysicsQueryFilter filter;filter.mask=engine::collisionCategories::Get("ground");filter.ignoredObject=player;
            const auto floor=engine::CollisionManager::GetInstance()->Raycast(pickupPosition+engine::Vector3{0,12,0},{0,-1,0},60.0f,filter);
            Require(floor.isHit,"no floor below crown approach");
            pickupPosition.y=floor.hitPoint.y-player->GetModel()->GetLocalAabbMin().y*player->GetScale().y+(sStage == 0 ? 0.0f : 2.5f);
            player->SetTranslate(pickupPosition);player->SetVelocity({0,-5,0});player->UpdateWorldMatrix(true);
            sPlayerPos=player->GetTranslate();sPlayerRotation=player->GetRotation();
            sCleared=GameDataManager::GetInstance()->GetClearedStageCount();
            Access::Begin(game, player, crown, sStage == 1);Require(game->IsGoal(),"goal did not start");
            Require(!game->GetActiveContact(), "contact leaked after dispatch");
            Require(Access::Time(game) == 0.0f, "acquisition inherited standby time");
            sPlaybackCamera = engine::CameraManager::GetInstance()->GetActiveCameraOverride();
            Access::LogPlaybackFailure(game, log);
            Require(sPlaybackCamera && sPlaybackCamera != sOriginalCamera && !Access::HasSceneOwnedCamera(game),
                    "normal goal did not use a single player-owned camera");
            log<<"START stage="<<sStage+1<<" authoredCrownScale="<<sCrownScale.x<<std::endl;
            sPhase=2;sFrames=0;sLanding=sRipple=sApex=sResult=false;return;
        }
        if(sPhase==2) {
            const float t=Access::Time(game);
            auto* camera=engine::CameraManager::GetInstance()->GetActiveCamera();
            Require(camera && player && crown,"presentation lost actors or camera");
            Require(camera == sPlaybackCamera, "presentation camera changed before leaving the result screen");

            if(t>0.05f) {
                CheckFrame(player,camera,t>=Access::TitleStart(game)?0.15f:0.90f);
                CheckFrame(crown,camera,t>=Access::TitleStart(game)?0.15f:0.90f);
            }
            if(t>1.0f) Require(crown->GetMeshEffect1Name().empty() && crown->GetMeshEffect2Name().empty(),"idle crown effects were left running");
            if(t>=1.1f && !sFootCaptured) { sSettledFoot=FootHeight(player);sFootCaptured=true; }
            if(t>=2.35f && !sLanding) {
                gateEntryRuntimeProbe::Capture(path+".stage"+std::to_string(sStage+1)+".wear.png");sLanding=true;
                log<<"PASS crown moved and idle effects stopped"<<std::endl;
            }
            // 着地画像の寿命内に、足元の波紋と胴のきらめきが重なるフレームを記録する。
            if (t >= 2.68f && !sRipple) {
                gateEntryRuntimeProbe::Capture(path+".stage"+std::to_string(sStage+1)+".ripple.png");
                sRipple=true;
            }
            if(t>=3.08f && !sApex) {
                gateEntryRuntimeProbe::Capture(path+".stage"+std::to_string(sStage+1)+".jump.png");sApex=true;
            }
            if(t>=4.3f && !sResult) {
                Require(std::abs(FootHeight(player)-sSettledFoot)<0.10f,"result pose did not settle on the ground");
                const auto bodySize=player->GetModel()->GetLocalAabbMax()-player->GetModel()->GetLocalAabbMin();
                const auto crownSize=crown->GetModel()->GetLocalAabbMax()-crown->GetModel()->GetLocalAabbMin();
                const float ratio=crownSize.x*std::abs(crown->GetScale().x)/(bodySize.x*std::abs(player->GetScale().x));
                Require(ratio>0.65f && ratio<0.98f,"worn crown size did not match player");
                gateEntryRuntimeProbe::Capture(path+".stage"+std::to_string(sStage+1)+".result.png");sResult=true;
                log<<"PASS wearRatio="<<ratio<<" foot="<<FootHeight(player)<<" screen bounds fit with UI"<<std::endl;
            }
            if(t>=Access::Ready(game)+0.36f) {
                Require(sLanding && sApex && sResult,"key poses were not rendered");
                Access::End(game);
                Require(!game->IsGoal() && !player->IsCinematicLocked(),"preview retained cinematic state");
                Require(engine::Math::Length(crown->GetTranslate()-sCrownPos)<0.001f && engine::Math::Length(crown->GetScale()-sCrownScale)<0.001f,"crown pose was not restored");
                Require(engine::Math::Length(player->GetTranslate()-sPlayerPos)<0.001f,"player position was not restored");
                Require(crown->GetMeshEffect1Name()==idle1 && crown->GetMeshEffect2Name()==sIdle2,"idle effects were not restored");
                Require(crown->GetEnableEnvMap()==sBaseEnvMap && std::abs(crown->GetRoughness()-sBaseRoughness)<0.001f && std::abs(crown->GetEnvIntensity()-sBaseEnvIntensity)<0.001f,"crown material was not restored");
                Require(engine::CameraManager::GetInstance()->GetActiveCameraOverride()==sOriginalCamera,"camera was not restored");
                Require(GameDataManager::GetInstance()->GetClearedStageCount()==sCleared,"preview changed progress");
                Require(Access::CheckUnavailableTimeline(game, sStage == 0), "timeline failure blocked the result screen");
                Require(GameDataManager::GetInstance()->GetClearedStageCount()==sCleared, "fallback preview changed progress");
                Require(Access::CheckEditedTimeline(game, path + ".edited.json"), "saved edits did not reach live playback");
                log << "PASS saved crown and jump edits, shared clock after seek" << std::endl;
                Require(Access::CheckDefeatResultCamera(game), "defeat result camera did not frame or restore");
                log << "PASS defeat result camera framing and restoration" << std::endl;
                log << "PASS results without timeline: " << (sStage == 0 ? "missing file" : "unresolved binding") << std::endl;
                log<<"PASS restore and progress stage="<<sStage+1<<std::endl;
                if(++sStage==2){finish("PASS: goal clear crown fit, airborne pickup, safe camera, VFX lifecycle, stable result and preview restoration");return;}
                sSettledFoot=0;sFootCaptured=false;sPhase=0;return;
            }
            // 本編と同じ実更新・描画で次のフレームを待つ。
        }
    } catch(const std::exception& error) { gateEntryRuntimeProbe::Capture(path+".failed.png"); finish(std::string("FAIL: ")+error.what()); }
}
}
#endif
