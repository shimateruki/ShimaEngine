#include <cstdint>
#include "engine/editor/core/GameEditorController.Internal.h"

#ifdef USE_IMGUI
#include "engine/editor/assets/JsonAssetBrowser.h"
using namespace engine::gameEditorControllerImplementation;

namespace engine {

// ワークスペース配置の保存と復元。
void GameEditorController::ApplyWorkspacePreset(WorkspacePreset preset) {
    // エディターを使えなければ選択状態を変えられないため、切り替えを見送る。
    if (!debugEditor_) {
        return;
    }

    showDebugWindows_ = true;

    // 前の対象選択を残すと、新しいワークスペースのInspectorに別用途の編集対象が混ざる。
    if (preset == WorkspacePreset::kVfx) {
        debugEditor_->SetSelectedObject(nullptr);
        EditorManager::GetInstance()->ClearSelection();
    }

    // ワークスペースごとの主役となる編集対象と、専用のタイムライン表示を切り替える。
    IEditable* target = nullptr;

    switch (preset) {
    case WorkspacePreset::kVfx:
        target = vfxSequencerEditor_.get();
        break;

    case WorkspacePreset::kAnimation:
        target = debugEditor_.get();
        break;
    }

    // 用途に対応するエディターが存在する場合だけ、共通の選択対象を変更する。
    if (target) {
        EditorManager::GetInstance()->SetSelectedObject(target);
    }

    activeWorkspacePreset_ = static_cast<std::int32_t>(preset);
    const char* key = "vfx";
    const char* displayName = "VFX編集";

    switch (preset) {
    case WorkspacePreset::kVfx: key = "vfx";
    displayName = "VFX編集";
    break;

    case WorkspacePreset::kAnimation: key = "animation";
    displayName = "アニメーション編集";
    break;

    default: break;
    }

    // 保存済みiniがあるときだけ後続のフレームで復元し、なければ既定ドックを組み立てる。
    const std::filesystem::path layoutPath =
        std::filesystem::path("output/editor_state/workspaces") / (std::string(key) + ".ini");
    std::error_code error;
    pendingWorkspaceLayout_ = std::filesystem::exists(layoutPath, error)
        ? static_cast<std::int32_t>(preset)
        : -1;
    dockspaceInitialized_ = false;
    workspaceStatus_ = std::string(displayName) +
        (pendingWorkspaceLayout_ >= 0 ? "レイアウトを復元します。" : "を既定配置で開きました。");
    DebugConsole::GetInstance()->AddLog("Workspace: " + workspaceStatus_);
}

void GameEditorController::SaveWorkspacePreset(WorkspacePreset preset) {
    // 各用途のDockレイアウトを別名で保存し、切り替え時の配置を再現できるようにする。
    const char* key = "vfx";
    const char* displayName = "VFX編集";

    switch (preset) {
    case WorkspacePreset::kVfx: key = "vfx";
    displayName = "VFX編集";
    break;

    case WorkspacePreset::kAnimation: key = "animation";
    displayName = "アニメーション編集";
    break;

    default: break;
    }

    const std::filesystem::path directory("output/editor_state/workspaces");
    std::error_code error;
    std::filesystem::create_directories(directory, error);

    // 保存用のフォルダーを用意できなければ、iniを書かず状態とログに失敗を出す。
    if (error) {
        workspaceStatus_ = "レイアウト保存先を作成できませんでした。";
        DebugConsole::GetInstance()->AddLog("Workspace Error: " + workspaceStatus_);
        return;
    }

    const std::filesystem::path layoutPath = directory / (std::string(key) + ".ini");
    ImGui::SaveIniSettingsToDisk(layoutPath.string().c_str());
    workspaceStatus_ = std::string(displayName) + "の現在レイアウトを保存しました。";
    DebugConsole::GetInstance()->AddLog("Workspace: " + workspaceStatus_);
}

void GameEditorController::ProcessPendingWorkspaceLayout() {
    // メニュー操作の直後に読み込まず、DockSpaceの更新時点で保留していた配置を反映する。
    if (pendingWorkspaceLayout_ < 0) {
        return;
    }

    const WorkspacePreset preset = static_cast<WorkspacePreset>(pendingWorkspaceLayout_);
    // 読み込み予約は一度だけ消費する。保存先がなくなっていた場合も次フレームへ持ち越さない。
    pendingWorkspaceLayout_ = -1;
    const char* key = "vfx";

    switch (preset) {
    case WorkspacePreset::kVfx: key = "vfx";
    break;

    case WorkspacePreset::kAnimation: key = "animation";
    break;

    default: break;
    }

    const std::filesystem::path layoutPath =
        std::filesystem::path("output/editor_state/workspaces") / (std::string(key) + ".ini");
    std::error_code error;

    // 予約後もiniがあり、パスの確認に成功した場合だけ配置を読み戻す。
    if (std::filesystem::exists(layoutPath, error) && !error) {
        ImGui::LoadIniSettingsFromDisk(layoutPath.string().c_str());
    }
}

void GameEditorController::DrawWorkspaceMenu() {
    // ワークスペースメニューが開いている間だけ、切替と保存の選択肢を描く。
    if (!ImGui::BeginMenu(ICON_FA_COLUMNS " ワークスペース")) {
        return;
    }

    DrawEditorCommandMenuItem(
        editorCommandId::kWorkspaceVfx, nullptr,
        activeWorkspacePreset_ == static_cast<std::int32_t>(WorkspacePreset::kVfx));
    DrawEditorCommandMenuItem(
        editorCommandId::kWorkspaceAnimation, nullptr,
        activeWorkspacePreset_ == static_cast<std::int32_t>(WorkspacePreset::kAnimation));

    ImGui::Separator();
    ImGui::BeginDisabled(activeWorkspacePreset_ < 0);

    // 保存項目が押されたら、選択中の用途名で現在の配置を保存する。
    if (ImGui::MenuItem(ICON_FA_SAVE " 現在の配置をこのワークスペースへ保存")) {
        SaveWorkspacePreset(static_cast<WorkspacePreset>(activeWorkspacePreset_));
    }

    ImGui::EndDisabled();

    // 切替や保存の結果が残っている場合だけ、メニューに表示する。
    if (!workspaceStatus_.empty()) {
        ImGui::TextDisabled("%s", workspaceStatus_.c_str());
    }

    ImGui::EndMenu();
}

void GameEditorController::SetupDefaultDockspace() {
    ImGuiID dockspaceId = ImGui::DockSpaceOverViewport(
        0,
        ImGui::GetMainViewport(),
        ImGuiDockNodeFlags_PassthruCentralNode);

    // Asset一覧の拡大要求は、既存の上下分割を再利用できる場合だけ局所調整する。
    const bool expandAssets = PresetEditor::GetInstance()->ConsumeLibraryDockExpandRequest();

    // この条件だけでは何も行わない。拡大要求は後続の既存配置の調整と初期配置の高さに使う。
    if (expandAssets) {
    }

    // 既存のドックがあり拡大要求が来た場合は、現在のドック構造から下段を特定する。
    if (dockspaceInitialized_ && expandAssets) {
        ImGuiWindow* project = ImGui::FindWindowByName("Project (Assets)");
        ImGuiWindow* console = ImGui::FindWindowByName("Debug Console");
        ImGuiDockNode* bottom = project ? project->DockNode : nullptr;

        // 旧配置の左右分割だけをまとめ、HierarchyとInspectorの幅は維持します。
        if (bottom && console && console->DockNode && bottom != console->DockNode &&
            bottom->ParentNode && bottom->ParentNode == console->DockNode->ParentNode) {
            bottom = bottom->ParentNode;
        }

        ImGuiWindow* gameView = ImGui::FindWindowByName("Game View");
        // 下段とGame Viewが同じ親の直下にある場合にだけ、その場で下段の配置と高さを更新する。
        if (bottom && gameView && gameView->DockNode && bottom->ParentNode &&
            bottom->ParentNode == gameView->DockNode->ParentNode) {
            const ImGuiID bottomId = bottom->ID;
            JsonAssetBrowser::SetBottomDock(bottomId);
            ImGuiDockNode* parent = bottom->ParentNode;
            const float height = parent->Size.y * 0.50f;
            // 下段にある分割だけを作り直す。古い子ノードを消した後、現在の下段ノードを取り直す。
            ImGui::DockBuilderRemoveNodeChildNodes(bottomId);
            bottom = ImGui::DockBuilderGetNode(bottomId);
            bottom->LocalFlags &= ~(ImGuiDockNodeFlags_NoTabBar | ImGuiDockNodeFlags_NoDockingSplit);
            ImGui::DockBuilderSetNodeSize(bottomId, ImVec2(parent->Size.x, height));
            ImGui::DockBuilderSetNodeSize(gameView->DockNode->ID,
                ImVec2(parent->Size.x, (std::max)(1.0f, parent->Size.y - height - ImGui::GetStyle().ItemSpacing.y)));
            ImGui::DockBuilderDockWindow("Project (Assets)", bottomId);
            ImGui::DockBuilderDockWindow(ICON_FA_FOLDER_OPEN " Sprite Assets", bottomId);
            ImGui::DockBuilderDockWindow("Debug Console", bottomId);
            ImGui::DockBuilderDockWindow("ステータス", bottomId);
            ImGui::DockBuilderDockWindow("Camera Object Preview", bottomId);
            ImGui::DockBuilderFinish(dockspaceId);
            ImGui::SetWindowFocus("Project (Assets)");
        } else {
            // Projectが浮動ウィンドウなどに移された場合は、既定の下部配置へ戻します。
            dockspaceInitialized_ = false;
        }
    }

    // 既存のドック配置が有効なら、既定値では上書きしない。
    if (dockspaceInitialized_) {
        return;
    }

    // 再構築時はルートから作り直し、左右に編集パネル、下にタイムラインまたはAsset群を配置する。
	dockspaceInitialized_ = true;
	ImGui::DockBuilderRemoveNode(dockspaceId);
	ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
	ImGui::DockBuilderSetNodeSize(dockspaceId, ImGui::GetMainViewport()->Size);

	ImGuiID dockMainId = dockspaceId;
	ImGuiID dockLeftId = ImGui::DockBuilderSplitNode(dockMainId, ImGuiDir_Left, 0.22f, nullptr, &dockMainId);
	ImGuiID dockRightId = ImGui::DockBuilderSplitNode(dockMainId, ImGuiDir_Right, 0.25f, nullptr, &dockMainId);
	ImGuiID dockBottomId = ImGui::DockBuilderSplitNode(
		dockMainId,
		ImGuiDir_Down,
		expandAssets ? 0.50f : 0.42f,
		nullptr,
		&dockMainId);

	ImGui::DockBuilderDockWindow("Hierarchy", dockLeftId);
	ImGui::DockBuilderDockWindow(ICON_FA_LIST_UL " Sprite Hierarchy", dockLeftId);
	ImGui::DockBuilderDockWindow("Inspector", dockRightId);
	ImGui::DockBuilderDockWindow(ICON_FA_INFO_CIRCLE " Sprite Inspector", dockRightId);
    // ファイル画面・計測・タイムラインは下段のドックを共用する。
    JsonAssetBrowser::SetBottomDock(dockBottomId);
    ImGui::DockBuilderDockWindow("ステータス", dockBottomId);
	// 下段を使う専用タイムラインは攻撃・エフェクト・アニメーションまたは演出の順に選び、同時に複数の領域へ分割しない。
	if (showEnemyAttackTimeline_) {
        ImGui::DockBuilderDockWindow("攻撃・能力プレビュー - Timeline", dockBottomId);
		// 下段のノードが得られた場合は、攻撃タイムラインの追加分割を禁止する。
		if (ImGuiDockNode* timelineNode = ImGui::DockBuilderGetNode(dockBottomId)) {
			timelineNode->LocalFlags |= ImGuiDockNodeFlags_NoDockingSplit;
		}
	// 攻撃の時間軸が出ておらずエフェクトが有効なら、下段をエフェクト用にする。
	} else if (showEffectPreviewTimeline_) {
		ImGui::DockBuilderDockWindow("エフェクトプレビュー - Timeline", dockBottomId);

		// 下段のノードが得られた場合は、エフェクトの時間軸の追加分割を禁止する。
		if (ImGuiDockNode* timelineNode = ImGui::DockBuilderGetNode(dockBottomId)) {
			timelineNode->LocalFlags |= ImGuiDockNodeFlags_NoDockingSplit;
		}
	// 攻撃やエフェクトを出さず制作タイムラインを使う場合は、アニメーションを優先する。
	} else if (showAnimationTimeline_ || showCinematicTimeline_) {
        ImGui::DockBuilderDockWindow(showAnimationTimeline_ ?
            "アニメーション制作 - Timeline" : "演出制作 - Timeline", dockBottomId);
        // 下段のノードが得られた場合は、制作タイムラインの追加分割を禁止する。
        if (ImGuiDockNode* node = ImGui::DockBuilderGetNode(dockBottomId)) {
            node->LocalFlags |= ImGuiDockNodeFlags_NoDockingSplit;
        }
	// 専用タイムラインが不要な場合は、下段をアセット一覧やログの共用領域にする。
	} else {
        // Asset一覧は下部の横幅を使い、ログ・計測は同じ領域のタブで切り替えます。
        ImGui::DockBuilderDockWindow("Project (Assets)", dockBottomId);
        ImGui::DockBuilderDockWindow(ICON_FA_FOLDER_OPEN " Sprite Assets", dockBottomId);
        ImGui::DockBuilderDockWindow("Debug Console", dockBottomId);
        ImGui::DockBuilderDockWindow("Camera Object Preview", dockBottomId);
	}

	ImGui::DockBuilderDockWindow("Game View", dockMainId);
	ImGui::DockBuilderFinish(dockspaceId);
}

// カメラプレビューは別の実装ファイルにあり、ここではDock先のウィンドウ名だけを使用する。
void DrawCameraObjectPreviewWindow();

} // namespace engine


#endif
