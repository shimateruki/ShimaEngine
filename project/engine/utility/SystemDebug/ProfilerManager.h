#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <map>
#include <chrono>
#include <array>
#include <memory>
#include <mutex>

namespace engine { class Object3D; }

#ifdef USE_IMGUI
#include "imgui.h"
#endif

namespace engine {

// 担当：CPU・GPU・ロードの計測値と履歴を集計し、Editorへ表示する。
// 関連：ScopedCpuProfiler（CPU計測）、DirectXCommon（GPU計測）
class ProfilerManager {
public:
    /// <summary>共有の計測マネージャを取得する。</summary>
    static ProfilerManager* GetInstance();

    /// <summary>計測履歴と表示状態を初期化する。</summary>
    void Initialize();

    /// <summary>カテゴリ別のロード所要時間を記録する。</summary>
    /// <param name="category">集計先カテゴリ。</param>
    /// <param name="name">計測した処理の名前。</param>
    /// <param name="timeMs">所要時間（ミリ秒）。</param>
    void RecordLoadTime(const std::string& category, const std::string& name, float timeMs);

    /// <summary>GPU処理の所要時間を履歴へ記録する。</summary>
    void RecordGpuTime(const std::string& name, float timeMs);

    /// <summary>CPU処理の所要時間を履歴へ記録する。</summary>
    void RecordCpuTime(const std::string& name, float timeMs);

    /// <summary>指定したGPU計測の最新値をミリ秒で返す。</summary>
    float GetLatestGpuTime(const std::string& name) const;

    /// <summary>指定したCPU計測の最新値をミリ秒で返す。</summary>
    float GetLatestCpuTime(const std::string& name) const;

    /// <summary>ImGuiが有効な場合に計測画面を描画する。</summary>
    void DrawImGui();

    /// <summary>計測画面を開く。</summary>
    void Open() { isOpen_ = true; }

    /// <summary>計測画面を閉じる。</summary>
    void Close() { isOpen_ = false; }

    /// <summary>計測画面が開いているかを返す。</summary>
    bool IsOpen() const { return isOpen_; }

    /// <summary>オブジェクト別計測の表示対象を設定する。</summary>
    /// <remarks>リストは所有しないため、表示中は呼び出し側で保持する。</remarks>
    void SetObjectList(const std::vector<std::unique_ptr<engine::Object3D>>* objects) { currentObjects_ = objects; }

    /// <summary>GPU計測のサンプリング中かを返す。</summary>
    bool IsGpuSampling() const { return isGpuSampling_; }

    /// <summary>GPU計測を開始し、今回分の累積値と計測件数を初期化する。</summary>
    void StartGpuSampling() {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        isGpuSampling_ = true;
        // 採取回数と合計を初期化します。前回の平均結果は、新しい採取が終了して更新するまで表示に使います。
        remainingSamplingFrames_ = kMaxSamplingFrames;
        gpuSampleAccum_.clear();
        gpuSampleCount_.clear();
    }

private:
    ProfilerManager() = default;

    ~ProfilerManager() = default;

    ProfilerManager(const ProfilerManager&) = delete;

    ProfilerManager& operator=(const ProfilerManager&) = delete;

    /// <summary>単一の読み込み処理名と所要時間。</summary>
    // 関連：ProfilerManager（この型を使う機能の本体）
    struct LoadData {
        std::string name;
        float timeMs; // 計測した所要時間（ミリ秒）。
    };

    // 直近フレームの計測値をリングバッファに保持する。
    static const std::int32_t kHistorySize = 120;

    /// <summary>現在値、平滑化値、直近フレームの履歴を保持する。</summary>
    // 関連：ProfilerManager（この型を使う機能の本体）
    struct TimelineData {
        float current = 0.0f;        // 今フレームの生値
        float smoothed = 0.0f;       // スムージング後の値
        std::array<float, kHistorySize> history = {}; // 履歴リングバッファ
        std::int32_t historyIndex = 0;
    };

    std::map<std::string, std::vector<LoadData>> loadDataMap_; // カテゴリごとの読込時間一覧。
    std::map<std::string, TimelineData> gpuDataMap_; // GPU計測名ごとの表示履歴。
    std::map<std::string, TimelineData> cpuDataMap_; // CPU計測名ごとの表示履歴。
    std::map<std::string, float> latestGpuTimeMap_; // 計測名ごとの最新GPU時間（ミリ秒）。
    mutable std::recursive_mutex mutex_;
    const std::vector<std::unique_ptr<engine::Object3D>>* currentObjects_ = nullptr; // Object別計測に使う外部所有の一覧。
    bool isOpen_ = false;
    std::int32_t selectedIndex_ = 0;

    // 複数フレームのGPU計測値から平均を求める際の一時状態。
    bool isGpuSampling_ = false;
    std::int32_t remainingSamplingFrames_ = 0;
    const std::int32_t kMaxSamplingFrames = 60;
    std::map<std::string, float> gpuSampleAccum_; // 複数フレームのGPU時間の合計。
    std::map<std::string, std::int32_t> gpuSampleCount_; // 計測名ごとの採取件数。
    std::map<std::string, float> gpuSampleResult_; // 採取完了後の平均GPU時間（ミリ秒）。
};


// 担当：スコープ終了までのCPU時間を測り、指定ラベルへ記録する。
// 関連：ProfilerManager（集計・表示）
// 主な入口：ScopedCpuProfiler / ~ScopedCpuProfiler
class ScopedCpuProfiler {
public:
    // name の文字列は借用するため、この計測スコープの終了まで保持する。
    ScopedCpuProfiler(const char* name) : name_(name) {
        start_ = std::chrono::high_resolution_clock::now();
    }

    ~ScopedCpuProfiler() {
        auto end = std::chrono::high_resolution_clock::now();
        // 時計から得た時間差をミリ秒へ換算し、GPU計測と同じ単位で集計先へ渡します。
        float ms = std::chrono::duration<float, std::milli>(end - start_).count();
        ProfilerManager::GetInstance()->RecordCpuTime(name_, ms);
    }

private:
    const char* name_;
    std::chrono::high_resolution_clock::time_point start_;
};

} // namespace engine

// 例: PROFILE_SCOPE("Scene Update"); __LINE__ を展開して呼び出し位置ごとに変数を作る。
#define PROFILE_SCOPE_CONCAT_IMPL(a, b) a##b
#define PROFILE_SCOPE_CONCAT(a, b) PROFILE_SCOPE_CONCAT_IMPL(a, b)
#define PROFILE_SCOPE(name) ::engine::ScopedCpuProfiler PROFILE_SCOPE_CONCAT(_profiler_, __LINE__)(name)
