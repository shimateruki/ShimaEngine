#include <cstdint>
#include "engine/editor/cinematic/GhostDirector.h"
#include "imgui.h"
#include <algorithm>
#include <cstring>

namespace engine {

// 演出部品とばね、姿勢キー、カメラ、持続粒子の編集欄を描画し、明示的な反映操作でプレビューを再評価する。
void GhostDirector::DrawPresentationEditor() {
#ifdef USE_IMGUI
    auto& p=sequence_.presentation;
    // 編集欄が閉じている間は描画を省く。既存の部品があれば初期状態では開く。
    if (!ImGui::CollapsingHeader("演出部品・見た目・カメラ", p.objects.empty()?0:ImGuiTreeNodeFlags_DefaultOpen)) return;
    ImGui::TextWrapped("演出専用の部品は再生器が生成・破棄します。停止・姿勢復元で既存Objectの変更も戻します。");
    // 再生中は編集欄を無効化するため、一時停止してから編集するよう表示する。
    if (player_.IsPlaying()) ImGui::TextDisabled("キーや部品を編集するときは一時停止してください。");
    // 再生器が参照するキーや部品を変更する間は、再生を止めた状態に限定する。
    ImGui::BeginDisabled(player_.IsPlaying());
    auto text=[](const char* label,std::string& value) {
        char buffer[512]{}; strncpy_s(buffer,sizeof(buffer),value.c_str(),_TRUNCATE);
        // 入力欄に変更があったときだけ、文字列を編集用バッファーから保存値へ戻す。
        if (ImGui::InputText(label,buffer,sizeof(buffer))) value=buffer;
    };
    // 部品の参照は名前・役割を保存する形式なので、選択欄と直接入力を同じ文字列へ反映する。
    auto binding=[&](const char* label,std::string& value) {
        CinematicObjectBinding b{value,-1};
        // 参照の選択が変わったときは、新しい対象名を直接入力欄と共有する。
        if (DrawObjectBindingEditor(label,b,false,false)) value=b.targetName;
        text((std::string(label)+" 名・役割").c_str(),value);
    };
    text("開始カメラの補間終了Signal", p.cameraBlendEndSignal);
    if (ImGui::TreeNode("イベントを待つ区間")) {
        bool enabled = p.standby.has_value();
        if (ImGui::Checkbox("待機区間を有効にする", &enabled)) {
            StopStandbyPreview();
            if (enabled) p.standby.emplace(); else p.standby.reset();
        }
        if (p.standby) {
            auto& s = *p.standby;
            ImGui::BeginDisabled(standbyPreview_ != nullptr);
            text("本編を開始するイベント", s.trigger);
            binding("待機対象", s.subject);
            binding("距離の基準", s.observer);
            ImGui::DragFloat("上下の振幅", &s.bob, .01f);
            ImGui::DragFloat("上下の角速度（rad/s）", &s.angularSpeed, .01f);
            ImGui::DragFloat("回転速度（rad/s）", &s.yawSpeed, .01f);
            ImGui::DragFloat("明滅の角速度（rad/s）", &s.pulseSpeed, .01f);
            ImGui::DragFloat3("発光（基本・脈動・接近）", s.glow.data(), .01f);
            for (bool alternate : {false, true}) {
                // 2組とも同じ項目で調整し、未指定の値ではモデル元来の質感を保つ。
                if (ImGui::TreeNode(alternate ? "差替時の材質" : "通常の材質")) {
                    auto& material = alternate ? s.alternateMaterial : s.material;
                    ImGui::TextDisabled("負の値はモデル設定を維持（色はアルファで指定）");
                    ImGui::DragFloat4("色 RGBA",material.color.data(),.01f,-1,1);
                    text("テクスチャ",material.texture);
                    ImGui::DragFloat("金属度",&material.metallic,.01f,-1,1);
                    ImGui::DragFloat("粗さ",&material.roughness,.01f,-1,1);
                    ImGui::DragFloat("発光",&material.emissive,.01f,-1,32);
                    ImGui::SliderInt("環境反射",&material.environment,-1,1);
                    ImGui::TreePop();
                }
            }
            ImGui::DragFloat3("差替時の発光", s.alternateGlow.data(), .01f);
            ImGui::DragFloat("近距離", &s.nearDistance, .1f);
            ImGui::DragFloat("遠距離", &s.farDistance, .1f);
            ImGui::DragFloat("近距離の発生間隔（秒）", &s.nearInterval, .01f,.001f,60);
            ImGui::DragFloat("遠距離の発生間隔（秒）", &s.farInterval, .01f,.001f,60);
            text("待機粒子プリセット", s.particle);
            text("強調粒子プリセット", s.accent);
            ImGui::DragInt("強調する周期（回）", &s.accentStep, 1,1,256);
            ImGui::DragInt("接近時の強調周期", &s.nearAccentStep, 1,1,256);
            ImGui::SliderFloat("周期を切替える接近率", &s.accentThreshold, 0,1);
            ImGui::DragInt("強調粒子の位置ずらし", &s.accentOffset, 1,0,256);
            for (size_t i=0; i<s.offsets.size(); ++i) {
                ImGui::PushID(static_cast<int32_t>(i));
                ImGui::DragFloat3("発生位置",s.offsets[i].data(), .01f);
                ImGui::PopID();
            }
            if (ImGui::Button("発生位置を追加")) s.offsets.push_back({});
            ImGui::SameLine();
            if (ImGui::Button("末尾の発生位置を削除") && !s.offsets.empty()) s.offsets.pop_back();
            ImGui::EndDisabled();
            // 差替素材の変更は次のプレビュー開始時から反映する。
            ImGui::BeginDisabled(standbyPreview_ != nullptr);
            if (ImGui::Checkbox("差替時の材質・VFXを確認", &standbyAlternate_)) RefreshPlayer(false);
            ImGui::EndDisabled();
            // 待機は制作空間の仮モデルだけで確認し、編集中の実配置を動かさない。
            ImGui::BeginDisabled(!studioEnabled_);
            if (!standbyPreview_ && ImGui::Button("待機をプレビュー")) BeginStandbyPreview();
            if (standbyPreview_ && !standbyTriggered_ && ImGui::Button("イベントを発生して本編へ")) {
                engine::TimerView clock;
                standbyTriggered_ = player_.Trigger(s.trigger, clock);
                currentScrubTime_ = 0.0f;
            }
            ImGui::SameLine();
            if (standbyPreview_ && ImGui::Button("待機を停止")) StopStandbyPreview();
            ImGui::EndDisabled();
        }
        ImGui::TreePop();
    }
    if (ImGui::TreeNode("対象に重ねる画像クリップ")) {
        for (size_t i=0; i<p.screenSprites.size(); ++i) {
            auto& clip=p.screenSprites[i];
            ImGui::PushID(static_cast<int32_t>(i));
            binding("投影対象",clip.subject);
            text("画像パス",clip.texture);
            text("開始の合図",clip.signal);
            ImGui::SliderFloat("高さ（足元からの割合）",&clip.height,0,1);
            ImGui::DragFloat("開始オフセット（秒）",&clip.delay,.01f);
            ImGui::DragFloat("表示時間（秒）",&clip.duration,.01f,.001f,60);
            ImGui::Checkbox("脈動して消える",&clip.pulse);
            ImGui::DragFloat2("開始サイズ（px）",clip.startSize.data(),1);
            ImGui::DragFloat2("終了・最大サイズ（px）",clip.endSize.data(),1);
            ImGui::DragFloat2("基準位置からの差（px）",clip.offset.data(),1);
            ImGui::DragFloat2("表示中の移動量（px）",clip.drift.data(),1);
            ImGui::DragFloat4("画像の切り抜き（x,y,幅,高さ）",clip.rect.data(),1);
            ImGui::SliderFloat("画像の不透明度",&clip.opacity,0,1);
            ImGui::DragFloat("画像の発光",&clip.emissive,.01f);
            const bool remove = ImGui::Button("この画像を削除");
            ImGui::Separator();
            ImGui::PopID();
            if (remove) { p.screenSprites.erase(p.screenSprites.begin()+i); break; }
        }
        if (ImGui::Button("投影画像を追加")) p.screenSprites.emplace_back();
        ImGui::TreePop();
    }
    bool frameEnabled = p.framing.has_value();
    // 構図補正を使う演出だけ対象と余白を保存する。
    if (ImGui::Checkbox("対象を画面に収める", &frameEnabled)) {
        if (frameEnabled) p.framing.emplace(); else p.framing.reset();
    }
    if (p.framing && ImGui::TreeNode("構図と余白")) {
        auto& frame = *p.framing;
        binding("被写体1", frame.subjects[0]);
        binding("被写体2", frame.subjects[1]);
        text("余白を確保する合図", frame.revealSignal);
        text("追加で待つ合図", frame.holdSignal);
        ImGui::DragFloat("追加待ち時間（秒）", &frame.holdOffset, 0.01f);
        ImGui::SliderFloat("構図の補間時間（秒）", &frame.blendSeconds, 0.001f, 10.0f);
        ImGui::SliderFloat("画面端の余白", &frame.margin, 0.0f, 0.45f);
        ImGui::SliderFloat("UI中心（画面幅比）", &frame.overlayCenter, 0.0f, 1.0f);
        ImGui::DragFloat("被写体の横寄せ", &frame.subjectOffset, 0.01f);
        ImGui::TreePop();
    }
    // 付着先に追従したあとの位置・角度の揺れを調整する。初速と減衰を別々に指定する。
    if (ImGui::TreeNode("追従部品のばね（ゲーム側の装着先を使用）")) {
        ImGui::TextWrapped("装着先のモデル寸法はゲーム側から渡します。再生を停止して調整し、シーケンスを保存してください。");
        for (auto& [name, settings] : p.springs) {
            ImGui::PushID(name.c_str());
            // 個別項目を開いた追従部品だけ、初期値、ばねの特性、移動上限、傾きの入力欄を表示する。
            if (ImGui::TreeNode(name.c_str())) {
                ImGui::DragFloat3("初期位置の差分", &settings.initialPositionOffset.x, 0.01f);
                ImGui::DragFloat3("初期回転の差分（rad）", &settings.initialRotationOffset.x, 0.01f);
                ImGui::SliderFloat("初期の前後速度", &settings.initialForwardVelocity, -5.0f, 5.0f);
                ImGui::SliderFloat("位置ばねの硬さ", &settings.positionStiffness, 0.0f, 200.0f);
                ImGui::SliderFloat("位置ばねの減衰", &settings.positionDamping, 0.0f, 30.0f);
                ImGui::SliderFloat("回転ばねの硬さ", &settings.angularStiffness, 0.0f, 200.0f);
                ImGui::SliderFloat("回転ばねの減衰", &settings.angularDamping, 0.0f, 30.0f);
                ImGui::SliderFloat("水平偏差の上限", &settings.maxPlanarOffset, 0.0f, 30.0f);
                ImGui::SliderFloat("沈みの上限", &settings.maxSink, 0.0f, 30.0f);
                ImGui::SliderFloat("浮きの上限", &settings.maxLift, 0.0f, 30.0f);
                ImGui::SliderFloat("偏差による傾き", &settings.tiltFromOffset, 0.0f, 30.0f);
                ImGui::SliderFloat("速度による傾き", &settings.tiltFromVelocity, 0.0f, 30.0f);
                ImGui::SliderFloat("基準対象の傾き追従", &settings.sourceTiltFollow, 0.0f, 1.0f);
                ImGui::SliderFloat("初期の上下速度", &settings.initialVerticalVelocity, -5.0f, 30.0f);
                ImGui::SliderFloat("初期のロール速度", &settings.initialRollVelocity, -5.0f, 30.0f);
                ImGui::SliderFloat("圧縮倍率", &settings.compressionScale, 0.0f, 1.0f);
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        ImGui::TreePop();
    }
    binding("視点の基準",p.reference); binding("視点が向く対象",p.lookToward);
    // 非表示対象の一覧を開いたときだけ、再生中に隠す Object の編集欄を表示する。
    if (ImGui::TreeNode("再生中に隠すObject")) {
        for (size_t i=0;i<p.hideObjects.size();++i) {
            ImGui::PushID(static_cast<std::int32_t>(i)); text("対象名・役割",p.hideObjects[i]); ImGui::PopID();
        }
        // 追加操作では既定の対象を $Actor として登録する。
        if (ImGui::Button("非表示対象を追加")) p.hideObjects.push_back("$Actor");
        // 項目が残っている場合だけ、削除操作で末尾の対象を取り除く。
        ImGui::SameLine(); if (!p.hideObjects.empty() && ImGui::Button("末尾の非表示対象を削除")) p.hideObjects.pop_back();
        ImGui::TreePop();
    }
    // 空の形状では調整を始められないため、既定モデル・基準・初期キーを揃えた部品を追加する。
    if (ImGui::Button("演出部品を追加")) {
        CinematicObjectClip clip; clip.name="part_"+std::to_string(p.objects.size());
        clip.source="$Actor"; clip.model="Primitives/cube"; clip.keys.push_back({});
        p.objects.push_back(std::move(clip)); selectedVisualObject_=static_cast<std::int32_t>(p.objects.size())-1;
        selectedVisualKey_=0; RefreshPlayer(true);
    }
    // 部品があるときだけ対象を選び、削除後も選択番号が範囲に収まるようにする。
    if (!p.objects.empty()) {
        selectedVisualObject_=std::clamp(selectedVisualObject_,0,static_cast<std::int32_t>(p.objects.size())-1);
        // 選択メニューを開いたときに登録済みの部品を列挙する。
        if (ImGui::BeginCombo("編集する部品",p.objects[selectedVisualObject_].name.c_str())) {
            for (std::int32_t i=0;i<static_cast<std::int32_t>(p.objects.size());++i)
                // 別の部品を選んだら、前の部品のキー番号を持ち越さず先頭から編集する。
                if (ImGui::Selectable(p.objects[i].name.c_str(),selectedVisualObject_==i)) {
                    selectedVisualObject_=i; selectedVisualKey_=0;
                }
            ImGui::EndCombo();
        }
        auto& clip=p.objects[selectedVisualObject_];
        text("部品名",clip.name); text("モデル（Resources/3DModel以下）",clip.model);
        binding("部品の基準対象",clip.source);
        ImGui::Checkbox("一時Objectを生成",&clip.spawn); ImGui::SameLine(); ImGui::Checkbox("部品を有効化",&clip.enabled);
        const char* poseModes[] = {"標準", "モデルへの装着", "接地補正"};
        std::int32_t poseMode = clip.boundsMount ? 1 : clip.grounding ? 2 : 0;
        // 補正を切り替える場合は、選んだ補正だけを素材へ保存する。
        if (ImGui::Combo("姿勢の補正", &poseMode, poseModes, IM_ARRAYSIZE(poseModes))) {
            clip.boundsMount.reset();
            clip.grounding.reset();
            if (poseMode == 1) clip.boundsMount.emplace();
            if (poseMode == 2) clip.grounding.emplace();
            if (poseMode != 0) {
                clip.spawn = false;
                clip.animate = false;
            }
        }
        ImGui::BeginDisabled(poseMode != 0);
        ImGui::Checkbox("自動再生で姿勢・見た目を適用",&clip.animate);
        ImGui::EndDisabled();
        // 補正つきの部品は通常の見た目トラックと別の段階で適用する。
        if (clip.boundsMount && ImGui::TreeNode("モデルへの装着")) {
            auto& mount = *clip.boundsMount;
            binding("装着先", mount.subject);
            text("水平移動を参照する部品", mount.horizontalTrack);
            text("高さを参照する部品", mount.verticalTrack);
            text("移動開始の合図", mount.beginSignal);
            text("開始位置の参照名", mount.startAnchor);
            text("頭上位置の参照名", mount.aboveAnchor);
            text("装着位置の参照名", mount.seatAnchor);
            ImGui::DragFloat("装着時の幅の比率", &mount.widthRatio, 0.01f, 0.01f, 3.0f);
            ImGui::DragFloat("装着先に沈める最大距離", &mount.maxInset, 0.005f, 0.0f, 2.0f);
            ImGui::DragFloat("装着時の向きの補正（rad）", &mount.yawOffset, 0.01f);
            ImGui::TextUnformatted("装着部品の位置Yが頭上の高さ、倍率Xの1〜2が装着への補間率です。");
            ImGui::TreePop();
        }
        if (clip.grounding && ImGui::TreeNode("接地補正")) {
            text("接地補正を終える合図", clip.grounding->endSignal);
            ImGui::DragFloat("床へ戻る時間（秒）", &clip.grounding->duration, 0.01f, 0.01f, 5.0f);
            ImGui::TreePop();
        }
        // 自動適用を無効にした部品も、ゲーム側の手動適用や位置参照に使えることを表示する。
        if (!clip.animate) ImGui::TextDisabled("ゲームからの姿勢適用と位置参照には、OFFのまま使用できます。");
        ImGui::Checkbox("基準の現在位置に追従",&clip.followPosition); ImGui::SameLine(); ImGui::Checkbox("現在の回転に追従",&clip.followRotation);
        ImGui::Checkbox("現在の大きさに追従",&clip.followScale); ImGui::SameLine(); ImGui::Checkbox("基準が隠れたら隠す",&clip.inheritVisibility);
        ImGui::DragFloat3("継承する回転軸（0で除外）",&clip.rotationMask.x,.1f,0,1);
        ImGui::Checkbox("加算描画",&clip.additive); ImGui::SameLine(); ImGui::Checkbox("ライティング",&clip.lit);
        ImGui::Checkbox("基準の大きさを継承",&clip.inheritScale); ImGui::SameLine(); ImGui::Checkbox("基準の回転を継承",&clip.inheritRotation);
        // 同じXYZでも選んだ座標系で位置の解釈が変わるため、座標値とは別に方式を保存する。
        const char* spaces[]={"world","model","radial"};
        std::int32_t mode=clip.positionSpace=="model"?1:clip.positionSpace=="radial"?2:0;
        // 選択が変わったときにだけ保存する座標系を差し替える。
        if (ImGui::Combo("位置の座標系",&mode,spaces,3)) clip.positionSpace=spaces[mode];
        ImGui::DragFloat3("モデル基準の支点",&clip.pivot.x,.01f);
        ImGui::DragFloat("接地高さ（-100000で無制限）",&clip.floorHeight,.02f);
        ImGui::Checkbox("消失面の高さに基準スケールを適用",&clip.clipScaleHeight);
        ImGui::DragFloat("消失面の原点補正",&clip.clipCenterOffset,.01f);
        ImGui::DragFloat("消失面の縁幅",&clip.clipEdgeWidth,.005f,0,3);
        ImGui::DragFloat("消失面のぼかし",&clip.clipDissolve,.005f,0,3);
        ImGui::ColorEdit4("消失面の色",&clip.clipColor.x);
        // 既存キーの先頭と末尾を区間へ移し、両形式が同時に残らないようキーを空にする。
        if (clip.motions.empty() && ImGui::Button("キーを置き換えて移動区間を作成")) {
            engine::CinematicMotionSegment motion;
            motion.name="移動";
            // 変換元にキーがあれば両端の姿勢と秒数を継承し、終了を開始より最低0.001秒後にする。
            if (!clip.keys.empty()) {
                motion.from=clip.keys.front(); motion.to=clip.keys.back();
                motion.startTime=clip.keys.front().time;
                motion.endTime=(std::max)(motion.startTime+.001f,clip.keys.back().time);
            }
            clip.motions.push_back(motion); clip.keys.clear(); selectedVisualKey_=0;
        }
        // 区間があれば、姿勢キーとは別の編集欄で開始と終了の条件を調整できる。
        if (!clip.motions.empty()) {
            ImGui::SeparatorText("移動区間（細かなキーの生成は不要）");
            selectedVisualKey_=std::clamp(selectedVisualKey_,0,static_cast<std::int32_t>(clip.motions.size())-1);
            // 区間メニューを開いたときに登録順で候補を並べる。
            if (ImGui::BeginCombo("区間",clip.motions[selectedVisualKey_].name.c_str())) {
                for (std::int32_t i=0;i<static_cast<std::int32_t>(clip.motions.size());++i) {
                    ImGui::PushID(i);
                    // 選んだ区間を後続の編集欄に表示する。
                    if (ImGui::Selectable(clip.motions[i].name.c_str(),i==selectedVisualKey_)) selectedVisualKey_=i;
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            auto& motion=clip.motions[selectedVisualKey_];
            text("区間名",motion.name);
            // 固定秒数か Signal からの時間差を選ぶ。開始・終了は同じ入力欄で扱う。
            auto timing=[&](const char* label,std::string& signal,float& seconds,float& offset) {
                ImGui::PushID(label);
                // 指定方法のメニューを開いたときは、固定秒数と有効な Signal を選択肢にする。
                if (ImGui::BeginCombo(label,signal.empty()?"秒数で指定":signal.c_str())) {
                    // 固定秒数を選んだ場合は Signal 名を空に戻す。
                    if (ImGui::Selectable("秒数で指定",signal.empty())) signal.clear();
                    for (const auto& marker:sequence_.signals)
                        // 無効な Signal は候補に出さず、選択した有効な Signal の名前を保存する。
                        if (marker.enabled && ImGui::Selectable(marker.name.c_str(),signal==marker.name)) signal=marker.name;
                    ImGui::EndCombo();
                }
                // 基準 Signal が空なら絶対秒数を直接編集し、指定済みならその時刻からの差分を編集する。
                if (signal.empty()) ImGui::DragFloat("秒",&seconds,.01f,0,600);
                // 基準 Signal が指定されているときは、絶対秒数に代えて差分秒と計算結果を示す。
                else {
                    ImGui::DragFloat("Signalからの時間差（秒）",&offset,.01f,-600,600);
                    ImGui::Text("開始/終了: %.3f 秒",sequence_.GetSignalTime(signal,-1)+offset);
                }
                ImGui::PopID();
            };
            timing("開始",motion.startSignal,motion.startTime,motion.startSignalOffset);
            timing("終了",motion.endSignal,motion.endTime,motion.endSignalOffset);
            // 区間全体の効果に先立って、補間に使う両端の位置と見た目を個別に編集する。
            auto point=[&](const char* label,engine::CinematicVisualKey& key) {
                // 始点または終点の欄が開いている場合だけ、その基準点と補正を表示する。
                if (ImGui::TreeNode(label)) {
                    binding("基準点",key.positionReference);
                    ImGui::DragFloat3("位置の補正",&key.position.x,.01f);
                    ImGui::DragFloat3("回転（rad）",&key.rotation.x,.01f);
                    ImGui::DragFloat3("大きさ（倍率）",&key.scale.x,.01f,0,100);
                    ImGui::DragFloat("発光",&key.emissive,.01f,0,100);
                    ImGui::ColorEdit4("色",&key.color.x); ImGui::Checkbox("表示",&key.visible);
                    ImGui::TreePop();
                }
            };
            point("始点",motion.from); point("終点",motion.to);
            ImGui::DragFloat("弧の高さ",&motion.arcHeight,.01f);
            ImGui::Checkbox("始終点を滑らかにする",&motion.smoothProgress);
            // 回転・拡縮の欄を開いた場合、区間内の周期変化と開始割合を調整できる。
            if (ImGui::TreeNode("回転・拡縮")) {
                ImGui::DragFloat3("中央で加える傾き（rad）",&motion.rotationArc.x,.01f);
                ImGui::DragFloat("傾きの周期数",&motion.rotationCycles,.05f,0,100);
                ImGui::Checkbox("拡縮を滑らかにする",&motion.smoothScale);
                ImGui::DragFloat("拡縮の減衰率（0で通常補間）",&motion.scaleDecay,.1f,0,100);
                ImGui::DragFloat("拡縮の揺れ周期数",&motion.scaleCycles,.05f,0,100);
                ImGui::DragFloat3("周期的な拡縮の振幅",&motion.scaleWaveAmplitude.x,.001f);
                ImGui::DragFloat("拡縮の角速度（rad/秒）",&motion.scaleWaveFrequency,.1f,0,1000);
                ImGui::Checkbox("区間内で揺れ幅を徐々に増やす",&motion.scaleWaveFadeIn);
                ImGui::SliderFloat("拡縮を始める進行割合",&motion.scaleStart,0,.99f);
                ImGui::DragFloat("最小倍率",&motion.minimumScale,.001f,0,100);
                ImGui::TreePop();
            }
            // 揺れ・発光の欄を開いた場合、着地後の揺れの持続時間と発光周期を調整できる。
            if (ImGui::TreeNode("着地の揺れ・発光")) {
                ImGui::DragFloat("揺れ幅",&motion.bounceHeight,.01f,0,100);
                ImGui::DragFloat("揺れが収まる秒数",&motion.bounceDuration,.01f,.001f,600);
                ImGui::DragFloat("揺れの周期数",&motion.bounceCycles,.1f,0,100);
                ImGui::DragFloat("発光の振幅",&motion.emissiveAmplitude,.01f);
                ImGui::DragFloat("発光の角速度（rad/秒）",&motion.emissiveFrequency,.1f);
                ImGui::TreePop();
            }
            // 直前の終点を新しい始点に引き継ぎ、姿勢と開始時刻を連続させる。
            if (ImGui::Button("末尾に区間を追加")) {
                engine::CinematicMotionSegment next;
                next.name="移動"; next.from=next.to=clip.motions.back().to;
                const auto& last=clip.motions.back();
                next.startSignal=last.endSignal; next.startSignalOffset=last.endSignalOffset;
                next.startTime=last.endSignal.empty()?last.endTime:sequence_.GetSignalTime(last.endSignal,last.endTime)+last.endSignalOffset;
                next.endTime=next.startTime+1; clip.motions.push_back(next);
                selectedVisualKey_=static_cast<std::int32_t>(clip.motions.size())-1;
            }
            ImGui::SameLine();
            // 区間方式を保つため、2件以上ある場合だけ選択区間の削除を受け付ける。
            if (clip.motions.size()>1 && ImGui::Button("選択区間を削除")) clip.motions.erase(clip.motions.begin()+selectedVisualKey_);
            ImGui::TextWrapped("時刻の重複・Signal不足は再生前の検証で確認してください。調整後は再評価して保存します。");
        }
        // 時刻指定方式では、シークした時刻以上にある最初のキーを選べるようにする。
        if (!clip.keys.empty()) {
            selectedVisualKey_=std::clamp(selectedVisualKey_,0,static_cast<std::int32_t>(clip.keys.size())-1);
            // 探索操作では、シーク時刻以降の先頭へ移動する。以降にキーがなければ末尾を選ぶ。
            if (ImGui::Button("現在時刻に近いキーを選択")) {
                auto it=std::lower_bound(clip.keys.begin(),clip.keys.end(),currentScrubTime_,[](const auto& k,float t){return k.time<t;});
                selectedVisualKey_=std::min(static_cast<std::int32_t>(it-clip.keys.begin()),static_cast<std::int32_t>(clip.keys.size())-1);
            }
            ImGui::SliderInt("見た目キー",&selectedVisualKey_,0,static_cast<std::int32_t>(clip.keys.size())-1);
            auto& k=clip.keys[selectedVisualKey_];
            ImGui::DragFloat("キー時刻",&k.time,.005f,0,sequence_.GetAuthoredDuration());
            binding("位置の基準点（空なら従来の座標系）",k.positionReference);
            // 基準点が指定された場合だけ、別の参照点へ近づける混合係数を編集する。
            if (!k.positionReference.empty()) {
                binding("位置の移動先（空なら基準点のみ）",k.positionTarget);
                ImGui::SliderFloat("基準点から移動先への割合",&k.positionMix,0.0f,1.0f);
                ImGui::TextDisabled("位置は基準点に加えるワールド座標の補正です。");
            }
            ImGui::DragFloat3("位置・半径",&k.position.x,.01f); ImGui::DragFloat3("回転（rad）",&k.rotation.x,.01f);
            ImGui::DragFloat3("大きさ",&k.scale.x,.01f); ImGui::ColorEdit4("色・透明度",&k.color.x);
            ImGui::DragFloat("発光",&k.emissive,.02f,0,100); ImGui::DragFloat("消失面の高さ",&k.clipHeight,.01f);
            ImGui::DragFloat("接地後の跳ね上がり",&k.bounce,.01f,0,10);
            ImGui::Checkbox("表示",&k.visible); ImGui::SameLine(); ImGui::Checkbox("消失面を使う",&k.clipEnabled);
            // 複製ボタンでは姿勢と見た目を引き継ぎ、時刻だけ現在のシーク位置にする。
            if (ImGui::Button("選択キーを現在時刻へ複製")) { auto copy=k; copy.time=currentScrubTime_; clip.keys.push_back(copy); }
            ImGui::SameLine();
            // キーを最低1件残すため、2件以上の場合だけ選択キーを削除できる。
            if (clip.keys.size()>1 && ImGui::Button("選択キーを削除")) clip.keys.erase(clip.keys.begin()+selectedVisualKey_);
        }
    }
    // カットごとの基準点と補正値は部品とは別に編集し、キー時刻は演出全体の秒数で指定する。
    if (ImGui::TreeNode("演出カメラと黒帯")) {
        ImGui::Checkbox("カメラ補正をワールド座標で指定",&p.viewWorldSpace);
        bool useBias = p.viewBias.has_value();
        // 有効化したときだけ対象と補正区間を保存する。
        if (ImGui::Checkbox("部品の開始位置へ一時的に寄せる", &useBias)) {
            if (useBias) p.viewBias.emplace(); else p.viewBias.reset();
        }
        // 部品は演出内の名前で選び、ステージで配置を動かした場合も同じ設定を使う。
        if (p.viewBias) {
            auto& bias = *p.viewBias;
            if (ImGui::BeginCombo("寄せる部品", bias.clip.empty() ? "未選択" : bias.clip.c_str())) {
                for (const auto& clip : p.objects) {
                    if (ImGui::Selectable(clip.name.c_str(), bias.clip == clip.name)) bias.clip = clip.name;
                }
                ImGui::EndCombo();
            }
            ImGui::DragFloat("寄せ開始（秒）", &bias.start, .01f, 0, bias.end, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            ImGui::DragFloat("寄せ終了（秒）", &bias.end, .01f, bias.start, (std::max)(bias.start + .01f, sequence_.GetAuthoredDuration()), "%.2f", ImGuiSliderFlags_AlwaysClamp);
            ImGui::DragFloat("寄せの出入り（秒）", &bias.fade, .01f, .001f, 120, "%.3f", ImGuiSliderFlags_AlwaysClamp);
            ImGui::SliderFloat("部品への水平移動割合", &bias.horizontal, 0, 1);
            ImGui::DragFloat("注視点の高さ補正", &bias.heightOffset, .01f);
            ImGui::DragFloat("視点距離倍率", &bias.distanceScale, .01f, .01f, 100, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        }
        // 追加時は選択中のカットを複製し、未登録なら既定姿勢で現在時刻に作る。
        if (ImGui::Button("カメラキーを追加")) {
            auto key=p.view.empty()?CinematicViewKey{}:p.view[std::clamp(selectedViewKey_,0,static_cast<std::int32_t>(p.view.size())-1)];
            key.time=currentScrubTime_; p.view.push_back(key); selectedViewKey_=static_cast<std::int32_t>(p.view.size())-1;
        }
        // カメラキーがある場合だけ選択番号を正規化してカットごとの入力欄を出す。
        if (!p.view.empty()) {
            selectedViewKey_=std::clamp(selectedViewKey_,0,static_cast<std::int32_t>(p.view.size())-1);
            // 探索操作では、シーク時刻以降の最初のカットを選ぶ。候補がなければ末尾を選ぶ。
            if (ImGui::Button("現在時刻に近いカメラキー")) {
                auto it=std::lower_bound(p.view.begin(),p.view.end(),currentScrubTime_,[](const auto& k,float t){return k.time<t;});
                selectedViewKey_=std::min(static_cast<std::int32_t>(it-p.view.begin()),static_cast<std::int32_t>(p.view.size())-1);
            }
            ImGui::SliderInt("カメラキー",&selectedViewKey_,0,static_cast<std::int32_t>(p.view.size())-1);
            auto& k=p.view[selectedViewKey_];
            binding("このカットの注視元（空なら開始位置）",k.reference);
            binding("このカットの注視先（空なら開始位置）",k.lookToward);
            binding("視点位置の基準（空なら注視点）",k.eyeReference);
            ImGui::DragFloat("カメラキー時刻",&k.time,.005f,0,sequence_.GetAuthoredDuration());
            ImGui::SliderFloat("2対象間の注視割合",&k.focusMix,0,1);
            // 固定の注視補正とモデルの倍率に合わせた補正を別の値で調整する。
            ImGui::DragFloat3("注視位置の補正",&k.focusOffset.x,.02f);
            ImGui::DragFloat3("基準スケールで伸びる注視補正",&k.scaledFocusOffset.x,.02f);
            ImGui::DragFloat3("注視点からの視点距離",&k.eyeOffset.x,.02f);
            ImGui::DragFloat3("視点の揺れ",&k.jitter.x,.005f);
            ImGui::SliderFloat("視野角（rad）",&k.fov,.1f,2.0f); ImGui::SliderFloat("黒帯の高さ",&k.bars,0,.3f);
        }
        ImGui::TreePop();
    }
    // 開始から終了の間、部品を起点に指定間隔で発生する粒子を編集する。
    if (ImGui::TreeNode("持続粒子")) {
        // 追加ボタンで未設定の粒子クリップを末尾へ作る。
        if (ImGui::Button("粒子クリップを追加")) p.particles.push_back({});
        for (size_t i=0;i<p.particles.size();++i) {
            ImGui::PushID(static_cast<std::int32_t>(i)); auto& clip=p.particles[i];
            // 開いたクリップだけ、部品名とプリセット、発生時間や方向を編集できる。
            if (ImGui::TreeNode("粒子", "%s",clip.preset.empty()?"未設定":clip.preset.c_str())) {
                text("発生点の部品名",clip.target); text("GPU粒子プリセット",clip.preset);
                ImGui::DragFloat("開始",&clip.startTime,.01f,0,sequence_.duration);
                ImGui::DragFloat("終了",&clip.endTime,.01f,clip.startTime,sequence_.duration);
                ImGui::DragFloat("発生間隔",&clip.interval,.01f,.01f,10);
                ImGui::DragFloat("発生量倍率",&clip.scale,.01f,0,10); ImGui::DragFloat3("発生方向",&clip.direction.x,.01f);
                bool radial=clip.directionMode=="radialIn";
                // 方向指定が切り替わったときだけ、参照先を向く方式と固定ベクトル方式を差し替える。
                if (ImGui::Checkbox("基準対象へ向ける",&radial)) clip.directionMode=radial?"radialIn":"fixed";
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
    ImGui::TreePop();
    }
    // 時刻を書き換えたキーを並べ直し、編集中のシーク位置へプレビューを再構築する。
    if (ImGui::Button("変更をプレビューへ反映（キーを時刻順に整列）")) { sequence_.Sort(); RefreshPlayer(true); }
    ImGui::TextWrapped("部品名・モデル・基準対象の変更後は反映してください。保存には上の演出シーケンス保存を使います。");
    ImGui::EndDisabled();
#endif
}

} // namespace engine
