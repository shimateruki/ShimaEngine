#include <cstdint>
#include "PrimitiveDrawer.h"
#include <numbers>
#include "RenderStats.h"
#include "DirectXCommon.h"
#include "CameraManager.h"
#include <cassert>

namespace engine {

PrimitiveDrawer::~PrimitiveDrawer() {
    Finalize();
}

// 線のパイプラインと、箱・球・円柱が共用する定数バッファを初期化します。
void PrimitiveDrawer::Initialize(engine::DirectXCommon* dxCommon) {
    dxCommon_ = dxCommon;
    assert(dxCommon_);
    ID3D12Device* device = dxCommon_->GetDevice();
    HRESULT hr;

    D3D12_ROOT_SIGNATURE_DESC rsDesc{};
    rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    // 頂点側の b0 に変換行列、ピクセル側の b1 に表示色を割り当てます。
    D3D12_ROOT_PARAMETER params[2] = {};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    params[0].Descriptor.ShaderRegister = 0;
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    params[1].Descriptor.ShaderRegister = 1;
    rsDesc.pParameters = params;
    rsDesc.NumParameters = _countof(params);
    Microsoft::WRL::ComPtr<ID3DBlob> sigBlob, errBlob;
    hr = D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);

    // ルートシグネチャのシリアル化に失敗したら、DirectXの出力をログに出し、assertで検出する。
    if (FAILED(hr)) {
        OutputDebugStringA((char*)errBlob->GetBufferPointer());
        assert(false);
    }
    hr = device->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), IID_PPV_ARGS(&primitiveRootSignature_));
    assert(SUCCEEDED(hr));

    // 一点に四成分の位置だけを持たせ、面のカリングをしないライン描画を組み立てる。
    D3D12_INPUT_ELEMENT_DESC inputElems[] = { { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, D3D12_APPEND_ALIGNED_ELEMENT, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 } };
    D3D12_INPUT_LAYOUT_DESC inputLayout = { inputElems, _countof(inputElems) };
    D3D12_RASTERIZER_DESC rasterDesc{};
    rasterDesc.CullMode = D3D12_CULL_MODE_NONE;
    rasterDesc.FillMode = D3D12_FILL_MODE_WIREFRAME;

    Microsoft::WRL::ComPtr<IDxcBlob> vsBlob = dxCommon_->CompileShader(L"Resources/shader/debug/DebugPrimitive.VS.hlsl", L"vs_6_0");
    Microsoft::WRL::ComPtr<IDxcBlob> psBlob = dxCommon_->CompileShader(L"Resources/shader/debug/DebugPrimitive.PS.hlsl", L"ps_6_0");
    assert(vsBlob && psBlob);
    D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
    psoDesc.pRootSignature = primitiveRootSignature_.Get();
    psoDesc.InputLayout = inputLayout;
    psoDesc.VS = { vsBlob->GetBufferPointer(), vsBlob->GetBufferSize() };
    psoDesc.PS = { psBlob->GetBufferPointer(), psBlob->GetBufferSize() };
    psoDesc.RasterizerState = rasterDesc;
    psoDesc.NumRenderTargets = 1;
    // シーンのHDR描画先に形式を合わせ、深度を使って手前の形状に隠れる枠線を遮蔽します。
    psoDesc.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
    psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
    psoDesc.SampleDesc.Count = 1;
    psoDesc.SampleMask = D3D12_DEFAULT_SAMPLE_MASK;
    D3D12_BLEND_DESC blendDesc{};
    blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    psoDesc.BlendState = blendDesc;
    D3D12_DEPTH_STENCIL_DESC depthDesc = dxCommon_->GetDefaultDepthStencilDesc();
    depthDesc.DepthEnable = TRUE;
    psoDesc.DepthStencilState = depthDesc;
    psoDesc.DSVFormat = dxCommon_->GetDsvFormat();

    hr = device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&primitivePipelineState_));
    assert(SUCCEEDED(hr));

    // 箱の枠は原点中心、一辺1の八頂点を基に、十二辺を線分で結ぶ。
    engine::Vector4 cubeVerts[] = { {-0.5f,-0.5f,-0.5f,1}, {0.5f,-0.5f,-0.5f,1}, {-0.5f,0.5f,-0.5f,1}, {0.5f,0.5f,-0.5f,1}, {-0.5f,-0.5f,0.5f,1}, {0.5f,-0.5f,0.5f,1}, {-0.5f,0.5f,0.5f,1}, {0.5f,0.5f,0.5f,1} };
    uint32_t cubeIdx[] = { 0,1, 1,3, 3,2, 2,0, 4,5, 5,7, 7,6, 6,4, 0,4, 1,5, 2,6, 3,7 };
    cubeVertexBuffer_ = dxCommon_->CreateBufferResource(sizeof(cubeVerts));
    cubeVertexBufferView_ = { cubeVertexBuffer_->GetGPUVirtualAddress(), sizeof(cubeVerts), sizeof(engine::Vector4) };
    void* vbData;
    hr = cubeVertexBuffer_->Map(0, nullptr, &vbData);
    assert(SUCCEEDED(hr));
    memcpy(vbData, cubeVerts, sizeof(cubeVerts));
    cubeVertexBuffer_->Unmap(0, nullptr);
    cubeIndexBuffer_ = dxCommon_->CreateBufferResource(sizeof(cubeIdx));
    cubeIndexBufferView_ = { cubeIndexBuffer_->GetGPUVirtualAddress(), sizeof(cubeIdx), DXGI_FORMAT_R32_UINT };
    void* ibData;
    hr = cubeIndexBuffer_->Map(0, nullptr, &ibData);
    assert(SUCCEEDED(hr));
    memcpy(ibData, cubeIdx, sizeof(cubeIdx));
    cubeIndexBuffer_->Unmap(0, nullptr);

    // 表示色を書き込む定数バッファを描画番号ごとに分け、描画の度にCPUから更新できるようマップする。
    primitiveColorBuffer_ = dxCommon_->CreateBufferResource(sizeof(AlignedVector4) * kMaxInstances);
    hr = primitiveColorBuffer_->Map(0, nullptr, (void**)&primitiveColorData_);
    assert(SUCCEEDED(hr));
    const std::int32_t kSegments = 36; // 36分割で円を作る。
    engine::Vector4 sphereVerts[kSegments * 3];
    uint32_t sphereIdx[kSegments * 6];

    for (std::int32_t i = 0; i < kSegments; ++i) {
        float theta = (2.0f * std::numbers::pi_v<float> * i) / kSegments;
        float cosT = std::cos(theta) * 0.5f; // 半径0.5の基準球
        float sinT = std::sin(theta) * 0.5f;

        // XY平面, YZ平面, ZX平面 の3つの円を作る
        sphereVerts[i] = { cosT, sinT, 0.0f, 1.0f };
        sphereVerts[kSegments + i] = { 0.0f, cosT, sinT, 1.0f };
        sphereVerts[kSegments * 2 + i] = { sinT, 0.0f, cosT, 1.0f };

        // 頂点は各円内の次の番号と結ぶ。末尾の次は先頭へ折り返す。
        sphereIdx[i * 2] = i;
        sphereIdx[i * 2 + 1] = (i + 1) % kSegments;

        sphereIdx[kSegments * 2 + i * 2] = kSegments + i;
        sphereIdx[kSegments * 2 + i * 2 + 1] = kSegments + ((i + 1) % kSegments);

        sphereIdx[kSegments * 4 + i * 2] = kSegments * 2 + i;
        sphereIdx[kSegments * 4 + i * 2 + 1] = kSegments * 2 + ((i + 1) % kSegments);
    }

    sphereVertexBuffer_ = dxCommon_->CreateBufferResource(sizeof(sphereVerts));
    sphereVertexBufferView_ = { sphereVertexBuffer_->GetGPUVirtualAddress(), sizeof(sphereVerts), sizeof(engine::Vector4) };
    void* svbData;
    hr = sphereVertexBuffer_->Map(0, nullptr, &svbData);
    assert(SUCCEEDED(hr));
    memcpy(svbData, sphereVerts, sizeof(sphereVerts));
    sphereVertexBuffer_->Unmap(0, nullptr);

    sphereIndexBuffer_ = dxCommon_->CreateBufferResource(sizeof(sphereIdx));
    sphereIndexBufferView_ = { sphereIndexBuffer_->GetGPUVirtualAddress(), sizeof(sphereIdx), DXGI_FORMAT_R32_UINT };
    void* sibData;
    hr = sphereIndexBuffer_->Map(0, nullptr, &sibData);
    assert(SUCCEEDED(hr));
    memcpy(sibData, sphereIdx, sizeof(sphereIdx));
    sphereIndexBuffer_->Unmap(0, nullptr);

    // 色と同じ番号で参照する行列バッファを作り、CPUからの書き込み先を保持する。
    primitiveWvpBuffer_ = dxCommon_->CreateBufferResource(sizeof(AlignedMatrix4x4) * kMaxInstances);
    hr = primitiveWvpBuffer_->Map(0, nullptr, (void**)&primitiveWvpData_);
    assert(SUCCEEDED(hr));

    // --- 円柱のバッファ作成 ---
    const std::int32_t kCylinderSegments = 16; // 16角柱で円柱を表現
    engine::Vector4 cylinderVerts[kCylinderSegments * 2];
    uint32_t cylinderIdx[kCylinderSegments * 6];

    for (std::int32_t i = 0; i < kCylinderSegments; ++i) {
        float theta = (2.0f * std::numbers::pi_v<float> * i) / kCylinderSegments;
        float cosT = std::cos(theta) * 0.5f; // 半径0.5
        float sinT = std::sin(theta) * 0.5f;

        // 上面の頂点 (Y = 0.5)
        cylinderVerts[i] = { cosT, 0.5f, sinT, 1.0f };

        // 底面の頂点 (Y = -0.5)
        cylinderVerts[kCylinderSegments + i] = { cosT, -0.5f, sinT, 1.0f };

        // 上面・底面の輪と、同じ角度の上下頂点を結ぶ線をそれぞれ登録する。
        // ① 上面の円の線分
        cylinderIdx[i * 2] = i;
        cylinderIdx[i * 2 + 1] = (i + 1) % kCylinderSegments;

        // ② 底面の円の線分
        cylinderIdx[kCylinderSegments * 2 + i * 2] = kCylinderSegments + i;
        cylinderIdx[kCylinderSegments * 2 + i * 2 + 1] = kCylinderSegments + ((i + 1) % kCylinderSegments);

        // ③ 上下を繋ぐ縦線
        cylinderIdx[kCylinderSegments * 4 + i * 2] = i;
        cylinderIdx[kCylinderSegments * 4 + i * 2 + 1] = kCylinderSegments + i;
    }

    // 頂点バッファ生成
    cylinderVertexBuffer_ = dxCommon_->CreateBufferResource(sizeof(cylinderVerts));
    cylinderVertexBufferView_ = { cylinderVertexBuffer_->GetGPUVirtualAddress(), sizeof(cylinderVerts), sizeof(engine::Vector4) };
    void* cvbData;
    hr = cylinderVertexBuffer_->Map(0, nullptr, &cvbData);
    assert(SUCCEEDED(hr));
    memcpy(cvbData, cylinderVerts, sizeof(cylinderVerts));
    cylinderVertexBuffer_->Unmap(0, nullptr);

    // インデックスバッファ生成
    cylinderIndexBuffer_ = dxCommon_->CreateBufferResource(sizeof(cylinderIdx));
    cylinderIndexBufferView_ = { cylinderIndexBuffer_->GetGPUVirtualAddress(), sizeof(cylinderIdx), DXGI_FORMAT_R32_UINT };
    void* cibData;
    hr = cylinderIndexBuffer_->Map(0, nullptr, &cibData);
    assert(SUCCEEDED(hr));
    memcpy(cibData, cylinderIdx, sizeof(cylinderIdx));
    cylinderIndexBuffer_->Unmap(0, nullptr);
}

void PrimitiveDrawer::Finalize() {
    // 行列バッファをマップ済みの場合だけ解放し、CPU側の書込参照を外す。
    if (primitiveWvpData_) {
        primitiveWvpBuffer_->Unmap(0, nullptr);
        primitiveWvpData_ = nullptr;
    }
    // 色バッファもマップ済みの場合にだけ、書き込み先を外す。
    if (primitiveColorData_) {
        primitiveColorBuffer_->Unmap(0, nullptr);
        primitiveColorData_ = nullptr;
    }
}

// ライン用PSOと入力形式を設定し、既定の形状として箱の頂点・インデックスを結び付けます。
void PrimitiveDrawer::PreDraw(ID3D12GraphicsCommandList* commandList) {
    commandList->SetPipelineState(primitivePipelineState_.Get());
    commandList->SetGraphicsRootSignature(primitiveRootSignature_.Get());
    commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
    commandList->IASetVertexBuffers(0, 1, &cubeVertexBufferView_);
    commandList->IASetIndexBuffer(&cubeIndexBufferView_);
}

} // namespace engine

namespace {
// 指定したスロットのWVPと色をGPUへ渡す。カメラが未設定なら描画できない。
bool BindWireDrawConstants(ID3D12GraphicsCommandList* commandList, const engine::Matrix4x4& worldMatrix,
    const engine::Vector4& color, std::int32_t instanceIndex, engine::AlignedMatrix4x4* wvpData, engine::AlignedVector4* colorData,
    ID3D12Resource* wvpBuffer, ID3D12Resource* colorBuffer) {
    engine::Math math;
    const engine::Camera* camera = engine::CameraManager::GetInstance()->GetMainCamera();
    // メインカメラが無ければ描画に必要なビュー投影を作れないため、失敗を返す。
    if (!camera)
        return false;

    // 行ベクトルのため、ローカル点はワールド、ビュー、投影の順に変換されます。
    wvpData[instanceIndex].matrix = math.Multiply(worldMatrix, math.Multiply(camera->GetViewMatrix(), camera->GetProjectionMatrix()));

    engine::Vector4 opaqueColor = color;
    opaqueColor.w = 1.0f;
    colorData[instanceIndex].vector = opaqueColor;

    // 描画番号を256バイト間隔の定数バッファ位置へ換算し、行列と色の対応する範囲を指定します。
    D3D12_GPU_VIRTUAL_ADDRESS wvpGpuAddress = wvpBuffer->GetGPUVirtualAddress() + (static_cast<UINT64>(instanceIndex) * sizeof(engine::AlignedMatrix4x4));
    D3D12_GPU_VIRTUAL_ADDRESS colorGpuAddress = colorBuffer->GetGPUVirtualAddress() + (static_cast<UINT64>(instanceIndex) * sizeof(engine::AlignedVector4));

    commandList->SetGraphicsRootConstantBufferView(0, wvpGpuAddress);
    commandList->SetGraphicsRootConstantBufferView(1, colorGpuAddress);
    return true;
}
}

namespace engine {

void PrimitiveDrawer::DrawWireCube(ID3D12GraphicsCommandList* commandList, const engine::Matrix4x4& worldMatrix, const engine::Vector4& color, std::int32_t instanceIndex) {
    // インスタンスごとの行列・色を定数バッファへ書き、枠線用の24インデックスを描く。
    if (!BindWireDrawConstants(commandList, worldMatrix, color, instanceIndex,
        primitiveWvpData_, primitiveColorData_, primitiveWvpBuffer_.Get(), primitiveColorBuffer_.Get())) {
        return;
    }

    commandList->DrawIndexedInstanced(24, 1, 0, 0, 0);
    engine::RenderStats::GetInstance()->RecordIndexedDraw(24);
}

void PrimitiveDrawer::DrawWireSphere(ID3D12GraphicsCommandList* commandList, const engine::Matrix4x4& worldMatrix, const engine::Vector4& color, std::int32_t instanceIndex) {
    // カメラを使って行列と色を用意できなければ、球の描画は行わない。
    if (!BindWireDrawConstants(commandList, worldMatrix, color, instanceIndex,
        primitiveWvpData_, primitiveColorData_, primitiveWvpBuffer_.Get(), primitiveColorBuffer_.Get())) {
        return;
    }

    // 球体専用のバッファをセットして描画
    commandList->IASetVertexBuffers(0, 1, &sphereVertexBufferView_);
    commandList->IASetIndexBuffer(&sphereIndexBufferView_);

    // 36分割 × 3円 × 2インデックス = 216インデックス。
    commandList->DrawIndexedInstanced(216, 1, 0, 0, 0);
    engine::RenderStats::GetInstance()->RecordIndexedDraw(216);

    // デフォルトの描画（キューブ）用バッファに復帰
    commandList->IASetVertexBuffers(0, 1, &cubeVertexBufferView_);
    commandList->IASetIndexBuffer(&cubeIndexBufferView_);
}


void PrimitiveDrawer::DrawWireCylinder(ID3D12GraphicsCommandList* commandList, const engine::Matrix4x4& worldMatrix, const engine::Vector4& color, std::int32_t instanceIndex) {
    // カメラを使って行列と色を用意できなければ、円柱の描画は行わない。
    if (!BindWireDrawConstants(commandList, worldMatrix, color, instanceIndex,
        primitiveWvpData_, primitiveColorData_, primitiveWvpBuffer_.Get(), primitiveColorBuffer_.Get())) {
        return;
    }

    // 円柱専用のバッファをセットして描画
    commandList->IASetVertexBuffers(0, 1, &cylinderVertexBufferView_);
    commandList->IASetIndexBuffer(&cylinderIndexBufferView_);

    // 16分割 × (上面+底面+縦線=3パーツ) × 2インデックス = 96インデックス
    commandList->DrawIndexedInstanced(96, 1, 0, 0, 0);
    engine::RenderStats::GetInstance()->RecordIndexedDraw(96);

    // 他の描画（DrawWireCube等）に影響が出ないようにキューブ用に戻しておく
    commandList->IASetVertexBuffers(0, 1, &cubeVertexBufferView_);
    commandList->IASetIndexBuffer(&cubeIndexBufferView_);
}

} // namespace engine
