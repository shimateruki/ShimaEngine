#include <cstdint>
#include "CameraManager.h"
#include <cmath>
#include <format>
#include "SceneManager.h"
#include "BaseScene.h"

namespace engine {

CameraManager* CameraManager::GetInstance() {
    static CameraManager sInstance;
    return &sInstance;
}

} // namespace engine

#ifdef USE_IMGUI
namespace engine {

CameraManager& CameraManager::GetRailPreviewManager() {
    static CameraManager sPreview;
    // レールプレビューが最初に描画されるまで、専用カメラの描画資源を作らない。
    if (!sPreview.mainCamera_) sPreview.Initialize();
    return sPreview;
}

} // namespace engine
#endif

namespace engine {

// メインカメラを作り直します。入力先の設定はこの後に行います。
void CameraManager::Initialize() {
    ResetCameraRegions();
    mainCamera_ = std::make_unique<engine::Camera>();
    mainCamera_->Initialize();
    activeCamera_ = nullptr;
    presentationPreviousActiveCamera_ = nullptr;
    mainCameraPresentationActive_ = false;
}

// メインカメラを演出に割り当てる。開始済みか、対象が無い場合は false。
bool CameraManager::BeginMainCameraPresentation() {
    // 演出状態が二重に保存されるのを防ぐため、未開始かつカメラが準備済みの場合だけ進める。
    if (!mainCamera_ || mainCameraPresentationActive_) {
        return false;
    }

    // 通常復帰に必要なカメラ選択と入力許可を、メインカメラを固定する前に保存します。
    presentationPreviousActiveCamera_ = activeCamera_;
    presentationPreviousInputEnabled_ = mainCamera_->IsInputEnabled();
    mainCameraPresentationActive_ = true;
    mainCamera_->SetInputEnabled(false);
    mainCamera_->SetFollowTarget(nullptr);
    mainCamera_->SetLockOnTarget(nullptr);
    mainCamera_->SetFollowMode(engine::Camera::FollowMode::kFixedPoint);
    activeCamera_ = mainCamera_.get();
    return true;
}

void CameraManager::PrepareMainCameraReturn(engine::Object3D* followTarget, const engine::Vector3& eye,
                                            const engine::Vector3& target) {
    // この管理が固定視点を保持している間だけ、復帰の構図と追従先を設定する。
    if (!mainCameraPresentationActive_ || !mainCamera_) {
        return;
    }

    // 視線方向だけを回転へ反映し、通常カメラの追従距離は変更しない。
    const engine::Vector3 direction = target - eye;
    const float horizontal = std::sqrt(direction.x * direction.x + direction.z * direction.z);
    const engine::Vector3 rotation = { std::atan2(-direction.y, horizontal),
                                       std::atan2(direction.x, direction.z), 0.0f };
    mainCamera_->SetEye(eye);
    mainCamera_->SetTarget(target);
    mainCamera_->SetRotation(rotation);
    // 演出終了直前の姿勢を先に渡し、その姿勢から通常追従への復帰を始めます。
    mainCamera_->SetFollowTarget(followTarget);
    mainCamera_->SetFollowMode(engine::Camera::FollowMode::kAimable);
}

// 復帰時に指定の距離・高さ・ピッチ角で三人称視点を即時確定する。
void CameraManager::SnapMainCameraReturn(float distance, float height, float pitch) {
    // メインカメラの演出が所有されている場合だけ、その視点を動かす。
    if (mainCameraPresentationActive_ && mainCamera_) {
        mainCamera_->SnapToThirdPerson(distance, height, pitch);
    }
}

void CameraManager::EndMainCameraPresentation() {
    // 演出が始まっていなければ、退避していないカメラや入力値を復元しない。
    if (!mainCameraPresentationActive_) {
        return;
    }
    // カメラが利用できる場合だけ、演出前の入力許可を適用する。
    if (mainCamera_) {
        mainCamera_->SetInputEnabled(presentationPreviousInputEnabled_);
    }
    // 演出が一時的に選んだカメラを解除し、演出前の選択を戻す。入力の許可も演出前の値を使う。
    activeCamera_ = presentationPreviousActiveCamera_;
    presentationPreviousActiveCamera_ = nullptr;
    mainCameraPresentationActive_ = false;
}

// 領域カメラの選択を行ってから描画用の視点と遮蔽透過データを進める。
void CameraManager::Update(float deltaTime) {
    // メインカメラが作られていない間は、視点と透過を評価できない。
    if (mainCamera_) {
        // シーンの領域を先に確定し、その構図でカメラを更新してから描画側の遮蔽用データを作る。
        const auto* scene = engine::SceneManager::GetInstance()->GetCurrentScene();
        // 現行シーンがあれば、追従対象とカメラ入力の状態を使って配置済みの領域を調べる。
        if (scene) {
            auto* subject = mainCamera_->GetFollowTarget();
            UpdateCameraRegions(scene->GetObjects(), subject, deltaTime,
                engine::SceneManager::GetInstance()->IsPlaying() && subject && mainCamera_->IsInputEnabled(),
                mainCamera_->ConsumeManualLookInput());
        // 現行シーンが無ければ、以前の領域設定を持ち越さない。
        } else ResetCameraRegions();
        mainCamera_->Update(deltaTime);
        UpdateVisibility(deltaTime);
    }
}

void CameraManager::SetInputManager(engine::InputManager* inputManager) {
    // メインカメラ生成後のみ、入力の借用参照を接続する。
    if (mainCamera_) {
        mainCamera_->SetInputManager(inputManager);
    }
}

// 演出は現在のアクティブカメラへ送ります。カメラがなければ要求を破棄します。
void CameraManager::PlayShake(float duration, float amplitude, float frequency, const engine::Vector3& axisWeight) {
    // 現在の描画に使うカメラがある場合だけ、画面揺れを開始する。
    if (engine::Camera* camera = GetActiveCamera()) {
        camera->StartShake(duration, amplitude, frequency, axisWeight);
    }
}

// アクティブカメラへ一時的な視野角変化を送る。amountRadians は縦画角の増減量。
void CameraManager::PlayFovPulse(float duration, float amountRadians, float attackRatio) {
    // 描画対象のカメラがある場合だけ、視野角演出を開始する。
    if (engine::Camera* camera = GetActiveCamera()) {
        camera->StartFovPulse(duration, amountRadians, attackRatio);
    }
}

void CameraManager::ClearPresentationLayers() {
    // カメラがある場合は、そのカメラの追加演出を解除する。
    if (engine::Camera* camera = GetActiveCamera()) {
        camera->ClearPresentationLayers();
    }
}

} // namespace engine


namespace {
std::string RegionIdentity(const engine::Object3D& object) {
    // 名前変更と同名カメラに影響されない。未保存Objectには一時IDを使う。
    return object.GetPersistentGuid().empty()
        ? std::to_string(reinterpret_cast<uintptr_t>(&object)) : object.GetPersistentGuid();
}
}

namespace engine {

// 配置カメラからワールド座標の視点と注視点を求める。構図を解決できない場合は false。
bool CameraManager::ResolveSceneCameraPose(const engine::Object3D& object,
    const std::vector<std::unique_ptr<engine::Object3D>>& objects, engine::Vector3& eye, engine::Vector3& target, bool requireTarget) {
    // カメラ型でない Object からは構図設定を読まない。
    if (!object.IsCameraObject()) return false;
    const auto& settings = object.GetSceneCameraSettings();
    auto find = [&](const std::string& name) -> const engine::Object3D* {
        // 対象名が未設定なら探索せず、参照を空にする。
        if (name.empty()) return nullptr;
        for (const auto& candidate : objects)
            // 同じ名前の有効なオブジェクトがあれば、一覧で最初のものを返す。
            if (candidate && candidate->GetName() == name) return candidate.get();
        return nullptr;
    };
    const auto* origin = &object;
    // 視点の起点がカメラ以外なら、設定名に対応するオブジェクトを必要とする。
    if (settings.eyeSource != SceneCameraEyeSource::kCameraObject) {
        origin = find(settings.eyeObjectName);
        // 指定された視点の起点が見つからなければ、構図の評価に失敗する。
        if (!origin) return false;
    }
    // 別の参照物に対する方向指定のときだけ、起点と参照先の両方を使う。
    if (settings.eyeSource == SceneCameraEyeSource::kSceneObjectRelativeToReference) {
        const auto* reference = find(settings.eyeReferenceObjectName);
        // 相対位置を求める基準が見つからなければ、構図を作れない。
        if (!reference) return false;
        eye = engine::Camera::ResolveRelativeEye(*origin, *reference, settings.eyeOffset);
    // 通常のカメラまたは追従起点では、親子階層を考慮した位置に視点補正を足す。
    } else {
        eye = (origin->GetParent() ? origin->GetWorldPosition() : origin->GetTranslate()) + settings.eyeOffset;
    }
    auto forward = engine::Math::TransformNormal({0,0,1}, origin->GetWorldMatrix());
    const float length = engine::Math::Length(forward);
    // 回転の前方向を単位長へ戻し、参照Objectの拡縮で forwardDistance が変わらないようにします。
    forward = length > 0.0001f ? forward * (1.0f / length) : engine::Vector3{0,0,1};
    // 固定点モードでは、保存した注視座標をそのまま使う。
    if (settings.targetMode == SceneCameraTargetMode::kFixedPoint) {
        target = settings.fixedTarget;
    // Object 注視では、指定した対象の位置に注視補正を足す。
    } else if (settings.targetMode == SceneCameraTargetMode::kSceneObject) {
        const auto* targetObject = find(settings.targetObjectName);
        // 対象必須の呼び出しでは候補から外し、対象が任意の場合だけ前方の仮の注視点へ切り替えます。
        if (!targetObject && requireTarget) return false;
        target = targetObject ? targetObject->GetWorldPosition() + settings.targetOffset
            : eye + forward * settings.forwardDistance + settings.targetOffset;
    // 前方注視では、起点の正規化した前方向へ指定距離を進める。
    } else {
        target = eye + forward * settings.forwardDistance + settings.targetOffset;
    }
    return engine::Math::Length(target - eye) > 0.001f;
}

// 領域の選択・タイマー・描画用の値を初期化する。透過フレームの連番は保持する。
void CameraManager::ResetCameraRegions() {
    const auto serial = visibilityFrame_.serial;
    visibilityFrame_ = {};
    visibilityFrame_.serial = serial;
    // 他の演出が開始済みなら、そちらのOverrideを終了しない。
    if (mainCamera_ && ownsRegionOverride_ && mainCamera_->GetOverrideRevision() == regionOverrideRevision_)
        mainCamera_->EndOverride(0.0f);
    // メインカメラが存在する場合は、領域が指定した投影値も初期化する。
    if (mainCamera_) mainCamera_->ClearRegionProjection();
    ownsRegionOverride_ = false;
    activeRegionId_.clear(); pendingRegionId_.clear(); activeRegionName_.clear();
    pendingRegionTime_ = manualRegionDelay_ = 0.0f;
    routeProgress_.clear();
    distanceOriginId_.clear();
    regionBarrierCenter_ = {}; regionBarrierParameters_ = {};
    regionStatus_ = "範囲カメラなし";
}

// 追従者の領域を選び、待機時間と復帰時間を経て視点・投影・透過パラメーターを適用する。
void CameraManager::UpdateCameraRegions(const std::vector<std::unique_ptr<engine::Object3D>>& objects,
    engine::Object3D* subject, float deltaTime, bool enabled, bool manualInput) {
    // メインカメラが無ければ構図の所有や投影を更新できない。
    if (!mainCamera_) return;
    // 区画外や演出中へ、直前の戦闘用設定を持ち越さない。
    regionBarrierCenter_ = {}; regionBarrierParameters_ = {};
    const float frameDeltaTime = std::clamp(deltaTime, 0.0f, 0.1f);
    auto& camera = *mainCamera_;
    if (ownsRegionOverride_ && camera.GetOverrideRevision() != regionOverrideRevision_) {
        // 所有権を失ったら演出を尊重し、保存していたObjectのIDだけを破棄する。
        ownsRegionOverride_ = false; activeRegionId_.clear(); activeRegionName_.clear();
        pendingRegionId_.clear(); pendingRegionTime_ = 0.0f;
    }
    // 自動選択が無効か追従者が無ければ、領域状態を捨てて今回の探索を止める。
    if (!enabled || !subject) {
        ResetCameraRegions();
        // 標的は存在するが別視点を表示している場合は、停止の理由をエディターに示す。
        if (subject && (mainCameraPresentationActive_ || activeCamera_ || camera.IsOverridden())) {
            regionStatus_ = "演出カメラを優先";
        }
        return;
    }
    auto exitRegion = [&](float duration) {
        // この領域が所有する上書きの再生中だけ、設定された復帰秒数で終了する。
        if (ownsRegionOverride_ && camera.IsOverridden()) camera.EndOverride(duration);
        activeRegionId_.clear(); activeRegionName_.clear();
    };
    // 自由視点で手動入力を受けたら、領域へ戻るまでの待機時間を更新する。
    if (manualInput && !camera.IsGuidedGameplay()) {
        manualRegionDelay_ = camera.GetVisibilitySettings().manualReturnDelay;
        // 領域による上書きを保持している場合は、直前の手動回転を残して通常視点へ移る。
        if (ownsRegionOverride_) {
            const auto manualRotation = camera.GetRotation();
            camera.ResumeManualView(); camera.SetRotation(manualRotation);
            camera.EndOverride(0.0f); camera.ClearRegionProjection();
            ownsRegionOverride_ = false;
        }
        activeRegionId_.clear(); activeRegionName_.clear(); pendingRegionId_.clear(); pendingRegionTime_ = 0.0f;
    // 手動入力の待機が更新されないフレームでは、残り秒数を減らす。
    } else manualRegionDelay_ = (std::max)(0.0f, manualRegionDelay_ - frameDeltaTime);

    // 固定演出や別カメラが動作中なら優先する。別の所有者の補間が残る間も領域を開始しない。
    if (mainCameraPresentationActive_ || activeCamera_ ||
        (!ownsRegionOverride_ && (camera.IsOverridden() || camera.GetOverrideWeight() > 0.0f))) {
        regionStatus_ = "演出カメラを優先"; return;
    }
    // ボス戦は配置済みの遠景より自動構図を優先する。上の演出優先判定は維持する。
    if (camera.IsBossFramingActive()) {
        // 領域カメラの上書き中なら、ボス構図へ0.6秒で譲る。
        if (ownsRegionOverride_ && camera.IsOverridden()) camera.EndOverride(.6f);
        // 領域の補間量が0に戻ったら、領域側の残りの設定も初期化する。
        if (ownsRegionOverride_ && camera.GetOverrideWeight() <= 0.0f) ResetCameraRegions();
        pendingRegionId_.clear(); pendingRegionTime_ = 0.0f;
        regionStatus_ = "ボス戦の自動構図を優先";
        return;
    }
    // 誘導モードはロックオン中も配置構図を保ち、自由視点だけ追従へ切り替えます。
    if (manualRegionDelay_ > 0.0f || camera.IsAimCameraRequested() || (camera.GetFollowMode() == engine::Camera::FollowMode::kLockOn && !camera.IsGuidedGameplay()) ||
        camera.GetFollowMode() == engine::Camera::FollowMode::kFirstPerson) {
        exitRegion(regionExitDuration_); pendingRegionId_.clear(); pendingRegionTime_ = 0.0f;
        // 手動で視点を変えた直後は、手動優先が理由になる。
        if (manualRegionDelay_ > 0.0f)
            regionStatus_ = "手動操作を優先";
        // 手動待機でなく照準が要求されている場合は、照準カメラ優先を表示する。
        else if (camera.IsAimCameraRequested())
            regionStatus_ = "照準カメラを優先";
        // 一人称で領域を離れる場合は、状態表示にも視点名を出す。
        else if (camera.GetFollowMode() == engine::Camera::FollowMode::kFirstPerson)
            regionStatus_ = "一人称視点を優先";
        // 残る終了条件は、誘導モード外でのロックオン。
        else
            regionStatus_ = "ロックオンを優先";
        return;
    }

    // 見た目の高さ保持と区画選択を揃える。別の対象を明示した呼び出しは実座標を使う。
    const auto regionPosition = camera.GetFollowTarget() == subject
        ? camera.UpdateFollowReferencePosition() : subject->GetWorldPosition();
    // 従来領域は一つを選び、距離指定の候補だけを別に集めて優先度順に合成する。
    struct Candidate {
        const engine::Object3D* object = nullptr;
        std::string id;
        engine::Vector3 eye{}, target{}, lens{};
        float weight = 1.0f;
    };
    Candidate base;
    std::vector<Candidate> approaches;
    for (const auto& object : objects) {
        // 非表示、カメラ以外、自動適用が無効な領域は対象外。
        if (!object || !object->IsCameraObject() || !object->GetIsVisible()) continue;
        const auto& settings = object->GetSceneCameraSettings();
        const auto& region = settings.region;
        if (!settings.enabled || !region.enabled) continue;
        Candidate shot;
        shot.object = object.get();
        shot.id = RegionIdentity(*object);
        const bool spatial = camera.IsGuidedGameplay() && region.distanceBlendEnabled;
        if (spatial) {
            // 手前の帯に入るまで姿勢を解決しない。境界上はすでに100%になる。
            shot.weight = region.ApproachWeight(regionPosition);
            if (shot.weight <= 0.0f) continue;
        } else {
            // 従来領域は内部と退出余白だけを使い、同順位は現行ショット、次に固定IDを優先する。
            if (!region.Contains(regionPosition, shot.id == activeRegionId_)) continue;
            if (base.object) {
                const std::int32_t priority = base.object->GetSceneCameraSettings().region.priority;
                if (region.priority < priority || (region.priority == priority && shot.id != activeRegionId_ &&
                    (base.id == activeRegionId_ || shot.id >= base.id))) continue;
            }
        }
        // 対象を解決できないショットで、既に選んだ有効な構図を隠さない。
        if (!ResolveSceneCameraPose(*object, objects, shot.eye, shot.target, true)) continue;
        shot.lens = {settings.fovY, settings.nearClip, settings.farClip};
        if (spatial) approaches.push_back(std::move(shot));
        else base = std::move(shot);
    }

    // 同順位では距離指定を通常領域の上に重ねる。距離指定同士の順序は往路・復路で共通。
    const auto priority = [](const Candidate& shot) { return shot.object->GetSceneCameraSettings().region.priority; };
    if (base.object) std::erase_if(approaches, [&](const Candidate& shot) { return priority(shot) < priority(base); });
    std::sort(approaches.begin(), approaches.end(), [&](const Candidate& a, const Candidate& b) {
        return priority(a) != priority(b) ? priority(a) < priority(b) : a.id > b.id;
    });
    const bool distanceMode = !approaches.empty();
    const Candidate& primary = distanceMode ? approaches.back() : base;
    const auto* best = primary.object;
    const auto& bestId = primary.id;

    // 距離帯の両側で、道の進行に沿うショットもそれぞれ本来の経路上の姿勢を使う。
    for (auto& [id, state] : routeProgress_) state.sampled = false;
    auto sampleRoute = [&](Candidate& shot) {
        // 経路未設定や自由視点では、解決済みの単独ショットをそのまま使う。
        if (!shot.object || !camera.IsGuidedGameplay()) return;
        const auto& route = shot.object->GetSceneCameraSettings().region;
        if (!route.routeEnabled) return;
        const auto axis = route.pathEnd - route.pathStart;
        const float lengthSquared = axis.x * axis.x + axis.z * axis.z;
        // 水平距離がない経路には進行方向がない。
        if (lengthSquared <= .01f) return;
        const auto end = std::find_if(objects.begin(), objects.end(), [&](const auto& obj) {
            return obj && obj.get() != shot.object && obj->IsCameraObject() && obj->GetPersistentGuid() == route.endCameraGuid;
        });
        engine::Vector3 endEye{}, endTarget{};
        // 終点の削除・無効化・参照切れでは単体の構図に戻す。
        if (end == objects.end() || !(*end)->GetSceneCameraSettings().enabled ||
            !ResolveSceneCameraPose(**end, objects, endEye, endTarget, true)) return;
        const float length = std::sqrt(lengthSquared);
        const auto delta = subject->GetWorldPosition() - route.pathStart;
        const float progress = std::clamp((delta.x * axis.x + delta.z * axis.z) / lengthSquared, 0.0f, 1.0f);
        auto& state = routeProgress_[shot.id];
        // 新しく入った経路だけ現在位置から始め、継続中は従来の余白・先読み・平滑化を使う。
        if (state.position < 0.0f) state.position = progress;
        state.sampled = true;
        const float slack = camera.GetGuidedDeadZoneWidth() * engine::Math::Length(shot.eye - shot.target) * std::tan(shot.lens.x * .5f) / length;
        const float goal = std::clamp(state.position, (std::max)(0.0f, progress - slack), (std::min)(1.0f, progress + slack));
        state.position += (goal - state.position) * (1.0f - std::exp(-camera.GetGuidedFramingResponse() * frameDeltaTime));
        const float look = std::clamp(state.position + camera.GetGuidedLookAhead() / length, 0.0f, 1.0f);
        shot.eye = shot.eye + (endEye - shot.eye) * state.position;
        shot.target = shot.target + (endTarget - shot.target) * look;
        shot.lens.x += ((*end)->GetSceneCameraSettings().fovY - shot.lens.x) * state.position;
    };
    sampleRoute(base);
    auto bestEye = base.eye;
    auto bestTarget = base.target;
    auto lens = base.lens;
    float distanceWeight = base.object ? 1.0f : 0.0f;
    const SceneCameraRegionSettings* barrier = base.object ? &base.object->GetSceneCameraSettings().region : nullptr;
    float baseContribution = distanceWeight;
    float barrierWeight = barrier && barrier->clearForegroundBarriers ? 1.0f : 0.0f;
    for (auto& shot : approaches) {
        // 描画側が参照する一つのバリアには最も寄与する領域を使い、距離境界で透過量を飛ばさない。
        const auto& region = shot.object->GetSceneCameraSettings().region;
        baseContribution *= 1.0f - shot.weight;
        barrierWeight *= 1.0f - shot.weight;
        if (region.clearForegroundBarriers && shot.weight >= barrierWeight) {
            barrier = &region;
            barrierWeight = shot.weight;
        }
        // 下の構図を残す割合は1-w。通常追従が残る場合はCameraへ渡す最終重みと分けて正規化する。
        sampleRoute(shot);
        distanceWeight = shot.weight + (1.0f - shot.weight) * distanceWeight;
        const float mix = shot.weight / distanceWeight;
        bestEye = bestEye + (shot.eye - bestEye) * mix;
        bestTarget = bestTarget + (shot.target - bestTarget) * mix;
        lens = lens + (shot.lens - lens) * mix;
    }
    std::erase_if(routeProgress_, [](const auto& entry) { return !entry.second.sampled; });
    // 距離帯の出入りは位置だけで確定する。時間待ちを重ねると停止・逆走時に同じ構図へ戻れない。
    const bool spatialSwitch = distanceMode || (ownsRegionOverride_ && camera.UsesRegionDistanceWeight());
    // 通常領域へ戻ったら、次の進入でその時の追従遅れを取り直す。
    if (!distanceMode || !ownsRegionOverride_) distanceOriginId_.clear();
    // 候補が切り替わったら、前候補で蓄積した切替待ちを引き継がない。
    if (bestId != pendingRegionId_) { pendingRegionId_ = bestId; pendingRegionTime_ = 0.0f; }
    // 同じ候補に留まった時間だけで切替を判定し、境界をかすめた瞬間の視点変更を抑えます。
    pendingRegionTime_ += frameDeltaTime;
    const float delay = best ? best->GetSceneCameraSettings().region.activationDelay : 0.2f;
    // 距離帯はそのフレームで、従来領域同士は候補が必要秒数だけ続いてから切り替える。
    if (bestId != activeRegionId_ && (spatialSwitch || pendingRegionTime_ >= delay)) {
        // 新しい候補がある場合は、その構図、補間時間、追従方式で上書きを開始する。
        if (best) {
            const auto& settings = best->GetSceneCameraSettings();
            engine::Camera::CameraOverrideParams params;
            params.duration = spatialSwitch ? 0.0f : settings.blendInDuration;
            params.easing = static_cast<engine::Camera::OverrideEasing>(settings.easing);
            params.fixedEyePos = bestEye; params.fixedTargetPos = bestTarget;
            params.trackTargetX = params.trackTargetZ = false;
            // 自機への追従だけは、通常カメラと同じジャンプ高さの保持を使う。
            params.trackTargetY = settings.targetMode == SceneCameraTargetMode::kSceneObject &&
                settings.targetObjectName == subject->GetName();
            params.trackEyeY = settings.eyeSource != SceneCameraEyeSource::kCameraObject &&
                settings.eyeObjectName == subject->GetName();
            params.eyeFollowMode = static_cast<engine::Camera::OverrideFollowMode>(settings.eyeFollowMode);
            params.eyeFollowResponse = settings.eyeFollowResponse;
            params.targetFollowMode = static_cast<engine::Camera::OverrideFollowMode>(settings.targetFollowMode);
            params.targetFollowResponse = settings.targetFollowResponse;
            const bool captureOrigin = distanceMode && ownsRegionOverride_ && base.object && base.id == activeRegionId_;
            const auto previousOffset = camera.StartRegionOverride(params);
            // スムーズ追従の遅れを境界で急に消さず、離れていく構図の寄与率と一緒に減らす。
            if (captureOrigin) {
                distanceOriginId_ = base.id;
                distanceOriginOffset_ = previousOffset;
            }
            regionOverrideRevision_ = camera.GetOverrideRevision(); ownsRegionOverride_ = true;
            activeRegionId_ = bestId; activeRegionName_ = best->GetName();
        // 距離帯の外端は通常視点に到達済み。時間指定の領域だけ退出時間を使う。
        } else exitRegion(spatialSwitch ? 0.0f : regionExitDuration_);
    }
    // 同じ領域の上書きを保持している間にだけ、移動する視点・投影・バリア設定を更新する。
    if (best && bestId == activeRegionId_ && ownsRegionOverride_) {
        // 描画時にカメラ全体の重みを掛けるため、ここでは混合した領域内の寄与率を渡す。
        if (barrierWeight > 0.0f) {
            const auto& region = *barrier;
            regionBarrierCenter_ = {region.center.x, region.center.y, region.center.z, barrierWeight / distanceWeight};
            // 正の境界幅は旧シェーダーと共通の値。格子を残す領域だけ、負値でその濃さを渡します。
            const float barrierEdgeParameter = region.barrierLatticeOpacity > 0.0f
                ? -region.barrierLatticeOpacity : 1.0f;
            regionBarrierParameters_ = {region.barrierFloorHeight, region.barrierEdgeHeight,
                                        region.barrierOpacity, barrierEdgeParameter};
        }
        // 同じ入口へ逆走したときも同じ割合で元の表示姿勢を復元する。他の出口へは持ち越さない。
        if (distanceMode && baseContribution > 0.0f && base.id == distanceOriginId_) {
            const float share = baseContribution / distanceWeight;
            bestEye = bestEye + distanceOriginOffset_.eye * share;
            bestTarget = bestTarget + distanceOriginOffset_.target * share;
            lens = lens + distanceOriginOffset_.projection * share;
        }
        regionExitDuration_ = best->GetSceneCameraSettings().blendOutDuration;
        camera.SetRegionDistanceWeight(distanceMode ? distanceWeight : -1.0f);
        camera.UpdateRegionPose(bestEye, bestTarget);
        camera.SetRegionProjection(lens.x, lens.y, lens.z, subject,
            best->GetSceneCameraSettings().region.keepSubjectInFrame);
    }
    if (ownsRegionOverride_ && !camera.IsOverridden() && camera.GetOverrideWeight() <= 0.0f) {
        // 復帰ブレンド中は射影設定を保持し、Overrideの影響が消えてから元の射影へ戻します。
        camera.ClearRegionProjection(); ownsRegionOverride_ = false;
    }
    // 判定済みの候補・時刻を表示に使い、エディター側では範囲判定をやり直さない。
    // 候補が現在の領域と異なる間は、次の切替までの残り時間を表示する。
    if (bestId != activeRegionId_) {
        const std::string from = activeRegionName_.empty() ? "通常追従" : activeRegionName_;
        const std::string to = best ? best->GetName() : "通常追従";
        const float remainingSeconds = (std::max)(0.0f, delay - pendingRegionTime_);
        regionStatus_ = std::format("{} → {}  |  切替まで {:.2f} 秒", from, to, remainingSeconds);
    // 以前の領域の上書きが終了し、復帰補間だけが残っている場合は通常への移行を表示する。
    } else if (ownsRegionOverride_ && !camera.IsOverridden()) {
        regionStatus_ = "通常追従へブレンド中";
    // 有効な領域名があれば、上書きの混合率に応じて適用中か切替中かを出す。
    } else if (distanceMode) {
        // 表示には通常追従を含む合計でなく、選択した設置カメラ自体の割合を使う。
        regionStatus_ = std::format("{} | 距離補間 {:.0f}%", activeRegionName_, primary.weight * 100.0f);
    } else if (!activeRegionName_.empty()) {
        regionStatus_ = (camera.GetOverrideWeight() < 1.0f ? "ブレンド中 → " : "適用中: ") + activeRegionName_;
    // 候補と適用領域がどちらも空の通常状態では、範囲外として表示する。
    } else {
        regionStatus_ = "通常追従 / 範囲外";
    }
}

// 本編の追従者を遮るオブジェクト用に、今回の画面へ渡す透過データを準備する。
void CameraManager::UpdateVisibility(float deltaTime) {
    ++visibilityFrame_.serial;
    visibilityFrame_.enabled = false;
    visibilityFrame_.parameters = {};
    visibilityFrame_.foregroundBarrierCenter = {};
    visibilityFrame_.foregroundBarrierParameters = {};
    auto* camera = GetActiveCamera();
    // プレイ中のメインカメラだけで使う。カット中や別ビューでは無効のまま返す。
    if (!camera || camera != mainCamera_.get() || mainCameraPresentationActive_ ||
        !engine::SceneManager::GetInstance()->IsPlaying()) return;
    auto* subject = camera->GetFollowTarget();
    const auto& settings = camera->GetVisibilitySettings();
    // 追従対象が無い、遮蔽設定が無効、別演出の上書き中、または一人称の場合は必要な透過円を作らない。
    if (!subject || !settings.enabled || (camera->IsOverridden() && !ownsRegionOverride_) || camera->GetFollowMode() == engine::Camera::FollowMode::kFirstPerson) return;
    // 物理境界の中心を使い、巨大なaimHeightや装飾のサイズに透過円を引きずらせない。
    const engine::Aabb bounds = subject->GetAabb();
    const auto extent = bounds.max - bounds.min;
    const bool validBounds = extent.y > 0.01f && extent.y < 100.0f;
    const auto center = validBounds ? (bounds.min + bounds.max) * 0.5f
        : subject->GetWorldPosition() + engine::Vector3{0, 0.8f, 0};
    const float radius = (std::max)(settings.radius, validBounds ? extent.y * 0.65f : 0.8f);
    visibilityFrame_.centerRadius = {center.x, center.y, center.z, radius};
    // 誘導視点では壁の形を残し、深度で隠れた自機を別パスのシルエットで示す。
    // 自由視点で領域構図に出入りするときも、カメラの補間に合わせて間引きを切り替える。
    const float regionWeight = ownsRegionOverride_ ? camera->GetOverrideWeight() : 0.0f;
    const float cutawayWeight = camera->IsGuidedGameplay() ? 0.0f : 1.0f - regionWeight;
    visibilityFrame_.parameters = {cutawayWeight * (1.0f - settings.minimumOpacity), settings.feather,
        validBounds ? bounds.min.y : subject->GetWorldPosition().y,
        validBounds ? (std::max)(0.15f, (std::max)(extent.x, extent.z) * 0.5f) : 0.3f};
    visibilityFrame_.deltaTime = std::isfinite(deltaTime) ? std::clamp(deltaTime, 0.0f, 0.1f) : 0.0f;
    visibilityFrame_.foregroundBarrierCenter = regionBarrierCenter_;
    // カメラの切替量に応じて手前バリアの透過を弱め、領域境界で突然切り替わらないようにします。
    visibilityFrame_.foregroundBarrierCenter.w *= camera->GetOverrideWeight();
    visibilityFrame_.foregroundBarrierParameters = regionBarrierParameters_;
    visibilityFrame_.enabled = true;
}

// 遮蔽物の型・親階層・明示設定から、透過の対象にできるかを返す。
bool CameraManager::CanFadeObject(const engine::Object3D* object, const engine::Camera* camera) const {
    // 今フレーム用の透過情報と描画対象が揃い、一覧が有効なメインビューでのみ判定する。
    if (!visibilityFrame_.enabled || !object || camera != mainCamera_.get() ||
        (activeCamera_ && activeCamera_ != camera)) return false;
    // 一般地形も専用バリアも透過しない構図では、各モデルの親階層と境界の判定を省く。
    if (visibilityFrame_.parameters.x <= 0.0f && visibilityFrame_.foregroundBarrierCenter.w <= 0.0f) return false;
    const bool explicitlyFade = object->GetCameraOcclusionMode() == engine::Object3D::CameraOcclusionMode::kFade;
    bool automatic = true;
    for (const auto* current = object; current; current = current->GetParent()) {
        const auto kind = current->GetClassName();
        // 自機と明示的な透過禁止は常に維持する。敵本体の透過はボス戦の視界確保時だけ許可する。
        if (current == camera->GetFollowTarget() || kind == "Player" || kind == "Item" || kind == "Camera" ||
            (current == object && kind == "Enemy" && !camera->IsBossFramingActive()) ||
            current->GetCameraOcclusionMode() == engine::Object3D::CameraOcclusionMode::kKeepVisible) return false;
        // 演出物と敵の装飾は自動透過から除く。ボス構図以外では、親階層に敵がいる場合も除く。
        if (kind == "Effect" || kind == "EnemyVisualPart" || (!camera->IsBossFramingActive() && kind == "Enemy")) automatic = false;
    }
    return explicitlyFade || automatic;
}

} // namespace engine
