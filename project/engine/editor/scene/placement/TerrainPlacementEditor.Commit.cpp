#include <cstdint>
#include "engine/editor/scene/placement/TerrainPlacementEditor.h"

#ifdef USE_IMGUI

#include "BaseScene.h"
#include "Object3D.h"
#include "Object3DCommon.h"
#include "PresetManager.h"
#include "SceneManager.h"
#include "engine/editor/core/DebugEditor.h"
#include "engine/editor/core/history/EditorTransactionManager.h"
#include "engine/editor/scene/placement/TerrainRoadMesh.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <span>
#include <utility>

namespace {
using engine::Object3D;
using engine::Vector3;
using nlohmann::json;

constexpr auto kPlacementKey = "terrainPlacement";
constexpr auto kMemberKey = "terrainPlacementMember";
constexpr std::int32_t kPlacementVersion = 1;
constexpr std::size_t kMaxStoredPoints = 256;

// 未知コンポーネントはシーンの保存とUndoを通る。現在の版だけをこの編集ツールで解釈する。
const json* FindPlacement(const Object3D& object, const char* kind = nullptr) {
    const auto& components = object.GetOpaqueComponents();
    const auto it = components.find(kPlacementKey);
    // 他の機能が持つコンポーネントや異なる版は編集しない。
    if (it == components.end() || !it->is_object() || !it->contains("version") ||
        (*it)["version"] != kPlacementVersion || !it->contains("kind") || !(*it)["kind"].is_string()) {
        return nullptr;
    }
    return !kind || (*it)["kind"] == kind ? &*it : nullptr;
}

void SetPlacementComponent(Object3D& object, const char* key, const json& value) {
    auto components = object.GetOpaqueComponents();
    components[key] = value;
    object.SetOpaqueComponents(components);
}

// 制御点と範囲点は地面に追従できるよう、選択地形のローカル座標に変換して保存する。
json MakePlacementSettings(const char* kind, const Object3D& ground, std::span<const Vector3> points) {
    const auto inverse = engine::Math::Inverse(ground.GetWorldMatrix());
    auto encoded = json::array();
    for (const auto& point : points) {
        const auto local = engine::Math::Transform(point, inverse);
        encoded.push_back({local.x, local.y, local.z});
    }
    return {
        {"version", kPlacementVersion}, {"kind", kind}, {"groundGuid", ground.GetPersistentGuid()},
        {"coordinateSpace", "ground"}, {"points", std::move(encoded)}
    };
}

// JSONをGame Viewで編集するワールド座標に戻す。検証に失敗した場合は途中の点列を返さない。
std::vector<Vector3> ReadPoints(const json& settings, const Object3D& ground) {
    const auto list = settings.find("points");
    // 未定義の座標系や大きすぎる配列を、曲線補間や散布の入力にしない。
    if (!settings.contains("coordinateSpace") || settings["coordinateSpace"] != "ground" ||
        list == settings.end() || !list->is_array() || list->size() > kMaxStoredPoints) {
        return {};
    }

    const auto world = ground.GetWorldMatrix();
    std::vector<Vector3> points;
    points.reserve(list->size());
    for (const auto& point : *list) {
        // 一点でも型が違う場合は、曲線の一部として解釈しない。
        if (!point.is_array() || point.size() != 3 || !point[0].is_number() ||
            !point[1].is_number() || !point[2].is_number()) {
            return {};
        }
        const Vector3 local{ point[0].get<float>(), point[1].get<float>(), point[2].get<float>() };
        const auto position = engine::Math::Transform(local, world);
        // 保存値又は変換が非有限なら配置入力として再利用できない。
        if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z)) {
            return {};
        }
        points.push_back(position);
    }
    return points;
}

float ReadFloat(const json& settings, const char* key, float fallback, float lower, float upper) {
    const auto it = settings.find(key);
    const float value = it != settings.end() && it->is_number() ? it->get<float>() : fallback;
    return std::clamp(std::isfinite(value) ? value : fallback, lower, upper);
}

std::string ReadString(const json& settings, const char* key) {
    const auto it = settings.find(key);
    return it != settings.end() && it->is_string() ? it->get<std::string>() : std::string{};
}

std::int32_t ReadInteger(const json& settings, const char* key, std::int32_t fallback, std::int32_t lower, std::int32_t upper) {
    const auto it = settings.find(key);
    const double value = it != settings.end() && it->is_number_integer() ? it->get<double>() : fallback;
    return static_cast<std::int32_t>(std::clamp(value, static_cast<double>(lower), static_cast<double>(upper)));
}

bool IsGeneratedMember(const Object3D& object, const std::string& owner) {
    const auto& components = object.GetOpaqueComponents();
    const auto it = components.find(kMemberKey);
    return it != components.end() && *it == owner;
}

// プリセット全体の根を基準にしたXZの保守的な半径と、モデル底の高さをワールド単位で計算する。
struct PresetBounds {
    float radius = 0.0f;
    float bottom = 0.0f;
};

std::optional<PresetBounds> MeasurePreset(const std::vector<std::unique_ptr<Object3D>>& objects) {
    // 根がなければ子を配置する基準を決められない。
    if (objects.empty() || !objects.front()) {
        return std::nullopt;
    }

    const auto origin = objects.front()->GetWorldPosition();
    PresetBounds bounds;
    bool hasModel = false;
    for (const auto& object : objects) {
        // コンテナの既定箱を葉や花の実寸に含めない。
        if (!object || !object->GetModel() || !object->GetIsRenderVisible()) {
            continue;
        }
        const auto box = object->GetModelWorldAabb();
        const float x = (std::max)(std::abs(box.min.x - origin.x), std::abs(box.max.x - origin.x));
        const float z = (std::max)(std::abs(box.min.z - origin.z), std::abs(box.max.z - origin.z));
        const float radius = std::hypot(x, z);
        // 不正な寸法で道の除外帯をすり抜けないよう、プリセット全体を使用不可にする。
        if (!std::isfinite(radius) || !std::isfinite(box.min.y)) {
            return std::nullopt;
        }
        bounds.radius = (std::max)(bounds.radius, radius);
        const float bottom = box.min.y - origin.y;
        bounds.bottom = hasModel ? (std::min)(bounds.bottom, bottom) : bottom;
        hasModel = true;
    }
    // 道と床の余白を計算するには、実際に描画するモデルが一つ以上必要。
    return hasModel ? std::optional<PresetBounds>(bounds) : std::nullopt;
}

// 道を支える地面、除外幅と、サンプル済みの中心線の対応を保持する。
struct RoadClearance {
    std::vector<Vector3> points;
    float outerWidth = 0.0f;
};

// 既存の親空間を保持せず、ワールド位置で姿勢を更新してから同じ位置のまま下地に結び付ける。
void ParentAtWorldPosition(Object3D& object, Object3D& parent, const engine::Transform& worldTransform) {
    object.SetParent(nullptr);
    object.SetLocalTransform(worldTransform);
    object.UpdateLocalMatrix();
    object.UpdateWorldMatrix();
    object.SetParent(&parent, true);
    object.UpdateLocalMatrix();
    object.UpdateWorldMatrix();
}

// 複数の生成物の追加・削除を既存の履歴で一回の操作として閉じる。
class PlacementUndoGroup {
public:
    explicit PlacementUndoGroup(const char* label) {
        engine::EditorTransactionManager::GetInstance()->BeginGroup(label);
    }
    ~PlacementUndoGroup() { engine::EditorTransactionManager::GetInstance()->EndGroup(); }
    PlacementUndoGroup(const PlacementUndoGroup&) = delete;
    PlacementUndoGroup& operator=(const PlacementUndoGroup&) = delete;
};

} // namespace

namespace engine {

bool TerrainPlacementEditor::PreviewScatter(DebugEditor& editor) {
    // 毎回候補を作り直し、古い点列を確定ボタンに渡さない。
    previewReady_ = false;
    candidates_.clear();
    auto* ground = ResolveGround(editor);
    auto* common = scene_ ? scene_->GetObject3DCommon() : nullptr;
    // 地面、範囲とプリセットが揃うまでは接地判定を始めない。
    if (!ground || !common || areaPoints_.size() < 3 || primaryPreset_.empty()) {
        status_ = "地面と3点以上の範囲、配置するプリセットを指定してください。";
        return false;
    }

    // 根元だけが道から離れていても葉先がはみ出すため、実モデルの最大半径を使う。
    auto* presets = PresetManager::GetInstance();
    const auto primary = MeasurePreset(presets->CreateObjectsFromPreset(primaryPreset_, common));
    const auto secondary = secondaryPreset_.empty()
        ? primary : MeasurePreset(presets->CreateObjectsFromPreset(secondaryPreset_, common));
    // 存在しない、又は実寸を取得できないプリセットを無視して別の割合で配置しない。
    if (!primary || !secondary) {
        status_ = "読み込める3Dモデルを持つプリセットを選んでください。";
        return false;
    }
    primaryRadius_ = primary->radius;
    secondaryRadius_ = secondary->radius;

    // 編集中の道は描画に使う曲線と同じ点列で避け、同じ下地に確定済みの他の道も調べる。
    const auto road = terrainPlacementGeometry::SampleRoad(roadPoints_);
    std::vector<RoadClearance> existingRoads;
    for (const auto& object : scene_->GetObjects()) {
        // 現在の編集中の道には、新しい曲線と幅を優先する。
        if (!object || (!road.empty() && object->GetPersistentGuid() == roadGuid_)) {
            continue;
        }
        const auto* settings = FindPlacement(*object, "road");
        // ほかの足場に載る道は、真上に重なっていても除外帯に含めない。
        if (!settings || ReadString(*settings, "groundGuid") != groundGuid_) {
            continue;
        }
        const auto knots = ReadPoints(*settings, *ground);
        auto samples = terrainPlacementGeometry::SampleRoad(knots);
        // 保存データに有効な区間がなければ、その道の除外帯は作れない。
        if (!samples.empty()) {
            const float outer = ReadFloat(*settings, "width", 5.0f, 0.1f, 64.0f) * 0.5f +
                ReadFloat(*settings, "feather", 1.5f, 0.0f, 16.0f);
            existingRoads.push_back({std::move(samples), outer});
        }
    }

    // 周囲も同じ選択地形に接地する候補だけを残し、崖際に飾りが浮かないようにする。
    const float safeRadius = (std::max)(primaryRadius_, secondaryRadius_);
    const auto project = [&](const Vector3& candidate) -> std::optional<Vector3> {
        for (const auto& saved : existingRoads) {
            // 生成する種類を選ぶ前の判定では、大きい側のモデルが収まる距離を取る。
            if (terrainPlacementGeometry::DistanceToRoadXZ(candidate, saved.points) < saved.outerWidth + safeRadius) {
                return std::nullopt;
            }
        }
        const auto hit = Project(editor, *ground, candidate);
        // 選択した床の有効な上面へ当たらない点は、別の床へ置き換えず候補から外す。
        if (!hit) {
            return std::nullopt;
        }
        constexpr Vector3 axes[]{{1,0,0},{-1,0,0},{0,0,1},{0,0,-1},
            {0.7071f,0,0.7071f},{-0.7071f,0,0.7071f},{0.7071f,0,-0.7071f},{-0.7071f,0,-0.7071f}};
        for (const auto& axis : axes) {
            const auto edge = Project(editor, *ground, candidate + axis * safeRadius);
            // 床の端又は別の高さの段差にかかる候補を、面内の点だけに絞る。
            if (!edge || std::abs(edge->point.y - hit->point.y) > safeRadius + 0.2f) {
                return std::nullopt;
            }
        }
        return hit->point;
    };
    candidates_ = terrainPlacementGeometry::SampleScatter(areaPoints_, road, roadWidth_ * 0.5f + feather_,
        static_cast<unsigned>(seed_), targetCount_, spacing_, primaryRadius_, secondaryRadius_,
        secondaryPreset_.empty() ? 0.0f : secondaryRate_, project);

    previewReady_ = !candidates_.empty();
    status_ = previewReady_ ? std::to_string(candidates_.size()) + " 件を配置できます。" :
        "配置できる場所がありません。範囲・道との距離・配置間隔を確認してください。";
    return previewReady_;
}

bool TerrainPlacementEditor::ApplyRoad(DebugEditor& editor) {
    auto* ground = ResolveGround(editor);
    auto* common = scene_ ? scene_->GetObject3DCommon() : nullptr;
    const auto samples = terrainPlacementGeometry::SampleRoad(roadPoints_);
    // 既存の道を更新するときも、地面と有効な点列が揃うまではモデルを書き換えない。
    if (!ground || !common || samples.size() < 2) {
        status_ = "地面を選び、重ならない道の点を2つ以上指定してください。";
        return false;
    }

    auto* existing = roadGuid_.empty() ? nullptr : editor.FindObjectByPersistentGuid(roadGuid_);
    const auto* previousSettings = existing ? FindPlacement(*existing, "road") : nullptr;
    // Undoや削除で元の実体がなくなった場合に、同じ編集として別の道を作らない。
    if (!roadGuid_.empty() && (!previousSettings || ReadString(*previousSettings, "groundGuid") != groundGuid_)) {
        status_ = "編集中の道が見つかりません。配置エディターで選択し直してください。";
        return false;
    }

    // 古いOBJはUndoで使うため、毎回別のファイル名で安全に焼き出す。
    std::string error;
    const auto project = [&](const Vector3& point) { return Project(editor, *ground, point); };
    const auto baked = terrainRoadMesh::Bake(samples, roadWidth_ * 0.5f, feather_, project,
        Object3D::GeneratePersistentGuid(), error);
    // 書き出せなかった道はシーンに登録しない。
    if (!baked) {
        status_ = error.empty() ? "道を生成できませんでした。" : error;
        return false;
    }

    // シーンを変更する前に焼いたモデルの実体を読み込み、差し替えの可否を確認する。
    auto scratch = std::make_unique<Object3D>();
    scratch->Initialize(common);
    scratch->SetModel(baked->modelName);
    if (!scratch->GetModel()) {
        status_ = "書き出した道モデルを読み込めませんでした。";
        return false;
    }

    auto settings = MakePlacementSettings("road", *ground, roadPoints_);
    settings["width"] = roadWidth_;
    settings["feather"] = feather_;
    auto* road = existing ? existing : scratch.get();
    const auto previous = existing ? editor.CaptureObjectState(existing) : json::object();
    // 道は床の上に乗る描画部品として登録し、本体の衝突と影には参加させない。
    if (existing) {
        road->SetModel(baked->modelName);
    } else {
        road->SetName(editor.MakeUniquePresetObjectName(scene_, "道", {}));
        road->SetClassName("MeshPart");
        road->SetSaveCategory("Object");
        road->SetStatic(true);
    }
    road->SetMaterialType(engine::MaterialType::kDecal);
    road->SetBlendMode(BlendMode::kNormal);
    road->SetColor({1.0f, 1.0f, 1.0f, 1.0f});
    road->SetEnableLighting(false);
    road->SetTexture(baked->texturePath);
    road->SetColliderType(engine::ColliderType::kNone);
    road->SetCollisionAttribute(0);
    road->SetCollisionMask(0);
    road->SetCastShadow(false);
    Transform transform;
    transform.translate = baked->origin;
    ParentAtWorldPosition(*road, *ground, transform);
    SetPlacementComponent(*road, kPlacementKey, settings);
    roadGuid_ = road->EnsurePersistentGuid();

    // 既存モデルならGUIDを維持した属性差し替え、新規なら作成として履歴へ登録する。
    if (existing) {
        editor.RegisterObjectEdited(road, previous, "道の確定");
    } else {
        editor.AddEditorObject(std::move(scratch), "道の作成", false);
    }
    input_ = Input::kNone;
    dragIndex_ = -1;
    previewReady_ = false;
    candidates_.clear();
    status_ = "道を確定しました。シーン保存で設定と道を保存できます。";
    return true;
}

bool TerrainPlacementEditor::ApplyScatter(DebugEditor& editor) {
    auto* ground = ResolveGround(editor);
    auto* common = scene_ ? scene_->GetObject3DCommon() : nullptr;
    // 確定した地点と見本を一致させるため、プレビューを経ていない状態で追加しない。
    if (!previewReady_ || !ground || !common || candidates_.empty()) {
        status_ = "配置プレビューを更新してから確定してください。";
        return false;
    }

    // 前回のプレビュー後に地形やプリセットが更新されていないか、現在の資源で候補を照合する。
    const auto previousCandidates = candidates_;
    if (!PreviewScatter(editor)) {
        return false;
    }
    const auto samePoint = [](const auto& a, const auto& b) {
        return a.secondary == b.secondary && a.yaw == b.yaw &&
            a.position.x == b.position.x && a.position.y == b.position.y && a.position.z == b.position.z;
    };
    // 変更を反映した候補を一度表示し、以前のプレビューと違う位置をその場で確定しない。
    if (!std::ranges::equal(previousCandidates, candidates_, samePoint)) {
        status_ = "地面またはプリセットの変更を反映したプレビューに更新しました。";
        return false;
    }

    auto* group = scatterGuid_.empty() ? nullptr : editor.FindObjectByPersistentGuid(scatterGuid_);
    const auto* previousSettings = group ? FindPlacement(*group, "scatter") : nullptr;
    // 元の配置ルートが消えたり別の地面へ移されていれば、編集の意味が変わるので追加しない。
    if (!scatterGuid_.empty() && (!previousSettings || ReadString(*previousSettings, "groundGuid") != groundGuid_)) {
        status_ = "編集中の配置が見つかりません。配置エディターで選択し直してください。";
        return false;
    }

    // 更新時は生成済みの枝だけを探す。手で追加した子を巻き込む場合は元の配置を保持する。
    std::vector<Object3D*> oldRoots;
    std::vector<std::string> oldIds;
    if (group) {
        for (const auto& object : scene_->GetObjects()) {
            // 挿入した別のオブジェクトや、シーン直下の物には触れない。
            if (!object || object.get() == group) {
                continue;
            }
            auto* branch = object.get();
            for (; branch->GetParent() && branch->GetParent() != group; branch = branch->GetParent()) {}
            // ルートの直下にない枝と、利用者が直接追加した子の枝は再配置の対象にしない。
            if (branch->GetParent() != group || !IsGeneratedMember(*branch, scatterGuid_)) {
                continue;
            }
            if (!IsGeneratedMember(*object, scatterGuid_)) {
                status_ = "既存の生成物に手動追加の子があります。先に別の親へ移してください。";
                return false;
            }
            if (branch == object.get()) {
                oldRoots.push_back(branch);
                oldIds.push_back(branch->GetPersistentGuid());
            }
        }
    }

    // 新規作成時のルートはモデルや判定を持たせず、階層と編集設定のまとまりとして使う。
    std::unique_ptr<Object3D> newGroup;
    if (!group) {
        newGroup = std::make_unique<Object3D>();
        newGroup->Initialize(common);
        newGroup->SetClassName("Model");
        newGroup->SetSaveCategory("Object");
        newGroup->SetName(editor.MakeUniquePresetObjectName(scene_, "範囲配置", {}));
        Transform transform;
        transform.translate = areaPoints_.front();
        ParentAtWorldPosition(*newGroup, *ground, transform);
        group = newGroup.get();
    }
    const std::string owner = group->EnsurePersistentGuid();

    // 全インスタンスを一時配列に生成し、一件でも作成できなければ元の配置を残す。
    std::vector<std::unique_ptr<Object3D>> generated;
    std::vector<std::string> reservedNames;
    auto* presets = PresetManager::GetInstance();
    for (const auto& candidate : candidates_) {
        const auto& preset = candidate.secondary ? secondaryPreset_ : primaryPreset_;
        auto objects = presets->CreateObjectsFromPreset(preset, common);
        const auto bounds = MeasurePreset(objects);
        // 確定対象の実体を生成し直せない場合は、途中までの階層をシーンへ入れない。
        if (!bounds) {
            status_ = "配置用のプリセットを生成できませんでした。";
            return false;
        }

        // 根の回転にY軸回転を加え、子の相対姿勢をプリセットのまま保つ。
        auto& root = *objects.front();
        Transform transform = *root.GetTransform();
        const auto rotation = transform.isQuaternionMaster ? transform.quaternion :
            engine::Math::EulerToQuaternion(transform.rotate);
        transform.quaternion = engine::Math::EulerToQuaternion({0, candidate.yaw, 0}) * rotation;
        transform.isQuaternionMaster = true;
        transform.translate = candidate.position;
        transform.translate.y -= bounds->bottom;
        ParentAtWorldPosition(root, *group, transform);

        // 全ノードを生成物として印付けし、その後の再確定で手配置の子を見分ける。
        for (auto& object : objects) {
            object->SetName(editor.MakeUniquePresetObjectName(scene_, object->GetName(), reservedNames));
            reservedNames.push_back(object->GetName());
            object->UpdateLocalMatrix();
            object->UpdateWorldMatrix();
            SetPlacementComponent(*object, kMemberKey, owner);
            generated.push_back(std::move(object));
        }
    }

    auto settings = MakePlacementSettings("scatter", *ground, areaPoints_);
    settings.update(json{
        {"roadGuid", roadGuid_}, {"primary", primaryPreset_}, {"secondary", secondaryPreset_},
        {"seed", seed_}, {"count", targetCount_}, {"spacing", spacing_}, {"rate", secondaryRate_}
    });

    // 既存枝の削除、ルート設定の更新、新しい生成物の追加をUndo一回にまとめる。
    const PlacementUndoGroup history("範囲配置の確定");
    if (!oldRoots.empty()) {
        editor.SetSelectedObject(oldRoots.front());
        editor.selectedObjects_ = oldRoots;
        editor.DeleteSelected();
        // 既存の削除機能が元の型を復元できずに中止した場合は、新しい枝も登録しない。
        if (std::ranges::any_of(oldIds, [&](const std::string& guid) { return editor.FindObjectByPersistentGuid(guid) != nullptr; })) {
            status_ = "既存の生成物を安全に置き換えられませんでした。";
            return false;
        }
    }

    const auto before = newGroup ? json::object() : editor.CaptureObjectState(group);
    SetPlacementComponent(*group, kPlacementKey, settings);
    // 新規のルートを子より先に追加することで、Redoでも同じ親子関係を生成する。
    if (newGroup) {
        editor.AddEditorObject(std::move(newGroup), "配置グループの作成", false);
    } else {
        editor.RegisterObjectEdited(group, before, "配置設定の更新");
    }
    editor.AddEditorObjects(std::move(generated), "プリセットの配置", false);
    editor.SetSelectedObject(group);

    scatterGuid_ = owner;
    input_ = Input::kNone;
    dragIndex_ = -1;
    previewReady_ = false;
    status_ = std::to_string(candidates_.size()) + " 件を確定しました。";
    candidates_.clear();
    return true;
}

bool TerrainPlacementEditor::LoadSelected(DebugEditor& editor) {
    auto* object = editor.GetSelectedObject();
    const auto* settings = object ? FindPlacement(*object) : nullptr;
    // 生成物の子からも親の設定へ戻れるよう、記録された所属GUIDで配置ルートを解決する。
    if (object && !settings) {
        object = editor.FindObjectByPersistentGuid(ReadString(object->GetOpaqueComponents(), kMemberKey));
        settings = object ? FindPlacement(*object, "scatter") : nullptr;
    }
    if (!settings) {
        status_ = "確定した道または配置グループを選んでください。";
        return false;
    }

    auto* ground = editor.FindObjectByPersistentGuid(ReadString(*settings, "groundGuid"));
    // 別の地面へ読み替えると配置がずれるため、保存時の地面を解決できる場合だけ編集する。
    if (!ground || !ground->GetModel()) {
        status_ = "保存時の地面を読み込めませんでした。";
        return false;
    }
    const auto kind = ReadString(*settings, "kind");
    auto points = ReadPoints(*settings, *ground);
    // 記録の版が同じでも、作成に必要な数の点を持たない記録は読み込まない。
    if ((kind != "road" && kind != "scatter") || points.size() < (kind == "road" ? 2u : 3u)) {
        status_ = "保存された道または範囲の点が不足しています。";
        return false;
    }

    // 地面を選択してから座標と設定を戻す。再確定は各ルートのGUIDで追跡する。
    SetGround(editor, *ground);
    if (kind == "road") {
        roadGuid_ = object->GetPersistentGuid();
        roadPoints_ = std::move(points);
        roadWidth_ = ReadFloat(*settings, "width", 5.0f, 0.1f, 64.0f);
        feather_ = ReadFloat(*settings, "feather", 1.5f, 0.0f, 16.0f);
    } else {
        areaPoints_ = std::move(points);
        scatterGuid_ = object->GetPersistentGuid();
        primaryPreset_ = ReadString(*settings, "primary");
        secondaryPreset_ = ReadString(*settings, "secondary");
        seed_ = ReadInteger(*settings, "seed", 413, 0, (std::numeric_limits<std::int32_t>::max)());
        targetCount_ = ReadInteger(*settings, "count", 45, 1, 200);
        spacing_ = ReadFloat(*settings, "spacing", 1.25f, 0.05f, 32.0f);
        secondaryRate_ = ReadFloat(*settings, "rate", 0.25f, 0.0f, 1.0f);

        roadPoints_.clear();
        roadGuid_.clear();
        const auto roadGuid = ReadString(*settings, "roadGuid");
        const auto* road = editor.FindObjectByPersistentGuid(roadGuid);
        const auto* savedRoad = road ? FindPlacement(*road, "road") : nullptr;
        // 関連する道が現在も同じ地面にあるときだけ、配置の除外帯として再表示する。
        if (savedRoad && ReadString(*savedRoad, "groundGuid") == groundGuid_) {
            roadPoints_ = ReadPoints(*savedRoad, *ground);
            roadGuid_ = roadGuid;
            roadWidth_ = ReadFloat(*savedRoad, "width", 5.0f, 0.1f, 64.0f);
            feather_ = ReadFloat(*savedRoad, "feather", 1.5f, 0.0f, 16.0f);
        }
    }
    input_ = Input::kNone;
    dragIndex_ = -1;
    previewReady_ = false;
    candidates_.clear();
    status_ = "保存した設定を読み込みました。";
    return true;
}

} // namespace engine

#endif

