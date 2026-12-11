#pragma once
#include "DirectXCommon.h"
#include "engine/utility/math/Math.h"
#include <wrl.h>
#include <cstdint>
#include <vector>
#include <string>

namespace engine { class DirectXCommon; }

namespace engine {

// 担当：描画済み画面へブルーム・色調補正・輪郭などの画面効果を適用する。
// 関連：DirectXCommon（GPU基盤）、Game（合成経路）、PostEffectEditor（編集）
// 主な入口：Initialize / PreDrawScene / Update / Draw / ResizeRenderTextures
class PostEffect {
public:
    static constexpr std::int32_t kCameraPreviewTextureIndex = 6;
    static constexpr std::int32_t kCinematicCameraPreviewTextureIndex = 7;

    /// <summary>画面効果に使う全画面描画パイプラインの種類。</summary>
    enum PipelineIndex : std::int32_t {
        CopyPipeline = 0,
        CompositeHdrPipeline,
        ExtractPipeline,
        DownsamplePipeline,
        AddPipeline,
        CompositeBackBufferPipeline,
    };

    // ブルームで生成する縮小テクスチャ段数です。
    // 高品質は従来と同じ4段、低品質ほど全画面パスを減らします。
    enum class BloomQuality : int32_t {
        kLow = 0,
        kMedium,
        kHigh,
    };

    /// <summary>共有のポストエフェクト管理インスタンスを返す。</summary>
    static PostEffect* GetInstance() {
        static PostEffect sInstance;
        return &sInstance;
    }

    /// <summary>ポストエフェクトシェーダーへ渡す定数バッファの配置。</summary>
    /// <remarks>フィールド順とアラインメントをHLSL側に合わせる。</remarks>
    // 関連：PostEffect（この型を使う機能の本体）
    struct Params {
        // --- Bloom ---
        float threshold = 1.0f;             // 高輝度抽出しきい値
        float bloomIntensity = 0.0f;        // ブルーム合成強度
        float spread = 1.0f;                // サンプリングの広がり
        int32_t enableToneMapping = 0;      // 0:Off, 1:ACES, 2:Luminance-ACES

        // --- Lens ---
        float vignetteIntensity = 0.0f;     // 周辺減光の強さ
        float chromaticAberration = 0.0f;   // 色収差のズレ幅
        float filmGrainIntensity = 0.0f;    // フィルム粒子の強さ
        float vignettePower = 1.0f;         // 周辺減光の丸み
        float time = 0.0f;                  // 時間経過（ノイズアニメ用）


        // --- Radial Blur ---
        // 放射ブラーの中心を画像内の正規化UV座標で指定します。
        float radialCenterX = 0.5f;         // 放射ブラー中心X
        float radialCenterY = 0.5f;         // 放射ブラー中心Y
        float radialIntensity = 0.0f;       // 放射ブラー強度
        int32_t radialBlurSamples = 1;      // サンプリング数

        // --- Color Grading & Action ---
        float lutIntensity = 0.0f;          // LUT適用強度
        float colorExposure = 0.0f;         // 露出の段数。1増えるごとに明るさを2倍にします。
        float colorContrast = 1.0f;         // Color grading contrast
        float colorSaturation = 1.0f;       // Color grading saturation
        float colorTemperature = 0.0f;      // Warm/cool color shift
        float colorTint = 0.0f;             // Green/magenta color shift
        float damageFlash = 0.0f;           // 被弾時の画面赤化
        float cinemaBarHeight = 0.0f;       // 上下それぞれの黒帯が画面高に占める割合。
        float wobbleIntensity = 0.0f;       // 画面の波打ち歪み

        // --- Retro ---
        float scanlineIntensity = 0.0f;     // ブラウン管走査線
        float mosaicSize = 0.0f;            // モザイク一マスの大きさ（ピクセル）。1以下で無効。
        float dangerVignette = 0.0f;
        float blackout = 0.0f;
        float grayscaleIntensity = 0.0f;
        float sepiaIntensity = 0.0f;
        int32_t boxFilterSize = 0;          // 0:Off, 1:3x3, 2:5x5...
        // ガウスのシグマに加え、何画素離れた位置まで参照するかをフィルターサイズで選びます。
        int32_t gaussianFilterSize = 0;     // 0:Off, 1:3x3, 2:5x5...
        float gaussianSigma = 1.0f;         // ガウス関数のシグマ
        float luminanceOutlineIntensity = 0.0f; // 輝度ベースのアウトライン
        float depthOutlineIntensity = 0.0f;     // 深度ベースのアウトライン
        
        // --- Dissolve & Random ---
        float dissolveThreshold = 0.0f;     // ディゾルブのしきい値
        float dissolveEdgeWidth = 0.02f;    // エッジの幅
        float randomIntensity = 0.0f;       // GPUによる乱数生成の強度
        float linearWorkflowEnabled = 0.0f; // 1: Editor色をsRGBからリニアへ変換

        engine::Vector3 dissolveEdgeColor = { 1.0f, 0.4f, 0.3f }; // エッジの色
        float dissolvePadding = 0.0f;            // 144バイト境界に合わせる
        
        engine::Matrix4x4 projectionInverse;            // 深度復元用の逆行列

        // --- Slime Fade ---
        float slimeFadeIntensity = 0.0f;    // スライムフェードの進捗 (0.0 - 1.0)
        float slimeDensity = 1.0f;          // スライムの密度（ノイズのスケール）
        float slimePadding1 = 0.0f;
        float slimePadding2 = 0.0f;
        engine::Vector3 slimeColor = { 0.18f, 0.8f, 0.44f }; // スライムの色 (Emerald Green)
        float slimePadding3 = 0.0f;

        // --- Iris Out ---
        float irisFadeIntensity = 0.0f;     // アイリスフェードの進捗 (0.0: 開, 1.0: 閉)
        float irisCenterX = 0.5f;           // 中心X
        float irisCenterY = 0.5f;           // 中心Y
        float irisPadding = 0.0f;
    };

    /// <summary>画面効果の描画リソースとパイプラインを初期化する。</summary>
    void Initialize(engine::DirectXCommon* dxCommon);

    /// <summary>時間依存の画面効果パラメータを更新する。</summary>
    void Update(float deltaTime);

    /// <summary>入力SRVを指定のパイプラインで全画面描画する。</summary>
    void Draw(ID3D12GraphicsCommandList* commandList, uint32_t srvHandle, std::int32_t psoIndex = 0);

    /// <summary>シーンの描画先をポストエフェクト用テクスチャへ切り替える。</summary>
    void PreDrawScene(ID3D12GraphicsCommandList* commandList, std::int32_t targetTexIndex = 0, bool clear = true);

    /// <summary>深度も含めてシーン描画先を切り替える。</summary>
    void PreDrawSceneWithDepth(ID3D12GraphicsCommandList* commandList, std::int32_t targetTexIndex = kCameraPreviewTextureIndex, bool clear = true);

    /// <summary>Camera Preview内の特殊描画が自身の色と深度を参照できる状態へ切り替える。</summary>
    bool BeginCameraPreviewSpecialPass(ID3D12GraphicsCommandList* commandList, std::int32_t targetTexIndex);

    /// <summary>Camera Previewの特殊描画を終了する。</summary>
    void EndCameraPreviewSpecialPass(ID3D12GraphicsCommandList* commandList, std::int32_t targetTexIndex);

    // リソースバリア管理
    void TransitionToSrv(ID3D12GraphicsCommandList* commandList, std::int32_t texIndex);

    // 指定描画テクスチャをレンダーターゲット状態へ遷移させる。
    void TransitionToRtv(ID3D12GraphicsCommandList* commandList, std::int32_t texIndex);

    // アクセッサ
    uint32_t GetSrvHandle(std::int32_t texIndex = 0) const { return renderTextures_[texIndex].srvHandle; }

    ID3D12Resource* GetRenderTexture(std::int32_t texIndex = 0) const { return renderTextures_[texIndex].resource.Get(); }

    uint32_t GetDepthSrvHandle(std::int32_t texIndex) const { return renderTextures_[texIndex].depthSrvHandle; }

    uint32_t GetGrabSrvHandle(std::int32_t texIndex) const { return renderTextures_[texIndex].grabSrvHandle; }

    // 初期化後のマップ済み領域を借用します。初期化前は nullptr です。
    Params* GetParams() { return paramsData_; }

    bool IsBloomEnabled() const { return bloomEnabled_; }

    void SetBloomEnabled(bool enabled) { bloomEnabled_ = enabled; }

    BloomQuality GetBloomQuality() const { return bloomQuality_; }

    /// <summary>ブルームの縮小段数を決める品質を設定する。</summary>
    void SetBloomQuality(BloomQuality quality);

    /// <summary>現在のパラメータでブルーム描画が必要か返す。</summary>
    bool IsBloomActive() const;

    /// <summary>現在の品質に対応するブルームの縮小段数を返す。</summary>
    std::int32_t GetBloomLevelCount() const;

    /// <summary>現在の設定から見込まれる全画面描画パス数を返す。</summary>
    std::int32_t GetExpectedPostEffectPassCount() const;

    float GetCameraPreviewResolutionScale() const { return cameraPreviewResolutionScale_; }

    std::int32_t GetCameraPreviewWidth() const { return cameraPreviewWidth_; }

    std::int32_t GetCameraPreviewHeight() const { return cameraPreviewHeight_; }

    /// <summary>カメラプレビューの内部解像度倍率を設定する。</summary>
    void SetCameraPreviewResolutionScale(float scale);

    void SetLUTTexture(uint32_t srvHandle) { lutSrvHandle_ = srvHandle; }

    /// <summary>カラーグレーディング用LUTをパスから読み込む。</summary>
    bool SetLUTTexturePath(const std::string& path);

    const std::string& GetLUTTexturePath() const { return lutTexturePath_; }

    void SetNoiseTexture(uint32_t srvHandle) { noiseSrvHandle_ = srvHandle; }

    /// <summary>画面効果パラメータをニュートラルな状態へ戻す。</summary>
    void ResetToNeutral();

    /// <summary>描画先テクスチャを指定サイズに作り直す。</summary>
    void ResizeRenderTextures(std::int32_t width, std::int32_t height);

private:
    // 旧矩形描画用の宣言。現在の全画面描画はシェーダーが三角形を生成します。
    void CreateMesh();

    // 描画で使うルートパラメータとサンプラーを作る。
    void CreateRootSignature();

    // 画面効果を描画するパイプラインを作る。
    void CreatePipelineState();

    // 描画先テクスチャ、カメラプレビューと画面効果定数を準備・再生成する。
    void CreateRenderTexture(std::int32_t texIndex, std::int32_t width, std::int32_t height, DXGI_FORMAT format);

    // 現在のプレビュー解像度に合わせて描画先を再作成する。
    void ResizeCameraPreviewTextures();

    // 画面効果のパラメータを送る定数バッファを作る。
    void CreateConstBuffer();

private:
    // 各パスの色・深度・Grabリソースと現在のバリア状態をひとまとまりで管理する。
    // 関連：PostEffect（この型を使う機能の本体）
    struct RenderTexture {
        Microsoft::WRL::ComPtr<ID3D12Resource> resource;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtvHeap;
        Microsoft::WRL::ComPtr<ID3D12Resource> depthResource;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> dsvHeap;
        Microsoft::WRL::ComPtr<ID3D12Resource> grabResource;
        uint32_t srvHandle = 0;
        // 深度SRVと背景コピーのSRVはカメラプレビュー用だけ用意し、未作成の枠は0を返します。
        uint32_t depthSrvHandle = 0;
        uint32_t grabSrvHandle = 0;
        D3D12_RESOURCE_STATES currentState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        D3D12_RESOURCE_STATES depthState = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    };

    // マルチパス用の内部テクスチャチェーン
    std::vector<RenderTexture> renderTextures_;

    // 各パス（Copy, Composite, Blur, etc...）ごとのパイプラインステート
    std::vector<Microsoft::WRL::ComPtr<ID3D12PipelineState>> pipelineStates_;

    engine::DirectXCommon* dxCommon_ = nullptr;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature_;

    // 定数バッファ関連
    Microsoft::WRL::ComPtr<ID3D12Resource> constBuffer_;
    Params* paramsData_ = nullptr;

    // 描画用矩形メッシュ
    Microsoft::WRL::ComPtr<ID3D12Resource> vertexBuffer_;
    D3D12_VERTEX_BUFFER_VIEW vertexBufferView_{};

    /// <summary>全画面矩形一頂点分の位置とUV。</summary>
    // 関連：PostEffect（この型を使う機能の本体）
    struct VertexPosUv {
        engine::Vector3 pos;
        engine::Vector2 uv;
    };

    // カラーグレーディング用LUTのSRVハンドル
    uint32_t lutSrvHandle_ = 0;
    std::string lutTexturePath_ = "Resources/texture/lut/soft_adventure_lut.png";
    uint32_t noiseSrvHandle_ = 0;
    bool bloomEnabled_ = true;
    BloomQuality bloomQuality_ = BloomQuality::kHigh;
    std::int32_t renderWidth_ = 0;
    std::int32_t renderHeight_ = 0;
    std::int32_t cameraPreviewWidth_ = 0;
    std::int32_t cameraPreviewHeight_ = 0;
    float cameraPreviewResolutionScale_ = 0.5f;
};

} // namespace engine
