#include "engine/graphics/3d/material/MaterialType.h"
#include <cstdint>
#include "DebrisEffectEditor.h"
#include "engine/graphics/3d/material/MaterialRenderPolicy.h"

#include "CameraManager.h"
#include "DebugConsole.h"
#include "EffectPreviewStage.h"
#include "EditorManager.h"
#include "IconsFontAwesome5.h"
#include "ModelManager.h"
#include "SceneManager.h"
#include "imgui.h"

#include <algorithm>
#include <cstring>
#include <filesystem>

namespace {
constexpr const char* kDebrisPresetDirectory = "Resources/json/debris/";

// ImGui の固定長欄にテキストを収める。長い入力は終端を残して切り詰める。
void CopyToBuffer(std::array<char, 128>& buffer, const std::string& text) {
    std::fill(buffer.begin(), buffer.end(), '\0');
    strncpy_s(buffer.data(), buffer.size(), text.c_str(), _TRUNCATE);
}


std::string GetBufferText(const std::array<char, 128>& buffer) {
    return std::string(buffer.data());
}

void DrawModelCombo(const char* label, std::array<char, 128>& buffer, const std::vector<std::string>& modelList) {
#ifdef USE_IMGUI
    // 登録済みモデルの選択とパスの直接入力を両立し、未登録素材も試せるようにする。
    std::int32_t currentIndex = -1;
    std::string current = GetBufferText(buffer);

    for (std::int32_t i = 0; i < static_cast<std::int32_t>(modelList.size()); ++i) {
        // 直接入力済みの名前が候補一覧にあれば、対応する項目を選択状態にする。
        if (modelList[i] == current) {
            currentIndex = i;
            break;
        }
    }

    std::vector<const char*> names;
    names.reserve(modelList.size());

    for (const auto& modelName : modelList) {
        names.push_back(modelName.c_str());
    }

    // 候補一覧が空の場合は直接入力だけを残す。
    if (!names.empty()) {
        // 選択が変わった場合に、候補の名前を入力欄へ反映する。
        if (ImGui::Combo(label, &currentIndex, names.data(), static_cast<std::int32_t>(names.size()))) {
            // 未選択や範囲外の番号では現在の直接入力を保つ。
            if (currentIndex >= 0 && currentIndex < static_cast<std::int32_t>(modelList.size())) {
                CopyToBuffer(buffer, modelList[currentIndex]);
            }
        }
    }

    ImGui::InputText((std::string(label) + " 直接入力").c_str(), buffer.data(), buffer.size());
#else
    (void)label;
    (void)buffer;
    (void)modelList;
#endif
}

// 定義済み材質を選択肢に出し、未知の番号も数値編集で保持します。
void DrawMaterialTypeCombo(engine::MaterialType& materialType) {
#ifdef USE_IMGUI
    // 定義済みタイプは選択式にし、未知値は失わず直接調整できるようにする。
    constexpr std::int32_t kMaterialTypeCount = static_cast<std::int32_t>(engine::materialRenderPolicy::kLegacyMaterials.size());
    std::array<const char*, engine::materialRenderPolicy::kLegacyMaterials.size()> names{};
    for (std::size_t i = 0; i < names.size(); ++i)
        names[i] = engine::materialRenderPolicy::kLegacyMaterials[i].displayName;
    std::int32_t currentMaterialType = ToMaterialId(materialType);

    // 未知の番号を選択欄の添字に使えない場合は、表示用の番号だけを0にする。
    if (currentMaterialType < 0 || currentMaterialType >= kMaterialTypeCount) {
        currentMaterialType = ToMaterialId(engine::MaterialType::kStandard);
    }

    // 既知の項目を選んだ場合に、設定値を列挙番号に置き換える。
    if (ImGui::Combo("マテリアルタイプ", &currentMaterialType, names.data(), kMaterialTypeCount)) {
        materialType = static_cast<engine::MaterialType>(currentMaterialType);
    }

    // 未知の番号は現在値を警告付きで表示し、数値入力で調整できるようにする。
    std::int32_t materialId = ToMaterialId(materialType);
    if (materialId < 0 || materialId >= kMaterialTypeCount) {
        ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.35f, 1.0f), "未知のマテリアルタイプ: %d", materialId);
        // 数値を編集したときだけ、未知の番号も含めて設定に反映する。
        if (ImGui::DragInt("数値を直接調整", &materialId, 1, 0, 32)) {
            materialType = static_cast<engine::MaterialType>(materialId);
        }
    // 範囲内なら登録済みの名称と番号を表示する。
    } else {
        ImGui::TextDisabled("現在: %d / %s", materialId, names[materialId]);
    }
#else
    (void)materialType;
#endif
}
}

namespace engine {

void DebrisEffectEditor::Initialize(engine::SceneManager* sceneManager) {
    // プリセットとモデル候補を揃え、最初の編集状態に岩の破片設定を用意します。
    sceneManager_ = sceneManager;
    RefreshLists();
    ApplyQuickPresetRock();
    SyncModelBuffersFromConfig();
}

void DebrisEffectEditor::Update(float deltaTime) {
    // 設定値の反映とプレビューの進行を、描画とは別の更新処理で行います。
    EffectPreviewStage* previewStage = EffectPreviewStage::GetInstance();
    DebrisEffectManager* manager = DebrisEffectManager::GetInstance();
    const bool isThisEditorSelected = EditorManager::GetInstance()->GetSelectedObject() == this;
    const bool usePreviewStage = previewStage && previewStage->IsEnabled() && isThisEditorSelected;

    // 専用プレビューを離れるときは再生倍率を通常の1倍へ戻す。
    if (!usePreviewStage) {
        manager->SetTimeScale(1.0f);
        return;
    }

    // 最大寿命を範囲の終端とし、再生位置を選ぶための最低0.1秒を確保する。
    const float previewDuration = (std::max)(config_.lifetimeMax, 0.1f);
    auto restartPreviewAt = [&](float seekTime) {
        // 破片を再生成し、一定刻みと端数の更新で指定時刻へ追いつく。
        manager->ResetEditorPreview();
        manager->SpawnFromConfig(config_, GetPreviewPosition());
        previewTime_ = 0.0f;
        loopTimer_ = 0.0f;

        // シーク時だけ1倍にして、タイムラインの秒数と物理に渡す経過時間を揃える。
        const float targetTime = std::clamp(seekTime, 0.0f, previewDuration);
        const float previousScale = manager->GetTimeScale();
        manager->SetTimeScale(1.0f);

        while (previewTime_ + (1.0f / 60.0f) < targetTime) {
            manager->Update(1.0f / 60.0f);
            previewTime_ += 1.0f / 60.0f;
        }

        // 固定刻みで残った時間がある場合、その端数だけ物理を進めて目標時刻で止める。
        if (targetTime > previewTime_) {
            manager->Update(targetTime - previewTime_);
            previewTime_ = targetTime;
        }

        manager->SetTimeScale(previousScale);
    };

    // Stageからの再生・停止・シーク要求はシリアルの変更時だけ消化する。
    if (previewStage->GetPlayRequestSerial() != lastStagePlayRequestSerial_) {
        lastStagePlayRequestSerial_ = previewStage->GetPlayRequestSerial();
        restartPreviewAt(0.0f);
    }

    // 停止要求が変わった場合は破片と二つの時計をリセットする。
    if (previewStage->GetStopRequestSerial() != lastStageStopRequestSerial_) {
        lastStageStopRequestSerial_ = previewStage->GetStopRequestSerial();
        manager->ResetEditorPreview();
        previewTime_ = 0.0f;
        loopTimer_ = 0.0f;
    }

    // シーク要求が変わった場合は、指定時刻へ破片を再生成して進める。
    if (previewStage->GetSeekRequestSerial() != lastStageSeekRequestSerial_) {
        lastStageSeekRequestSerial_ = previewStage->GetSeekRequestSerial();
        restartPreviewAt(previewStage->GetSeekTargetTime());
    }

    // 再生倍率をマネージャーとタイムライン表示の両方に反映する。
    manager->SetTimeScale(previewStage->GetPlaybackSpeed());
    const float scaledDelta = deltaTime * manager->GetTimeScale();

    // Editor固有のループ間隔とStage全体のループ設定を別々に判定する。
    if (loopPreview_ && scaledDelta > 0.0f) {
        loopTimer_ += scaledDelta;

        // ツール固有の繰り返し間隔を超えた場合は、先頭から発生し直す。
        if (loopTimer_ >= loopInterval_) {
            loopTimer_ = 0.0f;
            restartPreviewAt(0.0f);
        }
    }

    // 停止中など実効経過が0以下の場合は、表示位置を進めない。
    if (scaledDelta > 0.0f) {
        previewTime_ += scaledDelta;

        // 最大寿命に達したら、Stage 側のループ設定で末尾以降の扱いを選ぶ。
        if (previewTime_ >= previewDuration) {
            // Stage のループが有効なら新たに破片を発生し、時刻を先頭へ戻す。
            if (previewStage->IsLoopEnabled()) {
                restartPreviewAt(0.0f);
            // ループしない場合は、表示時刻だけを末尾に固定する。
            } else {
                previewTime_ = previewDuration;
            }
        }
    }

    // 発生・生存・縮小開始を共通Timelineへ送り、現在の破片数をプレビュー情報にする。
    std::vector<EffectPreviewStage::TimelineEvent> events;
    events.push_back({ "Burst", 0.0f, 0.06f, engine::Vector4{ 1.0f, 0.65f, 0.25f, 1.0f } });
    events.push_back({ "Debris lifetime", 0.0f, previewDuration, engine::Vector4{ 0.75f, 0.55f, 0.35f, 1.0f } });
    events.push_back({ "Fade", previewDuration * std::clamp(config_.fadeStartRatio, 0.0f, 1.0f), previewDuration, engine::Vector4{ 0.9f, 0.45f, 0.25f, 1.0f } });
    previewStage->ReportToolState(
        EffectPreviewStage::ToolKind::kDebris,
        "Debris",
        previewTime_,
        previewDuration,
        previewStage->IsTransportPlaying(),
        manager->GetActivePieceCount(),
        events);
}

void DebrisEffectEditor::DrawImGui() {
#ifdef USE_IMGUI
    // 編集値はローカル設定に保持し、保存またはプレビュー時にManagerへ渡します。
    ImGui::Text("3D破片エフェクト Editor");
    ImGui::TextDisabled("爆発、破壊、着地衝撃などで飛び散る3D破片を調整します。");

    // 更新ボタンでモデル名とプリセットの再取得を要求する。
    if (ImGui::Button(ICON_FA_SYNC " 一覧更新")) {
        RefreshLists();
    }

    ImGui::SameLine();

    // 消去ボタンで発生中の破片を全消去する。
    if (ImGui::Button(ICON_FA_BROOM " 再生中の破片を消す")) {
        DebrisEffectManager::GetInstance()->Clear();
    }

    ImGui::Separator();

    // 雛形の欄が開いているときに、現在の編集設定を置き換える候補を表示する。
    if (ImGui::CollapsingHeader(ICON_FA_BOLT " クイックプリセット", ImGuiTreeNodeFlags_DefaultOpen)) {
        // 雛形を適用した後はモデル入力欄も同期し、表示と保存設定を一致させる。
        if (ImGui::Button("岩の爆発", ImVec2(120.0f, 28.0f))) {
            ApplyQuickPresetRock();
            SyncModelBuffersFromConfig();
        }

        ImGui::SameLine();

        // 木片を選んだ場合は破片数や色を差し替え、モデル入力欄も同期する。
        if (ImGui::Button("木片の飛散", ImVec2(120.0f, 28.0f))) {
            ApplyQuickPresetWood();
            SyncModelBuffersFromConfig();
        }

        ImGui::SameLine();

        // 小石を選んだ場合は小粒の散布用設定とモデルを反映する。
        if (ImGui::Button("小石の散り", ImVec2(120.0f, 28.0f))) {
            ApplyQuickPresetPebble();
            SyncModelBuffersFromConfig();
        }

        // プリズム破砕はコード上の雛形ではなく、敵用の保存プリセットを読み込む。
        if (ImGui::Button("プリズム破砕", ImVec2(120.0f, 28.0f))) {
            // 読込が成功した場合だけ、プリセットのファイル選択も同期する。
            if (Load(std::filesystem::path(kDebrisPresetDirectory) / "enemy/prism_slime/prism_crystal_shatter.json"))
                files_.SetDocument("enemy/prism_slime/prism_crystal_shatter.json");

        }
    }

    // モデル欄を開いた場合に、ランダム選択に使うモデルを最大四枠編集できる。
    if (ImGui::CollapsingHeader(ICON_FA_CUBE " 破片モデル", ImGuiTreeNodeFlags_DefaultOpen)) {
        DrawModelCombo("モデル 1", modelBuffer0_, modelList_);
        DrawModelCombo("モデル 2", modelBuffer1_, modelList_);
        DrawModelCombo("モデル 3", modelBuffer2_, modelList_);
        DrawModelCombo("モデル 4", modelBuffer3_, modelList_);
        ImGui::TextDisabled("空欄のモデル枠は使いません。複数入れるとランダムで混ざります。");
    }

    // 発生・速度の欄を開いた場合に、初回発生の位置・方向・速さの範囲を調整できる。
    if (ImGui::CollapsingHeader(ICON_FA_RANDOM " 発生と速度", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::DragInt("発生数", &config_.spawnCount, 1, 1, 256);
        ImGui::DragFloat3("発生オフセット", &config_.spawnOffset.x, 0.05f);
        ImGui::DragFloat3("発生範囲の半径 (XYZ)", &config_.spawnBoxHalfExtents.x, 0.05f, 0.0f, 50.0f);
        ImGui::DragFloat3("基準方向", &config_.baseDirection.x, 0.05f);
        ImGui::DragFloat("横方向の散らばり", &config_.horizontalSpread, 0.02f, 0.0f, 4.0f);
        ImGui::DragFloat("上方向 最小", &config_.verticalMin, 0.02f, -1.0f, 3.0f);
        ImGui::DragFloat("上方向 最大", &config_.verticalMax, 0.02f, -1.0f, 4.0f);
        ImGui::DragFloat("初速 最小", &config_.speedMin, 0.1f, 0.0f, 80.0f);
        ImGui::DragFloat("初速 最大", &config_.speedMax, 0.1f, 0.0f, 80.0f);
        ImGui::DragFloat("回転速度 最小", &config_.angularSpeedMin, 0.1f, 0.0f, 50.0f);
        ImGui::DragFloat("回転速度 最大", &config_.angularSpeedMax, 0.1f, 0.0f, 80.0f);
    }

    // 疑似物理欄を開いた場合に、飛散後の重力・空気抵抗・床での反応を調整できる。
    if (ImGui::CollapsingHeader(ICON_FA_WEIGHT_HANGING " 疑似物理", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::DragFloat("重力", &config_.gravity, 0.2f, -50.0f, 120.0f);
        ImGui::DragFloat("空気抵抗", &config_.airDrag, 0.005f, 0.0f, 4.0f);
        ImGui::Checkbox("地面で跳ねる", &config_.collideGround);
        ImGui::DragFloat("地面Y", &config_.groundY, 0.05f, -200.0f, 200.0f);
        ImGui::DragFloat("跳ね返り", &config_.restitution, 0.02f, 0.0f, 1.0f);
        ImGui::DragFloat("地面摩擦", &config_.friction, 0.02f, 0.0f, 1.0f);
    }

    // 見た目の欄を開いた場合に、各破片の大きさ、寿命、消え方と材質を調整できる。
    if (ImGui::CollapsingHeader(ICON_FA_PALETTE " 見た目と寿命", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::DragFloat("スケール 最小", &config_.scaleMin, 0.01f, 0.01f, 10.0f);
        ImGui::DragFloat("スケール 最大", &config_.scaleMax, 0.01f, 0.01f, 10.0f);
        ImGui::DragFloat("寿命 最小", &config_.lifetimeMin, 0.05f, 0.1f, 20.0f);
        ImGui::DragFloat("寿命 最大", &config_.lifetimeMax, 0.05f, 0.1f, 20.0f);
        ImGui::Checkbox("終盤で縮小して消す", &config_.shrinkOnFade);
        ImGui::DragFloat("縮小開始比率", &config_.fadeStartRatio, 0.01f, 0.0f, 0.98f);
        ImGui::ColorEdit4("色", &config_.color.x);
        DrawMaterialTypeCombo(config_.materialType);
        ImGui::DragFloat("粗さ", &config_.roughness, 0.01f, 0.0f, 1.0f);
        ImGui::DragFloat("金属度", &config_.metallic, 0.01f, 0.0f, 1.0f);
        ImGui::Checkbox("環境反射を使う", &config_.enableEnvMap);

        // 環境反射を使う場合だけ強度を表示し、無効時は入力値を保つ。
        if (config_.enableEnvMap) {
            ImGui::DragFloat("環境反射の強さ", &config_.envIntensity, 0.02f, 0.0f, 4.0f);
        }

        ImGui::DragFloat("発光", &config_.emissive, 0.05f, 0.0f, 20.0f);
    }

    // プレビュー欄を開いた場合に、再生時だけ使用する距離と再生方法を調整できる。
    if (ImGui::CollapsingHeader(ICON_FA_PLAY " プレビュー", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::DragFloat("カメラ前のプレビュー距離", &previewDistance_, 0.1f, 1.0f, 80.0f);
        ImGui::Checkbox("再生前に前回の破片を消す", &clearBeforePreview_);
        ImGui::Checkbox("ループ再生", &loopPreview_);

        // 繰り返しを有効にした場合だけ、発生間隔を入力できる。
        if (loopPreview_) {
            ImGui::DragFloat("ループ間隔", &loopInterval_, 0.05f, 0.2f, 10.0f);
        }

        // 単発再生ボタンで、現在のモデル入力を確定して破片を発生させる。
        if (ImGui::Button(ICON_FA_PLAY " 1回再生", ImVec2(ImGui::GetContentRegionAvail().x, 30.0f))) {
            Preview();
        }
    }

    // 保存後の登録名には拡張子を除いた相対パスを使い、階層の異なる同名素材を区別する。
    files_.Draw("3D破片JSONファイル", std::filesystem::path(kDebrisPresetDirectory).parent_path(),
        [this](const std::filesystem::path& path) { return Load(path); },
        [this](const std::filesystem::path& path, const std::string& name) { return Save(path, name); },
        [this] {
            config_ = DebrisEffectConfig{};
            SyncModelBuffersFromConfig();
        },
        [this](const std::filesystem::path& relative) {
            auto path = relative;
            const auto key = path.replace_extension().generic_u8string();
            DebrisEffectManager::GetInstance()->RegisterPreset(std::string(key.begin(), key.end()), config_);
        });
#endif
}

void DebrisEffectEditor::RefreshLists() {
    // モデル一覧と保存済みJSONを再取得し、外部で追加された素材も候補へ反映します。
    modelList_ = ModelManager::GetInstance()->GetAvailableModelNames();
    std::sort(modelList_.begin(), modelList_.end());

    DebrisEffectManager::GetInstance()->LoadAllPresets(kDebrisPresetDirectory);
}

bool DebrisEffectEditor::Save(const std::filesystem::path& path, const std::string& name) {
    SyncConfigFromModelBuffers();
    // 入力欄のモデル名を反映した上で別名保存用のコピーを作る。編集を続ける config_ の名前は保存先名へ変えない。
    auto saved = config_;
    saved.name = name;
    return DebrisEffectManager::GetInstance()->SaveConfig(path, saved);
}

bool DebrisEffectEditor::Load(const std::filesystem::path& path) {
    // 読込先を一時設定にし、失敗時は現在の設定もモデル入力欄も保持する。
    DebrisEffectConfig loaded;
    // 一時設定の読込に失敗した場合、編集中の状態を置き換えない。
    if (!DebrisEffectManager::GetInstance()->LoadConfig(path, loaded)) return false;
    config_ = std::move(loaded);
    SyncModelBuffersFromConfig();
    return true;
}

void DebrisEffectEditor::Preview() {
    // 必要なら前回の破片を消してから、現在の編集値を指定位置で一度再生します。
    SyncConfigFromModelBuffers();

    // 前回の破片を消す指定がある場合だけ、次の発生前に全消去する。
    if (clearBeforePreview_) {
        DebrisEffectManager::GetInstance()->Clear();
    }

    DebrisEffectManager::GetInstance()->SpawnFromConfig(config_, GetPreviewPosition());
}

engine::Vector3 DebrisEffectEditor::GetPreviewPosition() const {
    // 専用Stageが有効ならその中心を優先し、なければ現在カメラから位置を決めます。
    EffectPreviewStage* previewStage = EffectPreviewStage::GetInstance();

    // 専用ステージが有効なら、カメラの向きに依存しないステージのプレビュー点を返す。
    if (previewStage && previewStage->IsEnabled()) {
        return previewStage->GetPreviewPosition();
    }

    const engine::Camera* camera = CameraManager::GetInstance()->GetActiveCamera();

    // 有効なカメラがなければ、ワールド原点の上2単位を代用する。
    if (!camera) {
        return { 0.0f, 2.0f, 0.0f };
    }

    engine::Vector3 eye = camera->GetEye();
    engine::Vector3 target = camera->GetTargetPoint();
    engine::Vector3 forward = engine::Math::Normalize(target - eye);

    // 視点と注視点が重なるなど向きを作れなかった場合は、ワールドの+Zを使う。
    if (engine::Math::Length(forward) < 0.001f) {
        forward = { 0.0f, 0.0f, 1.0f };
    }

    return eye + forward * previewDistance_;
}

void DebrisEffectEditor::SyncModelBuffersFromConfig() {
    // JSONの可変長モデル一覧を、四つの編集欄へ安全に写します。
    std::array<std::array<char, 128>*, 4> buffers = {
        &modelBuffer0_, &modelBuffer1_, &modelBuffer2_, &modelBuffer3_
    };

    for (auto* buffer : buffers) {
        CopyToBuffer(*buffer, "");
    }

    for (size_t i = 0; i < config_.modelNames.size() && i < buffers.size(); ++i) {
        CopyToBuffer(*buffers[i], config_.modelNames[i]);
    }
}

void DebrisEffectEditor::SyncConfigFromModelBuffers() {
    // 編集中の入力バッファを確定したときだけ、保存対象の設定に反映します。
    config_.modelNames.clear();
    std::array<std::array<char, 128>*, 4> buffers = {
        &modelBuffer0_, &modelBuffer1_, &modelBuffer2_, &modelBuffer3_
    };

    for (const auto* buffer : buffers) {
        std::string modelName = GetBufferText(*buffer);

        // 空欄はモデルの抽選候補に入れない。
        if (!modelName.empty()) {
            config_.modelNames.push_back(modelName);
        }
    }

    // 全欄が空でも発生を試せるよう、保存データと最初の入力欄の両方に既定モデルを補う。
    if (config_.modelNames.empty()) {
        config_.modelNames.push_back("Primitives/cube");
        CopyToBuffer(modelBuffer0_, "Primitives/cube");
    }
}

void DebrisEffectEditor::ApplyQuickPresetRock() {
    // 岩の塊向けに大きめの破片と上方向の初速を設定します。
    config_ = DebrisEffectConfig{};
    config_.name = "shared/rock_burst";
    config_.modelNames = { "Primitives/cube", "Stages/block" };
    config_.spawnCount = 22;
    config_.spawnOffset = { 0.0f, 0.35f, 0.0f };
    config_.horizontalSpread = 1.2f;
    config_.verticalMin = 0.35f;
    config_.verticalMax = 1.05f;
    config_.speedMin = 8.0f;
    config_.speedMax = 18.0f;
    config_.scaleMin = 0.12f;
    config_.scaleMax = 0.38f;
    config_.lifetimeMin = 1.1f;
    config_.lifetimeMax = 1.9f;
    config_.gravity = 30.0f;
    config_.restitution = 0.38f;
    config_.friction = 0.72f;
    config_.color = { 0.62f, 0.56f, 0.49f, 1.0f };

}

void DebrisEffectEditor::ApplyQuickPresetWood() {
    // 木片向けに少数の破片と横への散り方を設定します。
    config_ = DebrisEffectConfig{};
    config_.name = "shared/wood_splinter_burst";
    config_.modelNames = { "Stages/block", "Primitives/cube" };
    config_.spawnCount = 16;
    config_.horizontalSpread = 0.9f;
    config_.verticalMin = 0.25f;
    config_.verticalMax = 0.85f;
    config_.speedMin = 6.0f;
    config_.speedMax = 14.0f;
    config_.scaleMin = 0.08f;
    config_.scaleMax = 0.28f;
    config_.lifetimeMin = 0.9f;
    config_.lifetimeMax = 1.5f;
    config_.gravity = 24.0f;
    config_.restitution = 0.25f;
    config_.friction = 0.82f;
    config_.color = { 0.55f, 0.34f, 0.18f, 1.0f };

}

void DebrisEffectEditor::ApplyQuickPresetPebble() {
    // 小石向けに小粒の破片を多めに散らす設定へ戻します。
    config_ = DebrisEffectConfig{};
    config_.name = "shared/small_pebble_scatter";
    config_.modelNames = { "Primitives/sphere", "Primitives/cube" };
    config_.spawnCount = 34;
    config_.horizontalSpread = 1.5f;
    config_.verticalMin = 0.1f;
    config_.verticalMax = 0.55f;
    config_.speedMin = 3.5f;
    config_.speedMax = 10.0f;
    config_.scaleMin = 0.05f;
    config_.scaleMax = 0.16f;
    config_.lifetimeMin = 0.8f;
    config_.lifetimeMax = 1.35f;
    config_.gravity = 22.0f;
    config_.restitution = 0.42f;
    config_.friction = 0.7f;
    config_.color = { 0.58f, 0.58f, 0.54f, 1.0f };

}

} // namespace engine
