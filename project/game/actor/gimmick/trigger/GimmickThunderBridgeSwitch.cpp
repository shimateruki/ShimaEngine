#include "GimmickThunderBridgeSwitch.h"
#include "BaseScene.h"
#include "game/actor/bullet/Bullet.h"
#include "CollisionConfig.h"
#include "ObjectPropertyDefinition.h"
#include "SceneManager.h"
#include <algorithm>

namespace {

constexpr std::int32_t kFloorCount = 3;
constexpr std::int32_t kWireCount = 6;
constexpr std::int32_t kSocketOffset = kFloorCount + kWireCount;
constexpr std::int32_t kTraceOffset = kSocketOffset + 1;
constexpr std::int32_t kSlotOffset = kTraceOffset + 1;
constexpr float kWireTime = 0.68f;
constexpr float kTraceTime = 0.20f;
constexpr float kSlotTime = 0.16f;
constexpr float kFloorStagger = 0.43f;
constexpr float kFirstFloorTime = kWireTime + kTraceTime + kSlotTime;
constexpr float kLastFloorTime = kFirstFloorTime + (kFloorCount - 1) * kFloorStagger;

} // namespace

GimmickThunderBridgeSwitch::~GimmickThunderBridgeSwitch() {
    EventManager::GetInstance()->Unsubscribe(bulletHit_);
}

void GimmickThunderBridgeSwitch::Initialize(engine::Object3DCommon* common, const std::string& modelName) {
    BaseGimmick::Initialize(common, modelName);
    SetClassName("Gimmick");
    SetGimmickType(kTypeId);
    SetName("Gimmick_ThunderBridgeSwitch");
    SetCollisionAttribute(engine::collisionCategories::Get("electric_receiver"));
    SetCollisionMask(engine::collisionCategories::Get("player_attack"));
    SetStatic(false);
    SetColor(idleColor_);
    SetEmissive(idleEmissive_);

    using Self = GimmickThunderBridgeSwitch;
    engine::ObjectPropertyDefinition<Self> properties(*this, kTypeId, "雷の橋・水晶",
        "雷で起動。Target IDから順に床3枚、導管6区間、端子、送り線、展開口の光を接続します。");

    // 高速な電撃弾も、実際に当たった水晶だけが着弾通知を受け取る。
    EventManager::GetInstance()->Unsubscribe(bulletHit_);
    bulletHit_ = EventManager::GetInstance()->Subscribe(
        [this](const BulletHitEvent& event) { OnBulletHit(event); });
}

void GimmickThunderBridgeSwitch::OnBulletHit(const BulletHitEvent& event) {
    // 他の物体や雷以外の弾の通知からは橋を起動しない。
    if (event.hitObject != this || !event.bullet ||
        event.bullet->GetDamageType() != DamageType::kElectric ||
        (event.bullet->GetCollisionAttribute() & engine::collisionCategories::Get("player_attack")) == 0) {
        return;
    }
    OnTrigger();
}

void GimmickThunderBridgeSwitch::OnTrigger() {
    // 再生中に限り受け付け、通電中の追撃で展開や寿命を巻き戻さない。
    auto* manager = engine::SceneManager::GetInstance();
    if (powered_ || GetTargetId() < 0 || !manager || !manager->IsPlaying()) {
        return;
    }
    // 最初の更新より前の命中でも、点灯前に配置の色を保存する。
    if (!initializedForPlay_) {
        idleColor_ = GetColor();
        idleEmissive_ = GetEmissive();
        initializedForPlay_ = true;
    }
    powered_ = true;
    elapsed_ = 0.0f;
    SetColor({1.0f, 0.79f, 0.26f, 1.0f});
    SetEmissive(2.1f);
}

void GimmickThunderBridgeSwitch::Update(float deltaTime) {
    auto* manager = engine::SceneManager::GetInstance();
    auto* scene = manager ? manager->GetCurrentScene() : nullptr;
    const bool playing = scene && manager->IsPlaying();

    // プレイを終了したら発光と進行を戻し、次回は編集済みの色と明るさから始める。
    if (!playing && initializedForPlay_) {
        if (scene) {
            ResetPower(*scene);
        }
        initializedForPlay_ = false;
    }

    // 初回のプレイ更新で配置の色を控え、装置の発光部を待機状態へ揃える。
    if (playing && !initializedForPlay_) {
        idleColor_ = GetColor();
        idleEmissive_ = GetEmissive();
        ResetPower(*scene);
        initializedForPlay_ = true;
    }
    // 編集中は点灯専用品を隠し、完成時の床は出現床側の編集表示で確認できる。
    if (!playing && scene && GetTargetId() >= 0) {
        for (std::int32_t offset = kFloorCount; offset <= kSlotOffset; ++offset) {
            SetAttachmentVisible(*scene, offset, false);
        }
    }
    // 点灯してからだけ、電線と橋の展開を時間順に進める。
    if (playing && powered_) {
        UpdatePowerSequence(*scene, deltaTime);
    }
    BaseGimmick::Update(deltaTime);
}

void GimmickThunderBridgeSwitch::UpdatePowerSequence(engine::BaseScene& scene, float deltaTime) {
    const float previous = elapsed_;
    elapsed_ += (std::max)(0.0f, deltaTime);

    // 低FPSで電線の複数区間を跨いでも、通り過ぎた分は手前から点灯する。
    while (nextWire_ < kWireCount &&
           elapsed_ >= kWireTime * static_cast<float>(nextWire_ + 1) / kWireCount) {
        SetAttachmentVisible(scene, kFloorCount + nextWire_, true);
        ++nextWire_;
    }

    // 導管が終端に達したあと、丸い端子、装置の上の送り線、横長の溝へ光を渡す。
    if (previous < kWireTime && elapsed_ >= kWireTime) {
        SetAttachmentVisible(scene, kSocketOffset, true);
        SetAttachmentVisible(scene, kTraceOffset, true);
    }
    if (previous < kWireTime + kTraceTime && elapsed_ >= kWireTime + kTraceTime) {
        SetAttachmentVisible(scene, kSlotOffset, true);
    }

    // 溝が点灯してから、各床へ個別の起動イベントを順に送る。
    while (nextFloor_ < kFloorCount &&
           elapsed_ >= kFirstFloorTime + nextFloor_ * kFloorStagger) {
        scene.TriggerEvent(GetTargetId() + nextFloor_);
        ++nextFloor_;
    }

    // 最後の床の起動直後はまだ伸長中なので、消灯判定を少し待つ。
    if (elapsed_ >= kLastFloorTime + 0.20f && !HasVisibleFloor(scene)) {
        ResetPower(scene);
    }
}

bool GimmickThunderBridgeSwitch::HasVisibleFloor(engine::BaseScene& scene) const {
    for (std::int32_t index = 0; index < kFloorCount; ++index) {
        // 伸長中は表示、消滅前の点滅中は衝突属性で床が残っていると分かる。
        const auto* floor = scene.FindObjectByEventId(GetTargetId() + index);
        if (floor && (floor->GetIsVisible() || floor->GetCollisionAttribute())) {
            return true;
        }
    }
    return false;
}

void GimmickThunderBridgeSwitch::SetAttachmentVisible(engine::BaseScene& scene, std::int32_t offset, bool visible) const {
    // エディターで接続先を置く前でも、水晶や既に接続済みの部品は扱える。
    if (GetTargetId() >= 0) {
        if (auto* attachment = scene.FindObjectByEventId(GetTargetId() + offset)) {
            attachment->SetIsVisible(visible);
        }
    }
}

void GimmickThunderBridgeSwitch::ResetPower(engine::BaseScene& scene) {
    // 石の筐体と暗い導管は配置したまま、点灯用のモデルだけを消す。
    for (std::int32_t offset = kFloorCount; offset <= kSlotOffset; ++offset) {
        SetAttachmentVisible(scene, offset, false);
    }
    SetColor(idleColor_);
    SetEmissive(idleEmissive_);
    elapsed_ = 0.0f;
    nextWire_ = 0;
    nextFloor_ = 0;
    powered_ = false;
}

std::unique_ptr<engine::Object3D> GimmickThunderBridgeSwitch::Clone() const {
    // 配置は継承し、通電状態と購読IDは複製先で独立させる。
    auto clone = std::make_unique<GimmickThunderBridgeSwitch>();
    clone->Initialize(GetObjectCommon(), GetModelName());
    clone->CopyFrom(this);
    return clone;
}
