#include <cstdint>
#include "engine/editor/scene/placement/TerrainPlacementEditor.h"

#ifdef USE_IMGUI

#include "DebugEditor.h"
#include "Model.h"
#include "Object3D.h"
#include "PresetManager.h"
#include "SceneManager.h"
#include "game/ui/SettingsMenuOverlay.h"
#include "imgui.h"

#include <algorithm>
#include <cmath>

namespace {

// 地面に使うのは、編集できる静的モデルの実際の面だけです。
bool IsGround(const engine::Object3D& object) {
    const auto* model = object.GetModel();
    return object.IsStatic() && object.GetIsRenderVisible() && !object.IsEditorInternal() &&
        object.GetMaterialType() != engine::MaterialType::kDecal && model &&
        !model->GetModelData().hasSkinning && !model->GetModelData().usesNodeAnimationProxy;
}

bool SelectPreset(const char* label, std::string& value, bool optional) {
    // 確定時には名前から現時点のプリセットを再取得し、消失した素材を使わない。
    if (!ImGui::BeginCombo(label, value.empty() ? "選択なし" : value.c_str()))
        return false;
    bool changed = false;
    // 2種類目を使わない場合だけ、未選択へ戻せる項目を出す。
    if (optional && ImGui::Selectable("選択なし", value.empty()) && !value.empty()) {
        value.clear();
        changed = true;
    }
    for (const auto& [name, preset] : engine::PresetManager::GetInstance()->GetPresets()) {
        // 道端で複数種類を混ぜても、同じ配置設定から読めるよう名前を保持する。
        if (ImGui::Selectable(name.c_str(), name == value) && name != value) {
            value = name;
            changed = true;
        }
    }
    ImGui::EndCombo();
    return changed;
}

} // namespace

namespace engine {

void TerrainPlacementEditor::Open(DebugEditor& editor) {
    // ステージ外やプレイ中に編集セッションを始めない。
    if (!editor.sceneManager_ || !editor.sceneManager_->GetCurrentScene() ||
        editor.sceneManager_->IsPlaying() || editor.prefabEditMode_)
        return;

    engine::BaseScene* scene = editor.sceneManager_->GetCurrentScene();
    // 同じウィンドウを開き直した場合、現在の下書きを使う。
    if (scene_ != scene || sceneFilename_ != editor.currentSceneFilename_) {
        *this = {};
        scene_ = scene;
        sceneFilename_ = editor.currentSceneFilename_;
    }
    open_ = true;

    // 道や配置グループの設定を、通常の地面選択より先に認識する。
    if (groundGuid_.empty() && !LoadSelected(editor)) {
        auto* selected = editor.GetSelectedObject();
        // 選択に地面があれば最初の対象として使い、ほかはウィンドウ内で指定する。
        if (selected && IsGround(*selected))
            SetGround(editor, *selected);
    }
}

void TerrainPlacementEditor::SetGround(DebugEditor&, engine::Object3D& ground) {
    ground.EnsurePersistentGuid();
    // 同じ床を指定し直した場合は描きかけの点を保持する。
    if (groundGuid_ == ground.GetPersistentGuid())
        return;
    groundGuid_ = ground.GetPersistentGuid();
    roadGuid_.clear();
    scatterGuid_.clear();
    roadPoints_.clear();
    areaPoints_.clear();
    candidates_.clear();
    previewReady_ = false;
    dragIndex_ = -1;
    input_ = Input::kNone;
    status_.clear();
}

engine::Object3D* TerrainPlacementEditor::ResolveGround(DebugEditor& editor) const {
    // ポインタを長期保持せず、Undoや再ロード後もGUIDで現在の実体だけを拾う。
    auto* object = groundGuid_.empty() ? nullptr : editor.FindObjectByPersistentGuid(groundGuid_);
    return object && IsGround(*object) ? object : nullptr;
}

std::optional<engine::RayResult> TerrainPlacementEditor::Project(
    DebugEditor& editor, const engine::Object3D& ground, const engine::Vector3& position) const {
    const auto bounds = ground.GetModelWorldAabb();
    // 厚み0の床も上から調べられるため、高さは有限で順序が正しいことだけを見る。
    // XZの範囲外では、海面や隣の足場を拾わず未接地を返す。
    if (!std::isfinite(bounds.min.y) || !std::isfinite(bounds.max.y) || bounds.min.y > bounds.max.y ||
        position.x < bounds.min.x || position.x > bounds.max.x ||
        position.z < bounds.min.z || position.z > bounds.max.z)
        return std::nullopt;

    const engine::Ray ray{{position.x, bounds.max.y + 0.5f, position.z},
        {0.0f, bounds.min.y - bounds.max.y - 1.0f, 0.0f}};
    engine::RayResult result{};
    // 崖の面は歩く上面と区別し、急な法線が返った場合は配置しない。
    if (!editor.RaycastSceneSurface(ray, result, nullptr, nullptr, false, nullptr, &ground) ||
        result.normal.y < 0.45f)
        return std::nullopt;
    return result;
}

void TerrainPlacementEditor::UpdatePoints(DebugEditor& editor, const engine::Object3D& ground) {
    // 設定パネルやギズモへの入力は、地面の点編集へ流さない。
    if (!editor.isGameViewHovered_ || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        dragIndex_ = -1;
        return;
    }

    auto& points = input_ == Input::kRoad ? roadPoints_ : areaPoints_;
    const bool pressed = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    if (pressed) {
        const float mx = editor.gameViewOffset_.x + editor.gameViewMousePos_.x;
        const float my = editor.gameViewOffset_.y + editor.gameViewMousePos_.y;
        float nearest = 13.0f * 13.0f;
        // 既存点の近くでは追加せず、その点を掴んで移動する。
        for (size_t i = 0; i < points.size(); ++i) {
            const auto screen = editor.WorldToScreen(points[i]);
            const float dx = mx - screen.x, dy = my - screen.y;
            const float distance = dx * dx + dy * dy;
            if (screen.z >= 0.0f && distance < nearest) {
                nearest = distance;
                dragIndex_ = static_cast<std::int32_t>(i);
            }
        }
    }
    // 地面上で開始していないドラッグで、新しい点を追加しない。
    if (!pressed && dragIndex_ < 0)
        return;

    engine::RayResult result{};
    const engine::Ray ray = editor.ScreenPointToRay(editor.gameViewMousePos_);
    // カメラレイの奥にある別の地形や、側面を点の移動先として使わない。
    if (!editor.RaycastSceneSurface(ray, result, nullptr, nullptr, false, nullptr, &ground) ||
        result.normal.y < 0.45f)
        return;

    // 入力点を制限して長い道を再計算する際の編集負荷を抑える。
    if (dragIndex_ < 0) {
        if (points.size() >= 64) {
            status_ = "制御点の上限は64点です。";
            return;
        }
        dragIndex_ = static_cast<std::int32_t>(points.size());
        points.push_back(result.point);
    } else {
        // クリックしただけなら保存済みの位置を丸め直さない。
        if (pressed)
            return;
        points[static_cast<size_t>(dragIndex_)] = result.point;
    }
    previewReady_ = false;
    candidates_.clear();
}

void TerrainPlacementEditor::DrawOverlay(DebugEditor& editor) const {
    // Game Viewが閉じている間は、以前の矩形に編集ガイドを描かない。
    if (editor.gameViewSize_.x <= 0.0f || editor.gameViewSize_.y <= 0.0f)
        return;

    auto* draw = ImGui::GetForegroundDrawList();
    const ImVec2 origin(editor.gameViewOffset_.x, editor.gameViewOffset_.y);
    const ImVec2 end(origin.x + editor.gameViewSize_.x, origin.y + editor.gameViewSize_.y);
    draw->PushClipRect(origin, end, true);
    const auto marker = [&](const engine::Vector3& point, ImU32 color, float radius) {
        const auto p = editor.WorldToScreen(point);
        // 画面の後ろにある点はガイドへ出さない。
        if (p.z >= 0.0f) draw->AddCircleFilled({p.x, p.y}, radius, color);
    };
    const auto line = [&](const engine::Vector3& a, const engine::Vector3& b, ImU32 color, float thickness) {
        const auto p = editor.WorldToScreen(a), q = editor.WorldToScreen(b);
        // 両端を投影できた線分だけを表示する。
        if (p.z >= 0.0f && q.z >= 0.0f) draw->AddLine({p.x, p.y}, {q.x, q.y}, color, thickness);
    };
    constexpr ImU32 kRoadColor = IM_COL32(104, 202, 255, 235);
    constexpr ImU32 kAreaColor = IM_COL32(255, 190, 94, 235);

    // 確定時と同じ中心線から、左右のぼかしの端を描く。
    const auto road = terrainPlacementGeometry::SampleRoad(roadPoints_);
    const float outer = roadWidth_ * 0.5f + feather_;
    for (size_t i = 1; i < road.size(); ++i) {
        const auto& a = road[i - 1];
        const auto& b = road[i];
        line(a, b, kRoadColor, 2.0f);
        const float dx = b.x - a.x, dz = b.z - a.z;
        const float length = std::hypot(dx, dz);
        // 幅の向きが定まらない点では、中心線だけ描く。
        if (length > 0.001f) {
            const engine::Vector3 offset{-dz / length * outer, 0.0f, dx / length * outer};
            line(a + offset, b + offset, IM_COL32(104, 202, 255, 138), 1.0f);
            line(a - offset, b - offset, IM_COL32(104, 202, 255, 138), 1.0f);
        }
    }
    for (const auto& point : roadPoints_)
        marker(point, kRoadColor, 5.0f);
    for (size_t i = 0; i < areaPoints_.size(); ++i) {
        marker(areaPoints_[i], kAreaColor, 5.0f);
        if (i > 0) line(areaPoints_[i - 1], areaPoints_[i], kAreaColor, 2.0f);
    }
    // 外周が閉じるのに必要な点数を満たしてから最後の辺を表示する。
    if (areaPoints_.size() > 2)
        line(areaPoints_.back(), areaPoints_.front(), kAreaColor, 2.0f);
    for (const auto& candidate : candidates_)
        marker(candidate.position, candidate.secondary ? IM_COL32(255, 147, 180, 238)
            : IM_COL32(167, 237, 97, 238), 3.5f);
    draw->PopClipRect();
}

bool TerrainPlacementEditor::Update(DebugEditor& editor) {
    // シーン切替、Prefab作業、試験プレイ中は点を操作しない。
    if (!open_ || !editor.sceneManager_)
        return false;
    if (scene_ != editor.sceneManager_->GetCurrentScene() || sceneFilename_ != editor.currentSceneFilename_) {
        *this = {};
        return false;
    }
    if (editor.sceneManager_->IsPlaying() || editor.sceneManager_->IsTransitioning() ||
        editor.prefabEditMode_ || SettingsMenuOverlay::IsAnyActive())
        return false;

    bool invalidatePreview = false;
    ImGui::SetNextWindowSize(ImVec2(385, 470), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("配置エディター", &open_)) {
        auto* selected = editor.GetSelectedObject();
        ImGui::BeginDisabled(!selected || !IsGround(*selected));
        if (ImGui::Button("選択物を地面に設定") && selected)
            SetGround(editor, *selected);
        ImGui::EndDisabled();
        if (ImGui::Button("選択物の設定を開く") && !LoadSelected(editor))
            status_ = "道か配置グループを選んでください。";

        const auto* ground = ResolveGround(editor);
        ImGui::TextWrapped("地面  %s", ground ? ground->GetName().c_str() : "未選択");
        ImGui::BeginDisabled(!ground);
        if (ImGui::CollapsingHeader("道", ImGuiTreeNodeFlags_DefaultOpen)) {
            // 新規作成へ切り替えても、シーンに確定済みの道は残す。
            if (ImGui::Button("新しい道")) {
                roadGuid_.clear();
                roadPoints_.clear();
                input_ = Input::kRoad;
                dragIndex_ = -1;
                invalidatePreview = true;
            }
            ImGui::SameLine();
            if (ImGui::Button(input_ == Input::kRoad ? "道の編集を終了" : "道の点を編集")) {
                input_ = input_ == Input::kRoad ? Input::kNone : Input::kRoad;
                dragIndex_ = -1;
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(roadPoints_.empty());
            if (ImGui::Button("最後の点を削除##road")) {
                roadPoints_.pop_back();
                invalidatePreview = true;
            }
            ImGui::EndDisabled();
            invalidatePreview |= ImGui::DragFloat("道幅", &roadWidth_, 0.1f, 0.5f, 32.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            invalidatePreview |= ImGui::DragFloat("端のぼかし", &feather_, 0.05f, 0.0f, 8.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            ImGui::BeginDisabled(roadPoints_.size() < 2);
            if (ImGui::Button("道を確定") && ApplyRoad(editor))
                input_ = Input::kNone;
            ImGui::EndDisabled();
        }

        if (ImGui::CollapsingHeader("範囲配置", ImGuiTreeNodeFlags_DefaultOpen)) {
            // 複数の配置領域を同じ地面に作成できるよう、編集中のグループだけを切り替える。
            if (ImGui::Button("新しい範囲")) {
                scatterGuid_.clear();
                areaPoints_.clear();
                input_ = Input::kArea;
                dragIndex_ = -1;
                invalidatePreview = true;
            }
            ImGui::SameLine();
            if (ImGui::Button(input_ == Input::kArea ? "範囲の編集を終了" : "範囲の角を編集")) {
                input_ = input_ == Input::kArea ? Input::kNone : Input::kArea;
                dragIndex_ = -1;
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(areaPoints_.empty());
            if (ImGui::Button("最後の点を削除##area")) {
                areaPoints_.pop_back();
                invalidatePreview = true;
            }
            ImGui::EndDisabled();
            invalidatePreview |= SelectPreset("プリセット", primaryPreset_, false);
            invalidatePreview |= SelectPreset("混ぜるプリセット", secondaryPreset_, true);
            if (!secondaryPreset_.empty())
                invalidatePreview |= ImGui::SliderFloat("2種類目の比率", &secondaryRate_, 0.0f, 1.0f, "%.2f");
            invalidatePreview |= ImGui::SliderInt("配置数の上限", &targetCount_, 1, 200);
            invalidatePreview |= ImGui::DragFloat("最小間隔", &spacing_, .1f, .05f, 25.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            if (ImGui::InputInt("シード", &seed_)) {
                seed_ = (std::max)(0, seed_);
                invalidatePreview = true;
            }
            ImGui::BeginDisabled(areaPoints_.size() < 3 || primaryPreset_.empty());
            if (ImGui::Button("配置プレビュー")) {
                invalidatePreview = false;
                PreviewScatter(editor);
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(!previewReady_ || invalidatePreview || candidates_.empty());
            if (ImGui::Button("配置を確定") && ApplyScatter(editor))
                input_ = Input::kNone;
            ImGui::EndDisabled();
            ImGui::EndDisabled();
        }
        ImGui::EndDisabled();
        if (input_ != Input::kNone)
            ImGui::TextWrapped("Game Viewをクリックで追加、点をドラッグで移動、Escで終了");
        if (!status_.empty())
            ImGui::TextWrapped("%s", status_.c_str());
    }
    ImGui::End();

    // 設定変更後に古いプレビューを確定できないよう、現在の候補だけを破棄する。
    if (invalidatePreview) {
        previewReady_ = false;
        candidates_.clear();
    }
    if (!open_ || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        input_ = Input::kNone;
        dragIndex_ = -1;
    }
    if (!open_) return false;
    auto* ground = ResolveGround(editor);
    // 編集対象の地面が削除された場合は点編集を終え、通常の選択操作へ戻す。
    if (!ground) {
        input_ = Input::kNone;
        dragIndex_ = -1;
        return false;
    }
    // 道か範囲を編集中の間だけ、クリックを制御点の編集に使う。
    if (input_ != Input::kNone)
        UpdatePoints(editor, *ground);
    DrawOverlay(editor);
    return IsCapturingInput();
}

} // namespace engine

#endif
