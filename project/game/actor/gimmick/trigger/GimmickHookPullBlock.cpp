#define NOMINMAX
#include "GimmickHookPullBlock.h"
#include "ObjectPropertyDefinition.h"
#include "CollisionConfig.h"
#include "DebugConsole.h"
#include "engine/utility/math/Math.h"
#include <algorithm>
#include <cassert>

void GimmickHookPullBlock::Initialize(engine::Object3DCommon* common, const std::string& modelName) {
    // 共通ギミックとして登録した後、フック対象として識別できる型を設定する。
    BaseGimmick::Initialize(common, modelName);

    SetClassName("Gimmick");
    SetGimmickType("HookPullBlock");
    SetName("Gimmick_HookPullBlock");
    SetCollisionAttribute(engine::collisionCategories::Get("ground"));
    SetCollisionMask(engine::collisionCategories::GetDefaultGameplayMask());
    SetStatic(false);
    SetColor({0.55f, 0.85f, 1.0f, 1.0f});

    // 共通パラメーターが無ければ、引く速度と重力を保存する容器を作る。
    if (!GetParameters().has_value()) {
        ResetParameters();
    }

    SetParameter(&engine::EntityParameter::speed, 42.0f);
    SetParameter(&engine::EntityParameter::gravity, 50.0f);
    SetParameter(&engine::EntityParameter::maxFallSpeed, 60.0f);

    // 引き寄せ速度、重力、最大落下速度をInspectorに登録する。
    using Self = GimmickHookPullBlock;
    engine::ObjectPropertyDefinition<Self> properties(*this, kTypeId, "フック可動ブロック",
        "フックを当てるとプレイヤー側へ引き寄せます。");
    using Parameter = engine::Object3D::EntityParameter;
    properties.Parameter("引っ張り速度", "speed", &Parameter::speed, 1.0f, 120.0f);
    properties.Parameter("重力", "gravity", &Parameter::gravity, 0.0f, 200.0f);
    properties.Parameter("最大落下速度", "maxFallSpeed", &Parameter::maxFallSpeed, 0.0f, 200.0f);
}

void GimmickHookPullBlock::Update(float deltaTime) {
    // パラメータ未設定の配置でも既定値を用意してから移動を更新する。
    if (!GetParameters().has_value()) {
        ResetParameters();
    }

    // 引き寄せの残り秒数を先に減らし、このフレームで速度を与えるか判定する。
    pullTimer_ = std::max(0.0f, pullTimer_ - deltaTime);

    // 引き寄せ時間が残っていれば、命中時に固定した目標へ水平速度を寄せる。
    if (pullTimer_ > 0.0f) {
        engine::Vector3 toTarget = pullTarget_ - GetWorldPosition();
        toTarget.y = 0.0f;

        float distance = engine::Math::Length(toTarget);

        // 目的点から水平に0.05より離れている間だけ、目標への速度を更新する。
        if (distance > 0.05f) {
            engine::Vector3 dir = engine::Math::Normalize(toTarget);
            float pullSpeed = std::max(1.0f, GetParameters()->speed);
            velocity_.x = engine::Math::Lerp(velocity_.x, dir.x * pullSpeed, 0.18f);
            velocity_.z = engine::Math::Lerp(velocity_.z, dir.z * pullSpeed, 0.18f);
        }
    // 引き寄せ時間を使い切った後は、新しい加速をせず今の滑りを弱める。
    } else {
        velocity_.x *= 0.86f;
        velocity_.z *= 0.86f;
        // X方向の速度が微小なら0にそろえる。
        if (std::abs(velocity_.x) < 0.02f)
            velocity_.x = 0.0f;
        // Z方向の速度が微小なら0にそろえる。
        if (std::abs(velocity_.z) < 0.02f)
            velocity_.z = 0.0f;
    }

    // 引き寄せは水平方向に限るため、鉛直方向には常に重力と落下速度の上限を適用します。
    velocity_.y -= GetParameters()->gravity * deltaTime;

    // 下向きの速度が設定した最大落下速度を超えたら、その上限に戻す。
    if (velocity_.y < -GetParameters()->maxFallSpeed) {
        velocity_.y = -GetParameters()->maxFallSpeed;
    }

    SetTranslate(GetTranslate() + velocity_ * deltaTime);

    float speedXZ = std::sqrt(velocity_.x * velocity_.x + velocity_.z * velocity_.z);

    // 水平方向へ十分に滑っている場合だけ、速度と経過秒数に応じて回転を加える。
    if (speedXZ > 0.05f) {
        engine::Vector3 rot = GetRotation();
        rot.x += velocity_.z * deltaTime * 0.35f;
        rot.z -= velocity_.x * deltaTime * 0.35f;
        SetRotation(rot);
    }

    BaseGimmick::Update(deltaTime);
}

bool GimmickHookPullBlock::OnCollision(engine::Object3D* other) {
    // 相手が無いか自分自身なら接触処理を行えない。
    if (!other || other == this)
        return false;
    // 地面属性を持たない相手からは押し戻さない。
    if (!(other->GetCollisionAttribute() & engine::collisionCategories::Get("ground")))
        return true;
    // 同型ブロック同士の接触でも位置補正は行わない。
    if (other->GetGimmickType() == "HookPullBlock")
        return true;

    engine::CollisionInfo info = CheckCollision(other);
    // 判定形状が重なっていない場合は押し戻さない。
    if (!info.isColliding)
        return false;

    // 実際に重なる地形から押し出し、地形へ向かう速度だけを取り除いて横滑りを残します。
    SetTranslate(GetTranslate() + info.normal * info.penetration);

    float dot = engine::Math::Dot(velocity_, info.normal);

    // 地形の内側へ向く速度成分だけを消す。
    if (dot < 0.0f) {
        velocity_ = velocity_ - info.normal * dot;
    }

    // 接触面が十分に上向きで、まだ下降中なら落下速度を止める。
    if (info.normal.y > 0.65f && velocity_.y < 0.0f) {
        velocity_.y = 0.0f;
    }

    return true;
}

void GimmickHookPullBlock::StartHookPull(const engine::Vector3& hookOwnerPos) {
    // フックを掴んだ瞬間の使用者位置を固定し、移動中に目標が揺れないようにします。
    engine::Vector3 toOwner = hookOwnerPos - GetWorldPosition();
    toOwner.y = 0.0f;
    // 使用者との水平距離が0.05未満なら、引く向きを定められないため開始しない。
    if (engine::Math::Length(toOwner) < 0.05f)
        return;

    // 使用者の4単位手前を狙い、0.45秒間だけ引く。
    engine::Vector3 dir = engine::Math::Normalize(toOwner);
    pullTarget_ = hookOwnerPos - dir * 4.0f;
    pullTarget_.y = GetWorldPosition().y;
    pullTimer_ = 0.45f;

    float pullSpeed = GetParameters().has_value() ? std::max(1.0f, GetParameters()->speed) : 42.0f;
    velocity_.x = dir.x * pullSpeed;
    velocity_.z = dir.z * pullSpeed;
    // 上方向の初速が3未満なら、引き始めに小さく跳ねるよう補う。
    if (velocity_.y < 3.0f)
        velocity_.y = 3.0f;

    engine::DebugConsole::GetInstance()->AddLog("HookPullBlock pulled");
}

std::unique_ptr<engine::Object3D> GimmickHookPullBlock::Clone() const {
    // 新しい実体を初期化してから配置とフック設定を引き継ぐ。
    auto newObj = std::make_unique<GimmickHookPullBlock>();
    assert(GetObjectCommon() != nullptr);
    newObj->Initialize(GetObjectCommon(), GetModelName());
    newObj->CopyFrom(this);
    return newObj;
}
