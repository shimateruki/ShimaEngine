#pragma once

#include <Windows.h>
#include <chrono>
#include <fstream>
#include <mutex>
#include <string>
#include <utility>

namespace engine {

// 16ms以上かかったロード処理だけを記録する。環境変数で出力先を指定した場合はファイルにも残す。
inline void LogSlowLoadingOperation(const std::string& operation, double elapsedMs) {
    // 16ms未満の処理は頻度が高いため、デバッガーとファイルの両方で記録を省く。
    if (elapsedMs < 16.0) {
        return;
    }
    const std::string line = "[LoadingProfile] " + operation + ": " +
                             std::to_string(elapsedMs) + " ms\n";
    OutputDebugStringA(line.c_str());

    char path[2048]{};
    const DWORD length = GetEnvironmentVariableA("CG2_LOADING_PROFILE_LOG", path, sizeof(path));
    // ファイル出力先が未指定またはバッファに収まらない場合は、デバッガー出力だけで終了する。
    if (length == 0 || length >= sizeof(path)) {
        return;
    }
    static std::mutex sLogMutex;
    // 先読み用のスレッドが同時に記録しても、同じ出力ファイルの行が交ざらないよう追記を直列にする。
    std::lock_guard<std::mutex> lock(sLogMutex);
    std::ofstream log(path, std::ios::app);
    log << line;
}

// 起動開始から初回表示までの時間を、既存のロード計測ログへ記録する。
inline std::chrono::steady_clock::time_point& StartupProfileStartTime() {
    static auto sStartTime = std::chrono::steady_clock::now();
    return sStartTime;
}

// 起動時間の計測基準を現在時刻へ戻す。
inline void BeginStartupProfile() {
    StartupProfileStartTime() = std::chrono::steady_clock::now();
}

// 起動基準からの経過ミリ秒を、指定の区切り名で記録する。
inline void LogStartupProfileCheckpoint(const std::string& checkpoint) {
    const double elapsedMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - StartupProfileStartTime()).count();
    LogSlowLoadingOperation("Startup / " + checkpoint + " (elapsed)", elapsedMs);
}

// 担当：スコープの処理時間を測り、起動・ロード計測ログへ記録する。
// 関連：LogSlowLoadingOperation（出力）、BeginStartupProfile（起動計測の基準）
// 主な入口：StartupProfileScope / ~StartupProfileScope
// 16ms未満は既存のログ出力方針に従い省略する。
class StartupProfileScope {
public:
    explicit StartupProfileScope(std::string operation)
        : operation_(std::move(operation)), start_(std::chrono::steady_clock::now()) {}

    ~StartupProfileScope() {
        const double elapsedMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start_).count();
        LogSlowLoadingOperation("Startup / " + operation_, elapsedMs);
    }

private:
    std::string operation_;
    std::chrono::steady_clock::time_point start_;
};

} // namespace engine
