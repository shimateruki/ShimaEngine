#include <cstdint>
#include "SceneWorkspace.h"

#ifdef USE_IMGUI

#include "BaseScene.h"
#include "Camera.h"
#include "engine/editor/graphics/camera/CameraEditor.h"
#include "CameraManager.h"
#include "DebugConsole.h"
#include "DebugEditor.h"
#include "IconsFontAwesome5.h"
#include "Object3D.h"
#include "SceneManager.h"
#include "imgui.h"
#include "json.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>

namespace {
using json = nlohmann::json;

const ImGuiKey kBookmarkKeys[9] = {
    ImGuiKey_1, ImGuiKey_2, ImGuiKey_3,
    ImGuiKey_4, ImGuiKey_5, ImGuiKey_6,
    ImGuiKey_7, ImGuiKey_8, ImGuiKey_9,
};

bool ReadVector3(const json& value, engine::Vector3& outValue) {
    // 要素数が違うブックマーク値では出力を変更せず、読込失敗として返す。
    if (!value.is_array() || value.size() != 3) {
        return false;
    }

    outValue = {
        value[0].get<float>(),
        value[1].get<float>(),
        value[2].get<float>(),
    };

    return true;
}
}

namespace engine {

void SceneWorkspace::Initialize(engine::SceneManager* sceneManager, DebugEditor* editor) {
    // Scene世代を記録し、保存済みカメラブックマークだけを引き継ぎます。
    sceneManager_ = sceneManager;
    editor_ = editor;
    observedSceneGeneration_ = sceneManager_ ? sceneManager_->GetSceneGeneration() : 0;
    LoadBookmarks();
}

void SceneWorkspace::Finalize() {
    // Editor専用の非表示状態を復元してからブックマークを保存します。
    RestoreAllTemporaryVisibility();
    SaveBookmarks();
    editor_ = nullptr;
    sceneManager_ = nullptr;
}

void SceneWorkspace::Update() {
    // Scene切り替え時は旧Sceneに紐付く隔離・レイヤー表示状態を破棄します。
    if (!sceneManager_) {
        return;
    }

    const std::uint64_t generation = sceneManager_->GetSceneGeneration();

    // シーンの世代番号が変わったときだけ、隔離やレイヤーの作業状態を初期化する。
    if (generation != observedSceneGeneration_) {
        observedSceneGeneration_ = generation;
        ResetSceneRuntimeState();
    }
}

void SceneWorkspace::HandleHotkeys() {
    // 再生中とテキスト入力中はワークスペース操作のショートカットを奪いません。
    if (!sceneManager_ || sceneManager_->IsPlaying()) {
        return;
    }

    const ImGuiIO& io = ImGui::GetIO();

    // テキスト入力中、Ctrl を押していないとき、Alt との併用時には数字を消費しない。
    if (io.WantTextInput || !io.KeyCtrl || io.KeyAlt) {
        return;
    }

    for (std::size_t index = 0; index < kBookmarkCount; ++index) {
        // リピートを除いた押下を検出できなければ、次の番号を調べる。
        if (!ImGui::IsKeyPressed(kBookmarkKeys[index], false)) {
            continue;
        }

        // Ctrl と Shift を同時に押した場合は、指定番号へ現在の視点を記録する。
        if (io.KeyShift) {
            CaptureBookmark(index);
        }
        // Shift なしの Ctrl と数字では、指定番号の視点へ戻る。
        else {
            RecallBookmark(index);
        }

        break;
    }
}

void SceneWorkspace::DrawHierarchyPanel() {
    // 選択状態と再生状態に応じ、隔離・非表示の操作可能範囲を制限します。
    if (!editor_ || !sceneManager_ || !ImGui::CollapsingHeader(
        ICON_FA_MAP_MARKED_ALT " シーン編集ワークスペース",
        ImGuiTreeNodeFlags_DefaultOpen)) {
        return;
    }

    const bool hasSelection = !editor_->GetSelectedObjects().empty();
    ImGui::BeginDisabled(!hasSelection || sceneManager_->IsPlaying());

    // 隔離ボタンでは選択の階層だけを一時表示の対象にする。
    if (ImGui::Button(ICON_FA_LOW_VISION " 選択のみ表示")) {
        IsolateSelection();
    }

    ImGui::SameLine();

    // 非表示ボタンでは選択だけに手動非表示の理由を追加する。
    if (ImGui::Button(ICON_FA_EYE_SLASH " 選択を隠す")) {
        HideSelectionTemporarily();
    }

    ImGui::EndDisabled();

    ImGui::SameLine();
    // 復元操作は選択の有無とは独立し、一時非表示の対象があるときに使える。
    ImGui::BeginDisabled(GetTemporaryHiddenCount() == 0);

    // 全復元ボタンでは階層やレイヤーを含む作業用の非表示を解除する。
    if (ImGui::Button(ICON_FA_EYE " 全表示を復元")) {
        RestoreAllTemporaryVisibility();
    }

    ImGui::EndDisabled();

    const std::size_t hiddenCount = GetTemporaryHiddenCount();

    // 一時非表示が1件以上のときに、件数と隔離中かどうかを表示する。
    if (hiddenCount > 0) {
        ImGui::TextColored(
            ImVec4(0.35f, 0.82f, 1.0f, 1.0f),
            "作業用に一時非表示: %zu Object%s",
            hiddenCount,
            isolationActive_ ? " / 隔離中" : "");
        ImGui::TextDisabled("Sceneの表示フラグや保存JSONには反映されません。");
    }

    // レイヤー欄は保存用の可視フラグではなく、Editor専用の非表示理由だけを切り替える。
    if (ImGui::TreeNodeEx("Layer一時表示", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const std::string& layer : CollectSceneLayers()) {
            bool visible = hiddenLayers_.find(layer) == hiddenLayers_.end();
            const std::string label = layer + "##SceneWorkspaceLayer";

            // チェック状態を変更したレイヤーだけ、一時表示の設定を反映する。
            if (ImGui::Checkbox(label.c_str(), &visible)) {
                SetLayerVisible(layer, visible);
            }
        }

        ImGui::TreePop();
    }

    // ブックマーク欄を開いた場合、現在のシーンに対応する番号と保存操作を表示する。
    if (ImGui::TreeNodeEx("カメラブックマーク", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextDisabled("Ctrl+Shift+1～9: 保存 / Ctrl+1～9: 復帰");
        // 現在のSceneキーに属する記録だけを操作し、他Sceneの地点をこの一覧へ混ぜない。
        auto& bookmarks = GetCurrentBookmarks();
        // 表を開始できた場合だけ列を設定し、番号順に各地点を並べる。
        if (ImGui::BeginTable(
            "SceneCameraBookmarks",
            4,
            ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("番号", ImGuiTableColumnFlags_WidthFixed, 34.0f);
            ImGui::TableSetupColumn("地点");
            ImGui::TableSetupColumn("保存", ImGuiTableColumnFlags_WidthFixed, 48.0f);
            ImGui::TableSetupColumn("削除", ImGuiTableColumnFlags_WidthFixed, 42.0f);

            for (std::size_t index = 0; index < kBookmarkCount; ++index) {
                CameraBookmark& bookmark = bookmarks[index];
                ImGui::PushID(static_cast<std::int32_t>(index));
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::BeginDisabled(!bookmark.valid);
                const std::string numberLabel = std::to_string(index + 1);

                // 登録済みの番号を押した場合、その地点と選択 Object の復帰を試す。
                if (ImGui::SmallButton(numberLabel.c_str())) {
                    RecallBookmark(index);
                }

                ImGui::EndDisabled();
                ImGui::TableSetColumnIndex(1);

                // 登録済みの枠には選択 Object の名前を表示し、名前が無ければカメラ地点と表示する。
                if (bookmark.valid) {
                    ImGui::TextUnformatted(bookmark.objectName.empty() ? "カメラ地点" : bookmark.objectName.c_str());
                }
                // 未登録の枠には、復帰できる地点がまだ無いことを表示する。
                else {
                    ImGui::TextDisabled("未登録");
                }

                ImGui::TableSetColumnIndex(2);

                // 保存操作では、現在の視点と選択 Object を指定番号へ上書きする。
                if (ImGui::SmallButton(ICON_FA_SAVE)) {
                    CaptureBookmark(index);
                }

                ImGui::TableSetColumnIndex(3);
                ImGui::BeginDisabled(!bookmark.valid);

                // 地点が登録されている枠で削除が押された場合、その番号だけ空にする。
                if (ImGui::SmallButton(ICON_FA_TIMES)) {
                    ClearBookmark(index);
                }

                ImGui::EndDisabled();
                ImGui::PopID();
            }

            ImGui::EndTable();
        }

        ImGui::TreePop();
    }
}

void SceneWorkspace::IsolateSelection() {
    // 選択階層を残し、それ以外に隔離用の非表示理由を設定します。
    if (!editor_ || !sceneManager_ || !sceneManager_->GetCurrentScene()) {
        return;
    }

    std::unordered_set<engine::Object3D*> visibleObjects;

    // 親を選んだ場合は子孫も表示対象へ含め、装飾などを切り離さず確認できるようにする。
    for (engine::Object3D* object : editor_->GetSelectedObjects()) {
        CollectHierarchy(object, visibleObjects);
    }

    // 有効な選択階層が空なら、シーン全体を誤って隠さないよう中止する。
    if (visibleObjects.empty()) {
        return;
    }

    for (const auto& object : sceneManager_->GetCurrentScene()->GetObjects()) {
        // 存在しないオブジェクトとエディター内部の補助物は隔離判定の対象外にする。
        if (!object || object->IsEditorInternal()) {
            continue;
        }

        const bool keepVisible = visibleObjects.find(object.get()) != visibleObjects.end();
        object->SetEditorHiddenReason(kIsolationReason, !keepVisible);

        // 残す階層はレイヤー・手動非表示も解除し、以前の非表示理由で隔離対象が隠れるのを防ぐ。
        if (keepVisible) {
            object->SetEditorHiddenReason(kLayerReason | kManualReason, false);
        }
    }

    isolationActive_ = true;
    DebugConsole::GetInstance()->AddLog("Scene Workspace: 選択Objectを隔離表示しました。");
}

void SceneWorkspace::HideSelectionTemporarily() {
    // 保存データを変えず、Editorだけで選択Objectを隠します。
    if (!editor_) {
        return;
    }

    for (engine::Object3D* object : editor_->GetSelectedObjects()) {
        // 選択一覧で有効な参照だけ、手動の非表示理由を設定する。
        if (object) {
            object->SetEditorHiddenReason(kManualReason, true);
        }
    }
}

void SceneWorkspace::ShowSelectionTemporarily() {
    // 隔離・レイヤー・手動の非表示理由を外し、選択物を再表示します。
    if (!editor_) {
        return;
    }

    for (engine::Object3D* object : editor_->GetSelectedObjects()) {
        // 選択一覧で有効な参照だけ、作業用の三つの非表示理由を解除する。
        if (object) {
            object->SetEditorHiddenReason(kIsolationReason | kLayerReason | kManualReason, false);
        }
    }
}

void SceneWorkspace::RestoreAllTemporaryVisibility() {
    // エディターの非表示理由を全解除し、隔離・レイヤー状態を初期化します。
    if (sceneManager_ && sceneManager_->GetCurrentScene()) {
        for (const auto& object : sceneManager_->GetCurrentScene()->GetObjects()) {
            // 存在するオブジェクトだけ、非表示理由をすべて消す。
            if (object) {
                object->ClearEditorHiddenReasons();
            }
        }
    }

    isolationActive_ = false;
    hiddenLayers_.clear();
}

void SceneWorkspace::SetLayerVisible(const std::string& layer, bool visible) {
    // レイヤー単位の一時表示を記録し、現行SceneのObjectへ反映します。
    if (visible) {
        hiddenLayers_.erase(layer);
    }
    // 非表示へ切り替えたレイヤー名は、現在の除外一覧に登録する。
    else {
        hiddenLayers_.insert(layer);
    }

    // シーンが無い場合は、設定を記録するところまでで終える。
    if (!sceneManager_ || !sceneManager_->GetCurrentScene()) {
        return;
    }

    // 変更するのはレイヤー由来の理由だけで、隔離や手動非表示の指定は残す。
    for (const auto& object : sceneManager_->GetCurrentScene()->GetObjects()) {
        // 欠けているオブジェクトはレイヤーを判定できないため飛ばす。
        if (!object) {
            continue;
        }

        const std::string objectLayer = object->GetLayer().empty() ? "Default" : object->GetLayer();

        // 未入力を Default として扱い、対象レイヤーと一致する物だけレイヤー非表示を更新する。
        if (objectLayer == layer) {
            object->SetEditorHiddenReason(kLayerReason, !visible);
        }
    }
}

std::size_t SceneWorkspace::GetTemporaryHiddenCount() const {
    // Scene保存状態とは別のEditor一時非表示だけ数えます。
    if (!sceneManager_ || !sceneManager_->GetCurrentScene()) {
        return 0;
    }

    return static_cast<std::size_t>(std::count_if(
        sceneManager_->GetCurrentScene()->GetObjects().begin(),
        sceneManager_->GetCurrentScene()->GetObjects().end(),
        [](const std::unique_ptr<engine::Object3D>& object) {
            return object && object->IsEditorTemporarilyHidden();
        }));
}

std::string SceneWorkspace::GetCurrentSceneKey() const {
    // 同名の実行時SceneとScene Assetのブックマークを混ぜないため、種類をキーへ含める。
    if (!sceneManager_) {
        return "scene:unknown";
    }

    const engine::SceneLoadContext& context = sceneManager_->GetActiveSceneLoadContext();

    // アセットとして開いたシーンでは、ランタイム名の代わりに Asset ID で記録を分ける。
    if (context.IsSceneAsset()) {
        return "asset:" + context.sceneAssetId;
    }

    const std::string& sceneName = sceneManager_->GetCurrentSceneName();
    return "runtime:" + (sceneName.empty() ? std::string("unknown") : sceneName);
}

std::array<SceneWorkspace::CameraBookmark, SceneWorkspace::kBookmarkCount>& SceneWorkspace::GetCurrentBookmarks() {
    // 編集時は現在のシーン用の枠がなければ作る。復帰側は FindCurrentBookmarks() で有無だけを確認する。
    return bookmarksByScene_[GetCurrentSceneKey()];
}

const std::array<SceneWorkspace::CameraBookmark, SceneWorkspace::kBookmarkCount>* SceneWorkspace::FindCurrentBookmarks() const {
    const auto found = bookmarksByScene_.find(GetCurrentSceneKey());
    return found != bookmarksByScene_.end() ? &found->second : nullptr;
}

void SceneWorkspace::CaptureBookmark(std::size_t index) {
    // Play中の視点を編集用の保存地点へ混ぜない。
    if (index >= kBookmarkCount || !sceneManager_ || sceneManager_->IsPlaying()) {
        return;
    }

    engine::Camera* camera = CameraManager::GetInstance()->GetMainCamera();

    // メインカメラが無い場合は、保存枠の内容を変更しない。
    if (!camera) {
        return;
    }

    CameraBookmark& bookmark = GetCurrentBookmarks()[index];
    bookmark.valid = true;
    bookmark.position = camera->GetEye();
    bookmark.rotation = camera->GetRotation();
    bookmark.objectGuid.clear();
    bookmark.objectName.clear();

    // 視点と一緒に選択物のGUIDも記録し、復帰時は名前に依存せず再選択できるようにする。
    if (editor_) {
        // 選択オブジェクトがある場合にだけ、視点と一緒に選択の識別子を保存する。
        if (engine::Object3D* selected = editor_->GetSelectedObject()) {
            bookmark.objectGuid = selected->GetPersistentGuid();
            bookmark.objectName = selected->GetName();
        }
    }

    SaveBookmarks();
    DebugConsole::GetInstance()->AddLog(
        "Scene Workspace: カメラ地点 " + std::to_string(index + 1) + " を保存しました。");
}

// 登録済みの編集用視点を復元し、可能なら保存時の Object を選び直す。
void SceneWorkspace::RecallBookmark(std::size_t index) {
    const auto* bookmarks = FindCurrentBookmarks();
    // 枠が無い、番号が範囲外、未登録、またはプレイ中の場合は移動しない。
    if (!bookmarks || index >= kBookmarkCount || !(*bookmarks)[index].valid ||
        !sceneManager_ || sceneManager_->IsPlaying()) {
        return;
    }

    const CameraBookmark& bookmark = (*bookmarks)[index];
    CameraEditor* cameraEditor = CameraEditor::GetInstance();
    // 保存地点を編集カメラへ設定し、直後に行列も更新して次の描画へ反映する。
    cameraEditor->SetMode(CameraEditor::Mode::kEditor);
    cameraEditor->SetEditorCameraTransform(bookmark.position, bookmark.rotation);

    // メインカメラがあれば、エディターカメラ設定後にその行列を更新する。
    if (engine::Camera* camera = CameraManager::GetInstance()->GetMainCamera()) {
        camera->Update();
    }

    // 名前が重複・変更されても同じObjectを選べるよう、永続GUIDで再選択する。
    // 選択対象が見つからなくても、保存したカメラ地点への移動はすでに反映済み。
    if (editor_ && sceneManager_->GetCurrentScene() &&
        engine::Object3D::IsPersistentGuidValid(bookmark.objectGuid)) {
        // 保存した GUID が現在のシーンで解決できた場合だけ、Inspector の選択を同期する。
        if (engine::Object3D* object = sceneManager_->GetCurrentScene()->FindObjectByPersistentGuid(bookmark.objectGuid)) {
            editor_->SetSelectedObject(object);
            editor_->SyncObjectSelectionToInspector();
        }
    }

    DebugConsole::GetInstance()->AddLog(
        "Scene Workspace: カメラ地点 " + std::to_string(index + 1) + " へ移動しました。");
}

void SceneWorkspace::ClearBookmark(std::size_t index) {
    // 配列範囲を確認し、削除したブックマークを永続設定にも反映します。
    if (index >= kBookmarkCount) {
        return;
    }

    GetCurrentBookmarks()[index] = {};
    SaveBookmarks();
}

void SceneWorkspace::LoadBookmarks() {
    // シーンごとのカメラ記憶位置を読み込み、別シーンの記録と混ぜません。
    bookmarksByScene_.clear();
    std::ifstream file(bookmarkStatePath_);

    // 保存ファイルを開けない場合は、初期化した空の記録を使う。
    if (!file.is_open()) {
        return;
    }

    try {
        json root;
        file >> root;
        const json& scenes = root.value("scenes", json::object());

        // シーンごとのキーを読めない形式なら、記録の復元を中止する。
        if (!scenes.is_object()) {
            return;
        }

        for (auto sceneIt = scenes.begin(); sceneIt != scenes.end(); ++sceneIt) {
            // 地点の配列になっていないシーンだけを飛ばす。
            if (!sceneIt.value().is_array()) {
                continue;
            }

            auto& bookmarks = bookmarksByScene_[sceneIt.key()];
            // 保存配列が現在の上限より長くても、利用できる番号の範囲だけ読み込む。
            const std::size_t count = (std::min)(kBookmarkCount, sceneIt.value().size());

            for (std::size_t index = 0; index < count; ++index) {
                const json& source = sceneIt.value()[index];

                // オブジェクト形式で有効フラグがある枠だけを復元する。
                if (!source.is_object() || !source.value("valid", false)) {
                    continue;
                }

                CameraBookmark bookmark;
                // 位置と回転が両方読めた地点だけを有効にし、片方だけの記録へ復帰させない。
                bookmark.valid = ReadVector3(source.value("position", json::array()), bookmark.position) &&
                    ReadVector3(source.value("rotation", json::array()), bookmark.rotation);
                bookmark.objectGuid = source.value("objectGuid", std::string{});
                bookmark.objectName = source.value("objectName", std::string{});
                bookmarks[index] = std::move(bookmark);
            }
        }
    }
    // 読込中の例外では途中までの結果を残さず、ブックマーク全体を空に戻す。
    catch (...) {
        bookmarksByScene_.clear();
    }
}

void SceneWorkspace::SaveBookmarks() const {
    // Sceneごとのカメラ位置をEditor状態として保存し、ゲーム用JSONと分離します。
    namespace fs = std::filesystem;
    std::error_code error;
    const fs::path statePath(bookmarkStatePath_);
    fs::create_directories(statePath.parent_path(), error);

    // 保存先ディレクトリの作成に失敗した場合は、書込を試みない。
    if (error) {
        return;
    }

    json root;
    root["version"] = 1;
    root["scenes"] = json::object();

    for (const auto& [sceneKey, bookmarks] : bookmarksByScene_) {
        json sceneBookmarks = json::array();

        // 未登録の枠も並べて保存し、途中の削除でショートカット番号が詰まらないようにする。
        for (const CameraBookmark& bookmark : bookmarks) {
            sceneBookmarks.push_back({
                { "valid", bookmark.valid },
                { "position", { bookmark.position.x, bookmark.position.y, bookmark.position.z } },
                { "rotation", { bookmark.rotation.x, bookmark.rotation.y, bookmark.rotation.z } },
                { "objectGuid", bookmark.objectGuid },
                { "objectName", bookmark.objectName },
            });
        }

        root["scenes"][sceneKey] = std::move(sceneBookmarks);
    }

    std::ofstream file(statePath);

    // 保存ファイルを開けたときだけ、全シーンの地点を書き出す。
    if (file.is_open()) {
        file << root.dump(2);
    }
}

std::vector<std::string> SceneWorkspace::CollectSceneLayers() const {
    // 内部補助Objectを除外し、空レイヤーはDefaultとして一覧化します。
    std::set<std::string> layers;

    // 登録オブジェクトを調べられるシーンがある場合だけ候補を集める。
    if (sceneManager_ && sceneManager_->GetCurrentScene()) {
        for (const auto& object : sceneManager_->GetCurrentScene()->GetObjects()) {
            // 実シーンのオブジェクトだけを候補とし、空のレイヤー名は Default として扱う。
            if (object && !object->IsEditorInternal()) {
                layers.insert(object->GetLayer().empty() ? "Default" : object->GetLayer());
            }
        }
    }

    return { layers.begin(), layers.end() };
}

void SceneWorkspace::CollectHierarchy(engine::Object3D* root, std::unordered_set<engine::Object3D*>& objects) const {
    // 集合への挿入結果で循環・重複を止めながら子階層をたどります。
    if (!root || !objects.insert(root).second) {
        return;
    }

    for (engine::Object3D* child : root->GetChildren()) {
        CollectHierarchy(child, objects);
    }
}

void SceneWorkspace::ResetSceneRuntimeState() {
    // Scene世代が変わった後は、一時非表示の理由を新Sceneへ持ち越しません。
    isolationActive_ = false;
    hiddenLayers_.clear();

    // シーンが無ければ、隔離・レイヤーの記録を消すところまでで終える。
    if (!sceneManager_ || !sceneManager_->GetCurrentScene()) {
        return;
    }

    for (const auto& object : sceneManager_->GetCurrentScene()->GetObjects()) {
        // 新しいシーンの有効なオブジェクトから、一時非表示の理由を消す。
        if (object) {
            object->ClearEditorHiddenReasons();
        }
    }
}

} // namespace engine

#endif
