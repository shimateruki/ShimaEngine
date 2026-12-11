#pragma once
#include <cstdint>
#ifdef USE_IMGUI
#include "SceneManager.h"
#include "Player.h"
#include "Camera.h"
#include "CollisionManager.h"
#include "CollisionConfig.h"
#include "WinApp.h"
#include <fstream>
#include <stdexcept>

// 専用プロセスで実際の追従カメラとプレイヤー接触を検証する。
namespace cameraBarrierRuntimeProbe {
inline bool Enabled() { return GetEnvironmentVariableA("CG2_CAMERA_BARRIER_TEST", nullptr, 0) > 0; }
inline void Require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
inline void Run(engine::BaseScene* scene, bool isSelect, std::ostream& log) {
    auto* common = scene->GetObject3DCommon();
    auto target = std::make_unique<engine::Object3D>(); target->Initialize(common);
    target->SetClassName("Player"); target->SetTranslate({0, 1000, 0}); target->UpdateWorldMatrix(true);
    auto wall = std::make_unique<engine::Object3D>(); wall->Initialize(common);
    wall->SetTranslate({0, 1002, -4});
    engine::Object3D::ColliderConfig box; box.type = engine::ColliderType::kAabb; box.size = {4, 4, 0.5f};
    wall->SetColliderConfig(box); wall->SetCollisionAttribute(engine::collisionCategories::Get("ground"));
    wall->SetCollisionMask(~0u); wall->UpdateWorldMatrix(true);
    auto rear = std::make_unique<engine::Object3D>(); rear->Initialize(common);
    rear->SetTranslate({0, 1002, -8}); rear->SetColliderConfig(box);
    rear->SetCollisionAttribute(engine::collisionCategories::Get("ground")); rear->SetCollisionMask(~0u); rear->UpdateWorldMatrix(true);
    auto* collisions = engine::CollisionManager::GetInstance(); collisions->AddObject(wall.get());
    /// <summary>遮蔽検証で使う二つの障害物を、破棄前に衝突管理から登録解除する。</summary>
    struct Unregister {
        engine::CollisionManager* collisions; engine::Object3D* wall; engine::Object3D* rear;
        ~Unregister() { collisions->RemoveObject(wall); collisions->RemoveObject(rear); }
    } unregister{collisions, wall.get(), rear.get()};
    auto eyeZ = [&] {
        engine::Camera camera; camera.Initialize(); camera.SetFollowTarget(target.get());
        camera.SetFollowMode(engine::Camera::FollowMode::kAimable); camera.ConfigAimable(12, 2, {0, 0, 0});
        camera.SetAimCameraSuppressed(true); camera.Update(1.0f/60);
        return camera.GetEye().z;
    };
    auto blocked = [&](float z) { Require(std::abs(z - (wall->GetAabb().max.z + engine::CameraVisibilitySettings{}.collisionRadius + 0.2f)) < 0.01f, "ordinary wall camera correction changed"); };
    auto unchangedRay = [&] {
        const auto hit = collisions->Raycast({0, 1002, 0}, {0, 0, -1}, 12, engine::collisionCategories::Get("ground"));
        Require(hit.isHit && hit.hitObject == wall.get(), "general ray lost barrier collision");
    };
    auto actor = std::make_unique<Player>();
    actor->Initialize(common, engine::InputManager::GetInstance(), scene->GetParticleSystem(), scene->GetSpriteCommon());
    actor->SetEditorInternal(true); actor->SetCollisionAttribute(engine::collisionCategories::Get("player")); actor->SetCollisionMask(~0u);
    engine::Object3D::ColliderConfig actorBox; actorBox.type = engine::ColliderType::kAabb; actorBox.size = {0.5f, 0.5f, 0.5f};
    actor->SetColliderConfig(actorBox); actor->SetScale({1,1,1});
    auto playerBlocked = [&] {
        actor->SetTranslate({0, 1002, -3.5f}); actor->UpdateWorldMatrix(true); actor->SetVelocity({0,0,-8});
        Require(actor->OnCollision(wall.get()), "player no longer contacts barrier");
        Require(actor->GetTranslate().z > -3.4f && actor->GetVelocity().z > -0.01f, "player can pass through barrier");
    };
    // 可視性や透明度で一括除外せず、指定した種類だけを外す。
    wall->SetClassName("Model"); wall->SetGimmickType(""); blocked(eyeZ());
    wall->SetIsVisible(false); wall->SetColor({1,1,1,0}); blocked(eyeZ());
    wall->SetCollisionMask(0);
    Require(std::abs(eyeZ()+12) < 0.01f, "disabled collision mask unexpectedly blocked camera");
    wall->SetCollisionMask(~0u);
    wall->SetGimmickType("PrismBarrier");
    Require(std::abs(eyeZ()+12) < 0.01f, "prism barrier still pushes camera");
    unchangedRay(); playerBlocked();
    collisions->AddObject(rear.get());
    const float behindBarrier = eyeZ();
    Require(std::abs(behindBarrier - (rear->GetAabb().max.z + engine::CameraVisibilitySettings{}.collisionRadius + 0.2f)) < 0.01f, "excluded barrier hid ordinary wall behind it");
    collisions->RemoveObject(rear.get());
    wall->SetGimmickType(""); wall->SetClassName("InvisibleBox");
    if (isSelect) Require(std::abs(eyeZ()+12) < 0.01f, "select invisible collider still pushes camera");
    else blocked(eyeZ());
    unchangedRay(); playerBlocked();
    wall->SetClassName("Model"); blocked(eyeZ());
    log << "OK " << (isSelect ? "SELECT" : "GAMEPLAY")
        << ": prism camera bypass, scene-specific InvisibleBox, hidden ordinary wall, wall behind barrier, normal ray and player blocking" << std::endl;
}
inline void AfterDraw(engine::SceneManager* manager, const std::string& path) {
    static std::ofstream log(path, std::ios::trunc);
    static std::int32_t sPhase = 0, sFrames = 0;
    static bool sDone = false;
    static ULONGLONG sStarted = GetTickCount64();
    if (sDone || !manager) return;
    auto finish = [&](const std::string& message) { log << message << std::endl; sDone = true; engine::WinApp::CloseNow(); };
    try {
        Require(GetTickCount64()-sStarted < 240000, "camera barrier probe timeout");
        if (manager->IsTransitioning()) return;
        if (sPhase == 0) { manager->ChangeScene("SELECT"); sPhase = 1; return; }
        const bool isSelect = sPhase == 1;
        if (manager->GetCurrentSceneName() != (isSelect ? "SELECT" : "GAMEPLAY") || ++sFrames < 3) return;
        manager->SetIsPlaying(false);
        Run(manager->GetCurrentScene(), isSelect, log);
        if (isSelect) { manager->ChangeScene("GAMEPLAY"); sPhase = 2; sFrames = 0; return; }
        finish("PASS: only camera bypasses prism barriers and SELECT invisible colliders; player blocking retained");
    } catch (const std::exception& error) { finish(std::string("FAIL: ") + error.what()); }
}
}
#endif
