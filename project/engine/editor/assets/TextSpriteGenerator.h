#pragma once
#include <cstdint>

#include "IEditable.h"
#include "engine/utility/math/Math.h"

#include <memory>
#include <string>
#include <vector>
#include <wrl.h>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>

namespace engine { class DebugEditor; }
namespace engine { class SceneManager; }
namespace engine { class Sprite; }
namespace engine { class SpriteCommon; }

namespace engine {

// 担当：文字列を透過PNGへ描画し、Spriteとして確認・配置する。
// 関連：Sprite / TextureManager（表示）、SceneManager（配置）、DebugEditor（Game View）
// 主な入口：Initialize / Update / DrawPreview / DrawImGui
class TextSpriteGenerator : public IEditable {
public:
    TextSpriteGenerator() = default;

    ~TextSpriteGenerator() override;

    /// シーンとエディタ参照を保持し、フォント一覧や生成状態を初期化する。
    void Initialize(engine::SceneManager* sceneManager, DebugEditor* editor);

    /// リアルタイムプレビューの遅延更新や通知タイマーを毎フレーム進める。
    void Update();

    /// Game View上に生成予定のテキストSpriteをプレビュー表示する。
    void DrawPreview();

    void SetGameViewRegion(const engine::Vector2& offset, const engine::Vector2& size);

    /// 文字列、フォント、縁取り、影、出力先などの編集UIを描画する。
    void DrawImGui() override;

    std::string GetName() override { return "Text PNG Generator"; }

private:
    // COMを既存のスレッド初期化と共存させ、必要なWICだけ遅延生成します。
    bool EnsureFactories();

    // 一覧を再取得しても選択中のフォントをパスとファミリー名で探し直します。
    void RefreshFonts();

    /// 現在の設定を外部PNG生成ツールへ渡し、実際の画像ファイルを書き出す。
    bool RenderToFile(const std::string& fullPath, std::int32_t& outWidth, std::int32_t& outHeight);

    /// 入力変更後すぐに重い生成を走らせず、短い待ち時間を挟んでプレビュー更新する。
    void TickPreviewAutoUpdate();

    // 編集中のPNGは4つの仮ファイル名を循環利用し、プレビュー用ファイルの増加を抑えます。
    void UpdatePreviewTexture();

    // 出力名を安全なファイル名に揃え、成功した正式Assetのパスだけ呼び出し側へ渡します。
    bool ExportToFile(std::string* outFullPath = nullptr, std::string* outRelativePath = nullptr);

    /// 書き出し済みPNGをSpriteとして現在シーンへ追加する。
    void AddPendingSpriteToScene();

    // 設定変更時は次の更新で描き直し、保留中の古い要求を取り消します。
    void MarkPreviewDirty();

    // 新しい文字列から候補名だけを作り、正式出力はまだ行いません。
    void UpdateOutputNameFromText();

private:
    engine::SceneManager* sceneManager_ = nullptr; // 現在シーンの取得元。借用参照。
    DebugEditor* editor_ = nullptr;

    // Direct2D/DirectWrite/WICの生成用リソース。
    Microsoft::WRL::ComPtr<IWICImagingFactory> wicFactory_;
    Microsoft::WRL::ComPtr<ID2D1Factory> d2dFactory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;
    Microsoft::WRL::ComPtr<IDWriteFontCollectionLoader> resourceFontLoader_;
    Microsoft::WRL::ComPtr<IDWriteFontCollection> resourceFontCollection_;
    std::wstring resourceFontCollectionKey_;
    bool ownsCom_ = false;

    std::vector<std::wstring> fontNamesWide_;
    std::vector<std::string> fontNamesUtf8_;
    std::vector<std::string> fontPaths_;
    std::int32_t selectedFontIndex_ = 0;

    // UI入力とPNG生成パラメータ。
    char textBuffer_[1024] = "Text";
    char outputNameBuffer_[128] = "text.png";
    char fontFilterBuffer_[128] = "";
    bool autoOutputName_ = true;

    float fontSize_ = 72.0f;
    bool bold_ = true;
    float padding_ = 20.0f;
    bool autoCanvas_ = true;
    std::int32_t canvasWidth_ = 512;
    std::int32_t canvasHeight_ = 160;
    float textColor_[4] = { 1.0f, 1.0f, 1.0f, 1.0f };

    bool outlineEnabled_ = true;
    float outlineWidth_ = 5.0f;
    float outlineColor_[4] = { 0.05f, 0.06f, 0.08f, 1.0f };

    bool shadowEnabled_ = false;
    float shadowOffset_[2] = { 4.0f, 4.0f };
    float shadowColor_[4] = { 0.0f, 0.0f, 0.0f, 0.45f };

    // GameView上のプレビュー状態。
    bool previewEnabled_ = true;
    bool previewBoundsEnabled_ = true;
    bool previewAutoUpdate_ = true;

    engine::Vector2 previewPosition_ = { 640.0f, 360.0f };
    float previewScale_ = 1.0f;

    bool previewDirty_ = false;
    bool previewRequestPending_ = false;
    float previewDelayTimer_ = 0.0f; // 文字入力後のプレビュー更新待ち秒数。
    std::int32_t previewSerial_ = 0;

    std::int32_t previewWidth_ = 1;
    std::int32_t previewHeight_ = 1;
    uint32_t previewTextureHandle_ = 0;

    engine::Vector2 gameViewOffset_ = engine::Vector2::kZero;
    engine::Vector2 gameViewSize_ = engine::Vector2::kZero;

    // 書き出し後にシーンへ追加するSprite情報。
    bool pendingAddSprite_ = false;
    std::string pendingSpriteFullPath_;
    std::string pendingSpriteRelativePath_;
    std::int32_t pendingSpriteWidth_ = 1;
    std::int32_t pendingSpriteHeight_ = 1;

    std::string exportNoticeMessage_;
    float exportNoticeTimer_ = 0.0f; // 書出し結果の通知を表示する残り秒数。
    bool exportNoticeSuccess_ = false;
};

} // namespace engine
