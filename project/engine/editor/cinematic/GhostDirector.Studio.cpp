#define NOMINMAX
#include <cstdint>
#include "engine/editor/cinematic/GhostDirector.h"
#include "BaseScene.h"
#include "SceneManager.h"
#include "Object3D.h"
#include "Camera.h"
#include "CameraManager.h"
#include "DebugEditor.h"
#include "EffectPreviewStage.h"
#include "PostEffect.h"
#include "SrvManager.h"
#include "ModelManager.h"
#include "engine/editor/graphics/camera/CameraEditor.h"
#include "imgui.h"
#include <cmath>
#include <memory>
#include <algorithm>

namespace {
constexpr const char* kNames[] = {"__Editor_Cinematic_Actor", "__Editor_Cinematic_Gate", "__Editor_Cinematic_Camera",
                                  "__Editor_Cinematic_Floor"};

constexpr const char* kRoles[] = {"$Actor", "$Gate", "$Camera"};
constexpr const char* kLabels[] = {"演出対象", "基準オブジェクト", "演出カメラ"};
constexpr engine::Vector3 kOrigin{16000.0f, 10000.0f, 16000.0f};
} // namespace

namespace engine {

std::int32_t GhostDirector::GetRoleIndex(const std::string& name) {
    // 保存された役割名を制作空間の仮オブジェクト番号へ変換します。
    for (std::int32_t index = 0; index < 3; ++index)
        // 制作空間に割り当てる三つの予約名と一致した場合にだけ番号を返す。
        if (name == kRoles[index])
            return index;
    return -1;
}

engine::Object3D* GhostDirector::FindStudioObject(std::int32_t role) const {
    // シーンが切り替わっていたら古いポインタをたどらないようにします。
    // 予約外の番号か制作空間のシーンが現行でない場合は検索しない。
    if (role < 0 || role >= 4 || !sceneManager_ || sceneManager_->GetCurrentScene() != studioScene_)
        return nullptr;
    for (const auto& object : studioScene_->GetObjects())
        // 制作専用の内部 Object に限定し、予約名と一致するものを返す。
        if (object && object->IsEditorInternal() && object->GetName() == kNames[role])
            return object.get();
    return nullptr;
}

void GhostDirector::CreateStudioObjects() {
    // 実ステージと離れた座標に、対象・基準・カメラ・床の仮オブジェクトを作ります。
    for (std::int32_t index = 0; index < 4; ++index) {
        auto object = std::make_unique<engine::Object3D>();
        object->Initialize(studioScene_->GetObject3DCommon());
        object->SetName(kNames[index]);
        object->SetClassName(index == 2 ? "CinematicCamera" : "EditorOnly");
        // 制作空間の仮オブジェクトとして区別し、通常の保存対象や物理接触に入れない。
        object->SetEditorInternal(true);
        object->SetIsLocked(true);
        object->SetCollisionAttribute(0);
        object->SetCollisionMask(0);
        object->SetTranslate(kOrigin);
        object->SetCastShadow(false);

        // カメラ以外にモデルを割り当てる。床には固定のプリミティブを使う。
        if (index != 2) {
            object->SetModel(index < 2 ? sequence_.previewModels[index] : "Primitives/cube");
            object->SetEnableLighting(false);
        }

        // 役者は基準点の前方、カメラは斜め後方、床は基準点を覆う位置に置く。全て仮空間の原点からのワールド座標。
        if (index == 0) {
            object->SetScale({1.7f, 1.7f, 1.7f});
            object->SetTranslate(kOrigin + engine::Vector3{0, 0, 4});
        // カメラは斜め後方へ置き、制作空間側を向く角度にする。
        } else if (index == 2) {
            object->SetTranslate(kOrigin + engine::Vector3{-6, 4, -10});
            object->SetRotation({0.2f, 0.4f, 0});
        // 床は基準より少し下げ、制作空間を覆う薄い板にする。
        } else if (index == 3) {
            object->SetTranslate(kOrigin + engine::Vector3{0, -0.3f, 0});
            object->SetScale({24, 0.2f, 24});
            object->SetColor({0.22f, 0.25f, 0.29f, 1});
        }

        object->UpdateLocalMatrix();
        object->UpdateWorldMatrix();
        studioScene_->AddObject(std::move(object));
    }
}

bool GhostDirector::BeginStudio() {
    // 別プレビューとのカメラ競合を避け、元のカメラ状態を退避してから開きます。
    // すでに開いていれば、仮オブジェクトの生成や元の視点の退避を繰り返さない。
    if (studioEnabled_)
        return true;
    // ゲームを停止している編集シーンと 3D 共通部が無い場合は、入場を中止する。
    if (!sceneManager_ || sceneManager_->IsPlaying() || !sceneManager_->GetCurrentScene() ||
        !sceneManager_->GetCurrentScene()->GetObject3DCommon()) {
        fileOperationStatus_ = "制作空間はゲームを停止した編集モードで開いてください。";
        return false;
    }


#ifdef USE_IMGUI
if (EffectPreviewStage::GetInstance()->IsEnabled() ||
        (editor_ &&
         (editor_->GetAnimationClipEditor()->IsEnabled() || (editor_->GetActorSession() && editor_->GetActorSession()->IsActive())))) {
        // 別プレビューと共有カメラを取り合わないよう、この条件では入場を止める。
        fileOperationStatus_ =
            "他の独立プレビューを終了してから制作空間を開いてください。カメラ・エフェクトの競合を防ぎます。";
        return false;
    }
#endif


    auto* camera = CameraManager::GetInstance()->GetMainCamera();
    // 元のメインカメラを退避できなければ、仮空間へ切り替えない。
    if (!camera)
        return false;
    // 現在の再生で変更された姿勢を先に復元し、通常編集画面の視点を退避する。
    player_.Stop(true);
    studioStoredEye_ = camera->GetEye();
    studioStoredTarget_ = camera->GetTargetPoint();
    studioStoredRotation_ = camera->GetRotation();
    studioStoredFov_ = camera->GetFovY();
    studioStoredNear_ = camera->GetNearClip();
    studioStoredFar_ = camera->GetFarClip();
    studioStoredFollow_ = camera->GetFollowTarget();
    studioStoredFollowMode_ = static_cast<std::int32_t>(camera->GetFollowMode());
    studioStoredMode_ = static_cast<std::int32_t>(CameraEditor::GetInstance()->GetMode());
    studioCameraSaved_ = true;
    studioScene_ = sceneManager_->GetCurrentScene();
    studioEnabled_ = true;
    CreateStudioObjects();
    // 役者と基準のモデルが揃わない場合も閉じる共通処理を通し、途中まで作った仮オブジェクトと視点を片付ける。
    if (!FindStudioObject(0) || !FindStudioObject(0)->GetModel() || !FindStudioObject(1) ||
        !FindStudioObject(1)->GetModel()) {
        EndStudio();
        fileOperationStatus_ = "仮モデルを読み込めませんでした。モデルアセットを確認してください。";
        return false;
    }

    player_.SetSequence(&sequence_);
    // 仮モデルを揃えた後、制作空間の視点へ切り替えてから入場成功を返す。
    PlaceStudioCamera();
    fileOperationStatus_ = "制作空間を開きました。中央の映像と下側の時間軸で確認できます。";
    return true;
}

void GhostDirector::PlaceStudioCamera() {
    // 再生時刻を先頭へ戻し、仮空間全体が見える固定視点を設定します。
    if (!studioEnabled_)
        return;
    player_.Stop(true);
    currentScrubTime_ = 0.0f;

    // メインカメラが存在する場合だけ、仮空間全体が映る固定の構図を適用する。
    if (auto* camera = CameraManager::GetInstance()->GetMainCamera()) {
        // プレビュー用の固定視点が元の追従対象に動かされないよう、先に追従を外す。
        camera->SetFollowTarget(nullptr);
        camera->SetEye(kOrigin + engine::Vector3{-10, 7, -15});
        camera->SetTarget(kOrigin + engine::Vector3{0, 1, 3});
        camera->SetRotation({0.284f, 0.507f, 0});
        camera->SetFovY(0.65f);
        CameraEditor::GetInstance()->SetMode(CameraEditor::Mode::kEditor);
        camera->Update();
    }
}

void GhostDirector::EndStudio() {
    StopStandbyPreview();
    // 仮オブジェクトを遅延削除し、元のシーンがまだ有効ならカメラ設定を復元します。
    if (!studioEnabled_)
        return;
    // シーン切り替え後は旧シーンの借用参照を使わず、再生器にも旧対象を復元させない。
    const bool sameScene = sceneManager_ && sceneManager_->GetCurrentScene() == studioScene_;
    player_.Stop(sameScene);

    // 制作時と同じシーンの場合だけ、仮オブジェクトの削除と視点復元を行う。
    if (sameScene) {
        // カメラカットの復帰Blend中に仮Objectを破棄しない。
        // メインカメラがあれば、制作空間のカットによる上書きを即時に終了する。
        if (auto* camera = CameraManager::GetInstance()->GetMainCamera())
            camera->EndOverride(0.0f);
        // 仮カメラが編集対象に残っている場合は、削除を予約する前に選択を解除する。
        if (CameraEditor::GetInstance()->GetSelectedCameraObject() == FindStudioObject(2))
            CameraEditor::GetInstance()->SetSelectedCameraObject(nullptr);
        for (std::int32_t index = 0; index < 4; ++index) {
            // 削除対象がまだ存在する場合は、先に非表示にしてからキューへ送る。
            if (auto* object = FindStudioObject(index)) {
                object->SetIsVisible(false);

                // 削除キューの処理前に再入場しても同名の古いObjectを拾わない。
                object->SetName("__Editor_Cinematic_Retired");
                studioScene_->RequestRemoveObject(object);
            }
        }

        // 入場時にカメラ状態を退避できていた場合にだけ復元を試す。
        if (studioCameraSaved_) {
            // メインカメラが残っている場合に設定を戻し、追従先を現シーンから探す。
            if (auto* camera = CameraManager::GetInstance()->GetMainCamera()) {
                engine::Object3D* follow = nullptr;

                // 退避した追従先のポインタを現シーンの登録一覧と照合する。削除されていた場合は追従なしへ戻す。
                for (const auto& object : studioScene_->GetObjects())
                    // 保存した参照と同じ個体が登録中の場合だけ、追従先に戻せる。
                    if (object.get() == studioStoredFollow_)
                        follow = object.get();
                camera->SetFollowTarget(follow);
                camera->SetFollowMode(static_cast<engine::Camera::FollowMode>(studioStoredFollowMode_));
                camera->SetEye(studioStoredEye_);
                camera->SetTarget(studioStoredTarget_);
                camera->SetRotation(studioStoredRotation_);
                camera->SetFovY(studioStoredFov_);
                camera->SetClipRange(studioStoredNear_, studioStoredFar_);
                CameraEditor::GetInstance()->SetMode(static_cast<CameraEditor::Mode>(studioStoredMode_));
                // カメラとエディターのモードを両方復元してから、描画用の視点を確定する。
                camera->Update();
            }
        }
    }

    // カメラの復元後に仮シーンの参照を消し、再生器を現在の編集データへ戻す。
    studioEnabled_ = false;
    studioCameraSaved_ = false;
    studioScene_ = nullptr;
    currentScrubTime_ = 0;
    player_.SetSequence(&sequence_);
}

void GhostDirector::DrawStudioControls() {
#ifdef USE_IMGUI
    // 仮モデルの選択と実シーンの役割割り当ては、制作空間の状態で表示を切り替えます。
    ImGui::TextWrapped(
        "1. 制作空間を開く → 2. 動作・VFX・カメラを組み合わせる → 3. 保存 → 4. 実ステージへ役割を割り当てて確認");
    // 同じボタンで制作空間の入場と退出を制御する。
    if (ImGui::Button(studioEnabled_ ? "制作空間を終了・元の画面へ" : "制作空間を開く（仮モデルを自動準備）")) {
        // 開いていれば、仮表示を閉じて元の視点を復元する。
        if (studioEnabled_)
            EndStudio();
        // 閉じていれば、入場条件を確認して仮の制作空間を準備する。
        else
            BeginStudio();
    }

    // オフの素材や接触のないプレビューは、従来通りシーンの役割割り当てを使う。
    if (ImGui::Checkbox("接触イベントの起点・相手を使う", &sequence_.useContactSubjects))
        RefreshPlayer(false);

    // 制作空間では仮モデル、実ステージでは配置済みObjectを見本にする。
    if (studioEnabled_) {
        ImGui::TextColored({0.4f, 0.9f, 0.7f, 1}, "制作空間 ON / 実ステージのObjectは操作しません");
        // 全体表示ボタンで再生を停止し、入口の固定視点に戻る。
        if (ImGui::Button("全体を見渡す（停止）"))
            PlaceStudioCamera();
        for (std::int32_t index = 0; index < 2; ++index) {
            ImGui::PushID(index);

            // 仮モデルの候補を開いた場合に、素材管理のモデル名を一覧にする。
            if (ImGui::BeginCombo(kLabels[index], sequence_.previewModels[index].c_str())) {
                for (const auto& model : ModelManager::GetInstance()->GetAvailableModelNames()) {
                    // 仮モデルの選択を受けたら、差し替え前に再生状態を復元して停止する。
                    if (ImGui::Selectable(model.c_str(), model == sequence_.previewModels[index])) {
                        player_.Stop(true);

                        if (auto* object = FindStudioObject(index)) {
                            // シーケンスに残す仮モデル名と、現在の仮オブジェクトの見た目を一緒に更新する。
                            object->SetModel(model);
                            sequence_.previewModels[index] = model;
                            RefreshPlayer(false);
                        }
                    }
                }

                ImGui::EndCombo();
            }

            ImGui::PopID();
        }

        ImGui::TextWrapped("仮モデルはシーケンスと一緒に保存します。対象・基準・カメラの基本構成で、実ステージのモデル"
                           "は変更しません。");
        // サンプル欄が開いているときだけ、新規作成の操作を出す。
        if (ImGui::TreeNode("サンプル（任意）")) {
            // 作成操作では、現在の編集内容を置き換える前に確認画面を出す。
            if (ImGui::Button("入口サンプルを新規作成"))
                ImGui::OpenPopup("入口サンプルを作成");
            // 確認画面を開いた場合に、上書きされる範囲を示して作成の選択を待つ。
            if (ImGui::BeginPopupModal("入口サンプルを作成", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                ImGui::TextWrapped("現在の未保存シーケンスを置き換えます。シーンや保存済みファイルは変更しません。");

                if (ImGui::Button("置き換えて作成")) {
                    // サンプルは編集中のシーケンスだけを置き換え、実ステージへ保存しない。
                    player_.Stop(true);
                    ResetTimelineInteraction();
                    sequence_.Clear();
                    sequence_.previewModels[1] = "Gimmicks/portal_gate";
                    // 制作空間の役者が見つかった場合は、サンプルの仮モデルへ戻す。
                    if (auto* actor = FindStudioObject(0))
                        actor->SetModel(sequence_.previewModels[0]);
                    // 制作空間の基準物が見つかった場合は、入口用のゲートモデルを割り当てる。
                    if (auto* reference = FindStudioObject(1))
                        reference->SetModel(sequence_.previewModels[1]);
                    sequence_.name = "entry_studio";
                    scenarioFiles_.SetDocument({});
                    sequence_.anchor = {"$Gate", -1};
                    templateActor_ = {"$Actor", -1};
                    templateCamera_ = {"$Camera", -1};
                    CinematicTransformTrack actor, camera;
                    actor.name = "登場キャラの移動";
                    actor.binding = templateActor_;
                    actor.anchorRelative = true;
                    camera.name = "演出カメラの移動";
                    camera.binding = templateCamera_;
                    camera.anchorRelative = true;
                    const engine::Vector3 positions[] = {{0, 0, 0}, {0, 2, 2.3f}, {0, 0, 5}, {0, 0, 5}};
                    const float times[] = {0, 0.9f, 1.8f, 2.7f};

                    // 役者と演出カメラを同じ時刻のキーで作り、入口の移動をすぐ再生できる形にする。
                    for (std::int32_t index = 0; index < 4; ++index) {
                        actor.keys.push_back({times[index], positions[index], {}, {1.7f, 1.7f, 1.7f}, 4});
                        const engine::Vector3 eye{-6.0f + index * 0.6f, 4, -10.0f + index};
                        const engine::Vector3 direction = positions[index] + engine::Vector3{0, 1, 0} - eye;
                        // 基準の少し上を向くよう、水平距離と高さ差から上下角、XZの方向から左右角を求める。
                        engine::Vector3 rotation{
                            -std::atan2(direction.y, std::sqrt(direction.x * direction.x + direction.z * direction.z)),
                            std::atan2(direction.x, direction.z), 0};
                        camera.keys.push_back({times[index], eye, rotation, {1, 1, 1}, 4});
                    }

                    // 同じ移動トラックのカメラへカットを割り当て、体のクリップをジャンプ区間に合わせる。
                    sequence_.transformTracks = {actor, camera};
                    CinematicCameraShot shot;
                    shot.name = "入口を映す";
                    shot.binding = templateCamera_;
                    shot.duration = 2.7f;
                    shot.blendInDuration = shot.blendOutDuration = 0;
                    sequence_.cameraShots.push_back(shot);
                    CinematicAnimationClipData motion;
                    motion.name = "跳び出しの身体動作";
                    motion.binding = templateActor_;
                    motion.driver = "Body";
                    motion.clipName = "player_jump";
                    motion.duration = 1.8f;
                    // 1秒分の身体動作を1.8秒かけて進める倍率を指定する。
                    motion.playbackSpeed = 1.0f / 1.8f;
                    sequence_.animationClips.push_back(motion);
                    sequence_.Sort();
                    currentScrubTime_ = 0;
                    selectedTrackKind_ = 0;
                    selectedTrackIndex_ = 0;
                    selectedKeyIndex_ = 0;
                    RefreshPlayer(false);
                    fileOperationStatus_ =
                        "入口サンプルを作成しました。再生して確認できます。まだファイルには保存していません。";
                    ImGui::CloseCurrentPopup();
                }

                ImGui::SameLine();
                // キャンセルでは編集データを保持したまま確認画面だけ閉じる。
                if (ImGui::Button("キャンセル"))
                    ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
            }

            ImGui::TreePop();
        }

        ImGui::TextWrapped(
            "実Object名のトラックは制作空間では再生しません。実シーンを使う場合は制作空間を終了してください。");
    // 制作空間の外では、開いているときだけ実シーンの役割割り当てを表示する。
    } else if (ImGui::TreeNode("実ステージで確認するための役割割り当て")) {
        for (std::int32_t index = 0; index < 3; ++index) {
            auto& binding = sequence_.roleBindings[index];
            ImGui::PushID(index);

            // 役割の割り当て欄を開いた場合に、解除や候補の選択を受け付ける。
            if (ImGui::BeginCombo(kLabels[index], binding.targetName.empty() ? "未設定" : binding.targetName.c_str())) {
                // 未設定を選んだら再生を停止し、役割を空にした状態でプレビューを更新する。
                if (ImGui::Selectable("未設定に戻す")) {
                    player_.Stop(true);
                    binding = {};
                    RefreshPlayer(false);
                }

                // 本番の対象候補からエディター専用物を除き、カメラの役割にはカメラだけを表示する。
                if (sceneManager_ && sceneManager_->GetCurrentScene()) {
                    for (auto& object : sceneManager_->GetCurrentScene()->GetObjects()) {
                        // 無効な参照や内部物を除き、カメラ役ではカメラ型以外も除外する。
                        if (!object || object->IsEditorInternal() || (index == 2 && !object->IsCameraObject()))
                            continue;
                        // 実オブジェクトを選ぶと、名前とイベント ID を記録し、プレビューへ読み直す。
                        if (ImGui::Selectable(object->GetName().c_str(), binding.targetName == object->GetName())) {
                            player_.Stop(true);
                            binding = {object->GetName(), object->GetEventId()};
                            RefreshPlayer(false);
                        }
                    }
                }

                ImGui::EndCombo();
            }

            ImGui::PopID();
        }

        ImGui::TextWrapped("接触イベントの対象を使う場合、演出対象は起こした側、基準オブジェクトはその相手です。接触のないプレビューにはここで選んだ実体を使います。");
        ImGui::TreePop();
    }

    // 操作結果がある場合に、直近の入退場やファイル操作の結果を表示する。
    if (!fileOperationStatus_.empty())
        ImGui::TextWrapped("%s", fileOperationStatus_.c_str());
#endif
}

void GhostDirector::DrawImGui() {
#ifdef USE_IMGUI
    // 映像・時間軸・選択内容を別領域へ配置する編集画面の入口です。
    ImGui::SeparatorText("演出制作");
    ImGui::TextWrapped("中央：映像 / 下：再生とトラック / 右：選択項目の編集");
    // 対象欄が開いている場合は制作空間または実シーンの割り当てを表示する。
    if (ImGui::CollapsingHeader("プレビュー空間と対象", ImGuiTreeNodeFlags_DefaultOpen))
        DrawStudioControls();
    DrawInspectorContents();
    // 設定確認の欄を開いた場合は、シーケンスの確認情報を表示する。
    if (ImGui::CollapsingHeader("設定チェック"))
        DrawAuthoringGuide();
    // 補助欄を開いた場合は、基準点と入口テンプレートの設定を表示する。
    if (ImGui::CollapsingHeader("補助：基準点・入口テンプレート"))
        DrawAnchorTemplateEditor();
#endif
}

void GhostDirector::DrawTimelinePanel() {
#ifdef USE_IMGUI
    // 映像は中央のGame Viewだけを使用し、時間軸は既存の下側ドックへ配置する。
    UpdateDocumentDirty();
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove;
    // 変更の保存待ちはドックのタブに表示し、時間軸や再生の状態は変えない。
    if (documentDirty_) flags |= ImGuiWindowFlags_UnsavedDocument;
    // タイムラインのウィンドウが表示可能な場合にだけ、操作欄とトラックを描画する。
    if (ImGui::Begin("演出制作 - Timeline", nullptr, flags)) {
        ImGui::TextUnformatted("演出制作   |   トラックを選択 → 右側で編集   /   時間軸をクリックして確認");
        DrawTransportControls();
        ImGui::SetNextItemWidth(150);
        ImGui::SliderFloat("時間軸の倍率", &timelinePixelsPerSecond_, 40, 240, "%.0f px/s");
        DrawTimelineVfxPalette();
        DrawTimelineCanvas();
    }

    ImGui::End();
#endif
}

} // namespace engine
