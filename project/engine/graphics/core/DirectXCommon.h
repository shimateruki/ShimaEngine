#pragma once
#include <cstdint>

#include "DirectXTex.h"
#include <chrono>
#include <d3d12.h>
#include <dxcapi.h>
#include <dxgi1_6.h>
#include <map>
#include <mutex>
#include <string>
#include <wrl.h>

namespace engine { class WinApp; }

namespace engine {

// 担当：DirectX 12のデバイス・描画先・コマンド実行・GPU同期を管理する。
// 関連：Framework（初期化と寿命）、WinApp（ウィンドウ）、SrvManager（記述子）
// 主な入口：Initialize / PreDraw / PostDraw / WaitForGpuIdle / Finalize
class DirectXCommon {
public:
    /// <summary>エンジン全体で共有するDirectX管理インスタンスを取得する。</summary>
    static DirectXCommon* GetInstance();

    /// <summary>ウィンドウ情報からDirectX 12の主要リソースを初期化する。</summary>
    /// <param name="winApp">SwapChainの対象となるウィンドウ。</param>
    void Initialize(WinApp* winApp);

    /// <summary>GPUの完了を待ち、DirectX関連リソースを終了する。</summary>
    void Finalize();

    /// <summary>バックバッファ描画前にコマンドリストと描画先を準備する。</summary>
    void PreDraw();

    /// <summary>描画コマンドを実行してPresentとフェンスを更新する。</summary>
    void PostDraw();

    // DirectXの主要オブジェクト取得。
    ID3D12Device* GetDevice() const { return device_.Get(); }

    WinApp* GetWinApp() const { return winApp_; }

    ID3D12GraphicsCommandList* GetCommandList() const { return commandList_.Get(); }

    DXGI_FORMAT GetRtvFormat() const { return rtvFormat_; }

    size_t GetBackBufferCount() const { return backBufferCount_; }

    uint32_t GetFrameCount() const { return frameCount_; }

    // 一部の描画経路でSRVハンドルを検証する上限。実際のヒープ容量はSrvManagerが持ちます。
    static const uint32_t kMaxSrvCount = 512;

    /// <summary>固定FPS用の基準時刻を初期化する。</summary>
    void InitializeFixedFps();

    /// <summary>固定FPSの待機を行い、次フレームの基準時刻を更新する。</summary>
    void UpdateFixedFps();

    /// <summary>HLSLファイルを指定プロファイルでコンパイルする。</summary>
    /// <param name="filePath">読み込むシェーダーファイル。</param>
    /// <param name="profileconst">シェーダーのターゲットプロファイル。</param>
    /// <param name="entryPoint">コンパイル対象のエントリーポイント。</param>
    /// <returns>コンパイル済みバイトコード。</returns>
    Microsoft::WRL::ComPtr<IDxcBlob> CompileShader(const std::wstring& filePath, const wchar_t* profileconst, const wchar_t* entryPoint = L"main");
    // ユーザー追加のシェーダーを安全に試し、失敗理由をEditorへ返す。
    Microsoft::WRL::ComPtr<IDxcBlob> TryCompileShader(const std::wstring& filePath, const wchar_t* profile,
                                                        const wchar_t* entryPoint, std::string& errorMessage);

    /// <summary>定数・頂点データ用のアップロードヒープを作成する。</summary>
    Microsoft::WRL::ComPtr<ID3D12Resource> CreateBufferResource(size_t sizeInBytes);

    /// <summary>
    /// テクスチャ用リソースを作成する。
    /// </summary>
    Microsoft::WRL::ComPtr<ID3D12Resource> CreateTextureResource(const DirectX::TexMetadata& metadata, D3D12_RESOURCE_STATES initialState = D3D12_RESOURCE_STATE_COPY_DEST);

    /// <summary>
    /// テクスチャデータをリソースへアップロードする。
    /// </summary>
    void UploadTextureData(const Microsoft::WRL::ComPtr<ID3D12Resource>& texture, const DirectX::ScratchImage& mipImages);

    /// <summary>画像を読み込み、失敗時は白画像を返す。DDSの選択と元画像への再試行はTextureManagerが担当する。</summary>
    /// <param name="loadedFromFile">指定時は実ファイルの読込成功を返す。白画像への代替時はfalse。</param>
    static DirectX::ScratchImage LoadTexture(
        const std::string& filePath, bool forceSRGB = true, bool* loadedFromFile = nullptr);

    /// <summary>
    /// UTF-8文字列をワイド文字列に変換する。
    /// </summary>
    static std::wstring ConvertString(const std::string& str);

    /// <summary>記録中のリストを閉じて送信し、キューの完了を待つ。既に閉じたリストは再送信しない。</summary>
    /// <param name="reset">完了後にコマンドリストを再利用可能にするか。</param>
    void FlushCommandQueue(bool reset = true);

    /// <summary>指定種類・個数のディスクリプタヒープを作る。</summary>
    /// <param name="shaderVisible">シェーダーから参照可能なヒープにするか。</param>
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> CreateDescriptorHeap(D3D12_DESCRIPTOR_HEAP_TYPE heapType, UINT numDescriptors, bool shaderVisible);

    /// <summary>
    /// 標準の深度ステンシル設定を取得する。
    /// </summary>
    D3D12_DEPTH_STENCIL_DESC GetDefaultDepthStencilDesc() const;

    /// <summary>
    /// 深度ステンシルビューのフォーマットを取得する。
    /// </summary>
    DXGI_FORMAT GetDsvFormat() const;

    /// <summary>GPUの完了を待ち、コマンドリストを再利用可能な状態へ戻す。</summary>
    void WaitForGpuAndReset();

    /// <summary>GPUに送信済みの作業が終わるまで待つ。</summary>
    void WaitForGpuIdle();

    ID3D12CommandAllocator* GetCommandAllocator() const { return commandAllocator_.Get(); }

    ID3D12CommandQueue* GetCommandQueue() const { return commandQueue_.Get(); }

    ID3D12Fence* GetFence() const { return fence_.Get(); }

    // このクラスが最後にキューへ発行した値を返します。GPUが到達済みかはGetCompletedValueで確認します。
    uint64_t GetFenceValue() const { return fenceValue_; }

    HANDLE GetFenceEvent() const { return fenceEvent_; }

    // GameView用レンダーテクスチャの生成、描画開始・終了、SRV取得。
    void CreateRenderTexture();

    // シーンをレンダーテクスチャへ描画する前に、RTV状態と描画先を準備する。
    void PreDrawRenderTexture();

    // 描画テクスチャへの出力を終え、後続処理で参照できる状態へ戻す。
    void PostDrawRenderTexture();

    uint32_t GetRenderTextureSrvHandle() const { return renderTextureSrvHandle_; }

    /// <summary>描画先をクリアするRGBA色を設定する。</summary>
    void SetRenderClearColor(float r, float g, float b, float a);

    /// <summary>SwapChainのバックバッファを描画先として準備する。</summary>
    void PreDrawBackBuffer();

    // シャドウマップ描画。
    void CreateShadowMap();

    uint32_t GetShadowMapSrvHandle() const { return shadowMapSrvHandle_; }

    std::int32_t GetShadowMapResolution() const { return shadowMapResolution_; }

    void SetShadowMapResolution(std::int32_t resolution);

    // シャドウマップへ深度を書き込むため、描画先とビューポートを影用に切り替える。
    void PreDrawShadow();

    // シャドウマップをSRV状態へ戻し、通常描画用の描画先とビューポートを復帰する。
    void PostDrawShadow();

    /// <summary>直近のGPU描画時間をミリ秒で返す。</summary>
    float GetGpuDrawTimeMs() const { return gpuDrawTimeMs_; }

    // GPU計測。
    void StartGpuProfile(const std::string& name = "Total");

    // GPU計測区間の終了タイムスタンプを書き込む。
    void EndGpuProfile(const std::string& name = "Total");

    // 登録済みGPU計測区間をクリアし、次フレームの計測に備える。
    void ResetGpuProfiles();

    // GPUタイムスタンプ結果を読み戻し、ProfilerManagerへミリ秒単位で記録する。
    void ReadAllGpuProfiles();

    /// <summary>深度テクスチャをシェーダーから参照するSRVを作る。</summary>
    void CreateDepthSrv();

    uint32_t GetDepthSrvHandle() const { return depthSrvHandle_; }

    // ローカルフォグや画面効果で使う描画先。
    void PreDrawLocalFog();

    // ローカルフォグ後に深度バッファを通常の深度書き込み状態へ戻す。
    void PostDrawLocalFog();

    uint32_t GetGrabSrvHandle() const { return grabSrvHandle_; }

    /// <summary>現在の画面カラーをGrabTextureへコピーする。</summary>
    void UpdateGrabTexture();

    // Camera Preview小窓の描画中かどうか。
    // Preview中は通常GameView用のGrabTexture更新を避ける。
    void SetCameraPreviewRendering(bool isRendering) { cameraPreviewRendering_ = isRendering; }

    bool IsCameraPreviewRendering() const { return cameraPreviewRendering_; }

    /// <summary>実ウィンドウに合わせてSwapChainとバックバッファRTVを作り直す。ゲーム用深度の寸法は維持する。</summary>
    void ResizeSwapChain(int32_t width, int32_t height);

    /// <summary>描画中の直接再生成を避けるため、リサイズを予約する。</summary>
    void RequestResize(int32_t width, int32_t height);

    /// <summary>予約済みのリサイズを安全なタイミングで適用する。</summary>
    void ProcessPendingResize();

private:
    DirectXCommon() = default;

    ~DirectXCommon() = default;

    DirectXCommon(const DirectXCommon&) = delete;

    const DirectXCommon& operator=(const DirectXCommon&) = delete;

    // DirectX初期化の内部手順。依存するリソースを順に作る。
    void InitializeDXGIDevice();

    // コマンドキュー、アロケータ、コマンドリストを作成する。
    void CreateCommand();

    // 記録中の描画命令を保持し、終了済みの場合だけ再利用を準備します。
    void EnsureCommandListReadyForDraw();

    // ウィンドウへ表示するためのスワップチェーンを作成する。
    void CreateSwapChain();

    // スワップチェーンの各バックバッファに対応するRTVを作成する。
    void CreateRtv();

    // 深度ステンシル用のヒープと深度バッファを作成し、DSVへ登録する。
    void CreateDsv();

    // CPUがGPUの処理完了を待てるよう、フェンスと通知イベントを対で作る。
    void CreateFence();

    /// <summary>
    /// 深度ステンシル用のテクスチャリソースを作成する。
    /// </summary>
    Microsoft::WRL::ComPtr<ID3D12Resource> CreateDepthStencilTextureResource(int32_t width, int32_t height);

private:
    WinApp* winApp_ = nullptr; // 描画先ウィンドウ。借用参照。

    // 固定FPS制御用の基準時刻。
    std::chrono::steady_clock::time_point reference_;

    // DirectXの主要リソース。
    Microsoft::WRL::ComPtr<IDXGIFactory7> dxgiFactory_ = nullptr;
    Microsoft::WRL::ComPtr<ID3D12Device> device_ = nullptr; // GPU資源を作成するD3D12デバイス。

    Microsoft::WRL::ComPtr<ID3D12CommandQueue> commandQueue_ = nullptr; // 描画コマンドをGPUへ送るキュー。
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator> commandAllocator_ = nullptr; // 描画コマンドの記憶領域。
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> commandList_ = nullptr; // 現在記録する描画コマンド列。

    Microsoft::WRL::ComPtr<IDXGISwapChain4> swapChain_ = nullptr; // 画面表示用のバッファ切替。
    Microsoft::WRL::ComPtr<ID3D12Resource> swapChainResources_[2] = {};
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtvDescriptorHeap_ = nullptr;

    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> dsvDescriptorHeap_ = nullptr;
    Microsoft::WRL::ComPtr<ID3D12Resource> depthStencilResource_ = nullptr;
    uint32_t depthSrvHandle_ = 0; // 深度をシェーダー参照するSRV番号。

    bool pendingResize_ = false; // 次の安全なタイミングでリサイズするか。
    int32_t pendingResizeWidth_ = 0; // 予約したクライアント幅（ピクセル）。
    int32_t pendingResizeHeight_ = 0; // 予約したクライアント高さ（ピクセル）。

    // GPU同期用。
    Microsoft::WRL::ComPtr<ID3D12Fence> fence_ = nullptr;
    uint64_t fenceValue_ = 0; // グラフィックスキューへ最後に発行したフェンス値。
    HANDLE fenceEvent_ = nullptr; // GPU処理の完了待機用イベント。

    // 描画領域。
    // 固定解像度のゲーム映像用。最終表示のビューポートは実ウィンドウ寸法から別に設定します。
    D3D12_VIEWPORT viewport_{};
    D3D12_RECT scissorRect_{};
    bool cameraPreviewRendering_ = false; // カメラプレビュー用の描画経路か。

    DXGI_FORMAT rtvFormat_ = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    UINT backBufferIndex_ = 0; // 現在描画するバックバッファの番号。
    const size_t backBufferCount_ = 2;

    // シェーダーコンパイル用。
    Microsoft::WRL::ComPtr<IDxcUtils> dxcUtils_ = nullptr;
    Microsoft::WRL::ComPtr<IDxcCompiler3> dxcCompiler_ = nullptr;
    Microsoft::WRL::ComPtr<IDxcIncludeHandler> includeHandler_ = nullptr;

    // GameView用レンダーテクスチャ。
    Microsoft::WRL::ComPtr<ID3D12Resource> renderTexture_;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtRtvHeap_;
    uint32_t renderTextureSrvHandle_ = 0; // シーン描画テクスチャのSRV番号。
    float clearColor_[4] = { 0.1f, 0.25f, 0.5f, 1.0f };
    mutable std::mutex clearColorMutex_;

    // シャドウマップ。
    Microsoft::WRL::ComPtr<ID3D12Resource> shadowMapResource_ = nullptr;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> shadowDsvHeap_ = nullptr;
    uint32_t shadowMapSrvHandle_ = 0; // 影マップのSRV番号。
    std::int32_t shadowMapResolution_ = 2048; // 影マップ一辺の解像度（ピクセル）。

    // GPU計測。
    static const uint32_t kMaxGpuQueries = 128;
    Microsoft::WRL::ComPtr<ID3D12QueryHeap> queryHeap_;
    // フレーム末尾にResolveしたタイムスタンプをCPUから読むためのReadbackバッファです。
    Microsoft::WRL::ComPtr<ID3D12Resource> queryResultBuffer_;
    uint64_t gpuFrequency_ = 0; // GPUタイムスタンプの毎秒カウント数。
    float gpuDrawTimeMs_ = 0.0f; // GPU描画時間（ミリ秒）。
    std::map<std::string, uint32_t> gpuProfileMap_; // 計測名からタイムスタンプ枠への対応。
    uint32_t nextQueryIndex_ = 0; // 次に使うタイムスタンプ枠。

    bool useVSync_ = true;
    Microsoft::WRL::ComPtr<ID3D12Resource> grabTexture_; // 背景参照用にコピーする画面色。
    uint32_t grabSrvHandle_ = 0; // 背景コピーのSRV番号。
    uint32_t frameCount_ = 0; // PreDrawを呼んだ回数。
    bool commandListOpen_ = false; // 作成・Resetで開始、Closeで終了する記録状態。
};

} // namespace engine
