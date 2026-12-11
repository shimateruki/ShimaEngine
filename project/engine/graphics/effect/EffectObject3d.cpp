#include <cstdint>
#include "EffectObject3D.h"
#include <numbers>
#include <array>
#include <bit>
#include <map>
#include <mutex>
#include "SrvManager.h"
#include "WinApp.h"
#include "Easing.h"
#include <cassert>
#include <DebugConsole.h>
#include <ModelManager.h>
#include "TextureManager.h"
#include <fstream>
#include <nlohmann/json.hpp>

namespace {
// 球とリングだけを形状・UV・ModelCommon別に共有し、色や再生状態は個体側へ残します。
using MeshCacheKey = std::pair<uintptr_t, std::array<uint32_t, 7>>;
std::map<MeshCacheKey, std::shared_ptr<engine::Model>> proceduralMeshCache;
std::mutex proceduralMeshCacheMutex;
constexpr size_t kMaxCachedProceduralMeshes = 32;
constexpr const char* kDefaultWhiteTexture = "Resources/sprite/common/white.png";

// 未設定テクスチャ用SRVを共有し、Effectの描画ごとのファイル確認を避けます。
uint32_t GetDefaultWhiteTextureHandle() {
    static uint32_t sHandle = 0;

    // まだ白画像のハンドルを取得できていない場合に、共有先からロードします。
    if (sHandle == 0) {
        sHandle = engine::TextureManager::GetInstance()->Load(kDefaultWhiteTexture);
    }

    return sHandle;
}

float ResolveTargetRootYaw(engine::Object3D* targetObject) {
    // エフェクトの追従向きを、対象のルートが持つ水平方向の角度から決める。
    if (!targetObject) {
        return 0.0f;
    }

    engine::Object3D* rootObject = targetObject;

    while (rootObject && rootObject->GetParent()) {
        rootObject = rootObject->GetParent();
    }

    return rootObject ? rootObject->GetRotation().y : targetObject->GetRotation().y;
}
}

namespace engine {

// 数値で保存された補間方式を評価し、未知の番号は線形補間に戻します。
float ApplyEasing1(std::int32_t type, float t) {
    // 番号はエディターと共通です。各3種は In、Out、InOut の順に並び、未知の番号では経過率をそのまま使います。
    switch (type) {
    case 0: return Easing::Linear(t);

    case 1: return Easing::InSine(t);
    case 2: return Easing::OutSine(t);
    case 3: return Easing::InOutSine(t);

    case 4: return Easing::InQuad(t);
    case 5: return Easing::OutQuad(t);
    case 6: return Easing::InOutQuad(t);

    case 7: return Easing::InCubic(t);
    case 8: return Easing::OutCubic(t);
    case 9: return Easing::InOutCubic(t);

    case 10: return Easing::InQuart(t);
    case 11: return Easing::OutQuart(t);
    case 12: return Easing::InOutQuart(t);

    case 13: return Easing::InQuint(t);
    case 14: return Easing::OutQuint(t);
    case 15: return Easing::InOutQuint(t);

    case 16: return Easing::InExpo(t);
    case 17: return Easing::OutExpo(t);
    case 18: return Easing::InOutExpo(t);

    case 19: return Easing::InCirc(t);
    case 20: return Easing::OutCirc(t);
    case 21: return Easing::InOutCirc(t);

    case 22: return Easing::InBack(t);
    case 23: return Easing::OutBack(t);
    case 24: return Easing::InOutBack(t);

    case 25: return Easing::InElastic(t);
    case 26: return Easing::OutElastic(t);
    case 27: return Easing::InOutElastic(t);

    case 28: return Easing::InBounce(t);
    case 29: return Easing::OutBounce(t);
    case 30: return Easing::InOutBounce(t);

    default: return Easing::Linear(t);
    }
}

// Object3dの描画基盤を確認してから、エフェクト専用マテリアル定数を準備します。
void EffectObject3D::Initialize(engine::Object3DCommon* common) {
    // 共通設定・DirectX・デバイスのいずれかが欠けていれば、エフェクト用の描画を準備できません。
    if (!common || !common->GetDxCommon() || !common->GetDxCommon()->GetDevice()) {
        DebugConsole::GetInstance()->AddLog(LogLevel::kError, "[EffectObject3d] Initialize failed: invalid Object3dCommon.");
        return;
    }

    // 先に通常の3Dオブジェクトの資源を準備し、続けてエフェクト専用の定数バッファを作ります。
    engine::Object3D::Initialize(common);

    // エフェクト用マテリアルバッファの生成
    CreateMaterialBuffer(common->GetDxCommon()->GetDevice());
}

// GPU定数バッファを256バイト境界で作成・Mapし、各効果を中立値から初期化します。
// 作成またはMapに失敗したら参照を空へ戻してfalseを返します。
bool EffectObject3D::CreateMaterialBuffer(ID3D12Device* device) {
    materialBuffer_.Reset();
    materialData_ = nullptr;

    // 有効なデバイスを受け取らなければ、古い参照を解除した状態で失敗を返します。
    if (!device) {
        DebugConsole::GetInstance()->AddLog(LogLevel::kError, "[EffectObject3d] material buffer creation failed: device is null.");
        return false;
    }

    // 255を足して下位8ビットを落とすことで、必要バイト数を次の256バイト境界へ切り上げます。
    UINT sizeAligned = (sizeof(EffectMaterial) + 0xff) & ~0xff;

    D3D12_HEAP_PROPERTIES heapProps{};
    heapProps.Type = D3D12_HEAP_TYPE_UPLOAD;

    D3D12_RESOURCE_DESC resDesc{};
    resDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    resDesc.Width = sizeAligned;
    resDesc.Height = 1;
    resDesc.DepthOrArraySize = 1;
    resDesc.MipLevels = 1;
    resDesc.SampleDesc.Count = 1;
    resDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    HRESULT hr = device->CreateCommittedResource(
        &heapProps,
        D3D12_HEAP_FLAG_NONE,
        &resDesc,
        D3D12_RESOURCE_STATE_GENERIC_READ,
        nullptr,
        IID_PPV_ARGS(&materialBuffer_)
    );

    // バッファの確保が失敗したか有効な参照が無ければ、CPU書き込みへ進みません。
    if (FAILED(hr) || !materialBuffer_) {
        DebugConsole::GetInstance()->AddLog(LogLevel::kError, "[EffectObject3d] material buffer creation failed.");
        return false;
    }

    // マッピングして初期値を書き込む
    hr = materialBuffer_->Map(0, nullptr, reinterpret_cast<void**>(&materialData_));

    // Mapが失敗したかCPUの書き込み先が取れない場合は、バッファと参照を解除します。
    if (FAILED(hr) || !materialData_) {
        DebugConsole::GetInstance()->AddLog(LogLevel::kError, "[EffectObject3d] material buffer map failed.");
        materialBuffer_.Reset();
        materialData_ = nullptr;
        return false;
    }

    // 書き込み先が確定してから、再利用時と同じ初期値を設定します。
    ResetForReuse();
    return true;
}

void EffectObject3D::ResetForReuse() {
    // 再利用前の追従先・描画素材・形状・アニメーションを持ち越さない。
    targetObject_ = nullptr;
    offsetPos_ = offsetRot_ = {};
    meshSettings_ = {};
    currentTime_ = 0.0f; lifetime_ = 1.0f;
    isPlaying_ = isAutoLoop_ = false;
    easingType_ = 0; blendMode_ = BlendMode::kAdd;
    startScale_ = endScale_ = {1.0f, 1.0f, 1.0f};
    startColor_ = endColor_ = engine::colors::kWhite;
    noiseTextureHandle_ = rampTextureHandle_ = 0;
    SetTranslate({}); SetRotation({}); SetScale({1.0f, 1.0f, 1.0f}); SetIsVisible(true);
    // 描画実体がある場合は、以前のモデルを外して白テクスチャへ戻します。
    if (GetMeshRenderer()) {
        GetMeshRenderer()->SetModel(static_cast<engine::Model*>(nullptr));
        GetMeshRenderer()->SetTexture(kDefaultWhiteTexture);
    }
    // 描画側の借用モデル参照を外した後で、生成メッシュの所有参照を解放します。
    dynamicModel_.reset();
    proceduralVertices_.clear(); proceduralIndices_.clear();
    // モデルや再生状態の初期化はここまでで完了。GPU定数バッファがなければ初期値を書き込めない。
    if (!materialData_) return;
    *materialData_ = {};
    materialData_->color = { 1.0f, 1.0f, 1.0f, 1.0f };
    materialData_->scrollSpeed = { 0.0f, -1.0f }; // デフォルトはV方向に流れる
    materialData_->time = 0.0f;
    materialData_->intensity = 2.0f; // 少し光らせる
    materialData_->distortionStrength = 0.0f; // 既定では歪みを加えない
    materialData_->distortionSpeed = 15.0f;
    materialData_->edgeFadeStrength = 1.5f;
    materialData_->alphaReference = 0.0f;     // デフォルト: 完全透明のみdiscard
    materialData_->enableDistortion = 0;
    materialData_->useTextureColor = 0;
    materialData_->chantFlowStrength = 0.0f;
    materialData_->chantRibbonStrength = 0.0f;
    materialData_->ringEnergyStrength = 0.0f;
    materialData_->ringSpinSpeed = 0.0f;
}

void EffectObject3D::Update(float deltaTime) {
    // 再生中でなくなった場合や材質領域が未確保の場合は、時間と外観を更新しません。
    if (!isPlaying_ || !materialData_)
        return;

    // 再生寿命とUVスクロールは同じ経過秒を使う。描画用進捗だけ寿命内へ制限する。
    currentTime_ += deltaTime;
    materialData_->time += deltaTime; // UVスクロール用

    // 秒で保持している再生時刻を寿命で割り、色・形・消失が共有する無次元の進捗に直す。
    float progress = std::clamp(currentTime_ / lifetime_, 0.0f, 1.0f);

    // Editor指定のイージングを、軌跡の出現と消滅、色・大きさへ共通で使う。
    float easeProgress = ApplyEasing1(easingType_, progress);

    // 先に軌跡を見せ、後半50%でディゾルブを進める。
    materialData_->revealProgress = easeProgress;

    materialData_->dissolveFade = std::clamp((easeProgress - 0.5f) * 2.0f, 0.0f, 1.0f);

    // 歪み演出のUV計算に現在の画面寸法を渡す。
    materialData_->screenSize = { (float)WinApp::GetClientWidth(), (float)WinApp::GetClientHeight() };

    // 指定した開始・終了のスケールと色を、同じ進捗で補間する。
    engine::Vector3 currentScale;
    currentScale.x = std::lerp(startScale_.x, endScale_.x, easeProgress);
    currentScale.y = std::lerp(startScale_.y, endScale_.y, easeProgress);
    currentScale.z = std::lerp(startScale_.z, endScale_.z, easeProgress);
    SetScale(currentScale);

    engine::Vector4 currentColor;
    currentColor.x = std::lerp(startColor_.x, endColor_.x, easeProgress);
    currentColor.y = std::lerp(startColor_.y, endColor_.y, easeProgress);
    currentColor.z = std::lerp(startColor_.z, endColor_.z, easeProgress);
    currentColor.w = std::lerp(startColor_.w, endColor_.w, easeProgress);
    SetColor(currentColor);

    // 対象に付く場合はローカルオフセットを対象のワールド行列へ通し、根元のYawを合成する。
    if (targetObject_) {
        engine::Matrix4x4 worldMat = targetObject_->GetWorldMatrix();
        engine::Vector3 followPos = engine::Math::TransformNormal(offsetPos_, worldMat);
        followPos.x += worldMat.m[3][0];
        followPos.y += worldMat.m[3][1];
        followPos.z += worldMat.m[3][2];

        const float targetYaw = ResolveTargetRootYaw(targetObject_);
        SetTranslate(followPos);
        SetRotation({ offsetRot_.x, offsetRot_.y + targetYaw, offsetRot_.z });
    }

    // 寿命到達時は自動ループなら時間を戻し、単発なら再生を止める。
    if (progress >= 1.0f) {
        // 寿命を超えると形状と色の進行は先頭へ戻ります。UV用の経過秒はこの分岐では戻しません。
        if (isAutoLoop_) {
            currentTime_ = 0.0f; // 経過時間をリセットしてループ
        // 単発なら終了色と終了サイズを保った時点で、以降の更新を停止します。
        } else {
            isPlaying_ = false;
        }
    }

    // 行列の更新だけ行う（Object3D::Update を丸ごと呼ぶと
    // UpdateAttachedEffects や UpdateParticle が再帰的に走ってしまうため）
    UpdateLocalMatrix();
    UpdateWorldMatrix();

    // 描画実体がある場合は、確定した行列をレンダラーへ反映します。
    if (GetMeshRenderer()) {
        GetMeshRenderer()->Update();
    }
}

// 専用パイプラインと必要なSRVを束ねて描画し、未設定素材には白画像を代用します。
void EffectObject3D::Draw(ID3D12Resource* pointLightResource, ID3D12Resource* spotLightResource) {
    (void)pointLightResource;
    (void)spotLightResource;
    DrawWithWvp(GetMeshRenderer() ? GetMeshRenderer()->GetWvpResource() : nullptr);
}

void EffectObject3D::DrawForCamera(engine::Camera* camera, ID3D12Resource* pointLightResource,
                                   ID3D12Resource* spotLightResource, std::int32_t previewBufferIndex) {
    (void)pointLightResource;
    (void)spotLightResource;
    // カメラと描画実体があり、表示対象になっている場合にだけ専用視点へ描画します。
    if (!camera || !GetIsRenderVisible() || !GetMeshRenderer()) return;
    // 通常画面の行列を上書きせず、指定カメラの専用枠に書いたWVPを使います。
    ID3D12Resource* previewWvpResource = nullptr;
    ID3D12Resource* previewCameraResource = nullptr;
    // 指定されたプレビュー枠の定数を確保できなければ、描画へ進みません。
    if (!GetMeshRenderer()->PreparePreviewCameraData(camera, previewBufferIndex, previewWvpResource,
                                                      previewCameraResource)) return;
    DrawWithWvp(previewWvpResource);
}

void EffectObject3D::DrawWithWvp(ID3D12Resource* wvpResource) {

    // 描画基盤、メッシュ、WVPのどれかが利用できない場合は描画命令を発行しません。
    if (!GetObjectCommon() || !GetMeshRenderer() || !wvpResource)
        return;
    engine::Model* model = GetMeshRenderer()->GetModel();
    if (!model) {
        // モデルなしのままGPUへ描画要求を出さない。
        DebugConsole::GetInstance()->AddLog(LogLevel::kError, "  Error: Model is NULL! Drawing skipped.");
        return;
    }

    ID3D12GraphicsCommandList* commandList = GetObjectCommon()->GetDxCommon()->GetCommandList();

    // 通常の3Dマテリアルとは異なる専用パイプラインへ切り替える。
    GetObjectCommon()->SetEffectGraphicsCommand(blendMode_);

    // ルートスロットの順序はエフェクト用RootSignatureと一致させる。
    // 0: VSのWVP、1: 予備のVS定数、2: PSマテリアル。
    commandList->SetGraphicsRootConstantBufferView(0, wvpResource->GetGPUVirtualAddress());

    // 未使用のVS定数スロットにも有効なリソースを割り当てる。
    commandList->SetGraphicsRootConstantBufferView(1, wvpResource->GetGPUVirtualAddress());

    commandList->SetGraphicsRootConstantBufferView(2, materialBuffer_->GetGPUVirtualAddress());

    // テクスチャ未設定時は白画像を使い、必要なGrab/Noise/RampのSRVを順に束ねる。
    const uint32_t fallbackTextureHandle = GetDefaultWhiteTextureHandle();
    uint32_t texHandle = GetMeshRenderer()->GetTextureHandle();

    // メイン画像が未設定なら、基準色が変化しない白画像を束ねます。
    if (texHandle == 0) {
        texHandle = fallbackTextureHandle;
    }

    engine::SrvManager::GetInstance()->SetGraphicsRootDescriptorTable(commandList, 3, texHandle);
    uint32_t grabSrvHandle = GetObjectCommon()->GetDxCommon()->GetGrabSrvHandle();

    // 背景を取得済みの場合に、そのGrab用SRVを歪みの参照先へ割り当てます。
    if (grabSrvHandle > 0) {
        engine::SrvManager::GetInstance()->SetGraphicsRootDescriptorTable(commandList, 4, grabSrvHandle);
    }

    uint32_t noiseHandle = noiseTextureHandle_;

    if (noiseHandle == 0) {
        // Noise未設定でもRootSignatureに有効なSRVを渡す。
        noiseHandle = fallbackTextureHandle;
    }

    engine::SrvManager::GetInstance()->SetGraphicsRootDescriptorTable(commandList, 5, noiseHandle);
    uint32_t rampHandle = rampTextureHandle_;

    // カラーランプの画像が未設定の場合も、代用の白画像をスロットへ割り当てます。
    if (rampHandle == 0) {
        rampHandle = fallbackTextureHandle;
    }

    engine::SrvManager::GetInstance()->SetGraphicsRootDescriptorTable(commandList, 6, rampHandle);

    // 頂点構造とマテリアルが確定してからメッシュ本体を描く。
    model->DrawMeshOnly();
}

// 弧の内外径と厚みからSlash形状を組み、三日月形では両端を細く絞ります。
void EffectObject3D::GenerateSlashVertices(float angleDeg, float inRad, float outRad, float thickness, float spiralPitch, std::int32_t segments, bool isCrescent) {
    proceduralVertices_.clear();
    proceduralIndices_.clear();

    // 保存した弧の角度は度です。ラジアンへ直した後に半分ずらし、正面を中心に左右へ同じ角度だけ広げます。
    float angleRad = angleDeg * (std::numbers::pi_v<float> / 180.0f);
    float startAngle = -angleRad / 2.0f;
    float angleStep = angleRad / segments;

    float pitchStep = spiralPitch / segments;

    for (std::int32_t i = 0; i <= segments; ++i) {
        float currentAngle = startAngle + (angleStep * i);
        float s = sinf(currentAngle);
        float c = cosf(currentAngle);
        float u = (float)i / segments;

        // 螺旋の全上昇量を断面数で割り、Yの中央が0になるよう両端へ振り分けます。
        float currentY = pitchStep * i - (spiralPitch / 2.0f);

        // 三日月形では弧の両端で内径を外径に寄せ、厚みもゼロへ絞る。
        float currentInRad = inRad;
        float currentOutRad = outRad;
        float currentThick = thickness;

        // 三日月を生成する場合にだけ、弧の両端へ向けて内周幅と厚みを落とします。
        if (isCrescent) {
            float taper = sinf(u * std::numbers::pi_v<float>);

            currentInRad = outRad - (outRad - inRad) * taper;

            currentThick = thickness * taper;
        }

        // 一断面を内縁・上面・下面・外縁の四頂点で表す。
        float midRad = (currentInRad + currentOutRad) / 2.0f;
        float halfThick = currentThick / 2.0f;

        // 内縁はUVのV=1側に置く。
        engine::Model::VertexData vIn;
        vIn.position = { s * currentInRad, currentY, c * currentInRad, 1.0f };
        vIn.texcoord = { u, 1.0f };
        vIn.normal = { 0.0f, 1.0f, 0.0f };

        // 中央上面と下面は厚み分だけY座標を分ける。
        engine::Model::VertexData vTop;
        vTop.position = { s * midRad, currentY + halfThick, c * midRad, 1.0f };
        vTop.texcoord = { u, 0.5f };
        vTop.normal = { s, 1.0f, c };

        engine::Model::VertexData vBottom;
        vBottom.position = { s * midRad, currentY - halfThick, c * midRad, 1.0f };
        vBottom.texcoord = { u, 0.5f };
        vBottom.normal = { s, -1.0f, c };

        // 外縁はUVのV=0側に置く。
        engine::Model::VertexData vOut;
        vOut.position = { s * currentOutRad, currentY, c * currentOutRad, 1.0f };
        vOut.texcoord = { u, 0.0f };
        vOut.normal = { 0.0f, 1.0f, 0.0f };

        proceduralVertices_.push_back(vIn);
        proceduralVertices_.push_back(vTop);
        proceduralVertices_.push_back(vBottom);
        proceduralVertices_.push_back(vOut);
    }

    // 隣り合う断面の四頂点を面ごとに二三角形でつなぐ。
    for (std::int32_t i = 0; i < segments; ++i) {
        uint32_t curr = i * 4;
        uint32_t next = (i + 1) * 4;
        proceduralIndices_.push_back(curr + 0);
        proceduralIndices_.push_back(curr + 1);
        proceduralIndices_.push_back(next + 0);
        proceduralIndices_.push_back(curr + 1);
        proceduralIndices_.push_back(next + 1);
        proceduralIndices_.push_back(next + 0);
        proceduralIndices_.push_back(curr + 1);
        proceduralIndices_.push_back(curr + 3);
        proceduralIndices_.push_back(next + 1);
        proceduralIndices_.push_back(curr + 3);
        proceduralIndices_.push_back(next + 3);
        proceduralIndices_.push_back(next + 1);
        proceduralIndices_.push_back(curr + 0);
        proceduralIndices_.push_back(next + 0);
        proceduralIndices_.push_back(curr + 2);
        proceduralIndices_.push_back(curr + 2);
        proceduralIndices_.push_back(next + 0);
        proceduralIndices_.push_back(next + 2);
        proceduralIndices_.push_back(curr + 2);
        proceduralIndices_.push_back(next + 2);
        proceduralIndices_.push_back(curr + 3);
        proceduralIndices_.push_back(curr + 3);
        proceduralIndices_.push_back(next + 2);
        proceduralIndices_.push_back(next + 3);
    }
}

// ローカルZ方向へ伸びる突き形状を作り、側面と底面に両向きの三角形を入れます。
void EffectObject3D::GenerateThrustVertices(float length, float radius, std::int32_t segments) {
    proceduralVertices_.clear();
    proceduralIndices_.clear();

    float angleStep = (2.0f * std::numbers::pi_v<float>) / segments;

    // 0: 先端 (Z軸の奥)
    engine::Model::VertexData tip;
    tip.position = { 0.0f, 0.0f, length, 1.0f };
    tip.texcoord = { 0.5f, 0.0f };
    tip.normal = { 0.0f, 0.0f, 1.0f };
    proceduralVertices_.push_back(tip);

    // 1: 底面の中心 (フタ用)
    engine::Model::VertexData baseCenter;
    baseCenter.position = { 0.0f, 0.0f, 0.0f, 1.0f };
    baseCenter.texcoord = { 0.5f, 1.0f };
    baseCenter.normal = { 0.0f, 0.0f, -1.0f };
    proceduralVertices_.push_back(baseCenter);

    // 2~: 根元の円周上の頂点
    uint32_t offset = 2;

    for (std::int32_t i = 0; i <= segments; ++i) {
        float angle = i * angleStep;
        float s = sinf(angle);
        float c = cosf(angle);
        float u = (float)i / segments;

        engine::Model::VertexData v;
        v.position = { c * radius, s * radius, 0.0f, 1.0f };
        v.texcoord = { u, 1.0f };
        v.normal = { c, s, 0.0f };
        proceduralVertices_.push_back(v);
    }

    // インデックス生成 (確実に表示させるため表裏両方張る)
    for (std::int32_t i = 0; i < segments; ++i) {
        uint32_t curr = offset + i;
        uint32_t next = offset + i + 1;

        // 側面 (両面)
        proceduralIndices_.push_back(0);
        proceduralIndices_.push_back(curr);
        proceduralIndices_.push_back(next);
        proceduralIndices_.push_back(0);
        proceduralIndices_.push_back(next);
        proceduralIndices_.push_back(curr);

        // 底面のフタ (両面)
        proceduralIndices_.push_back(1);
        proceduralIndices_.push_back(next);
        proceduralIndices_.push_back(curr);
        proceduralIndices_.push_back(1);
        proceduralIndices_.push_back(curr);
        proceduralIndices_.push_back(next);
    }
}

} // namespace engine

#include <fstream>
namespace engine {

// 生成済みの頂点と三角形をOBJに書き出し、UVの上下方向と添字の基準を変換する。
void EffectObject3D::ExportToObj(const std::string& filePath) const {
    std::ofstream file(filePath);
    // 出力先を開けない場合は、頂点や面を書かず終了します。
    if (!file.is_open())
        return;
    
    for (const auto& v : proceduralVertices_) {
        file << "v " << v.position.x << " " << v.position.y << " " << v.position.z << "\n";
    }

    for (const auto& v : proceduralVertices_) {
        // DirectX の V を反転して OBJ 標準に合わせる
        file << "vt " << v.texcoord.x << " " << (1.0f - v.texcoord.y) << "\n";
    }

    for (const auto& v : proceduralVertices_) {
        file << "vn " << v.normal.x << " " << v.normal.y << " " << v.normal.z << "\n";
    }
    
    // インデックスは 1 始まり
    for (size_t i = 0; i < proceduralIndices_.size(); i += 3) {
        uint32_t i0 = proceduralIndices_[i] + 1;
        uint32_t i1 = proceduralIndices_[i + 1] + 1;
        uint32_t i2 = proceduralIndices_[i + 2] + 1;
        file << "f " << i0 << "/" << i0 << "/" << i0 << " "
                     << i1 << "/" << i1 << "/" << i1 << " "
                     << i2 << "/" << i2 << "/" << i2 << "\n";
    }

    file.close();
}

void EffectObject3D::GenerateSphereVertices(float radius, std::int32_t segments, std::int32_t rings) {
    // 緯度ごとのリングを作り、UVの継ぎ目用に各リングの端点を重複させる。
    proceduralVertices_.clear();
    proceduralIndices_.clear();

    for (std::int32_t r = 0; r <= rings; ++r) {
        float v = (float)r / rings;
        // 極から反対側の極までを0～πラジアンで進めます。緯度で変わる横半径の上に、経度の一周分の頂点を置きます。
        float phi = v * std::numbers::pi_v<float>;
        float y = cosf(phi) * radius;
        float ringRad = sinf(phi) * radius;

        for (std::int32_t s = 0; s <= segments; ++s) {
            float u = (float)s / segments;
            float theta = u * 2.0f * std::numbers::pi_v<float>;
            float x = sinf(theta) * ringRad;
            float z = cosf(theta) * ringRad;

            engine::Model::VertexData vertex;
            vertex.position = {x, y, z, 1.0f};
            vertex.texcoord = {u, v};
            engine::Vector3 norm = {x, y, z};
            float vectorLength = sqrtf(x*x + y*y + z*z);

            // 半径の大きさが十分ある場合は、中心からの方向を単位法線にします。
            if (vectorLength > 0.0001f) {
                norm.x /= vectorLength;
                norm.y /= vectorLength;
                norm.z /= vectorLength;
            }
            vertex.normal = norm;
            proceduralVertices_.push_back(vertex);
        }
    }

    for (std::int32_t r = 0; r < rings; ++r) {
        // 隣り合うリングを2枚の三角形でつなぎ、球の表面を構成する。
        for (std::int32_t s = 0; s < segments; ++s) {
            uint32_t curr = r * (segments + 1) + s;
            uint32_t next = curr + (segments + 1);

            proceduralIndices_.push_back(curr);
            proceduralIndices_.push_back(next);
            proceduralIndices_.push_back(curr + 1);

            proceduralIndices_.push_back(curr + 1);
            proceduralIndices_.push_back(next);
            proceduralIndices_.push_back(next + 1);
        }
    }
}

// Y軸を中心に円柱を作ります。側面と上下のふたで法線とUVを分けます。
void EffectObject3D::GenerateCylinderVertices(float radius, float height, std::int32_t segments) {
    proceduralVertices_.clear();
    proceduralIndices_.clear();

    float halfH = height / 2.0f;

    // 側面は下端と上端の円周を作り、同じ位置でUVの端が分かれる頂点を含めます。
    uint32_t offset = 0;

    for (std::int32_t i = 0; i <= 1; ++i) { 
        float v = 1.0f - (float)i;
        float y = (i == 0) ? -halfH : halfH;

        for (std::int32_t s = 0; s <= segments; ++s) {
            float u = (float)s / segments;
            float theta = u * 2.0f * std::numbers::pi_v<float>;
            float x = sinf(theta) * radius;
            float z = cosf(theta) * radius;

            engine::Model::VertexData vertex;
            vertex.position = {x, y, z, 1.0f};
            vertex.texcoord = {u, v};
            vertex.normal = {sinf(theta), 0.0f, cosf(theta)};
            proceduralVertices_.push_back(vertex);
        }
    }

    for (std::int32_t s = 0; s < segments; ++s) {
        uint32_t curr = offset + s;
        uint32_t next = curr + (segments + 1);
        proceduralIndices_.push_back(curr);
        proceduralIndices_.push_back(next);
        proceduralIndices_.push_back(curr + 1);
        proceduralIndices_.push_back(curr + 1);
        proceduralIndices_.push_back(next);
        proceduralIndices_.push_back(next + 1);
    }

    // 上面に専用の四角形テクスチャを円周へ写すため、側面と別の頂点を使います。
    offset = (uint32_t)proceduralVertices_.size();
    // 側面の頂点と共有すると法線やUVが混ざるため、上面専用の中心と円周を追加します。
    engine::Model::VertexData topCenter;
    topCenter.position = {0, halfH, 0, 1.0f};
    topCenter.texcoord = {0.5f, 0.5f};
    topCenter.normal = {0, 1, 0};
    proceduralVertices_.push_back(topCenter);

    for (std::int32_t s = 0; s <= segments; ++s) {
        float theta = ((float)s / segments) * 2.0f * std::numbers::pi_v<float>;
        engine::Model::VertexData v;
        v.position = {sinf(theta) * radius, halfH, cosf(theta) * radius, 1.0f};
        v.texcoord = {0.5f + sinf(theta)*0.5f, 0.5f + cosf(theta)*0.5f}; // UVは円形にマッピング
        v.normal = {0, 1, 0};
        proceduralVertices_.push_back(v);
    }

    for (std::int32_t s = 0; s < segments; ++s) {
        proceduralIndices_.push_back(offset);
        proceduralIndices_.push_back(offset + 1 + s);
        proceduralIndices_.push_back(offset + 1 + s + 1);
    }

    // 下面のふたは、上面と逆の頂点順と法線で閉じます。
    offset = (uint32_t)proceduralVertices_.size();
    // 下面では法線を下向きにして、三角形の頂点順を上面とは逆にします。
    engine::Model::VertexData botCenter;
    botCenter.position = {0, -halfH, 0, 1.0f};
    botCenter.texcoord = {0.5f, 0.5f};
    botCenter.normal = {0, -1, 0};
    proceduralVertices_.push_back(botCenter);

    for (std::int32_t s = 0; s <= segments; ++s) {
        float theta = ((float)s / segments) * 2.0f * std::numbers::pi_v<float>;
        engine::Model::VertexData v;
        v.position = {sinf(theta) * radius, -halfH, cosf(theta) * radius, 1.0f};
        v.texcoord = {0.5f + sinf(theta)*0.5f, 0.5f - cosf(theta)*0.5f};
        v.normal = {0, -1, 0};
        proceduralVertices_.push_back(v);
    }

    for (std::int32_t s = 0; s < segments; ++s) {
        proceduralIndices_.push_back(offset);
        proceduralIndices_.push_back(offset + 1 + s + 1);
        proceduralIndices_.push_back(offset + 1 + s);
    }
}

void EffectObject3D::GenerateBoxVertices(const engine::Vector3& size) {
    // 各面に独立した法線とUVを持たせ、箱の角が滑らかに補間されないようにする。
    proceduralVertices_.clear();
    proceduralIndices_.clear();
    float x = size.x / 2.0f;
    float y = size.y / 2.0f;
    float z = size.z / 2.0f;
    engine::Vector3 p[] = { {-x,-y,z}, {x,-y,z}, {-x,y,z}, {x,y,z}, {-x,-y,-z}, {x,-y,-z}, {-x,y,-z}, {x,y,-z} };
    std::int32_t faces[6][4] = {{0,1,2,3}, {5,4,7,6}, {2,3,6,7}, {4,5,0,1}, {1,5,3,7}, {4,0,6,2}};
    engine::Vector3 n[6] = {{0,0,1}, {0,0,-1}, {0,1,0}, {0,-1,0}, {1,0,0}, {-1,0,0}};
    engine::Vector2 uv[4] = {{0,1}, {1,1}, {0,0}, {1,0}};

    for(std::int32_t i=0; i<6; ++i) {
        uint32_t base = i * 4;

        for(std::int32_t j=0; j<4; ++j) {
            engine::Model::VertexData v;
            v.position = {p[faces[i][j]].x, p[faces[i][j]].y, p[faces[i][j]].z, 1.0f};
            v.normal = n[i];
            v.texcoord = uv[j];
            proceduralVertices_.push_back(v);
        }

        proceduralIndices_.push_back(base);
        proceduralIndices_.push_back(base+1);
        proceduralIndices_.push_back(base+2);
        proceduralIndices_.push_back(base+2);
        proceduralIndices_.push_back(base+1);
        proceduralIndices_.push_back(base+3);
    }
}

void EffectObject3D::GeneratePlaneVertices(const engine::Vector2& size, std::int32_t subdivisions) {
    // 平面を等間隔の格子に分け、変形可能な頂点とUVを生成する。
    proceduralVertices_.clear();
    proceduralIndices_.clear();
    float hw = size.x / 2.0f;
    float hd = size.y / 2.0f;
    std::int32_t xSegments = subdivisions;
    std::int32_t zSegments = subdivisions;

    for(std::int32_t z=0; z<=zSegments; ++z) {
        float v = (float)z / zSegments;
        float pz = hd - (size.y * v);

        for(std::int32_t x=0; x<=xSegments; ++x) {
            float u = (float)x / xSegments;
            float px = -hw + (size.x * u);
            engine::Model::VertexData vert;
            vert.position = {px, 0.0f, pz, 1.0f};
            vert.normal = {0,1,0};
            vert.texcoord = {u, v};
            proceduralVertices_.push_back(vert);
        }
    }

    // 各格子の四隅を上向きの二つの三角形へつなぎます。
    for(std::int32_t z=0; z<zSegments; ++z) {
        for(std::int32_t x=0; x<xSegments; ++x) {
            uint32_t curr = z * (xSegments + 1) + x;
            uint32_t next = curr + (xSegments + 1);
            proceduralIndices_.push_back(curr);
            proceduralIndices_.push_back(curr+1);
            proceduralIndices_.push_back(next);
            proceduralIndices_.push_back(next);
            proceduralIndices_.push_back(curr+1);
            proceduralIndices_.push_back(next+1);
        }
    }
}

void EffectObject3D::GenerateTorusVertices(float majorRad, float minorRad, std::int32_t segments, std::int32_t rings) {
    // 大円に沿って小円を並べ、継ぎ目のUVを複製して輪状Meshを作る。
    proceduralVertices_.clear();
    proceduralIndices_.clear();

    for (std::int32_t r = 0; r <= rings; ++r) {
        float v = (float)r / rings;
        float phi = v * 2.0f * std::numbers::pi_v<float>;
        float cosPhi = cosf(phi);
        float sinPhi = sinf(phi);

        for (std::int32_t s = 0; s <= segments; ++s) {
            float u = (float)s / segments;
            float theta = u * 2.0f * std::numbers::pi_v<float>;
            float cosTheta = cosf(theta);
            float sinTheta = sinf(theta);
            // 小円の水平成分を大円の半径へ足してから一周させます。小円の中心からの差が表面法線の向きになります。
            float x = (majorRad + minorRad * cosPhi) * cosTheta;
            float y = minorRad * sinPhi;
            float z = (majorRad + minorRad * cosPhi) * sinTheta;
            engine::Model::VertexData vert;
            vert.position = {x, y, z, 1.0f};
            vert.texcoord = {u, v};
            engine::Vector3 center = {majorRad * cosTheta, 0, majorRad * sinTheta};
            engine::Vector3 norm = {x - center.x, y - center.y, z - center.z};
            float vectorLength = sqrtf(norm.x*norm.x + norm.y*norm.y + norm.z*norm.z);

            // 小円の中心との差に長さがある場合だけ、単位法線として正規化します。
            if(vectorLength>0) {
                norm.x/=vectorLength;
                norm.y/=vectorLength;
                norm.z/=vectorLength;
            }
            vert.normal = norm;
            proceduralVertices_.push_back(vert);
        }
    }

    // 隣り合う小円の対応する周上の点を、二つずつの三角形でつなぎます。
    for (std::int32_t r = 0; r < rings; ++r) {
        for (std::int32_t s = 0; s < segments; ++s) {
            uint32_t curr = r * (segments + 1) + s;
            uint32_t next = curr + (segments + 1);
            proceduralIndices_.push_back(curr);
            proceduralIndices_.push_back(next);
            proceduralIndices_.push_back(curr+1);
            proceduralIndices_.push_back(curr+1);
            proceduralIndices_.push_back(next);
            proceduralIndices_.push_back(next+1);
        }
    }
}

// 円錐の先端と円周から側面を作り、底面は別の頂点で閉じます。
void EffectObject3D::GenerateConeVertices(float radius, float height, std::int32_t segments) {
    proceduralVertices_.clear();
    proceduralIndices_.clear();
    float halfH = height / 2.0f;
    uint32_t offset = 0;

    // 先端はモデル原点から高さの半分だけY軸の正側に置きます。
    engine::Model::VertexData tip;
    tip.position = {0, halfH, 0, 1.0f};
    tip.texcoord = {0.5f, 0.0f};
    tip.normal = {0,1,0};
    proceduralVertices_.push_back(tip);

    for (std::int32_t s = 0; s <= segments; ++s) {
        float u = (float)s / segments;
        float theta = u * 2.0f * std::numbers::pi_v<float>;
        float x = sinf(theta) * radius;
        float z = cosf(theta) * radius;
        engine::Model::VertexData v;
        v.position = {x, -halfH, z, 1.0f};
        v.texcoord = {u, 1.0f};
        // 円錐側面の傾きは半径と高さの比です。外向きの水平成分にこの勾配を足して法線を作ります。
        engine::Vector3 norm = {sinf(theta), radius/height, cosf(theta)};
        float vectorLength = sqrtf(norm.x*norm.x+norm.y*norm.y+norm.z*norm.z);

        // 側面法線がゼロでない場合に限り、長さで割って単位化します。
        if(vectorLength>0){
            norm.x/=vectorLength;
            norm.y/=vectorLength;
            norm.z/=vectorLength;
        }
        v.normal = norm;
        proceduralVertices_.push_back(v);
    }

    for (std::int32_t s = 0; s < segments; ++s) {
        proceduralIndices_.push_back(0);
        proceduralIndices_.push_back(s+2);
        proceduralIndices_.push_back(s+1);
    }

    // 底面の法線とUVを側面から独立させるため、底面専用の中心と円周を追加します。
    offset = (uint32_t)proceduralVertices_.size();
    engine::Model::VertexData bot;
    bot.position = {0, -halfH, 0, 1.0f};
    bot.texcoord = {0.5f, 0.5f};
    bot.normal = {0,-1,0};
    proceduralVertices_.push_back(bot);

    for (std::int32_t s = 0; s <= segments; ++s) {
        float theta = ((float)s / segments) * 2.0f * std::numbers::pi_v<float>;
        engine::Model::VertexData v;
        v.position = {sinf(theta) * radius, -halfH, cosf(theta) * radius, 1.0f};
        v.texcoord = {0.5f + sinf(theta)*0.5f, 0.5f - cosf(theta)*0.5f};
        v.normal = {0,-1,0};
        proceduralVertices_.push_back(v);
    }

    for (std::int32_t s = 0; s < segments; ++s) {
        proceduralIndices_.push_back(offset);
        proceduralIndices_.push_back(offset+1+s+1);
        proceduralIndices_.push_back(offset+1+s);
    }
}

// XZ平面の内周と外周を頂点列にし、隣り合う点からリングの面を張ります。
void EffectObject3D::GenerateRingVertices(float outerRad, float innerRad, std::int32_t segments) {
    proceduralVertices_.clear();
    proceduralIndices_.clear();

    for(std::int32_t i=0; i<=1; ++i) { // 0=inner, 1=outer
        // 内周をUVのV=0、外周をV=1にします。円周の境界は同じ位置にU=0と1の頂点を置きます。
        float r = (i==0) ? innerRad : outerRad;
        float v = (float)i;

        for(std::int32_t s=0; s<=segments; ++s) {
            float u = (float)s / segments;
            float theta = u * 2.0f * std::numbers::pi_v<float>;
            engine::Model::VertexData vert;
            vert.position = {sinf(theta)*r, 0, cosf(theta)*r, 1.0f};
            vert.texcoord = {u, v};
            vert.normal = {0,1,0};
            proceduralVertices_.push_back(vert);
        }
    }

    for(std::int32_t s=0; s<segments; ++s) {
        uint32_t curr = s;
        uint32_t next = s + (segments + 1);
        proceduralIndices_.push_back(curr);
        proceduralIndices_.push_back(curr+1);
        proceduralIndices_.push_back(next);
        proceduralIndices_.push_back(next);
        proceduralIndices_.push_back(curr+1);
        proceduralIndices_.push_back(next+1);
    }
}

void EffectObject3D::GenerateTriangleVertices(float size) {
    // 重心が原点に来る正三角形をXZ平面へ作り、法線を上向きに揃える。
    proceduralVertices_.clear();
    proceduralIndices_.clear();
    // 一辺の長さから外接円半径を求め、三頂点を重心が0になるよう配置します。
    float r = size / sqrtf(3.0f);
    engine::Model::VertexData v0, v1, v2;
    v0.position = {0, 0, r, 1.0f};
    v0.texcoord = {0.5f, 0.0f};
    v0.normal = {0,1,0};
    v1.position = {size/2.0f, 0, -r/2.0f, 1.0f};
    v1.texcoord = {1.0f, 1.0f};
    v1.normal = {0,1,0};
    v2.position = {-size/2.0f, 0, -r/2.0f, 1.0f};
    v2.texcoord = {0.0f, 1.0f};
    v2.normal = {0,1,0};
    proceduralVertices_.push_back(v0);
    proceduralVertices_.push_back(v1);
    proceduralVertices_.push_back(v2);
    proceduralIndices_.push_back(0);
    proceduralIndices_.push_back(1);
    proceduralIndices_.push_back(2);
}

// 高さと半径を基準に槍の断面を並べ、描画時に表裏どちらからも見える面を張ります。
void EffectObject3D::GenerateLanceVertices(float radius, float height, std::int32_t segments) {
    proceduralVertices_.clear();
    proceduralIndices_.clear();

    // 下端を刃先にし、刃の肩・鍔・細い柄・石突きを一つの連続した輪郭にします。
    constexpr float kProfile[][2] = {
        { -0.50f, 0.00f }, { -0.43f, 0.25f }, { -0.29f, 0.76f },
        { -0.15f, 1.00f }, { -0.07f, 0.57f }, { -0.02f, 0.27f },
        {  0.03f, 0.64f }, {  0.09f, 0.22f }, {  0.39f, 0.16f },
        {  0.45f, 0.35f }, {  0.50f, 0.00f }
    };

    constexpr std::int32_t kRingCount = static_cast<std::int32_t>(sizeof(kProfile) / sizeof(kProfile[0]));
    const std::int32_t sideCount = (std::max)(6, segments);

    for (std::int32_t ring = 0; ring < kRingCount; ++ring) {
        for (std::int32_t side = 0; side <= sideCount; ++side) {
            const float angle = static_cast<float>(side) * 2.0f * std::numbers::pi_v<float> /
                static_cast<float>(sideCount);
            // 円周の半径を交互に縮め、滑らかな円柱とは異なる面の凹凸を付けます。
            const float facet = (side % 2 == 0) ? 1.0f : 0.78f;
            const float radial = radius * kProfile[ring][1] * facet;
            const float cosine = std::cos(angle);
            const float sine = std::sin(angle);
            engine::Model::VertexData vertex{};
            vertex.position = { cosine * radial, kProfile[ring][0] * height,
                sine * radial, 1.0f };
            vertex.texcoord = { static_cast<float>(side) / static_cast<float>(sideCount),
                static_cast<float>(ring) / static_cast<float>(kRingCount - 1) };
            vertex.normal = { cosine, 0.0f, sine };
            proceduralVertices_.push_back(vertex);
        }
    }

    // 隣り合う輪郭断面をつなぎ、一つの面を表裏の頂点順で登録します。
    for (std::int32_t ring = 0; ring < kRingCount - 1; ++ring) {
        for (std::int32_t side = 0; side < sideCount; ++side) {
            const uint32_t lower = static_cast<uint32_t>(ring * (sideCount + 1) + side);
            const uint32_t upper = lower + static_cast<uint32_t>(sideCount + 1);
            proceduralIndices_.insert(proceduralIndices_.end(), {
                lower, upper, lower + 1, lower + 1, upper, upper + 1,
                lower + 1, upper, lower, upper + 1, upper, lower + 1
            });
        }
    }
}

// シーンが保持していた共有形状だけを解放します。使用中のModelは個体が保持します。
void EffectObject3D::ClearProceduralMeshCache() {
    std::lock_guard<std::mutex> lock(proceduralMeshCacheMutex);
    proceduralMeshCache.clear();
}

// 形状番号とUVから生成し、球・リングは同じ形状を再利用します。
void EffectObject3D::UpdateProceduralMesh() {
    const std::int32_t type = materialData_ ? materialData_->proceduralType : 0;
    // 球とリングに限り、同じ描画基盤・形状寸法・UV設定なら生成済みのモデルを共有します。
    const bool cacheable = type == 4 || type == 10;
    MeshCacheKey key{};
    if (cacheable) {
        // 浮動小数点のビットをキーにし、微小なEditor調整も別の形状として扱います。
        key.first = reinterpret_cast<uintptr_t>(ModelManager::GetInstance()->GetModelCommon());
        key.second = {static_cast<uint32_t>(type),
            std::bit_cast<uint32_t>(type == 4 ? meshSettings_.sphereRadius : meshSettings_.ringOuterRadius),
            type == 4 ? static_cast<uint32_t>(meshSettings_.sphereRings) : std::bit_cast<uint32_t>(meshSettings_.ringInnerRadius),
            static_cast<uint32_t>(meshSettings_.meshSegments),
            std::bit_cast<uint32_t>(meshSettings_.uvTiling.x), std::bit_cast<uint32_t>(meshSettings_.uvTiling.y), 0};
        std::lock_guard<std::mutex> lock(proceduralMeshCacheMutex);
        // 同じ寸法のキャッシュがあれば、形状生成を行わずモデルの所有を共有します。
        if (const auto it = proceduralMeshCache.find(key); it != proceduralMeshCache.end()) {
            dynamicModel_ = it->second;
            // 描画実体が使える場合に共有モデルを割り当てます。
            if (GetMeshRenderer()) GetMeshRenderer()->SetModel(dynamicModel_.get());
            return;
        }
    }
    // 共有済みModelを上書きせず、編集した個体だけを新しい形状へ切り替えます。
    dynamicModel_ = std::make_shared<engine::Model>();
    // 描画実体があれば、生成用に確保したモデルを描画先にも割り当てます。
    if (GetMeshRenderer()) GetMeshRenderer()->SetModel(dynamicModel_.get());

    // 材質の形状番号に対応する頂点生成器を選ぶ。1と2だけ同じ生成器の形を切り替える。
    // 形状1は端を絞る斜め切りを生成します。
    if (type == 1) {
        GenerateSlashVertices(meshSettings_.slashAngle, meshSettings_.innerRadius, meshSettings_.outerRadius, meshSettings_.thickness, meshSettings_.spiralPitch, meshSettings_.meshSegments, true);
    }
    // 形状2は断面の厚みを揃えた回転切りを生成します。
    else if (type == 2) {
        GenerateSlashVertices(meshSettings_.slashAngle, meshSettings_.innerRadius, meshSettings_.outerRadius, meshSettings_.thickness, meshSettings_.spiralPitch, meshSettings_.meshSegments, false);
    }
    // 形状3はローカルZ方向へ伸ばす突きを生成します。
    else if (type == 3) { // 突き
        GenerateThrustVertices(meshSettings_.thrustLength, meshSettings_.thrustRadius, meshSettings_.meshSegments);
    }
    // 形状4は経度と緯度で分割した球を生成します。
    else if (type == 4) { // 球
        GenerateSphereVertices(meshSettings_.sphereRadius, meshSettings_.meshSegments, meshSettings_.sphereRings);
    }
    // 形状5は上下を閉じた円柱を生成します。
    else if (type == 5) { // 円柱
        GenerateCylinderVertices(meshSettings_.cylinderRadius, meshSettings_.cylinderHeight, meshSettings_.meshSegments);
    }
    // 形状6は面ごとに法線を持つ箱を生成します。
    else if (type == 6) { // 箱
        GenerateBoxVertices(meshSettings_.boxSize);
    }
    // 形状7と放電用の13・14は、描画に使う平面の格子を共通化します。
    else if (type == 7 || type == 13 || type == 14) { // 平面と動的放電
        GeneratePlaneVertices(meshSettings_.planeSize, meshSettings_.meshSegments);
    }
    // 形状8は太さを持つトーラスを生成します。
    else if (type == 8) { // トーラス
        GenerateTorusVertices(meshSettings_.torusMajorRadius, meshSettings_.torusMinorRadius, meshSettings_.meshSegments, meshSettings_.sphereRings);
    }
    // 形状9はY軸に沿う円錐を生成します。
    else if (type == 9) { // 円錐
        GenerateConeVertices(meshSettings_.coneRadius, meshSettings_.coneHeight, meshSettings_.meshSegments);
    }
    // 形状10は内周と外周に囲まれた平面のリングを生成します。
    else if (type == 10) { // リング
        GenerateRingVertices(meshSettings_.ringOuterRadius, meshSettings_.ringInnerRadius, meshSettings_.meshSegments);
    }
    // 形状11はXZ平面の正三角形を生成します。
    else if (type == 11) { // 三角形
        GenerateTriangleVertices(meshSettings_.triangleSize);
    }
    // 形状12は円錐の半径と高さの設定を使って槍を生成します。
    else if (type == 12) { // 槍
        GenerateLanceVertices(meshSettings_.coneRadius, meshSettings_.coneHeight, meshSettings_.meshSegments);
    }
    // 形状番号に対応する生成器が無ければ、頂点・UVの転送へ進みません。
    else { return; }

    // 生成器が作ったUVへ共通のタイリングを掛け、動的Modelへまとめて反映する。
    for (auto& v : proceduralVertices_) {
        v.texcoord.x *= meshSettings_.uvTiling.x;
        v.texcoord.y *= meshSettings_.uvTiling.y;
    }

    dynamicModel_->CreateFromVertices(ModelManager::GetInstance()->GetModelCommon(), proceduralVertices_, proceduralIndices_);
    // 共有対象の球またはリングに限り、生成したモデルを次回のために登録します。
    if (cacheable) {
        std::lock_guard<std::mutex> lock(proceduralMeshCacheMutex);
        // Editorで多数の寸法を試しても無制限にGPU資源を保持しません。
        if (proceduralMeshCache.size() >= kMaxCachedProceduralMeshes) proceduralMeshCache.clear();
        proceduralMeshCache[key] = dynamicModel_;
    }
}

// 形状の各キーが存在する場合だけ保存値で上書きします。GPUのメッシュ再生成は UpdateProceduralMesh() が担当します。
void EffectObject3D::ReadProceduralMeshSettings(const nlohmann::json& j) {
    if (j.contains("SlashAngle"))
        meshSettings_.slashAngle = j["SlashAngle"];
    if (j.contains("InnerRadius"))
        meshSettings_.innerRadius = j["InnerRadius"];
    if (j.contains("OuterRadius"))
        meshSettings_.outerRadius = j["OuterRadius"];
    if (j.contains("Thickness"))
        meshSettings_.thickness = j["Thickness"];
    if (j.contains("SpiralPitch"))
        meshSettings_.spiralPitch = j["SpiralPitch"];
    if (j.contains("ThrustLength"))
        meshSettings_.thrustLength = j["ThrustLength"];
    if (j.contains("ThrustRadius"))
        meshSettings_.thrustRadius = j["ThrustRadius"];
    if (j.contains("SphereRadius"))
        meshSettings_.sphereRadius = j["SphereRadius"];
    if (j.contains("SphereRings"))
        meshSettings_.sphereRings = j["SphereRings"];
    if (j.contains("CylinderRadius"))
        meshSettings_.cylinderRadius = j["CylinderRadius"];
    if (j.contains("CylinderHeight"))
        meshSettings_.cylinderHeight = j["CylinderHeight"];
    if (j.contains("BoxSize")) {
        meshSettings_.boxSize.x = j["BoxSize"].at(0);
        meshSettings_.boxSize.y = j["BoxSize"].at(1);
        meshSettings_.boxSize.z = j["BoxSize"].at(2);
    }
    if (j.contains("PlaneSize")) {
        meshSettings_.planeSize.x = j["PlaneSize"].at(0);
        meshSettings_.planeSize.y = j["PlaneSize"].at(1);
    }
    if (j.contains("TorusMajorRadius"))
        meshSettings_.torusMajorRadius = j["TorusMajorRadius"];
    if (j.contains("TorusMinorRadius"))
        meshSettings_.torusMinorRadius = j["TorusMinorRadius"];
    if (j.contains("ConeRadius"))
        meshSettings_.coneRadius = j["ConeRadius"];
    if (j.contains("ConeHeight"))
        meshSettings_.coneHeight = j["ConeHeight"];
    if (j.contains("RingOuterRadius"))
        meshSettings_.ringOuterRadius = j["RingOuterRadius"];
    if (j.contains("RingInnerRadius"))
        meshSettings_.ringInnerRadius = j["RingInnerRadius"];
    if (j.contains("TriangleSize"))
        meshSettings_.triangleSize = j["TriangleSize"];
    if (j.contains("MeshSegments"))
        meshSettings_.meshSegments = j["MeshSegments"];
    if (j.contains("UvTiling")) {
        meshSettings_.uvTiling.x = j["UvTiling"].at(0);
        meshSettings_.uvTiling.y = j["UvTiling"].at(1);
    }
}

// エフェクト設定を読み込み、前回の特殊効果を初期化してから存在する項目を適用します。
// ファイルを開けない場合やJSON構文が不正な場合はfalseを返します。
bool EffectObject3D::LoadFromJson(const std::string& jsonFilePath) {
    std::ifstream file(jsonFilePath);

    // 設定ファイルが開けない場合は、既存の描画設定を変えずに失敗を返します。
    if (!file.is_open()) {
        DebugConsole::GetInstance()->AddLog(LogLevel::kError, "[EffectObject3d] LoadFromJson Failed to open file: " + jsonFilePath);
        return false;
    }

    nlohmann::json j;
    try {
        file >> j;
    } catch (const nlohmann::json::parse_error& e) {
        // JSONの構文が不正なときは、途中の設定を適用せず記録して終了します。
        DebugConsole::GetInstance()->AddLog(LogLevel::kError, "[EffectObject3d] LoadFromJson JSON Parse Error in " + jsonFilePath + ": " + e.what());
        return false;
    }

    file.close();

    // 前に読み込んだエフェクトの特殊設定が、欠けたJSON項目へ残らないよう初期化する。
    SetProceduralType(0);
    SetEnableNoiseTexture(false);
    SetEnableColorRamp(false);
    SetUseTextureColor(false);
    SetChantFlowStrength(0.0f);
    SetChantRibbonStrength(0.0f);
    SetRingEnergyStrength(0.0f);
    SetRingSpinSpeed(0.0f);
    SetEnableDistortion(false);
    SetEnableReveal(true);
    SetDistortionStrength(0.0f);
    SetEdgeFadeStrength(1.0f);

    float lifetime = j.contains("Lifetime") ? (float)j["Lifetime"] : 1.0f;

    // モデル・メイン画像・ノイズ・ランプのキーが保存されている場合だけ、それぞれの割り当てを確認します。
    if (j.contains("ModelName")) {
        std::string modelName = j["ModelName"].get<std::string>();

        // モデル名が空でなければ、表示モデルを差し替えます。
        if (!modelName.empty()) {
            SetModel(modelName);
        }
    }

    if (j.contains("TexturePath")) {
        std::string tp = j["TexturePath"];

        // パスが空でなく、描画実体も取得できる場合に、メイン画像を設定します。
        if (!tp.empty() && GetMeshRenderer()) {
            GetMeshRenderer()->SetTexture(tp);
        }
    }

    if (j.contains("NoiseTexturePath")) {
        std::string np = j["NoiseTexturePath"];

        // ノイズパスに内容があれば、画像を読み込んでノイズ参照を有効にします。
        if (!np.empty()) {
            SetNoiseTexture(engine::TextureManager::GetInstance()->Load(np));
            SetEnableNoiseTexture(true);
        }
    }

    if (j.contains("RampTexturePath")) {
        std::string rp = j["RampTexturePath"];

        // ランプパスに内容があれば、画像を読み込んでランプの利用を有効にします。
        if (!rp.empty()) {
            SetRampTexture(engine::TextureManager::GetInstance()->Load(rp));
            SetEnableColorRamp(true);
        }
    }

    // 開始・終了の拡縮と色は、それぞれ保存キーがある場合だけアニメーションへ復元します。
    engine::Vector3 scaleFactor = { 1.0f, 1.0f, 1.0f };

    if (j.contains("StartScale")) {
        SetStartScale({ j["StartScale"][0] * scaleFactor.x, j["StartScale"][1] * scaleFactor.y, j["StartScale"][2] * scaleFactor.z });
    }

    if (j.contains("EndScale")) {
        SetEndScale({ j["EndScale"][0] * scaleFactor.x, j["EndScale"][1] * scaleFactor.y, j["EndScale"][2] * scaleFactor.z });
    }

    if (j.contains("StartColor")) {
        SetStartColor({ j["StartColor"][0], j["StartColor"][1], j["StartColor"][2], j["StartColor"][3] });
    }

    if (j.contains("EndColor")) {
        SetEndColor({ j["EndColor"][0], j["EndColor"][1], j["EndColor"][2], j["EndColor"][3] });
    }

    // 保存されている項目だけで、UV移動速度、発光、材質ごとの流れと歪みの設定を上書きします。
    if (j.contains("ScrollSpeed")) {
        SetScrollSpeed({ j["ScrollSpeed"][0], j["ScrollSpeed"][1] });
    }

    if (j.contains("Intensity")) {
        SetIntensity(j["Intensity"]);
    }

    if (j.contains("UseTextureColor")) {
        SetUseTextureColor(j["UseTextureColor"].get<bool>());
    }

    if (j.contains("ChantFlowStrength")) {
        SetChantFlowStrength(j["ChantFlowStrength"].get<float>());
    }

    if (j.contains("ChantRibbonStrength")) {
        SetChantRibbonStrength(j["ChantRibbonStrength"].get<float>());
    }

    if (j.contains("RingEnergyStrength")) {
        SetRingEnergyStrength(j["RingEnergyStrength"].get<float>());
    }

    if (j.contains("RingSpinSpeed")) {
        SetRingSpinSpeed(j["RingSpinSpeed"].get<float>());
    }

    if (j.contains("DistortionStrength")) {
        SetDistortionStrength(j["DistortionStrength"]);
    }

    if (j.contains("DistortionSpeed")) {
        SetDistortionSpeed(j["DistortionSpeed"]);
    }

    if (j.contains("EdgeFadeStrength")) {
        SetEdgeFadeStrength(j["EdgeFadeStrength"]);
    }

    if (j.contains("EnableDistortion")) {
        SetEnableDistortion(j["EnableDistortion"].get<bool>());
    }

    // 合成と出現・補間の方式は、各キーがある場合に反映します。
    if (j.contains("BlendMode")) {
        SetBlendMode(static_cast<BlendMode>(j["BlendMode"].get<std::int32_t>()));
    }

    if (j.contains("EnableReveal")) {
        SetEnableReveal(j["EnableReveal"].get<bool>());
    }

    if (j.contains("RevealMode")) {
        SetRevealMode(j["RevealMode"].get<std::int32_t>());
    }

    if (j.contains("EasingType")) {
        SetEasingType(j["EasingType"]);
    }

    // アルファしきい値が保存されていれば、その値で透過を切り分けます。
    if (j.contains("AlphaReference")) {
        SetAlphaReference(j["AlphaReference"].get<float>());
    // しきい値が無い既存データでは、既定の0へ戻します。
    } else {
        SetAlphaReference(0.0f);
    }

    // 自動ループの指定がある場合は、再生終了の動作を保存値に合わせます。
    if (j.contains("AutoLoop")) {
        SetAutoLoop(j["AutoLoop"].get<bool>());
    }

    // 形状番号があれば材質の種別を合わせ、対応する生成形状では寸法からモデルを作ります。
    if (j.contains("ProceduralType")) {
        std::int32_t procType = j["ProceduralType"];
        SetProceduralType(procType);

        // 外部モデルを示す0より大きい形状番号であれば、保存された寸法を読みます。
        if (procType >= 1) {
            ReadProceduralMeshSettings(j);
            // 旧形式の螺旋は一周以上を前提とするため、この読み込み経路では小さい弧度を400度へ補正します。
            if (procType == 2 && meshSettings_.slashAngle < 360.0f) {
                meshSettings_.slashAngle = 400.0f;
            }

            UpdateProceduralMesh();
        }
    }

    // 衝突設定がある場合、指定された有効フラグ・形状・寸法・中心だけを復元します。
    if (j.contains("Collision")) {
        auto col = j["Collision"];
        if (col.contains("HasCollision"))
            meshSettings_.hasCollision = col["HasCollision"].get<bool>();
        if (col.contains("Shape"))
            meshSettings_.collisionShape = col["Shape"].get<std::int32_t>();
        // サイズが3成分以上の配列の場合に、その先頭3成分をXYZの寸法に使います。
        if (col.contains("Size") && col["Size"].is_array() && col["Size"].size() >= 3) {
            meshSettings_.collisionSize = { col["Size"][0].get<float>(), col["Size"][1].get<float>(), col["Size"][2].get<float>() };
        }

        // 中心オフセットが3成分以上の配列の場合に、その先頭3成分をXYZに使います。
        if (col.contains("Offset") && col["Offset"].is_array() && col["Offset"].size() >= 3) {
            meshSettings_.collisionOffset = { col["Offset"][0].get<float>(), col["Offset"][1].get<float>(), col["Offset"][2].get<float>() };
        }
    }

    // 位置と回転の両方を指定された場合に、追従用のオフセットと初期姿勢を更新します。
    if (j.contains("Position") && j.contains("Rotation")) {
        auto posVal = j["Position"];
        auto rotVal = j["Rotation"];
        engine::Vector3 offsetPos = engine::Vector3::kZero;
        engine::Vector3 offsetRot = engine::Vector3::kZero;

        // 位置が3成分以上の配列でなければ、追従位置の補正をゼロにします。
        if (posVal.is_array() && posVal.size() >= 3) {
            offsetPos = { posVal[0].get<float>(), posVal[1].get<float>(), posVal[2].get<float>() };
        }

        // 回転が3成分以上の配列でなければ、角度の補正をゼロにします。
        if (rotVal.is_array() && rotVal.size() >= 3) {
            offsetRot = { rotVal[0].get<float>(), rotVal[1].get<float>(), rotVal[2].get<float>() };
        }

        SetOffsets(offsetPos, offsetRot);
        
        // アタッチ時の初期座標としても利用するため translate / rotate に一旦セットする
        SetTranslate(offsetPos);
        SetRotation(offsetRot);
    }

    // 開始直後から描画できるよう、すべての設定を反映してから再生し、時刻を進めずに初期姿勢を計算する。
    Play(lifetime);
    
    // 一旦更新して行列を最新にする
    Update(0.0f);
    UpdateLocalMatrix();
    UpdateWorldMatrix();

    return true;
}

} // namespace engine
