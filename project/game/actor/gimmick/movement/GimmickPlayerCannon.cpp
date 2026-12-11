#include "GimmickPlayerCannon.h"

#include "BaseScene.h"
#include "Model.h"
#include "ObjectPropertyDefinition.h"
#include "Player.h"
#include "game/system/scene/SceneGameplayAccess.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <string_view>

namespace {
constexpr float kBoardSeconds = 0.32f;
constexpr float kExitSeconds = 0.32f;
constexpr float kMuzzleTime = 0.52f;
constexpr const char* kBoardLayout = "Resources/json/sprite/gimmick_prompt/cannon_board.json";
constexpr const char* kExitLayout = "Resources/json/sprite/gimmick_prompt/cannon_exit.json";

// 親の変換を子へ伝え、Blenderで配置した空ノードの位置をモデル座標で得る。
bool FindMarker(const engine::Model::Node& node, const engine::Matrix4x4& parent,
                std::string_view name, engine::Vector3& position) {
    const auto modelSpace = engine::Math::Multiply(node.localMatrix, parent);
    // 名前が一致したノードの位置を確定し、下位ノードの探索を止める。
    if (node.name == name) {
        position = engine::Math::Transform(engine::Vector3::kZero, modelSpace);
        return true;
    }
    return std::any_of(node.children.begin(), node.children.end(),
        [&](const auto& child) { return FindMarker(child, modelSpace, name, position); });
}

float EaseSegment(float progress) {
    return progress * progress * (3.0f - 2.0f * progress);
}
} // namespace

void GimmickPlayerCannon::Initialize(engine::Object3DCommon* common, const std::string& modelName) {
    BaseGimmick::Initialize(common, modelName);
    SetName("Gimmick_PlayerCannon");
    SetGimmickType(kTypeId);
    // 砲口を塞がないよう、接地はシーンに配置した坂と踊り場のコライダーへ任せる。
    SetColliderType(engine::ColliderType::kNone);
    SetCollisionAttribute(0);
    SetCollisionMask(0);

    engine::ObjectPropertyDefinition<GimmickPlayerCannon> properties(
        *this, kTypeId, "乗り込み砲台", "砲口前でジャンプ入力を使い、乗り降りします。");
    properties.Expose("乗り込み距離", "approachRadius", &GimmickPlayerCannon::approachRadius_, 0.3f, 2.0f);
    properties.Expose("案内の幅（画面幅比）", "promptWidth", &GimmickPlayerCannon::promptWidth_, 0.06f, 0.25f);
    properties.Expose("案内の高さ", "promptHeight", &GimmickPlayerCannon::promptHeight_, 0.5f, 3.0f);
}

std::unique_ptr<engine::Object3D> GimmickPlayerCannon::Clone() const {
    auto clone = std::make_unique<GimmickPlayerCannon>();
    clone->Initialize(GetObjectCommon(), GetModelName());
    clone->CopyFrom(this);
    clone->approachRadius_ = approachRadius_;
    clone->promptWidth_ = promptWidth_;
    clone->promptHeight_ = promptHeight_;
    return clone;
}

bool GimmickPlayerCannon::ReadAnchors(Anchors& anchors) const {
    const auto* model = GetModel();
    // 表示モデルが準備できていない間や、目印のない代替モデルでは乗り込みを受け付けない。
    if (!model) {
        return false;
    }
    const auto& root = model->GetModelData().rootNode;
    const auto identity = engine::Math::MakeIdentity4x4();
    return FindMarker(root, identity, "BoardingEntry", anchors.entry) &&
           FindMarker(root, identity, "Muzzle", anchors.muzzle) &&
           FindMarker(root, identity, "Seat", anchors.seat);
}

bool GimmickPlayerCannon::FindApproach(const Player& player, Anchors& anchors, float& distanceSquared) const {
    const auto offset = player.GetWorldPosition() - GetWorldPosition();
    // 遠くの砲台はローカル座標への変換やノードの検索を省く。
    const auto maxScale = (std::max)({std::abs(GetScale().x), std::abs(GetScale().y), std::abs(GetScale().z)});
    const auto reach = 5.0f * maxScale;
    if (engine::Math::Dot(offset, offset) > reach * reach || !ReadAnchors(anchors)) {
        return false;
    }

    // 高低差と砲口の前後を分けて調べ、砲身の裏や下の床からは受け付けない。
    const auto local = engine::Math::Transform(player.GetWorldPosition(), engine::Math::Inverse(GetWorldMatrix()));
    const auto fromEntry = local - anchors.entry;
    distanceSquared = fromEntry.x * fromEntry.x + fromEntry.z * fromEntry.z;
    return local.z >= anchors.muzzle.z + 0.16f && std::abs(fromEntry.x) <= 0.82f &&
           std::abs(fromEntry.y) <= 0.59f && distanceSquared <= approachRadius_ * approachRadius_;
}

bool GimmickPlayerCannon::BeginBoarding(Player& player, const Anchors& anchors) {
    // 着座位置はモデルの中心目印なので、プレイヤーの衝突中心を引いて足元の座標へ変換する。
    const auto initialPosition = player.GetTranslate();
    const auto initialYaw = player.GetMoveYaw();
    const auto colliderCenter = engine::Math::Transform(player.GetColliderConfig().center, player.GetWorldMatrix());
    const auto footToCenter = colliderCenter - player.GetWorldPosition();
    const auto muzzle = engine::Math::Transform(anchors.muzzle, GetWorldMatrix());
    const auto seat = engine::Math::Transform(anchors.seat, GetWorldMatrix());

    // 他の操作がプレイヤーの姿勢を制御している場合は、砲台の進行を開始しない。
    if (!player.BeginCannonRide()) {
        return false;
    }
    returnPosition_ = initialPosition;
    muzzlePosition_ = muzzle - footToCenter;
    seatPosition_ = seat - footToCenter;
    returnYaw_ = initialYaw;
    seatYaw_ = std::atan2(muzzle.x - seat.x, muzzle.z - seat.z);
    elapsed_ = 0.0f;
    phase_ = Phase::kBoarding;
    visiblePrompt_ = nullptr;
    return true;
}

void GimmickPlayerCannon::ApplyRidePose(Player& player, float progress) const {
    // 砲口を境に補間を分け、円筒の外側から座席へ斜めにすり抜けないようにする。
    const bool beforeMuzzle = progress < kMuzzleTime;
    const float segment = beforeMuzzle ? progress / kMuzzleTime : (progress - kMuzzleTime) / (1.0f - kMuzzleTime);
    const auto position = beforeMuzzle
        ? engine::Math::Lerp(returnPosition_, muzzlePosition_, EaseSegment(segment))
        : engine::Math::Lerp(muzzlePosition_, seatPosition_, EaseSegment(segment));

    // 姿勢の確定をカメラと通常の物体更新より先に終える。
    const float turn = std::remainder(seatYaw_ - returnYaw_, 2.0f * std::numbers::pi_v<float>);
    player.SetMoveYaw(returnYaw_ + turn * EaseSegment(progress));
    player.SetTranslate(position);
    player.SetVelocity({});
    player.UpdateWorldMatrix(true);
}

void GimmickPlayerCannon::AdvanceRide(Player& player, float deltaTime, bool jumpPressed) {
    switch (phase_) {
    case Phase::kIdle:
        // 未搭乗では経路も操作状態も更新しない。
        return;
    case Phase::kBoarding: {
        // 砲口を通り着座位置に着いた時点で、降りる入力を解禁する。
        elapsed_ += deltaTime;
        const float progress = std::min(elapsed_ / kBoardSeconds, 1.0f);
        ApplyRidePose(player, progress);
        if (progress >= 1.0f) {
            phase_ = Phase::kSeated;
        }
        return;
    }
    case Phase::kSeated:
        // 押し直したジャンプを降車に使う。長押しや切り替え直前の入力は持ち越さない。
        ApplyRidePose(player, 1.0f);
        if (jumpPressed) {
            phase_ = Phase::kDismounting;
            elapsed_ = 0.0f;
            visiblePrompt_ = nullptr;
        }
        return;
    case Phase::kDismounting: {
        // 乗り込んだ経路を戻り、元の足場に着いてから衝突と入力を復元する。
        elapsed_ += deltaTime;
        const float progress = std::min(elapsed_ / kExitSeconds, 1.0f);
        ApplyRidePose(player, 1.0f - progress);
        if (progress >= 1.0f) {
            player.EndCannonRide();
            ResetRide();
        }
        return;
    }
    }
}

void GimmickPlayerCannon::ResetRide() {
    phase_ = Phase::kIdle;
    elapsed_ = 0.0f;
    visiblePrompt_ = nullptr;
}

void GimmickPlayerCannon::UpdatePrompt(engine::SpriteCommon* common, bool gamepadMode, bool gettingOff) {
    auto& layout = gettingOff ? exitPrompt_ : boardPrompt_;
    // 近くで必要になった案内だけを読み込み、同じレイアウトを乗り直しでも使う。
    if (!layout.IsOpen() && !layout.Show(common, gettingOff ? kExitLayout : kBoardLayout, gamepadMode)) {
        return;
    }
    layout.Update(0.0f, gamepadMode);
    visiblePrompt_ = &layout;
}

void GimmickPlayerCannon::UpdateScene(engine::BaseScene& scene, float deltaTime, bool jumpPressed, bool gamepadMode) {
    auto* player = GetScenePlayer(&scene);
    // 入力を受け取れない更新では、次の通常フレームで搭乗を保持する。
    if (!player || deltaTime <= 0.0f || !std::isfinite(deltaTime)) {
        return;
    }

    GimmickPlayerCannon* occupied = nullptr;
    GimmickPlayerCannon* nearest = nullptr;
    Anchors nearestAnchors{};
    float nearestDistance = (std::numeric_limits<float>::max)();
    const bool canBoard = player->CanBeginCannonRide();
    for (const auto& object : scene.GetObjects()) {
        auto* cannon = dynamic_cast<GimmickPlayerCannon*>(object.get());
        // 既存の火球砲台を含む、他のギミックは乗り込み判定へ渡さない。
        if (!cannon) {
            continue;
        }
        cannon->visiblePrompt_ = nullptr;

        // 削除・非表示・別の状態で解除された砲台は、前の搭乗状態を捨てる。
        if (cannon->IsReplayRemoved() || !cannon->GetIsVisible() || !player->IsCannonRiding()) {
            cannon->ResetRide();
        }
        // 乗っている砲台があれば、新しい乗り込みより降車処理を優先する。
        if (cannon->phase_ != Phase::kIdle) {
            occupied = cannon;
        }
        Anchors anchors{};
        float distance = 0.0f;
        // 受付条件と正面判定を通った最寄りの一台だけ、案内と入力を担当する。
        if (canBoard && !cannon->IsReplayRemoved() && cannon->GetIsVisible() &&
            cannon->FindApproach(*player, anchors, distance) && distance < nearestDistance) {
            nearest = cannon;
            nearestAnchors = anchors;
            nearestDistance = distance;
        }
    }

    // 搭乗していた砲台がなくなったときは、乗る前の位置と操作に戻す。
    if (player->IsCannonRiding() && !occupied) {
        player->CancelCannonRide();
        return;
    }
    // 搭乗中は経路に沿って進め、座席で待つ間だけ降り方を表示する。
    if (occupied) {
        occupied->AdvanceRide(*player, deltaTime, jumpPressed);
        if (occupied->phase_ == Phase::kSeated) {
            occupied->UpdatePrompt(scene.GetSpriteCommon(), gamepadMode, true);
        }
        return;
    }
    // 近くに砲台がないときはジャンプ入力を通常のプレイヤー更新へ流す。
    if (!nearest) {
        return;
    }
    // 乗り込みが始まったら通常ジャンプを止め、移動中は案内を出さない。
    if (jumpPressed && nearest->BeginBoarding(*player, nearestAnchors)) {
        return;
    }
    nearest->UpdatePrompt(scene.GetSpriteCommon(), gamepadMode, false);
}

void GimmickPlayerCannon::DrawScenePrompt(const engine::BaseScene& scene, engine::Camera* camera) {
    const auto* player = GetScenePlayer(&scene);
    // 通常プレイの描画先が無い場合や退場中は、古い案内を描かない。
    if (!camera || !player || player->IsDead() || player->IsCinematicLocked()) {
        return;
    }
    for (const auto& object : scene.GetObjects()) {
        auto* cannon = dynamic_cast<GimmickPlayerCannon*>(object.get());
        // 選択された砲台だけ、投影位置を砲台の位置からプレイヤー付近へ移す。
        if (cannon && !cannon->IsReplayRemoved() && cannon->GetIsVisible() && cannon->visiblePrompt_) {
            auto anchor = player->GetWorldPosition();
            anchor.y += cannon->promptHeight_;
            cannon->visiblePrompt_->DrawAtWorldPosition(camera, anchor, cannon->promptWidth_);
            return;
        }
    }
}

void GimmickPlayerCannon::ResetScene(engine::BaseScene& scene) {
    auto* player = GetScenePlayer(&scene);
    // 停止や遷移の前に、乗り込みが保持していた衝突と操作を返す。
    if (player && player->IsCannonRiding()) {
        player->CancelCannonRide();
    }
    for (const auto& object : scene.GetObjects()) {
        // 次にPlayしたときは、前回の座席や案内を引き継がない。
        if (auto* cannon = dynamic_cast<GimmickPlayerCannon*>(object.get())) {
            cannon->ResetRide();
        }
    }
}

