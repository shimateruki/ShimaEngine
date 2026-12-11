#include <cstdint>
#include "WinApp.h"
#include <Windows.h>
#ifdef USE_IMGUI
#include "imgui_impl_win32.h"
#endif
#include <DirectXCommon.h>
#include "json.hpp"
#include <fstream>
#include <utility>


#pragma comment(lib, "winmm.lib")
#ifdef USE_IMGUI
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
#endif

#ifndef USE_IMGUI
namespace {
// 配布版の単一ウィンドウで、シーンの要求と手動解除を別々に保持する。
struct GameplayCursorState {
    bool requested = false;
    bool manuallyReleased = false;
    bool altTapPending = false;
    bool captured = false;
    bool allowsMouseLook = false;
    bool discardNextMouseDelta = false;
    RECT clip{};
};
GameplayCursorState cursorState;

// 単押しが確定するのはAltを離した時。ほかのキーや画面切り替えに使われたAltは消費しない。
void UpdateAltTap(UINT msg, WPARAM key, LPARAM keyFlags) {
    constexpr LPARAM kExtendedKey = 1L << 24;
    constexpr LPARAM kPreviouslyDown = 1L << 30;
    const bool leftAlt = key == VK_MENU && (keyFlags & kExtendedKey) == 0;

    // 押下中に別のキーが押された場合は、Alt+TabやAlt+F4などの組み合わせとして扱う。
    if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
        if (!leftAlt) {
            cursorState.altTapPending = false;
        } else if ((keyFlags & kPreviouslyDown) == 0) {
            // メニュー操作中と、すでに別の修飾キーが押されている場合は切り替えを予約しない。
            cursorState.altTapPending = cursorState.requested &&
                GetKeyState(VK_CONTROL) >= 0 && GetKeyState(VK_SHIFT) >= 0 &&
                GetKeyState(VK_RMENU) >= 0 && GetKeyState(VK_LWIN) >= 0 && GetKeyState(VK_RWIN) >= 0;
        }
        return;
    }

    // Altだけで押して離したことを確認してから、カメラ操作とポインター操作を切り替える。
    if (leftAlt && std::exchange(cursorState.altTapPending, false)) {
        cursorState.manuallyReleased = !cursorState.manuallyReleased;
    }
}

// フォーカスとシーンの要求からOSのカーソル状態を更新する。捕捉矩形はスクリーン座標。
void ApplyGameplayCursor(HWND hwnd) {
    RECT clip{};
    const bool wantsCapture = cursorState.requested && !cursorState.manuallyReleased &&
        GetForegroundWindow() == hwnd && !IsIconic(hwnd);

    // ポインターを表示する場面では座標に触れず、捕捉時だけクライアント矩形を画面座標へ変換する。
    bool capture = false;
    if (wantsCapture && GetClientRect(hwnd, &clip) && !IsRectEmpty(&clip)) {
        POINT topLeft{clip.left, clip.top};
        POINT bottomRight{clip.right, clip.bottom};
        if (ClientToScreen(hwnd, &topLeft) && ClientToScreen(hwnd, &bottomRight)) {
            clip = {topLeft.x, topLeft.y, bottomRight.x, bottomRight.y};

            // フォーカス復帰や表示サイズ変更のときだけOSへ矩形を設定し、座標補正の移動量を捨てる。
            capture = cursorState.captured && EqualRect(&cursorState.clip, &clip);
            if (!capture) {
                capture = ClipCursor(&clip) != FALSE;
                cursorState.allowsMouseLook = false;
                cursorState.discardNextMouseDelta = capture;
            }
        }
    }

    // 捕捉の出入りでだけ表示を変更する。別のアプリに移ったときは、このゲームが取得した制限を外す。
    if (capture != cursorState.captured) {
        if (!capture) {
            ClipCursor(nullptr);
        }
        cursorState.allowsMouseLook = false;
        engine::WinApp::SetCursorVisibility(!capture);
    }
    cursorState.captured = capture;
    cursorState.clip = clip;
}

void ReleaseGameplayCursor() {
    // フォーカス喪失は同じメッセージ処理内で解除し、復帰まで単押しの予約を持ち越さない。
    cursorState.altTapPending = false;
    cursorState.allowsMouseLook = false;
    if (cursorState.captured) {
        ClipCursor(nullptr);
        engine::WinApp::SetCursorVisibility(true);
        cursorState.captured = false;
    }
}
}
#endif

namespace engine {

// Windowsメッセージを受け取り、ImGui入力、終了要求、リサイズ、カーソル解除を処理する。
LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
#ifdef USE_IMGUI
    // ImGuiが処理済みとしたメッセージは、アプリ側の処理にも渡さない。
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam)) {
        return true;
    }
#endif

    // ImGuiが消費しなかった通知だけを、アプリのウィンドウ操作として処理する。
    switch (msg) {
    // 閉じる操作を要求に変換し、未保存の確認をゲーム側に任せる。
    case WM_CLOSE:
        WinApp::RequestClose();
        return 0;

    // 非アクティブへ移るときは、別アプリへポインターを渡す。
    case WM_ACTIVATE:
        if (LOWORD(wparam) == WA_INACTIVE) {
#ifdef USE_IMGUI
            ClipCursor(nullptr);
#else
            ReleaseGameplayCursor();
#endif
        }
        break;

#ifndef USE_IMGUI
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
    case WM_KEYUP:
    case WM_SYSKEYUP:
        // Altの単押しを記録しつつ、Windowsにもキーを渡して通常のショートカットを維持する。
        UpdateAltTap(msg, wparam, lparam);
        break;

    case WM_SYSCOMMAND:
        // Altだけでシステムメニューを選ぶ通知は、ゲームの単押し操作に使う。
        if ((wparam & 0xFFF0) == SC_KEYMENU && lparam == 0) {
            return 0;
        }
        break;
#endif

    // ウィンドウの実サイズを更新し、必要なら描画側へ再作成を予約する。
    case WM_SIZE:
        // 最小化通知では、直前の有効な描画寸法を保つ。
        if (wparam != SIZE_MINIMIZED) {
            const int32_t width = LOWORD(lparam);
            const int32_t height = HIWORD(lparam);

            // 0以下の寸法は描画先に使えないため、現在値と描画先を変更しない。
            if (width <= 0 || height <= 0)
                return 0;
            WinApp::SetWindowSize(width, height);
            // DirectXのデバイスが作成済みなら、描画ループでのサイズ変更を予約する。
            if (engine::DirectXCommon::GetInstance()->GetDevice()) {
                engine::DirectXCommon::GetInstance()->RequestResize(width, height);
            }
        }

        return 0;

    case WM_DPICHANGED: {
        // モニター間の移動などでDPIが変わったら、ウィンドウの配置を新しいDPIへ合わせる。
        // 枠のない表示では、DPI変更後も最寄りのモニター全体を使う。
        if ((GetWindowLongPtr(hwnd, GWL_STYLE) & WS_OVERLAPPEDWINDOW) == 0) {
            MONITORINFO monitor{sizeof(MONITORINFO)};
            // 最寄りモニターの範囲を取得できた場合だけ、枠なし表示の矩形を更新する。
            if (GetMonitorInfo(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor))
                SetWindowPos(hwnd, nullptr, monitor.rcMonitor.left, monitor.rcMonitor.top,
                    monitor.rcMonitor.right - monitor.rcMonitor.left, monitor.rcMonitor.bottom - monitor.rcMonitor.top,
                    SWP_NOZORDER | SWP_NOACTIVATE);
        // 通常の枠付きウィンドウでは、Windowsが通知した推奨矩形を使う。
        } else {
            const RECT& rect = *reinterpret_cast<const RECT*>(lparam);
            SetWindowPos(hwnd, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;
    }

    // ウィンドウが破棄されたら、メッセージループの終了を要求する。
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }

    // ここで処理しないメッセージは、Windowsの既定処理へ渡す。
    return DefWindowProc(hwnd, msg, wparam, lparam);
}

void WinApp::Initialize(const wchar_t* title, std::int32_t width, std::int32_t height) {
    // Win32ウィンドウを作成し、実際のクライアントサイズをエンジン側へ反映する。
    // ウィンドウ生成前に設定し、座標の仮想化による描画・クリックのずれを防ぎます。
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    hInstance_ = GetModuleHandle(nullptr);
    // Windowsのタイマー分解能を1ミリ秒単位で要求する。
    timeBeginPeriod(1);

    // ウィンドウクラスにメッセージ処理関数と初期カーソルを登録する。
    WNDCLASS wc{};
    wc.lpfnWndProc = WindowProc;
    wc.lpszClassName = L"CG2WindowClass";
    wc.hInstance = hInstance_;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClass(&wc);

    // 希望するクライアント寸法に、システムDPIでのタイトルバーと枠の分を加える。
    RECT wrc = { 0, 0, width, height };
    AdjustWindowRectExForDpi(&wrc, WS_OVERLAPPEDWINDOW, FALSE, 0, GetDpiForSystem());


    // 指定サイズでウィンドウを生成し、Windows が確定した実寸を後で取得する。
    hwnd_ = CreateWindow(
        wc.lpszClassName,
        title,
        WS_OVERLAPPEDWINDOW | WS_MAXIMIZE,
        CW_USEDEFAULT, CW_USEDEFAULT,
        wrc.right - wrc.left,
        wrc.bottom - wrc.top,
        nullptr, nullptr,
        hInstance_,
        nullptr);


    RECT clientRect{};
    GetClientRect(hwnd_, &clientRect);
    sWindowWidth = clientRect.right - clientRect.left;
    sWindowHeight = clientRect.bottom - clientRect.top;

    // まず最大化して表示し、その後に保存済みの解像度・枠なし設定があれば適用する。
    ShowWindow(hwnd_, SW_SHOWMAXIMIZED);

    // 有効な保存済み表示設定を優先し、使えない場合はビルド構成ごとの初期表示を使う。
    [[maybe_unused]] bool appliedDisplay = false;
    try {
        std::ifstream file("Resources/json/user_config.json");
        nlohmann::json config;

        // 読み取ったJSONにdisplayがあれば、保存された解像度と枠なし設定を試す。
        if (file >> config; config.contains("display")) {
            const auto& d = config.at("display");
            appliedDisplay = SetDisplayMode(d.value("width", 1280), d.value("height", 720),
                d.value("borderless", false));
        }
    } catch (...) {}
#ifndef USE_IMGUI
    // 配布版は有効な保存値がなければ、最寄りモニター全体を使う枠なしフルスクリーンで開始する。
    if (!appliedDisplay) {
        SetDisplayMode(width, height, true);
    }
#endif
    // 表示設定の適用後にクライアント寸法を再取得し、実際の表示サイズを記録する。
    GetClientRect(hwnd_, &clientRect);
    sWindowWidth = clientRect.right;
    sWindowHeight = clientRect.bottom;
}

WinApp::DisplayState WinApp::CaptureDisplayState() const {
    // 表示切替前のウィンドウ様式と配置を対で保持し、元の表示へ戻せるようにする。
    DisplayState state;
    state.style = GetWindowLongPtr(hwnd_, GWL_STYLE);
    GetWindowPlacement(hwnd_, &state.placement);
    return state;
}

bool WinApp::SetDisplayMode(std::int32_t width, std::int32_t height, bool borderless) {
    // ウィンドウが未作成か、有効寸法960×540〜7680×4320の範囲外なら変更しない。
    if (!hwnd_ || width < 960 || height < 540 || width > 7680 || height > 4320)
        return false;
    MONITORINFO monitor{ sizeof(MONITORINFO) };
    // 最寄りモニターの矩形と作業領域を取得できなければ、表示モードを変更できない。
    if (!GetMonitorInfo(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &monitor))
        return false;
    RECT rect{0, 0, width, height};
    const LONG style = borderless ? WS_POPUP : WS_OVERLAPPEDWINDOW;
    // 枠なし表示ではモニター全体を覆う矩形とポップアップ様式を使う。
    if (borderless)
        rect = monitor.rcMonitor;
    // 枠付き表示では、指定されたクライアント寸法にウィンドウ枠を加える。
    else {
        // 解像度は描画領域の画素数で受け取るため、そのモニターのDPIでタイトルバーと枠の分を足す。
        AdjustWindowRectExForDpi(&rect, style, FALSE, 0, GetDpiForWindow(hwnd_));
        width = rect.right - rect.left;
        height = rect.bottom - rect.top;
        const auto& work = monitor.rcWork;
        // 枠を含む寸法が作業領域を超えた場合は、表示位置と様式を変えずに失敗を返す。
        if (width > work.right-work.left || height > work.bottom-work.top)
            return false;
        // 作業領域に収まる場合は、その中央にウィンドウを配置する。
        rect = {work.left + (work.right-work.left-width)/2, work.top + (work.bottom-work.top-height)/2,
                work.left + (work.right-work.left+width)/2, work.top + (work.bottom-work.top+height)/2};
    }

    // 最大化などの状態を解除してから様式と矩形を設定し、新しい枠をWindowsに再計算させる。
    ShowWindow(hwnd_, SW_RESTORE);
    SetWindowLongPtr(hwnd_, GWL_STYLE, style | WS_VISIBLE);
    // ウィンドウの位置と枠の更新要求が成功したかを返す。
    return SetWindowPos(hwnd_, nullptr, rect.left, rect.top, rect.right-rect.left, rect.bottom-rect.top,
        SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED) != FALSE;
}

void WinApp::RestoreDisplayState(const DisplayState& state) {
    // 保存した配置を戻した後、FRAMECHANGEDで非クライアント領域を更新する。
    SetWindowLongPtr(hwnd_, GWL_STYLE, state.style);
    SetWindowPlacement(hwnd_, &state.placement);
    SetWindowPos(hwnd_, nullptr, 0,0,0,0, SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);
}

// Windowsメッセージを処理し、終了要求が来ていればtrueを返す。
bool WinApp::Update() {
    MSG msg{};
#ifndef USE_IMGUI
    // シーン更新後に捕捉した場合も、その直後に取得する移動量を読み捨てる。
    const bool discardMouseDelta = std::exchange(cursorState.discardNextMouseDelta, false);
    cursorState.allowsMouseLook = cursorState.captured && !discardMouseDelta;
#endif

    // 保留中の入力通知をまとめて配送し、ImGuiの入力遅延を防ぐ。
    while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
        // WM_QUITを受け取った場合は配信せず、終了を示すtrueを返す。
        if (msg.message == WM_QUIT) {
            return true;
        }

        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

#ifndef USE_IMGUI
    ApplyGameplayCursor(hwnd_);
#endif
    return false;
}

void WinApp::RequestClose() {
    // 即終了せず、ゲーム側で未保存確認などを挟めるよう終了要求だけを立てる。
    sCloseRequested = true;
}

bool WinApp::ConsumeCloseRequest() {
    // 未処理の終了要求がなければ、そのままfalseを返す。
    if (!sCloseRequested) {
        return false;
    }

    sCloseRequested = false;
    return true;
}

void WinApp::CloseNow() {
    // 確認なしでWM_QUITを発行し、アプリケーション終了へ進める。
    sCloseRequested = false;
    PostQuitMessage(0);
}

void WinApp::SetCursorVisibility(bool isVisible) {
    // ShowCursorの内部カウンタを調整し、カーソル表示状態を確実に切り替える。
    // 可視化が要求されたら、ShowCursorのカウンターを0以上へ進める。
    if (isVisible) {
        while (ShowCursor(TRUE) < 0);
    }
    // 非表示が要求されたら、ShowCursorのカウンターを負にする。
    else {
        while (ShowCursor(FALSE) >= 0);
    }
}

} // namespace engine

// カーソルをウィンドウのクライアント領域内へ制限するか解除する。


#ifndef USE_IMGUI
namespace engine {

void WinApp::SetGameplayCursorRequested(bool requested) {
    // 場面が変わったときにAltを押し続けていても、メニュー上で離した入力は切り替えに使わない。
    if (!requested) {
        cursorState.altTapPending = false;
    }
    cursorState.requested = requested;
    ApplyGameplayCursor(hwnd_);
}

bool WinApp::AllowsMouseLook() {
    return cursorState.allowsMouseLook;
}

} // namespace engine
#endif
