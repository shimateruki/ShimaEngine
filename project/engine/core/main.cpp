#include "Game.h"
#include "Framework.h"
#include "engine/system/scene/LoadingProfiler.h"
#include <memory>

#ifndef USE_IMGUI
#include <filesystem>
#include <string>

namespace {
// 配布版が共通サービスとタイトルを初期化するためのファイルを、候補の起点から確認する。
bool HasStartupResources(const std::filesystem::path& root) {
    std::error_code error;
    return !root.empty() &&
        std::filesystem::is_regular_file(root / L"Resources/shader/object3d/Skinning.CS.hlsl", error) &&
        std::filesystem::is_regular_file(root / L"Resources/json/sprite/titleScene.json", error);
}

// EXEと一緒に配布した素材、呼び出し元が指定した起点、ビルド元の順に探す。
// 見つからないときは空のパスを返し、相対パスを使う初期化へ進ませない。
std::filesystem::path FindReleaseResourceRoot() {
    namespace fs = std::filesystem;
    std::wstring modulePath(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, modulePath.data(), static_cast<DWORD>(modulePath.size()));
    fs::path executableDirectory;

    // バッファに全体が収まった場合だけ、EXEと同じ場所を候補にできる。
    if (length > 0 && length < modulePath.size()) {
        modulePath.resize(length);
        executableDirectory = fs::path(modulePath).parent_path();
    }

    // 配布セットではEXEの隣を優先し、ショートカットの作業フォルダーに依存させない。
    if (HasStartupResources(executableDirectory)) {
        return executableDirectory;
    }

    // Visual Studioや既存ランチャーが有効な作業フォルダーを渡した起動も使えるようにする。
    std::error_code error;
    const fs::path workingDirectory = fs::current_path(error);
    if (!error && HasStartupResources(workingDirectory)) {
        return workingDirectory;
    }

    // ビルド出力は <リポジトリ>/generated/outputs/<構成> にある。該当する配置だけで project を探す。
    const fs::path outputs = executableDirectory.parent_path();
    const fs::path repository = outputs.parent_path().parent_path();
    if (!repository.empty() && fs::equivalent(outputs, repository / L"generated/outputs", error)) {
        const fs::path project = repository / L"project";
        if (HasStartupResources(project)) {
            return project;
        }
    }

    return {};
}
} // namespace
#endif

// Windowsアプリでのエントリーポイント
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {

    // 起動処理を計測できるように、サービスを作る前にプロファイルを開始する。
    engine::BeginStartupProfile();

#ifndef USE_IMGUI
    // シェーダー、シーン、設定が相対パスを開く前に、Releaseの作業フォルダーを確定する。
    const auto resourceRoot = FindReleaseResourceRoot();
    if (resourceRoot.empty()) {
        MessageBoxW(nullptr,
            L"起動に必要なファイルが Resources に見つかりません。\n"
            L"配布セットの場合は、EXE と Resources フォルダーを同じ場所に置いてください。",
            L"スライムの大冒険", MB_OK | MB_ICONERROR);
        return 1;
    }

    std::error_code directoryError;
    std::filesystem::current_path(resourceRoot, directoryError);
    // 起点を変更できない場合も、誤ったフォルダーから素材を読み始める前に知らせる。
    if (directoryError) {
        const std::wstring message = L"作業フォルダーを開けませんでした。\n" + resourceRoot.native();
        MessageBoxW(nullptr, message.c_str(), L"スライムの大冒険", MB_OK | MB_ICONERROR);
        return 1;
    }
#endif

    // Frameworkクラスのポインタで、Gameクラスのインスタンスを生成
    std::unique_ptr<engine::Framework> game = std::make_unique<Game>();

    // Gameの初期化を通して共通サービス、シーン、描画効果を準備する。
    game->Initialize();

    // ウィンドウの終了通知まで更新と描画を繰り返す。
    game->Run();

    // ループを抜けたらGameからシーンと共通サービスの終了処理を呼ぶ。
    game->Finalize();

    return 0;
}
