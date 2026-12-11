#pragma once

#include <memory>
#include <string_view>

namespace engine { class Camera; class SpriteCommon; struct Vector3; }
namespace engine { class VideoSpritePlayer; }

// Spriteエディターで作成した案内の表示を所有する。課題の判定や遷移は呼び出し元が担当する。
// 主な入口は Show / ShowCompletion / Close。再生と描画は Update / Draw / DrawAtWorldPosition で進める。
class SpriteGuideLayout {
public:
    SpriteGuideLayout();
    ~SpriteGuideLayout();

    // Resources/json/sprite 配下の相対パスから案内を開く。失敗時は現在の案内を保持する。
    bool Show(engine::SpriteCommon* common, std::string_view layoutPath, bool gamepadMode);

    // 現在の映像を止め、JSONの completion_check レイヤーを表示する。
    void ShowCompletion();

    // リプレイの復元時は同じ案内の表示状態だけを戻し、映像を開き直さない。
    void SetCompletionShown(bool completed);

    // 案内と映像をまとめて閉じる。デコードスレッドは次の案内に再利用する。
    void Close();

    // メニュー等で隠す間は映像だけ閉じる。次の Update で同じ動画を先頭から開く。
    void SuspendVideo();

    // deltaTime は経過秒数。現在の入力機器に合わせ、表示中の映像を更新する。
    void Update(float deltaTime, bool gamepadMode);

    // Spriteを描画できるコマンドリストの記録中に呼ぶ。
    void Draw();

    // anchorはワールド座標、widthRatioは画面幅に対するキャンバス幅。下辺中央を投影点へ合わせる。
    void DrawAtWorldPosition(engine::Camera* camera, const engine::Vector3& anchor, float widthRatio);

    bool IsOpen() const { return layout_ != nullptr; }
    bool HasCompletionLayer() const;

private:
    struct Layout;

    static std::unique_ptr<Layout> Load(engine::SpriteCommon* common, std::string_view layoutPath);

    std::unique_ptr<Layout> layout_;
    std::unique_ptr<engine::VideoSpritePlayer> videoPlayer_;
    bool videoRequested_ = false; // 現在の案内の映像を開く要求がある。
};
