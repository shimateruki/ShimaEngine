#include <cstdint>
#include "GimmickCoin.h"
#include <numbers>
#include "ObjectPropertyDefinition.h"
#include "CollisionConfig.h"
#include "game/system/progress/GameDataManager.h"
#include "game/scene/gameplay/GamePlayScene.h"
#include "SceneManager.h"
#include "BaseScene.h"
#include "game/system/combat/GroundEffectLocator.h"
#include <DebugConsole.h>
#include <algorithm>
#include <cmath>
#include <string>

namespace {
constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kCollectAnimationDuration = 0.58f;
constexpr float kDropGravity = 22.0f;
constexpr float kDropBounceRate = 0.42f;
constexpr float kDropGroundFriction = 0.86f;
constexpr float kDropStopSpeed = 0.45f;

json Vector3ToReplayJson(const engine::Vector3& value) {
    // Replay の保存形式を三要素配列に揃えます。
    return json::array({value.x, value.y, value.z});
}

engine::Vector3 ReplayJsonToVector3(const json& value, const engine::Vector3& fallback) {
    // 座標が配列でない場合や3要素に満たない場合は、呼出側が指定した座標を返す。
    if (!value.is_array() || value.size() < 3) {
        return fallback;
    }

    return {value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
}
} // namespace

// 配置コインの当たり判定と見た目を設定し、一時ドロップや取得演出の状態を初期化する。
void GimmickCoin::Initialize(engine::Object3DCommon* common, const std::string& modelName) {
    BaseGimmick::Initialize(common, modelName);

    // コインはプレイヤーだけが拾える球トリガーとして初期化します。
    SetCollisionAttribute(engine::collisionCategories::Get("trigger"));
    SetCollisionMask(engine::collisionCategories::Get("player"));
    SetColliderType(engine::ColliderType::kSphere);
    SetCollisionRadius(1.0f);
    SetColor({1.0f, 0.9f, 0.0f, 1.0f});
    SetScale({0.6f, 0.6f, 0.15f});

    // 一時ドロップの速度や期限は生成後にConfigureTemporaryDrop()で設定する。ここでは配置コインとして初期化する。
    isCollected_ = false;
    isTemporaryDrop_ = false;
    collectAnimationTimer_ = 0.0f;
    dropAge_ = 0.0f;
    dropLifetime_ = 0.0f;
    dropBlinkStartTime_ = 0.0f;
    dropGroundY_ = GetTranslate().y;
    dropGroundOffset_ = 0.0f;
    dropSettleTimer_ = 0.0f;
    dropVelocity_ = {0.0f, 0.0f, 0.0f};
    collectStartPosition_ = GetTranslate();
    collectStartScale_ = GetScale();

    SetClassName("Gimmick");
    SetGimmickType("Coin");

    // 配置コインを種類一覧へ登録する。一時ドロップの速度や寿命は生成側が設定する。
    using Self = GimmickCoin;
    engine::ObjectPropertyDefinition<Self> properties(*this, kTypeId, "コイン",
        "配置用のコインです。一時ドロップの寿命や速度は生成側で設定し、配置用の編集項目には混ぜません。");
}

void GimmickCoin::Update(float deltaTime) {
    // 取得時の跳ね上がりと、一時ドロップの落下・寿命は通常の回転より優先します。
    engine::Vector3 rotate = GetRotation();

    // 取得済みなら待機時の処理を抜け、取得時の位置と縮尺を基準に浮上・回転・消滅を進める。
    if (isCollected_) {
        collectAnimationTimer_ += deltaTime;
        const float t = std::clamp(collectAnimationTimer_ / kCollectAnimationDuration, 0.0f, 1.0f);
        const float easeOut = 1.0f - (1.0f - t) * (1.0f - t);
        const float hop = std::sin(t * kPi);

        // 取得位置から上へ移動し、終盤は縮尺と不透明度を落としてから遅延削除する。
        engine::Vector3 position = collectStartPosition_;
        position.y += 1.25f * easeOut + 0.25f * hop;
        SetTranslate(position);

        rotate.y += (rotationSpeed_ + 18.0f) * deltaTime;
        rotate.z += 10.0f * deltaTime;
        SetRotation(rotate);

        const float popScale = 1.0f + 0.18f * hop;
        const float vanish = 1.0f - std::clamp((t - 0.55f) / 0.45f, 0.0f, 1.0f);
        SetScale({collectStartScale_.x * popScale * vanish, collectStartScale_.y * popScale * vanish,
                  collectStartScale_.z * popScale * vanish});
        SetColor({1.0f, 0.92f, 0.18f, vanish});

        // 縮小演出が完了した時点で、シーンに遅延削除を依頼します。
        if (t >= 1.0f) {
            SetIsVisible(false);
            SetDead(true);
            RequestSelfRemove();
        }

        BaseGimmick::Update(deltaTime);
        return;
    }

    // 未取得の一時ドロップでは、通常の回転より先に落下と寿命を更新する。
    if (isTemporaryDrop_) {
        UpdateTemporaryDrop(deltaTime);

        // 寿命で削除を依頼したフレームは、共通処理だけ実行して回転を止める。
        if (IsDead()) {
            BaseGimmick::Update(deltaTime);
            return;
        }
    }

    rotate.y += rotationSpeed_ * deltaTime;

    // Y軸角度が1周を超えたフレームは2πラジアンを1回引く。
    if (rotate.y > kPi * 2.0f) {
        rotate.y -= kPi * 2.0f;
    }

    SetRotation(rotate);

    BaseGimmick::Update(deltaTime);
}

// 初速、秒単位の寿命と点滅予告時間、接地面のY座標を一時ドロップに設定する。
void GimmickCoin::ConfigureTemporaryDrop(const engine::Vector3& initialVelocity, float lifetime, float blinkStartTime,
                                         float groundY) {
    // モデルの底面と地面を揃え、落下中の見た目が地形へ埋まらないようにします。
    isTemporaryDrop_ = true;
    dropVelocity_ = initialVelocity;
    dropLifetime_ = (std::max)(0.2f, lifetime);
    dropBlinkStartTime_ = std::clamp(blinkStartTime, 0.0f, dropLifetime_);
    dropAge_ = 0.0f;
    // 現在の姿勢でワールドAABBを求め、接地面の高さをコイン原点の高さに変換する。
    UpdateLocalMatrix();
    UpdateWorldMatrix();
    const engine::Aabb bounds = GetModelWorldAabb();
    dropGroundOffset_ = (std::max)(0.03f, GetTranslate().y - bounds.min.y + 0.03f);
    dropGroundY_ = groundY + dropGroundOffset_;
    dropSettleTimer_ = 0.0f;
    SetColor({1.0f, 0.92f, 0.18f, 1.0f});
    SetIsVisible(true);
}

void GimmickCoin::UpdateTemporaryDrop(float deltaTime) {
    // 落下中のコインは地面への接触後に減速し、期限直前だけ点滅させます。
    dropAge_ += deltaTime;

    // 寿命に達したら取得判定と表示を無効にし、そのフレームの物理更新を止めます。
    if (dropAge_ >= dropLifetime_) {
        SetCollisionAttribute(0);
        SetCollisionMask(0);
        SetIsVisible(false);
        SetDead(true);
        RequestSelfRemove();
        return;
    }

    engine::Vector3 position = GetTranslate();
    // 水平移動に追従して地面を探し直し、モデルの下端が接する原点高さに換算します。
    const engine::Vector3 groundSample = {position.x, dropGroundY_ - dropGroundOffset_, position.z};
    dropGroundY_ = GroundEffectLocator::ResolveGroundPosition(groundSample).y + dropGroundOffset_;

    // 最初は重力と反発を適用し、鉛直速度が弱くなった後は水平摩擦だけを残します。
    if (dropSettleTimer_ <= 0.0f) {
        dropVelocity_.y -= kDropGravity * deltaTime;
        position += dropVelocity_ * deltaTime;

        // 落下後の原点がモデル底面を接地させる高さ以下なら、接地位置まで引き戻す。
        if (position.y <= dropGroundY_) {
            position.y = dropGroundY_;

            // 接地時の鉛直速度の絶対値が0.45を超える間は、減速させて跳ね返す。
            if (std::abs(dropVelocity_.y) > kDropStopSpeed) {
                dropVelocity_.y = -dropVelocity_.y * kDropBounceRate;
                dropVelocity_.x *= kDropGroundFriction;
                dropVelocity_.z *= kDropGroundFriction;
            // 接地時の鉛直速度が閾値以下なら跳ね返りを終え、次回から水平移動だけを更新する。
            } else {
                dropVelocity_.y = 0.0f;
                dropSettleTimer_ = 0.01f;
            }
        }
    // 跳ね返りを終えた後は水平速度にだけ摩擦をかけて滑らせる。
    } else {
        dropSettleTimer_ += deltaTime;
        dropVelocity_.x *= std::pow(kDropGroundFriction, deltaTime * 18.0f);
        dropVelocity_.z *= std::pow(kDropGroundFriction, deltaTime * 18.0f);
        position.x += dropVelocity_.x * deltaTime;
        position.z += dropVelocity_.z * deltaTime;
    }

    SetTranslate(position);

    // 設定した残り時間に入ったら、消滅が近いほど点滅を速めます。
    const float remaining = dropLifetime_ - dropAge_;

    // 点滅予告時間が正で、寿命の残り時間がその範囲に入った場合だけ点滅する。
    if (dropBlinkStartTime_ > 0.0f && remaining <= dropBlinkStartTime_) {
        const float blinkProgress = 1.0f - std::clamp(remaining / dropBlinkStartTime_, 0.0f, 1.0f);
        const float blinkSpeed = 8.0f + blinkProgress * 18.0f;
        const bool visible = std::sin(dropAge_ * blinkSpeed) >= -0.25f;
        SetIsVisible(visible);
        const float alpha = visible ? (0.45f + 0.55f * (1.0f - blinkProgress * 0.35f)) : 0.0f;
        SetColor({1.0f, 0.92f, 0.18f, alpha});
    // 点滅が無効か予告区間に入る前なら、不透明表示を維持する。
    } else {
        SetIsVisible(true);
        SetColor({1.0f, 0.92f, 0.18f, 1.0f});
    }
}

// 未取得のコインにプレイヤー属性の相手が触れた場合に取得を成立させ、trueを返す。
bool GimmickCoin::OnCollision(engine::Object3D* other) {
    // 取得済みなら同じ接触から枚数を二度加算しません。
    if (isCollected_) {
        return false;
    }

    // 衝突マスクに加え、通知された相手にプレイヤー属性が含まれることを確認する。
    if (other->GetCollisionAttribute() & engine::collisionCategories::Get("player")) {
        Collect();
        return true;
    }

    return false;
}

void GimmickCoin::Collect() {
    // 取得済みなら演出を再開せず、所持コイン数も増やさない。
    if (isCollected_) {
        return;
    }

    // 取得時の姿勢を演出の基準として保存し、演出中は触れ直せないよう衝突を止める。
    isCollected_ = true;
    collectAnimationTimer_ = 0.0f;
    collectStartPosition_ = GetTranslate();
    collectStartScale_ = GetScale();
    SetCollisionAttribute(0);
    SetCollisionMask(0);

    GameDataManager::GetInstance()->AddCoin(1);

    // 所持コインの100枚繰り上がりとは別に、シーン再生中は成立した取得をリザルト集計へ伝える。
    if (auto* scenes = engine::SceneManager::GetInstance(); scenes && scenes->IsPlaying()) {
        // GamePlaySceneの再生中だけ、ステージ内の取得数へ加算する。
        if (auto* gameplay = dynamic_cast<GamePlayScene*>(scenes->GetCurrentScene())) {
            gameplay->RecordStageCoinPickup();
        }
    }

    const std::int32_t currentCoins = GameDataManager::GetInstance()->GetCoins();
    const std::int32_t currentLives = GameDataManager::GetInstance()->GetLives();
    engine::DebugConsole::GetInstance()->AddLog("Coin Collected! (" + std::to_string(currentCoins) +
                                        "/100) Lives: " + std::to_string(currentLives));
}

void GimmickCoin::RequestSelfRemove() {
    // 描画・衝突の走査中に直接破棄せず、シーンの遅延削除へ依頼します。
    engine::BaseScene* scene = engine::SceneManager::GetInstance() ? engine::SceneManager::GetInstance()->GetCurrentScene() : nullptr;

    // 現在のシーンを取得できるときだけ削除依頼を渡す。
    if (scene) {
        scene->RequestRemoveObject(this);
    }
}

void GimmickCoin::CaptureReplayCustomState(json& state) const {
    // 取得演出と一時ドロップの進行を保存し、Replay 再開後も同じ位置から続けます。
    BaseGimmick::CaptureReplayCustomState(state);
    state["coinCollected"] = isCollected_;
    state["coinTemporaryDrop"] = isTemporaryDrop_;
    state["coinRotationSpeed"] = rotationSpeed_;
    state["coinCollectAnimationTimer"] = collectAnimationTimer_;
    state["coinDropAge"] = dropAge_;
    state["coinDropLifetime"] = dropLifetime_;
    state["coinDropBlinkStartTime"] = dropBlinkStartTime_;
    state["coinDropGroundY"] = dropGroundY_;
    state["coinDropGroundOffset"] = dropGroundOffset_;
    state["coinDropSettleTimer"] = dropSettleTimer_;
    state["coinDropVelocity"] = Vector3ToReplayJson(dropVelocity_);
    state["coinCollectStartPosition"] = Vector3ToReplayJson(collectStartPosition_);
    state["coinCollectStartScale"] = Vector3ToReplayJson(collectStartScale_);
}

void GimmickCoin::RestoreReplayCustomState(const json& state) {
    // 旧記録などにないキーは現在値を保持し、存在する項目だけ読み戻す。
    BaseGimmick::RestoreReplayCustomState(state);
    isCollected_ = state.value("coinCollected", isCollected_);
    isTemporaryDrop_ = state.value("coinTemporaryDrop", isTemporaryDrop_);
    rotationSpeed_ = state.value("coinRotationSpeed", rotationSpeed_);
    collectAnimationTimer_ = state.value("coinCollectAnimationTimer", collectAnimationTimer_);
    dropAge_ = state.value("coinDropAge", dropAge_);
    dropLifetime_ = state.value("coinDropLifetime", dropLifetime_);
    dropBlinkStartTime_ = state.value("coinDropBlinkStartTime", dropBlinkStartTime_);
    dropGroundY_ = state.value("coinDropGroundY", dropGroundY_);
    dropGroundOffset_ = state.value("coinDropGroundOffset", dropGroundOffset_);
    dropSettleTimer_ = state.value("coinDropSettleTimer", dropSettleTimer_);

    // 落下速度を記録していた場合だけ、3要素配列から復元する。
    if (state.contains("coinDropVelocity")) {
        dropVelocity_ = ReplayJsonToVector3(state["coinDropVelocity"], dropVelocity_);
    }

    // 取得演出の開始位置が保存されている場合だけ復元する。
    if (state.contains("coinCollectStartPosition")) {
        collectStartPosition_ = ReplayJsonToVector3(state["coinCollectStartPosition"], collectStartPosition_);
    }

    // 取得演出の開始縮尺が保存されている場合だけ復元する。
    if (state.contains("coinCollectStartScale")) {
        collectStartScale_ = ReplayJsonToVector3(state["coinCollectStartScale"], collectStartScale_);
    }
}

std::unique_ptr<engine::Object3D> GimmickCoin::Clone() const {
    // 複製先の描画資源を初期化した上で、設定されたコインの見た目を引き継ぎます。
    auto newObj = std::make_unique<GimmickCoin>();
    assert(GetObjectCommon() != nullptr);
    newObj->Initialize(GetObjectCommon(), GetModelName());
    newObj->CopyFrom(this);
    return newObj;
}
