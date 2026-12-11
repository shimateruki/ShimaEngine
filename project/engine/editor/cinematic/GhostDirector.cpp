#include <cstdint>
#include "engine/animation/cinematic/CinematicAssetPath.h"
#define NOMINMAX
#include "engine/editor/cinematic/GhostDirector.h"

#include "AnimationInterpolation.h"
#include "BaseScene.h"
#include "DebugConsole.h"
#include "DebugEditor.h"
#include "EditorManager.h"
#include "engine/editor/core/history/EditorTransactionManager.h"
#include "EditorCommandRegistry.h"
#include "VfxSequencerEditor.h"
#include "GhostRecorder.h"
#include "IconsFontAwesome5.h"
#include "Object3D.h"
#include "SceneManager.h"
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

namespace {
constexpr const char* kScenarioDirectory = "Resources/json/scenario/";
constexpr const char* kAnimationDirectory = "Resources/json/animation/";
constexpr const char* kVfxDirectory = "Resources/json/vfx_sequence/";
constexpr const char* kTimelineVfxPayload = "CINEMATIC_VFX_SEQUENCE";

void AddDebugLog(const std::string& text) {
    // デバッグ表示が使えない環境でも演出処理自体は続ける。
    if (engine::DebugConsole::GetInstance()) {
        engine::DebugConsole::GetInstance()->AddLog(text);
    }
}

std::string BuildTrackName(engine::Object3D* object) {
    // 対象名が未設定のトラックにも編集画面で読める仮名を付ける。
    if (!object || object->GetName().empty()) {
        return "Transform Track";
    }

    return object->GetName();
}

engine::Vector3 SubtractVector3(const engine::Vector3& a, const engine::Vector3& b) {
    // 相対キーへ変換するため各軸の差分を取る。
    return a - b;
}

engine::Vector3 AddVector3(const engine::Vector3& a, const engine::Vector3& b) {
    // 基準姿勢へ相対キーの移動量を戻す。
    return a + b;
}

engine::Vector3 DivideScale(const engine::Vector3& value, const engine::Vector3& base) {
    // 基準スケールがゼロに近い軸は倍率1として扱い、キー記録時のゼロ除算を防ぐ。
    constexpr float kEpsilon = 0.00001f;
    return {std::abs(base.x) > kEpsilon ? value.x / base.x : 1.0f, std::abs(base.y) > kEpsilon ? value.y / base.y : 1.0f,
            std::abs(base.z) > kEpsilon ? value.z / base.z : 1.0f};
}

engine::Vector3 MultiplyScale(const engine::Vector3& value, const engine::Vector3& base) {
    // 保存した相対倍率をプレビュー対象の元スケールへ戻す。
    return {value.x * base.x, value.y * base.y, value.z * base.z};
}

} // namespace

// シネマティックの編集UIとプレビューを管理します。実シーンへの適用と制作空間の仮モデルを分けて扱います。

namespace engine {

void GhostDirector::Initialize(engine::SceneManager* sceneManager, DebugEditor* editor) {
    // 再生器へ現在シーンから対象を探す解決関数を渡し、編集選択を初期化する。
    sceneManager_ = sceneManager;
    editor_ = editor;
    ResetTimelineInteraction();
    sequence_.Clear();
    sequence_.name = "boss_attack_1";
    CaptureSavedDocument();
    player_.Initialize(sceneManager_);
    player_.SetAlternateVfxCondition([this] { return standbyAlternate_; });
    player_.SetBindingResolver([this](const CinematicObjectBinding& binding) { return ResolveTrackTarget(binding); });
    player_.SetSequence(&sequence_);
    currentScrubTime_ = 0.0f;
    selectedTrackKind_ = 0;
    selectedTrackIndex_ = -1;
    selectedKeyIndex_ = -1;
}

void GhostDirector::BeginStandbyPreview() {
    if (!studioEnabled_ || !sequence_.presentation.standby) return;
    player_.Stop(true);
    auto* subject = ResolveTrackTarget({sequence_.presentation.standby->subject,-1});
    // 名前を直接入力した場合も、実ステージのObjectの姿勢は変更しない。
    if (!subject || (subject != FindStudioObject(0) && subject != FindStudioObject(1))) return;
    standbyPreview_ = subject;
    standbyPosition_ = subject->GetTranslate();
    standbyRotation_ = subject->GetRotation();
    standbyEmissive_ = subject->GetEmissive();
    standbyColor_ = subject->GetColor();
    standbyMetallic_ = subject->GetMetallic();
    standbyRoughness_ = subject->GetRoughness();
    standbyTexture_ = subject->GetTexturePath();
    standbyEnvMap_ = subject->GetEnableEnvMap();
    player_.ApplyStandbyMaterial(*subject, standbyAlternate_);
    standbyState_ = {};
}

void GhostDirector::StopStandbyPreview() {
    if (!standbyPreview_) return;
    // 本編が確保した姿勢を先に外し、その後に待機開始前のモデルへ戻す。
    if (standbyTriggered_) player_.Stop(sceneManager_ && sceneManager_->GetCurrentScene() == studioScene_);
    standbyTriggered_ = false;
    // 制作シーンと仮モデルが生存している間のみ、開始前の配置と発光を復元する。
    if (sceneManager_ && sceneManager_->GetCurrentScene() == studioScene_ &&
        (FindStudioObject(0) == standbyPreview_ || FindStudioObject(1) == standbyPreview_)) {
        standbyPreview_->SetTranslate(standbyPosition_);
        standbyPreview_->SetRotation(standbyRotation_);
        standbyPreview_->SetColor(standbyColor_);
        standbyPreview_->SetMetallic(standbyMetallic_);
        standbyPreview_->SetRoughness(standbyRoughness_);
        standbyPreview_->SetTexture(standbyTexture_);
        standbyPreview_->SetEnableEnvMap(standbyEnvMap_);
        standbyPreview_->SetEmissive(standbyEmissive_);
        standbyPreview_->UpdateWorldMatrix(true);
    }
    standbyPreview_ = nullptr;
}

void GhostDirector::Update(float deltaTime) {
    // 制作空間を離れたら仮配置を終了し、再生中だけタイムラインの表示時刻を追従させる。
    // 仮空間を開いていて管理の消失・ゲームの開始・シーン変更が起きた場合は、仮配置を閉じる。
    if (studioEnabled_ &&
        (!sceneManager_ || sceneManager_->IsPlaying() || sceneManager_->GetCurrentScene() != studioScene_))
        EndStudio();
    if (standbyPreview_) {
        // 素材の切替や仮モデルの破棄を検出したら待機プレビューを終了する。
        if (EditorManager::GetInstance()->GetSelectedObject() != this || !sequence_.presentation.standby || !studioEnabled_ ||
            (standbyPreview_ != FindStudioObject(0) && standbyPreview_ != FindStudioObject(1))) StopStandbyPreview();
        else if (!standbyTriggered_) player_.UpdateStandby(deltaTime, std::span(&standbyPreview_,1),
            ResolveTrackTarget({sequence_.presentation.standby->observer,-1}), standbyAlternate_, standbyState_);
    }
    const bool wasPlaying = player_.IsPlaying();
    player_.Update(deltaTime);

    // 末尾に到達したフレームは更新後に再生が止まっていても、最後の再生時刻を画面へ反映する。
    if (wasPlaying || player_.IsPlaying()) {
        currentScrubTime_ = player_.GetCurrentTime();
    }
}

void GhostDirector::DrawInspectorContents() {
    // 保存・読込とトラック種別ごとの編集欄をまとめ、一覧選択だけではデータを置き換えない。
#ifdef USE_IMGUI
    DrawPresentationEditor();
    ImGui::TextUnformatted("素材とタイミングを編集");

    DrawScenarioFiles();

    // ファイル操作からトラック編集へ移り、選択した種類の編集欄だけを表示します。
    const char* trackTypes[] = {"移動", "VFX", "カメラ", "身体・動作", "音", "Signal（上級）"};
    ImGui::Combo("編集する種類", &selectedTrackKind_, trackTypes, IM_ARRAYSIZE(trackTypes));

    // 移動トラックの選択画面では、仮空間の既定の役を追加するか、実シーンの現在選択を追加する。
    if (selectedTrackKind_ == 0) {
        if (studioEnabled_) {
            if (ImGui::Button("演出対象の移動を追加"))
                AddTransformTrack(FindStudioObject(0));
            if (ImGui::Button("基準オブジェクトの移動を追加"))
                AddTransformTrack(FindStudioObject(1));
            if (ImGui::Button("演出カメラの移動を追加"))
                AddTransformTrack(FindStudioObject(2));
        } else if (ImGui::Button(ICON_FA_PLUS_CIRCLE " 選択Objectをトラックへ追加", ImVec2(-1.0f, 0.0f))) {
            AddSelectedObjectsAsTracks();
        }

        DrawTransformTrackEditor();
    }

    // 一覧で選んだ種類に合わせて、VFX・カット・アニメーション・音・外部通知の専用欄を開く。
    if (selectedTrackKind_ == 1) {
        DrawVfxTrackEditor();
    }

    if (selectedTrackKind_ == 2) {
        DrawCameraShotEditor();
    }

    if (selectedTrackKind_ == 3) {
        DrawAnimationWorkbench();
    }

    if (selectedTrackKind_ == 4) {
        DrawAudioClipEditor();
    }

    if (selectedTrackKind_ == 5) {
        DrawSignalEditor();
    }

#endif
}

void GhostDirector::DrawAuthoringGuide() {
    // 制作手順とゲーム側への接続条件を編集画面内で確認できるようにする。
#ifdef USE_IMGUI
    if (ImGui::CollapsingHeader("制作の流れ・接続チェック", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped("1. シーン上の対象を各トラックへ割り当てる → 2. 開始時刻・長さを編集 → 3. "
                           "大きいタイムラインで再生 → 4. 停止・姿勢復元して保存");
        ImGui::TextWrapped(
            "VFXシーケンサーは演出素材の組み合わせ、ここはキャラクター・カメラ・音を合わせる全体演出です。");
        ImGui::Text("移動 %d / カメラ %d / 動作 %d / VFX %d / 音 %d",
                    static_cast<std::int32_t>(sequence_.transformTracks.size()), static_cast<std::int32_t>(sequence_.cameraShots.size()),
                    static_cast<std::int32_t>(sequence_.animationClips.size()), static_cast<std::int32_t>(sequence_.vfxTracks.size()),
                    static_cast<std::int32_t>(sequence_.audioClips.size()));
        ImGui::TextWrapped("相対Transformは対象自身の開始姿勢基準、共通ゲート基準はゲートの位置・水平角度基準です。テン"
                           "プレートはゲームの入口処理には適用されません。");
        // 設定チェックを展開した場合にだけ、現在のシーケンスと対象を検査する。
        if (ImGui::TreeNode("設定チェック（再生結果の保証ではありません）")) {
            std::int32_t warnings = 0;
            auto warn = [&](const std::string& text) {
                ++warnings;
                ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.25f, 1.0f), "!");
                ImGui::SameLine();
                ImGui::TextWrapped("%s", text.c_str());
            };

            // Runtimeと同じ対象解決・必須キー検証をEditorにも表示する。
            for (const auto& issue : player_.ValidateBindings()) {
                warn(issue);
            }

            auto checkTarget = [&](const std::string& name, const CinematicObjectBinding& binding) {
                if (!ResolveTrackTarget(binding)) {
                    warn(name + ": 対象が見つかりません。対象リストから割り当ててください。");
                }
            };

            for (const auto& track : sequence_.transformTracks) {
                // 無効またはミュートした移動は検査から除き、基準相対の移動で基準自身を動かす設定を確認する。
                if (!track.enabled || track.muted)
                    continue;
                if (track.anchorRelative) {
                    auto* origin = ResolveTrackTarget(sequence_.anchor);
                    if (origin && FindTransformTrack(origin) >= 0)
                        warn(track.name + ": 共通ゲート自身に移動トラックがあります。基準は再生開始時に固定されます。");
                }
            }

            for (const auto& clip : sequence_.animationClips) {
                // 再生対象のクリップについて、名前・正の倍率・対応する駆動方式を確認する。
                if (!clip.enabled || clip.muted)
                    continue;
                checkTarget(clip.name, clip.binding);
                if (clip.clipName.empty())
                    warn(clip.name + ": Animation / State が未設定です。");
                if (clip.playbackSpeed <= 0.0f)
                    warn(clip.name + ": 再生速度が0です。動きません。");
                if (!clip.driver.empty() && clip.driver != "Animator" && clip.driver != "Model" &&
                    clip.driver != "Skeletal" && clip.driver != "Body")
                    warn(clip.name + ": 専用Driverはゲーム側の接続が必要です。このエディターではCallback未接続です。");
                std::error_code error;

                // 身体変形方式はクリップの場所を解決して実際に読み込めるか確認する。
                if (clip.driver == "Body") {
                    BodyAnimationClip body;
                    if (!body.Load(BodyAnimationClip::ResolveAssetPath(clip.clipName)))
                        warn(clip.name + ": 身体変形クリップを読み込めません。ファイルとキーを確認してください。");
                }

                if (clip.driver != "Body" && !clip.clipName.empty() &&
                    fs::is_regular_file(fs::path("Resources/json/animation_clip") / (clip.clipName + ".json"), error))
                    warn(clip.name + ": 身体変形クリップと同名です。通常のAnimator "
                                     "Stateとは別物で、名前指定だけでは再生できません。");
            }

            for (const auto& track : sequence_.vfxTracks) {
                // 有効なVFXでは指定対象を解決し、シーケンス素材の有無も調べる。
                if (!track.enabled || track.muted)
                    continue;
                if (!track.binding.targetName.empty() || track.binding.targetEventId >= 0)
                    checkTarget(track.name, track.binding);
                std::error_code error;
                if (track.sequenceName.empty() ||
                    !fs::is_regular_file(fs::path(kVfxDirectory) / fs::path(std::u8string(track.sequenceName.begin(), track.sequenceName.end()) + u8".json"), error))
                    warn(track.name + ": VFXシーケンスが見つかりません。");
            }

            for (const auto& clip : sequence_.audioClips) {
                // 有効な音クリップのIDが空なら警告し、Signalがある場合は外部接続の注意も出す。
                if (clip.enabled && !clip.muted && clip.audioId.empty())
                    warn(clip.name + ": 音声IDが未設定です。");
            }

            if (!sequence_.signals.empty())
                warn("Signal: このエディターにはゲーム固有のSignal処理を接続していません。発火時刻の編集用です。");
            if (warnings == 0)
                ImGui::TextWrapped(
                    "対象・必須項目の簡易チェックで警告はありません。実際の動き・カメラ・音は再生確認してください。");
            ImGui::TreePop();
        }
    }
#endif
}

void GhostDirector::DrawAnchorTemplateEditor() {
    // ゲートなどを基準にした相対演出の雛形を作り、後からキーと素材を調整できるようにする。
#ifdef USE_IMGUI
    // 雛形の欄を開いた場合だけ、ゲート基準・役者・カメラと寸法の入力を出す。
    if (!ImGui::CollapsingHeader("ゲート基準・入口テンプレート（編集用）"))
        return;
    ImGui::TextWrapped("編集モードで使用してください。共通ゲートを差し替えると、基準付き移動・カメラの配置をまとめて変"
                       "更できます。既存のゲーム入口処理・シーン設定は変更しません。");
    bool changed = DrawObjectBindingEditor("共通ゲート / 原点", sequence_.anchor, false, false);
    changed |= ImGui::SliderAngle("進行方向の補正", &sequence_.anchorYawOffset, -180.0f, 180.0f);
    if (changed)
        RefreshPlayer(true);
    DrawObjectBindingEditor("登場する対象", templateActor_, false, false);
    DrawObjectBindingEditor("プレビュー用Camera Object", templateCamera_, true, false);
    ImGui::DragFloat("演出の長さ", &templateDuration_, 0.05f, 0.5f, 30.0f, "%.2f sec", ImGuiSliderFlags_AlwaysClamp);
    ImGui::DragFloat("ゲートから進む距離", &templateDistance_, 0.1f, 0.1f, 50.0f, "%.2f m",
                     ImGuiSliderFlags_AlwaysClamp);
    ImGui::DragFloat("跳び出す高さ", &templateHeight_, 0.1f, 0.0f, 20.0f, "%.2f m", ImGuiSliderFlags_AlwaysClamp);
    // 雛形が既存トラックやカメラ設定と競合しないことを確認してから、追加ボタンを有効にする。
    auto* anchor = ResolveTrackTarget(sequence_.anchor);
    auto* actor = ResolveTrackTarget(templateActor_);
    auto* camera = ResolveTrackTarget(templateCamera_);
    std::string problem;
    // 三つの対象が揃い、互いに別で親を持たず、カメラの型と既存移動の条件も満たす必要がある。
    if (!anchor || !actor || !camera)
        problem = "ゲート・登場対象・カメラを選択してください。";
    else if (anchor == actor || anchor == camera || actor == camera)
        problem = "3つの対象は別々に指定してください。";
    else if (anchor->GetParent() || actor->GetParent() || camera->GetParent())
        problem = "このテンプレートは親を持たないObject用です。";
    else if (!camera->IsCameraObject())
        problem = "カメラObjectを選択してください。";
    else if (FindTransformTrack(actor) >= 0 || FindTransformTrack(camera) >= 0 || FindTransformTrack(anchor) >= 0)
        problem =
            "対象に既存の移動トラックがあります。上書きを避けるため、別の対象または新規シナリオを使用してください。";
    // 対象の確認が済んだ後で、カメラの追従方式・オフセットと既存カットとの競合を調べる。
    if (problem.empty()) {
        const auto& settings = camera->GetSceneCameraSettings();
        if (!settings.enabled || settings.eyeSource != SceneCameraEyeSource::kCameraObject ||
            settings.targetMode != SceneCameraTargetMode::kCameraForward)
            problem = "カメラは有効・Eye=Camera Object・Target=Camera "
                      "Forwardの専用Objectを選んでください。既存設定は自動変更しません。";
        const auto nonzero = [](const engine::Vector3& v) { return std::abs(v.x) + std::abs(v.y) + std::abs(v.z) > 0.0001f; };
        if (nonzero(settings.eyeOffset) || nonzero(settings.targetOffset) ||
            settings.eyeFollowMode != SceneCameraFollowMode::kSnap ||
            settings.targetFollowMode != SceneCameraFollowMode::kSnap)
            problem = "再現性のため、専用カメラのEye/Target "
                      "Offsetは0、追従は完全追従にしてください。設定は自動変更しません。";
        for (const auto& shot : sequence_.cameraShots) {
            if (shot.enabled && !shot.muted)
                problem = "既存のカメラカットがあります。新規シナリオで作成してください。";
        }
    }

    // 検査エラーが残る場合は理由を表示し、現在のシナリオへ雛形を追加させない。
    if (!problem.empty())
        ImGui::TextWrapped("%s", problem.c_str());
    ImGui::BeginDisabled(!problem.empty());

    if (ImGui::Button("入口の移動＋カメラ雛形を追加", ImVec2(-1.0f, 0.0f))) {
        // プレビュー中の姿勢を雛形のスケールとして取り込まない。
        player_.Stop(true);
        CinematicTransformTrack movement, cameraMove;
        movement.name = "入口・登場対象";
        movement.binding = templateActor_;
        movement.anchorRelative = true;
        cameraMove.name = "入口・カメラ";
        cameraMove.binding = templateCamera_;
        cameraMove.anchorRelative = true;

        for (std::int32_t index = 0; index < 4; ++index) {
            // 演出尺の一定割合で役者の跳躍を作り、同じ時刻のカメラを役者の少し上へ向ける。
            const float rates[] = {0.0f, 0.35f, 0.70f, 1.0f};
            const float progress[] = {0.0f, 0.45f, 1.0f, 1.0f};
            CinematicTransformKey key;
            key.time = templateDuration_ * rates[index];
            key.position = {0.0f, index == 1 ? templateHeight_ : 0.0f, templateDistance_ * progress[index]};
            key.scale = actor->GetScale();
            movement.keys.push_back(key);
            CinematicTransformKey view;
            view.time = key.time;
            view.position = {-6.0f + rates[index] * 2.0f, 4.0f, -10.0f + rates[index] * 3.0f};
            const engine::Vector3 focus = key.position + engine::Vector3{0.0f, 1.0f, 0.0f};
            const engine::Vector3 direction = focus - view.position;
            view.rotation = {-std::atan2(direction.y, std::sqrt(direction.x * direction.x + direction.z * direction.z)),
                             std::atan2(direction.x, direction.z), 0.0f};
            view.scale = camera->GetScale();
            cameraMove.keys.push_back(view);
        }

        // 役者とカメラの相対キーを登録し、同じ長さのカットを作って先頭で確認できるようにする。
        sequence_.transformTracks.push_back(movement);
        sequence_.transformTracks.push_back(cameraMove);
        CinematicCameraShot shot;
        shot.name = "入口・プレビューカメラ";
        shot.binding = templateCamera_;
        shot.duration = templateDuration_;
        shot.blendInDuration = 0.0f;
        shot.blendOutDuration = 0.0f;
        sequence_.cameraShots.push_back(shot);
        sequence_.Sort();
        selectedTrackKind_ = 0;
        selectedTrackIndex_ = static_cast<std::int32_t>(sequence_.transformTracks.size()) - 2;
        selectedKeyIndex_ = 0;
        currentScrubTime_ = 0.0f;
        RefreshPlayer(false);
    }

    ImGui::EndDisabled();
    ImGui::TextWrapped("これは入口演出を制作するための雛形です。ゲームの既存演出の完全複製ではありません。追加後は移動"
                       "キー・身体クリップ・VFX・音をタイムラインで調整し、停止で姿勢を戻してシナリオ保存してください。"
                       "基準は再生開始時に固定し、ゲートのスケールや傾きは継承しません。");
#endif
}

void GhostDirector::PlayScenario(bool isLoop) {
    StopStandbyPreview();
    // キーを時刻順に整列してから再生器へ反映し、ループ設定を一回の再生に固定する。
    sequence_.Sort();
    player_.SetSequence(&sequence_);
    isLooping_ = isLoop;
    player_.Play(isLooping_);
    currentScrubTime_ = 0.0f;
    AddDebugLog("Cinematic Director: Play [" + sequence_.name + "]");
}

void GhostDirector::StopScenario() {
    StopStandbyPreview();
    // 停止時は再生器に元の姿勢を復元させ、スクラブ位置も先頭へ戻す。
    player_.Stop(true);
    currentScrubTime_ = 0.0f;
    AddDebugLog("Cinematic Director: Stop");
}

void GhostDirector::DrawPreview(const engine::Matrix4x4& viewProjection, const engine::Vector2& offset, const engine::Vector2& size) {
    // 選択した移動トラックを現在のシーン上へ重ね、基準姿勢と相対キーをワールド座標へ戻して描く。
#ifdef USE_IMGUI
    // 表示許可、現在シーン、選択した有効な移動トラックのすべてがあるときに投影を進める。
    if (!showSelectedTrackPreview_ || !sceneManager_ || !sceneManager_->GetCurrentScene() || selectedTrackKind_ != 0 ||
        selectedTrackIndex_ < 0 || selectedTrackIndex_ >= static_cast<std::int32_t>(sequence_.transformTracks.size())) {
        return;
    }

    const CinematicTransformTrack& track = sequence_.transformTracks[selectedTrackIndex_];
    engine::Object3D* target = ResolveTrackTarget(track.binding);
    ImDrawList* drawList = ImGui::GetForegroundDrawList();
    const ImVec2 clipMin(offset.x, offset.y);
    const ImVec2 clipMax(offset.x + size.x, offset.y + size.y);

    auto drawHeader = [&](const char* detail, ImU32 accentColor) {
        const float panelWidth = std::min(std::max(size.x - 20.0f, 180.0f), 520.0f);
        const ImVec2 panelMin(offset.x + 10.0f, offset.y + 10.0f);
        const ImVec2 panelMax(panelMin.x + panelWidth, panelMin.y + 48.0f);
        drawList->AddRectFilled(panelMin, panelMax, IM_COL32(18, 22, 30, 215), 5.0f);
        drawList->AddRectFilled(panelMin, ImVec2(panelMin.x + 4.0f, panelMax.y), accentColor, 5.0f);
        std::string title = "Selected Track: " + track.name;

        if (track.muted) {
            title += " [MUTE]";
        } else if (!track.enabled) {
            title += " [DISABLED]";
        }

        drawList->AddText(ImVec2(panelMin.x + 12.0f, panelMin.y + 7.0f), IM_COL32(235, 242, 255, 255), title.c_str());
        drawList->AddText(ImVec2(panelMin.x + 12.0f, panelMin.y + 27.0f), IM_COL32(175, 188, 210, 255), detail);
    };

    // 対象を解決できないときは軌跡を描かず、Game View内に原因だけを表示する。
    if (!target) {
        drawList->PushClipRect(clipMin, clipMax, true);
        drawHeader("Target Objectが現在シーンに見つかりません", IM_COL32(235, 80, 80, 255));
        drawList->PopClipRect();
        return;
    }

    // Inline Keyが無い場合だけ、選択中のLegacy PathをGhost Recorderの表示へ渡します。
    if (track.keys.empty()) {
        if (!track.legacyPathFile.empty() && target->GetRecorder()) {
            target->GetRecorder()->SetSceneManager(sceneManager_);

            if (target->GetRecorder()->GetTarget() != target) {
                target->GetRecorder()->SetTarget(target);
            }

            target->GetRecorder()->DrawPreview(viewProjection, offset, size, true);
            drawList->PushClipRect(clipMin, clipMax, true);
            const std::string detail = "Legacy Ghost Path: " + track.legacyPathFile;
            drawHeader(detail.c_str(), IM_COL32(80, 190, 235, 255));
            drawList->PopClipRect();
        } else {
            drawList->PushClipRect(clipMin, clipMax, true);
            drawHeader("移動キーがありません。「現在姿勢をキー登録」で追加できます", IM_COL32(235, 165, 70, 255));
            drawList->PopClipRect();
        }

        return;
    }

    engine::Vector3 basePosition = target->GetTranslate();
    engine::Vector3 baseRotation = target->GetRotation();
    engine::Vector3 baseScale = target->GetScale();
    player_.GetBasePose(target, basePosition, baseRotation, baseScale);

    // 保存したキーを再生時と同じ基準で復元し、親行列を掛ける前の姿勢にする。
    auto resolveLocalPose = [&](const CinematicTransformKey& key) {
        CinematicTransformKey pose = key;

        // 基準相対キーは解決したアンカー位置とヨーを合成し、通常の相対キーには対象の基準姿勢を使う。
        if (track.anchorRelative) {
            engine::Vector3 origin;
            float yaw = 0.0f;

            if (player_.GetAnchorPose(origin, yaw)) {
                pose.position = CinematicAnchorPosition(key.position, origin, yaw);
                pose.rotation.y += yaw;
            }
        } else if (track.relative) {
            pose.position = AddVector3(basePosition, key.position);
            pose.rotation = AddVector3(baseRotation, key.rotation);
            pose.scale = MultiplyScale(baseScale, key.scale);
        }

        return pose;
    };

    auto makePoseWorldMatrix = [&](const CinematicTransformKey& localPose) {
        engine::Matrix4x4 world = engine::Math::MakeAffineMatrix(localPose.scale, localPose.rotation, localPose.position);

        // 親付きの対象はローカル姿勢へ親の行列を掛けて表示する。
        if (target->GetParent()) {
            world = engine::Math::Multiply(world, target->GetParent()->GetWorldMatrix());
        }

        return world;
    };

    auto localPositionToWorld = [&](const engine::Vector3& localPosition) {
        if (!target->GetParent()) {
            return localPosition;
        }

        return engine::Math::Transform(localPosition, target->GetParent()->GetWorldMatrix());
    };

    // ビュー射影後の座標を Game View 内のピクセルへ変換し、深度範囲の外は描画から除く。
    auto worldToScreen = [&](const engine::Vector3& worldPosition, ImVec2& screenPosition) {
        const engine::Vector3 ndc = engine::Math::Transform(worldPosition, viewProjection);

        if (ndc.z < 0.0f || ndc.z > 1.0f) {
            return false;
        }

        screenPosition.x = offset.x + (ndc.x + 1.0f) * 0.5f * size.x;
        screenPosition.y = offset.y + (1.0f - ndc.y) * 0.5f * size.y;
        return true;
    };

    auto drawArrowHead = [&](const ImVec2& from, const ImVec2& to, ImU32 color) {
        const float dx = to.x - from.x;
        const float dy = to.y - from.y;
        const float length = std::sqrt(dx * dx + dy * dy);

        // 線分が1ピクセル未満なら、向きの分からない軌道矢印を省く。
        if (length < 1.0f) {
            return;
        }

        // 線の進行方向と直交する単位ベクトルを作り、先端からのピクセル距離で矢印形状を決める。
        const float dirX = dx / length;
        const float dirY = dy / length;
        const float sideX = -dirY;
        const float sideY = dirX;
        const ImVec2 back(to.x - dirX * 10.0f, to.y - dirY * 10.0f);
        drawList->AddTriangleFilled(to, ImVec2(back.x + sideX * 4.5f, back.y + sideY * 4.5f),
                                    ImVec2(back.x - sideX * 4.5f, back.y - sideY * 4.5f), color);
    };

    // モデル形状に依存せず、単位箱の8頂点に姿勢を掛けて位置・回転・倍率を示す。
    auto drawWirePose = [&](const CinematicTransformKey& localPose, ImU32 color, float thickness) {
        const engine::Matrix4x4 world = makePoseWorldMatrix(localPose);
        const engine::Vector3 corners[8] = {
            {-0.5f, -0.5f, -0.5f}, {0.5f, -0.5f, -0.5f}, {-0.5f, 0.5f, -0.5f}, {0.5f, 0.5f, -0.5f},
            {-0.5f, -0.5f, 0.5f},  {0.5f, -0.5f, 0.5f},  {-0.5f, 0.5f, 0.5f},  {0.5f, 0.5f, 0.5f},
        };

        const std::int32_t edges[12][2] = {
            {0, 1}, {1, 3}, {3, 2}, {2, 0}, {4, 5}, {5, 7}, {7, 6}, {6, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7},
        };

        ImVec2 screenCorners[8]{};
        bool visible[8]{};

        for (std::int32_t index = 0; index < 8; ++index) {
            visible[index] = worldToScreen(engine::Math::Transform(corners[index], world), screenCorners[index]);
        }

        for (const auto& edge : edges) {
            if (visible[edge[0]] && visible[edge[1]]) {
                drawList->AddLine(screenCorners[edge[0]], screenCorners[edge[1]], color, thickness);
            }
        }
    };

    auto drawForwardGuide = [&](const CinematicTransformKey& localPose, ImU32 color) {
        const engine::Matrix4x4 world = makePoseWorldMatrix(localPose);
        const engine::Vector3 origin = engine::Math::Transform({0.0f, 0.0f, 0.0f}, world);
        engine::Vector3 forward = engine::Math::TransformNormal({0.0f, 0.0f, 1.0f}, world);
        const float length = std::sqrt(forward.x * forward.x + forward.y * forward.y + forward.z * forward.z);

        if (length <= 0.0001f) {
            return;
        }

        // 親やオブジェクトの倍率による長さの差を除き、+Zの向きだけを一定寸法の矢印にする。
        forward = forward / length;
        const engine::Vector3 tip = {
            origin.x + forward.x * 1.8f,
            origin.y + forward.y * 1.8f,
            origin.z + forward.z * 1.8f,
        };

        ImVec2 originScreen{};
        ImVec2 tipScreen{};

        if (worldToScreen(origin, originScreen) && worldToScreen(tip, tipScreen)) {
            drawList->AddLine(originScreen, tipScreen, color, 2.0f);
            drawArrowHead(originScreen, tipScreen, color);
        }
    };

    // 経路プレビュー用のワールド位置と画面投影結果。投影できない点は visible で区別する。
    struct PreviewSample {
        engine::Vector3 worldPosition{};
        ImVec2 screenPosition{};
        bool visible = false;
    };

    // キー間を補間して経路を描く。サンプル数には上限を設け、長いトラックでも描画量を抑える。
    const float firstTime = track.keys.front().time;
    const float lastTime = track.keys.back().time;
    const float pathDuration = std::max(lastTime - firstTime, 0.0f);
    const std::int32_t sampleCount =
        pathDuration > 0.0f ? std::clamp(static_cast<std::int32_t>((track.keys.size() - 1) * 28), 28, 224) : 1;
    std::vector<PreviewSample> samples;
    samples.reserve(sampleCount + 1);

    for (std::int32_t index = 0; index <= sampleCount; ++index) {
        const float rate = sampleCount > 0 ? static_cast<float>(index) / static_cast<float>(sampleCount) : 0.0f;
        const float localTime = firstTime + pathDuration * rate;
        const CinematicTransformKey pose = resolveLocalPose(engine::SampleCinematicTransform(track.keys, localTime));
        PreviewSample sample;
        sample.worldPosition = localPositionToWorld(pose.position);
        sample.visible = worldToScreen(sample.worldPosition, sample.screenPosition);
        samples.push_back(sample);
    }

    drawList->PushClipRect(clipMin, clipMax, true);
    const ImU32 pathColor = track.muted || !track.enabled ? IM_COL32(150, 155, 168, 110) : IM_COL32(235, 242, 255, 175);
    const ImU32 arrowColor = track.muted || !track.enabled ? IM_COL32(150, 155, 168, 150) : IM_COL32(70, 220, 245, 230);

    const std::int32_t arrowInterval = std::max(1, sampleCount / 8);

    for (std::int32_t index = 1; index < static_cast<std::int32_t>(samples.size()); ++index) {
        // 両端を投影できた線分だけを描き、一定間隔で順方向の矢印を添える。
        if (!samples[index - 1].visible || !samples[index].visible) {
            continue;
        }

        drawList->AddLine(samples[index - 1].screenPosition, samples[index].screenPosition, pathColor, 2.2f);

        if (index % arrowInterval == 0) {
            drawArrowHead(samples[index - 1].screenPosition, samples[index].screenPosition, arrowColor);
        }
    }

    // 軌道上の光点で、開始から終了へ進む方向を視覚的に示します。
    // 有効なトラックに秒単位の長さがある場合だけ、時間で流れる光点を描く。
    if (pathDuration > 0.0f && track.enabled && !track.muted) {
        for (std::int32_t index = 0; index < 4; ++index) {
            const float rate = std::fmod(static_cast<float>(ImGui::GetTime()) * 0.18f + index * 0.25f, 1.0f);
            const CinematicTransformKey pose =
                resolveLocalPose(engine::SampleCinematicTransform(track.keys, firstTime + pathDuration * rate));
            ImVec2 screen{};

            if (worldToScreen(localPositionToWorld(pose.position), screen)) {
                drawList->AddCircleFilled(screen, 3.5f, IM_COL32(255, 235, 90, 230));
            }
        }
    }

    for (std::int32_t index = 0; index < static_cast<std::int32_t>(track.keys.size()); ++index) {
        const CinematicTransformKey localPose = resolveLocalPose(track.keys[index]);
        ImVec2 screen{};

        if (!worldToScreen(localPositionToWorld(localPose.position), screen)) {
            continue;
        }

        const bool isFirst = index == 0;
        const bool isLast = index == static_cast<std::int32_t>(track.keys.size()) - 1;
        const bool isSelected = index == selectedKeyIndex_;
        // キーが一つだけなら始点の色を使い、選択状態はボックスの透明度だけに反映する。
        const std::int32_t boxAlpha = isSelected ? 210 : 115;
        ImU32 markerColor = IM_COL32(255, 170, 65, 255);
        ImU32 boxColor = IM_COL32(255, 170, 65, boxAlpha);
        if (isFirst) {
            markerColor = IM_COL32(70, 235, 120, 255);
            boxColor = IM_COL32(70, 235, 120, boxAlpha);
        } else if (isLast) {
            markerColor = IM_COL32(90, 145, 255, 255);
            boxColor = IM_COL32(90, 145, 255, boxAlpha);
        }

        if (showPreviewOrientation_) {
            drawWirePose(localPose, boxColor, isSelected ? 2.2f : 1.4f);
            drawForwardGuide(localPose, IM_COL32(70, 220, 245, isSelected ? 255 : 180));
        }

        // 編集中のキーだけを強調して、移動軌道上の選択箇所を示す。
        if (isSelected) {
            drawList->AddCircle(screen, 11.0f, IM_COL32(255, 255, 255, 255), 0, 2.5f);
        }

        drawList->AddCircleFilled(screen, isSelected ? 7.0f : 5.5f, markerColor);

        // ラベルはトラック内のキー秒に開始秒を足し、全体のタイムラインと同じ時刻で読めるようにする。
        char label[96]{};

        if (isFirst) {
            sprintf_s(label, "START  %.2fs", sequence_.GetTransformTimelineTime(track, track.keys[index].time));
        } else if (isLast) {
            sprintf_s(label, "END  %.2fs", sequence_.GetTransformTimelineTime(track, track.keys[index].time));
        } else {
            sprintf_s(label, "K%d  %.2fs", index + 1, sequence_.GetTransformTimelineTime(track, track.keys[index].time));
        }

        const ImVec2 labelPosition(screen.x + 9.0f, screen.y - 18.0f);
        drawList->AddText(ImVec2(labelPosition.x + 1.0f, labelPosition.y + 1.0f), IM_COL32(0, 0, 0, 230), label);
        drawList->AddText(labelPosition, markerColor, label);
    }

    // マスター時間が選択トラック内にある時だけ、現在姿勢を黄色で表示します。
    const float localCurrentTime = sequence_.GetTransformKeyTime(track, currentScrubTime_);

    if (localCurrentTime >= firstTime && localCurrentTime <= lastTime) {
        const CinematicTransformKey currentPose = resolveLocalPose(engine::SampleCinematicTransform(track.keys, localCurrentTime));
        ImVec2 currentScreen{};

        if (worldToScreen(localPositionToWorld(currentPose.position), currentScreen)) {
            drawList->AddCircleFilled(currentScreen, 6.0f, IM_COL32(255, 235, 55, 255));
            drawList->AddCircle(currentScreen, 12.0f, IM_COL32(255, 255, 255, 235), 0, 2.0f);
            drawList->AddText(ImVec2(currentScreen.x + 10.0f, currentScreen.y + 6.0f), IM_COL32(255, 240, 100, 255),
                              "CURRENT");
        }
    }

    const std::string detail = std::string(track.relative ? "Relative" : "Absolute") +
                               " | Green: Start  Orange: Key  Blue: End  Yellow: Current";
    drawHeader(detail.c_str(), IM_COL32(70, 210, 240, 255));
    drawList->PopClipRect();
#else
    (void)viewProjection;
    (void)offset;
    (void)size;
#endif
}

void GhostDirector::CaptureSavedDocument() {
    // 新規作成・読み込み・保存の完了時点の JSON を、未保存判定の比較元として保持する。
    savedDocumentJson_ = sequence_.ToJsonText();
    documentDirty_ = false;
    nextDirtyCheck_ = 0.0;
}

void GhostDirector::UpdateDocumentDirty() {
#ifdef USE_IMGUI
    // 長い演出を毎フレーム変換すると編集画面の負荷になるため、比較頻度を制限する。
    const double now = ImGui::GetTime();
    if (now < nextDirtyCheck_) return;
    nextDirtyCheck_ = now + 0.25;
    documentDirty_ = sequence_.ToJsonText() != savedDocumentJson_;
#endif
}

// ファイル操作ごとに読込・保存・新規の処理を委ね、保存後に比較の基準を控える。
void GhostDirector::DrawScenarioFiles() {
    UpdateDocumentDirty();
    const fs::path root(kScenarioDirectory);
    scenarioFiles_.Draw("演出JSONファイル", root,
        [this, &root](const fs::path& path) {
            return LoadScenarioFile(path, path.lexically_relative(root));
        },
        [this](const fs::path& path, const std::string& name) {
            // 保存用の名前とキー順はコピー側へ適用し、書き込み時に編集データの並びを変更しない。
            auto saved = sequence_;
            saved.name = name;
            saved.Sort();
            return saved.Save(path);
        },
        [this] { ResetScenarioDocument(); },
        [this](const fs::path&) { CaptureSavedDocument(); }, documentDirty_);
}

void GhostDirector::ResetScenarioDocument() {
    player_.Stop(true);
    const bool reopenStudio = studioEnabled_;
    // 仮空間が開いている場合は閉じてから新規文書へ切り替え、古い仮モデルを残さない。
    if (reopenStudio) EndStudio();
    ResetTimelineInteraction();
    sequence_.Clear();
    player_.SetSequence(&sequence_);
    currentScrubTime_ = 0.0f;
    selectedTrackKind_ = 0;
    selectedTrackIndex_ = selectedKeyIndex_ = -1;
    // 制作空間から作り直した場合は、新しい空文書の仮空間を開く。
    if (reopenStudio) BeginStudio();
    CaptureSavedDocument();
}

// Inspectorに保存されたパスを保持し、旧形式なら移動先を解決してから開く。
void GhostDirector::LoadScenario(const std::string& fileName) {
    StopStandbyPreview();
    const fs::path root = fs::path(kScenarioDirectory).parent_path();
    auto path = fs::path(std::u8string(fileName.begin(), fileName.end()));
    // 拡張子が無ければJSONを補う。絶対パスはこの読込入口で受け付けない。
    if (!path.has_extension()) path += L".json";
    if (path.is_absolute()) return;
    if (path.lexically_relative(root).empty() || *path.lexically_relative(root).begin() == "..") path = root / path;
    path = cinematicAssetPath::Resolve(root, path.lexically_normal());
    const auto relative = path.lexically_relative(root);
    // 旧形式の対応先を解決した後、素材ルート内を表す相対パスだけを読み込む。
    if (relative.empty()) return;
    for (const auto& part : relative) if (part == "..") return;
    LoadScenarioFile(path, relative);
}

bool GhostDirector::LoadScenarioFile(const fs::path& path, const fs::path& relative) {
    CinematicSequence loaded;
    // 読めることを確認してから編集中の内容を置き換え、失敗時は元の状態を維持する。
    if (!loaded.Load(path)) return false;

    player_.Stop(true);
    const bool reopenStudio = studioEnabled_;
    // 旧文書の姿勢を戻してから仮空間を閉じ、選択と編集履歴もリセットする。
    if (reopenStudio)
        EndStudio();
    ResetTimelineInteraction();
    sequence_ = std::move(loaded);
    scenarioFiles_.SetDocument(relative);
    player_.SetSequence(&sequence_);
    currentScrubTime_ = 0.0f;
    selectedTrackKind_ = 0;
    selectedTrackIndex_ = sequence_.transformTracks.empty() ? -1 : 0;
    selectedKeyIndex_ = -1;
    // 仮空間を使っていた場合は、新しい役割とカメラの参照で開き直す。
    if (reopenStudio)
        BeginStudio();
    CaptureSavedDocument();
    return true;
}

bool GhostDirector::IsFinished() const {
    // 呼び出し側には再生器の終了状態をそのまま渡す。
    return player_.IsFinished();
}

std::int32_t GhostDirector::GetActiveEventId() const {
    // 最後に発火したSignalのIDをゲーム側の接続点として公開する。
    return player_.GetLastEventId();
}

ActiveEvent GhostDirector::GetActiveEvent() const {
    // 最後のSignalについてIDと対象オブジェクトを一組で返す。
    ActiveEvent result;
    result.id = player_.GetLastEventId();
    result.targetObject = player_.GetLastEventTarget();
    return result;
}

void GhostDirector::AdvanceTime(float deltaTime) {
    // 外部からの時刻更新も通常の再生更新経路へ通す。
    Update(deltaTime);
}

void GhostDirector::RecordTransformKey(engine::Object3D* object, bool force) {
    // 対象の現在姿勢をトラックの基準形式に変換し、同時刻のキーは重複させず更新する。
    // 対象が無い場合と、手動記録でも自動キー有効でもない場合は、姿勢を採取しない。
    if (!object || (!force && !autoKeyEnabled_)) {
        return;
    }

    // 自動キーはこのDirectorがエディターの操作先である場合に限る。
    if (!force && EditorManager::GetInstance()->GetSelectedObject() != this) {
        return;
    }

    std::int32_t trackIndex = FindTransformTrack(object);
    bool addedTrack = false;

    // 対象の移動トラックが未作成なら先に作る。取得できなければ姿勢を記録しない。
    if (trackIndex < 0) {
        trackIndex = AddTransformTrack(object);
        addedTrack = trackIndex >= 0;
    }

    if (trackIndex < 0 || trackIndex >= static_cast<std::int32_t>(sequence_.transformTracks.size())) {
        return;
    }

    auto& track = sequence_.transformTracks[trackIndex];

    // 編集ロック済みのトラックには手動・自動のどちらからもキーを書かない。
    if (track.locked) {
        return;
    }

    CinematicTransformKey key;
    // 時刻はシナリオ全体ではなく、トラック開始を0秒とした経過秒数で保存する。
    key.time = std::max(0.0f, sequence_.GetTransformKeyTime(track, currentScrubTime_));
    key.position = object->GetTranslate();
    key.rotation = object->GetRotation();
    key.scale = object->GetScale();

    if (track.anchorRelative) {
        engine::Vector3 origin;
        float yaw = 0.0f;
        if (object->GetParent() || !player_.GetAnchorPose(origin, yaw))
            return;
        // 基準の位置を引いてY回転を解き、実行時に別の基準点でも同じ相対姿勢を再現できるようにする。
        key.position = CinematicAnchorLocalPosition(key.position, origin, yaw);
        key.rotation.y -= yaw;
    } else if (track.relative) {
        engine::Vector3 basePosition = object->GetTranslate();
        engine::Vector3 baseRotation = object->GetRotation();
        engine::Vector3 baseScale = object->GetScale();
        player_.GetBasePose(object, basePosition, baseRotation, baseScale);
        key.position = SubtractVector3(key.position, basePosition);
        key.rotation = SubtractVector3(key.rotation, baseRotation);
        // 倍率の差は加減算でなく比で記録するので、実行時の基準倍率が違っても同じ割合で伸びる。
        key.scale = DivideScale(key.scale, baseScale);
    }

    key.easingToNext = 4;
    UpsertTransformKey(track, key);
    sequence_.Sort();
    selectedTrackKind_ = 0;
    selectedTrackIndex_ = trackIndex;

    for (std::int32_t index = 0; index < static_cast<std::int32_t>(track.keys.size()); ++index) {
        if (std::abs(track.keys[index].time - key.time) <= kKeyTimeEpsilon) {
            selectedKeyIndex_ = index;
            break;
        }
    }

    if (addedTrack) {
        RefreshPlayer(true);
    }
}

std::int32_t GhostDirector::FindTransformTrack(engine::Object3D* object) const {
    // シーン内の同じ対象に既存トラックがあるか、バインディング情報で探す。
    if (!object) {
        return -1;
    }

    // 制作空間の役割を先に照合し、その後にイベントIDかオブジェクト名の一致を探す。
    for (std::int32_t index = 0; index < static_cast<std::int32_t>(sequence_.transformTracks.size()); ++index) {
        const auto& binding = sequence_.transformTracks[index].binding;
        if (GetRoleIndex(binding.targetName) >= 0 && ResolveTrackTarget(binding) == object)
            return index;
        if (binding.targetEventId >= 0 && binding.targetEventId == object->GetEventId()) {
            return index;
        }

        if (binding.targetName == object->GetName()) {
            return index;
        }
    }

    return -1;
}

std::int32_t GhostDirector::AddTransformTrack(engine::Object3D* object) {
    // 重複トラックを避け、対象の現在姿勢を新しい移動トラックの初期値にする。
    if (!object) {
        return -1;
    }

    const std::int32_t existing = FindTransformTrack(object);

    if (existing >= 0) {
        return existing;
    }

    CinematicTransformTrack track;
    track.name = BuildTrackName(object);
    track.binding.targetName = object->GetName();
    track.binding.targetEventId = object->GetEventId();

    // 仮空間で作るトラックでは、実体名の代わりに該当する役割名があれば使う。
    if (studioEnabled_) {
        const char* roles[] = {"$Actor", "$Gate", "$Camera"};

        for (std::int32_t index = 0; index < 3; ++index)
            if (FindStudioObject(index) == object)
                track.binding = {roles[index], -1};
    }

    track.startTime = std::max(0.0f, currentScrubTime_);
    CinematicTransformKey key;
    key.time = 0.0f;
    key.position = object->GetTranslate();
    key.rotation = object->GetRotation();
    key.scale = object->GetScale();
    track.keys.push_back(key);

    if (studioEnabled_) {
        sequence_.anchor = {"$Gate", -1};
        engine::Vector3 origin;
        float yaw = 0;

        if (player_.GetAnchorPose(origin, yaw)) {
            track.anchorRelative = true;
            track.keys[0].position = CinematicAnchorLocalPosition(key.position, origin, yaw);
            track.keys[0].rotation.y -= yaw;
        }
    }

    sequence_.transformTracks.push_back(track);
    const std::int32_t index = static_cast<std::int32_t>(sequence_.transformTracks.size()) - 1;
    selectedTrackKind_ = 0;
    selectedTrackIndex_ = index;
    selectedKeyIndex_ = 0;
    return index;
}

void GhostDirector::AddSelectedObjectsAsTracks() {
    // 階層で選択中のオブジェクトをまとめて追加し、既存トラックは再利用する。
    if (!editor_) {
        return;
    }

    const auto selectedObjects = editor_->GetSelectedObjects();
    bool changed = false;

    for (engine::Object3D* object : selectedObjects) {
        if (FindTransformTrack(object) < 0) {
            AddTransformTrack(object);
            changed = true;
        }
    }

    // 複数選択から一件も追加しなかった場合は、エディターの代表選択も調べる。
    if (!changed) {
        if (engine::Object3D* object = editor_->GetSelectedObject()) {
            if (FindTransformTrack(object) < 0) {
                AddTransformTrack(object);
                changed = true;
            }
        }
    }

    if (changed) {
        sequence_.Sort();
        RefreshPlayer(true);
    }
}

void GhostDirector::RemoveSelectedTrack() {
    // 種別ごとの配列から選択トラックを削除し、無効になったキー選択も解除する。
    if (selectedTrackKind_ == 0 && selectedTrackIndex_ >= 0 &&
        selectedTrackIndex_ < static_cast<std::int32_t>(sequence_.transformTracks.size())) {
        sequence_.transformTracks.erase(sequence_.transformTracks.begin() + selectedTrackIndex_);
    } else if (selectedTrackKind_ == 1 && selectedTrackIndex_ >= 0 &&
               selectedTrackIndex_ < static_cast<std::int32_t>(sequence_.vfxTracks.size())) {
        sequence_.vfxTracks.erase(sequence_.vfxTracks.begin() + selectedTrackIndex_);
    } else if (selectedTrackKind_ == 2 && selectedTrackIndex_ >= 0 &&
               selectedTrackIndex_ < static_cast<std::int32_t>(sequence_.cameraShots.size())) {
        sequence_.cameraShots.erase(sequence_.cameraShots.begin() + selectedTrackIndex_);
    } else if (selectedTrackKind_ == 3 && selectedTrackIndex_ >= 0 &&
               selectedTrackIndex_ < static_cast<std::int32_t>(sequence_.animationClips.size())) {
        sequence_.animationClips.erase(sequence_.animationClips.begin() + selectedTrackIndex_);
    } else if (selectedTrackKind_ == 4 && selectedTrackIndex_ >= 0 &&
               selectedTrackIndex_ < static_cast<std::int32_t>(sequence_.audioClips.size())) {
        sequence_.audioClips.erase(sequence_.audioClips.begin() + selectedTrackIndex_);
    } else if (selectedTrackKind_ == 5 && selectedTrackIndex_ >= 0 &&
               selectedTrackIndex_ < static_cast<std::int32_t>(sequence_.signals.size())) {
        sequence_.signals.erase(sequence_.signals.begin() + selectedTrackIndex_);
    } else {
        // 種別に対応する有効な番号がなければ、どの配列も変更しない。
        return;
    }

    ResetTimelineInteraction();
    selectedTrackIndex_ = -1;
    selectedKeyIndex_ = -1;
    RefreshPlayer(true);
}

void GhostDirector::RefreshPlayer(bool preservePreview) {
    StopStandbyPreview();
    // 編集後のシーケンスを再生器へ渡し直し、必要なら現在時刻のプレビューを復元する。
    // 編集でトラックの参照が変わるため、一度姿勢を戻してから同じ時刻を評価し直します。
    // シークはイベントを再発火しないプレビューとして扱います。
    const bool previewing = preservePreview && (player_.IsPreviewing() || player_.IsPlaying());
    const float time = currentScrubTime_;

    player_.SetSequence(&sequence_);

    if (previewing) {
        player_.SetTime(time, false);
    }
}

void GhostDirector::EvaluatePreviewAtCurrentTime() {
    StopStandbyPreview();
    // タイムラインの表示時刻を実オブジェクトに評価し、停止中も編集結果を確認できるようにする。
    // 再生中の時刻はプレイヤーが所有します。編集時だけ現在のスクラブ位置を反映します。
    if (player_.IsPlaying()) {
        return;
    }

    player_.SetTime(currentScrubTime_, false);
}

void GhostDirector::SelectTrackTarget(std::int32_t trackIndex) {
    // 移動トラックの対象をシーン階層の選択と同期する。
    if (studioEnabled_)
        return;
    if (!editor_ || !sceneManager_ || !sceneManager_->GetCurrentScene() || trackIndex < 0 ||
        trackIndex >= static_cast<std::int32_t>(sequence_.transformTracks.size())) {
        return;
    }

    if (engine::Object3D* target = ResolveTrackTarget(sequence_.transformTracks[trackIndex].binding)) {
        editor_->SetSelectedObject(target);
    }
}

engine::Object3D* GhostDirector::ResolveTrackTarget(const CinematicObjectBinding& binding) const {
    // バインディングに保存された識別情報を現在の制作シーンで解決する。
    if (!sceneManager_ || !sceneManager_->GetCurrentScene()) {
        return nullptr;
    }

    // 仮空間では役割名だけを仮オブジェクトへ解決し、本番シーンの対象を動かさない。
    const std::int32_t role = GetRoleIndex(binding.targetName);
    if (studioEnabled_)
        return role >= 0 ? FindStudioObject(role) : nullptr;
    const auto& resolved = role >= 0 ? sequence_.roleBindings[role] : binding;
    return CinematicPlayer::ResolveSceneTarget(sceneManager_->GetCurrentScene(), resolved);
}

bool GhostDirector::DrawObjectBindingEditor(const char* label, CinematicObjectBinding& binding, bool cameraOnly,
                                            bool allowWorld) {
    // 対象を現在シーンから選ばせ、カメラ限定・ワールド基準の許可条件もこの欄で守る。
#ifdef USE_IMGUI
    if (!sceneManager_ || !sceneManager_->GetCurrentScene()) {
        ImGui::TextDisabled("%s: シーンがありません", label);
        return false;
    }

    bool changed = false;
    const char* currentLabel =
        binding.targetName.empty() ? (allowWorld ? "World" : "(未設定)") : binding.targetName.c_str();
    const char* roleLabels[] = {"演出対象（役割）", "基準オブジェクト（役割）", "演出カメラ（役割）"};
    // 接触連携を選んだ素材だけ、ゲーム中に役割を引き受ける相手を欄に示す。
    if (sequence_.useContactSubjects) {
        roleLabels[0] = "イベントを起こした側";
        roleLabels[1] = "イベントの相手";
    }
    if (const std::int32_t role = GetRoleIndex(binding.targetName); role >= 0)
        currentLabel = roleLabels[role];
    // コンボ内の役割候補はカメラ限定かどうかで絞る。Worldは許可された欄でだけ選べる。
    if (ImGui::BeginCombo(label, currentLabel)) {
        const char* roles[] = {"$Actor", "$Gate", "$Camera"};

        for (std::int32_t index = 0; index < 3; ++index) {
            if (cameraOnly && index != 2)
                continue;
            if (ImGui::Selectable(roleLabels[index], binding.targetName == roles[index])) {
                binding = {roles[index], -1};
                changed = true;
            }
        }

        if (allowWorld && ImGui::Selectable("World", binding.targetName.empty())) {
            binding = {};
            changed = true;
        }

        for (auto& object : sceneManager_->GetCurrentScene()->GetObjects()) {
            // 仮空間ではシーンに配置された本番の実体を候補に含めない。
            if (studioEnabled_)
                continue;
            if (!object || object->IsEditorInternal() || (cameraOnly && !object->IsCameraObject())) {
                continue;
            }

            const bool selected = object->GetName() == binding.targetName;

            if (ImGui::Selectable(object->GetName().c_str(), selected)) {
                binding.targetName = object->GetName();
                binding.targetEventId = object->GetEventId();
                changed = true;
            }
        }

        ImGui::EndCombo();
    }

    return changed;
#else
    (void)label;
    (void)binding;
    (void)cameraOnly;
    (void)allowWorld;
    return false;
#endif
}

// 同時刻のキーを置換しても、次のキーへの補間方法だけは編集済みの値を引き継ぎます。
void GhostDirector::UpsertTransformKey(CinematicTransformTrack& track, const CinematicTransformKey& key) {
    // 同時刻のキーは置換し、新しい時刻なら追加して順序を保つ。
    for (auto& existing : track.keys) {
        if (std::abs(existing.time - key.time) <= kKeyTimeEpsilon) {
            // 姿勢を取り直しても、次のキーへ向かう区間で選んだ補間曲線は保持する。
            const std::int32_t easing = existing.easingToNext;
            existing = key;
            existing.easingToNext = easing;
            return;
        }
    }

    track.keys.push_back(key);
}

float GhostDirector::GetTransformTrackDuration(std::int32_t trackIndex) const {
    // 選択した移動トラックの最後のキーまでを表示・再生長として使う。
    if (trackIndex < 0 || trackIndex >= static_cast<std::int32_t>(sequence_.transformTracks.size())) {
        return 0.0f;
    }

    const auto& track = sequence_.transformTracks[trackIndex];

    if (!track.keys.empty()) {
        return std::max(0.0f, track.keys.back().time);
    }

    // インラインキーがない旧トラックでは、対象の記録経路に残る時間を使用する。
    if (track.legacyPathFile.empty() || !sceneManager_ || !sceneManager_->GetCurrentScene()) {
        return 0.0f;
    }

    for (auto& object : sceneManager_->GetCurrentScene()->GetObjects()) {
        if (object && object->GetName() == track.binding.targetName && object->GetRecorder()) {
            return object->GetRecorder()->GetDurationSeconds();
        }
    }

    return 0.0f;
}

float GhostDirector::GetScenarioDuration() const {
    // 全種類のトラックを含むシーケンス全体の終了時刻を返す。
    return std::max(sequence_.GetAuthoredDuration(), player_.GetDuration());
}

void GhostDirector::DrawTransportControls() {
    // 再生・停止・スクラブ操作を同じ現在時刻へ同期させる。
#ifdef USE_IMGUI
    if (!ImGui::CollapsingHeader(ICON_FA_STREAM " 再生 / マスター時間", ImGuiTreeNodeFlags_DefaultOpen)) {
        return;
    }

    ImGui::Checkbox("ループ", &isLooping_);
    ImGui::SameLine();
    ImGui::Checkbox("Auto Key", &autoKeyEnabled_);
    // 自動キーが有効な場合に、再生ボタンの近くにその状態を明記する。
    if (autoKeyEnabled_)
        ImGui::TextWrapped("自動記録 ON: 対象Objectの移動・回転・拡縮を現在時刻のキーへ記録します。");

    if (!player_.IsPlaying()) {
        if (ImGui::Button(ICON_FA_PLAY " 再生")) {
            // 停止からは先頭で開始し、一時停止・シーク後のプレビューからは現在位置を引き継ぐ。
            if (player_.IsPreviewing()) {
                player_.Resume(isLooping_);
            } else {
                PlayScenario(isLooping_);
            }
        }
    // 再生中の一時停止は時刻を残し、停止ボタンからは元の姿勢への復元を行う。
    } else if (ImGui::Button(ICON_FA_PAUSE " 一時停止")) {
        currentScrubTime_ = player_.GetCurrentTime();
        player_.Pause();
    }

    ImGui::SameLine();

    if (ImGui::Button(ICON_FA_STOP " 停止・姿勢復元")) {
        StopScenario();
    }

    const float duration = GetScenarioDuration();

    if (ImGui::SliderFloat("現在時刻", &currentScrubTime_, 0.0f, duration, "%.3f sec")) {
        EvaluatePreviewAtCurrentTime();
    }

    ImGui::Text("全体: %.3f sec / Transform %zu / Camera %zu / Animation %zu / VFX %zu / Audio %zu / Signal %zu",
                duration, sequence_.transformTracks.size(), sequence_.cameraShots.size(),
                sequence_.animationClips.size(), sequence_.vfxTracks.size(), sequence_.audioClips.size(),
                sequence_.signals.size());
#endif
}

void GhostDirector::DrawTransformTrackEditor() {
    // 移動キーの記録、相対基準、補間と対象割当てを一つのトラック単位で編集する。
#ifdef USE_IMGUI
    ImGui::Checkbox(ICON_FA_ROUTE " 選択トラックの軌跡をGame Viewに表示", &showSelectedTrackPreview_);

    if (showSelectedTrackPreview_) {
        ImGui::SameLine();
        ImGui::Checkbox("姿勢ガイド", &showPreviewOrientation_);
    }

    ImGui::TextDisabled("表示対象は選択中のObject / Cameraトラック1本だけです。");
    ImGui::Separator();

    for (std::int32_t index = 0; index < static_cast<std::int32_t>(sequence_.transformTracks.size()); ++index) {
        auto& track = sequence_.transformTracks[index];
        ImGui::PushID(index);
        const bool selected = selectedTrackKind_ == 0 && selectedTrackIndex_ == index;
        std::string label = track.muted ? "[M] " + track.name : track.name;

        if (ImGui::Selectable(label.c_str(), selected)) {
            selectedTrackKind_ = 0;
            selectedTrackIndex_ = index;
            selectedKeyIndex_ = -1;
            SelectTrackTarget(index);
        }

        ImGui::PopID();
    }

    // 有効な移動トラックを選んでいる場合だけ、その定義とキーを編集する。
    if (selectedTrackKind_ != 0 || selectedTrackIndex_ < 0 ||
        selectedTrackIndex_ >= static_cast<std::int32_t>(sequence_.transformTracks.size())) {
        return;
    }

    auto& track = sequence_.transformTracks[selectedTrackIndex_];
    ImGui::SeparatorText("選択トラック");
    char trackName[128]{};
    strncpy_s(trackName, sizeof(trackName), track.name.c_str(), _TRUNCATE);

    if (ImGui::InputText("トラック名", trackName, sizeof(trackName))) {
        track.name = trackName;
    }

    // Binding 変更は再生器の参照先も変わるので、最後にプレビューを再構築します。
    bool bindingChanged = DrawObjectBindingEditor("対象", track.binding, false, false);

    ImGui::Checkbox("有効", &track.enabled);
    ImGui::SameLine();
    ImGui::Checkbox("Mute", &track.muted);
    ImGui::SameLine();
    ImGui::Checkbox("Lock", &track.locked);

    // 絶対/相対を切り替えるときは現在の姿勢を基準に全キーを変換し、見た目の位置を保ちます。
    const bool wasRelative = track.relative;
    ImGui::BeginDisabled(track.anchorRelative);

    if (ImGui::Checkbox("相対Transform", &track.relative) && wasRelative != track.relative) {
        engine::Object3D* target = ResolveTrackTarget(track.binding);

        // 解決結果がこのトラックの対象と一致するとき、現在姿勢を基準にキーの表現を変換する。
        if (target && FindTransformTrack(target) == selectedTrackIndex_) {
            engine::Vector3 basePosition = target->GetTranslate();
            engine::Vector3 baseRotation = target->GetRotation();
            engine::Vector3 baseScale = target->GetScale();
            player_.GetBasePose(target, basePosition, baseRotation, baseScale);

            for (auto& key : track.keys) {
                if (track.relative) {
                    key.position = SubtractVector3(key.position, basePosition);
                    key.rotation = SubtractVector3(key.rotation, baseRotation);
                    key.scale = DivideScale(key.scale, baseScale);
                } else {
                    key.position = AddVector3(basePosition, key.position);
                    key.rotation = AddVector3(baseRotation, key.rotation);
                    key.scale = MultiplyScale(key.scale, baseScale);
                }
            }
        }

        EvaluatePreviewAtCurrentTime();
    }

    ImGui::EndDisabled();
    if (track.anchorRelative)
        ImGui::TextWrapped("共通ゲート基準: Positionはゲートからの距離、Rotation Yはゲートからの角度（rad）です。");
    ImGui::SameLine();
    ImGui::Checkbox("終了姿勢を保持", &track.holdLast);

    if (track.timingSignals.empty()) {
        if (ImGui::DragFloat("開始時刻", &track.startTime, 0.01f, 0.0f, 600.0f, "%.3f sec")) {
            currentScrubTime_ = std::max(currentScrubTime_, track.startTime);
            EvaluatePreviewAtCurrentTime();
        }
    } else {
        // このトラックの時刻は合図から決まる。合図を変更すると間にあるキーも連動する。
        ImGui::Text("開始 %.3f 秒（合図連動）", sequence_.GetTransformTimelineTime(track, 0.0f));
        for (const auto& [time, signal] : track.timingSignals) {
            ImGui::TextDisabled("%.2f 秒のキー → %s", time, signal.c_str());
        }
    }

    // Legacy Path を残しますが、Inline Key がある場合はそちらを優先することを表示します。
    const auto pathFiles = JsonAssetBrowser::ListKeys(fs::path(kAnimationDirectory).parent_path());
    const std::string pathLabel = track.legacyPathFile.empty() ? "Inline Keys" : track.legacyPathFile;

    if (ImGui::BeginCombo("Legacy Ghost Path", pathLabel.c_str())) {
        if (ImGui::Selectable("Inline Keys", track.legacyPathFile.empty())) {
            track.legacyPathFile.clear();
            bindingChanged = true;
        }

        for (const auto& fileName : pathFiles) {
            if (ImGui::Selectable(fileName.c_str(), track.legacyPathFile == fileName)) {
                track.legacyPathFile = fileName;
                bindingChanged = true;
            }
        }

        ImGui::EndCombo();
    }

    // インラインキーと旧経路の両方があるときは、優先される方を編集画面で案内する。
    if (!track.legacyPathFile.empty() && !track.keys.empty()) {
        ImGui::TextDisabled("Inline KeyがあるためLegacy PathよりInline Keyを優先します。");
    }

    if (ImGui::Button(ICON_FA_KEY " 現在姿勢をキー登録", ImVec2(-1.0f, 0.0f))) {
        if (auto* target = ResolveTrackTarget(track.binding))
            RecordTransformKey(target, true);
    }

    // 選択キーを切り替えた時刻で即座にシークし、Game Viewと入力値を一致させます。
    if (!track.keys.empty()) {
        if (selectedKeyIndex_ < 0 || selectedKeyIndex_ >= static_cast<std::int32_t>(track.keys.size())) {
            selectedKeyIndex_ = 0;
        }

        std::string keyLabel =
            "Key " + std::to_string(selectedKeyIndex_ + 1) + " / " + std::to_string(track.keys.size());
        if (ImGui::BeginCombo("キー", keyLabel.c_str())) {
            for (std::int32_t keyIndex = 0; keyIndex < static_cast<std::int32_t>(track.keys.size()); ++keyIndex) {
                char label[96];
                sprintf_s(label, "Key %d  %.3f sec", keyIndex + 1, track.keys[keyIndex].time);

                if (ImGui::Selectable(label, selectedKeyIndex_ == keyIndex)) {
                    selectedKeyIndex_ = keyIndex;
                    currentScrubTime_ = sequence_.GetTransformTimelineTime(track, track.keys[keyIndex].time);
                    EvaluatePreviewAtCurrentTime();
                }
            }

            ImGui::EndCombo();
        }

        auto& key = track.keys[selectedKeyIndex_];
        bool keyChanged = false;
        keyChanged |= ImGui::DragFloat("Key Time", &key.time, 0.01f, 0.0f, 600.0f, "%.3f sec");
        keyChanged |= ImGui::DragFloat3("Position", &key.position.x, 0.05f);
        keyChanged |= ImGui::DragFloat3("Rotation", &key.rotation.x, 0.01f);
        keyChanged |= ImGui::DragFloat3("Scale", &key.scale.x, 0.01f, 0.001f, 100.0f);
        const char* easingNames[] = {"Linear", "Ease In", "Ease Out", "Ease In Out", "Smoother Step"};
        keyChanged |= ImGui::Combo("次のキーへの補間", &key.easingToNext, easingNames, IM_ARRAYSIZE(easingNames));

        // 時刻編集で並び順が変わるためSort後に近いキーを選び直し、無効な添字を保持しません。
        if (keyChanged) {
            const float editedTime = key.time;
            sequence_.Sort();
            selectedKeyIndex_ = 0;
            float closestDistance = std::abs(track.keys.front().time - editedTime);

            for (std::int32_t keyIndex = 1; keyIndex < static_cast<std::int32_t>(track.keys.size()); ++keyIndex) {
                const float distance = std::abs(track.keys[keyIndex].time - editedTime);

                if (distance < closestDistance) {
                    closestDistance = distance;
                    selectedKeyIndex_ = keyIndex;
                }
            }

            currentScrubTime_ = sequence_.GetTransformTimelineTime(track, track.keys[selectedKeyIndex_].time);
            EvaluatePreviewAtCurrentTime();
        }

        // 削除後は現在の位置で再評価し、選択番号を残ったキーの範囲に収める。
        if (ImGui::Button(ICON_FA_TRASH_ALT " 選択キー削除")) {
            track.keys.erase(track.keys.begin() + selectedKeyIndex_);
            selectedKeyIndex_ =
                track.keys.empty() ? -1 : std::min(selectedKeyIndex_, static_cast<std::int32_t>(track.keys.size()) - 1);
            EvaluatePreviewAtCurrentTime();
        }
    }

    if (bindingChanged) {
        RefreshPlayer(true);
    }

    if (ImGui::Button(ICON_FA_TRASH " トラック削除", ImVec2(-1.0f, 0.0f))) {
        RemoveSelectedTrack();
    }
#endif
}

void GhostDirector::DrawVfxTrackEditor() {
    // VFX素材の参照と開始時刻を編集し、シーケンス再生器へ渡すトラックを作る。
#ifdef USE_IMGUI
    if (ImGui::Button(ICON_FA_PLUS_CIRCLE " VFXトラック追加", ImVec2(-1.0f, 0.0f))) {
        AddVfxTrack({}, currentScrubTime_);
    }

    for (std::int32_t index = 0; index < static_cast<std::int32_t>(sequence_.vfxTracks.size()); ++index) {
        auto& track = sequence_.vfxTracks[index];
        ImGui::PushID(10000 + index);
        const bool selected = selectedTrackKind_ == 1 && selectedTrackIndex_ == index;

        if (ImGui::Selectable(track.name.c_str(), selected)) {
            selectedTrackKind_ = 1;
            selectedTrackIndex_ = index;
            selectedKeyIndex_ = -1;
        }

        ImGui::PopID();
    }

    // 選択が有効なVFX行である場合にだけ、その開始時刻や素材を編集する。
    if (selectedTrackKind_ != 1 || selectedTrackIndex_ < 0 ||
        selectedTrackIndex_ >= static_cast<std::int32_t>(sequence_.vfxTracks.size())) {
        return;
    }

    auto& track = sequence_.vfxTracks[selectedTrackIndex_];
    bool changed = false;
    char name[128]{};
    strncpy_s(name, sizeof(name), track.name.c_str(), _TRUNCATE);

    if (ImGui::InputText("VFXトラック名", name, sizeof(name))) {
        track.name = name;
        changed = true;
    }

    changed |= ImGui::Checkbox("VFX有効", &track.enabled);
    ImGui::SameLine();
    changed |= ImGui::Checkbox("VFX Mute", &track.muted);
    const bool crownVfx = sequence_.name == "crown_defeat_vfx" || sequence_.name == "crown_finale_vfx";
    // Signalを選べば開始は通知に従う。秒数を選べば連動名を空に戻す。
    if (ImGui::BeginCombo("開始Signal", track.startSignal.empty() ? "秒数で指定" : track.startSignal.c_str())) {
        if (ImGui::Selectable("秒数で指定", track.startSignal.empty())) { track.startSignal.clear(); changed = true; }
        for (const auto& signal : sequence_.signals) {
            if (!signal.enabled) continue;
            if (ImGui::Selectable(signal.name.c_str(), track.startSignal == signal.name)) {
                track.startSignal = signal.name; changed = true;
            }
        }
        ImGui::EndCombo();
    }
    if (!track.startSignal.empty())
        ImGui::Text("Signal開始: %.3f sec", sequence_.GetVfxStartTime(track));
    // 王冠演出の同期対象と Signal 開始のトラックは、固定秒数の入力を無効にする。
    ImGui::BeginDisabled(crownVfx || !track.startSignal.empty());
    changed |= ImGui::DragFloat("VFX開始時刻", &track.startTime, 0.01f, 0.0f, 600.0f, "%.3f sec");
    ImGui::EndDisabled();
    if (crownVfx)
        ImGui::TextWrapped("この演出の発火時刻は王冠プレビューの調整値から同期します。");

    // 対象の発火時の位置を基準にする場合だけ、そこからのずれと拡大倍率を編集できる。
    changed |= ImGui::Checkbox("開始時の対象位置に固定", &track.snapshotTargetPosition);
    if (track.snapshotTargetPosition) {
        changed |= ImGui::DragFloat3("発生位置オフセット", &track.rootOffset.x, 0.05f);
        changed |= ImGui::DragFloat3("演出倍率", &track.rootScale.x, 0.01f, 0.001f, 10.0f);
        char targetName[128]{};
        strncpy_s(targetName, sizeof(targetName), track.binding.targetName.c_str(), _TRUNCATE);
        if (ImGui::InputText("発生対象名・役割名", targetName, sizeof(targetName))) {
            track.binding.targetName = targetName;
            track.binding.targetEventId = -1;
            changed = true;
        }
        if (crownVfx)
            ImGui::TextWrapped("撃破: defeat_ring / player、継承: boss / player_start / fragment_ground。"
                               "実際の表示は王冠演出プレビューで確認してください。");
    }

    const auto vfxFiles = JsonAssetBrowser::ListKeys(fs::path(kVfxDirectory).parent_path());
    const std::string sequenceLabel = track.sequenceName.empty() ? "(未設定)" : track.sequenceName;

    if (ImGui::BeginCombo("VFX Sequence", sequenceLabel.c_str())) {
        for (const auto& fileName : vfxFiles) {
            if (ImGui::Selectable(fileName.c_str(), track.sequenceName == fileName)) {
                track.sequenceName = fileName;
                changed = true;
            }
        }

        ImGui::EndCombo();
    }

    // 差替素材を解除すると、両方の状態で通常素材を共有する。
    if (ImGui::BeginCombo("差替時のVFX", track.alternateSequenceName.empty() ? "(通常素材)" : track.alternateSequenceName.c_str())) {
        if (ImGui::Selectable("(通常素材)", track.alternateSequenceName.empty())) {
            track.alternateSequenceName.clear();
            changed = true;
        }
        for (const auto& fileName : vfxFiles) {
            if (ImGui::Selectable(fileName.c_str(), track.alternateSequenceName == fileName)) {
                track.alternateSequenceName = fileName;
                changed = true;
            }
        }
        ImGui::EndCombo();
    }

    ImGui::BeginDisabled(track.sequenceName.empty() || !editor_ || !editor_->GetVfxSequencerEditor());

    if (ImGui::Button("このVFXシーケンスを編集", ImVec2(-1.0f, 0.0f))) {
        // 演出の状態を復元してから素材編集へ移り、読込先で置換を確認します。
        player_.Stop(true);
        editor_->GetVfxSequencerEditor()->RequestOpenSequence(track.sequenceName);
        EditorCommandRegistry::GetInstance()->Execute("tool.vfx");
    }

    ImGui::EndDisabled();
    ImGui::TextWrapped("素材編集では共有VFXを変更します。保存後にこの演出を先頭から再生して確認してください。");

    if (sceneManager_ && sceneManager_->GetCurrentScene()) {
        const std::string targetLabel = track.binding.targetName.empty() ? "World" : track.binding.targetName;

        if (ImGui::BeginCombo("VFX Target", targetLabel.c_str())) {
            if (ImGui::Selectable("World", track.binding.targetName.empty())) {
                track.binding = {};
                changed = true;
            }

            for (auto& object : sceneManager_->GetCurrentScene()->GetObjects()) {
                if (object && !object->IsEditorInternal() &&
                    ImGui::Selectable(object->GetName().c_str(), object->GetName() == track.binding.targetName)) {
                    track.binding.targetName = object->GetName();
                    track.binding.targetEventId = object->GetEventId();
                    changed = true;
                }
            }

            ImGui::EndCombo();
        }
    }

    if (changed) {
        RefreshPlayer(true);
    }

    if (ImGui::Button(ICON_FA_TRASH " VFXトラック削除", ImVec2(-1.0f, 0.0f))) {
        RemoveSelectedTrack();
    }
#endif
}

void GhostDirector::DrawCameraShotEditor() {
    // カメラ切替と撮影時間を時系列へ登録し、演出中の視点を決める。
#ifdef USE_IMGUI
    if (ImGui::Button(ICON_FA_PLUS_CIRCLE " Camera Shot追加", ImVec2(-1.0f, 0.0f))) {
        CinematicCameraShot shot;
        shot.name = "Camera Shot";
        shot.startTime = currentScrubTime_;

        // 実シーンでカメラを選択済みなら、その参照と切替設定の一部をカットへ引き継ぐ。
        if (editor_) {
            engine::Object3D* selected = editor_->GetSelectedObject();

            if (selected && selected->IsCameraObject()) {
                shot.name = selected->GetName();
                shot.binding.targetName = selected->GetName();
                shot.binding.targetEventId = selected->GetEventId();
                const SceneCameraSettings& settings = selected->GetSceneCameraSettings();
                // 実シーンのカメラから作る初回だけ、その設定のブレンドと補間を初期値に使う。
                shot.blendInDuration = settings.blendInDuration;
                shot.blendOutDuration = settings.blendOutDuration;
                shot.easing = static_cast<std::int32_t>(settings.easing);
            }
        }

        // 仮空間では実シーンのカメラ名に依存せず、仮カメラの役割を割り当てる。
        if (studioEnabled_) {
            shot.binding = {"$Camera", -1};
            shot.blendInDuration = shot.blendOutDuration = 0.0f;
        }

        sequence_.cameraShots.push_back(shot);
        selectedTrackKind_ = 2;
        selectedTrackIndex_ = static_cast<std::int32_t>(sequence_.cameraShots.size()) - 1;
        selectedKeyIndex_ = -1;
        RefreshPlayer(true);
    }

    for (std::int32_t index = 0; index < static_cast<std::int32_t>(sequence_.cameraShots.size()); ++index) {
        const auto& shot = sequence_.cameraShots[index];
        ImGui::PushID(20000 + index);

        if (ImGui::Selectable(shot.name.c_str(), selectedTrackKind_ == 2 && selectedTrackIndex_ == index)) {
            selectedTrackKind_ = 2;
            selectedTrackIndex_ = index;
            selectedKeyIndex_ = -1;

            if (editor_) {
                if (engine::Object3D* target = ResolveTrackTarget(shot.binding)) {
                    editor_->SetSelectedObject(target);
                }
            }
        }

        ImGui::PopID();
    }

    // 選択中の番号が有効なカメラカットを指す場合だけ、詳細欄を表示する。
    if (selectedTrackKind_ != 2 || selectedTrackIndex_ < 0 ||
        selectedTrackIndex_ >= static_cast<std::int32_t>(sequence_.cameraShots.size())) {
        return;
    }

    auto& shot = sequence_.cameraShots[selectedTrackIndex_];
    char name[128]{};
    strncpy_s(name, sizeof(name), shot.name.c_str(), _TRUNCATE);

    if (ImGui::InputText("Shot名", name, sizeof(name))) {
        shot.name = name;
    }

    // カットの対象はカメラに限定し、ブレンドに使う区間と補間曲線を個別に編集する。
    bool refresh = DrawObjectBindingEditor("Camera Object", shot.binding, true, false);
    ImGui::Checkbox("有効##CameraShot", &shot.enabled);
    ImGui::SameLine();
    ImGui::Checkbox("Mute##CameraShot", &shot.muted);
    ImGui::DragFloat("開始時刻##CameraShot", &shot.startTime, 0.01f, 0.0f, 600.0f, "%.3f sec");
    ImGui::DragFloat("長さ##CameraShot", &shot.duration, 0.01f, 0.05f, 600.0f, "%.3f sec");
    ImGui::DragFloat("Blend In##CameraShot", &shot.blendInDuration, 0.01f, 0.0f, 10.0f, "%.3f sec");
    ImGui::DragFloat("Blend Out##CameraShot", &shot.blendOutDuration, 0.01f, 0.0f, 10.0f, "%.3f sec");
    const char* easingNames[] = {"Linear", "Ease In", "Ease Out", "Ease In Out", "Smoother Step"};
    ImGui::Combo("Blend補間##CameraShot", &shot.easing, easingNames, IM_ARRAYSIZE(easingNames));

    if (refresh) {
        RefreshPlayer(true);
    }

    if (ImGui::Button(ICON_FA_TRASH " Camera Shot削除", ImVec2(-1.0f, 0.0f))) {
        RemoveSelectedTrack();
    }
#endif
}

void GhostDirector::DrawAnimationWorkbench() {
    // 対象オブジェクトへ再生する身体アニメーションと時間範囲を設定する。
#ifdef USE_IMGUI
    if (ImGui::Button(ICON_FA_PLUS_CIRCLE " Animation Clip追加", ImVec2(-1.0f, 0.0f))) {
        CinematicAnimationClipData clip;
        clip.name = "Animation Clip";
        clip.startTime = currentScrubTime_;

        if (editor_) {
            if (engine::Object3D* selected = editor_->GetSelectedObject()) {
                clip.binding.targetName = selected->GetName();
                clip.binding.targetEventId = selected->GetEventId();
            }
        }

        if (studioEnabled_) {
            clip.binding = {"$Actor", -1};
            // 制作空間は仮の役者を割り当て、Animatorの状態を必要としない身体変形を既定にする。
            clip.driver = "Body";
        }

        sequence_.animationClips.push_back(clip);
        selectedTrackKind_ = 3;
        selectedTrackIndex_ = static_cast<std::int32_t>(sequence_.animationClips.size()) - 1;
        selectedKeyIndex_ = -1;
        RefreshPlayer(true);
    }

    for (std::int32_t index = 0; index < static_cast<std::int32_t>(sequence_.animationClips.size()); ++index) {
        const auto& clip = sequence_.animationClips[index];
        ImGui::PushID(30000 + index);

        if (ImGui::Selectable(clip.name.c_str(), selectedTrackKind_ == 3 && selectedTrackIndex_ == index)) {
            selectedTrackKind_ = 3;
            selectedTrackIndex_ = index;
            selectedKeyIndex_ = -1;
        }

        ImGui::PopID();
    }

    // 有効なアニメーションクリップの行が選ばれている場合に、再生方式と素材を編集する。
    if (selectedTrackKind_ != 3 || selectedTrackIndex_ < 0 ||
        selectedTrackIndex_ >= static_cast<std::int32_t>(sequence_.animationClips.size())) {
        return;
    }

    auto& clip = sequence_.animationClips[selectedTrackIndex_];
    char name[128]{};
    char driver[128]{};
    char clipName[128]{};
    strncpy_s(name, sizeof(name), clip.name.c_str(), _TRUNCATE);
    strncpy_s(driver, sizeof(driver), clip.driver.c_str(), _TRUNCATE);
    strncpy_s(clipName, sizeof(clipName), clip.clipName.c_str(), _TRUNCATE);
    if (ImGui::InputText("Clip名##Animation", name, sizeof(name)))
        clip.name = name;
    bool refresh = DrawObjectBindingEditor("Animation対象", clip.binding, false, false);
    std::int32_t playbackKind = clip.driver == "Body" ? 1 : 0;
    const char* playbackKinds[] = {"Animator / 専用Driver", "身体変形（Animation Workbench）"};

    if (ImGui::Combo("再生方式", &playbackKind, playbackKinds, IM_ARRAYSIZE(playbackKinds))) {
        clip.driver = playbackKind == 1 ? "Body" : "Animator";
        refresh = true;
    }

    if (clip.driver == "Body") {
        if (ImGui::BeginCombo("身体クリップ", clip.clipName.empty() ? "クリップを選択" : clip.clipName.c_str())) {
            std::error_code error;
            std::vector<std::string> assets;
            fs::directory_iterator it("Resources/json/animation_clip", error), end;

            while (!error && it != end) {
                if (it->path().extension() == ".json")
                    assets.push_back(it->path().stem().string());
                it.increment(error);
            }

            std::sort(assets.begin(), assets.end());

            for (const auto& asset : assets) {
                if (ImGui::Selectable(asset.c_str(), clip.clipName == asset)) {
                    clip.clipName = asset;
                    BodyAnimationClip body;

                    // 元の素材尺を再生倍率で割った秒数を、選択直後のタイムライン上の区間長にする。
                    if (body.Load(BodyAnimationClip::ResolveAssetPath(asset))) {
                        clip.duration = body.GetDuration() / std::max(0.01f, clip.playbackSpeed);
                        clip.loop = body.IsLoopDefault();
                    }

                    refresh = true;
                }
            }

            if (assets.empty())
                ImGui::TextDisabled("保存済みクリップがありません");
            ImGui::EndCombo();
        }

        // 再読込時に元クリップを取得できれば、その長さを倍率で割ってタイムラインへ戻す。
        if (ImGui::Button("再読込・元の長さに合わせる")) {
            BodyAnimationClip body;

            if (body.Load(BodyAnimationClip::ResolveAssetPath(clip.clipName))) {
                clip.duration = body.GetDuration() / std::max(0.01f, clip.playbackSpeed);
            }

            refresh = true;
        }

        ImGui::TextWrapped("移動・当たり判定は変更せず、見た目の伸縮・回転・ずれ・せん断を再生します。ループ周期は元ク"
                           "リップの長さです。同じ対象で重なる区間はリストの後を優先します。");
    } else {
        if (ImGui::InputText("Driver", driver, sizeof(driver))) {
            clip.driver = driver;
            refresh = true;
        }

        if (ImGui::InputText("Animation / State", clipName, sizeof(clipName))) {
            clip.clipName = clipName;
            refresh = true;
        }
    }

    refresh |= ImGui::Checkbox("有効##Animation", &clip.enabled);
    ImGui::SameLine();
    refresh |= ImGui::Checkbox("Mute##Animation", &clip.muted);
    ImGui::SameLine();
    refresh |= ImGui::Checkbox("Loop##Animation", &clip.loop);
    refresh |= ImGui::DragFloat("開始時刻##Animation", &clip.startTime, 0.01f, 0.0f, 600.0f, "%.3f sec",
                                ImGuiSliderFlags_AlwaysClamp);
    refresh |= ImGui::DragFloat("長さ##Animation", &clip.duration, 0.01f, 0.05f, 600.0f, "%.3f sec",
                                ImGuiSliderFlags_AlwaysClamp);
    refresh |= ImGui::DragFloat("再生速度##Animation", &clip.playbackSpeed, 0.01f, 0.0f, 8.0f, "%.2fx",
                                ImGuiSliderFlags_AlwaysClamp);
    refresh |= ImGui::DragFloat("Blend In##Animation", &clip.blendInDuration, 0.01f, 0.0f, 5.0f, "%.3f sec",
                                ImGuiSliderFlags_AlwaysClamp);
    const char* easingNames[] = {"Linear", "Ease In", "Ease Out", "Ease In Out", "Smoother Step"};
    refresh |= ImGui::Combo("Blend補間##Animation", &clip.easing, easingNames, IM_ARRAYSIZE(easingNames));
    refresh |= ImGui::Checkbox("停止時に元のStateへ戻す##Animation", &clip.restoreOnStop);
    ImGui::TextWrapped("Animator方式はState名を指定します。身体変形は上の一覧から選択します。それ以外の専用Driverにはゲ"
                       "ーム側Callbackが必要です。");
    if (refresh) {
        RefreshPlayer(true);
    }

    if (ImGui::Button(ICON_FA_TRASH " Animation Clip削除", ImVec2(-1.0f, 0.0f))) {
        RemoveSelectedTrack();
    }
#endif
}

void GhostDirector::DrawAudioClipEditor() {
    // 音素材の再生開始と長さを映像・VFXと同じ時刻軸で編集する。
#ifdef USE_IMGUI
    if (ImGui::Button(ICON_FA_PLUS_CIRCLE " Audio Clip追加", ImVec2(-1.0f, 0.0f))) {
        CinematicAudioClipData clip;
        clip.name = "Audio Clip";
        clip.startTime = currentScrubTime_;
        sequence_.audioClips.push_back(clip);
        selectedTrackKind_ = 4;
        selectedTrackIndex_ = static_cast<std::int32_t>(sequence_.audioClips.size()) - 1;
        selectedKeyIndex_ = -1;
        RefreshPlayer(true);
    }

    for (std::int32_t index = 0; index < static_cast<std::int32_t>(sequence_.audioClips.size()); ++index) {
        const auto& clip = sequence_.audioClips[index];
        ImGui::PushID(40000 + index);

        if (ImGui::Selectable(clip.name.c_str(), selectedTrackKind_ == 4 && selectedTrackIndex_ == index)) {
            selectedTrackKind_ = 4;
            selectedTrackIndex_ = index;
            selectedKeyIndex_ = -1;
        }

        ImGui::PopID();
    }

    // 音の一覧から有効な行を選んだときに、音IDと開始・長さを設定できる。
    if (selectedTrackKind_ != 4 || selectedTrackIndex_ < 0 ||
        selectedTrackIndex_ >= static_cast<std::int32_t>(sequence_.audioClips.size())) {
        return;
    }

    auto& clip = sequence_.audioClips[selectedTrackIndex_];
    char name[128]{};
    strncpy_s(name, sizeof(name), clip.name.c_str(), _TRUNCATE);
    if (ImGui::InputText("Clip名##Audio", name, sizeof(name)))
        clip.name = name;
    // 登録済みの音声 ID を割り当てる。既定のクリップ名だけ素材の表示名へ置き換える。
    const char* audioLabel = clip.audioId.empty() ? "(未設定)" : clip.audioId.c_str();

    if (ImGui::BeginCombo("Audio ID", audioLabel)) {
        for (const auto& entry : CinematicPlayer::GetAudioEntries()) {
            if (ImGui::Selectable(entry.id.c_str(), clip.audioId == entry.id)) {
                clip.audioId = entry.id;

                if (clip.name == "Audio Clip") {
                    clip.name = entry.displayName.empty() ? entry.id : entry.displayName;
                }
            }
        }

        ImGui::EndCombo();
    }

    ImGui::Checkbox("有効##Audio", &clip.enabled);
    ImGui::SameLine();
    ImGui::Checkbox("Mute##Audio", &clip.muted);
    ImGui::SameLine();
    ImGui::Checkbox("Loop##Audio", &clip.loop);
    ImGui::DragFloat("開始時刻##Audio", &clip.startTime, 0.01f, 0.0f, 600.0f, "%.3f sec");
    ImGui::DragFloat("長さ##Audio", &clip.duration, 0.01f, 0.05f, 600.0f, "%.3f sec");
    // 音量は素材に掛ける倍率として設定する。素材選択とは別に調整できる。
    ImGui::SliderFloat("音量##Audio", &clip.volume, 0.0f, 2.0f, "%.2f");
    ImGui::TextDisabled("スクラブ中は発音せず、再生ヘッドが開始時刻を通過した時だけ鳴ります。");

    if (ImGui::Button(ICON_FA_TRASH " Audio Clip削除", ImVec2(-1.0f, 0.0f))) {
        RemoveSelectedTrack();
    }
#endif
}

void GhostDirector::DrawSignalEditor() {
    // ゲームロジックへ渡すSignalを時刻上に置き、演出の外部連携点にする。
#ifdef USE_IMGUI
    if (ImGui::Button(ICON_FA_PLUS_CIRCLE " Signal追加", ImVec2(-1.0f, 0.0f))) {
        CinematicSignalMarker signal;
        signal.name = "Signal";
        signal.time = currentScrubTime_;
        sequence_.signals.push_back(signal);
        selectedTrackKind_ = 5;
        selectedTrackIndex_ = static_cast<std::int32_t>(sequence_.signals.size()) - 1;
        selectedKeyIndex_ = -1;
        RefreshPlayer(true);
    }

    for (std::int32_t index = 0; index < static_cast<std::int32_t>(sequence_.signals.size()); ++index) {
        const auto& signal = sequence_.signals[index];
        ImGui::PushID(50000 + index);

        if (ImGui::Selectable(signal.name.c_str(), selectedTrackKind_ == 5 && selectedTrackIndex_ == index)) {
            selectedTrackKind_ = 5;
            selectedTrackIndex_ = index;
            selectedKeyIndex_ = -1;
            // マーカー選択では画面上の時計だけを移動させ、ゲームのSignal処理は起動しない。
            currentScrubTime_ = signal.time;
        }

        ImGui::PopID();
    }

    // Signalを指す有効な番号があるときだけ、ID・引数・発火時刻を編集する。
    if (selectedTrackKind_ != 5 || selectedTrackIndex_ < 0 ||
        selectedTrackIndex_ >= static_cast<std::int32_t>(sequence_.signals.size())) {
        return;
    }

    // タイムラインで表示する名前と、再生時に外部へ渡す ID・引数を別項目として保持する。
    auto& signal = sequence_.signals[selectedTrackIndex_];
    char name[128]{};
    char signalId[128]{};
    char payload[256]{};
    strncpy_s(name, sizeof(name), signal.name.c_str(), _TRUNCATE);
    strncpy_s(signalId, sizeof(signalId), signal.signal.c_str(), _TRUNCATE);
    strncpy_s(payload, sizeof(payload), signal.payload.c_str(), _TRUNCATE);
    if (ImGui::InputText("Marker名", name, sizeof(name)))
        signal.name = name;
    if (ImGui::InputText("Signal ID", signalId, sizeof(signalId)))
        signal.signal = signalId;
    if (ImGui::InputText("Payload", payload, sizeof(payload)))
        signal.payload = payload;
    DrawObjectBindingEditor("Signal対象", signal.binding, false, true);
    ImGui::Checkbox("有効##Signal", &signal.enabled);

    if (ImGui::DragFloat("時刻##Signal", &signal.time, 0.01f, 0.0f, 600.0f, "%.3f sec")) {
        currentScrubTime_ = signal.time;
    }

    ImGui::TextDisabled("Signalは通常再生で時刻を通過した時だけ発火します。スクラブでは発火しません。");

    if (ImGui::Button(ICON_FA_TRASH " Signal削除", ImVec2(-1.0f, 0.0f))) {
        RemoveSelectedTrack();
    }
#endif
}

void GhostDirector::ResetTimelineInteraction() {
    timelineKeyDrag_ = {};
    timelineScrubbing_ = false;
    // 別の演出を開いた後は以前のキーをUndoの対象にしない。
    timelineDocument_ = std::make_shared<std::int32_t>(0);
}

float* GhostDirector::GetEditableClipStart(std::int32_t kind, std::int32_t index) {
    // 時刻を直接編集できるVFX・カット・音に限って、開始秒の保存先を返す。
    if (index < 0) return nullptr;
    const auto i = static_cast<size_t>(index);
    if (kind == 1 && i < sequence_.vfxTracks.size()) {
        auto& track = sequence_.vfxTracks[i];
        // Signal連動および王冠専用VFXは通常のタイムラインドラッグで開始秒を変更しない。
        if (!track.startSignal.empty() || sequence_.name == "crown_defeat_vfx" || sequence_.name == "crown_finale_vfx")
            return nullptr;
        return &track.startTime;
    }
    if (kind == 2 && i < sequence_.cameraShots.size()) return &sequence_.cameraShots[i].startTime;
    if (kind == 4 && i < sequence_.audioClips.size()) return &sequence_.audioClips[i].startTime;
    return nullptr;
}

void GhostDirector::CommitTimelineKeyDrag() {
    const auto drag = timelineKeyDrag_;
    // クリックだけの操作や丸めた結果が元と同じ場合は、Undoの履歴を増やさない。
    if (!drag.moved || drag.originalTime == drag.proposedTime) return;
    if (drag.clipKind != 0) {
        // 別の演出ファイルを開いた場合は古い履歴の対象が失効する。行番号だけで現在のファイルを編集しない。
        const std::weak_ptr<std::int32_t> document = timelineDocument_;
        const auto apply = [this, document, drag](float expected, float seconds) {
            if (document.expired()) return;
            auto* start = GetEditableClipStart(drag.clipKind, drag.track);
            // 同じ行でも開始時刻が前提と違う場合は変更を適用しない。UndoとRedoの双方で直前の値が一致することを要求する。
            if (!start || *start != expected) return;
            *start = seconds;
            currentScrubTime_ = seconds;
            RefreshPlayer(true);
            nextDirtyCheck_ = 0.0;
        };
        auto* start = GetEditableClipStart(drag.clipKind, drag.track);
        if (!start || *start != drag.originalTime) return;
        apply(drag.originalTime, drag.proposedTime);
        EditorTransaction transaction;
        transaction.label = "演出クリップの開始時刻変更";
        transaction.undo = [apply, drag] { apply(drag.proposedTime, drag.originalTime); };
        transaction.redo = [apply, drag] { apply(drag.originalTime, drag.proposedTime); };
        EditorTransactionManager::GetInstance()->Register(std::move(transaction));
        return;
    }
    // 移動キーはトラック・キーの範囲、ロック状態、操作開始時の時刻が一致する場合にだけ確定する。
    if (drag.track < 0 || drag.track >= static_cast<std::int32_t>(sequence_.transformTracks.size())) return;

    const auto& track = sequence_.transformTracks[drag.track];
    if (track.locked || drag.key < 0 || drag.key >= static_cast<std::int32_t>(track.keys.size()) ||
        track.keys[drag.key].time != drag.originalTime || drag.originalTime == drag.proposedTime) return;

    const std::weak_ptr<std::int32_t> document = timelineDocument_;
    const auto apply = [this, document, drag, name = track.name](float expected, float seconds) {
        // 同じ文書が有効で、同名のトラックと元の時刻が一致するキーにだけ履歴を適用する。
        if (document.expired() || drag.track >= static_cast<std::int32_t>(sequence_.transformTracks.size())) return;
        auto& target = sequence_.transformTracks[drag.track];
        if (target.name != name || drag.key >= static_cast<std::int32_t>(target.keys.size()) ||
            target.keys[drag.key].time != expected) return;
        // 同じ行に後からキーが追加された場合も、キーの順序を壊さない。
        if ((drag.key > 0 && seconds <= target.keys[drag.key - 1].time) ||
            (drag.key + 1 < static_cast<std::int32_t>(target.keys.size()) && seconds >= target.keys[drag.key + 1].time)) return;
        target.keys[drag.key].time = seconds;
        nextDirtyCheck_ = 0.0;
        // 保存するキーはトラック内の秒数。プレビューの時計にはトラックの開始を足した全体時刻を渡す。
        currentScrubTime_ = sequence_.GetTransformTimelineTime(target, seconds);
        EvaluatePreviewAtCurrentTime();
    };

    apply(drag.originalTime, drag.proposedTime);
    // 並び順などの条件で適用できなかった場合は、Undoの項目も追加しない。
    if (track.keys[drag.key].time != drag.proposedTime) return;
    EditorTransaction transaction;
    transaction.label = "演出の移動キーの時刻変更";
    transaction.undo = [apply, drag] { apply(drag.proposedTime, drag.originalTime); };
    transaction.redo = [apply, drag] { apply(drag.originalTime, drag.proposedTime); };
    EditorTransactionManager::GetInstance()->Register(std::move(transaction));
}

void GhostDirector::AddVfxTrack(const std::string& assetKey, float startTime) {
    CinematicVfxTrackData track;
    track.name = assetKey.empty() ? "VFX Track" : assetKey.substr(assetKey.find_last_of('/') + 1);
    track.sequenceName = assetKey;
    track.startTime = startTime;
    // 仮空間で置いたVFXには、最初から仮の役者を発生対象として割り当てる。
    if (studioEnabled_) track.binding = {"$Actor", -1};
    sequence_.vfxTracks.push_back(std::move(track));
    selectedTrackKind_ = 1;
    // 追加した素材をそのまま調整できるように選択し、再生位置も開始秒へ移す。
    selectedTrackIndex_ = static_cast<std::int32_t>(sequence_.vfxTracks.size()) - 1;
    selectedKeyIndex_ = -1;
    currentScrubTime_ = startTime;
    RefreshPlayer(true);
}

void GhostDirector::DrawTimelineVfxPalette() {
#ifdef USE_IMGUI
    const auto refresh = [this] {
        timelineVfxAssets_ = JsonAssetBrowser::ListKeys(fs::path(kVfxDirectory).parent_path());
    };
    // パレットを開いた時点で素材一覧を取得し、閉じている間は列挙もドラッグ開始も行わない。
    if (ImGui::SmallButton(showTimelineVfxPalette_ ? "VFX素材を閉じる" : "VFX素材を開く")) {
        showTimelineVfxPalette_ = !showTimelineVfxPalette_;
        if (showTimelineVfxPalette_) refresh();
    }
    if (!showTimelineVfxPalette_) return;

    const float width = std::clamp(ImGui::GetContentRegionAvail().x * 0.28f, 100.0f, 285.0f);
    if (ImGui::BeginChild("##TimelineVfxPalette", ImVec2(width, 0.0f), true)) {
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##VfxSearch", "素材名・フォルダー名で検索", timelineVfxSearch_, sizeof(timelineVfxSearch_));
        if (ImGui::SmallButton("一覧を更新")) refresh();
        ImGui::TextWrapped("素材を時間軸へドラッグ");
        ImGui::BeginDisabled(player_.IsPlaying());
        for (const auto& key : timelineVfxAssets_) {
            if (!std::strstr(key.c_str(), timelineVfxSearch_)) continue;
            ImGui::Selectable(key.c_str());
            if (ImGui::BeginDragDropSource()) {
                ImGui::SetDragDropPayload(kTimelineVfxPayload, key.c_str(), key.size() + 1);
                ImGui::TextUnformatted(key.c_str());
                ImGui::EndDragDropSource();
            }
        }
        ImGui::EndDisabled();
    }
    ImGui::EndChild();
    ImGui::SameLine();
#endif
}

void GhostDirector::DrawTimelineCanvas() {
    // 異なる種類のトラックを一つの時間軸に描き、選択とスクラブ位置を共有する。
#ifdef USE_IMGUI
    // すべてのトラック種別を同じ秒数スケールへ投影し、行ごとに選択と時刻編集を処理します。
    constexpr float kLabelWidth = 230.0f;
    constexpr float kHeaderHeight = 28.0f;
    constexpr float kRowHeight = 36.0f;

    // 種類別配列の件数を合算し、一本の時間軸へ連結した行番号を作ります。
    const std::int32_t transformCount = static_cast<std::int32_t>(sequence_.transformTracks.size());
    const std::int32_t cameraCount = static_cast<std::int32_t>(sequence_.cameraShots.size());
    const std::int32_t animationCount = static_cast<std::int32_t>(sequence_.animationClips.size());
    const std::int32_t vfxCount = static_cast<std::int32_t>(sequence_.vfxTracks.size());
    const std::int32_t audioCount = static_cast<std::int32_t>(sequence_.audioClips.size());
    const std::int32_t signalCount = static_cast<std::int32_t>(sequence_.signals.size());
    const std::int32_t authoredRowCount = transformCount + cameraCount + animationCount + vfxCount + audioCount + signalCount;
    // 上から数えた行を、選択とドラッグで使う既存の種類IDと配列位置に変換する。
    const auto resolveTrack = [&](std::int32_t row) -> std::pair<std::int32_t, std::int32_t> {
        if (row >= 0) {
            const std::pair<std::int32_t, std::int32_t> trackGroups[] = {
                {0, transformCount}, {2, cameraCount}, {3, animationCount},
                {1, vfxCount}, {4, audioCount}, {5, signalCount}
            };
            for (const auto& [kind, count] : trackGroups) {
                if (row < count) {
                    return {kind, row};
                }
                row -= count;
            }
        }
        return {-1, -1};
    };
    const std::int32_t rowCount = std::max(1, authoredRowCount);
    const float duration = std::max(1.0f, GetScenarioDuration());
    const float contentWidth =
        std::max(ImGui::GetContentRegionAvail().x, kLabelWidth + duration * timelinePixelsPerSecond_ + 120.0f);
    const float contentHeight = kHeaderHeight + kRowHeight * rowCount + 16.0f;

    ImGui::BeginChild("##CinematicTimelineScroll", ImVec2(0.0f, 0.0f), true, ImGuiWindowFlags_HorizontalScrollbar);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##CinematicTimelineCanvas", ImVec2(contentWidth, contentHeight));
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 end(origin.x + contentWidth, origin.y + contentHeight);
    drawList->AddRectFilled(origin, end, IM_COL32(24, 27, 34, 255));
    drawList->AddRectFilled(origin, ImVec2(origin.x + kLabelWidth, end.y), IM_COL32(35, 39, 48, 255));
    drawList->AddLine(ImVec2(origin.x + kLabelWidth, origin.y), ImVec2(origin.x + kLabelWidth, end.y),
                      IM_COL32(105, 115, 135, 255), 1.0f);

    // 掴んでいる帯は候補時刻だけで描く。保存データへの反映はマウスを離したときに行う。
    const auto dragTime = [this](std::int32_t kind, std::int32_t index, float seconds) {
        const auto& drag = timelineKeyDrag_;
        return drag.moved && drag.clipKind == kind && drag.track == index ? drag.proposedTime : seconds;
    };

    // 全トラックで共有する秒目盛りを先に描き、各行のClipやSignalをその上へ重ねます。
    const std::int32_t secondCount = static_cast<std::int32_t>(std::ceil(duration));

    for (std::int32_t second = 0; second <= secondCount; ++second) {
        const float x = origin.x + kLabelWidth + second * timelinePixelsPerSecond_;
        drawList->AddLine(ImVec2(x, origin.y), ImVec2(x, end.y), IM_COL32(70, 76, 90, 180), 1.0f);
        char label[32];
        sprintf_s(label, "%ds", second);
        drawList->AddText(ImVec2(x + 4.0f, origin.y + 5.0f), IM_COL32(180, 188, 205, 255), label);
    }

    // 行の順序はTransform、Camera、Animation、VFX、Audio、Signalで固定します。
    for (std::int32_t row = 0; row < rowCount; ++row) {
        const float y0 = origin.y + kHeaderHeight + row * kRowHeight;
        const float y1 = y0 + kRowHeight;

        if ((row % 2) == 0) {
            drawList->AddRectFilled(ImVec2(origin.x, y0), ImVec2(end.x, y1), IM_COL32(255, 255, 255, 7));
        }

        drawList->AddLine(ImVec2(origin.x, y1), ImVec2(end.x, y1), IM_COL32(60, 65, 78, 180), 1.0f);

        // 行番号を種類ごとの配列Indexへ戻して、移動キー・Camera Shot・素材Clipを描き分けます。
        const auto [kind, trackIndex] = resolveTrack(row);
        if (kind == 0) {
            const auto& track = sequence_.transformTracks[trackIndex];
            const bool selected = selectedTrackKind_ == 0 && selectedTrackIndex_ == trackIndex;
            const ImU32 textColor = selected ? IM_COL32(255, 230, 110, 255) : IM_COL32(215, 220, 230, 255);
            drawList->AddText(ImVec2(origin.x + 9.0f, y0 + 9.0f), textColor, track.name.c_str());
            const float startX = origin.x + kLabelWidth + sequence_.GetTransformTimelineTime(track, 0.0f) * timelinePixelsPerSecond_;
            const float trackDuration = std::max(0.05f, GetTransformTrackDuration(trackIndex));
            const float finishX = origin.x + kLabelWidth + sequence_.GetTransformTimelineTime(track, trackDuration) * timelinePixelsPerSecond_;
            const ImU32 clipColor = track.muted ? IM_COL32(75, 80, 92, 220) : IM_COL32(62, 145, 220, 220);
            drawList->AddRectFilled(ImVec2(startX, y0 + 6.0f), ImVec2(finishX, y1 - 6.0f), clipColor, 4.0f);

            for (std::int32_t keyIndex = 0; keyIndex < static_cast<std::int32_t>(track.keys.size()); ++keyIndex) {
                const bool dragging = timelineKeyDrag_.moved && timelineKeyDrag_.clipKind == 0 && timelineKeyDrag_.track == trackIndex &&
                    timelineKeyDrag_.key == keyIndex;
                const float time = dragging ? timelineKeyDrag_.proposedTime : track.keys[keyIndex].time;
                // 移動キーの時刻はトラック内の秒数なので、帯の開始位置を基準に描く。
                const float keyX = origin.x + kLabelWidth + sequence_.GetTransformTimelineTime(track, time) * timelinePixelsPerSecond_;
                const bool keySelected = selected && selectedKeyIndex_ == keyIndex;
                drawList->AddCircleFilled(ImVec2(keyX, (y0 + y1) * 0.5f), keySelected ? 6.0f : 4.5f,
                                          keySelected ? IM_COL32(255, 230, 90, 255) : IM_COL32(235, 245, 255, 255));
            }
        } else if (kind == 2) {
            const auto& shot = sequence_.cameraShots[trackIndex];
            const bool selected = selectedTrackKind_ == 2 && selectedTrackIndex_ == trackIndex;
            drawList->AddText(ImVec2(origin.x + 9.0f, y0 + 9.0f),
                              selected ? IM_COL32(120, 235, 255, 255) : IM_COL32(215, 220, 230, 255),
                              shot.name.c_str());
            // カメラを切り替えて使う区間を、ショットの開始と継続時間で描く。
            const float startX = origin.x + kLabelWidth + dragTime(2, trackIndex, shot.startTime) * timelinePixelsPerSecond_;
            const float finishX = startX + std::max(0.05f, shot.duration) * timelinePixelsPerSecond_;
            const ImU32 color = shot.muted ? IM_COL32(75, 80, 92, 220) : IM_COL32(45, 175, 205, 230);
            drawList->AddRectFilled(ImVec2(startX, y0 + 6.0f), ImVec2(finishX, y1 - 6.0f), color, 4.0f);
        } else if (kind == 3) {
            const auto& clip = sequence_.animationClips[trackIndex];
            const bool selected = selectedTrackKind_ == 3 && selectedTrackIndex_ == trackIndex;
            drawList->AddText(ImVec2(origin.x + 9.0f, y0 + 9.0f),
                              selected ? IM_COL32(255, 205, 105, 255) : IM_COL32(215, 220, 230, 255),
                              clip.name.c_str());
            // アニメーションは保存時刻を表示する。ここでは編集候補のドラッグ時刻を使わない。
            const float startX = origin.x + kLabelWidth + clip.startTime * timelinePixelsPerSecond_;
            const float finishX = startX + std::max(0.05f, clip.duration) * timelinePixelsPerSecond_;
            const ImU32 color = clip.muted ? IM_COL32(75, 80, 92, 220) : IM_COL32(220, 135, 45, 230);
            drawList->AddRectFilled(ImVec2(startX, y0 + 6.0f), ImVec2(finishX, y1 - 6.0f), color, 4.0f);
        } else if (kind == 1) {
            const auto& track = sequence_.vfxTracks[trackIndex];
            const bool selected = selectedTrackKind_ == 1 && selectedTrackIndex_ == trackIndex;
            drawList->AddText(ImVec2(origin.x + 9.0f, y0 + 9.0f),
                              selected ? IM_COL32(255, 210, 125, 255) : IM_COL32(215, 220, 230, 255),
                              track.name.c_str());
            // VFXはSignal連動を解決した実際の開始秒を表示する。ドラッグできる帯だけ候補時刻で上書きする。
            const float startX = origin.x + kLabelWidth + dragTime(1, trackIndex, sequence_.GetVfxStartTime(track)) * timelinePixelsPerSecond_;
            const float finishX = startX + std::max(0.1f, track.duration) * timelinePixelsPerSecond_;
            drawList->AddRectFilled(ImVec2(startX, y0 + 6.0f), ImVec2(finishX, y1 - 6.0f), IM_COL32(165, 85, 215, 220),
                                    4.0f);
        } else if (kind == 4) {
            const auto& clip = sequence_.audioClips[trackIndex];
            const bool selected = selectedTrackKind_ == 4 && selectedTrackIndex_ == trackIndex;
            drawList->AddText(ImVec2(origin.x + 9.0f, y0 + 9.0f),
                              selected ? IM_COL32(135, 255, 155, 255) : IM_COL32(215, 220, 230, 255),
                              clip.name.c_str());
            // 音の帯には設定された開始秒と表示用の継続幅を使う。
            const float startX = origin.x + kLabelWidth + dragTime(4, trackIndex, clip.startTime) * timelinePixelsPerSecond_;
            const float finishX = startX + std::max(0.05f, clip.duration) * timelinePixelsPerSecond_;
            const ImU32 color = clip.muted ? IM_COL32(75, 80, 92, 220) : IM_COL32(55, 175, 95, 230);
            drawList->AddRectFilled(ImVec2(startX, y0 + 6.0f), ImVec2(finishX, y1 - 6.0f), color, 4.0f);
        } else if (kind == 5) {
            const auto& signal = sequence_.signals[trackIndex];
            const bool selected = selectedTrackKind_ == 5 && selectedTrackIndex_ == trackIndex;
            drawList->AddText(ImVec2(origin.x + 9.0f, y0 + 9.0f),
                              selected ? IM_COL32(255, 135, 145, 255) : IM_COL32(215, 220, 230, 255),
                              signal.name.c_str());
            // Signalは持続する帯ではなく、指定時刻のマーカーとして描く。
            const float markerX = origin.x + kLabelWidth + signal.time * timelinePixelsPerSecond_;
            drawList->AddRectFilled(ImVec2(markerX - 3.0f, y0 + 5.0f), ImVec2(markerX + 3.0f, y1 - 5.0f),
                                    signal.enabled ? IM_COL32(235, 75, 85, 240) : IM_COL32(90, 90, 95, 220), 2.0f);
        }
    }

    // 選択中のスクラブ時刻をすべての種類の行に通る赤線で示します。
    const float playheadX = origin.x + kLabelWidth + currentScrubTime_ * timelinePixelsPerSecond_;
    drawList->AddLine(ImVec2(playheadX, origin.y), ImVec2(playheadX, end.y), IM_COL32(255, 82, 82, 255), 2.0f);
    drawList->AddTriangleFilled(ImVec2(playheadX - 6.0f, origin.y), ImVec2(playheadX + 6.0f, origin.y),
                                ImVec2(playheadX, origin.y + 9.0f), IM_COL32(255, 82, 82, 255));

    // 目盛りは連続スクラブ、移動行はキーを押したときだけドラッグを開始する。
    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !player_.IsPlaying()) {
        timelineKeyDrag_ = {};
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const std::int32_t row = static_cast<std::int32_t>(std::floor((mouse.y - origin.y - kHeaderHeight) / kRowHeight));
        timelineScrubbing_ = row < 0 && mouse.x >= origin.x + kLabelWidth;

        const auto [kind, trackIndex] = resolveTrack(row);
        // 行が選ばれていれば種別と番号を保持し、移動とカメラ行はシーン選択にも同期する。
        if (kind >= 0) {
            selectedTrackKind_ = kind;
            selectedTrackIndex_ = trackIndex;
            selectedKeyIndex_ = -1;
            if (kind == 0) {
                SelectTrackTarget(trackIndex);
            } else if (kind == 2) {
                if (editor_) {
                    if (engine::Object3D* target = ResolveTrackTarget(sequence_.cameraShots[selectedTrackIndex_].binding)) {
                        editor_->SetSelectedObject(target);
                    }
                }
            }
        }

        // ラベル領域では時刻を変えず、Clip側を押した場合だけ姿勢を再評価する。
        if (mouse.x >= origin.x + kLabelWidth) {
            currentScrubTime_ =
                std::clamp((mouse.x - origin.x - kLabelWidth) / timelinePixelsPerSecond_, 0.0f, duration);
            if (row >= 0 && row < transformCount && std::abs(mouse.y -
                (origin.y + kHeaderHeight + (row + 0.5f) * kRowHeight)) <= 10.0f) {
                const auto& track = sequence_.transformTracks[row];
                const float localTime = currentScrubTime_ - track.startTime;
                // クリックの許容幅を8ピクセルに保ち、拡大率に合わせて検索距離だけを秒へ変換する。
                float bestDistance = 8.0f / timelinePixelsPerSecond_;

                for (std::int32_t keyIndex = 0; keyIndex < static_cast<std::int32_t>(track.keys.size()); ++keyIndex) {
                    const float distance = std::abs(sequence_.GetTransformTimelineTime(track, track.keys[keyIndex].time) - currentScrubTime_);
                    if (distance <= bestDistance) {
                        bestDistance = distance;
                        selectedKeyIndex_ = keyIndex;
                    }
                }

                // 許容幅内のキーへ時刻を合わせる。移動を始められるのはロックされていない場合だけ。
                if (selectedKeyIndex_ >= 0) {
                    const float seconds = track.keys[selectedKeyIndex_].time;
                    currentScrubTime_ = sequence_.GetTransformTimelineTime(track, seconds);
                    if (!track.locked) {
                        timelineKeyDrag_ = {row, selectedKeyIndex_, timelinePixelsPerSecond_, seconds, seconds, false};
                    }
                }
            }

            if (row >= transformCount && row < authoredRowCount) {
                const std::int32_t kind = selectedTrackKind_;
                const std::int32_t index = selectedTrackIndex_;
                if (const auto* start = GetEditableClipStart(kind, index)) {
                    // 開始時刻を直接編集できるクリップだけ、画面上の帯を押したときにドラッグを開始する。
                    const float clipDuration = kind == 1 ? sequence_.vfxTracks[index].duration
                        : kind == 2 ? sequence_.cameraShots[index].duration : sequence_.audioClips[index].duration;
                    const float rowY = origin.y + kHeaderHeight + row * kRowHeight;
                    if (mouse.y >= rowY + 6.0f && mouse.y <= rowY + kRowHeight - 6.0f &&
                        currentScrubTime_ >= *start && currentScrubTime_ <= *start + std::max(kind == 1 ? 0.1f : 0.05f, clipDuration)) {
                        timelineKeyDrag_ = {index, -1, timelinePixelsPerSecond_, *start, *start, false, kind};
                    }
                }
            }

            EvaluatePreviewAtCurrentTime();
        }
    }

    if (ImGui::IsItemActive() && !player_.IsPlaying()) {
        // 目盛りから始めたスクラブ中は、横位置を時刻へ戻して姿勢を確認する。
        if (timelineScrubbing_) {
            currentScrubTime_ = std::clamp(
                (ImGui::GetIO().MousePos.x - origin.x - kLabelWidth) / timelinePixelsPerSecond_, 0.0f, duration);
            EvaluatePreviewAtCurrentTime();
        }

        auto& drag = timelineKeyDrag_;
        if (drag.clipKind != 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            constexpr float kFps = 60.0f;
            // ドラッグ開始時の表示倍率で横移動を秒へ換算する。結果を60コマ毎秒の境界に丸めて候補時刻にする。
            const float seconds = drag.originalTime + ImGui::GetMouseDragDelta().x / drag.pixelsPerSecond;
            drag.proposedTime = std::max(0.0f, std::round(seconds * kFps) / kFps);
            drag.moved = true;
        } else if (drag.clipKind == 0 && drag.track >= 0 && drag.track < transformCount &&
                   ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            const auto& track = sequence_.transformTracks[drag.track];
            if (!track.locked && drag.key >= 0 && drag.key < static_cast<std::int32_t>(track.keys.size())) {
                const auto& keys = track.keys;
                // 前後のキーを追い越さない。秒数の刻みは既存の60 fpsを使う。
                constexpr float kFrame = 1.0f / 60.0f;
                // 前後のキーから1コマ以上離す。ただし元のキーが既に近い場合は元時刻を許容範囲に含める。
                const float minTime = drag.key > 0 ? std::min(drag.originalTime, keys[drag.key - 1].time + kFrame) : 0.0f;
                const float maxTime = drag.key + 1 < static_cast<std::int32_t>(keys.size())
                    ? std::max(drag.originalTime, keys[drag.key + 1].time - kFrame) : std::max(120.0f, drag.originalTime);
                const float seconds = sequence_.GetTransformTimelineTime(track, drag.originalTime) +
                    ImGui::GetMouseDragDelta().x / drag.pixelsPerSecond;
                const float snapped = std::round(seconds / kFrame) * kFrame;
                drag.proposedTime = std::clamp(sequence_.GetTransformKeyTime(track, snapped), minTime, maxTime);
                drag.moved = true;
            }
        }
    } else {
        if (ImGui::IsItemDeactivated() && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && !player_.IsPlaying())
            // 表示上の候補時刻は、停止中にマウスを離したときだけ確定する。
            CommitTimelineKeyDrag();
        timelineKeyDrag_ = {};
        timelineScrubbing_ = false;
    }

    // ラベル領域へのドロップでは開始時刻が決まらないため、時間軸上だけを受け付ける。
    if (!player_.IsPlaying() && ImGui::GetIO().MousePos.x >= origin.x + kLabelWidth &&
        ImGui::BeginDragDropTarget()) {
        if (const auto* payload = ImGui::AcceptDragDropPayload(kTimelineVfxPayload)) {
            const auto* key = static_cast<const char*>(payload->Data);
            const float seconds = (ImGui::GetIO().MousePos.x - origin.x - kLabelWidth) / timelinePixelsPerSecond_;
            // 終端文字のある素材IDを受け取った場合だけ、落とした位置を60Hzの時刻へ丸めてVFXを配置する。
            if (key && payload->DataSize > 1 && key[payload->DataSize - 1] == '\0') {
                constexpr float kFps = 60.0f;
                AddVfxTrack(std::string(key, payload->DataSize - 1), std::round(seconds * kFps) / kFps);
            }
        }
        ImGui::EndDragDropTarget();
    }

    ImGui::EndChild();
#endif
}

} // namespace engine
