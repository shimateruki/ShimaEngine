#include "engine/utility/AtomicFile.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include <atomic>
#include <cstdint>
#include <limits>
#include <string>

namespace {
std::atomic_uint64_t sNextTemporaryId{0};
} // namespace

namespace engine {

bool atomicFile::Write(const std::filesystem::path& destination, std::string_view bytes,
                       const std::function<bool()>& canReplace) {
    // WriteFileの要求サイズはDWORD。範囲を超える書き込みを始める前に失敗として扱う。
    if (bytes.size() > (std::numeric_limits<DWORD>::max)()) {
        return false;
    }

    std::filesystem::path temporary;
    HANDLE file = INVALID_HANDLE_VALUE;
    // プロセスIDが再利用された場合にも、残っている他の一時ファイルを上書きしない。
    constexpr std::int32_t kMaxNameAttempts = 32;
    for (std::int32_t attempt = 0; attempt < kMaxNameAttempts; ++attempt) {
        temporary = destination;
        const auto id = sNextTemporaryId.fetch_add(1, std::memory_order_relaxed);
        temporary += L".tmp." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(id);
        file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        // 所有権を取得できたパスだけへ書き込み、終了時の削除も自分のファイルに限る。
        if (file != INVALID_HANDLE_VALUE) {
            break;
        }
        const DWORD error = GetLastError();
        // 名前の衝突に限り別名を試す。ディレクトリ不在や権限エラーの場合はすぐ戻る。
        if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS) {
            return false;
        }
    }

    // 一時ファイルの所有権を取得できなければ、出力先への置換はできない。
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }

    const DWORD size = static_cast<DWORD>(bytes.size());
    DWORD written = 0;
    const bool wroteAll = bytes.empty() ||
        (WriteFile(file, bytes.data(), size, &written, nullptr) && written == size);
    const bool flushed = wroteAll && FlushFileBuffers(file);
    const bool closed = CloseHandle(file);

    // 読み取り時の内容との照合など、保存者ごとの条件は置換の直前に評価する。
    if (flushed && closed) {
        bool allowed = true;
        // 追加条件が必要な画面だけ、置換前の確認を呼ぶ。
        if (canReplace) {
            try {
                allowed = canReplace();
            } catch (...) {
                allowed = false;
            }
        }
        // 書き込み・検証に成功したファイルだけを既存ファイルへ置き換える。
        if (allowed && MoveFileExW(temporary.c_str(), destination.c_str(),
                                  MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return true;
        }
    }

    DeleteFileW(temporary.c_str());
    return false;
}

} // namespace engine
