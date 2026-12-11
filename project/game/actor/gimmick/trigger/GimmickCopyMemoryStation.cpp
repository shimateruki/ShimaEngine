#define NOMINMAX
#include "engine/graphics/3d/material/MaterialType.h"
#include <cstdint>
#include "GimmickCopyMemoryStation.h"
#include "Easing.h"
#include <numbers>
#include "ObjectPropertyDefinition.h"
#include "game/system/scene/SceneGameplayAccess.h"

#include "CollisionConfig.h"
#include "BaseScene.h"
#include "Player.h"
#include "game/actor/player/copy/PlayerCopyTypeCatalog.h"
#include "SceneManager.h"
#include "VfxSequencer.h"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace {
// 3つの見本の間に十分な選択余白を作り、意図しない能力の取得を防ぎます。
constexpr std::array<engine::Vector3, 3> kCoreLocalPositions = {
    engine::Vector3{-2.45f, 1.80f, -0.32f},
    engine::Vector3{0.00f, 1.80f, 0.64f},
    engine::Vector3{2.45f, 1.80f, -0.32f},
};

constexpr std::array<engine::Vector3, 4> kFourCoreLocalPositions = {
    engine::Vector3{-3.675f, 1.80f, -0.32f},
    engine::Vector3{-1.225f, 1.80f, 0.64f},
    engine::Vector3{1.225f, 1.80f, 0.64f},
    engine::Vector3{3.675f, 1.80f, -0.32f},
};

constexpr float kCoreVisualScale = 0.92f;
constexpr float kSelectionCooldown = 0.28f;
constexpr float kPulseDuration = 0.85f;

constexpr const char* kActivationCue = "shared/copy_memory_station_activate_cue";
} // namespace

// 台座の検知範囲を設定し、コアと光を表示用に確保してから編集項目を登録する。
void GimmickCopyMemoryStation::Initialize(engine::Object3DCommon* common, const std::string& modelName) {
    BaseGimmick::Initialize(common, modelName);

    // 台座だけをシーンへ登録し、能力見本は内部の描画物として再利用します。
    SetClassName("Gimmick");
    SetGimmickType("CopyMemoryStation");
    SetName("Gimmick_CopyMemoryStation");
    SetIsVisible(true);
    SetStatic(false);
    SetCastShadow(true);
    SetColor({1.0f, 1.0f, 1.0f, 1.0f});
    SetMaterialType(engine::MaterialType::kStandard);
    SetEmissive(0.50f);
    SetEnableEnvMap(true);
    SetEnvIntensity(0.35f);
    SetMetallic(0.18f);
    SetRoughness(0.34f);
    SetCollisionAttribute(engine::collisionCategories::Get("trigger"));
    SetCollisionMask(engine::collisionCategories::Get("player"));

    // 台座の接触を拾う箱だけを作り、どの見本を取得するかは FindTouchedCore() で個別に調べます。
    engine::Object3D::ColliderConfig collider;
    collider.type = engine::ColliderType::kObb;
    collider.center = {0.0f, 0.95f, 0.0f};
    collider.size = {3.1f, 1.6f, 1.85f};
    SetColliderConfig(collider);

    // 保存値を持たない状態なら、コアの既定設定を書けるように作成する。
    if (!GetParameters().has_value()) {
        ResetParameters();
    }

    SetParameter(&engine::EntityParameter::gimmickType, "CopyMemoryStation");
    SetParameter(&engine::EntityParameter::copyMemoryTypeA, "FireSlime");
    SetParameter(&engine::EntityParameter::copyMemoryTypeB, {});
    SetParameter(&engine::EntityParameter::copyMemoryTypeC, {});
    SetParameter(&engine::EntityParameter::copyMemoryTypeD, {});
    SetParameter(&engine::EntityParameter::copyMemoryActivationRadius, 0.9f);
    SetParameter(&engine::EntityParameter::copyMemoryUnlimitedDuration, true);
    SetParameter(&engine::EntityParameter::startActive, true);

    // 各コアを描画専用に生成し、コライダーは台座側のものだけ使います。
    for (size_t index = 0; index < kCoreCount; ++index) {
        coreVisuals_[index] = std::make_unique<engine::Object3D>();
        coreVisuals_[index]->Initialize(common);
        coreVisuals_[index]->SetName("CopyMemoryStation_Core_" + std::to_string(index + 1));
        coreVisuals_[index]->SetClassName("Object");
        coreVisuals_[index]->SetColliderType(engine::ColliderType::kNone);
        coreVisuals_[index]->SetCollisionAttribute(0);
        coreVisuals_[index]->SetCollisionMask(0);
        // コアは特殊材質パスに登録しないため、通常のPBRで能力の見本を描く。
        coreVisuals_[index]->SetMaterialType(engine::MaterialType::kStandard);

        // 通常のステージ照明を使い、暗い影に沈まず能力色を読める状態にします。
        coreVisuals_[index]->SetSelectedLighting(2);
        coreVisuals_[index]->SetEnableLighting(true);
        coreVisuals_[index]->SetEnableEnvMap(true);
        coreVisuals_[index]->SetEnvIntensity(0.55f);
        coreVisuals_[index]->SetCastShadow(true);
        coreVisuals_[index]->SetMetallic(0.0f);
        coreVisuals_[index]->SetRoughness(0.46f);
        coreVisuals_[index]->SetEmissive(0.65f);
        coreVisuals_[index]->SetIsVisible(false);
        displayedTypes_[index].clear();

        // 各枠に三つの光点と一つの輪を確保し、取得のたびに表示物を増やさず使い回す。
        for (size_t part = 0; part < 4; ++part) {
            auto& effect = effects_[index * 4 + part];
            effect = std::make_unique<engine::Object3D>();
            effect->Initialize(common);
            effect->SetModel(part == 3 ? "Gimmicks/copy_essence_halo" : "Gimmicks/copy_essence_spark");
            effect->SetColliderType(engine::ColliderType::kNone);
            effect->SetCollisionAttribute(0);
            effect->SetCollisionMask(0);
            effect->SetEnableLighting(false);
            effect->SetEnableEnvMap(false);
            effect->SetCastShadow(false);
            effect->SetBlendMode(engine::BlendMode::kAdd);
            effect->SetEmissive(1.0f);
            effect->SetIsVisible(false);
        }
    }

    UpdateCoreVisuals(0.0f);

    // 台座に置く能力と、触れられる範囲や浮遊・発光の値をInspectorの入力に結び付ける。
    using Self = GimmickCopyMemoryStation;
    engine::ObjectPropertyDefinition<Self> properties(*this, kTypeId, "コピー記憶台",
        "操作キー不要で、浮いている能力エッセンスへ触れると変身します。");
    using Parameter = engine::Object3D::EntityParameter;

    // 旧4枠は読むだけなら保持し、ユーザーが能力を選び直した時だけ単体へ変更します。
    properties.Accessor<std::string>("コピー能力", "copyMemoryTypeA", "param.copyMemoryTypeA",
        [](const Self& object) { return object.GetParameters() ? object.GetParameters()->copyMemoryTypeA : std::string(); },
        [](Self& object, const std::string& value) {
            // 古い配置でparamが未作成の場合でも、選んだ能力を書き込めるようにする。
            if (!object.GetParameters()) object.ResetParameters();
            object.SetParameter(&engine::EntityParameter::copyMemoryTypeA, value);
            object.SetParameter(&engine::EntityParameter::copyMemoryTypeB, {});
            object.SetParameter(&engine::EntityParameter::copyMemoryTypeC, {});
            object.SetParameter(&engine::EntityParameter::copyMemoryTypeD, {});
        }, 0, 0, nullptr, {"なし", "ピンクスライム", "炎スライム", "雷スライム", "風スライム", "ボムスライム"},
        {.values = {"", "Slime", "FireSlime", "ThunderSlime", "WindSlime", "Bomber"},
         .help = +[](const Self& object) -> std::string {
             return object.GetParameters() && (!object.GetParameters()->copyMemoryTypeB.empty() || !object.GetParameters()->copyMemoryTypeC.empty() || !object.GetParameters()->copyMemoryTypeD.empty())
                 ? "旧式の複数台設定です。能力を選び直した時だけ一台へ変更します。" : "";
         },
         .displayValue = +[](const Self& object) -> nlohmann::json {
             // paramがない場合は、編集欄に現在の能力名を表示しない。
             if (!object.GetParameters()) return "";
             const auto& p = *object.GetParameters();
             // 旧複数枠では最初に設定された枠の能力名を表示する。
             if (!p.copyMemoryTypeA.empty()) {
                 return p.copyMemoryTypeA;
             }
             if (!p.copyMemoryTypeB.empty()) {
                 return p.copyMemoryTypeB;
             }
             if (!p.copyMemoryTypeC.empty()) {
                 return p.copyMemoryTypeC;
             }
             return p.copyMemoryTypeD;
         }});
    properties.Parameter("コア接触半径", "copyMemoryActivationRadius", &Parameter::copyMemoryActivationRadius, 0.35f, 1.4f);
    properties.Parameter("能力エッセンスの大きさ", "copyMemoryEssenceScale", &Parameter::copyMemoryEssenceScale, 0.25f, 2.0f);
    properties.Parameter("能力エッセンスの浮遊幅", "copyMemoryHoverAmount", &Parameter::copyMemoryHoverAmount, 0.0f, 0.35f,
        nullptr, {}, {.speed = 0.005f});
    properties.Parameter("能力エッセンスの発光", "copyMemoryGlow", &Parameter::copyMemoryGlow, 0.0f, 2.0f);
    properties.Parameter("時間制限なし", "copyMemoryUnlimitedDuration", &Parameter::copyMemoryUnlimitedDuration);
    properties.Parameter("開始時に有効", "startActive", &Parameter::startActive);
}

void GimmickCopyMemoryStation::Update(float deltaTime) {
    // 接触が途切れた時に選択ラッチを外し、再入場で同じ能力を選び直せます。
    engine::SceneManager* sceneManager = engine::SceneManager::GetInstance();
    const bool isPlaying = sceneManager && sceneManager->IsPlaying();

    // プレイ中にだけ、取得できる状態と接触継続を更新する。
    if (isPlaying) {
        // 最初のプレイ更新で、開始時の有効設定と初期の接触状態を反映する。
        if (!initializedForPlay_) {
            BeginPlayState();
        }

        selectionCooldown_ = (std::max)(0.0f, selectionCooldown_ - (std::max)(0.0f, deltaTime));

        // 直前の衝突走査で台座との接触がなければ、次の入場で取得できるようラッチを解除する。
        if (!collisionObserved_) {
            latchedCore_ = -1;
        }

        collisionObserved_ = false;
    // 編集中は取得履歴を消し、初期の有効設定で見本を表示する。
    } else {
        ResetEditorState();
    }

    // 台座を更新してから、台座の座標を基準にコアと光の位置を決める。
    BaseGimmick::Update(deltaTime);
    UpdateCoreVisuals(deltaTime);
}

void GimmickCopyMemoryStation::Draw(ID3D12Resource* pointLightResource, ID3D12Resource* spotLightResource) {
    // 台座が隠れている間は子の見本や演出だけが浮かないよう描画を止めます。
    BaseGimmick::Draw(pointLightResource, spotLightResource);

    // 台座を表示しない場合は、子のコアと光も描画しない。
    if (!GetIsVisible()) {
        return;
    }

    for (const std::unique_ptr<engine::Object3D>& core : coreVisuals_) {
        // 生成済みで表示状態のコアだけを描画する。
        if (core && core->GetIsVisible()) {
            core->Draw(pointLightResource, spotLightResource);
        }
    }

    for (const auto& effect : effects_) {
        // 生成済みで表示状態の光点と輪だけを描画する。
        if (effect && effect->GetIsVisible())
            effect->Draw(pointLightResource, spotLightResource);
    }
}

bool GimmickCopyMemoryStation::OnCollision(engine::Object3D* other) {
    // コアごとの接触を調べ、同じ接触が続く間の連続取得を防ぎます。
    auto* player = dynamic_cast<Player*>(other);
    engine::SceneManager* sceneManager = engine::SceneManager::GetInstance();

    // プレイ中に有効な台座とプレイヤーが接触した場合にだけ、コアの選択へ進む。
    if (!player || !sceneManager || !sceneManager->IsPlaying() || !runtimeEnabled_) {
        return false;
    }

    collisionObserved_ = true;
    const std::int32_t touchedCore = FindTouchedCore(player->GetWorldPosition());

    // 台座の判定内でもコアに近くなければ、前回のコアへの接触を解除する。
    if (touchedCore < 0) {
        latchedCore_ = -1;
        return false;
    }

    // 再取得待ちが終わり、前回の接触を続けているコアと違う場合にだけ取得する。
    if (selectionCooldown_ <= 0.0f && touchedCore != latchedCore_) {
        ActivateCore(*player, static_cast<size_t>(touchedCore));
    }

    return false;
}

void GimmickCopyMemoryStation::OnTrigger() {
    // 単発トリガーは台座を有効化するイベントへ変換します。
    OnSwitchEvent(true);
}

void GimmickCopyMemoryStation::OnSwitchEvent(bool active) {
    // 無効化時は直前に触れていたコアと取得パルスを消します。
    runtimeEnabled_ = active;

    // 台座の選択を無効にする場合にだけ、接触状態と発生中の取得パルスを破棄する。
    if (!active) {
        latchedCore_ = -1;
        collisionObserved_ = false;
        corePulseTimers_.fill(0.0f);
    }
}

std::unique_ptr<engine::Object3D> GimmickCopyMemoryStation::Clone() const {
    // 内部見本は初期化で作り直し、設定された能力種別だけコピーします。
    auto clone = std::make_unique<GimmickCopyMemoryStation>();
    assert(GetObjectCommon() != nullptr);
    clone->Initialize(GetObjectCommon(), GetModelName());
    clone->CopyFrom(this);
    return clone;
}

GimmickCopyMemoryStation::Settings GimmickCopyMemoryStation::ReadSettings() const {
    // ステーション固有の保存値を読み、未設定項目は既定値で補う。
    Settings settings;
    // paramがない場合は、保存値を読まず記憶台用の既定設定を返す。
    if (!GetParameters())
        return settings;
    settings.types = {GetParameters()->copyMemoryTypeA, GetParameters()->copyMemoryTypeB,
                      GetParameters()->copyMemoryTypeC, GetParameters()->copyMemoryTypeD};
    settings.activationRadius = GetParameters()->copyMemoryActivationRadius;
    settings.essenceScale = GetParameters()->copyMemoryEssenceScale;
    settings.hoverAmount = GetParameters()->copyMemoryHoverAmount;
    settings.glow = GetParameters()->copyMemoryGlow;
    settings.unlimitedDuration = GetParameters()->copyMemoryUnlimitedDuration;
    settings.startActive = GetParameters()->startActive;
    return settings;
}

void GimmickCopyMemoryStation::BeginPlayState() {
    // 再生開始時は編集設定を有効状態の初期値へ反映します。
    initializedForPlay_ = true;
    runtimeEnabled_ = ReadSettings().startActive;
    selectionCooldown_ = 0.0f;
    latchedCore_ = -1;
    collisionObserved_ = false;
}

void GimmickCopyMemoryStation::ResetEditorState() {
    // 編集中は初期の有効状態へ戻し、取得パルス・クールダウン・接触履歴を消す。
    initializedForPlay_ = false;
    corePulseTimers_.fill(0.0f);
    runtimeEnabled_ = ReadSettings().startActive;
    selectionCooldown_ = 0.0f;
    latchedCore_ = -1;
    collisionObserved_ = false;
}

void GimmickCopyMemoryStation::UpdateCoreVisuals(float deltaTime) {
    // 無効な時間差を除外し、登録済みの見本モデルを配置と設定に追従させます。
    deltaTime = std::isfinite(deltaTime) ? std::clamp(deltaTime, 0.0f, 0.1f) : 0.0f;
    visualTimer_ = std::fmod(visualTimer_ + deltaTime, 600.0f);
    engine::SceneManager* manager = engine::SceneManager::GetInstance();
    Player* player = manager && manager->IsPlaying() && manager->GetCurrentScene()
                         ? GetScenePlayer(manager->GetCurrentScene())
                         : nullptr;
    // 死亡中や演出で操作を制限されているプレイヤーは、接近による見た目の変化に使わない。
    if (player && (player->IsDead() || player->IsCinematicLocked()))
        player = nullptr;
    const Settings settings = ReadSettings();
    const float size = std::clamp(settings.essenceScale, 0.25f, 2.0f);
    const float hover = std::clamp(settings.hoverAmount, 0.0f, 0.35f);
    const float glow = std::clamp(settings.glow, 0.0f, 2.0f);
    const bool four = !settings.types[3].empty();
    const bool single = IsSingleCore();
    const std::string desiredModel = single ? "Gimmicks/copy_memory_station_single"
                                     : four ? "Gimmicks/copy_memory_station_four"
                                            : "Gimmicks/copy_memory_station";
    // 既知の台座モデルだけ有効枠数に対応する形へ切り替え、手動で設定した別モデルは維持します。
    if ((GetModelName() == "Gimmicks/copy_memory_station" || GetModelName() == "Gimmicks/copy_memory_station_four" ||
         GetModelName() == "Gimmicks/copy_memory_station_single") &&
        GetModelName() != desiredModel) {
        SetModel(desiredModel);
    }

    // 単一・四枠・旧三枠それぞれの横幅に合わせて、台座の接触範囲を整える。
    auto trigger = GetColliderConfig();
    const float triggerWidth = single ? 1.3f : four ? 4.6f : 3.1f;

    // 保存された横幅が表示方式の幅と異なる場合だけ、コライダーを設定し直す。
    if (trigger.size.x != triggerWidth) {
        trigger.size.x = triggerWidth;
        SetColliderConfig(trigger);
    }

    // 見本の種別が変わったものを再設定し、表示できる枠だけ浮遊と取得パルスを進めます。
    for (size_t index = 0; index < kCoreCount; ++index) {
        for (size_t part = 0; part < 4; ++part)
            effects_[index * 4 + part]->SetIsVisible(false);
        const std::string configuredType = GetConfiguredType(index);

        // 保存された能力名が前に表示した名前と違う場合、そのコアのモデルと可視状態を再設定する。
        if (displayedTypes_[index] != configuredType) {
            ConfigureCore(index, configuredType);
        }

        engine::Object3D* core = coreVisuals_[index].get();

        // 未生成のコアや無効な能力で非表示のコアには、浮遊と光を適用しない。
        if (!core || !core->GetIsVisible()) {
            continue;
        }

        corePulseTimers_[index] = (std::max)(0.0f, corePulseTimers_[index] - (std::max)(0.0f, deltaTime));
        const float phase = visualTimer_ * 2.15f + static_cast<float>(index) * 2.0944f;
        const float bounce = std::sin(phase) * hover;
        engine::Vector3 position = GetCoreWorldPosition(index);
        position.y += bounce * std::abs(GetScale().y);

        // プレイヤーが近いコアほど、水平距離に応じて少し持ち上げて明るくする。
        float approach = 0.0f;

        // 操作できるプレイヤーを取得済みで台座も有効な場合に、水平距離から接近度を求める。
        if (player && runtimeEnabled_) {
            const engine::Vector3 delta = player->GetWorldPosition() - position;
            const float range = 2.1f * (std::max)(0.1f, std::abs(GetScale().x));
            approach = std::clamp(1.0f - std::sqrt(delta.x * delta.x + delta.z * delta.z) / range, 0.0f, 1.0f);
        }

        position.y += approach * 0.16f;
        core->SetRotation({GetRotation().x, GetRotation().y + std::sin(phase * 0.45f) * 0.20f,
                           GetRotation().z + std::sin(phase) * 0.065f});

        const float pulseRate = corePulseTimers_[index] > 0.0f ? 1.0f - corePulseTimers_[index] / kPulseDuration : 1.0f;
        const float pulse = corePulseTimers_[index] > 0.0f ? 1.0f + std::sin(pulseRate * std::numbers::pi_v<float>) * 0.28f : 1.0f;
        const engine::Vector3 rootScale = GetScale();

        // 台座の横幅を調整しても能力マークが潰れないよう、縦・奥行きから均一倍率を作ります。
        const float uniformRootScale = (std::max)(0.1f, (std::abs(rootScale.y) + std::abs(rootScale.z)) * 0.5f);
        const float visualScale = uniformRootScale * kCoreVisualScale * size;

        // 取得直後はコア自身が短い弧を描いて移り、縮んでから台座上に復帰します。
        float transferScale = 1.0f;

        // 能力取得後のパルスが続く間は、担当コアの移動と縮尺を変える。
        if (corePulseTimers_[index] > 0.0f) {
            const float elapsed = kPulseDuration - corePulseTimers_[index];

            // 取得後0.32秒までは、プレイヤーの現在位置か最後に保存した位置へコアを移しながら縮める。
            if (elapsed < 0.32f) {
                const float t = elapsed / 0.32f;
                const float eased = engine::Easing::SmoothStep(t);
                const engine::Vector3 target =
                    player ? player->GetWorldPosition() + engine::Vector3{0.0f, 0.5f, 0.0f} : transferTargets_[index];
                transferTargets_[index] = target;
                position = position * (1.0f - eased) + target * eased;
                position.y += std::sin(t * std::numbers::pi_v<float>) * 0.35f;
                transferScale = (std::max)(0.015f, 1.0f - eased);
            // 移動区間が終わるとコアを台座へ戻し、0.40秒以降に徐々に元の大きさへ戻す。
            } else {
                transferScale = std::clamp((elapsed - 0.40f) / 0.35f, 0.015f, 1.0f);
            }
        }

        core->SetTranslate(position);
        core->SetScale({
            visualScale * pulse * transferScale,
            visualScale / pulse * transferScale,
            visualScale * pulse * transferScale,
        });
        core->SetEmissive(runtimeEnabled_ ? glow + approach * 0.35f + (corePulseTimers_[index] > 0.0f ? 0.3f : 0.0f)
                                          : 0.0f);
        core->SetColor(runtimeEnabled_ ? engine::Vector4{1, 1, 1, 1} : engine::Vector4{0.35f, 0.35f, 0.35f, 1});
        core->Update(deltaTime);

        // 見本モデルはObjectManagerへ登録しない内部描画物です。
        // Object3D::Updateは描画定数の確定をObjectManagerへ遅延するため、
        // ここで明示的に確定しないと初期位置へ重なり、カメラへ張り付いて見えます。
        core->UpdateWorldMatrix();
        UpdateCoreEffects(index, deltaTime, approach, visualScale);
    }
}

void GimmickCopyMemoryStation::UpdateCoreEffects(size_t index, float deltaTime, float approach, float scale) {
    // 各コアに固定数の粒と光輪を割り当て、毎フレーム生成しません。
    // 台座の選択が無効なら、先に非表示にした光を再表示しない。
    if (!runtimeEnabled_)
        return;
    const auto* descriptor = playerCopyTypeCatalog::Find(GetConfiguredType(index));
    // 能力がカタログに登録されていない場合は、色を決められないので光の更新を省く。
    if (!descriptor)
        return;
    engine::Vector4 color = descriptor->displayColor;

    // ボムの光は黒い本体でも埋もれない、淡い紫にします。
    if (GetConfiguredType(index) == "Bomber")
        color = {0.75f, 0.53f, 1.0f, 1.0f};
    const bool active = corePulseTimers_[index] > 0.0f;
    const float elapsed = kPulseDuration - corePulseTimers_[index];
    const engine::Vector3 origin = coreVisuals_[index]->GetWorldPosition();

    for (size_t part = 0; part < 4; ++part) {
        auto* effect = effects_[index * 4 + part].get();
        float alpha = 0.0f;
        float radius = 0.1f;
        engine::Vector3 position = origin;
        engine::Vector3 rotation = GetRotation();

        // 最初の三つは移動する光点、最後は台座に固定する輪です。
        if (part < 3) {
            const float seed = static_cast<float>(part) * 2.094395f + static_cast<float>(index) * 0.71f;
            const float cycle = std::fmod(
                visualTimer_ * 0.60f + static_cast<float>(part) / 3.0f + static_cast<float>(index) * 0.137f, 1.0f);
            const float twinkle = cycle < 0.45f ? std::sin(cycle / 0.45f * std::numbers::pi_v<float>) : 0.0f;
            alpha = twinkle * (0.38f + approach * 0.35f);
            radius = (0.055f + twinkle * 0.045f) * scale;
            engine::Vector3 offset{std::cos(seed + visualTimer_ * 0.3f) * 0.95f,
                           0.28f + std::sin(seed + visualTimer_ * 0.6f) * 0.40f,
                           std::sin(seed + visualTimer_ * 0.3f) * 0.35f};
            position = position + offset * scale;

            if (active && elapsed < 0.32f) {
                // 吸い込まれるコアへ粒を寄せます。
                alpha = 0.75f;
                position = origin + offset * (scale * (1.0f - elapsed / 0.32f));
            // コアがプレイヤーへ届いた後は、その受け取り位置から光を散らして弱めます。
            } else if (active && elapsed < 0.72f) {
                const float t = (elapsed - 0.32f) / 0.40f;
                position = transferTargets_[index] + engine::Vector3{std::cos(seed) * (0.2f + t * 0.8f),
                                                             std::sin(seed) * (0.2f + t * 0.6f) + 0.2f,
                                                             std::sin(seed * 2.0f) * t * 0.3f};
                alpha = (1.0f - t) * 0.9f;
                radius = scale * 0.13f * (1.0f - t * 0.75f);
            }

            rotation.z += visualTimer_ * 0.7f + seed;
        // 最後の1要素は光輪なので、台座のコア直下を基準に位置を決める。
        } else {
            const engine::Vector3 local = GetCoreLocalPosition(index);
            position = engine::Math::Transform({local.x, 0.835f, local.z}, GetWorldMatrix());
            radius = scale * 0.72f;
            alpha = 0.12f + approach * 0.45f;

            // 取得パルス中の光輪は、一時的に広がりながら暗くなる。
            if (active) {
                alpha = (1.0f - elapsed / kPulseDuration) * 0.65f;
                radius *= 1.0f + std::sin(elapsed / kPulseDuration * std::numbers::pi_v<float>) * 0.20f;
            }
        }

        // 台座の発光設定を適用し、十分な明るさがある光だけ姿勢と描画を更新します。
        alpha *= GetParameters() ? std::clamp(ReadSettings().glow * 2.0f, 0.0f, 1.5f) : 0.9f;
        effect->SetIsVisible(alpha > 0.015f);
        // 不透明度が0.015以下で非表示になった光は、姿勢と行列を更新しない。
        if (!effect->GetIsVisible())
            continue;
        effect->SetTranslate(position);
        effect->SetRotation(rotation);
        effect->SetScale({radius, radius, radius});
        effect->SetColor({color.x, color.y, color.z, alpha});
        effect->Update(deltaTime);
        effect->UpdateWorldMatrix();
    }
}

void GimmickCopyMemoryStation::ConfigureCore(size_t index, const std::string& enemyType) {
    // 能力カタログに登録された型だけ対応モデルを表示します。
    displayedTypes_[index] = enemyType;
    engine::Object3D* core = coreVisuals_[index].get();
    const PlayerCopyTypeDescriptor* descriptor = playerCopyTypeCatalog::Find(enemyType);

    // 見本用モデルの入れ物か対応する能力がない場合は、コアを表示しない。
    if (!core || !descriptor) {
        // 入れ物が生成されていれば可視フラグを落とし、旧モデルが残らないようにする。
        if (core) {
            core->SetIsVisible(false);
        }

        return;
    }

    core->SetModel(std::string(playerCopyTypeCatalog::GetEssenceModel(enemyType)));
    core->SetTexture("");

    // モデルの能力色と明るい記号を、そのまま読みやすく表示します。
    core->SetColor({1.0f, 1.0f, 1.0f, 1.0f});
    core->SetMaterialType(engine::MaterialType::kStandard);
    core->SetIsVisible(true);
}

bool GimmickCopyMemoryStation::IsSingleCore() const {
    // 使用可能な能力が一つなら、見本と取得位置を中央へ集約します。
    size_t count = 0;

    for (size_t i = 0; i < kCoreCount; ++i)
        // 能力カタログが対応している枠だけを数え、空欄と未対応の能力を除く。
        if (playerCopyTypeCatalog::IsSupported(GetConfiguredType(i)))
            ++count;
    return count == 1;
}

engine::Vector3 GimmickCopyMemoryStation::GetCoreLocalPosition(size_t index) const {
    // 1能力だけなら空の台座を並べず、取得判定と光も中央へ揃える。
    if (IsSingleCore())
        return {0.0f, 1.8f, 0.0f};
    // 四枠目がある場合は四枠用の座標を使う。旧三枠では最後の添字を端の座標に収める。
    return !ReadSettings().types[3].empty() ? kFourCoreLocalPositions[index]
                                                      : kCoreLocalPositions[(std::min)(index, size_t{2})];
}

engine::Vector3 GimmickCopyMemoryStation::GetCoreWorldPosition(size_t index) const {
    // 台座の回転と拡大縮小も含めて、コアの接触位置を変換します。
    return engine::Math::Transform(GetCoreLocalPosition(index), GetWorldMatrix());
}

std::string GimmickCopyMemoryStation::GetConfiguredType(size_t index) const {
    // 設定されたスロット番号を能力名へ変換します。
    // 保存されたパラメーターがなければ、コアに表示する能力は空とする。
    if (!GetParameters().has_value()) {
        return {};
    }

    return index < kCoreCount ? std::string(ReadSettings().types[index]) : std::string{};
}

std::int32_t GimmickCopyMemoryStation::FindTouchedCore(const engine::Vector3& playerPosition) const {
    // 水平方向だけで最も近い有効コアを探し、見た目と取得先を一致させます。
    const float configuredRadius = ReadSettings().activationRadius;
    const float scaleRadius = (std::max)(std::abs(GetScale().x), std::abs(GetScale().z));
    const float radius = (std::max)(0.1f, configuredRadius) * scaleRadius;
    const float radiusSquared = radius * radius;
    std::int32_t nearest = -1;
    float nearestDistanceSquared = radiusSquared;

    for (size_t index = 0; index < kCoreCount; ++index) {
        // 現在の保有設定が能力カタログに未登録なら、その枠を取得候補から外す。
        if (!playerCopyTypeCatalog::IsSupported(GetConfiguredType(index))) {
            continue;
        }

        const engine::Vector3 corePosition = GetCoreWorldPosition(index);
        const float deltaX = playerPosition.x - corePosition.x;
        const float deltaZ = playerPosition.z - corePosition.z;
        const float distanceSquared = deltaX * deltaX + deltaZ * deltaZ;

        // 接触半径内でこれまでの候補と同距離か近い場合に置き換える。同距離なら後の枠が優先。
        if (distanceSquared <= nearestDistanceSquared) {
            nearestDistanceSquared = distanceSquared;
            nearest = static_cast<std::int32_t>(index);
        }
    }

    return nearest;
}

void GimmickCopyMemoryStation::ActivateCore(Player& player, size_t index) {
    // 能力適用に成功したときだけ再取得制限と吸い込み演出を始めます。
    // 枠番号が範囲外か、プレイヤーが死亡・演出中の場合は能力を適用しない。
    if (index >= kCoreCount || player.IsDead() || player.IsCinematicLocked()) {
        return;
    }

    const std::string enemyType = GetConfiguredType(index);
    const bool unlimitedDuration = ReadSettings().unlimitedDuration;

    // 指定の能力への切り替えを拒否された場合、ラッチや取得の表示を更新しない。
    if (!player.ApplyStoredCopy(enemyType, unlimitedDuration)) {
        return;
    }

    // 能力が適用された後にだけ同じコアの連続取得を抑え、吸い込み演出の初期の到達点を保存する。
    latchedCore_ = static_cast<std::int32_t>(index);
    selectionCooldown_ = kSelectionCooldown;
    corePulseTimers_[index] = kPulseDuration;
    transferTargets_[index] = player.GetWorldPosition() + engine::Vector3{0.0f, 0.5f, 0.0f};
    engine::VfxSequencer::PlayOneShot(kActivationCue, player.GetWorldPosition(), {0.65f, 0.65f, 0.65f});
}
