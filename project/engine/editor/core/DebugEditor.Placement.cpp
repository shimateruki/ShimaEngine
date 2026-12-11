#define NOMINMAX
#include "engine/graphics/3d/material/MaterialType.h"
#include <cstdint>
#include "DebugEditor.h"
#ifdef USE_IMGUI
#include "engine/editor/scene/placement/TerrainPlacementEditor.h"
#endif
#include <numbers>
#include "SceneManager.h"    
#include "BaseScene.h"      
#include "engine/graphics/effect/DecalSystem.h"
#include "Object3D.h"
#include "imgui.h"
#include <fstream>
#include <string>
#include <vector>
#include "json.hpp"
#include "ImGuizmo.h"
#include "CameraManager.h"
#include "WinApp.h"
#include "Math.h"
#include "DirectXCommon.h"
#include "CollisionConfig.h"
#include "ModelManager.h"      
#include "InputManager.h"    
#include <cmath>
#include <cassert> 
#include <algorithm>
#include <limits>
#include <chrono>
#include <cctype>
#include <ctime>
#include <cwctype>
#include <iomanip>
#include <sstream>
#include "GhostRecorder.h" 
#include "engine/editor/graphics/camera/CameraEditor.h"
#include "Transform.h"
#include "ParticleManager.h"
#include "EditorManager.h"
#include "PostEffectEditor.h"
#include "SpriteDebugEditor.h"
#include "ParticleEditor.h"
#include "GpuParticleEditor.h"
#include "VfxSequencerEditor.h"
#include "LightEditor.h"      
#include "IconsFontAwesome5.h"

#include <DebugConsole.h>
#include <CollisionManager.h>
#include <filesystem> // ファイル操作用
#include <game/system/combat/BulletManager.h>
#include "engine/editor/assets/preset/PresetManager.h"
#include <PresetEditor.h>
#include <MeshEffectManager.h>
#include <unordered_map>
#include <utility>
namespace fs = std::filesystem;





namespace {
    // 新規配置位置の持ち上げ量をCollider優先、次にTransformから求めます。
    float GetCreateYOffsetForObject(const engine::Object3D* object) {
        // 当たり判定の高さを優先し、未設定ならモデルの倍率から置く高さを推定する。
        // 候補が無ければ既定の高さを使う。
        if (!object)
            return 1.0f;

        const auto& collider = object->GetColliderConfig();
        // コライダーのY方向が正なら、配置の高さとして優先する。
        if (collider.size.y > 0.0f)
            return collider.size.y;
        // 高さの指定が無い場合は、正のX側のサイズを高さの代わりに使う。
        if (collider.size.x > 0.0f)
            return collider.size.x;

        const engine::Transform& transform = object->GetTransform();
        // コライダーから高さを取れない場合は、正のY倍率を代用する。
        if (transform.scale.y > 0.0f)
            return transform.scale.y;
        return 1.0f;
    }

    engine::Vector3 GetPlacementExtents(const engine::Object3D* object) {
        // ローカルの半寸法を返す。拡大率は後でワールド行列から一度だけ適用する。
        if (!object)
            return { 1.0f, 1.0f, 1.0f };

        const auto& collider = object->GetColliderConfig();
        return {
            collider.size.x > 0.0f ? collider.size.x : 1.0f,
            collider.size.y > 0.0f ? collider.size.y : 1.0f,
            collider.size.z > 0.0f ? collider.size.z : 1.0f
        };
    }

    bool IsNearlyZero(const engine::Vector3& value) {
        return std::abs(value.x) < 0.0001f &&
            std::abs(value.y) < 0.0001f &&
            std::abs(value.z) < 0.0001f;
    }

    // 交差面の法線を単位長にそろえる。向きが定まらない場合は床と同じ +Y を使う。
    engine::Vector3 NormalizeOrUp(const engine::Vector3& value) {
        // 法線の全成分がほぼゼロなら正規化せず、上向きに置き換える。
        if (IsNearlyZero(value)) {
            return { 0.0f, 1.0f, 0.0f };
        }

        return engine::Math::Normalize(value);
    }

    void ApplyEditorPreviewLightOverride(engine::Object3D* object) {
        // 配置プレビューはシーン照明の暗さに埋もれないよう自己発光で表示する。
        // 対象がなければ照明を上書きできない。
        if (!object) {
            return;
        }

        // 材質を編集できる場合だけ、シーン照明を切って発光量を補う。
        if (auto* material = object->GetMaterialData()) {
            object->SetEnableLighting(false);
            object->SetSelectedLighting(0);
            object->SetEmissive((std::max)(material->emissive, 1.0f));
        }
    }

    // 配置物の原点から、接地面の法線方向へ離す距離を返す。
    float GetSurfaceOffset(const engine::Object3D* object, const engine::Vector3& normal) {
        // デカールは投影対象との距離を自身のdepthOffsetで指定する。
        if (object && object->IsDecal()) return object->GetDecalSettings().depthOffset;
        // 物体が指定されていない場合は既定の距離を返す。
        if (!object) return 1.0f;
        const auto world = object->GetWorldMatrix();
        auto* model = object->GetModel();
        engine::Vector3 lo, hi;
        // モデルを取得できる場合は、最初にモデル全体の境界を採用する。
        if (model) {
            lo = model->GetLocalAabbMin(); hi = model->GetLocalAabbMax();
            // 分割されたモデルは、表示中のメッシュだけを配置物の寸法に使う。
            const std::int32_t index = object->GetMeshDrawIndex();
            const auto& meshes = model->GetModelData().meshes;
            // 表示対象のメッシュ番号が有効で頂点もある場合だけ、そのメッシュの境界を作り直す。
            if (index >= 0 && index < static_cast<std::int32_t>(meshes.size()) && !meshes[index].vertices.empty()) {
                lo = {(std::numeric_limits<float>::max)(), (std::numeric_limits<float>::max)(), (std::numeric_limits<float>::max)()};
                hi = -lo;
                for (const auto& vertex : meshes[index].vertices) {
                    lo.x = (std::min)(lo.x, vertex.position.x); hi.x = (std::max)(hi.x, vertex.position.x);
                    lo.y = (std::min)(lo.y, vertex.position.y); hi.y = (std::max)(hi.y, vertex.position.y);
                    lo.z = (std::min)(lo.z, vertex.position.z); hi.z = (std::max)(hi.z, vertex.position.z);
                }
            }
        // モデルが無ければ、コライダーの中心と半寸法で境界を代用する。
        } else {
            const auto extents = GetPlacementExtents(object);
            const auto center = object->GetColliderConfig().center;
            lo = center - extents; hi = center + extents;
        }
        // 原点から各隅までのベクトルを面法線へ投影し、最も面へ近い底面を求める。
        // 位置の平行移動を除くことで、親の拡大・回転・モデルの原点ずれを保持する。
        float minimum = (std::numeric_limits<float>::max)();
        for (std::int32_t bits = 0; bits < 8; ++bits) {
            const engine::Vector3 corner{bits & 1 ? hi.x : lo.x, bits & 2 ? hi.y : lo.y, bits & 4 ? hi.z : lo.z};
            minimum = (std::min)(minimum, engine::Math::Dot(engine::Math::TransformNormal(corner, world), normal));
        }
        return -minimum;
    }

    engine::Vector3 GetSurfaceAlignedRotation(const engine::Vector3& currentRotation, const engine::Vector3& normal) {
        // 面法線の主軸に合わせて設置物を回し、水平面では現在の向きを残す。
        constexpr float kHalfPi = std::numbers::pi_v<float> * 0.5f;
        engine::Vector3 n = NormalizeOrUp(normal);

        // Yの成分が最大の面は床か天井として扱う。
        if (std::abs(n.y) >= std::abs(n.x) && std::abs(n.y) >= std::abs(n.z)) {
            // 下向き法線の天井に対しては、上下を反転させる。
            if (n.y < 0.0f) {
                return { std::numbers::pi_v<float>, currentRotation.y, 0.0f };
            }

            return { 0.0f, currentRotation.y, 0.0f };
        }

        // 横向きでX成分が主なら、法線が向く側に応じてZ軸の回転を決める。
        if (std::abs(n.x) >= std::abs(n.z)) {
            return { 0.0f, currentRotation.y, n.x > 0.0f ? -kHalfPi : kHalfPi };
        }

        // 残るZ方向の面はX軸回転で合わせる。
        return { n.z > 0.0f ? kHalfPi : -kHalfPi, currentRotation.y, 0.0f };
    }

    void ApplyGridSnap(engine::Vector3& position, const engine::Vector3& normal, bool hasSurface, bool enabled, float snapValue) {
        // 接地面に垂直な軸は動かさず、面に沿う座標だけ格子へ吸着させる。
        if (!enabled || snapValue <= 0.0f)
            return;

        const auto beforeSnap = position;
        // 面がないか、X方向が面にほぼ沿う場合はXを格子へ丸める。
        if (!hasSurface || std::abs(normal.x) < 0.5f) {
            position.x = std::round(position.x / snapValue) * snapValue;
        }

        // Yは床なしの仮位置では固定する。壁面などY方向が面に沿う場合に丸める。
        if (hasSurface && std::abs(normal.y) < 0.5f) {
            position.y = std::round(position.y / snapValue) * snapValue;
        }

        // 面がないか、Z方向が面にほぼ沿う場合はZを格子へ丸める。
        if (!hasSurface || std::abs(normal.z) < 0.5f) {
            position.z = std::round(position.z / snapValue) * snapValue;
        }
        // 斜面でも吸着後の点を同じ接平面へ戻し、面の奥へ埋め込まない。
        if (hasSurface)
            position = position - normal * engine::Math::Dot(position - beforeSnap, normal);
    }

    float Distance(const engine::Vector3& a, const engine::Vector3& b) {
        float dx = a.x - b.x;
        float dy = a.y - b.y;
        float dz = a.z - b.z;
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    }
}


namespace engine {

void DebugEditor::SetPreviewObject(std::unique_ptr<engine::Object3D> obj, const std::string& label) {
    // 前のプレビューの子と見た目を捨て、新しい候補の元状態を確定前に退避する。
    previewChildObjects_.clear();
    previewVisualStates_.clear();
    previewObject_ = std::move(obj);
    previewCreateCommandLabel_ = label;

    // 配置候補を取り消された場合は、前の候補の退避値と接点を空に戻す。
    if (!previewObject_) {
        previewObjectOriginalColor_ = { 1.0f, 1.0f, 1.0f, 1.0f };
        previewObjectOriginalBlendMode_ = BlendMode::kNormal;
        previewObjectOriginalMaterialType_ = engine::MaterialType::kStandard;
        previewObjectOriginalSelectedLighting_ = 2;
        previewObjectOriginalEnableLighting_ = 1;
        previewObjectOriginalEmissive_ = 1.0f;
        previewObjectOriginalClassName_.clear();
        previewObjectOriginalModelName_.clear();
        previewObjectOriginalModel_ = nullptr;
        previewObjectOriginalColliderConfig_ = engine::ColliderConfig{};
        previewObjectUsesFallbackModel_ = false;
        hasPreviewPlacementContact_ = false;
        return;
    }

    // 候補があるときは、半透明のプレビューへ変える前に元の表示設定を保存する。
    previewObjectOriginalColor_ = previewObject_->GetColor();
    previewObjectOriginalBlendMode_ = previewObject_->GetBlendMode();
    previewObjectOriginalMaterialType_ = previewObject_->GetMaterialType();

    // 材質データがある場合は、照明フラグの実値を退避する。
    if (auto* material = previewObject_->GetMaterialData()) {
        previewObjectOriginalSelectedLighting_ = material->selectedLighting;
        previewObjectOriginalEnableLighting_ = material->enableLighting;
    }
    // 材質を持たない場合は、復元用の照明値に既定値を使う。
    else {
        previewObjectOriginalSelectedLighting_ = 2;
        previewObjectOriginalEnableLighting_ = 1;
    }

    previewObjectOriginalEmissive_ = previewObject_->GetEmissive();
    previewObjectOriginalClassName_ = previewObject_->GetClassName();
    previewObjectOriginalModelName_ = previewObject_->GetModelName();
    previewObjectOriginalModel_ = previewObject_->GetModel();
    previewObjectOriginalColliderConfig_ = previewObject_->GetColliderConfig();
    previewObjectUsesFallbackModel_ = false;
    hasPreviewPlacementContact_ = false;
    ApplyPreviewVisual(previewObject_.get());
}

} // namespace engine

#ifdef USE_IMGUI
namespace engine {

bool DebugEditor::HasTerrainPlacementInput() const {
    return terrainPlacementEditor_ && terrainPlacementEditor_->IsCapturingInput();
}

} // namespace engine
#endif

namespace engine {

void DebugEditor::OpenGameViewCreateContextMenu() {
#ifdef USE_IMGUI
    // 配置・ブラシ・経路編集中は右クリックメニューを重ねない。
    // 配置先のシーンがまだなければメニューを要求しない。
    if (!sceneManager_ || !sceneManager_->GetCurrentScene())
        return;
    // プレイ中はGame Viewの右クリックを編集用に使わない。
    if (sceneManager_->IsPlaying())
        return;
    // 配置候補や連続配置、経路編集中は別の操作を優先する。
    if (previewObject_ || isPresetBrushMode_ || isPathEditMode_ || HasTerrainPlacementInput())
        return;

    // メニュー選択中のマウス移動で配置点が変わらないよう、画像内の位置とメニュー表示用の画面位置を別々に控える。
    gameViewCreateMenuMousePos_ = gameViewMousePos_;
    gameViewCreateMenuScreenPos_ = {
        gameViewOffset_.x + gameViewMousePos_.x,
        gameViewOffset_.y + gameViewMousePos_.y
    };

    requestGameViewCreateMenu_ = true;
#endif
}

void DebugEditor::StartGameViewCreatePreview(std::unique_ptr<engine::Object3D> object, const std::string& label) {
#ifdef USE_IMGUI
    // メニューを開いた位置へ初回の候補を置き、次フレーム以降はマウスへ追従させる。
    // 候補と配置先のどちらかが無ければ、プレビューを作らない。
    if (!object || !sceneManager_ || !sceneManager_->GetCurrentScene())
        return;
    // ゲームをプレイ中は編集用の配置を開始しない。
    if (sceneManager_->IsPlaying())
        return;

    // 連続配置中なら終了させて、単発の候補だけを残す。
    if (isPresetBrushMode_) {
        StopPresetBrush();
    }

    gameViewMousePos_ = gameViewCreateMenuMousePos_;
    SetPreviewObject(std::move(object), label);

    // 候補を保持できた場合は、メニューを開いた位置から初回の接点を求める。
    if (previewObject_) {
        PlacementResult placement = CalculateGameViewPlacement(previewObject_.get(), gameViewCreateMenuMousePos_, false);
        ApplyGameViewPlacement(previewObject_.get(), placement, true);
        ApplyPreviewVisual(previewObject_.get());
        DebugConsole::GetInstance()->AddLog("Preview Create: " + previewObject_->GetName());
    }
#else
    (void)object;
    (void)label;
#endif
}

void DebugEditor::StartGameViewCreatePreview(std::vector<std::unique_ptr<engine::Object3D>> objects, const std::string& label) {
#ifdef USE_IMGUI
    // 複合プリセットの先頭を配置基準とし、残りも確定までプレビュー所有にする。
    if (objects.empty())
        return;

    std::unique_ptr<engine::Object3D> root = std::move(objects.front());
    StartGameViewCreatePreview(std::move(root), label);
    // ルートの開始に失敗した場合は、残りの候補を取り込まない。
    if (!previewObject_)
        return;

    previewChildObjects_.reserve(objects.size() > 0 ? objects.size() - 1 : 0);

    for (size_t index = 1; index < objects.size(); ++index) {
        // 有効な子だけを候補として保持し、表示をプレビュー用に変える。
        if (objects[index]) {
            previewChildObjects_.push_back(std::move(objects[index]));
            ApplyPreviewVisual(previewChildObjects_.back().get());
        }
    }

    previewObject_->UpdateLocalMatrix();
    previewObject_->UpdateWorldMatrix();
#else
    (void)objects;
    (void)label;
#endif
}

void DebugEditor::DrawGameViewCreateContextMenu() {
#ifdef USE_IMGUI
    // Scene の作成メニューと、指定位置からの試験プレイを同じ右クリック位置へ出す。
    if (!sceneManager_ || !sceneManager_->GetCurrentScene())
        return;

    constexpr const char* kPopupName = "GameViewCreateContextMenu";

    // 新規の表示要求を消費したときだけポップアップを開く。
    if (requestGameViewCreateMenu_) {
        ImGui::OpenPopup(kPopupName);
        requestGameViewCreateMenu_ = false;
    }

    ImGui::SetNextWindowPos(
        ImVec2(gameViewCreateMenuScreenPos_.x, gameViewCreateMenuScreenPos_.y),
        ImGuiCond_Appearing);

    // ポップアップが描画可能な場合だけ、作成項目を階層画面と共通の処理で描く。
    if (ImGui::BeginPopup(kPopupName)) {
        hierarchyWindow_.DrawCreateContextMenu(sceneManager_->GetCurrentScene(), true);
        // 既存のシーン作成と同じGame Viewメニューから、道と植生の編集を開く。
        if (!prefabEditMode_ && ImGui::MenuItem("配置エディター")) {
            // 選択された時だけツールを所有し、通常の立ち上げでは配置用の状態を作らない。
            if (!terrainPlacementEditor_)
                terrainPlacementEditor_ = std::make_unique<TerrainPlacementEditor>();
            terrainPlacementEditor_->Open(*this);
        }

        // 試験プレイ開始の入口がセットされているときだけ、開始方法を表示する。
        if (playFromPositionCallback_) {
            ImGui::Separator();

            // クリック地点の試験プレイを選んだ場合は、配置候補点の1単位上から開始する。
            if (ImGui::MenuItem("プレイヤーをここから開始")) {
                engine::Vector3 position = CalculateGameViewCreatePosition(nullptr);
                position.y += 1.0f;
                playFromPositionCallback_(position, "GameView指定位置");
            }

            // 選択中のオブジェクトがあり、項目を押した場合は、その近くを開始点にする。
            if (selectedObject_ && ImGui::MenuItem("選択Object付近から開始")) {
                engine::Vector3 position = selectedObject_->GetWorldPosition();
                position.y += 1.0f;
                position.z += 2.0f;
                playFromPositionCallback_(position, "選択Object: " + selectedObject_->GetName());
            }

            // 名前ではなく Checkpoint イベントを持つ Object だけを試験プレイの開始候補にする。
            if (ImGui::BeginMenu("チェックポイントから開始")) {
                bool found = false;

                for (const auto& object : sceneManager_->GetCurrentScene()->GetObjects()) {
                    // 空の項目とCheckpointイベントを持たない項目は一覧に含めない。
                    if (!object || object->GetEventType() != EventType::kCheckpoint)
                        continue;
                    found = true;
                    engine::Vector3 position = object->GetWorldPosition();
                    position.y += 1.0f;

                    // Checkpointの名前を選んだ場合は、その位置の1単位上へプレイヤーを置く。
                    if (ImGui::MenuItem(object->GetName().c_str())) {
                        playFromPositionCallback_(position, "Checkpoint: " + object->GetName());
                    }
                }

                // 該当するCheckpointを移動先として表示できなかった場合は、その旨を案内する。
                if (!found)
                    ImGui::TextDisabled("Checkpoint EventのObjectがありません");
                ImGui::EndMenu();
            }
        }

        ImGui::EndPopup();
    }
#endif
}

engine::Vector3 DebugEditor::CalculateGameViewCreatePosition(const engine::Object3D* object) {
    // レイで配置先を得られない場合だけ、Object 固有の生成高さへ戻す。
    PlacementResult placement = CalculateGameViewPlacement(object, gameViewCreateMenuMousePos_, false);
    // 利用できる位置を得た場合は、レイの仮位置も含めてその計算結果を返す。
    if (placement.found)
        return placement.position;
    return { 0.0f, GetCreateYOffsetForObject(object), 0.0f };
}

DebugEditor::PlacementResult DebugEditor::CalculateGameViewPlacement(const engine::Object3D* object, const engine::Vector2& mousePos, bool useGridSnap,
    const std::vector<std::unique_ptr<engine::Object3D>>* group,
    const std::unordered_set<std::string>* ignoredRootGuids) {
    // 選択と同じ可視モデルの面を使い、Colliderや仮の単位箱を配置先にしない。
    PlacementResult result;

    // シーンがない場合でも候補を表示できるよう、原点近くの既定位置を返す。
    if (!sceneManager_ || !sceneManager_->GetCurrentScene()) {
        result.position = { 0.0f, GetCreateYOffsetForObject(object), 0.0f };
        result.found = true;
        return result;
    }

    engine::Math math;
    // 画面上のカーソルをワールドレイへ変換し、方向を作れない場合は配置点を決めない。
    engine::Ray ray = ScreenPointToRay(mousePos);

    // レイの方向が作れないときは、配置に失敗した結果を返す。
    if (IsNearlyZero(ray.diff)) {
        return result;
    }

    engine::RayResult best{};
    RaycastSceneSurface(ray, best, nullptr, object, false, ignoredRootGuids);

    auto offsetForSurface = [&](const engine::Vector3& normal) {
        // 対象が無いかグループを使わない場合は、単体用の接地判定へ渡します。
        if (!object || !group) return GetSurfaceOffset(object, normal);
        const auto origin = object->GetWorldPosition();
        float offset = (std::numeric_limits<float>::lowest)();
        bool hasModel = false;
        // 空の親を持つPrefabも、見えている子全体の底面を面へ合わせる。
        for (const auto& child : *group) {
            // 描画可能なモデルを持つ子だけを、合成した接地寸法に含める。
            if (!child || !child->GetModel() || !child->GetIsRenderVisible()) continue;
            hasModel = true;
            // 子の原点と親の原点の差を面の法線へ射影する。全ての子を面の外に置ける最大の移動量を採用する。
            offset = (std::max)(offset, GetSurfaceOffset(child.get(), normal) -
                engine::Math::Dot(child->GetWorldPosition() - origin, normal));
        }
        return hasModel ? offset : GetSurfaceOffset(object, normal);
    };

    float surfaceOffset = 0.0f;

    // 何にも当たらなければ基準平面、平面にも届かなければレイ上の仮位置を使う。
    // シーン内の面に当たったときは、その点と法線で配置を決める。
    if (best.isHit) {
        result.normal = NormalizeOrUp(best.normal);
        result.contactPosition = best.point;
        surfaceOffset = offsetForSurface(result.normal);
        result.position = result.contactPosition + result.normal * surfaceOffset;
        result.found = true;
        result.hasSurface = true;
    }
    // シーンの面に当たらないときは、基準平面を床として使う。
    else if (IntersectRayPlane(ray, result.contactPosition)) {
        result.normal = { 0.0f, 1.0f, 0.0f };
        surfaceOffset = offsetForSurface(result.normal);
        result.position = result.contactPosition + result.normal * surfaceOffset;
        result.found = true;
        result.hasSurface = true;
    }
    // 基準平面にも当たらないときは、面なしの仮位置を使う。
    else {
        result.normal = { 0.0f, 1.0f, 0.0f };
        // 面が見つからない場合は、レイの始点から10ワールド単位だけ進んで配置プレビューを残す。
        result.position = ray.origin + math.Normalize(ray.diff) * 10.0f;
        result.contactPosition = result.position;
        result.found = true;
        result.hasSurface = false;
    }

    // 吸着後の位置から接点を逆算し、デカールの面合わせにも同じ点を渡す。
    ApplyGridSnap(result.position, result.normal, result.hasSurface, useGridSnap && isGridSnapEnabled_, snapValue_);
    result.contactPosition = result.hasSurface ? result.position - result.normal * surfaceOffset : result.position;
    return result;
}

DebugEditor::PlacementResult DebugEditor::PlaceGameViewObjects(
    std::vector<std::unique_ptr<engine::Object3D>>& objects, const engine::Vector2& mousePos, bool useGridSnap,
    const std::unordered_set<std::string>* ignoredRootGuids) {
    // 先頭が配置基準のルート。親子の姿勢から高さを計算するので、ルートのワールド行列を更新してからグループ全体を渡す。
    if (objects.empty() || !objects.front()) return {};
    auto* root = objects.front().get();
    root->UpdateWorldMatrix();
    const auto placement = CalculateGameViewPlacement(root, mousePos, useGridSnap, &objects, ignoredRootGuids);
    // 配置結果が有効なときだけ、グループのルートへ姿勢を適用する。
    if (placement.found)
        ApplyGameViewPlacement(root, placement, root->IsDecal());
    return placement;
}

void DebugEditor::ApplyGameViewPlacement(engine::Object3D* object, const PlacementResult& placement, bool alignToSurface) {
    // デカールは専用の面合わせを使い、通常 Object は法線に応じた回転だけ適用する。
    if (!object || !placement.found)
        return;

    object->SetTranslate(placement.position);

    if (alignToSurface && placement.hasSurface && object->IsDecal()) {
        // オブジェクト原点ではなくレイが当たった接点を渡し、面からの浮き量はデカール設定のdepthOffsetへ任せる。
        DecalSystem::AlignToSurface(
            *object, placement.contactPosition, placement.normal, 0.0f,
            object->GetDecalSettings().depthOffset);
        // 未確定の候補であれば、デカールの接点を画面上の印に使えるよう控える。
        if (object == previewObject_.get()) {
            previewPlacementContactPosition_ = placement.contactPosition;
            hasPreviewPlacementContact_ = placement.found;
        }

        return;
    }

    // 通常のオブジェクトでも面合わせが選ばれていれば、法線に合わせて回す。
    if (alignToSurface && placement.hasSurface) {
        object->SetRotation(GetSurfaceAlignedRotation(object->GetTransform()->rotate, placement.normal));
        // 回転後の姿勢でモデル下端を計り直す。回転前の厚みを使うと面へ食い込む。
        object->UpdateWorldMatrix();
        object->SetTranslate(placement.contactPosition + placement.normal * GetSurfaceOffset(object, placement.normal));
    }

    // このオブジェクトが表示中の候補なら、接点の履歴を更新する。
    if (object == previewObject_.get()) {
        previewPlacementContactPosition_ = placement.contactPosition;
        hasPreviewPlacementContact_ = placement.found;
    }

    // 次の表示が新しい配置を参照できるよう、ローカル・ワールドの行列を更新する。
    object->UpdateLocalMatrix();
    object->UpdateWorldMatrix();

    // 描画担当が存在する場合は、新しい姿勢をフレームの描画へ渡す。
    if (object->GetMeshRenderer()) {
        object->GetMeshRenderer()->Update();
    }
}

void DebugEditor::UpdatePreviewPlacement() {
#ifdef USE_IMGUI
    // Game View 上にカーソルがある間だけ、未確定 Object の位置を再計算する。
    if (!previewObject_ || !isGameViewHovered_)
        return;

    PlacementResult placement = CalculateGameViewPlacement(previewObject_.get(), gameViewMousePos_, false);
    ApplyGameViewPlacement(previewObject_.get(), placement, true);
    ApplyPreviewVisual(previewObject_.get());
#endif
}

void DebugEditor::ConfirmPreviewPlacement() {
    // 確定前に半透明表示を戻し、複数 Object をまとめて Undo 対象の作成命令へ渡す。
    if (!previewObject_)
        return;

    std::string createdName = previewObject_->GetName();
    RestorePreviewVisual(previewObject_.get());
    previewObject_->UpdateLocalMatrix();
    previewObject_->UpdateWorldMatrix();

    std::vector<std::unique_ptr<engine::Object3D>> createdObjects;
    createdObjects.reserve(previewChildObjects_.size() + 1);
    createdObjects.push_back(std::move(previewObject_));

    for (auto& child : previewChildObjects_) {
        // 有効な子個体は見た目と行列を復元し、同じ作成命令へ移す。
        if (child) {
            RestorePreviewVisual(child.get());
            child->UpdateLocalMatrix();
            child->UpdateWorldMatrix();
            createdObjects.push_back(std::move(child));
        }
    }

    previewChildObjects_.clear();

    AddEditorObjects(std::move(createdObjects), previewCreateCommandLabel_);
    DebugConsole::GetInstance()->AddLog("Create: " + createdName);
    previewCreateCommandLabel_ = "Place Preview Object";
    previewVisualStates_.clear();
}

void DebugEditor::CancelPreviewPlacement() {
    // Scene に追加していない候補を破棄するため、Undo 履歴には何も積まない。
    if (!previewObject_)
        return;

    DebugConsole::GetInstance()->AddLog("Cancel Preview Create: " + previewObject_->GetName());
    previewChildObjects_.clear();
    previewObject_ = nullptr;
    previewVisualStates_.clear();
    previewCreateCommandLabel_ = "Place Preview Object";
}

void DebugEditor::StartPresetBrush(const std::string& presetName) {
#ifdef USE_IMGUI
    // 単発配置の候補を消してから連続配置へ切り替え、前回の刻印間隔をリセットする。
    // 名前のないプリセットや配置先のないシーンではブラシを開始しない。
    if (presetName.empty() || !sceneManager_ || !sceneManager_->GetCurrentScene())
        return;
    // ゲームのプレイ中や経路の編集中はブラシ操作へ切り替えない。
    if (sceneManager_->IsPlaying() || isPathEditMode_)
        return;

    // 単発の候補が残っていれば、先に未確定の表示を終了する。
    if (previewObject_) {
        CancelPreviewPlacement();
    }

    brushStampedRootGuids_.clear();
    brushPresetName_ = presetName;
    isPresetBrushMode_ = true;
    hasLastBrushStamp_ = false;
    RebuildPresetBrushPreview();
    // 見本の再作成中にブラシが停止された場合は、開始ログを出さない。
    if (!isPresetBrushMode_)
        return;

    DebugConsole::GetInstance()->AddLog("Brush Start: " + brushPresetName_);
#else
    (void)presetName;
#endif
}

void DebugEditor::StopPresetBrush() {
    // プレビューだけ破棄し、確定済みの Object は Scene に残す。
    if (!isPresetBrushMode_)
        return;

    DebugConsole::GetInstance()->AddLog("Brush Stop: " + brushPresetName_);
    isPresetBrushMode_ = false;
    brushStampedRootGuids_.clear();
    brushPresetName_.clear();
    brushPlacement_ = {};
    brushPresetSource_ = {};
    brushPreviewObjects_.clear();
    hasLastBrushStamp_ = false;
}

void DebugEditor::RebuildPresetBrushPreview() {
    // 再生成中は前の位置を確定できない。空の親には接地用の仮モデルを追加しない。
    brushPlacement_ = {};
    brushPresetSource_ = {};
    brushPreviewObjects_.clear();
    // 対象シーンと名前が揃うまでは、古い見本を残さず再作成を見送る。
    if (!sceneManager_ || !sceneManager_->GetCurrentScene() || brushPresetName_.empty())
        return;

    engine::BaseScene* scene = sceneManager_->GetCurrentScene();
    engine::Object3DCommon* common = scene->GetObject3DCommon();
    // 3Dオブジェクトを初期化できる共通資源がない場合は作成を保留する。
    if (!common)
        return;

    brushPreviewObjects_ = PresetManager::GetInstance()->CreateObjectsFromPreset(brushPresetName_, common);

    // プリセットから個体を一つも作れなければ、ブラシ自体を停止する。
    if (brushPreviewObjects_.empty()) {
        StopPresetBrush();
        return;
    }

    brushPresetSource_ = PresetManager::GetInstance()->GetPresets().at(brushPresetName_);
    AssignPresetInstanceNames(scene, brushPresetName_, brushPreviewObjects_, PresetRootName::kDisplayName);

    for (auto& object : brushPreviewObjects_) {
        ApplyBrushPreviewVisual(object.get());
    }
}

void DebugEditor::UpdatePresetBrush() {
#ifdef USE_IMGUI
    // カーソルへの追従と刻印を分け、Gizmo 操作中は誤配置しない。
    // 連続配置が有効なフレームだけ専用の入力を確認する。
    if (!isPresetBrushMode_)
        return;
    // シーンがなくなったかプレイに切り替わった場合は、連続配置も終了する。
    if (!sceneManager_ || !sceneManager_->GetCurrentScene() || sceneManager_->IsPlaying()) {
        StopPresetBrush();
        return;
    }

    engine::InputManager* input = engine::InputManager::GetInstance();

    // Eの押下を取得した場合は、カーソル位置に関係なくブラシを終了する。
    if (input && input->IsKeyTriggered(DIK_E)) {
        StopPresetBrush();
        return;
    }

    // Game View上での右クリックは、ブラシを終了する操作として扱う。
    if (isGameViewHovered_ && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        StopPresetBrush();
        return;
    }

    // 見本がないときは、今のプリセット設定から作り直す。
    if (brushPreviewObjects_.empty()) {
        RebuildPresetBrushPreview();
    }

    // 再作成後も見本がなければ、接点を計算せず終了する。
    if (brushPreviewObjects_.empty())
        return;

    // 範囲外・他のUI・Gizmo操作中は古い位置へ刻印しない。
    brushPlacement_ = {};
    // カーソルが画像外かGizmoの操作範囲内なら、刻印も追従も行わない。
    if (!isGameViewHovered_ || ImGuizmo::IsOver() || ImGuizmo::IsUsing()) return;

    engine::Object3D* root = brushPreviewObjects_.front().get();
    brushPlacement_ = PlaceGameViewObjects(brushPreviewObjects_, gameViewMousePos_, true, &brushStampedRootGuids_);
    // 正しい配置位置を得られないフレームでは、描画状態や刻印入力を進めない。
    if (!brushPlacement_.found) return;

    for (auto& object : brushPreviewObjects_) {
        ApplyBrushPreviewVisual(object.get());
    }

    bool clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    bool dragging = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    // 左ボタンのクリックも押し続けも無ければ、見本だけを更新する。
    if (!clicked && !dragging)
        return;

    engine::Vector3 stampPosition = root->GetWorldPosition();
    // 配置間隔はスクリーン上のピクセルではなく、直前に置いたルートとのワールド距離。
    float spacing = std::max(brushSpacing_, 0.0f);
    bool farEnough = !hasLastBrushStamp_ || Distance(stampPosition, lastBrushStampPosition_) >= spacing;

    // ドラッグ中は前回位置との距離で間引き、クリック時は必ず一つ置く。
    if (clicked || farEnough) {
        StampPresetBrush();
    }
#endif
}

void DebugEditor::StampPresetBrush() {
    // プレビューそのものは再利用し、実配置用のインスタンスを別に生成する。
    // 有効な接点・見本・名前と編集中の安定したシーンが揃う場合だけ配置を確定する。
    if (!isPresetBrushMode_ || !brushPlacement_.found || !sceneManager_ || !sceneManager_->GetCurrentScene() ||
        sceneManager_->IsPlaying() || sceneManager_->IsTransitioning() || brushPresetName_.empty() || brushPreviewObjects_.empty())
        return;

    // Asset編集が見本の作成後に入ったら、先に表示を更新してから次の刻印を待つ。
    const auto& presets = PresetManager::GetInstance()->GetPresets();
    const auto source = presets.find(brushPresetName_);
    // 元のプリセットが消えたか内容が変わっていれば、古い見本を確定せずに表示を更新する。
    if (source == presets.end() || source->second != brushPresetSource_) {
        RebuildPresetBrushPreview();
        return;
    }

    engine::BaseScene* scene = sceneManager_->GetCurrentScene();
    engine::Object3DCommon* common = scene->GetObject3DCommon();
    // オブジェクトの初期化に使う3D共通資源がなければ、確定用の個体を作れない。
    if (!common)
        return;

    auto objects = PresetManager::GetInstance()->CreateObjectsFromPreset(brushPresetName_, common);
    // プリセットから個体を生成できなければ、作成命令を積まない。
    if (objects.empty())
        return;

    AssignPresetInstanceNames(scene, brushPresetName_, objects, PresetRootName::kDisplayName);
    // 見本と個体数が違う場合は対応付けができないため、見本を作り直して次の入力を待つ。
    if (objects.size() != brushPreviewObjects_.size()) {
        RebuildPresetBrushPreview();
        return;
    }
    // 同じAssetから作った全ノードへ、見本で確認したローカル姿勢だけを渡す。
    // 表示用の色・材質はコピーせず、Quaternion優先フラグやScaleを失わない。
    for (size_t i = 0; i < objects.size(); ++i)
        objects[i]->SetLocalTransform(*brushPreviewObjects_[i]->GetTransform());
    auto* root = objects.front().get();
    root->UpdateWorldMatrix();
    const auto stampPosition = root->GetWorldPosition();

    AddEditorObjects(std::move(objects), "Brush Preset " + brushPresetName_);
    // 親のGUIDだけで子孫も除外し、次フレームに見本が自分の刻印へ登ることを防ぐ。
    brushStampedRootGuids_.insert(root->GetPersistentGuid());
    lastBrushStampPosition_ = stampPosition;
    hasLastBrushStamp_ = true;
}

void DebugEditor::DrawPresetBrushOverlay() {
#ifdef USE_IMGUI
    // Game View の左上に現在の対象と間隔を置き、配置中にも調整できるようにする。
    if (!isPresetBrushMode_)
        return;

    // 実モデルを持たない親やTriggerも、接点マーカーで位置を示す。
    // 見本用の立方体をObjectへ付けず、接地寸法と表示用の印を分離する。
    if (brushPlacement_.found) {
        const auto point = WorldToScreen(brushPlacement_.contactPosition);
        // 接点がカメラの前に投影できたときだけ、画像の内側へ印を描く。
        if (point.z >= 0) {
            auto* draw = ImGui::GetWindowDrawList();
            draw->PushClipRect({gameViewOffset_.x, gameViewOffset_.y},
                {gameViewOffset_.x + gameViewSize_.x, gameViewOffset_.y + gameViewSize_.y}, true);
            const ImVec2 center{point.x, point.y};
            const auto color = IM_COL32(255, 235, 100, 240);
            draw->AddCircle(center, 7.0f, color, 20, 2.0f);
            draw->AddLine({point.x - 11, point.y}, {point.x + 11, point.y}, color, 1.5f);
            draw->AddLine({point.x, point.y - 11}, {point.x, point.y + 11}, color, 1.5f);
            draw->PopClipRect();
        }
    }
    ImGui::SetNextWindowPos(ImVec2(gameViewOffset_.x + 12.0f, gameViewOffset_.y + 12.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.78f);
    ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings;

    // ブラシのウィンドウを開けたときだけ、現在の対象・間隔・終了操作を描く。
    if (ImGui::Begin("プリセットブラシ", nullptr, flags)) {
        ImGui::Text("対象: %s", brushPresetName_.c_str());
        ImGui::SliderFloat("配置間隔", &brushSpacing_, 0.0f, 10.0f, "%.2f");
        ImGui::TextDisabled("左ドラッグ: 配置 / 右クリック or E: 終了");

        // 終了ボタンが選ばれたフレームは、見本とブラシの入力を解除する。
        if (ImGui::Button("ブラシ終了")) {
            StopPresetBrush();
        }
    }

    ImGui::End();
#endif
}

void DebugEditor::ApplyBrushPreviewVisual(engine::Object3D* object) {
    // 元プリセットを編集せず、見本の Object だけ半透明・高輝度で表示する。
    if (!object || !object->GetModel())
        return;

    // クラスとモデルは元のまま保つ。面合わせに必要なDecal判定も維持する。
    object->SetMaterialType(engine::MaterialType::kStandard);
    object->SetBlendMode(BlendMode::kNormal);
    engine::Vector4 color = object->GetColor();
    object->SetColor({ color.x, color.y, color.z, 0.45f });
    object->SetEmissive(std::max(object->GetEmissive(), 1.4f));
    ApplyEditorPreviewLightOverride(object);
    object->UpdateLocalMatrix();
    object->UpdateWorldMatrix();

    // 描画担当を取得できれば、見本の色と行列をその描画へ反映する。
    if (object->GetMeshRenderer()) {
        object->GetMeshRenderer()->Update();
    }
}

void DebugEditor::ApplyPreviewVisual(engine::Object3D* object) {
    // 初回だけ元の材質状態を保存し、毎フレームの着色で退避値を上書きしない。
    if (!object)
        return;

    // モデルなしの候補では、仮モデルをまだ適用していない場合だけ表示用の箱を使う。
    if (!previewObjectUsesFallbackModel_ && !object->GetModel()) {
        object->SetModel("Primitives/cube");
        object->SetColliderConfig(previewObjectOriginalColliderConfig_);
        previewObjectUsesFallbackModel_ = true;
    }

    // この候補の状態が未記録なら、見た目を書き換える前に退避する。
    if (previewVisualStates_.find(object) == previewVisualStates_.end()) {
        PreviewVisualState state;
        state.className = object->GetClassName();
        state.color = object->GetColor();
        state.blendMode = object->GetBlendMode();
        state.materialType = object->GetMaterialType();
        state.emissive = object->GetEmissive();

        // 元の材質データが存在する場合だけ、現在の照明フラグを記録する。
        if (auto* material = object->GetMaterialData()) {
            state.selectedLighting = material->selectedLighting;
            state.enableLighting = material->enableLighting;
        }

        previewVisualStates_[object] = state;
    }

    object->SetMaterialType(engine::MaterialType::kStandard);
    object->SetBlendMode(BlendMode::kNormal);
    object->SetEmissive(1.25f);
    object->SetColor({ 0.45f, 1.0f, 0.68f, 0.46f });
    ApplyEditorPreviewLightOverride(object);
}

void DebugEditor::RestorePreviewVisual(engine::Object3D* object) {
    // 確定時には仮モデルとプレビュー用の材質設定を外し、作成前の見た目へ戻す。
    if (!object)
        return;

    // 仮モデルが使われていれば、材質を戻す前に元のモデルと判定へ戻す。
    if (previewObjectUsesFallbackModel_) {
        // 元のモデル名が記録されている場合は、その名前から復元する。
        if (!previewObjectOriginalModelName_.empty()) {
            object->SetModel(previewObjectOriginalModelName_);
        }
        // 名前を持たない場合は、退避したモデルへの参照で復元する。
        else {
            object->SetModel(previewObjectOriginalModel_);
        }

        // モデルの再設定で別の判定形状になり得るため、モデルを戻した後でコライダーの記録を適用する。
        object->SetColliderConfig(previewObjectOriginalColliderConfig_);
        previewObjectUsesFallbackModel_ = false;
    }

    // 確定する個体ごとの退避があれば優先する。なければ単体プレビューの開始時に控えた設定を使う。
    const auto stateIt = previewVisualStates_.find(object);

    // 候補ごとの退避を見つけた場合は、その候補専用の設定を適用する。
    if (stateIt != previewVisualStates_.end()) {
        const PreviewVisualState& state = stateIt->second;
        object->SetClassName(state.className);
        object->SetMaterialType(state.materialType);
        object->SetBlendMode(state.blendMode);

        // 復元先の材質データが存在する場合だけ、個別に記録した照明を設定する。
        if (auto* material = object->GetMaterialData()) {
            object->SetSelectedLighting(state.selectedLighting);
            object->SetEnableLighting(state.enableLighting != 0);
        }

        object->SetEmissive(state.emissive);
        object->SetColor(state.color);
        return;
    }

    // 個別の退避を持たない場合は、プレビュー開始時に控えた共通の退避値を使う。
    object->SetClassName(previewObjectOriginalClassName_);
    object->SetMaterialType(previewObjectOriginalMaterialType_);
    object->SetBlendMode(previewObjectOriginalBlendMode_);

    // 復元先に材質データがあれば、開始時に控えた照明も戻す。
    if (auto* material = object->GetMaterialData()) {
        object->SetSelectedLighting(previewObjectOriginalSelectedLighting_);
        object->SetEnableLighting(previewObjectOriginalEnableLighting_ != 0);
    }

    object->SetEmissive(previewObjectOriginalEmissive_);
    object->SetColor(previewObjectOriginalColor_);
}

void DebugEditor::DrawPreviewWire(ID3D12GraphicsCommandList* commandList, std::int32_t& instanceCount, std::int32_t maxDrawLimit) {
    // プレビュー形状の Aabb が無効ならモデルの境界を代用し、描画上限を守る。
    if (!previewObject_ || !commandList || instanceCount >= maxDrawLimit)
        return;

    engine::Aabb aabb = previewObject_->GetAabb();

    // 当たり判定から有効な境界を取れなければ、モデルのワールド境界を使う。
    if (!IsValidAabb(aabb)) {
        aabb = previewObject_->GetModelWorldAabb();
    }

    // 代替の境界も無効であればワイヤーを作れない。
    if (!IsValidAabb(aabb))
        return;

    // ワイヤーの単位立方体を境界の全幅まで拡大し、最小・最大の中点へ移動する。
    engine::Vector3 size = aabb.max - aabb.min;
    engine::Vector3 center = (aabb.max + aabb.min) * 0.5f;

    engine::Math math;
    engine::Matrix4x4 world =
        math.Multiply(
            math.MakeScaleMatrix(size),
            math.MakeTranslateMatrix(center));

    primitiveDrawer_.DrawWireCube(commandList, world, { 0.2f, 1.0f, 0.45f, 1.0f }, instanceCount);
    instanceCount++;
}

void DebugEditor::DrawPreviewMarker() {
#ifdef USE_IMGUI
    // Object 中心ではなく配置面の接点を示し、浮き上がり量を線で確認できるようにする。
    if (!previewObject_)
        return;

    engine::Vector3 markerWorld = hasPreviewPlacementContact_
        ? previewPlacementContactPosition_
        : previewObject_->GetWorldPosition();
    engine::Vector3 screen = WorldToScreen(markerWorld);
    // 接点がカメラの背後にある場合は、画面の印を描かない。
    if (screen.z < 0.0f)
        return;

    engine::Vector3 objectScreen = WorldToScreen(previewObject_->GetWorldPosition());
    bool canDrawObjectLine = objectScreen.z >= 0.0f;

    ImDrawList* drawList = ImGui::GetForegroundDrawList();
    ImVec2 center(screen.x, screen.y);
    ImU32 outerColor = IM_COL32(40, 255, 120, 210);
    ImU32 innerColor = IM_COL32(255, 255, 255, 220);
    constexpr float kRadius = 13.0f;

    // オブジェクトの原点も画面へ投影できる場合にだけ、接点との距離を線で示せる。
    if (canDrawObjectLine) {
        ImVec2 objectCenter(objectScreen.x, objectScreen.y);
        float dx = objectCenter.x - center.x;
        float dy = objectCenter.y - center.y;

        // 接点と原点が 6 ピクセル以内なら線を省き、接点の印がつぶれないようにする。
        if ((dx * dx + dy * dy) > 36.0f) {
            drawList->AddLine(center, objectCenter, IM_COL32(40, 255, 120, 120), 1.5f);
            drawList->AddCircle(objectCenter, 5.0f, IM_COL32(255, 255, 255, 150), 16, 1.5f);
        }
    }

    drawList->AddCircleFilled(center, kRadius, IM_COL32(40, 255, 120, 35), 32);
    drawList->AddCircle(center, kRadius, outerColor, 32, 2.5f);
    drawList->AddLine(ImVec2(center.x - kRadius - 5.0f, center.y), ImVec2(center.x - 4.0f, center.y), outerColor, 2.0f);
    drawList->AddLine(ImVec2(center.x + 4.0f, center.y), ImVec2(center.x + kRadius + 5.0f, center.y), outerColor, 2.0f);
    drawList->AddLine(ImVec2(center.x, center.y - kRadius - 5.0f), ImVec2(center.x, center.y - 4.0f), outerColor, 2.0f);
    drawList->AddLine(ImVec2(center.x, center.y + 4.0f), ImVec2(center.x, center.y + kRadius + 5.0f), outerColor, 2.0f);
    drawList->AddCircleFilled(center, 3.0f, innerColor);
    drawList->AddText(ImVec2(center.x + 16.0f, center.y - 8.0f), outerColor, "Place");
#endif
}

} // namespace engine

