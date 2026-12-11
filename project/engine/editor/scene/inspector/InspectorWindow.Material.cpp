#include "engine/graphics/3d/material/MaterialType.h"
#include <cstdint>
#include "engine/editor/scene/inspector/InspectorWindow.h"
#include "Object3D.h"
#include "MeshRenderer.h"
#include <algorithm>
#ifdef USE_IMGUI
#include "imgui.h"
#include "IconsFontAwesome5.h"
#endif

namespace engine {

// 特殊材質の共有定数を、材質ごとの設定UIから編集する。先行パネルの変更フラグも保持する。
void InspectorWindow::DrawEffectMaterialSettings(engine::Object3D* selectedObject, engine::MaterialType material, bool& isGraphicsChanged) {
#ifdef USE_IMGUI
    // 特殊材質の各 Shader は WaterParamData を共用し、同じフィールドを材質ごとに別の意味で使います。
    // 各DragFloatとSliderFloatは値が変わった場合だけtrueを返す。成功時だけisGraphicsChangedを立て、呼び出し前の変更も保持する。
    // 特殊材質を選択している場合だけ、共用する材質パラメーターの画面を開く。
    if ((material >= engine::MaterialType::kWater && material <= engine::MaterialType::kGatePortal) || material == engine::MaterialType::kWindOrb) {
        ImGui::Separator();

        // 選択オブジェクトから材質用の定数データを取得できる場合に、編集欄を描く。
        if (selectedObject->GetMeshRenderer() && selectedObject->GetMeshRenderer()->GetWaterParamData()) {
            auto* waterData = selectedObject->GetMeshRenderer()->GetWaterParamData();

            // effectType は材質内の見た目の種類を表し、該当するプルダウンだけを表示します。
            // 炎は形状と動く模様を調整します。立体設定を持つ種類でのみ奥行き、乱流、風を表示します。
            if (material == engine::MaterialType::kFire) {
                ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.08f, 1.0f), ICON_FA_FIRE " --- Fire Settings ---");
                const char* fireTypes[] = {
                    "炎の形 (Flame Shape)",
                    "炎の球 (Fire Ball)",
                    "まとい炎 (Wrapped Flame)",
                    "炎の流れ (Flame Stream)",
                    "立体かがり火 (Volumetric Brazier)"
                };

                std::int32_t fireType = std::clamp(static_cast<std::int32_t>(waterData->effectType + 0.5f), 0, 4);

                // 選び直したときだけ一覧の番号を書き戻す。
                if (ImGui::Combo("炎タイプ (Fire Type)", &fireType, fireTypes, IM_ARRAYSIZE(fireTypes))) {
                    waterData->effectType = static_cast<float>(fireType);
                    isGraphicsChanged = true;
                }

                if (ImGui::DragFloat("揺らぎ速度 (Speed)", &waterData->waveSpeed, 0.05f, 0.05f, 10.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("炎の細かさ (Detail)", &waterData->waveFrequency, 0.05f, 0.1f, 20.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("模様スケール (Pattern Scale)", &waterData->effectScale, 0.01f, 0.05f, 5.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("描画サイズ (Render Size)", &waterData->billboardScale, 0.01f, 0.05f, 3.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("炎の横幅 (Width)", &waterData->effectScaleX, 0.01f, 0.12f, 4.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("炎の高さ (Height)", &waterData->effectScaleY, 0.01f, 0.12f, 4.0f))
                    isGraphicsChanged = true;
                // まとい炎と立体かがり火だけ、立体形状の奥行き・乱流・傾きを調整できる。
                if (fireType == 2 || fireType == 4) {
                    if (ImGui::DragFloat("炎の奥行き (Depth)", &waterData->effectScaleZ, 0.01f, 0.12f, 4.0f))
                        isGraphicsChanged = true;
                    if (ImGui::SliderFloat("立体の揺らぎ (Turbulence)", &waterData->waveHeight, 0.0f, 1.5f))
                        isGraphicsChanged = true;
                    if (ImGui::SliderFloat("風による傾き (Wind)", &waterData->flowSpeedX, -1.0f, 1.0f))
                        isGraphicsChanged = true;
                    ImGui::TextDisabled("閉じた立体の内部に炎を描画。柔らかさで縁の薄さを調整できます。");
                }

                if (ImGui::SliderFloat("輪郭の柔らかさ (Softness)", &waterData->effectSoftness, 0.0f, 1.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("炎の強さ (Intensity)", &waterData->effectIntensity, 0.05f, 0.05f, 5.0f))
                    isGraphicsChanged = true;
            }
            // レーザーは流れる縞と発光を調整します。模様の倍率と外縁の柔らかさは独立です。
            else if (material == engine::MaterialType::kLaser) {
                ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), ICON_FA_BOLT " --- Laser Settings ---");
                if (ImGui::DragFloat("流れる速度 (Speed)", &waterData->waveSpeed, 0.05f, 0.05f, 20.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("縞の細かさ (Detail)", &waterData->waveFrequency, 0.05f, 0.1f, 30.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("模様スケール (Pattern Scale)", &waterData->effectScale, 0.01f, 0.05f, 8.0f))
                    isGraphicsChanged = true;
                if (ImGui::SliderFloat("外側の柔らかさ (Softness)", &waterData->effectSoftness, 0.0f, 1.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("発光の強さ (Intensity)", &waterData->effectIntensity, 0.05f, 0.05f, 8.0f))
                    isGraphicsChanged = true;
            }
            // ジェルは揺れの大きさと、内部模様や背景を曲げる見た目の強さを調整します。
            else if (material == engine::MaterialType::kSlimeGel) {
                ImGui::TextColored(ImVec4(0.15f, 1.0f, 0.8f, 1.0f), ICON_FA_WATER " --- Slime Gel Settings ---");
                if (ImGui::DragFloat("ぷるぷる速度 (Speed)", &waterData->waveSpeed, 0.05f, 0.05f, 10.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("変形量 (Wobble Height)", &waterData->waveHeight, 0.01f, 0.0f, 3.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("内部模様の細かさ (Detail)", &waterData->waveFrequency, 0.05f, 0.1f, 20.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("屈折の強さ (Refraction)", &waterData->effectScale, 0.01f, 0.05f, 4.0f))
                    isGraphicsChanged = true;
                if (ImGui::SliderFloat("表面の柔らかさ (Softness)", &waterData->effectSoftness, 0.0f, 1.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("透明感の強さ (Intensity)", &waterData->effectIntensity, 0.05f, 0.05f, 5.0f))
                    isGraphicsChanged = true;
            }
            // 地面の衝撃波では共通の柔らかさ欄をリング幅に使い、広がる速度や半径と分けます。
            else if (material == engine::MaterialType::kShockwave) {
                ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), ICON_FA_BULLSEYE " --- Ground Shockwave Settings ---");
                if (ImGui::DragFloat("広がる速度 (Speed)", &waterData->waveSpeed, 0.05f, 0.05f, 10.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("ひびの細かさ (Detail)", &waterData->waveFrequency, 0.05f, 0.1f, 24.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("衝撃波の半径 (Radius Scale)", &waterData->effectScale, 0.01f, 0.05f, 10.0f))
                    isGraphicsChanged = true;
                if (ImGui::SliderFloat("リング幅 (Softness)", &waterData->effectSoftness, 0.0f, 1.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("明るさ (Intensity)", &waterData->effectIntensity, 0.05f, 0.05f, 6.0f))
                    isGraphicsChanged = true;
            }
            // 液面との接触帯は泡か蒸気を選び、帯そのものと流れる方向を別々に調整します。
            else if (material == engine::MaterialType::kLiquidContact) {
                ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.18f, 1.0f), ICON_FA_BURN " --- Liquid Contact Settings ---");
                const char* contactTypes[] = { "水の泡 (Foam)", "マグマ蒸気 (Steam)" };
                std::int32_t contactType = std::clamp(static_cast<std::int32_t>(waterData->effectType + 0.5f), 0, 1);

                // 種類の確定時だけ、泡または蒸気の番号を保存する。
                if (ImGui::Combo("接触タイプ (Contact Type)", &contactType, contactTypes, IM_ARRAYSIZE(contactTypes))) {
                    waterData->effectType = static_cast<float>(contactType);
                    isGraphicsChanged = true;
                }

                if (ImGui::DragFloat("流れる速度 (Speed)", &waterData->waveSpeed, 0.05f, 0.05f, 10.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("泡/蒸気の細かさ (Detail)", &waterData->waveFrequency, 0.05f, 0.1f, 24.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("帯の幅 (Band Width)", &waterData->effectScale, 0.01f, 0.05f, 10.0f))
                    isGraphicsChanged = true;
                if (ImGui::SliderFloat("境界の柔らかさ (Softness)", &waterData->effectSoftness, 0.0f, 1.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("明るさ (Intensity)", &waterData->effectIntensity, 0.05f, 0.05f, 6.0f))
                    isGraphicsChanged = true;

                // 接触帯の移動方向を別の Flow パラメータとして調整します。
                ImGui::Separator();
                ImGui::Text(ICON_FA_WIND " --- Flow Settings ---");
                if (ImGui::DragFloat("Flow Speed X", &waterData->flowSpeedX, 0.01f, -50.0f, 50.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("Flow Speed Y", &waterData->flowSpeedY, 0.01f, -50.0f, 50.0f))
                    isGraphicsChanged = true;
            }
            // 亀裂の形を選び、深さや細かさと発光の脈動を別の値で調整します。
            else if (material == engine::MaterialType::kDamageCrack) {
                ImGui::TextColored(ImVec4(1.0f, 0.32f, 0.18f, 1.0f), ICON_FA_EXCLAMATION_TRIANGLE " --- Damage Crack Settings ---");
                const char* crackTypes[] = { "ブロック亀裂 (Block Crack)", "ガラス亀裂 (Glass Crack)", "弱点コア亀裂 (Core Crack)" };
                std::int32_t crackType = std::clamp(static_cast<std::int32_t>(waterData->effectType + 0.5f), 0, 2);

                // 種類の確定時だけ、亀裂の描画方式を切り替える。
                if (ImGui::Combo("亀裂タイプ (Crack Type)", &crackType, crackTypes, IM_ARRAYSIZE(crackTypes))) {
                    waterData->effectType = static_cast<float>(crackType);
                    isGraphicsChanged = true;
                }

                if (ImGui::DragFloat("脈動速度 (Speed)", &waterData->waveSpeed, 0.05f, 0.05f, 12.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("亀裂の深さ (Depth)", &waterData->waveHeight, 0.01f, 0.0f, 3.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("亀裂の細かさ (Detail)", &waterData->waveFrequency, 0.05f, 0.1f, 30.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("亀裂スケール (Crack Scale)", &waterData->effectScale, 0.01f, 0.05f, 8.0f))
                    isGraphicsChanged = true;
                if (ImGui::SliderFloat("縁の柔らかさ (Softness)", &waterData->effectSoftness, 0.0f, 1.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("発光の強さ (Intensity)", &waterData->effectIntensity, 0.05f, 0.05f, 8.0f))
                    isGraphicsChanged = true;
            }
            // 上昇気流、渦、横風の形を切り替え、同じ定数欄で風の筋や揺れを調整します。
            else if (material == engine::MaterialType::kUpdraft) {
                ImGui::TextColored(ImVec4(0.45f, 0.95f, 1.0f, 1.0f), ICON_FA_WIND " --- Updraft Settings ---");
                const char* updraftTypes[] = { "上昇柱 (Column)", "渦リング (Vortex Ring)", "横風スラッシュ (Wind Slash)" };
                std::int32_t updraftType = std::clamp(static_cast<std::int32_t>(waterData->effectType + 0.5f), 0, 2);

                // 種類の確定時だけ、上昇柱・渦・横風の描画方式を切り替える。
                if (ImGui::Combo("風タイプ (Wind Type)", &updraftType, updraftTypes, IM_ARRAYSIZE(updraftTypes))) {
                    waterData->effectType = static_cast<float>(updraftType);
                    isGraphicsChanged = true;
                }

                if (ImGui::DragFloat("流れる速度 (Speed)", &waterData->waveSpeed, 0.05f, 0.05f, 16.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("揺らぎの高さ (Wobble)", &waterData->waveHeight, 0.01f, 0.0f, 4.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("筋の細かさ (Detail)", &waterData->waveFrequency, 0.05f, 0.1f, 30.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("渦の広さ (Vortex Scale)", &waterData->effectScale, 0.01f, 0.05f, 8.0f))
                    isGraphicsChanged = true;
                if (ImGui::SliderFloat("境界の柔らかさ (Softness)", &waterData->effectSoftness, 0.0f, 1.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("透明感/強さ (Intensity)", &waterData->effectIntensity, 0.05f, 0.05f, 8.0f))
                    isGraphicsChanged = true;
            }
            // 拘束表現の形と、電撃の流れる速さやリングの太さを調整します。
            else if (material == engine::MaterialType::kStunBind) {
                ImGui::TextColored(ImVec4(1.0f, 0.9f, 0.25f, 1.0f), ICON_FA_BOLT " --- Stun Bind Settings ---");
                const char* stunTypes[] = { "拘束リング (Bind Rings)", "電撃ケージ (Electric Cage)", "スタン球 (Stun Orb)" };
                std::int32_t stunType = std::clamp(static_cast<std::int32_t>(waterData->effectType + 0.5f), 0, 2);

                // 種類の確定時だけ、リング・ケージ・球の描画方式を切り替える。
                if (ImGui::Combo("拘束タイプ (Bind Type)", &stunType, stunTypes, IM_ARRAYSIZE(stunTypes))) {
                    waterData->effectType = static_cast<float>(stunType);
                    isGraphicsChanged = true;
                }

                if (ImGui::DragFloat("電撃速度 (Speed)", &waterData->waveSpeed, 0.05f, 0.05f, 20.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("リング間隔 (Ring Detail)", &waterData->waveFrequency, 0.05f, 0.1f, 32.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("拘束の太さ (Bind Width)", &waterData->effectScale, 0.01f, 0.05f, 8.0f))
                    isGraphicsChanged = true;
                if (ImGui::SliderFloat("外側の柔らかさ (Softness)", &waterData->effectSoftness, 0.0f, 1.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("発光の強さ (Intensity)", &waterData->effectIntensity, 0.05f, 0.05f, 10.0f))
                    isGraphicsChanged = true;
            }
            // 王冠解放の紋章を切り替え、光線の密度や発光を設定します。
            else if (material == engine::MaterialType::kCrownUnlock) {
                ImGui::TextColored(ImVec4(1.0f, 0.84f, 0.25f, 1.0f), ICON_FA_MAGIC " --- Crown Unlock Settings ---");
                const char* crownTypes[] = { "魔法陣 (Magic Circle)", "王冠バースト (Crown Burst)", "解放ポータル (Unlock Portal)" };
                std::int32_t crownType = std::clamp(static_cast<std::int32_t>(waterData->effectType + 0.5f), 0, 2);

                // 種類の確定時だけ、王冠解放演出の番号を材質データへ保存する。
                if (ImGui::Combo("解放タイプ (Unlock Type)", &crownType, crownTypes, IM_ARRAYSIZE(crownTypes))) {
                    waterData->effectType = static_cast<float>(crownType);
                    isGraphicsChanged = true;
                }

                if (ImGui::DragFloat("演出速度 (Speed)", &waterData->waveSpeed, 0.05f, 0.05f, 12.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("光線の数/細かさ (Detail)", &waterData->waveFrequency, 0.05f, 0.1f, 32.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("紋章スケール (Glyph Scale)", &waterData->effectScale, 0.01f, 0.05f, 8.0f))
                    isGraphicsChanged = true;
                if (ImGui::SliderFloat("縁の柔らかさ (Softness)", &waterData->effectSoftness, 0.0f, 1.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("神々しさ (Intensity)", &waterData->effectIntensity, 0.05f, 0.05f, 10.0f))
                    isGraphicsChanged = true;
            }
            // 毒の見た目を選び、霧の厚みと胞子の模様を独立に調整します。
            else if (material == engine::MaterialType::kPoisonSpore) {
                ImGui::TextColored(ImVec4(0.55f, 1.0f, 0.25f, 1.0f), ICON_FA_SMOG " --- Poison Spore Settings ---");
                const char* sporeTypes[] = { "毒霧 (Poison Mist)", "胞子雲 (Spore Cloud)", "毒リング (Poison Ring)" };
                std::int32_t sporeType = std::clamp(static_cast<std::int32_t>(waterData->effectType + 0.5f), 0, 2);

                // 種類の確定時だけ、霧・胞子雲・リングを切り替える。
                if (ImGui::Combo("毒タイプ (Poison Type)", &sporeType, sporeTypes, IM_ARRAYSIZE(sporeTypes))) {
                    waterData->effectType = static_cast<float>(sporeType);
                    isGraphicsChanged = true;
                }

                if (ImGui::DragFloat("漂う速度 (Speed)", &waterData->waveSpeed, 0.05f, 0.05f, 12.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("霧の厚み (Density)", &waterData->waveHeight, 0.01f, 0.0f, 4.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("胞子の細かさ (Detail)", &waterData->waveFrequency, 0.05f, 0.1f, 30.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("模様スケール (Pattern Scale)", &waterData->effectScale, 0.01f, 0.05f, 8.0f))
                    isGraphicsChanged = true;
                if (ImGui::SliderFloat("境界の柔らかさ (Softness)", &waterData->effectSoftness, 0.0f, 1.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("毒の強さ (Intensity)", &waterData->effectIntensity, 0.05f, 0.05f, 8.0f))
                    isGraphicsChanged = true;
            }
            // 雲は厚みや模様スケールに加え、カメラへ向ける描画板の大きさを持ちます。
            else if (material == engine::MaterialType::kCloud) {
                ImGui::TextColored(ImVec4(0.75f, 0.9f, 1.0f, 1.0f), ICON_FA_CLOUD " --- Cloud Settings ---");
                const char* cloudTypes[] = { "雲の塊 (Puff)", "流れる雲 (Drift)", "足元の煙 (Ground Mist)" };
                std::int32_t cloudType = std::clamp(static_cast<std::int32_t>(waterData->effectType + 0.5f), 0, 2);

                // 種類の確定時だけ、雲や足元の煙の描画方式を切り替える。
                if (ImGui::Combo("雲タイプ (Cloud Type)", &cloudType, cloudTypes, IM_ARRAYSIZE(cloudTypes))) {
                    waterData->effectType = static_cast<float>(cloudType);
                    isGraphicsChanged = true;
                }

                if (ImGui::DragFloat("流れる速度 (Speed)", &waterData->waveSpeed, 0.05f, 0.05f, 12.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("厚み (Density)", &waterData->waveHeight, 0.01f, 0.0f, 4.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("雲の細かさ (Detail)", &waterData->waveFrequency, 0.05f, 0.1f, 30.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("雲スケール (Cloud Scale)", &waterData->effectScale, 0.01f, 0.05f, 8.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("描画サイズ (Billboard Size)", &waterData->billboardScale, 0.01f, 0.05f, 4.0f))
                    isGraphicsChanged = true;
                if (ImGui::SliderFloat("輪郭の柔らかさ (Softness)", &waterData->effectSoftness, 0.0f, 1.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("明るさ (Intensity)", &waterData->effectIntensity, 0.05f, 0.05f, 5.0f))
                    isGraphicsChanged = true;
            }
            // ゲートの材質を選んだときは、渦の種類と各軸の寸法を調整できる。
            else if (material == engine::MaterialType::kGatePortal) {
                // ゲートは幅・高さ・厚みを別々に調整するため、より細かい Drag 刻みを使います。
                ImGui::TextColored(ImVec4(1.0f, 0.58f, 0.18f, 1.0f), ICON_FA_MAGIC " --- Gate Portal Settings ---");
                const char* gateTypes[] = { "渦ポータル (Swirl Portal)", "暖色ゲート (Warm Gate)", "封印ゲート (Sealed Gate)" };
                std::int32_t gateType = std::clamp(static_cast<std::int32_t>(waterData->effectType + 0.5f), 0, 2);

                // 種類の確定時だけ、ゲートの描画方式を切り替える。
                if (ImGui::Combo("ゲートタイプ (Gate Type)", &gateType, gateTypes, IM_ARRAYSIZE(gateTypes))) {
                    waterData->effectType = static_cast<float>(gateType);
                    isGraphicsChanged = true;
                }

                if (ImGui::DragFloat("渦の速度 (Speed)", &waterData->waveSpeed, 0.01f, 0.05f, 12.0f, "%.3f"))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("奥行きの強さ (Depth)", &waterData->waveHeight, 0.005f, 0.05f, 5.0f, "%.3f"))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("渦の細かさ (Detail)", &waterData->waveFrequency, 0.01f, 0.1f, 36.0f, "%.3f"))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("模様スケール (Pattern Scale)", &waterData->effectScale, 0.001f, 0.01f, 8.0f, "%.3f"))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("全体サイズ (Portal Size)", &waterData->billboardScale, 0.001f, 0.01f, 8.0f, "%.3f"))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("横スケール (Scale X)", &waterData->effectScaleX, 0.001f, 0.05f, 6.0f, "%.3f"))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("縦スケール (Scale Y)", &waterData->effectScaleY, 0.001f, 0.05f, 6.0f, "%.3f"))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("厚みスケール (Scale Z)", &waterData->effectScaleZ, 0.001f, 0.0f, 3.0f, "%.3f"))
                    isGraphicsChanged = true;
                if (ImGui::SliderFloat("輪郭の柔らかさ (Softness)", &waterData->effectSoftness, 0.0f, 1.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("発光の強さ (Intensity)", &waterData->effectIntensity, 0.01f, 0.05f, 8.0f, "%.3f"))
                    isGraphicsChanged = true;
            }
            // 風弾は渦の種類を選び、帯の速度・屈折・発光を調整します。
            else if (material == engine::MaterialType::kWindOrb) {
                ImGui::TextColored(ImVec4(0.42f, 1.0f, 0.82f, 1.0f), ICON_FA_WIND " --- Wind Orb Settings ---");
                const char* windOrbTypes[] = { "安定した風弾 (Stable)", "高速の渦 (Fast)", "圧縮した風 (Compressed)" };
                std::int32_t windOrbType = std::clamp(static_cast<std::int32_t>(waterData->effectType + 0.5f), 0, 2);

                // 種類の確定時だけ、風弾の描画方式を切り替える。
                if (ImGui::Combo("風弾タイプ (Wind Orb Type)", &windOrbType, windOrbTypes, IM_ARRAYSIZE(windOrbTypes))) {
                    waterData->effectType = static_cast<float>(windOrbType);
                    isGraphicsChanged = true;
                }

                if (ImGui::DragFloat("帯の流速 (Band Speed)", &waterData->waveSpeed, 0.01f, 0.05f, 12.0f, "%.3f"))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("表面の揺れ (Surface Motion)", &waterData->waveHeight, 0.005f, 0.0f, 3.0f, "%.3f"))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("内部の細かさ (Inner Detail)", &waterData->waveFrequency, 0.05f, 0.1f, 30.0f, "%.3f"))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("屈折の強さ (Refraction)", &waterData->effectScale, 0.005f, 0.05f, 3.0f, "%.3f"))
                    isGraphicsChanged = true;
                if (ImGui::SliderFloat("帯の柔らかさ (Band Softness)", &waterData->effectSoftness, 0.0f, 1.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("発光の強さ (Intensity)", &waterData->effectIntensity, 0.01f, 0.05f, 5.0f, "%.3f"))
                    isGraphicsChanged = true;
            }
            // マグマは隆起と黒い殻の境界、水平の流れを分けて調整します。
            else if (material == engine::MaterialType::kMagma) {
                ImGui::TextColored(ImVec4(1.0f, 0.28f, 0.04f, 1.0f), ICON_FA_FIRE " --- Magma Settings ---");
                if (ImGui::DragFloat("流れる速度 (Flow Speed)", &waterData->waveSpeed, 0.01f, 0.05f, 6.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("隆起の高さ (Heave Height)", &waterData->waveHeight, 0.01f, 0.0f, 4.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("塊の細かさ (Blob Detail)", &waterData->waveFrequency, 0.05f, 0.15f, 12.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("粘度/引き伸ばし (Viscosity)", &waterData->effectScale, 0.01f, 0.1f, 5.0f))
                    isGraphicsChanged = true;
                if (ImGui::SliderFloat("黒いクラストの幅 (Crust Width)", &waterData->effectSoftness, 0.0f, 1.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("熱の強さ (Heat Intensity)", &waterData->effectIntensity, 0.05f, 0.05f, 5.0f))
                    isGraphicsChanged = true;
                ImGui::Separator();
                ImGui::Text(ICON_FA_WIND " --- Slow Flow Direction ---");
                if (ImGui::DragFloat("Flow Speed X", &waterData->flowSpeedX, 0.01f, -5.0f, 5.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("Flow Speed Y", &waterData->flowSpeedY, 0.01f, -5.0f, 5.0f))
                    isGraphicsChanged = true;
            }
            // ここまでの専用欄に該当しない水と氷では、波や水平方向の流れを同じ欄で編集する。
            else {
                // 残る材質は水と氷。水だけはスタイルと元モデル使用の組み合わせを選べます。
                const char* settingTitle = (material == engine::MaterialType::kWater) ? ICON_FA_TINT " --- Water Settings ---" :
                    ICON_FA_SNOWFLAKE " --- Ice Settings ---";
                ImGui::TextColored(ImVec4(0.0f, 0.8f, 1.0f, 1.0f), settingTitle);

                // 水に限って、見た目と水面形状を別々の一覧で選べる。
                if (material == engine::MaterialType::kWater) {
                    // effectType は「スタイル * 2 + メッシュ種別」の符号化値です。
                    // スタイル0と1がそれぞれ2種類の形状を持つため、下位の1ビットで形状を表す。
                    std::int32_t waterStyle = waterData->effectType >= 1.5f ? 1 : 0;
                    std::int32_t waterMeshType = std::clamp(static_cast<std::int32_t>(waterData->effectType + 0.5f), 0, 3) % 2;
                    const char* waterStyles[] = { "従来の海", "明るく穏やかな海" };

                    // 表現を変更したときは、現在の水面形状と組み合わせて番号を作り直す。
                    if (ImGui::Combo("水の表現", &waterStyle, waterStyles, IM_ARRAYSIZE(waterStyles))) {
                        waterData->effectType = static_cast<float>(waterStyle * 2 + waterMeshType);
                        isGraphicsChanged = true;
                    }

                    const char* waterMeshTypes[] = {
                        "専用グリッド (Recommended)",
                        "元モデルを使用 (Legacy)"
                    };

                    // 形状を変更したときは、現在の表現を保持して番号を作り直す。
                    if (ImGui::Combo("水面形状 (Surface Mesh)", &waterMeshType, waterMeshTypes, IM_ARRAYSIZE(waterMeshTypes))) {
                        waterData->effectType = static_cast<float>(waterStyle * 2 + waterMeshType);
                        isGraphicsChanged = true;
                    }

                    // 明るく穏やかな海の設定では、そのスタイル用の推奨値ボタンを表示する。
                    if (waterStyle == 1) {
                        // スタイル切替自体では調整値を変えず、推奨値は明示ボタンで適用します。
                        ImGui::TextWrapped("従来の屈折・反射・岸の泡を残し、上下の波を抑えた明るい海です。切替だけでは調整値を変更しません。");

                        // ボタンを押したフレームだけ、波の上下動を0にして関連する推奨値をまとめて設定する。
                        if (ImGui::Button("明るく穏やかな海・推奨値を適用")) {
                            waterData->waveSpeed = 0.85f;
                            waterData->waveHeight = 0.0f;
                            waterData->waveFrequency = 5.40f;
                            waterData->flowSpeedX = 0.018f;
                            waterData->flowSpeedY = 0.010f;
                            waterData->effectScale = 0.55f;
                            waterData->effectSoftness = 0.36f;
                            waterData->effectIntensity = 0.98f;
                            waterData->billboardScale = 0.65f;
                            waterData->effectScaleX = 12.0f;
                            waterData->effectScaleY = 1.05f;
                            waterData->effectScaleZ = 0.85f;
                            waterData->topDownDetail = 0.75f;
                            isGraphicsChanged = true;
                        }

                        ImGui::TextWrapped("色味はマテリアル色で調整できます。推奨値の適用は共通の水パラメーターを変更します。");
                        ImGui::TextWrapped("この海の Flow Speed は揺らぎの位相速度です。模様全体は流さず、複数方向に往復して反射が変化します。");
                    // 従来の海を選んだ場合は、専用グリッドと水の調整値を同時に指定するプリセットを表示する。
                    } else {
                        // 従来の海には用途別の二つの値セットを用意し、選んだときだけ共通パラメータを書き換えます。
                        // 南国の海を選んだ場合は、透明な浅瀬を想定した調整値を適用する。
                        if (ImGui::Button(ICON_FA_MAGIC " 南国の透明な海プリセット")) {
                            waterData->effectType = 0.0f;
                            waterData->waveSpeed = 0.85f;
                            waterData->waveHeight = 1.50f;
                            waterData->waveFrequency = 5.40f;
                            waterData->flowSpeedX = 0.018f;
                            waterData->flowSpeedY = 0.010f;
                            waterData->effectScale = 0.95f;
                            waterData->effectSoftness = 0.48f;
                            waterData->effectIntensity = 0.98f;
                            waterData->billboardScale = 1.00f;
                            waterData->effectScaleX = 12.0f;
                            waterData->effectScaleY = 0.85f;
                            waterData->effectScaleZ = 1.15f;
                            waterData->topDownDetail = 1.15f;
                            isGraphicsChanged = true;
                        }

                        ImGui::SameLine();

                        // 穏やかな水を選んだ場合は、波高と波の速さを抑えた調整値を適用する。
                        if (ImGui::Button(ICON_FA_WATER " 穏やかな水プリセット")) {
                            waterData->effectType = 0.0f;
                            waterData->waveSpeed = 0.70f;
                            waterData->waveHeight = 0.32f;
                            waterData->waveFrequency = 3.60f;
                            waterData->flowSpeedX = 0.020f;
                            waterData->flowSpeedY = 0.012f;
                            waterData->effectScale = 0.55f;
                            waterData->effectSoftness = 0.36f;
                            waterData->effectIntensity = 0.95f;
                            waterData->billboardScale = 0.72f;
                            waterData->effectScaleX = 10.0f;
                            waterData->effectScaleY = 0.78f;
                            waterData->effectScaleZ = 0.95f;
                            waterData->topDownDetail = 1.00f;
                            isGraphicsChanged = true;
                        }

                        ImGui::TextDisabled("専用グリッドは元モデルに関係なく128分割の水面として描画します");
                        ImGui::TextDisabled("透明な浅瀬には、水面の下に水底のメッシュが必要です");
                        ImGui::TextDisabled("Wave Height はワールド単位のうねり。細波は Ripple Strength で別調整");
                    }

                    // 表現を切り替えても同じ時計を確認できるように、共通部分に表示します。
                    ImGui::Text("水面時間: %.3f 秒", waterData->time);

                    // 診断欄を開いているときだけ、確認用の表示切替と時間送りを操作できる。
                    if (ImGui::TreeNode("水面アニメーションの確認")) {
                        // 診断表示と時間送りは保存用の材質変更フラグを立てません。
                        std::int32_t debugView = static_cast<std::int32_t>(waterData->waterDebugView);
                        const char* debugViews[] = { "通常の水面", "GPU時間（色で確認）", "水面の動き（法線）" };

                        // 表示切替があった場合だけ診断モードを書き換える。保存用フラグは更新しない。
                        if (ImGui::Combo("描画診断（保存対象外）", &debugView, debugViews, IM_ARRAYSIZE(debugViews))) {
                            waterData->waterDebugView = static_cast<float>(debugView);
                        }

                        ImGui::TextWrapped("GPU時間は水面の色が変化します。時間送りでも色が変わらない場合、設定値ではなく描画経路・読み込んだシェーダーを確認します。");
                        ImGui::Text("模様の時刻: %.3f", waterData->time * (std::max)(waterData->waveSpeed, 0.0f));
                        ImGui::Text("流れの積算: X %.4f / Y %.4f", waterData->uvOffsetX, waterData->uvOffsetY);
                        ImGui::TextWrapped("一時停止してから進めると、水面だけの変化を比較できます。時間の操作は保存しません。");

                        // 本体と同じ更新処理で時計と流れを一緒に進め、設定値は変更しません。
                        if (ImGui::Button("水面を1秒進める")) {
                            selectedObject->GetMeshRenderer()->AdvanceWaterAnimation(1.0f);
                        }

                        ImGui::SameLine();

                        // 5秒送りが押されたときも、時計と流れを同じ更新経路で進める。
                        if (ImGui::Button("水面を5秒進める")) {
                            selectedObject->GetMeshRenderer()->AdvanceWaterAnimation(5.0f);
                        }

                        ImGui::TreePop();
                    }
                }

                if (ImGui::DragFloat("Wave Speed (波の速さ)", &waterData->waveSpeed, 0.05f, 0.0f, 10.0f))
                    isGraphicsChanged = true;

            // 穏やかな海では上下動を使わないため、波高の入力を無効化します。
                ImGui::BeginDisabled(material == engine::MaterialType::kWater && waterData->effectType >= 1.5f);
                if (ImGui::DragFloat("Wave Height (波の高さ)", &waterData->waveHeight, 0.05f, 0.0f, 10.0f))
                    isGraphicsChanged = true;
                ImGui::EndDisabled();
                if (ImGui::DragFloat("Wave Frequency (波の細かさ)", &waterData->waveFrequency, 0.05f, 0.0f, 20.0f))
                    isGraphicsChanged = true;
                ImGui::Separator();
                ImGui::Text(ICON_FA_WIND " --- Flow Settings ---");
                if (ImGui::DragFloat("Flow Speed X", &waterData->flowSpeedX, 0.01f, -50.0f, 50.0f))
                    isGraphicsChanged = true;
                if (ImGui::DragFloat("Flow Speed Y", &waterData->flowSpeedY, 0.01f, -50.0f, 50.0f))
                    isGraphicsChanged = true;
                // 水の場合だけ、波と流れに続いて水面の光学表現を調整できる。
                if (material == engine::MaterialType::kWater) {
                    ImGui::Separator();
                    ImGui::Text(ICON_FA_TINT " --- Surface Settings ---");

                    // 明るく穏やかな海のときは、上下動と細波の値が独立していることを案内する。
                    if (waterData->effectType >= 1.5f) {
                        ImGui::TextWrapped("水面の上下動はありません。細波の強さは細かな揺らぎだけを調整し、0でも大きな流れと反射は残ります。");
                    }

                    if (ImGui::DragFloat("屈折の強さ (Refraction)", &waterData->effectScale, 0.01f, 0.0f, 3.0f))
                        isGraphicsChanged = true;
                    if (ImGui::SliderFloat("泡の広がり (Foam Width)", &waterData->effectSoftness, 0.0f, 1.0f))
                        isGraphicsChanged = true;
                    if (ImGui::DragFloat("水面の明るさ (Brightness)", &waterData->effectIntensity, 0.05f, 0.05f, 4.0f))
                        isGraphicsChanged = true;
                    if (ImGui::DragFloat("水中の色むら (Subsurface Variation)", &waterData->billboardScale, 0.01f, 0.0f, 2.0f))
                        isGraphicsChanged = true;
                    if (ImGui::DragFloat("深さ色の範囲 (Depth Range)", &waterData->effectScaleX, 0.10f, 1.0f, 30.0f))
                        isGraphicsChanged = true;
                    if (ImGui::DragFloat("反射の明るさ (Reflection Brightness)", &waterData->effectScaleY, 0.01f, 0.0f, 3.0f))
                        isGraphicsChanged = true;
                    if (ImGui::DragFloat("接触泡の強さ (Foam Intensity)", &waterData->effectScaleZ, 0.01f, 0.0f, 3.0f))
                        isGraphicsChanged = true;
                    if (ImGui::DragFloat("細波の強さ (Ripple Strength)", &waterData->topDownDetail, 0.01f, 0.0f, 2.5f))
                        isGraphicsChanged = true;
                }
            }
        }
    }
#else
    (void)selectedObject;
    (void)material;
    (void)isGraphicsChanged;
#endif
}

} // namespace engine
