#define NOMINMAX
#include "MagmaFireColumnAttack.h"

#include "game/actor/enemy/boss/magma/EnemyMagmaSlime.Internal.h"
#include "MeshRenderer.h"

#include <algorithm>
#include <cmath>

using namespace enemyMagmaSlimeImplementation;

void MagmaFireColumnAttack::BeginWindup() {
    // 予兆を始める位置に表示物を作り、以降の追従は UpdateWindup() で進める。
    PrepareFireColumnTargets();
    CreateFireColumnSigils();
}

void MagmaFireColumnAttack::UpdateWindup(float deltaTime, const EnemyAttackDefinition&, float) {
    // 今フレームの照準から柱の位置を求め、地面の魔法陣を合わせる。
    PrepareFireColumnTargets();
    UpdateFireColumnSigils(deltaTime);
}

void MagmaFireColumnAttack::PrepareFireColumnTargets() {
    const EnemyAttackDefinition& attack = boss_.GetAttackDefinition(kFireColumnAttackId);
    const engine::Vector3 casterGround = boss_.FindGroundPoint(boss_.GetTranslate());
    engine::Vector3 toTarget = boss_.lockedTargetPosition_ - casterGround;
    const float targetDistance = std::sqrt(toTarget.x * toTarget.x + toTarget.z * toTarget.z);
    const engine::Vector3 forward = NormalizePlanar(boss_.lockedDirection_);

    // 炎柱の外周は中央の攻撃半径より広く取り、3本の柱と線を読み分けやすくします。
    const float orbitRadius = attack.radius * 1.6f;
    const engine::Aabb bounds = boss_.GetModelWorldAabb();
    const float bossRadius =
        (std::max)({(bounds.max.x - bounds.min.x) * 0.5f, (bounds.max.z - bounds.min.z) * 0.5f, boss_.baseScale_.x * 0.84f});
    // 最低距離をボスの大きさと炎柱の広がりから求め、至近距離でも柱を本体から離して置く。
    const float maxDistance = (std::max)(attack.maxRange, 1.0f);
    const float minimumDistance =
        (std::min)(maxDistance, (std::max)(attack.minRange, bossRadius + orbitRadius * 0.5f + attack.radius + 0.6f));
    const float distance = std::clamp(targetDistance, minimumDistance, maxDistance);
    toTarget = (targetDistance > 0.001f ? NormalizePlanar(toTarget) : forward) * distance;
    fireColumnCenter_ = boss_.FindGroundPoint(casterGround + engine::Vector3{toTarget.x, 0.0f, toTarget.z});
    const engine::Vector3 side = {forward.z, 0.0f, -forward.x};

    for (std::size_t index = 0; index < fireColumnOuterPositions_.size(); ++index) {
        const float angle = static_cast<float>(index) * (2.0f * kPi / 3.0f);
        fireColumnOuterPositions_[index] = boss_.FindGroundPoint(
            fireColumnCenter_ + forward * (std::cos(angle) * orbitRadius) + side * (std::sin(angle) * orbitRadius));
    }
}

void MagmaFireColumnAttack::CreateFireColumnSigils() {
    // 地面の魔法陣と三辺の接続線を個別に持ち、予兆の組み立て順を表現する。
    // 3D共通基盤が取得できない場合は、紋章も接続線も生成できない。
    if (!boss_.GetObjectCommon())
        return;
    for (std::size_t index = 0; index < fireColumnSigils_.size(); ++index) {
        auto sigil = std::make_unique<engine::EffectObject3D>();
        sigil->Initialize(boss_.GetObjectCommon());
        // 紋章データを読めない枠は配置せず、他の枠の準備を続ける。
        if (!sigil->LoadFromJson(kFireChantEffect))
            continue;
        sigil->SetName("MagmaSlime_FireColumnSigil_" + std::to_string(index));
        sigil->SetBlendMode(engine::BlendMode::kAdd);
        sigil->SetRevealProgress(0.0f);
        sigil->SetIsVisible(false);
        fireColumnSigils_[index] = std::move(sigil);
    }

    // 接続線は指定した演出を読み込めた辺だけ、線の始点から伸びる設定で登録する。
    for (std::size_t index = 0; index < fireColumnLinks_.size(); ++index) {
        auto link = std::make_unique<engine::EffectObject3D>();
        link->Initialize(boss_.GetObjectCommon());
        // 接続線のデータが無い辺だけを省き、火柱の進行と他の辺の準備は続ける。
        if (!link->LoadFromJson(kFireColumnLinkEffect)) {
            continue;
        }
        link->SetName("MagmaSlime_FireColumnLink_" + std::to_string(index));
        link->SetBlendMode(engine::BlendMode::kAdd);
        link->SetRevealMode(1);
        link->SetRevealProgress(0.0f);
        link->SetIsVisible(false);
        fireColumnLinks_[index] = std::move(link);
    }
}

void MagmaFireColumnAttack::UpdateFireColumnSigils(float deltaTime) {
    // 外周の円を詠唱中に順次開き、中央の円は発動後に主柱の直前まで開く。
    const EnemyAttackDefinition& attack = boss_.GetAttackDefinition(kFireColumnAttackId);
    const bool windingUp = boss_.attackState_ == EnemyMagmaSlime::AttackState::kWindup;
    const float windupProgress =
        windingUp ? 1.0f - std::clamp(boss_.attackTimer_ / (std::max)(boss_.attackStateDuration_, 0.01f), 0.0f, 1.0f) : 1.0f;
    const float elapsed = windingUp ? 0.0f : (std::max)(0.0f, boss_.attackStateDuration_ - boss_.attackTimer_);
    const float circleStart = boss_.attackStateDuration_ * 0.22f;
    const float blastStart = boss_.attackStateDuration_ * 0.49f;
    const float fade = windingUp ? 1.0f : SmoothStep01(std::clamp(boss_.attackTimer_ / 0.95f, 0.0f, 1.0f));

    for (std::size_t index = 0; index < fireColumnSigils_.size(); ++index) {
        engine::EffectObject3D* sigil = fireColumnSigils_[index].get();
        // 作れなかった紋章の更新を飛ばし、残りの円を動かす。
        if (!sigil)
            continue;
        const bool center = index == fireColumnOuterPositions_.size();
        const float assembly =
            center ? (windingUp
                          ? 0.0f
                          : SmoothStep01(std::clamp((elapsed - circleStart) / (blastStart - circleStart), 0.0f, 1.0f)))
                   : SmoothStep01(std::clamp((windupProgress - index * 0.15f) / 0.55f, 0.0f, 1.0f));
        const engine::Vector3 ground = center ? fireColumnCenter_ : fireColumnOuterPositions_[index];

        // 元の平面は2.4m幅なので、魔法陣の半径を炎柱と判定の半径に揃えます。
        const float scale = attack.radius * (center ? (1.0f / 1.2f) : 0.31f);
        sigil->Update(deltaTime);
        sigil->SetRevealProgress(assembly);
        sigil->SetIsVisible(assembly > 0.005f && fade > 0.01f);
        sigil->SetTranslate(ground + engine::Vector3{0.0f, 0.09f, 0.0f});
        sigil->SetRotation({0.0f, boss_.idleTimer_ * (center ? 0.38f : -0.24f), 0.0f});
        sigil->SetScale({scale, 1.0f, scale});
        sigil->SetColor({1.0f, 0.75f, 0.36f, (0.28f + assembly * 0.45f) * fade});
        sigil->SetIntensity(1.25f + assembly * 0.45f);
        sigil->UpdateLocalMatrix();
        sigil->UpdateWorldMatrix();
    }

    // 外周円が描かれ始めてから、隣り合う二点の間の線を伸ばす。
    const float linkReveal = SmoothStep01(std::clamp((windupProgress - 0.38f) / 0.52f, 0.0f, 1.0f));

    for (std::size_t index = 0; index < fireColumnLinks_.size(); ++index) {
        engine::EffectObject3D* link = fireColumnLinks_[index].get();
        // 作れなかった辺は位置や角度を更新しない。
        if (!link)
            continue;
        const engine::Vector3& a = fireColumnOuterPositions_[index];
        const engine::Vector3& b = fireColumnOuterPositions_[(index + 1) % fireColumnOuterPositions_.size()];
        const engine::Vector3 delta = b - a;
        const float length = std::sqrt(delta.x * delta.x + delta.z * delta.z);
        const float yaw = std::atan2(-delta.z, delta.x);
        link->Update(deltaTime);
        link->SetRevealProgress(linkReveal);
        link->SetIsVisible(linkReveal > 0.005f && fade > 0.01f);
        link->SetTranslate({(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f + 0.12f, (a.z + b.z) * 0.5f});
        link->SetRotation({0.0f, yaw, 0.0f});
        link->SetScale({length / 2.4f, 1.0f, 0.46f});
        link->SetColor({1.0f, 0.54f, 0.16f, 0.70f * fade});
        link->SetIntensity(1.7f);
        link->UpdateLocalMatrix();
        link->UpdateWorldMatrix();
    }
}

// 主柱の周期を初期化して狙い点を決め、個別の炎柱を発生前の非表示状態で用意する。
void MagmaFireColumnAttack::BeginActive() {
    fireColumnDamageTimer_ = 0.0f;
    PrepareFireColumnTargets();

    for (std::size_t index = 0; index < fireColumnVisuals_.size(); ++index) {
        auto& flame = fireColumnVisuals_[index];
        flame = boss_.CreateMagmaVisual("MagmaSlime_FireColumn_" + std::to_string(index), "Primitives/cylinder",
                                  engine::MaterialType::kFire, {1.0f, 0.44f, 0.06f, 0.82f}, 3.0f);
        // 柱を生成できた場合にだけ、取得できた描画パラメーターへ円筒内の炎の設定を渡す。
        if (flame) {
            // モデルが描画器を持つ場合だけ、その材質を設定できるか確認する。
            if (engine::MeshRenderer* renderer = flame->GetMeshRenderer()) {
                // GPU用の材質データがあれば、柱の内外で炎の揺れ方を変える。
                if (engine::MeshRenderer::WaterParamForGpu* fire = renderer->GetWaterParamData()) {
                    // 閉じたメッシュの内部に連続した炎柱を描きます。
                    fire->effectType = 6.0f;
                    fire->waveSpeed = index < 3 ? 1.35f : 1.55f;
                    fire->waveFrequency = index < 3 ? 2.2f : 2.6f;
                    fire->waveHeight = index < 3 ? 0.32f : 0.42f;
                    fire->effectScale = 1.0f;
                    fire->effectSoftness = 0.0f;
                    fire->effectIntensity = index < 3 ? 0.90f : 1.05f;
                    fire->billboardScale = 1.0f;
                    fire->effectScaleX = 1.0f;
                    fire->effectScaleY = 1.0f;
                    fire->effectScaleZ = 1.0f;
                    fire->uvOffsetX = 2.73f * static_cast<float>(index + 1);
                    fire->uvOffsetY = 4.17f * static_cast<float>(index + 1);
                }
            }

            flame->SetIsVisible(false);
        }
    }
}

// 炎柱の実行時間を基に、発生順、終盤の消散、火の粉と主柱のダメージを進める。
void MagmaFireColumnAttack::UpdateActive(float deltaTime, engine::Vector3& velocity) {
    // 柱を更新する間は術者の水平移動を止め、鉛直速度を引き継ぐ。
    velocity.x = 0.0f;
    velocity.z = 0.0f;

    // 発動からの経過秒で各柱の出現と消散を決める。
    const EnemyAttackDefinition& attack = boss_.GetAttackDefinition(kFireColumnAttackId);
    const float elapsed = (std::max)(0.0f, boss_.attackStateDuration_ - boss_.attackTimer_);
    const float outerSpacing = boss_.attackStateDuration_ * 0.09f;
    const float blastStart = boss_.attackStateDuration_ * 0.49f;
    const float ending = SmoothStep01(std::clamp(boss_.attackTimer_ / 0.85f, 0.0f, 1.0f));
    const float dissolve = SmoothStep01(std::clamp(1.0f - boss_.attackTimer_ / 1.05f, 0.0f, 1.0f));

    // 三本を順に立て、中央の紋章が完成してから主柱を噴き上げます。
    for (std::size_t index = 0; index < fireColumnVisuals_.size(); ++index) {
        engine::Object3D* flame = fireColumnVisuals_[index].get();
        // 作れなかった柱には表示や噴き出しの粒子を適用しない。
        if (!flame)
            continue;
        const bool center = index == fireColumnOuterPositions_.size();
        const float start = center ? blastStart : static_cast<float>(index) * outerSpacing;
        const float age = elapsed - start;
        const float rise = SmoothStep01(std::clamp(age / (center ? 0.56f : 0.36f), 0.0f, 1.0f));
        const float envelope = ending;

        // シェーダー内の実際の炎半径は立体メッシュ半幅のおよそ0.62倍です。
        const float radius = attack.radius * (center ? 0.81f : 0.31f);
        const float height = center ? 18.0f : 12.5f;
        const engine::Vector3 ground = center ? fireColumnCenter_ : fireColumnOuterPositions_[index];

        // 柱ごとの発生時刻をまたいだフレームだけ、地面から噴き出す衝撃を出す。
        if (age > 0.0f && age - deltaTime <= 0.0f) {
            boss_.EmitDirectedPreset(kImpactPreset, ground + engine::Vector3{0.0f, 0.12f, 0.0f}, {0.0f, 1.0f, 0.0f},
                               center ? 1.75f : 0.90f);
        }

        const float activeHeight = height * rise;
        const float flicker = 1.0f + 0.035f * std::sin(boss_.idleTimer_ * 12.0f + index * 1.7f);
        flame->SetTranslate(ground + engine::Vector3{0.0f, activeHeight * 0.5f, 0.0f});
        flame->SetScale({radius * 2.0f * flicker, activeHeight * 0.5f, radius * 2.0f * flicker});
        flame->SetColor({1.0f, center ? 0.58f : 0.38f, 0.035f, (center ? 0.94f : 0.75f) * envelope});

        // 材質の描画パラメーターを取得できた場合だけ、この柱固有の消散率を渡す。
        if (engine::MeshRenderer* renderer = flame->GetMeshRenderer()) {
            // 材質領域を取得できる柱にだけ、消散の値を書き込む。
            if (engine::MeshRenderer::WaterParamForGpu* fire = renderer->GetWaterParamData()) {
                // 炎柱だけでディゾルブ進行値として使い、下部から徐々にほどけさせます。
                fire->effectSoftness = dissolve;
            }
        }

        flame->SetIsVisible(age > 0.0f && rise > 0.01f && envelope > 0.01f);
        flame->Update(deltaTime);
        flame->UpdateWorldMatrix(true);
    }

    UpdateFireColumnSigils(deltaTime);

    // 粒子の発生間隔を過ぎて残りが0.78秒より長い場合だけ、立ち上がった柱に火の粉を足す。
    if (boss_.effectTimer_ <= 0.0f && boss_.attackTimer_ > 0.78f) {
        // 外周と中央の柱に使う火の粉を同じ設定から選ぶ。
        const char* streamPreset = magmaAttackVfx::kFireColumn.Resolve(&attack);
        const float layerY = (static_cast<std::int32_t>(elapsed / 0.16f) % 2 == 0) ? 2.0f : 6.0f;

        for (std::size_t index = 0; index < fireColumnOuterPositions_.size(); ++index) {
            // 各外周柱が立ち始める時刻までは、その場所に火の粉を出さない。
            if (elapsed <= static_cast<float>(index) * outerSpacing)
                continue;
            boss_.EmitDirectedPreset(streamPreset, fireColumnOuterPositions_[index] + engine::Vector3{0.0f, layerY, 0.0f},
                               {0.0f, 1.0f, 0.0f}, 0.82f);
        }

        // 主柱の開始後に、中心と外縁の両方から火の粉を出す。
        if (elapsed >= blastStart) {
            boss_.EmitDirectedPreset(streamPreset, fireColumnCenter_ + engine::Vector3{0.0f, layerY + 1.0f, 0.0f},
                               {0.0f, 1.0f, 0.0f}, 1.16f);
            for (std::int32_t sparkIndex = 0; sparkIndex < 3; ++sparkIndex) {
                const float angle = boss_.idleTimer_ * 0.95f + static_cast<float>(sparkIndex) * (2.0f * kPi / 3.0f);
                const engine::Vector3 rim = {
                    std::cos(angle) * attack.radius * 0.77f,
                    layerY + 0.8f,
                    std::sin(angle) * attack.radius * 0.77f,
                };

                boss_.EmitDirectedPreset(streamPreset, fireColumnCenter_ + rim, {0.0f, 1.0f, 0.0f}, 1.05f);
            }
        }

        boss_.effectTimer_ += 0.16f;
    }

    // 命中は中央のみ。主柱開始後0.22秒から残り0.30秒まで、再判定間隔が経過した場合に調べる。
    fireColumnDamageTimer_ -= deltaTime;

    // 主柱が立ち上がり、消散前で、再判定できる時刻にだけ中央で命中を調べる。
    if (elapsed >= blastStart + 0.22f && boss_.attackTimer_ > 0.30f && fireColumnDamageTimer_ <= 0.0f) {
        boss_.DamageTargetAt(fireColumnCenter_, attack.radius + (boss_.GetTarget() ? boss_.GetTarget()->GetCollisionRadius() : 0.0f),
                       attack.damage, {boss_.lockedDirection_.x * 4.0f, 6.0f, boss_.lockedDirection_.z * 4.0f},
                       attack.statusDuration, attack.statusTickInterval, attack.statusTickDamage);
        fireColumnDamageTimer_ = 0.52f;
    }
}

void MagmaFireColumnAttack::BeginRecovery() {
    // 硬直に入ったフレームで、柱と地点の予兆を片付ける。
    ClearVisuals();
}

void MagmaFireColumnAttack::ClearVisuals() {
    // 通常の終了と中断で共通の表示物を解放する。
    for (auto& flame : fireColumnVisuals_) {
        flame.reset();
    }
    for (auto& sigil : fireColumnSigils_) {
        sigil.reset();
    }
    for (auto& link : fireColumnLinks_) {
        link.reset();
    }
}

bool MagmaFireColumnAttack::HasSpecialVisuals() const {
    // 特殊材質パスを要求する目印として、先頭の柱の生成状態を使う。
    return fireColumnVisuals_[0] != nullptr;
}

void MagmaFireColumnAttack::DrawSpecialVisuals(std::uint32_t depthSrvHandle, std::uint32_t grabSrvHandle) {
    // 表示中の柱を最終カメラへ合わせ、火炎材質のパスに出す。
    for (const std::unique_ptr<engine::Object3D>& flame : fireColumnVisuals_) {
        if (flame && flame->GetIsVisible()) {
            flame->RefreshRenderCameraData();
            flame->DrawFire(depthSrvHandle, grabSrvHandle);
        }
    }
}

void MagmaFireColumnAttack::DrawTransparent(ID3D12Resource* pointLightResource, ID3D12Resource* spotLightResource) {
    // 各地点の魔法陣と接続線は、実体があり表示状態の場合だけ現在のカメラへ揃えて描きます。
    for (const auto& sigil : fireColumnSigils_) {
        if (sigil && sigil->GetIsVisible()) {
            sigil->RefreshRenderCameraData();
            sigil->Draw(pointLightResource, spotLightResource);
        }
    }

    for (const auto& link : fireColumnLinks_) {
        if (link && link->GetIsVisible()) {
            link->RefreshRenderCameraData();
            link->Draw(pointLightResource, spotLightResource);
        }
    }
}

void MagmaFireColumnAttack::DrawTransparentForCamera(engine::Camera* camera, ID3D12Resource* pointLightResource,
                                                     ID3D12Resource* spotLightResource,
                                                     std::int32_t previewBufferIndex) {
    // 指定カメラでも、魔法陣を先に描いてから接続線を重ねる。
    for (const auto& sigil : fireColumnSigils_) {
        if (sigil && sigil->GetIsVisible()) {
            sigil->DrawForCamera(camera, pointLightResource, spotLightResource, previewBufferIndex);
        }
    }
    for (const auto& link : fireColumnLinks_) {
        if (link && link->GetIsVisible()) {
            link->DrawForCamera(camera, pointLightResource, spotLightResource, previewBufferIndex);
        }
    }
}
