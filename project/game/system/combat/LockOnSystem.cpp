#include "game/system/combat/LockOnSystem.h"

#include "Camera.h"
#include "CameraManager.h"
#include "Player.h"
#include "InputManager.h"
#include "CollisionManager.h"
#include "CollisionConfig.h"
#include "BaseEnemy.h"
#include "SceneManager.h"
#include <algorithm>
#include <cmath>
#include <optional>
#include <tuple>
namespace {
// ロックオンの照準点として、ワールドAABBの中心を返します。
engine::Vector3 AimCenter(engine::Object3D* object) {
    // 原点や固定の高さではなく、サイズ・オフセットを反映した判定中心を狙います。
    const engine::Aabb bounds = object->GetAabb();
    return (bounds.min + bounds.max) * 0.5f;
}

bool Available(engine::Object3D* object) {
    // 照準候補は、敵属性を持つ表示中の敵で、運搬中・死亡・撃破演出中のいずれでもないものに限る。
    auto* enemy = dynamic_cast<BaseEnemy*>(object);
    return enemy && !enemy->IsDead() && enemy->GetIsVisible() && (enemy->GetCollisionAttribute() & engine::collisionCategories::Get("enemy")) &&
           !enemy->IsCarried() && !enemy->IsDefeatEffectPlaying();
}

bool Visible(Player* player, engine::Object3D* target) {
    // プレイヤーと対象の照準中心を結ぶレイで、地形が視線を遮るか調べる。
    const engine::Vector3 start = AimCenter(player);
    const engine::Vector3 delta = AimCenter(target) - start;
    const float distance = engine::Math::Length(delta);
    // 二つの照準点がほぼ同じ位置なら、ゼロに近い方向でレイを作らず見通せると扱う。
    if (distance < 0.001f)
        return true;
    // 視線の遮蔽は地形だけを調べ、照射元のプレイヤーは除外する。
    engine::PhysicsQueryFilter filter;
    filter.mask = engine::collisionCategories::Get("ground");
    filter.ignoredObject = player;
    return !engine::CollisionManager::GetInstance()->Raycast(start, delta / distance, distance, filter).isHit;
}
} // namespace

// カメラとプレイヤーから見える候補を評価し、ロック対象を選びます。対象消失時は照準を解除します。

LockOnSystem::LockOnSystem() = default;
LockOnSystem::~LockOnSystem() = default;
void LockOnSystem::Initialize(engine::InputManager* inputManager) {
    // 入力の所有権は移さず、ロックオン操作の参照先として保持する。
    inputManager_ = inputManager;
}

void LockOnSystem::ResetLockOn(engine::Camera* camera) {
    // 対象参照と見失い時計を同時に消し、カメラ側の追従も解除する。
    const bool active = isLockingOn_;
    isLockingOn_ = false;
    lockOnTarget_ = nullptr;
    lostSightTimer_ = 0;

    // 解除直前までロックオン中でカメラも存在する場合は、現在の見た目の回転を引き継ぎながら追従先を外す。
    if (camera && active) {
        camera->SyncRotationToCurrentView();
        camera->SetLockOnTarget(nullptr);
        // 現在の追従モードもロックオンなら、通常の照準操作へ戻す。
        if (camera->GetFollowMode() == engine::Camera::FollowMode::kLockOn)
            camera->SetFollowMode(engine::Camera::FollowMode::kAimable);
    }
}

void LockOnSystem::Update(const std::vector<std::unique_ptr<engine::Object3D>>& objects, engine::Camera* camera, Player* player,
                          float deltaTime) {
    // プレイヤー・カメラ・入力の参照のいずれかがない場合は、対象や操作を更新できない。
    if (!player || !camera || !inputManager_)
        return;
    // プレイヤー側の攻撃補助は先に無効化し、有効な対象を確認できたフレームだけ戻します。
    player->SetLockOn(false);
    player->SetLockOnAimPoint({}, false);
    // 編集停止中・死亡・演出ロック・ゲート帰還中は、今のロックを解除する。
    if (!engine::SceneManager::GetInstance()->IsPlaying() || player->IsDead() || player->IsCinematicLocked() ||
        player->IsGateReturnAnimationActive()) {
        ResetLockOn(camera);
        return;
    }

    // 停止中や無効な経過時間では、入力切替と見失い判定を進めません。
    if (deltaTime <= 0 || !std::isfinite(deltaTime))
        return;
    // 対象の参照を持ち越している場合は、使う前に現在のシーンで条件を再確認する。
    if (lockOnTarget_) {
        // 対象を参照する前に、シーンに残っていることを確認します。
        const bool exists = std::any_of(objects.begin(), objects.end(),
                                        [&](const auto& object) { return object.get() == lockOnTarget_; });
        // 対象が消えた、照準できなくなった、または解除距離を超えた場合は、追従を解除する。
        if (!exists || !Available(lockOnTarget_) ||
            engine::Math::Length(lockOnTarget_->GetWorldPosition() - player->GetWorldPosition()) >
                kMaxLockOnDistance_ * 1.25f) {
            ResetLockOn(camera);
            return;
        }
    }

    // ロックオンの入力を受けた場合は、現在の状態に応じて開始か解除を選ぶ。
    if (inputManager_->IsActionTriggered("LockOn")) {
        // すでにロック中であれば、その入力は解除として扱う。
        if (isLockingOn_) {
            ResetLockOn(camera);
            return;
        }

        lockOnTarget_ = FindBestTarget(objects, camera, player);
        isLockingOn_ = lockOnTarget_ != nullptr;
    // ロック中に対象送りだけが押された場合は、今のロックを基準に次の候補を探す。
    } else if (isLockingOn_ && inputManager_->IsActionTriggered("LockOnNext")) {
        // 次の候補を見つけたときだけ、対象と見失い時間を更新する。
        if (auto* next = FindBestTarget(objects, camera, player, true)) {
            lockOnTarget_ = next;
            lostSightTimer_ = 0;
        }
    }

    // 有効な対象とのロックが成立していなければ、遮蔽判定やカメラ追従は行わない。
    if (!isLockingOn_ || !lockOnTarget_)
        return;
    const bool visible = Visible(player, lockOnTarget_);

    // 見通せるフレームで待ち時間をリセットし、遮られていた時間だけを連続して数える。
    lostSightTimer_ = visible ? 0 : lostSightTimer_ + deltaTime;

    // 見失った状態が0.5秒連続した場合は、遮蔽の猶予を終えてロックを解除する。
    if (lostSightTimer_ >= 0.5f) {
        ResetLockOn(camera);
        return;
    }

    // 遮蔽の猶予内ではカメラを対象へ向け、攻撃の照準補助は見通せる場合だけ設定します。
    camera->SetFollowMode(engine::Camera::FollowMode::kLockOn);
    camera->SetLockOnTarget(lockOnTarget_);
    player->SetLockOn(true);

    player->SetLockOnAimPoint(AimCenter(lockOnTarget_), visible);
}

engine::Object3D* LockOnSystem::FindBestTarget(const std::vector<std::unique_ptr<engine::Object3D>>& objects,
                                              engine::Camera* camera, Player* player, bool next) {
    struct Candidate {
        engine::Object3D* object;
        float screenX;
        float centerDistanceSquared;
        float playerDistance;
    };

    // 追従を設定するメインカメラとは別に、プレイヤーが見ている画面で候補を並べる。
    const auto* activeCamera = engine::CameraManager::GetInstance()->GetActiveCamera();
    const auto& viewCamera = activeCamera ? *activeCamera : *camera;
    const auto& viewProjection = viewCamera.GetViewProjectionMatrix();
    const auto& projection = viewCamera.GetProjectionMatrix();
    // 横長の画面でも実際の見た目に沿うよう、横のずれを縦と同じ尺度に換算する。
    const float aspect = projection.m[0][0] > 0.0f ? projection.m[1][1] / projection.m[0][0] : 1.0f;
    const auto projectAimCenter = [&viewProjection](engine::Object3D* object) -> std::optional<engine::Vector3> {
        const auto center = AimCenter(object);
        const float w = center.x * viewProjection.m[0][3] + center.y * viewProjection.m[1][3] +
                        center.z * viewProjection.m[2][3] + viewProjection.m[3][3];
        // カメラの後ろや透視除算できない位置は、画面上の並びを作れない。
        if (!std::isfinite(w) || w <= 0.001f) {
            return std::nullopt;
        }

        const auto screen = engine::Math::Transform(center, viewProjection);
        // 有効な投影値だけを使い、画面外のXは対象送りの起点として残す。
        if (!std::isfinite(screen.x) || !std::isfinite(screen.y) || !std::isfinite(screen.z)) {
            return std::nullopt;
        }
        return screen;
    };

    std::vector<Candidate> candidates;
    const auto playerPosition = player->GetWorldPosition();
    for (const auto& object : objects) {
        // 敵以外、死亡・非表示・運搬中・撃破演出中などは、照準候補の評価から外す。
        if (!Available(object.get())) {
            continue;
        }

        // プレイヤー自身にぶら下がっているオブジェクトを、親階層をたどって候補から外す。
        bool owned = false;
        for (auto* parent = object.get(); parent; parent = parent->GetParent()) {
            // 親をたどった先にプレイヤーがいれば、その時点で所有物と判定する。
            if (parent == player) {
                owned = true;
                break;
            }
        }
        // プレイヤーの所有物は距離や投影の評価を省く。
        if (owned) {
            continue;
        }

        const float distance = engine::Math::Length(object->GetWorldPosition() - playerPosition);
        // 取得距離の外やプレイヤーとほぼ重なる敵は、画面位置や遮蔽を調べない。
        if (distance > kMaxLockOnDistance_ || distance < 0.1f) {
            continue;
        }
        const auto screen = projectAimCenter(object.get());
        // 照準点が表示範囲内にある敵だけに絞ってから、プレイヤーとの間の遮蔽を調べる。
        if (!screen || std::abs(screen->x) > 1.0f || std::abs(screen->y) > 1.0f ||
            screen->z < 0.0f || screen->z > 1.0f || !Visible(player, object.get())) {
            continue;
        }
        const float horizontalOffset = screen->x * aspect;
        const float centerDistanceSquared = horizontalOffset * horizontalOffset + screen->y * screen->y;
        candidates.push_back({object.get(), screen->x, centerDistanceSquared, distance});
    }

    // 画面内で見通せる敵がいなければ、新しく取得する対象はない。
    if (candidates.empty()) {
        return nullptr;
    }

    // 最初の取得は画面中央に近い敵を選び、中央から同じだけ離れていれば手前の敵を優先する。
    if (!next) {
        return std::min_element(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
            return std::tie(a.centerDistanceSquared, a.playerDistance) <
                   std::tie(b.centerDistanceSquared, b.playerDistance);
        })->object;
    }

    // 対象送りは押した瞬間の画面で左から右へ巡回する。同じXの敵は手前を先にする。
    std::stable_sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        return std::tie(a.screenX, a.playerDistance) < std::tie(b.screenX, b.playerDistance);
    });
    const auto current = std::find_if(candidates.begin(), candidates.end(), [this](const Candidate& candidate) {
        return candidate.object == lockOnTarget_;
    });
    // 現在の対象も画面内にいれば右隣へ進む。対象が1体だけなら切り替えを発生させない。
    if (current != candidates.end()) {
        const auto index = static_cast<size_t>(current - candidates.begin());
        return candidates.size() == 1 ? nullptr : candidates[(index + 1) % candidates.size()].object;
    }

    // 現在の対象が画面外や遮蔽中なら、その右にいる次の候補へ進む。右にいなければ左端へ戻る。
    const auto currentScreen = projectAimCenter(lockOnTarget_);
    const auto right = currentScreen
        ? std::upper_bound(candidates.begin(), candidates.end(), currentScreen->x,
                           [](float x, const Candidate& candidate) { return x < candidate.screenX; })
        : candidates.end();
    return (right == candidates.end() ? candidates.front() : *right).object;
}
