#pragma once
#include <cstdint>
#ifdef USE_IMGUI
#include "game/scene/tutorial/TutorialScene.h"
#include "game/system/tutorial/TutorialDirector.h"
#include "InputManager.h"
#include "Sprite.h"
#include "TextureManager.h"
#include <fstream>
#include <cmath>

// 専用プロセスだけで実シーン・実テクスチャを使い、入力方式の往復切替を検証します。
namespace tutorialPromptRuntimeProbe {
using json = nlohmann::json;
inline bool Enabled() { return GetEnvironmentVariableA("CG2_TUTORIAL_PROMPT_TEST", nullptr, 0) > 0; }
inline void AfterDraw(engine::SceneManager* manager, const std::string& path) {
    static std::ofstream log(path, std::ios::trunc);
    static bool sRequested = false, sDone = false;
    static ULONGLONG sStarted = GetTickCount64();
    if (sDone) return;
    auto finish = [&](const char* message) { log << message << std::endl; sDone = true; engine::WinApp::CloseNow(); };
    if (GetTickCount64() - sStarted > 180000) { finish("FAIL: tutorial loading timeout"); return; }
    if (manager->IsTransitioning()) return;
    if (!sRequested) { manager->ChangeScene("TUTORIAL"); sRequested = true; return; }
    auto* scene = dynamic_cast<TutorialScene*>(manager->GetCurrentScene());
    if (!scene || !scene->GetPlayer()) return;
    auto* input = engine::InputManager::GetInstance();
    const auto originalInput = input->CaptureReplayState();
    TutorialDirector director;
    if (!director.Initialize(scene, scene->GetPlayer(), input)) { finish("FAIL: tutorial initialization"); return; }
    json flow;
    std::ifstream("Resources/json/tutorial/tutorial_flow.json") >> flow;
    auto* label = scene->GetSpriteByName("tutorial_prompt_label");
    auto* icon = scene->GetSpriteByName("tutorial_prompt_icon_0");
    bool ok = label && icon;
    std::int32_t checked = 0;
    for (const auto& step : flow["steps"]) {
        if (!ok || !step.value("showPrompt", true) || !step.contains("promptLabel")) continue;
        const auto id = step["id"].get<std::string>();
        // 移動は独立レイアウトで描くため、ここでは共通のシーンSpriteを使う課題を比較する。
        if (id == "move") {
            continue;
        }

        engine::InputManager::ReplayState state{};
        input->ApplyReplayState(state);
        // ジャンプだけは着地足場で案内が開くため、表示場所を足場近くに合わせる。
        if (id == "jump") {
            auto atLanding = scene->GetPlayer()->GetTranslate();
            atLanding.x = -43.0f;
            atLanding.z = -10.5f;
            scene->GetPlayer()->SetTranslate(atLanding);
            scene->GetPlayer()->UpdateWorldMatrix();
        }
        ok = director.JumpToStep(id);
        // 投げる前の案内を調べる区間では、未運搬による復帰判定を進めない。
        director.Update(id == "throw_slime" ? 0.0f : 0.1f);
        const std::string keyboard = step["promptLabel"].get<std::string>();
        ok = ok && label->GetTextureName() == keyboard;
        // 物理デバイスのポーリング後と同じ入力モードを再生し、手順は移動せず更新します。
        state.gamepadMode = true;
        input->ApplyReplayState(state);
        director.Update(0.0f);
        const std::string pad = step.value("promptLabelGamepad", keyboard);
        ok = ok && label->GetTextureName() == pad;
        if (step.contains("promptIconsGamepad"))
            ok = ok && icon->GetTextureName() == step["promptIconsGamepad"][0].get<std::string>();
        const auto size = label->GetSize();
        const auto& metadata = engine::TextureManager::GetInstance()->GetMetadata(label->GetTextureHandle());
        ok = ok && label->IsVisible() && size.x > 0 && size.x <= 200.01f && size.y > 0 && size.y <= 54.01f;
        ok = ok && std::abs(size.x / size.y - float(metadata.width) / float(metadata.height)) < 0.01f;
        state.gamepadMode = false;
        input->ApplyReplayState(state);
        director.Update(0.0f);
        ok = ok && label->GetTextureName() == keyboard;
        log << (ok ? "OK " : "FAIL ") << step["id"] << " keyboard -> gamepad -> keyboard" << std::endl;
        if (!ok) break;
        ++checked;
    }
    // 達成後のフェード状態では、切替をしても表示要求を復活させません。
    if (ok) {
        director.JumpToStep("jump");
        json state;
        director.CaptureReplayState(state);
        state["stepConditionSatisfied"] = true;
        state["promptRequestedVisible"] = false;
        state["promptAlpha"] = 0.5f;
        director.RestoreReplayState(state);
        auto pad = input->CaptureReplayState(); pad.gamepadMode = true;
        input->ApplyReplayState(pad);
        director.Update(0.0f);
        director.CaptureReplayState(state);
        ok = !state.value("promptRequestedVisible", true) && label->GetTextureName() == "ui/tutorial/tutorial_jump.png";
        log << (ok ? "OK" : "FAIL") << " fading prompt stays dismissed on input change" << std::endl;
    }
    director.Finalize();
    input->ApplyReplayState(originalInput);
    log << "Checked prompts=" << checked << std::endl;
    finish(ok && checked > 0 ? "PASS: tutorial labels, glyphs, aspect ratio, fallback and bidirectional mode switching" : "FAIL: tutorial prompt regression");
}
}
#endif