#include "engine/graphics/3d/material/MaterialType.h"
#ifdef USE_IMGUI
#include <cstdint>
#include "game/editor/ActorDebugPanel.h"
#include <numbers>
#include "game/editor/EnemyAttackPreviewRegistry.h"
#include "SceneManager.h"
#include "ProjectWindow.h"
#include "BaseEnemy.h"
#include "Player.h"
#include "MeshEffectManager.h"
#include "game/system/combat/BulletManager.h"
#include "CameraManager.h"
#include "Camera.h"
#include "ModelManager.h"
#include "BaseScene.h"
#include "MeshRenderer.h"
#include "GpuParticleManager.h"
#include "EditorManager.h"
#include "game/actor/combat/AttackSequence.h"
#include "game/actor/combat/AttackPlacementMath.h"
#include <cmath>
#include <algorithm>
#include <cctype>
#include <filesystem>
#ifdef USE_IMGUI
#include "imgui.h"
#include "ImGuizmo.h"

namespace {
bool EditText(const char* label, std::string& text) {
    // ImGui用の終端付きバッファへ現在値を写し、文字入力に変更があったときだけ呼び出し元へ戻す。
    char buffer[1024]{};
    text.copy(buffer, sizeof(buffer) - 1);
    if (!ImGui::InputText(label, buffer, sizeof(buffer)))
        return false;
    text = buffer;
    return true;
}

// 実行時に使う素材IDはフォルダーを含み、表示用の末尾名とは分ける。
std::string AssetKey(const std::string& file, const char* root) {
    auto relative = std::filesystem::path(file).lexically_relative(root);
    return relative.replace_extension().generic_string();
}

bool SelectJson(const char* label, const char* directory, std::string& path, engine::ProjectWindow* assets = nullptr) {
    // JSONを名前で絞り込み、表示範囲に入った候補だけサムネイルを要求する。
    bool changed = false;
    const std::string selectedName = path.empty() ? "選択してください" : std::filesystem::path(path).stem().string();

    if (ImGui::BeginCombo(label, selectedName.c_str())) {
        static char sSearch[128]{};
        ImGui::InputText("素材名で検索", sSearch, sizeof(sSearch));
        std::error_code error;
        std::vector<std::string> paths;

        for (std::filesystem::recursive_directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
            // 再帰列挙の候補はJSONだけとし、検索語が設定されていれば一致するパスへ絞る。
            if (it->path().extension() == ".json")
                paths.push_back(it->path().generic_string());
        std::sort(paths.begin(), paths.end());

        for (const auto& candidate : paths) {
            if (sSearch[0] && candidate.find(sSearch) == std::string::npos)
                continue;
            ImGui::PushID(candidate.c_str());

            // 素材画面が渡されたときにサムネイルを要求し、未取得なら同じ大きさの空欄を置く。
            if (assets) {
                const uint64_t texture = ImGui::IsRectVisible(ImVec2(64, 64)) ? assets->GetEffectThumbnailGpuPtr(candidate) : 0;
                if (texture)
                    ImGui::Image(static_cast<ImTextureID>(texture), ImVec2(64, 64));
                else ImGui::Dummy(ImVec2(64, 64));
                ImGui::SameLine();
            }

            // 同名の素材でもパスで選択を区別し、一覧には短い名前を表示する。
            const std::string name = std::filesystem::path(candidate).stem().string();

            if (ImGui::Selectable(name.c_str(), candidate == path, 0, ImVec2(0, assets ? 64.0f : 0.0f))) {
                path = candidate;
                changed = true;
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", candidate.c_str());
            ImGui::PopID();
        }

        ImGui::EndCombo();
    }

    // 選択済み素材には大きいプレビューを出し、素材の編集後に再生成できるようにする。
    if (assets && !path.empty()) {
        if (const auto texture = assets->GetEffectThumbnailGpuPtr(path))
            ImGui::Image(static_cast<ImTextureID>(texture), ImVec2(128, 128));
        else ImGui::TextDisabled("素材の画像を生成中");
        if (ImGui::SmallButton("素材を撮り直す"))
            assets->InvalidatePresetThumbnail("@effect:" + path);
    }

    return changed;
}
}
#endif

void ActorDebugPanel::StopPlacementPreview() {
    // 未確定のギズモ操作を履歴へ閉じ、仮配置のObjectとGPUプレビューを同時に片付けます。
    // ドラッグ中に閉じる場合も変更前の定義を履歴へ登録してから、ギズモの操作状態を解除する。
    if (placementGizmoUsing_) {
        authoringGestureOpen_ = false;
        RememberSequenceEdit(placementGestureBefore_);
        placementGizmoUsing_ = false;
        authoringGestureOpen_ = false;
    }

    engine::GpuParticleManager::GetInstance()->ClearAuthoringPreview();

    // プレビューが現シーンに残っている場合だけ配置物を削除し、隠していた術者とダミーの表示を戻します。
    if (sceneManager_ && sceneManager_->GetCurrentScene() == previewScene_ && previewScene_) {
        // 仮配置物の除去を予約し、このパネルの管理リストからも外す。
        if (placementObject_) {
            previewScene_->RequestRemoveObject(placementObject_);
            std::erase(spawnedPreviewObjects_, placementObject_);
        }

        if (previewEnemy_)
            previewEnemy_->SetIsVisible(true);
        if (previewPlayer_)
            previewPlayer_->SetIsVisible(true);
        if (previewTarget_)
            previewTarget_->SetIsVisible(showTarget_);
    }

    // 仮配置の参照と一時エフェクトの範囲を解除し、次の開始時に古い状態を使わないようにします。
    placementObject_ = nullptr;
    placementGpuSignature_.clear();
    placementMessage_.clear();
    // 作成済みのメッシュエフェクト範囲があれば停止し、作成前の状態へ戻す。
    if (placementScope_)
        engine::MeshEffectManager::GetInstance()->StopEffectScope(placementScope_);
    placementScope_ = 0;
    placementPreset_.clear();
    placementPreview_ = false;
}

void ActorDebugPanel::BeginPlacementPreview() {
    // 本編再生中の配置を拒否し、現在の編集内容から専用プレビューを作り直します。
    if (!IsCurrentSceneReady() || sceneManager_->IsPlaying()) {
        profileStatus_ = "編集モードのSceneを開いてから配置を確認してください。";
        return;
    }

    // 以前のプレビューObjectと一時状態を捨て、選択中の攻撃だけで再生成します。
    authoringActorSelected_ = false;
    draftRefreshPending_ = false;
    ClearPreviewTransientState();
    RemovePreviewObjects();
    enabled_ = true;
    CreatePreviewObjects();
    playing_ = false;
    placementPreview_ = true;
    placementTime_ = selectedTrack_ <= -2 ? 0.15f : 0.0f;
    // 通常トラックは表示区間の途中を初期姿勢にし、発射イベントは短い時刻で確認します。
    if (const auto* attack = GetSelectedAttackDefinition(); attack && selectedTrack_ >= 0 &&
        selectedTrack_ < static_cast<std::int32_t>(attack->sequence.tracks.size())) {
        const auto& track = attack->sequence.tracks[selectedTrack_];
        placementTime_ = (std::max)(0.01f, track.end - track.begin) * 0.4f;
    }

    UpdatePlacementPreview();
}

// 配置時刻における選択部品の姿勢を評価し、必要な仮弾・メッシュ・粒子を更新する。
void ActorDebugPanel::UpdatePlacementPreview() {
    const auto* attack = GetSelectedAttackDefinition();

    // 選択技が失われた場合は、古い部品を残さず配置確認を閉じる。
    if (!attack) {
        StopPlacementPreview();
        return;
    }

    // 作者が選んだ表示設定を術者と標的へ反映し、座標評価の前提を揃えます。
    engine::Object3D* actor = playerCopyMode_ ? static_cast<engine::Object3D*>(previewPlayer_) : static_cast<engine::Object3D*>(previewEnemy_);
    if (actor)
        actor->SetIsVisible(!hidePlacementActor_);
    if (previewTarget_)
        previewTarget_->SetIsVisible(!hidePlacementActor_ && showTarget_);
    engine::Vector3 position, rotation, scale;

    // 配置先の部品が削除されたり参照先を失ったりしたら、古い表示を残さずプレビューを閉じる。
    if (!GetPlacementTransform(position, rotation, scale)) {
        StopPlacementPreview();
        return;
    }
    // 負の選択番号は攻撃イベントを表すため、通常トラックとは別の表示物を評価します。
    if (selectedTrack_ <= -2) {
        const auto& event = attack->sequence.events[-2 - selectedTrack_];
        const auto part = ResolveProjectileComponent(*attack, event);

        if (event.operation == "projectile") {
            // 弾は本編へ発射せず、衝突しない仮オブジェクトをシーンに一つだけ置く。
            if (!placementObject_) {
                auto object = std::make_unique<engine::Object3D>();
                object->Initialize(previewScene_->GetObject3DCommon());
                object->SetName("AttackPlacementObject");
                object->SetClassName("EditorOnly");
                object->SetEditorInternal(true);
                object->SetCollisionAttribute(0);
                object->SetCollisionMask(0);
                object->SetIsLocked(true);
                placementObject_ = object.get();
                spawnedPreviewObjects_.push_back(object.get());
                previewScene_->AddObject(std::move(object));
            }

            // モデル変更時だけ読み替え、姿勢と外観は現在の配置値へ合わせる。
            if (placementPreset_ != part.model) {
                placementObject_->SetModel(part.model);
                placementPreset_ = part.model;
            }
            placementObject_->SetIsVisible(projectileSection_ < 3);
            placementObject_->SetTranslate(position);
            placementObject_->SetRotation(rotation);
            placementObject_->SetScale(scale);
            placementObject_->SetMaterialType(part.style == "fire" ? engine::MaterialType::kFire : engine::MaterialType::kStandard);
            const auto& a = part.appearance;
            placementObject_->SetColor({a.red,a.green,a.blue,a.alpha});
            placementObject_->SetEmissive(a.emissive);

            // 特殊材質用の値は、描画部品とパラメーター領域の両方を取得できた場合だけ設定する。
            if (auto* renderer = placementObject_->GetMeshRenderer()) if (auto* water = renderer->GetWaterParamData()) {
                water->effectType = 1;
                water->effectScale = a.effectScale;
                water->effectSoftness = a.softness;
                water->effectIntensity = a.intensity;
                water->billboardScale = a.billboardScale;
            }

            placementObject_->UpdateWorldMatrix(true);
        }

        // イベント種別と編集中の部位からGPU素材を選び、見た目だけを単独再生します。
        std::string primary;
        std::string secondary;
        if (event.operation == "gpu_vfx") {
            primary = event.preset;
        } else if (projectileSection_ == 3) {
            primary = part.trail;
            secondary = part.secondaryTrail;
        } else if (projectileSection_ == 4) {
            primary = part.impact;
            secondary = part.secondaryImpact;
        }
        AttackSequenceContext context;
        context.position = actor ? actor->GetTranslate() : engine::Vector3{};
        // ギズモの向きからイベント自身の回転を除き、発射方向は本編と同じ位置解決へ任せる。
        const float baseYaw = rotation.y - event.yawDegrees * (std::numbers::pi_v<float> / 180.0f);
        context.forward = {std::sin(baseYaw),0,std::cos(baseYaw)};
        context.ownerSize = previewBaseScale_;
        context.hasTarget = previewTarget_ != nullptr;
        if (previewTarget_)
            context.targetPosition = previewTarget_->GetTranslate();
        engine::Vector3 direction = ResolveAttackSequenceEmission(event,context,0,0).direction;
        const bool directed = event.operation == "gpu_vfx" ? event.directed : projectileSection_ == 3 && part.style == "fire";
        const float speed = event.operation == "gpu_vfx" ? event.particleSpeedScale : part.appearance.trailSpeedScale;
        // 炎の弾で飛行中の項目を選んでいる場合は、その表示に合わせてプレビューの粒子を切り替える。
        if (event.operation == "projectile" && projectileSection_ == 3 && part.style == "fire")
            direction = direction * -1;
        const auto signature = primary + "|" + secondary + "|" + std::to_string(position.x) + "|" +
            std::to_string(position.y) + "|" + std::to_string(position.z) + "|" + std::to_string(rotation.y) + "|" +
            std::to_string(placementTime_) + "|" + std::to_string(directed) + "|" + std::to_string(speed) + "|" +
            std::to_string(direction.x) + "|" + std::to_string(direction.y) + "|" + std::to_string(direction.z);
        // 素材・姿勢・時刻に変化があった時だけGPUプレビューを作り直します。
        if (signature != placementGpuSignature_) {
            placementGpuSignature_ = signature;
            auto* gpu = engine::GpuParticleManager::GetInstance();
            gpu->ClearAuthoringPreview();
            if (!primary.empty()) {
                placementMessage_ = "選択した素材の単独表示です。寿命を過ぎると粒子は見えません。";
            } else if (event.operation == "gpu_vfx" || projectileSection_ >= 3) {
                placementMessage_ = "GPU素材は未指定です。";
            } else {
                placementMessage_ = "生成Objectの配置確認です。衝突は発生しません。";
            }
            // 指定された粒子だけを個別に準備する。準備に失敗した素材はメッセージに記録する。
            for (const auto& preset : {primary, secondary}) if (!preset.empty()) {
                if (!gpu->ShowAuthoringPreview(preset, position, direction, directed,
                    speed, placementTime_)) placementMessage_ = "GPU素材を読み込めません（未登録、または単独表示非対応）: " + preset;
            }
        }

        return;
    }

    // 通常トラックのうちMesh VFXだけがここで実体を持ち、判定トラックはViewportへ任せます。
    if (selectedTrack_ < 0 || selectedTrack_ >= static_cast<std::int32_t>(attack->sequence.tracks.size()))
        return;
    const auto& track = attack->sequence.tracks[selectedTrack_];
    if (track.type != "mesh_vfx")
        return; // 判定はViewportに実寸の輪を表示します。
    auto* effects = engine::MeshEffectManager::GetInstance();

    // 素材の変更時は以前のスコープを止める。新しいスコープに素材を置いて時刻を評価する。
    if (placementPreset_ != track.preset || !placementScope_) {
        if (placementScope_)
            effects->StopEffectScope(placementScope_);
        placementScope_ = effects->CreateEffectScope();
        placementPreset_ = track.preset;

        // 読込失敗でもスコープとパスを保持し、毎フレーム再試行しません。
        if (!effects->StartTimelineEffect(placementScope_, track.preset)) {
            profileStatus_ = "素材を表示できません: " + track.preset;
            return;
        }

        profileStatus_ = "配置確認中: 位置・回転・大きさを変更できます。ファイルはまだ保存していません。";
    }

    // プリセットが用意できた後、術者の向きとキー時刻から世界座標を評価します。
    engine::Object3D* owner = playerCopyMode_ ? static_cast<engine::Object3D*>(previewPlayer_) : static_cast<engine::Object3D*>(previewEnemy_);
    // 発生基準になる術者を取得できない場合はワールド姿勢を評価しない。
    if (!owner)
        return;
    const float duration = (std::max)(0.01f, track.end - track.begin);
    placementTime_ = std::clamp(placementTime_, 0.0f, duration);
    std::string error;

    // 技の長さに対してトラックが無効なら、理由を表示して今回の姿勢適用を中断する。
    if (!track.Validate(attack->sequence.duration, &error)) {
        profileStatus_ = "配置確認を更新できません: " + error;
        return;
    }

    auto key = track.Evaluate(placementTime_);
    if (track.motion != "keyframed")
        key.position = track.keys.front().position;
    engine::Vector3 forward{0, 0, 1};

    // 標的が有効で術者と重なっていなければ、術者の前方に代えて標的方向を使う。
    if (previewTarget_) {
        engine::Vector3 offset = previewTarget_->GetTranslate() - owner->GetTranslate();
        offset.y = 0;
        if (engine::Math::Length(offset) > 0.0001f)
            forward = engine::Math::Normalize(offset);
    }

    // キーの右・上・前オフセットを術者基準の軸に展開して表示位置を作ります。
    const engine::Vector3 right{forward.z, 0, -forward.x};
    const engine::Vector3 worldPosition = owner->GetTranslate() + right * key.position[0] + engine::Vector3{0, key.position[1], 0} + forward * key.position[2];
    effects->EvaluateTimelineEffect(placementScope_, placementTime_, duration, worldPosition,
        {key.rotation[0], key.rotation[1] + std::atan2(forward.x, forward.z), key.rotation[2]},
        {key.scale[0], key.scale[1], key.scale[2]});
}

void ActorDebugPanel::ReloadAuthoringProfile() {
    const auto* selected = GetSelectedAttackDefinition();
    const std::string id = selected ? selected->id : "";
    EnemyAttackProfile loaded;
    std::string error;
    // 実行時と同じ経路で読み、旧保存先しかない場合も編集内容を再読込できるようにする。
    if (!loaded.LoadForEnemy(GetSelectedEnemyType(), &error) || loaded.attacks.empty()) {
        profileStatus_ = "再読込できません。編集中の内容は保持しました: " + error;
        return;
    }

    // 読み込み成功後に再生を止め、別の構成になった定義へ切り替えます。
    StopPreview();
    editableProfile_ = std::move(loaded);
    profileAttackIndex_ = 0;

    for (std::int32_t i = 0; i < static_cast<std::int32_t>(editableProfile_.attacks.size()); ++i)
        // 現在のモードに対応するBindingを先に探し、対象になり得る既定選択を決める。
        if (playerCopyMode_ == (editableProfile_.attacks[i].sequence.binding == "player_special")) {
            profileAttackIndex_ = i;
            break;
        }
    // 同じ技IDが残っていれば、形態に応じた既定選択よりも以前の選択を優先します。
    for (std::int32_t i = 0; i < static_cast<std::int32_t>(editableProfile_.attacks.size()); ++i)
        if (editableProfile_.attacks[i].id == id) {
            profileAttackIndex_ = i;
            break;
        }
    // 旧定義を指すトラック選択・操作履歴を捨て、次回の取得で保存済みの設定を使えるようにします。
    selectedTrack_ = -1;
    authoringUndo_.clear();
    authoringRedo_.clear();
    authoringGestureOpen_ = false;
    profileDirty_ = false;
    EnemyAttackProfile::InvalidateCache(GetSelectedEnemyType());
    ApplyRecommendedSettings();
    profileStatus_ = "保存済みの攻撃を開き直しました。保存先: " +
                     EnemyAttackProfile::GetDefaultPath(GetSelectedEnemyType());
}

void ActorDebugPanel::RememberSequenceEdit(const AttackSequenceDefinition& before) {
    // 連続ドラッグは一操作として扱い、Undoには操作開始前の状態だけを積みます。
    // 上限に達したら最古の履歴を捨て、新しく編集した場合はやり直し履歴も外す。
    if (!authoringGestureOpen_) {
        if (authoringUndo_.size() == 64)
            authoringUndo_.erase(authoringUndo_.begin());
        authoringUndo_.push_back(before);
        authoringRedo_.clear();
    }

    authoringGestureOpen_ = true;
    profileDirty_ = true;
    RequestDraftRefresh();
}

void ActorDebugPanel::RequestDraftRefresh() {
    // 自動反映では再生位置を退避し、連続編集を一度の再構築にまとめます。
    if (!autoApplyDraft_ || !useDraftProfile_ || !enabled_ || placementPreview_)
        return;
    // 連続する変更で退避した時刻を上書きせず、最初の変更直前の再生位置を保つ。
    if (!draftRefreshPending_) {
        draftRefreshTime_ = elapsedTime_;
        draftRefreshPlaying_ = playing_;
    }

    playing_ = false;
    draftRefreshPending_ = true;
    draftRefreshDelay_ = 0;
}

void ActorDebugPanel::PreviewDraft(bool keepTime) {
    // 保存前の定義を検証してから、必要なら同じ再生時刻へ戻して差を確認します。
    const auto* attack = GetSelectedAttackDefinition();

    // 有効な編集用シーンで、共通シーケンスを持つ攻撃だけ一時定義から動作確認できる。
    if (!attack || !attack->sequence.enabled || !IsCurrentSceneReady() || sceneManager_->IsPlaying()) {
        draftRefreshPending_ = false;
        profileStatus_ = "保存前の動作確認は共通攻撃を選び、編集モードで実行してください。";
        return;
    }

    // 設定の検証で失敗した場合は、未確定な定義から再生実体を作らない。
    if (!attack->sequence.Validate(&profileStatus_)) {
        draftRefreshPending_ = false;
        return;
    }
    // 再生成前に再生時刻と停止・再生の状態を取得し、保存前の定義をプレビュー用に複製します。
    float time = 0.0f;
    bool resume = true;
    if (keepTime) {
        // 遅延再生成を予約済みなら、時刻と再生状態を予約時点の値に戻す。
        if (draftRefreshPending_) {
            time = draftRefreshTime_;
            resume = draftRefreshPlaying_;
        } else {
            time = elapsedTime_;
            resume = playing_;
        }
    }
    draftRefreshPending_ = false;
    draftProfile_ = editableProfile_;
    useDraftProfile_ = true;

    if (!enabled_) {
        enabled_ = true;
        CreatePreviewObjects();
    }
    if (playerCopyMode_)
        SelectCopyProfileAction();
    // 必要なプレビュー実体を用意してから、選択中の技を指定時刻まで進めます。
    SeekPreview(time);
    playing_ = resume;
    profileStatus_ = "編集中の設定で動作確認中。JSONは保存していません。";
}

// 制作対象の攻撃と部品の一覧を描き、制作画面を担当した場合に true を返す。
bool ActorDebugPanel::DrawAttackAuthoringHierarchy() {
#ifdef USE_IMGUI
    // 編集Sceneで扱える敵の攻撃だけを制作対象とし、観測専用のモードとは分けます。
    if (!sceneManager_ || sceneManager_->IsPlaying())
        return false;
    auto* attack = GetSelectedAttackDefinition();
    const auto* descriptor = GetPreviewDescriptor();
    if (crownMovieMode_ || !attack || !descriptor || !descriptor->canAuthor)
        return false;
    ImGui::BeginChild("攻撃の構成", ImVec2(0, 320), true);
    ImGui::TextWrapped("1 攻撃を開く → 2 部品を配置 → 3 保存して動作確認");
    ImGui::TextColored(profileDirty_ ? ImVec4(1, 0.75f, 0.3f, 1) : ImVec4(0.4f, 0.9f, 0.65f, 1),
        "%s", profileDirty_ ? "未保存の変更があります" : "保存済み");

    // 未保存の定義だけを動作確認する入口と、保存後に本編条件で再生する入口を区別します。
    if (ImGui::Button("保存", ImVec2(-1, 0)))
        SaveSelectedProfile(false);
    // シーケンスが有効な技だけ、保存前の定義を試すボタンと同じ位置へ反映するボタンを出す。
    if (attack->sequence.enabled) {
        if (ImGui::Button("保存せずに攻撃を試す", ImVec2(-1, 0)))
            PreviewDraft(false);
        if (ImGui::Button("変更を同じ再生位置へ反映", ImVec2(-1, 0)))
            PreviewDraft(true);
        ImGui::Checkbox("調整後に自動反映（操作を離した時）", &autoApplyDraft_);
        ImGui::Checkbox("画面に弾の判定範囲を表示", &showAttackRadii_);
        if (useDraftProfile_)
            ImGui::TextColored(ImVec4(0.4f, 0.8f, 1, 1), "編集中データを再生中 / 未保存でも確認可能");
    }

    if (ImGui::Button("保存して攻撃を再生", ImVec2(-1, 0))) {
        profileDirty_ = true;
        SaveSelectedProfile();

        // 保存で未保存フラグが消えた場合にだけ、保存済み定義での再生へ入る。
        if (!profileDirty_) {
            playing_ = true;

            if (!enabled_) {
                enabled_ = true;
                CreatePreviewObjects();
            }
        }
    }

    ImGui::TextWrapped("%s", profileStatus_.c_str());
    ImGui::SeparatorText("1. 既存の攻撃を開いて再編集");

    // 攻撃選択方式は敵AI側の設定であり、プレイヤーのコピー技の編集には表示しない。
    if (!playerCopyMode_ && ImGui::TreeNode("本編での攻撃の選び方")) {
        const char* modes[] = {"優先度順", "均等ランダム", "重み付きランダム"};
        std::int32_t mode = editableProfile_.selectionMode == "weighted" ? 2 : editableProfile_.selectionMode == "uniform" ? 1 : 0;

        if (ImGui::Combo("共通攻撃候補の選択", &mode, modes, 3)) {
            editableProfile_.selectionMode = mode == 2 ? "weighted" : mode == 1 ? "uniform" : "priority";
            profileDirty_ = true;
        }

        ImGui::TextWrapped("本編で射程内の共通攻撃を選ぶ方式です。プレビューは選択した攻撃を固定再生します。プリズムの外側の行動サイクルは既存AIです。");
        ImGui::TreePop();
    }

    // プレイヤーコピー用と敵用の攻撃を同じ一覧から選ぶとき、Binding で候補を分けます。
    if (ImGui::BeginCombo("対象の攻撃", attack->displayName.c_str())) {
        for (std::int32_t i = 0; i < static_cast<std::int32_t>(editableProfile_.attacks.size()); ++i) {
            const auto& candidate = editableProfile_.attacks[i];
            if (playerCopyMode_ != (candidate.sequence.binding == "player_special"))
                continue;
            const char* mode = !candidate.sequence.enabled ? " [数値調整のみ]" :
                candidate.sequence.tracks.empty() ? " [弾・放出の構成編集]" : " [部品編集]";
            const std::string label = candidate.displayName + mode + "###" + candidate.id;

            // 技を選び直すと、そのモードのプレビューにも新しい技IDを渡す。
            if (ImGui::Selectable(label.c_str(), profileAttackIndex_ == i)) {
                StopPreview();
                profileAttackIndex_ = i;
                selectedTrack_ = -1;
                if (playerCopyMode_)
                    SelectCopyProfileAction();
                ApplyRecommendedSettings();
            }
        }

        ImGui::EndCombo();
    }

    attack = GetSelectedAttackDefinition();
    if (EditText("攻撃名", attack->displayName))
        profileDirty_ = true;
    ImGui::TextWrapped("選択した攻撃を直接編集します。別案を作る場合は複製してください。");

    // 再読込は編集中ベクトルを入れ替えるため、未保存時は破棄確認を挟みます。
    if (ImGui::Button("保存済みへ戻す")) {
        if (profileDirty_)
            ImGui::OpenPopup("未保存の変更を破棄しますか");
        else ReloadAuthoringProfile();
    }

    if (ImGui::BeginPopupModal("未保存の変更を破棄しますか", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("この敵の未保存の編集を破棄し、保存済みJSONを開き直します。");

        if (ImGui::Button("破棄して開き直す")) {
            ReloadAuthoringProfile();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("編集を続ける"))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // 再読込によってvectorが置換されるため、以前の要素ポインタは使いません。
    attack = GetSelectedAttackDefinition();
    if (!attack->sequence.assetPath.empty())
        ImGui::TextWrapped("共有アセットを参照中。この攻撃の部品を変更したら、別の攻撃へ切り替える前に保存してください。個別に編集する場合は複製を使います。");

    // 共有 Asset を複製した場合は参照 Path を外し、元の攻撃素材を編集しない独立案にします。
    if (attack->sequence.enabled && ImGui::Button("この攻撃を複製して編集", ImVec2(-1, 0))) {
        auto copy = *attack;
        std::int32_t suffix = 1;
        do { copy.id = "custom_attack_" + std::to_string(suffix++); } while (editableProfile_.FindAttack(copy.id));
        copy.displayName += " (複製)";
        copy.sequence.assetPath.clear(); // 複製後の保存が元の共有素材を書き換えないよう独立させます。
        StopPreview();
        editableProfile_.attacks.push_back(std::move(copy));
        profileAttackIndex_ = static_cast<std::int32_t>(editableProfile_.attacks.size()) - 1;
        selectedTrack_ = -1;
        profileDirty_ = true;
        profileStatus_ = "独立した攻撃として複製しました。攻撃名と部品を変更してください。";
        ImGui::EndChild();
        return true;
    }

    // 制作機能を知らなくても、既存のC++攻撃から安全に別の攻撃を作れる入口を残します。
    auto createAttack = [&](const char* asset, const char* name) {
        EnemyAttackDefinition created;
        created.sequence.enabled = true;
        created.sequence.binding = playerCopyMode_ ? "player_special" : "enemy";
        created.sequence.duration = 1.5f;
        // 見本が指定されている場合に読み込み、失敗した場合は新規定義を登録しない。
        if (asset && !EnemyAttackProfile::LoadSequenceAsset(asset, created.sequence, &profileStatus_))
            return false;
        created.sequence.assetPath.clear(); // サンプルの編集で、共通の見本ファイルを書き換えない。
        std::int32_t suffix = 1;
        do { created.id = "custom_attack_" + std::to_string(suffix++); } while (editableProfile_.FindAttack(created.id));
        created.displayName = std::string(name) + " " + std::to_string(suffix - 1);
        created.minRange = 0;
        created.maxRange = 3;
        created.radius = 0.3f;
        created.maxSpeed = 14;
        created.lifetime = 2;
        created.recommendedTargetDistance = 1.5f;
        created.previewDuration = 3;
        created.windupDuration = 0;
        created.activeDuration = created.sequence.duration;
        created.cooldown = 2;

        // 新しい攻撃は既存の同 Binding と優先度が衝突しないよう末尾へ配置します。
        for (const auto& existing : editableProfile_.attacks)
            if (existing.sequence.binding == created.sequence.binding)
                created.sequence.priority = (std::max)(created.sequence.priority, (std::min)(existing.sequence.priority, 999) + 1);
        StopPreview();
        editableProfile_.attacks.push_back(std::move(created));
        profileAttackIndex_ = static_cast<std::int32_t>(editableProfile_.attacks.size()) - 1;
        selectedTrack_ = asset ? 0 : -1;
        authoringIdentity_ = editableProfile_.enemyType + "/" + editableProfile_.attacks.back().id;
        authoringUndo_.clear();
        authoringRedo_.clear();
        authoringGestureOpen_ = false;
        profileDirty_ = true;
        prismChantOnly_ = false; // 新しい攻撃の確認では、以前の魔法陣だけの観測設定を引き継がない。
        // コピー技の作成では選択結果をプレイヤー用の指定にも渡す。
        if (playerCopyMode_)
            SelectCopyProfileAction();
        ApplyRecommendedSettings();
        profileStatus_ = "新しい攻撃を作成しました。表示部品を選ぶと中央で配置を確認できます。";
        if (selectedTrack_ >= 0 && editableProfile_.attacks.back().sequence.tracks[selectedTrack_].type == "mesh_vfx")
            BeginPlacementPreview();
        return true;
    };

    bool created = false;

    if (ImGui::TreeNode("新しい攻撃を作る・見本から始める")) {
        // 見本の読込直後に共有 Path を解除するので、元ファイルを変更せず編集できます。
        if (ImGui::Button("空の攻撃を新規作成", ImVec2(-1, 0)))
            created = createAttack(nullptr, "新しい攻撃");
        if (ImGui::Button("表示＋判定の例から作成", ImVec2(-1, 0)))
            created = createAttack("Resources/json/attack_assets/authoring_sweep.json", "表示と判定の攻撃");
        if (ImGui::Button("二段攻撃の例から作成", ImVec2(-1, 0)))
            created = createAttack("Resources/json/attack_assets/authoring_double_sweep.json", "二段の攻撃");
        if (ImGui::Button("本体の動き＋接触分岐の例から作成", ImVec2(-1, 0)))
            created = createAttack("Resources/json/attack_assets/authoring_contact_combo.json", "接触で追撃する攻撃");
        if (ImGui::Button("照準・発射・追尾の例から作成", ImVec2(-1, 0)))
            created = createAttack("Resources/json/attack_assets/authoring_homing.json", "追尾する攻撃Object");
        ImGui::TreePop();
    }

    // 生成で要素の参照が無効になり得るため、表示を閉じてこのフレームの構築を終える。
    if (created) {
        ImGui::EndChild();
        return true;
    }
    attack = GetSelectedAttackDefinition();

    // 削除可能な追加技だけを対象にし、配列から外した後は現在のモードに合う技へ選び直す。
    if (attack->id.rfind("custom_attack_", 0) == 0 && ImGui::Button("この作成した攻撃を削除")) {
        StopPreview();
        editableProfile_.attacks.erase(editableProfile_.attacks.begin() + profileAttackIndex_);
        profileAttackIndex_ = 0;

        for (std::int32_t i = 0; i < static_cast<std::int32_t>(editableProfile_.attacks.size()); ++i) {
            if (playerCopyMode_ == (editableProfile_.attacks[i].sequence.binding == "player_special")) {
                profileAttackIndex_ = i;
                break;
            }
        }

        selectedTrack_ = -1;
        authoringIdentity_.clear();
        profileDirty_ = true;
        profileStatus_ = "作成した攻撃を削除しました。保存するまでファイルには反映されません。";
        ImGui::EndChild();
        return true;
    }

    // 攻撃が切り替わったら部品選択と Undo 履歴を破棄し、別攻撃の編集履歴を混ぜません。
    const std::string identity = editableProfile_.enemyType + "/" + attack->id;

    if (authoringIdentity_ != identity) {
        authoringIdentity_ = identity;
        selectedTrack_ = -1;
        authoringUndo_.clear();
        authoringRedo_.clear();
        authoringGestureOpen_ = false;
    }

    if (!ImGui::IsAnyItemActive())
        authoringGestureOpen_ = false;
    ImGui::TextWrapped("%s", attack->displayName.c_str());

    // 既存 C++ 攻撃の観測モードには部品トラックがないため、数値編集へ誘導して終了します。
    if (!attack->sequence.enabled) {
        ImGui::TextColored(ImVec4(1, 0.75f, 0.3f, 1), "現在は観測・数値調整の対象です");
        ImGui::TextWrapped("この既存攻撃は部品編集へ未移行です。画面の槍や魔法陣を名前で選び、配置や表示時間を再編集する一覧はまだありません。右側で変更できるのは攻撃全体の数値です。");
        ImGui::TextWrapped("例えば、表示を0～1秒、判定を0.3～0.5秒にする攻撃を、別の攻撃として作れます。");

        if (ImGui::Button("この攻撃の設定を保存して観測", ImVec2(-1, 0))) {
            profileDirty_ = true;
            SaveSelectedProfile();

            if (!profileDirty_) {
                playing_ = true;

                if (!enabled_) {
                    enabled_ = true;
                    CreatePreviewObjects();
                }
            }
        }

        ImGui::TextWrapped("%s", profileStatus_.c_str());
        ImGui::EndChild();
        return true;
    }

    ImGui::TextColored(ImVec4(0.4f, 0.9f, 0.65f, 1), "%s", attack->sequence.tracks.empty() ?
        "弾の構成編集: 本体・判定・軌跡・着弾" : "部品編集: 表示物・判定・本体の時間を編集できます");
    ImGui::SeparatorText("2. 部品を選んで配置・再編集");

    // 全体を選んだ場合は個別部品の編集を解除し、術者を選んだ場合は参照用の姿勢へ切り替える。
    if (ImGui::Selectable("攻撃全体の設定", selectedTrack_ == -1 && !authoringActorSelected_)) {
        selectedTrack_ = -1;
        authoringActorSelected_ = false;
        StopPlacementPreview();
    }
    if (ImGui::Selectable((std::string("術者（参照）: ") + GetSelectedEnemyType()).c_str(), authoringActorSelected_)) {
        selectedTrack_ = -1;
        StopPlacementPreview();
        authoringActorSelected_ = true;
    }

    ImGui::TextWrapped("術者と生成Objectは別です。下の部品を選ぶと単独表示と配置ギズモを開きます。");
    ImGui::TextWrapped("表示部品を選択 → 中央に表示 → 右のInspectorで素材・位置・大きさ・時間を変更。下のタイムラインで表示区間を調整できます。");
    ImGui::TextDisabled("表示物と判定は独立した部品です。");
    auto& sequence = attack->sequence;

    // Event は生成・放出の命令、Track は時間区間を持つ表示・判定部品として別に並べます。
    if (!sequence.events.empty()) {
        ImGui::SeparatorText("攻撃の構成（選択して再編集）");

        for (std::int32_t i = 0; i < static_cast<std::int32_t>(sequence.events.size()); ++i) {
            const auto& event = sequence.events[i];
            const std::string name = (event.enabled ? "" : "[無効] ") + std::to_string(i + 1) + ": " +
                (event.name.empty() ? (event.operation == "projectile" ? "火球 / 弾" : "GPU放出: " + event.preset) : event.name);

            // -1は全体設定、-2以下は命令番号を表します。部品番号(0以上)と区別します。
            if (ImGui::Selectable(name.c_str(), selectedTrack_ == -2 - i)) {
                selectedTrack_ = -2 - i;
                projectileSection_ = 0;
                BeginPlacementPreview();
            }

            // 発射イベントにだけ、見た目や判定などを部位別に選ぶ子項目を出す。
            if (event.operation == "projectile") {
                ImGui::PushID(i);
                ImGui::Indent(14);
                const char* children[] = {"発射・移動", "弾Objectの見た目", "当たり判定", "飛行中の軌跡", "着弾エフェクト"};

                for (std::int32_t section = 1; section < 5; ++section) {
                    if (ImGui::Selectable(children[section], selectedTrack_ == -2 - i && projectileSection_ == section)) {
                        selectedTrack_ = -2 - i;
                        projectileSection_ = section;
                        BeginPlacementPreview();
                    }
                }

                ImGui::Unindent(14);
                ImGui::PopID();
            }
        }

        ImGui::TextWrapped("生成Objectの下の項目を選び、右側で見た目・判定・軌跡を編集します。各項目は同じ弾の構成設定です。");
    }

    // 敵の選択方式を重み付けにしている場合だけ、この技の抽選重みを受け付ける。
    if (!playerCopyMode_ && editableProfile_.selectionMode == "weighted") {
        if (ImGui::DragFloat("この攻撃の抽選重み", &attack->selectionWeight, 0.1f, 0, 100000))
            profileDirty_ = true;
        ImGui::TextWrapped("例: 同じ射程の候補の重みが3と1なら75%%と25%%。0は本編の抽選から除外します。");
    }

    // UI 操作前の値を保存し、部品追加・削除を一つの Undo 単位として記録します。
    const auto before = sequence;
    ImGui::Text("生成・放出 %d / 時間区間を持つ部品 %d", static_cast<std::int32_t>(sequence.events.size()), static_cast<std::int32_t>(sequence.tracks.size()));
    if (ImGui::Button("＋ 部品を追加（素材から選択）", ImVec2(-1,0)))
        ImGui::OpenPopup("攻撃部品を追加");
    if (ImGui::BeginPopup("攻撃部品を追加")) {
        static std::int32_t sKind = 0;
        const char* kinds[] = {"生成Object（モデル）", "GPU素材の放出", "表示素材（MeshEffect）", "当たり判定", "術者アニメーション"};
        ImGui::Combo("部品の種類", &sKind, kinds, 5);
        std::string picked;
        bool add = false;

        // 選択した種類に応じて、モデル、GPU粒子、表示プリセット、球判定、術者クリップの入口を切り替える。
        if (sKind == 0 && ImGui::BeginCombo("モデルを選択", "素材を選ぶと追加します")) {
            for (const auto& model : engine::ModelManager::GetInstance()->GetAvailableModelNames())
                if (ImGui::Selectable(model.c_str())) {
                    picked = model;
                    add = true;
                }
            ImGui::EndCombo();
        } else if (sKind == 1) add = SelectJson("GPU素材", "Resources/json/gpu_particles", picked);
        else if (sKind == 2) add = SelectJson("表示素材", "Resources/json/effect", picked, authoringAssets_);
        else if (sKind == 3) add = ImGui::Button("球の判定を追加");
        else if (sKind == 4) add = SelectJson("術者の動き", "Resources/json/animation_clip", picked);

        if (add) {
            // Event と Track では上限と保存先が違うため、種類を確定してから分岐します。
            if ((sKind < 2 && sequence.events.size() >= 128) || (sKind >= 2 && sequence.tracks.size() >= 64))
                profileStatus_ = "部品数の上限に達しています。";
            else {
                if (sKind < 2) {
                    AttackSequenceEvent event;
                    event.name = std::filesystem::path(picked).stem().string();
                    event.up = 1;
                    event.forward = 1;

                    // モデルから作る弾には通常材質を使い、元の攻撃から受け継いだ炎と粒子を外す。
                    if (sKind == 0) {
                        event.projectile = ResolveProjectileComponent(*attack,event);
                        event.projectile.model = picked;
                        event.projectile.style = "plain";
                        event.projectile.lifetime = (std::max)(0.1f,event.projectile.lifetime);
                        event.projectile.appearance.red = event.projectile.appearance.green = event.projectile.appearance.blue = 1;
                        event.projectile.appearance.alpha = event.projectile.appearance.emissive = 1;
                        event.projectile.trail.clear();
                        event.projectile.secondaryTrail.clear();
                        event.projectile.impact.clear();
                        event.projectile.secondaryImpact.clear();
                    // GPU粒子では、選んだJSONのパスから実行時の素材IDを保存する。
                    } else { event.operation = "gpu_vfx";
                    event.preset = AssetKey(picked, "Resources/json/gpu_particles");
                    }
                    sequence.events.push_back(event);
                    selectedTrack_ = -1 - static_cast<std::int32_t>(sequence.events.size());
                    projectileSection_ = sKind == 0 ? 1 : 0;
                } else {
                    // 持続する部品はトラックに作り、攻撃の時間内に初期の表示区間を置く。
                    AttackSequenceTrack track;
                    track.type = sKind == 2 ? "mesh_vfx" : sKind == 3 ? "hitbox" : "body_animation";
                    track.name = sKind == 3 ? "攻撃判定" : std::filesystem::path(picked).stem().string();
                    track.preset = picked;
                    track.end = (std::max)(0.01f,sequence.duration);
                    sequence.duration = track.end;
                    track.keys.front().position = {0,1,1};
                    sequence.tracks.push_back(track);
                    selectedTrack_ = static_cast<std::int32_t>(sequence.tracks.size()) - 1;
                }

                RememberSequenceEdit(before);
                authoringActorSelected_ = false;
                // 術者クリップには独立した配置物がないため、ほかの種類だけ仮配置を開く。
                if (sKind != 4)
                    BeginPlacementPreview();
                else StopPlacementPreview();
                ImGui::CloseCurrentPopup();
            }
        }

        ImGui::TextWrapped("選んだ素材を追加して配置確認を開きます。生成Objectの見た目と術者モデルは独立しています。");
        ImGui::EndPopup();
    }

    // 判定 Track の親が先にある表示 Track のときだけ、Hierarchy 上でも子として描きます。
    auto hasParent = [&](std::int32_t i) {
        const auto& track = sequence.tracks[i];
        return track.type == "hitbox" && track.parentTrack >= 0 && track.parentTrack < i &&
            sequence.tracks[track.parentTrack].type == "mesh_vfx";
    };

    auto drawPart = [&](std::int32_t i, bool child) {
        ImGui::PushID(i);
        const auto& track = sequence.tracks[i];
        if (child)
            ImGui::Indent(16);
        std::string label = (track.parentTrack != -1 && !hasParent(i) ? "[親参照を修正] " : "") +
            std::string(track.enabled ? "" : "[無効] ") + track.name +
            (track.type == "hitbox" ? " [判定]" : track.type == "body_animation" ? " [本体]" : " [表示]");
        if (ImGui::Selectable(label.c_str(), selectedTrack_ == i)) {
            selectedTrack_ = i;
            if (track.type != "body_animation")
                BeginPlacementPreview();
            else { authoringActorSelected_ = false; StopPlacementPreview(); }
        }

        if (child)
            ImGui::Unindent(16);
        ImGui::PopID();
    };

    for (std::int32_t i = 0; i < static_cast<std::int32_t>(sequence.tracks.size()); ++i) {
        if (hasParent(i))
            continue;
        drawPart(i, false);

        for (std::int32_t j = i + 1; j < static_cast<std::int32_t>(sequence.tracks.size()); ++j)
            if (hasParent(j) && sequence.tracks[j].parentTrack == i)
                drawPart(j, true);
    }

    // Undo/Redo は配置プレビューを止めてから定義を入れ替え、編集中の再生へ再反映します。
    if (ImGui::Button("元に戻す") && !authoringUndo_.empty()) {
        StopPlacementPreview();
        selectedTrack_ = -1;
        authoringRedo_.push_back(sequence);
        sequence = authoringUndo_.back();
        authoringUndo_.pop_back();
        profileDirty_ = true;
        RequestDraftRefresh();
    }

    ImGui::SameLine();

    if (ImGui::Button("やり直す") && !authoringRedo_.empty()) {
        StopPlacementPreview();
        selectedTrack_ = -1;
        authoringUndo_.push_back(sequence);
        sequence = authoringRedo_.back();
        authoringRedo_.pop_back();
        profileDirty_ = true;
        RequestDraftRefresh();
    }

    ImGui::Separator();
    ImGui::SeparatorText("3. 保存して動作確認");
    ImGui::TextWrapped("配置確認は未保存の表示部品だけを映します。追尾・接触・分岐は上の「保存して攻撃を再生」で確認します。共有アセットの保存は他の利用先にも反映されます。");
    ImGui::TextWrapped("保存した攻撃は本編の候補にも追加され、射程と設定した選択方式で選ばれます。");

    if (ImGui::Button("保存して再生", ImVec2(-1, 0))) {
        profileDirty_ = true;
        SaveSelectedProfile();

        if (!profileDirty_) {
            playing_ = true;

            if (!enabled_) {
                enabled_ = true;
                CreatePreviewObjects();
            }
        }
    }

    ImGui::TextWrapped("%s", profileStatus_.c_str());
    ImGui::EndChild();
    return true;
#else
    return false;
#endif
}

// 選択した攻撃の共有定義と、表示・判定・本体アニメーションのトラックを編集する。
void ActorDebugPanel::DrawTrackInspector() {
#ifdef USE_IMGUI
    DrawPlacementControls();
    auto* attack = GetSelectedAttackDefinition();
    if (!attack)
        return;
    auto& sequence = attack->sequence;
    const auto before = sequence;
    bool changed = false;

    // 共有 Asset の割り当てと新規作成は、現在の攻撃定義への参照 Path を明示的に更新します。
    if (ImGui::TreeNode("詳細: 共有攻撃アセット")) {
        std::string path = sequence.assetPath;

        if (SelectJson("既存アセットを割り当て", "Resources/json/attack_assets", path)) {
            if (EnemyAttackProfile::LoadSequenceAsset(path, sequence, &profileStatus_))
                changed = true;
        }

        EditText("新規アセット名 (英数字・_・-)", authoringAssetName_);

        if (ImGui::Button("現在の内容を新規アセットとして保存")) {
            const bool valid = !authoringAssetName_.empty() && std::all_of(authoringAssetName_.begin(), authoringAssetName_.end(),
                [](unsigned char c) { return c < 128 && (std::isalnum(c) || c == '_' || c == '-'); });
            path = "Resources/json/attack_assets/" + authoringAssetName_ + ".json";
            std::error_code ec;
            // 入力名が無効、同名ファイルが存在する、保存成功の順に結果を判定して参照を更新する。
            if (!valid)
                profileStatus_ = "アセット名は英数字・_・-にしてください。";
            else if (std::filesystem::exists(path, ec)) profileStatus_ = "同名のアセットがあります。別名を指定してください。";
            else if (EnemyAttackProfile::SaveSequenceAsset(path, sequence, &profileStatus_)) {
                sequence.assetPath = path;
                changed = true;
                profileStatus_ = "アセットを作成しました。プロファイルを保存すると割り当ても保存されます。";
            }
        }

        if (!sequence.assetPath.empty()) {
            ImGui::TextWrapped("共有先: %s", sequence.assetPath.c_str());

            if (ImGui::Button("共有を解除して埋め込みにする")) {
                sequence.assetPath.clear();
                changed = true;
            }
        }

        ImGui::TreePop();
    }

    // 選択 Track の種類によって、表示物・術者アニメーション・判定の編集項目を切り替えます。
    if (selectedTrack_ >= 0 && selectedTrack_ < static_cast<std::int32_t>(sequence.tracks.size())) {
        auto& track = sequence.tracks[selectedTrack_];
        ImGui::SeparatorText("選択した攻撃部品");
        changed |= EditText("部品名", track.name);

        // キー時刻は部品開始からの相対値で、位置と補間を Track ごとに持ちます。
        for (std::int32_t i = 0; track.type != "body_animation" && i < static_cast<std::int32_t>(track.keys.size()); ++i) {
            ImGui::PushID(i);
            auto& key = track.keys[i];
            ImGui::Separator();
            changed |= ImGui::DragFloat("キー時刻 (部品開始から)", &key.time, 0.01f, 0, (std::max)(0.0f, track.end - track.begin));
            changed |= ImGui::DragFloat3("位置 (右・上・前)", key.position.data(), 0.01f, -1000, 1000);

            // 表示トラックだけは、同じ時刻の移動・回転・拡縮を編集項目に持つ。
            if (track.type == "mesh_vfx") {
                changed |= ImGui::DragFloat3("回転 (ラジアン)", key.rotation.data(), 0.01f, -1000, 1000);
                changed |= ImGui::DragFloat3("スケール", key.scale.data(), 0.01f, 0.001f, 100);
            }

            const char* easing[] = {"保持", "線形補間", "Smoothstep"};
            changed |= ImGui::Combo("次のキーへの補間", &key.interpolation, easing, 3);

            // 最低一つはキーを保持するため、複数あるときだけ削除を受け付ける。
            if (track.keys.size() > 1 && ImGui::Button("キーを削除")) {
                track.keys.erase(track.keys.begin() + i);
                changed = true;
                ImGui::PopID();
                break;
            }

            ImGui::PopID();
        }

        // 末尾のキーを複製し、同じ時刻にならない場合だけ追加する。
        if (track.type != "body_animation" && track.keys.size() < 128 && ImGui::Button("キーを追加")) {
            auto key = track.keys.back();
            key.time = (std::min)(track.end - track.begin, key.time + 0.1f);

            if (key.time > track.keys.back().time) {
                track.keys.push_back(key);
                changed = true;
            }
        }

        changed |= ImGui::Checkbox("有効", &track.enabled);
        if (track.type != "body_animation")
            changed |= ImGui::Checkbox("術者に追従", &track.followOwner);
        changed |= ImGui::DragFloat("表示・判定開始", &track.begin, 0.01f, 0, sequence.duration, "%.3f 秒");
        changed |= ImGui::DragFloat("表示・判定終了", &track.end, 0.01f, 0, sequence.duration, "%.3f 秒");

        // 接触結果で分岐する条件では、判定 Track の終了を待つため参照元を選ばせます。
        const char* ids[] = {"always", "grounded", "airborne", "target_in_range", "contact", "no_contact", "track_completed"};
        const char* labels[] = {"常時", "接地中", "空中", "標的が射程内", "指定判定の終了後: 接触あり", "指定判定の終了後: 接触なし", "指定判定の終了後: 結果を問わない"};
        std::int32_t condition = 0;

        for (std::int32_t i = 0; i < 7; ++i)
            if (track.condition == ids[i])
                condition = i;

        if (ImGui::Combo("開始条件", &condition, labels, 7)) {
            track.condition = ids[condition];
            changed = true;
        }
        // 接触結果を待つ条件を選んだ場合だけ、現在のトラック自身を除く判定トラックを候補にする。
        if (condition >= 4) {
            const char* sourceName = track.conditionTrack >= 0 && track.conditionTrack < static_cast<std::int32_t>(sequence.tracks.size())
                ? sequence.tracks[track.conditionTrack].name.c_str() : "選択してください";
            if (ImGui::BeginCombo("分岐元の判定", sourceName)) {
                for (std::int32_t i = 0; i < static_cast<std::int32_t>(sequence.tracks.size()); ++i) {
                    const auto& source = sequence.tracks[i];
                    if (i == selectedTrack_ || source.type != "hitbox")
                        continue;
                    ImGui::PushID(i);

                    if (ImGui::Selectable(source.name.c_str(), track.conditionTrack == i)) {
                        track.conditionTrack = i;
                        changed = true;
                    }
                    ImGui::PopID();
                }

                ImGui::EndCombo();
            }

            ImGui::TextWrapped("分岐元の終了以降に開始してください。接触はHP減少の確定ではありません。元が条件不成立で省略された場合、後続も省略します。");
        }

        // 表示物は共通動作とキー移動を排他的に選び、判定を子 Track として追加できます。
        if (track.type == "mesh_vfx") {
            if (SelectJson("表示プリセット", "Resources/json/effect", track.preset, authoringAssets_)) {
                changed = true;
                if (!placementPreview_)
                    BeginPlacementPreview();
            }

            const char* modes[] = {"キーで動かす", "照準して直進", "照準して追尾"};
            std::int32_t motion = track.motion == "homing" ? 2 : track.motion == "aim_launch" ? 1 : 0;

            if (ImGui::Combo("共通動作", &motion, modes, 3)) {
                track.motion = motion == 2 ? "homing" : motion == 1 ? "aim_launch" : "keyframed";
                track.launchDelay = (std::min)(track.launchDelay, (track.end - track.begin) * 0.5f);
                changed = true;
            }

            // キー移動以外の共通動作は速度などの調整を表示し、発射動作だけさらに開始前の溜めを設定できる。
            if (motion != 0) {
                changed |= ImGui::DragFloat("発射まで (部品開始から秒)", &track.launchDelay, 0.01f, 0, 30);
                changed |= ImGui::DragFloat("移動速度 (m/s)", &track.moveSpeed, 0.1f, 0, 1000);
                changed |= ImGui::DragFloat("狙う高さ (標的原点からm)", &track.targetHeight, 0.01f, 0, 1000);

                if (motion == 2) {
                    changed |= ImGui::DragFloat("旋回速度 (度/秒)", &track.turnDegreesPerSecond, 1, 0, 1000);
                    changed |= ImGui::DragFloat("発射後の追尾時間 (秒)", &track.homingDuration, 0.01f, 0, 30);
                }

                ImGui::TextWrapped("先頭キーの位置に生成し、発射までは狙い続けます。発射後はキーの位置を使わず共通動作で移動します。回転は+Zを前として合わせます。");
            }

            // 発射動作付きの表示物では、発射前の溜めに当たらないよう子判定の開始を遅らせる。
            if (sequence.tracks.size() < 64 && ImGui::Button("このObjectに判定を追加")) {
                AttackSequenceTrack child;
                child.name = track.name + " の判定";
                child.type = "hitbox";
                child.parentTrack = selectedTrack_;
                child.begin = track.begin + (motion != 0 ? track.launchDelay : 0);
                child.end = track.end;
                sequence.tracks.push_back(child);
                selectedTrack_ = static_cast<std::int32_t>(sequence.tracks.size()) - 1;
                RememberSequenceEdit(before);
                return; // push_back後のtrack参照を使わない。
            }
        }
        else if (track.type == "body_animation") {
            // 術者の見た目だけを Workbench で作った Clip から再生します。
            changed |= SelectJson("本体クリップ", "Resources/json/animation_clip", track.preset);
            changed |= ImGui::DragFloat("クリップ再生速度", &track.playbackSpeed, 0.01f, 0.01f, 10);
            changed |= ImGui::DragFloat("クリップ開始位置 (秒)", &track.clipOffset, 0.01f, 0, 300);
            changed |= ImGui::Checkbox("クリップをループ", &track.loop);
            changed |= ImGui::DragFloat("入りのブレンド (秒)", &track.blendIn, 0.01f, 0, 30);
            changed |= ImGui::DragFloat("終わりのブレンド (秒)", &track.blendOut, 0.01f, 0, 30);
            ImGui::TextWrapped("Animation Workbenchで保存した本体変形を描画だけに重ねます。移動・判定や子オブジェクトは動かしません。キーの編集はWorkbenchで行います。");
        } else {
            // 判定 Track は表示物を親に選べますが、参照は前にある Mesh VFX Track のみに限定します。
            const char* parentName = track.parentTrack >= 0 && track.parentTrack < static_cast<std::int32_t>(sequence.tracks.size())
                ? sequence.tracks[track.parentTrack].name.c_str() : "親なし / 要確認";
            if (ImGui::BeginCombo("追従するObject", parentName)) {
                if (ImGui::Selectable("親なし", track.parentTrack == -1)) {
                    track.parentTrack = -1;
                    changed = true;
                }
                for (std::int32_t i = 0; i < selectedTrack_; ++i) {
                    if (sequence.tracks[i].type != "mesh_vfx")
                        continue;
                    ImGui::PushID(i);

                    if (ImGui::Selectable(sequence.tracks[i].name.c_str(), track.parentTrack == i)) {
                        track.parentTrack = i;
                        changed = true;
                    }
                    ImGui::PopID();
                }

                ImGui::EndCombo();
            }

            ImGui::TextWrapped("親を指定すると表示Objectの位置へ追従します。判定キーの位置は親からのオフセットです。親の表示区間内に判定区間を収めてください。");
            changed |= ImGui::DragFloat("球の判定半径", &track.radius, 0.01f, 0.01f, 100);
            changed |= ImGui::DragFloat("ダメージ倍率", &track.damageScale, 0.01f, 0, 100);
            ImGui::TextWrapped("1回の攻撃で各対象に1回命中します。表示スケールは判定半径へ影響しません。");
        }

        // 配列の追加・削除後は Track 参照が無効になり得るので、以降は値を使わず履歴へ記録します。
        // 個数上限未満なら部品を複製できる。削除時は他の参照番号も詰め直す。
        if (ImGui::Button("部品を複製") && sequence.tracks.size() < 64) {
            auto copy = track;
            copy.name += " コピー";
            sequence.tracks.push_back(copy);
            changed = true;
        }

        ImGui::SameLine();

        if (ImGui::Button("部品を削除")) {
            StopPlacementPreview();
            sequence.tracks.erase(sequence.tracks.begin() + selectedTrack_);

            // 配列の詰め直しで別の判定を参照しない。削除された参照は未指定に戻して保存時に検出します。
            for (auto& other : sequence.tracks) {
                if (other.parentTrack == selectedTrack_)
                    other.parentTrack = -2;
                else if (other.parentTrack > selectedTrack_) --other.parentTrack;
                if (other.conditionTrack == selectedTrack_)
                    other.conditionTrack = -1;
                else if (other.conditionTrack > selectedTrack_) --other.conditionTrack;
            }

            selectedTrack_ = -1;
            changed = true;
        }
    } else ImGui::TextDisabled("左側の攻撃の構成から表示物・判定を追加または選択してください。");
    if (changed)
        RememberSequenceEdit(before);
#endif
}

void ActorDebugPanel::DrawProjectileInspector() {
#ifdef USE_IMGUI
    // 選択イベントの構成を編集し、変更前の定義をUndo単位として残します。
    DrawPlacementControls();
    auto* attack = GetSelectedAttackDefinition();
    const std::int32_t index = -2 - selectedTrack_;
    if (!attack || index < 0 || index >= static_cast<std::int32_t>(attack->sequence.events.size()))
        return;
    auto& sequence = attack->sequence;
    const auto before = sequence;
    auto& event = sequence.events[index];
    // 攻撃全体の既定弾設定とイベント固有の上書きを合成し、編集後はイベント側へ確定する。
    auto part = ResolveProjectileComponent(*attack, event);
    bool changed = false;
    ImGui::TextWrapped("%s / %s", attack->displayName.c_str(), event.name.empty() ? "名称未設定" : event.name.c_str());
    // 下書き確認は、先頭から再生する操作と現在時刻を保つ操作を分ける。
    if (ImGui::Button("保存せず動作確認"))
        PreviewDraft(false);
    ImGui::SameLine();
    if (ImGui::Button("同じ位置で見直す"))
        PreviewDraft(true);
    ImGui::TextWrapped("自動反映ONでは入力を離した後に再生位置を再構築します。保存するまで本編のJSONは変わりません。");
    changed |= EditText("構成名", event.name);
    changed |= ImGui::Checkbox("この弾 / 放出を有効にする", &event.enabled);
    changed |= ImGui::DragFloat("攻撃データの長さ", &sequence.duration, 0.01f, 0, 30, "%.3f 秒");
    changed |= ImGui::DragFloat("発生時刻", &event.time, 0.01f, 0, sequence.duration, "%.3f 秒");
    // 選択画面ではJSONパスを使い、保存データへ戻すときに粒子フォルダーからの相対IDへ変換する。
    auto gpuPreset = [&](const char* label, std::string& name) {
        ImGui::PushID(label);
        std::string path = name.empty() ? "" : "Resources/json/gpu_particles/" + name + ".json";
        bool edited = SelectJson(label, "Resources/json/gpu_particles", path);
        // 素材を選んだ場合は相対IDへ置き換え、解除ボタンは保存値を空にする。
        if (edited)
            name = AssetKey(path, "Resources/json/gpu_particles");
        if (ImGui::SmallButton("なしにする")) {
            name.clear();
            edited = true;
        }
        ImGui::PopID();
        return edited;
    };

    if (event.operation == "gpu_vfx") {
        // 粒子イベントには弾Objectや衝突設定がないため、専用Presetと放出方向だけを編集する。
        changed |= gpuPreset("GPUエフェクト", event.preset);
        changed |= ImGui::Checkbox("発射方向へ放出", &event.directed);
        changed |= ImGui::DragFloat("粒子速度倍率", &event.particleSpeedScale, 0.01f, 0, 100);
    } else {
        const char* sections[] = {"発射・移動", "弾Objectの見た目", "当たり判定", "飛行中の軌跡", "着弾エフェクト"};
        ImGui::Combo("編集する構成", &projectileSection_, sections, 5);
        ImGui::SeparatorText(sections[projectileSection_]);

        // 発射数や方向の広がりと、発射後の速度・寿命を編集する。
        if (projectileSection_ == 0) {
            changed |= ImGui::SliderInt("一度に出す弾の数", &event.count, 1, 32);
            changed |= ImGui::DragFloat("扇状に広がる角度", &event.spreadDegrees, 0.5f, 0, 360, "%.1f 度");
            changed |= ImGui::DragFloat("最低速度", &part.minSpeed, 0.1f, 0, 1000, "%.2f m/s");
            changed |= ImGui::DragFloat("最高速度", &part.maxSpeed, 0.1f, 0, 1000, "%.2f m/s");
            changed |= ImGui::DragFloat("弾が残る時間", &part.lifetime, 0.01f, 0.01f, 1000, "%.2f 秒");
            changed |= ImGui::DragFloat("距離に掛ける速度倍率 (0=最高速度)", &event.distanceSpeedScale, 0.01f, 0, 1000);
            changed |= ImGui::DragFloat("速度への加算", &event.distanceSpeedBias, 0.05f, -1000, 1000);
            changed |= ImGui::DragFloat("上向き速度の追加", &event.verticalSpeed, 0.05f, -1000, 1000);
        } else if (projectileSection_ == 1) {
            // 見た目の編集では、モデル・描画方式・表示倍率をまとめて選ぶ。
            if (ImGui::BeginCombo("モデル", part.model.c_str())) {
                for (const auto& model : engine::ModelManager::GetInstance()->GetAvailableModelNames()) {
                    if (ImGui::Selectable(model.c_str(), model == part.model)) {
                        part.model = model;
                        changed = true;
                    }
                }

                ImGui::EndCombo();
            }

            std::int32_t style = part.style == "plain" ? 1 : 0;
            const char* styles[] = {"炎の描画", "通常のモデル"};

            if (ImGui::Combo("見た目", &style, styles, 2)) {
                part.style = style ? "plain" : "fire";
                changed = true;
            }
            changed |= ImGui::DragFloat("表示スケール (判定は変わりません)", &part.visualScale, 0.01f, 0.01f, 20);
            auto& a = part.appearance;
            float color[] = {a.red, a.green, a.blue, a.alpha};

            if (ImGui::ColorEdit4("色・透明度", color)) {
                a.red = color[0];
                a.green = color[1];
                a.blue = color[2];
                a.alpha = color[3];
                changed = true;
            }
            changed |= ImGui::DragFloat("発光", &a.emissive, 0.01f, 0, 100);
            changed |= ImGui::DragFloat("炎の広がり", &a.effectScale, 0.01f, 0, 100);
            changed |= ImGui::DragFloat("炎の境界の柔らかさ", &a.softness, 0.01f, 0, 1);
            changed |= ImGui::DragFloat("炎の強さ", &a.intensity, 0.01f, 0, 100);
            changed |= ImGui::DragFloat("炎の板の広がり", &a.billboardScale, 0.01f, 0, 100);
        } else if (projectileSection_ == 2) {
            // 衝突の有無・半径・威力は表示物の大きさや材質と独立して扱う。
            changed |= ImGui::Checkbox("接触判定を有効にする", &part.collisionEnabled);
            changed |= ImGui::DragFloat("判定球の半径 (ワールド)", &part.radius, 0.01f, 0.01f, 1000, "%.3f m");
            changed |= ImGui::DragFloat("この弾のダメージ", &part.damage, 0.05f, 0, 1000);
            ImGui::TextWrapped("判定OFFでは地形・対象に衝突せず寿命まで飛びます。状態異常は攻撃全体の設定を使います。画面の輪は実際の判定半径です。");
        } else if (projectileSection_ == 3) {
            // 飛行中に連続発生する素材と間隔を決める。
            changed |= gpuPreset("軌跡の主エフェクト", part.trail);
            changed |= gpuPreset("軌跡の補助エフェクト", part.secondaryTrail);
            changed |= ImGui::DragFloat("軌跡の発生間隔", &part.appearance.trailInterval, 0.001f, 0.01f, 100, "%.3f 秒");
            changed |= ImGui::DragFloat("軌跡の速度倍率", &part.appearance.trailSpeedScale, 0.01f, 0, 100);
        } else {
            // 着弾の瞬間だけ発生する素材を決める。
            changed |= gpuPreset("着弾の主エフェクト", part.impact);
            changed |= gpuPreset("着弾の補助エフェクト", part.secondaryImpact);
            ImGui::TextWrapped("衝突・着弾時に放出します。判定OFFや寿命による自然消滅では放出しません。");
        }
    }

    if (event.operation == "gpu_vfx" || projectileSection_ == 0) {
        // 発生位置は術者基準の固定オフセットと、術者サイズに比例するオフセットを別々に保持する。
        float offset[] = {event.right, event.up, event.forward};

        if (ImGui::DragFloat3("発生位置 (右・上・前)", offset, 0.01f, -1000, 1000)) {
            event.right = offset[0];
            event.up = offset[1];
            event.forward = offset[2];
            changed = true;
        }
        float size[] = {event.sizeRight, event.sizeUp, event.sizeForward};

        if (ImGui::DragFloat3("術者サイズに比例する位置", size, 0.01f, -1000, 1000)) {
            event.sizeRight = size[0];
            event.sizeUp = size[1];
            event.sizeForward = size[2];
            changed = true;
        }
        changed |= ImGui::Checkbox("標的の方へ向ける", &event.aimAtTarget);
        changed |= ImGui::DragFloat("狙う高さ", &event.targetHeight, 0.01f, -1000, 1000);
        changed |= ImGui::DragFloat("水平回転", &event.yawDegrees, 0.5f, -360, 360, "%.1f 度");
        const char* ids[] = {"always", "grounded", "airborne", "target_in_range"};
        const char* labels[] = {"常時", "接地中", "空中", "標的が射程内"};
        std::int32_t condition = 0;

        for (std::int32_t i = 0; i < 4; ++i)
            if (event.condition == ids[i])
                condition = i;

        if (ImGui::Combo("発生条件", &condition, labels, 4)) {
            event.condition = ids[condition];
            changed = true;
        }
        changed |= ImGui::Checkbox("条件不成立なら後続も中止", &event.stopOnFalse);
    }

    // 編集した弾をイベントに保存し、未指定時の共通設定とは別に保持する。
    if (changed && event.operation == "projectile")
        event.projectile = part;
    // 配列を変更する操作では参照中のeventが無効化され得るため、Undo記録後に直ちに戻る。
    // 上限に達していない場合だけ、選択イベントを複製して選択先を移す。
    if (ImGui::Button("この構成を複製") && sequence.events.size() < 128) {
        auto copy = event;
        copy.name += " (複製)";
        sequence.events.push_back(std::move(copy));
        selectedTrack_ = -1 - static_cast<std::int32_t>(sequence.events.size());
        RememberSequenceEdit(before);
        return;
    }

    ImGui::SameLine();

    if (ImGui::Button("この構成を削除")) {
        StopPlacementPreview();
        sequence.events.erase(sequence.events.begin() + index);
        selectedTrack_ = -1;
        RememberSequenceEdit(before);
        return;
    }

    if (changed)
        RememberSequenceEdit(before);
    std::string error;
    // 編集結果が不正なら説明を出し、修正する箇所を同じ画面で確認できるようにする。
    if (!sequence.Validate(&error))
        ImGui::TextColored(ImVec4(1, 0.5f, 0.3f, 1), "%s", error.c_str());
    ImGui::TextWrapped("%s", profileStatus_.c_str());
#endif
}

void ActorDebugPanel::DrawTrackTimeline() {
#ifdef USE_IMGUI
    // 共通ランタイムを持つ攻撃だけ編集可能な時間軸を出し、観測専用攻撃は区別します。
    auto* attack = GetSelectedAttackDefinition();
    if (!attack)
        return;
    if (!attack->sequence.enabled) {
        ImGui::TextColored(ImVec4(1, 0.75f, 0.3f, 1), "観測モード: この下は既存攻撃の計測グラフです");
        ImGui::TextWrapped("新しい表示物や判定の制作は、炎スライム／プリズムの左パネルから別の攻撃を作成して行います。");
        return;
    }

    auto& sequence = attack->sequence;
    ImGui::SeparatorText("攻撃内容の時間軸 (共通ランタイム開始 = 0秒)");
    ImGui::TextDisabled("棒の中央で移動、左右端で区間を変更。移動キーはInspectorで編集します。");
    // 横幅はウィンドウに応じて確保し、トラックの時刻を再生時間に対する割合として投影する。
    const float width = (std::max)(100.0f, ImGui::GetContentRegionAvail().x - 160);
    const float duration = (std::max)(0.01f, sequence.duration);

    // 本体の制御がある攻撃だけは、姿勢や予兆の時刻もこのタイムラインで編集する。
    if (sequence.actorControl.enabled) {
        const auto before = sequence;
        bool changed = false;
        ImGui::TextUnformatted("術者の予備動作・照準");
        changed |= ImGui::SliderFloat("照準固定##timeline", &sequence.actorControl.aimLockTime, 0, duration, "%.3f 秒");
        changed |= ImGui::SliderFloat("予備動作終了##timeline", &sequence.actorControl.telegraphEnd, 0, duration, "%.3f 秒");
        ImGui::Text("後隙終了 %.3f 秒 / この後から再使用待ち %.3f 秒", sequence.duration, attack->cooldown);
        if (changed)
            RememberSequenceEdit(before);
    }

    // 時刻が一点の発射や粒子発生は、開始・終了を持つ区間とは別の欄に表示する。
    if (!sequence.events.empty() && ImGui::TreeNodeEx("弾・GPU放出の発生時刻", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (std::int32_t i = 0; i < static_cast<std::int32_t>(sequence.events.size()); ++i) {
            ImGui::PushID(i);
            auto& event = sequence.events[i];
            const std::string label = event.name.empty() ? (event.operation == "projectile" ? "弾の発射" : "GPU放出") : event.name;

            if (ImGui::Selectable(label.c_str(), selectedTrack_ == -2 - i, 0, ImVec2(160, 0))) {
                selectedTrack_ = -2 - i;
                projectileSection_ = 0;
                BeginPlacementPreview();
            }

            ImGui::SameLine();
            const auto before = sequence;
            ImGui::SetNextItemWidth(width);
            if (ImGui::SliderFloat("##発生時刻", &event.time, 0, duration, "%.3f 秒"))
                RememberSequenceEdit(before);
            ImGui::PopID();
        }

        ImGui::TreePop();
    }

    // トラックは開始から終了までを一つの帯へ変換し、検証を通った内容だけ編集に使う。
    for (std::int32_t i = 0; i < static_cast<std::int32_t>(sequence.tracks.size()); ++i) {
        ImGui::PushID(i);
        auto& track = sequence.tracks[i];

        if (!track.Validate(duration, nullptr)) {
            ImGui::Text("%s: 区間またはキーをInspectorで修正してください。", track.name.c_str());
            ImGui::PopID();
            continue;
        }

        ImGui::TextUnformatted(track.name.c_str());
        ImGui::SameLine(160);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float x0 = origin.x + track.begin / duration * width, x1 = origin.x + track.end / duration * width;
        auto* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(origin, {origin.x + width, origin.y + 23}, IM_COL32(30, 35, 42, 255));
        draw->AddRectFilled({x0, origin.y + 2}, {x1, origin.y + 21}, track.type == "hitbox" ? IM_COL32(210, 80, 60, 255) :
            track.type == "body_animation" ? IM_COL32(155, 100, 210, 255) : IM_COL32(60, 150, 210, 255));
        ImGui::InvisibleButton("track", {width, 23});

        // 選んだ帯にインスペクターの編集先を合わせ、別トラックの設定に触れないようにする。
        if (ImGui::IsItemClicked()) {
            selectedTrack_ = i;
            const float mouse = ImGui::GetIO().MousePos.x;
            // 両端の操作範囲が重なる場合は開始端を優先し、端から離れていれば帯ごと移動する。
            if (std::abs(mouse - x0) < 8) {
                authoringDragMode_ = 1;
            } else if (std::abs(mouse - x1) < 8) {
                authoringDragMode_ = 2;
            } else {
                authoringDragMode_ = 0;
            }
        }

        // ドラッグ量を秒へ戻し、帯の位置をタイムライン上の範囲に保つ。
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(0)) {
            const auto before = sequence;
            // 横のドラッグ量を表示全幅で割り、全体の長さを掛けて移動量を秒に換算する。
            const float delta = ImGui::GetIO().MouseDelta.x / width * duration;
            const float oldLength = track.end - track.begin;
            // 左端は開始、右端は終了、中央は区間全体を移動する。
            if (authoringDragMode_ == 1)
                track.begin = std::clamp(track.begin + delta, 0.0f, (std::max)(0.0f, track.end - 0.001f));
            else if (authoringDragMode_ == 2) track.end = std::clamp(track.end + delta, track.begin + 0.001f, duration);
            else {
                const float length = track.end - track.begin;
                track.begin = std::clamp(track.begin + delta, 0.0f, (std::max)(0.0f, duration - length));
                track.end = track.begin + length;
            }

            // 端を伸縮したときだけ、キーの区間に対する割合を保つ。帯全体の移動では部品内のキー時刻を動かさない。
            if (authoringDragMode_ != 0)
                for (auto& key : track.keys)
                    key.time *= (track.end - track.begin) / oldLength;
            RememberSequenceEdit(before);
        }

        ImGui::PopID();
    }
#endif
}

void ActorDebugPanel::DrawAttackOverlay(float x, float y, float width, float height) {
#ifdef USE_IMGUI
    // 制作用Viewportが有効なら配置描画へ渡す。通常の判定表示は停止中の有効なプレビューだけ描く。
    if (IsAuthoringViewportActive())
        DrawPlacementGizmo(x, y, width, height);
    if (!enabled_ || !showAttackRadii_ || !sceneManager_ || sceneManager_->IsPlaying() || crownMovieMode_)
        return;
    const auto* camera = engine::CameraManager::GetInstance()->GetActiveCamera();
    // カメラまたは正の表示寸法がなければ、判定の投影を行わない。
    if (!camera || width <= 0 || height <= 0)
        return;
    const auto& matrix = camera->GetViewProjectionMatrix();
    // カメラの後ろと表示深度外の点を除き、ワールド座標をGame View内の画面座標に写す。
    auto project = [&](engine::Vector3 p, ImVec2& screen) {
        const auto& m = matrix.m;
        const float w = p.x*m[0][3] + p.y*m[1][3] + p.z*m[2][3] + m[3][3];
        if (w <= 0.001f)
            return false;
        const float z = (p.x*m[0][2] + p.y*m[1][2] + p.z*m[2][2] + m[3][2]) / w;
        if (z < 0 || z > 1)
            return false;
        screen = {x + (1 + (p.x*m[0][0] + p.y*m[1][0] + p.z*m[2][0] + m[3][0])/w)*width*0.5f,
            y + (1 - (p.x*m[0][1] + p.y*m[1][1] + p.z*m[2][1] + m[3][1])/w)*height*0.5f};
        return true;
    };

    auto* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect({x, y}, {x + width, y + height}, true);

    for (const auto& bullet : BulletManager::GetInstance()->GetBullets()) {
        // 有効な生存弾の現在の判定だけを表示する。
        if (!bullet || bullet->IsDead())
            continue;
        const auto position = bullet->GetTranslate();
        const float radius = bullet->GetCollisionRadius();
        const ImU32 color = bullet->GetCollisionMask() ? IM_COL32(255, 215, 40, 255) : IM_COL32(155, 155, 155, 200);

        // 実Colliderの半径を3つの大円で表示。編集用の飾り半径とは別に計算しません。
        for (std::int32_t plane = 0; plane < 3; ++plane) {
            for (std::int32_t i = 0; i < 48; ++i) {
                auto point = [&](std::int32_t segment) {
                    const float angle = segment * (2.0f * std::numbers::pi_v<float>) / 48;
                    const float a = radius * std::cos(angle), b = radius * std::sin(angle);
                    return position + (plane == 0 ? engine::Vector3{a,b,0} : plane == 1 ? engine::Vector3{a,0,b} : engine::Vector3{0,a,b});
                };

                ImVec2 a, b;
                if (project(point(i), a) && project(point(i+1), b))
                    draw->AddLine(a, b, color, 1.5f);
            }
        }

        ImVec2 screen;

        if (project(position + engine::Vector3{0, radius, 0}, screen)) {
            const std::string label = bullet->GetName() + (bullet->GetCollisionMask() ? " [判定ON]" : " [判定OFF]");
            draw->AddText(screen, color, label.c_str());
        }
    }

    draw->PopClipRect();
#endif
}

ActorDebugPanel::AuthoringSelectionKind ActorDebugPanel::GetAuthoringSelectionKind() const {
    // 負のトラック番号は攻撃全体と発射イベントへ割り当てています。
    if (authoringActorSelected_)
        return AuthoringSelectionKind::kActor;
    return selectedTrack_ == -1 ? AuthoringSelectionKind::kAttack :
        selectedTrack_ <= -2 ? AuthoringSelectionKind::kEvent : AuthoringSelectionKind::kTrack;
}

bool ActorDebugPanel::IsAuthoringViewportActive() const {
#ifdef USE_IMGUI
    // このEditorが選択され、Scene停止中のときだけ配置操作を受けます。
    return enabled_ && !crownMovieMode_ && session_ && session_->GetTarget() &&
        sceneManager_ && !sceneManager_->IsPlaying();
#else
    return false;
#endif
}

bool ActorDebugPanel::GetPlacementTransform(engine::Vector3& position, engine::Vector3& rotation, engine::Vector3& scale) {
    // 術者と標的からローカル基準を作り、選択した構成のギズモ位置に変換します。
    const auto* attack = GetSelectedAttackDefinition();
    engine::Object3D* actor = playerCopyMode_ ? static_cast<engine::Object3D*>(previewPlayer_) : static_cast<engine::Object3D*>(previewEnemy_);
    if (!attack || !actor || GetAuthoringSelectionKind() == AuthoringSelectionKind::kActor || selectedTrack_ == -1)
        return false;
    engine::Vector3 forward{0,0,1};

    // 標的があり水平差が十分なら、その方向を素材配置の前方にする。
    if (previewTarget_) { auto delta = previewTarget_->GetTranslate() - actor->GetTranslate(); delta.y = 0;
        if (engine::Math::Length(delta) > 0.001f) forward = engine::Math::Normalize(delta); }
    engine::Vector3 origin = actor->GetTranslate();
    rotation = {};
    scale = {1,1,1};

    // 発射イベントは実行時の位置解決を使い、弾の表示倍率をギズモへ反映します。
    if (selectedTrack_ <= -2) {
        const std::int32_t index = -2 - selectedTrack_;
        if (index >= static_cast<std::int32_t>(attack->sequence.events.size()))
            return false;
        const auto& event = attack->sequence.events[index];
        AttackSequenceContext context;
        context.position = origin;
        context.forward = forward;
        context.ownerSize = previewBaseScale_;
        context.hasTarget = previewTarget_ != nullptr;
        if (previewTarget_)
            context.targetPosition = previewTarget_->GetTranslate();
        position = ResolveAttackSequenceEmission(event, context, 0, 0).position;
        rotation.y = std::atan2(forward.x,forward.z) + event.yawDegrees * (std::numbers::pi_v<float> / 180.0f);
        const float size = ResolveProjectileComponent(*attack, event).visualScale;

        if (event.operation == "projectile")
            scale = {size,size,size};
        return true;
    }

    if (selectedTrack_ >= static_cast<std::int32_t>(attack->sequence.tracks.size()))
        return false;
    const auto& track = attack->sequence.tracks[selectedTrack_];
    // 本体クリップは配置用のTransformを公開しないため、ギズモ用の値を返さない。
    if (track.type == "body_animation")
        return false;
    // 親トラックがある場合は、子の確認時刻に対応する親の位置とヨーを先に合成します。
    if (track.parentTrack >= 0 && track.parentTrack < static_cast<std::int32_t>(attack->sequence.tracks.size())) {
        const auto& parent = attack->sequence.tracks[track.parentTrack];
        // 子の確認時刻を攻撃全体の時刻へ戻し、親の開始時刻を引いて親のキーを評価する。
        const auto parentKey = parent.Evaluate(track.begin + placementTime_ - parent.begin);
        const engine::Vector3 right{forward.z,0,-forward.x};
        origin = origin + right * parentKey.position[0] + engine::Vector3{0,parentKey.position[1],0} + forward * parentKey.position[2];
        const float yaw = std::atan2(forward.x,forward.z) + parentKey.rotation[1];
        forward = {std::sin(yaw),0,std::cos(yaw)};
    }

    // キー編集のある構成だけ再生時刻で姿勢を評価し、相対値をワールドのギズモ姿勢へ変換します。
    const auto key = track.Evaluate(track.motion == "keyframed" ? placementTime_ : 0);
    position = origin + engine::Vector3{forward.z,0,-forward.x} * key.position[0] + engine::Vector3{0,key.position[1],0} + forward * key.position[2];
    rotation = {key.rotation[0],key.rotation[1] + std::atan2(forward.x,forward.z),key.rotation[2]};
    scale = {key.scale[0],key.scale[1],key.scale[2]};
    return true;
}

void ActorDebugPanel::ApplyPlacementTransform(const engine::Vector3& position, const engine::Vector3& rotation, const engine::Vector3& scale) {
    auto* attack = GetSelectedAttackDefinition();
    engine::Vector3 previous, oldRotation, oldScale;
    // 編集中の技と現在のギズモ姿勢が両方取得できたときだけ、操作差分をデータへ戻します。
    if (!attack || !GetPlacementTransform(previous, oldRotation, oldScale))
        return;
    // 発射イベントの移動・回転は相対配置へ変換し、拡縮は弾の表示倍率にだけ使います。
    if (selectedTrack_ <= -2) {
        auto& event = attack->sequence.events[-2 - selectedTrack_];
        const engine::Vector3 delta = position - previous;

        if (placementOperation_ == 0) {
            const auto local = attackPlacementMath::ToLocalDelta(delta,oldRotation.y);
            event.right += local.x;
            event.up += local.y;
            event.forward += local.z;
        } else if (placementOperation_ == 1) attackPlacementMath::RotateEvent(event,previewBaseScale_,rotation.y-oldRotation.y);
        // 拡縮操作は発射で生成する弾の均等倍率だけに反映し、粒子イベントには適用しない。
        else if (event.operation == "projectile") {
            auto part = ResolveProjectileComponent(*attack,event);

            // 弾の保存形式は均等倍率です。縮小した軸も拾い、未操作の軸で打ち消さないようにします。
            float value = scale.x;
            if (std::abs(scale.y-oldScale.y) > std::abs(value-oldScale.x))
                value = scale.y;
            if (std::abs(scale.z-oldScale.z) > std::abs(value-oldScale.x))
                value = scale.z;
            part.visualScale = std::clamp(value,0.01f,20.0f);
            event.projectile = part;
        }
    } else {
        // 表示・判定トラックは、選択時刻のキーを読み、親や術者の向きを除いて相対値へ戻します。
        auto& track = attack->sequence.tracks[selectedTrack_];
        const float time = track.motion == "keyframed" ? std::clamp(placementTime_,0.0f,track.end-track.begin) : 0;
        auto key = track.Evaluate(time);
        key.time = time;
        const engine::Vector3 delta = position - previous;
        // 以前の世界ヨーからキーのローカル回転を引き、差分を戻すための親または術者の向きを得る。
        const float yaw = oldRotation.y - key.rotation[1];

        if (placementOperation_ == 0) {
            const auto local = attackPlacementMath::ToLocalDelta(delta,yaw);
            key.position[0] += local.x;
            key.position[1] += local.y;
            key.position[2] += local.z;
        } else if (placementOperation_ == 1) key.rotation = {rotation.x,rotation.y-yaw,rotation.z};
        else key.scale = {(std::max)(0.001f,scale.x),(std::max)(0.001f,scale.y),(std::max)(0.001f,scale.z)};
        // 既存キーの編集か新規追加を共通の入口へ渡し、追加に失敗したときは上限を表示します。
        if (!attackPlacementMath::PutKey(track,key))
            placementMessage_ = "キー数の上限です。既存キーの時刻を選んで編集してください。";
    }

    // 保存前の編集状態にし、仮配置の画面へ変更を反映します。
    profileDirty_ = true;
    UpdatePlacementPreview();
}

void ActorDebugPanel::DrawPlacementControls() {
#ifdef USE_IMGUI
    // 本体アニメーションは配置対象ではないため、生成物と判定だけ操作を出します。
    const auto* attack = GetSelectedAttackDefinition();
    if (!attack || selectedTrack_ == -1)
        return;
    if (selectedTrack_ <= -2 && -2-selectedTrack_ >= static_cast<std::int32_t>(attack->sequence.events.size()))
        return;
    // トラック番号が範囲内の場合にだけ種類を参照する。本体アニメーションは単独配置から外す。
    if (selectedTrack_ >= 0) {
        if (selectedTrack_ >= static_cast<std::int32_t>(attack->sequence.tracks.size()))
            return;
        if (attack->sequence.tracks[selectedTrack_].type == "body_animation") {
            ImGui::TextWrapped("術者のアニメーションは「保存せず動作確認」で再生します。配置ギズモは生成Object・GPU・判定が対象です。");
            return;
        }
    }

    // 選択した部品の単独プレビューを開いた後で、時刻やギズモの操作を受け付けます。
    ImGui::SeparatorText("選択部品の配置");
    if (ImGui::Button("選択した部品だけを表示"))
        BeginPlacementPreview();
    // 単独表示を開いていない間は時刻・ギズモ・カメラの操作欄を出さない。
    if (!placementPreview_) {
        ImGui::TextWrapped("単独表示ではAI・ダメージを止めて配置します。攻撃全体は「保存せず動作確認」で再生します。");
        return;
    }
    ImGui::Checkbox("術者と標的を一時的に隠す", &hidePlacementActor_);

    // トラックはキーの確認時刻、発射イベントは素材のみの経過時間を調整します。
    if (selectedTrack_ >= 0) {
        if (selectedTrack_ >= static_cast<std::int32_t>(attack->sequence.tracks.size()))
            return;
        const auto& track = attack->sequence.tracks[selectedTrack_];
        ImGui::SliderFloat("編集時刻 (部品開始から)",&placementTime_,0,(std::max)(0.01f,track.end-track.begin),"%.3f 秒");
        ImGui::TextWrapped("ギズモ操作はこの時刻のキーを編集し、なければ追加します。移動モード付き表示物は発射前の初期位置を編集します。");
    } else {
        ImGui::SliderFloat("素材の経過時間 (配置確認のみ)",&placementTime_,0,3,"%.2f 秒");
        ImGui::TextWrapped("GPU素材は単独の放出結果を表示します。攻撃の発生時刻・粒子の寿命は変更しません。");
    }

    ImGui::RadioButton("移動",&placementOperation_,0);
    ImGui::SameLine();
    const bool event = selectedTrack_ <= -2;
    const bool gpu = event && attack->sequence.events[-2-selectedTrack_].operation == "gpu_vfx";
    const bool hitbox = !event && attack->sequence.tracks[selectedTrack_].type == "hitbox";

    // 判定には移動だけ、GPUイベントには移動と水平回転を出し、保存できない操作を選択させません。
    if (!hitbox) {
        ImGui::RadioButton(event ? "水平回転" : "回転",&placementOperation_,1);
        ImGui::SameLine();
    }
    if (!gpu && !hitbox)
        ImGui::RadioButton(event ? "弾の表示倍率" : "拡縮",&placementOperation_,2);
    if ((gpu && placementOperation_ == 2) || hitbox)
        placementOperation_ = 0;
    // カメラの現在の距離と角度を保ち、注視点だけ選択部品へ移す。
    if (ImGui::Button("選択位置へカメラを寄せる")) {
        engine::Vector3 p,r,s;

        if (GetPlacementTransform(p,r,s)) if (auto* camera = engine::CameraManager::GetInstance()->GetActiveCamera()) {
            const auto delta = camera->GetEye() - camera->GetTargetPoint();
            camera->SetFollowTarget(nullptr);
            camera->SetTarget(p);
            camera->SetEye(p + delta);
            camera->Update();
        }
    }

    if (!placementMessage_.empty())
        ImGui::TextWrapped("%s",placementMessage_.c_str());
    UpdatePlacementPreview();
#endif
}

void ActorDebugPanel::DrawPlacementGizmo(float x,float y,float width,float height) {
#ifdef USE_IMGUI
    // Game Viewの矩形へ投影した位置にギズモを重ね、Scene上の選択物を操作します。
    // 単独配置中で姿勢とカメラが両方揃った場合にだけ、投影と操作を開始する。
    if (!placementPreview_)
        return;
    engine::Vector3 position, rotation, scale;
    if (!GetPlacementTransform(position,rotation,scale))
        return;
    auto* camera = engine::CameraManager::GetInstance()->GetActiveCamera();
    if (!camera)
        return;
    auto* attack = GetSelectedAttackDefinition();
    const auto& vp = camera->GetViewProjectionMatrix();
    const float w = position.x*vp.m[0][3]+position.y*vp.m[1][3]+position.z*vp.m[2][3]+vp.m[3][3];
    auto* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect({x,y},{x+width,y+height},true);
    // 当たり判定を選んだ場合は、実寸の半径を3方向の円へ投影する。
    float radius = 0;
    if (selectedTrack_ >= 0 && attack->sequence.tracks[selectedTrack_].type == "hitbox")
        radius = attack->sequence.tracks[selectedTrack_].radius;
    if (selectedTrack_ <= -2 && projectileSection_ == 2)
        radius = ResolveProjectileComponent(*attack,attack->sequence.events[-2-selectedTrack_]).radius;
    if (radius > 0) {
        auto project = [&](engine::Vector3 p, ImVec2& screen) {
            const float cw=p.x*vp.m[0][3]+p.y*vp.m[1][3]+p.z*vp.m[2][3]+vp.m[3][3];
            if(cw<=0.001f)
                return false;
            auto q=engine::Math::Transform(p,vp);
            screen={x+(q.x+1)*width*0.5f,y+(1-q.y)*height*0.5f};
            return true;
        };

        for(std::int32_t plane=0;plane<3;++plane) for(std::int32_t i=0;i<48;++i) {
            auto point=[&](std::int32_t n) {float a=n*(2.0f * std::numbers::pi_v<float>)/48;float c=radius*std::cos(a),s=radius*std::sin(a);
                return position+(plane==0?engine::Vector3{c,s,0}:plane==1?engine::Vector3{c,0,s}:engine::Vector3{0,c,s});};
            ImVec2 a,b;
            if(project(point(i),a)&&project(point(i+1),b))
                draw->AddLine(a,b,IM_COL32(255,180,50,255),2);
        }
    }

    // カメラの前にあるときだけ、部品名と中心の目印を重ねる。
    if (w > 0.001f) {
        const auto p = engine::Math::Transform(position,vp);
        ImVec2 screen{x+(p.x+1)*width*0.5f,y+(1-p.y)*height*0.5f};
        draw->AddCircle(screen,12,IM_COL32(255,210,60,255),24,2);
        const std::string label = selectedTrack_ <= -2 ? attack->sequence.events[-2-selectedTrack_].name : attack->sequence.tracks[selectedTrack_].name;
        draw->AddText({screen.x+16,screen.y},IM_COL32(255,230,110,255),label.c_str());
    }

    draw->PopClipRect();
    // 現在の位置・回転・拡縮から行列を組み、ImGuizmoへ渡す。発射イベントの回転はY軸だけを使う。
    engine::Math math;
    engine::Matrix4x4 world = math.Multiply(math.Multiply(math.MakeScaleMatrix(scale),math.MakeRotateQuaternionMatrix(math.EulerToQuaternion(rotation))),math.MakeTranslateMatrix(position));
    auto view = camera->GetViewMatrix();
    auto projection = camera->GetProjectionMatrix();
    ImGuizmo::SetDrawlist(draw);
    ImGuizmo::SetRect(x,y,width,height);
    ImGuizmo::SetOrthographic(false);
    ImGuizmo::PushID(9021);
    // 回転編集では、イベントだけをY軸回転に制限する。
    ImGuizmo::OPERATION op = ImGuizmo::SCALE;
    if (placementOperation_ == 0) {
        op = ImGuizmo::TRANSLATE;
    } else if (placementOperation_ == 1) {
        op = selectedTrack_ <= -2 ? ImGuizmo::ROTATE_Y : ImGuizmo::ROTATE;
    }
    const auto before = attack->sequence;
    const bool changed = ImGuizmo::Manipulate(&view.m[0][0],&projection.m[0][0],op,ImGuizmo::LOCAL,&world.m[0][0]);

    // ドラッグ開始時点の定義を退避し、操作中は行列を分解して各フレームの差分を適用する。
    if (ImGuizmo::IsUsing()) {
        // ドラッグの初回だけ開始前の定義を記録し、実際に行列が変わったフレームだけ値を反映する。
        if (!placementGizmoUsing_) {
            placementGestureBefore_ = before;
            placementGizmoUsing_ = true;
        }
        if (changed) {
            float p[3],r[3],s[3];
            ImGuizmo::DecomposeMatrixToComponents(&world.m[0][0],p,r,s);
            ApplyPlacementTransform({p[0],p[1],p[2]},{r[0]*(std::numbers::pi_v<float> / 180.0f),r[1]*(std::numbers::pi_v<float> / 180.0f),r[2]*(std::numbers::pi_v<float> / 180.0f)},{s[0],s[1],s[2]});
        }
    } else if (placementGizmoUsing_) {
        // マウスを離したら、開始前の定義をUndoへ一件だけ登録する。
        authoringGestureOpen_ = false;
        RememberSequenceEdit(placementGestureBefore_);
        authoringGestureOpen_ = false;
        placementGizmoUsing_ = false;
    }

    ImGuizmo::PopID();
#endif
}

#endif
