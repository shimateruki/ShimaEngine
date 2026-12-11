#define NOMINMAX
#include "ExecutablePackageWindow.h"
#include "ExecutablePackageWindow.Internal.h"
#include "RuntimeResourcePlan.h"

#include "IconsFontAwesome5.h"
#include "imgui.h"
#include "json.hpp"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace engine {

using executablePackageInternal::kConfigurations;
using executablePackageInternal::kTextureModeLabels;
using executablePackageInternal::TexturePackageMode;

namespace {
// 配布用 Resources のコピー量と除外理由別の集計。Bytes 系は圧縮前のバイト数。
struct ResourceCopyStats {
    uint64_t sourceFiles = 0;
    uint64_t sourceBytes = 0;
    uint64_t copiedFiles = 0;
    uint64_t copiedBytes = 0;
    uint64_t skippedFiles = 0;
    uint64_t skippedBytes = 0;
    uint64_t skippedDirectories = 0;
    uint64_t texturePairs = 0;
    uint64_t omittedTextureFiles = 0;
    uint64_t omittedTextureBytes = 0;
    uint64_t omittedUnusedFiles = 0;
    uint64_t omittedUnusedBytes = 0;
};

// プロジェクトコピーの結果集計。コピー・除外したファイル数と圧縮前バイト数を分ける。
struct ProjectCopyStats {
    uint64_t copiedFiles = 0;
    uint64_t copiedBytes = 0;
    uint64_t skippedFiles = 0;
    uint64_t skippedBytes = 0;
    uint64_t skippedDirectories = 0;
};

// コピー元の実パスと配布先に使う相対パス、容量見積り用のバイト数。
struct ResourceFile {
    fs::path source;
    fs::path relative;
    uint64_t bytes = 0;
};

// 途中失敗したときだけ一時ディレクトリを片付け、完成済みの出力は残します。
class ScopedDirectoryCleanup {
public:
    explicit ScopedDirectoryCleanup(fs::path path) : path_(std::move(path)) {}
    ~ScopedDirectoryCleanup() {
        std::error_code ec;
        fs::remove_all(path_, ec);
    }

private:
    fs::path path_;
};

std::wstring Utf8ToWide(const std::string& text) {
    // UTF-8 を優先し、旧来のANSI文字列だけ既定コードページで読み直す。
    // 空文字はコードページ変換を呼ばず、そのまま空として返します。
    if (text.empty()) {
        return {};
    }

    std::int32_t size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<std::int32_t>(text.size()), nullptr, 0);

    // UTF-8として必要文字数を得られなければ、既定のANSIコードページで試し直します。
    if (size <= 0) {
        size = MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<std::int32_t>(text.size()), nullptr, 0);

        // 既定コードページでも変換できなければ、空の結果を返します。
        if (size <= 0) {
            return {};
        }

        std::wstring wide(size, L'\0');
        MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<std::int32_t>(text.size()), wide.data(), size);
        return wide;
    }

    std::wstring wide(size, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<std::int32_t>(text.size()), wide.data(), size);
    return wide;
}

std::string WideToUtf8(const std::wstring& text) {
    // 配布ファイル名をWindowsのワイド文字列からUTF-8へ変換する。
    if (text.empty()) {
        return {};
    }

    std::int32_t size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<std::int32_t>(text.size()), nullptr, 0, nullptr, nullptr);

    // UTF-8に必要なバイト数を得られなければ、変換先を確保せずに終了します。
    if (size <= 0) {
        return {};
    }

    std::string utf8(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<std::int32_t>(text.size()), utf8.data(), size, nullptr, nullptr);
    return utf8;
}

std::string PathToUtf8(const fs::path& path) {
    return WideToUtf8(path.wstring());
}

fs::path PathFromUtf8(const std::string& text) {
    return fs::path(Utf8ToWide(text));
}

std::string TrimAscii(const std::string& text) {
    // 配布物名の前後に混入したASCII空白だけを除く。
    size_t begin = 0;

    while (begin < text.size() && static_cast<unsigned char>(text[begin]) <= 0x20) {
        ++begin;
    }

    size_t end = text.size();

    while (end > begin && static_cast<unsigned char>(text[end - 1]) <= 0x20) {
        --end;
    }

    return text.substr(begin, end - begin);
}

std::string ToUpperAscii(std::string text) {
    for (char& c : text) {
        // ASCIIの小文字だけを大文字にし、UTF-8の他のバイトは保持します。
        if (c >= 'a' && c <= 'z') {
            c = static_cast<char>(c - 'a' + 'A');
        }
    }

    return text;
}

bool IsReservedWindowsName(const std::string& name) {
    // 拡張子があってもWindowsの予約名はファイル名として使えないため先頭部分で判定する。
    std::string stem = name;
    const size_t dot = stem.find('.');

    // 拡張子がある場合は、最初のピリオドより前で予約名を照合します。
    if (dot != std::string::npos) {
        stem = stem.substr(0, dot);
    }

    stem = ToUpperAscii(stem);

    static constexpr std::array<const char*, 22> kReserved = {
        "CON", "PRN", "AUX", "NUL",
        "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"
    };

    return std::find(kReserved.begin(), kReserved.end(), stem) != kReserved.end();
}

std::string SanitizePackageName(const std::string& input) {
    // Windows で使えない名前と拡張子を除き、UI のプレビューにも同じ規則を適用します。
    std::string name = TrimAscii(input);
    const std::string exeSuffix = ".exe";

    // 拡張子より長い名前なら、末尾が大文字小文字を問わず .exe か確認します。
    if (name.size() > exeSuffix.size()) {
        std::string tail = name.substr(name.size() - exeSuffix.size());

        // 末尾が .exe なら取り除き、呼び出し側が付ける拡張子との重複を防ぎます。
        if (ToUpperAscii(tail) == ".EXE") {
            name.resize(name.size() - exeSuffix.size());
        }
    }

    for (char& c : name) {
        const unsigned char byte = static_cast<unsigned char>(c);
        // 制御文字、Windowsで使えない記号、起動バッチで展開される % は下線に置き換えます。
        if (byte < 0x20 || c == '<' || c == '>' || c == ':' || c == '"' ||
            c == '/' || c == '\\' || c == '|' || c == '?' || c == '*' || c == '%') {
            c = '_';
        }
    }

    // Windowsのファイル名の末尾で扱えない空白とピリオドは取り除きます。
    while (!name.empty() && (name.back() == ' ' || name.back() == '.')) {
        name.pop_back();
    }

    // 正規化の結果が空欄または特殊な相対名なら、既定の名前を使います。
    if (name.empty() || name == "." || name == "..") {
        name = "GE3_Playable";
    }

    // 予約名に一致した場合は、先頭に下線を付けて有効な名前にします。
    if (IsReservedWindowsName(name)) {
        name = "_" + name;
    }

    return name;
}

fs::path GetExecutableDirectory() {
    // 実行中のEXEを基準に付属ファイルの配置先を決める。
    std::wstring buffer(MAX_PATH, L'\0');
    DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));

    // Win32 APIの戻り値がバッファ長と同じ場合は、パスが収まるまで領域を広げます。
    while (length == buffer.size()) {
        buffer.resize(buffer.size() * 2);
        length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    }

    // 実行ファイルのパスを取得できなければ、現在の作業フォルダーを使います。
    if (length == 0) {
        return fs::current_path();
    }

    buffer.resize(length);
    return fs::path(buffer).parent_path();
}

bool LooksLikeProjectRoot(const fs::path& path) {
    std::error_code ec;
    return fs::exists(path / "ShimaEngine.sln", ec) && fs::exists(path / "Resources", ec);
}

fs::path FindProjectRoot() {
    // 作業ディレクトリと実行ファイル位置の両方からソリューションを探します。
    std::vector<fs::path> seeds;
    std::error_code ec;
    seeds.push_back(fs::current_path(ec));
    seeds.push_back(GetExecutableDirectory());

    for (const fs::path& seed : seeds) {
        // 作業場所を取得できなかった候補は探索しません。
        if (seed.empty()) {
            continue;
        }

        fs::path cursor = seed;

        for (std::int32_t i = 0; i < 8 && !cursor.empty(); ++i) {
            // 現在の候補にソリューションとResourcesがそろっていれば、その絶対位置を採用します。
            if (LooksLikeProjectRoot(cursor)) {
                return fs::weakly_canonical(cursor, ec);
            }

            const fs::path projectChild = cursor / "project";

            // 候補自体が一致しなければ、その直下の project も確認します。
            if (LooksLikeProjectRoot(projectChild)) {
                return fs::weakly_canonical(projectChild, ec);
            }

            // 親が無いか同じパスへ戻る位置まで来たら、それ以上は遡りません。
            if (!cursor.has_parent_path() || cursor == cursor.parent_path()) {
                break;
            }

            cursor = cursor.parent_path();
        }
    }

    return {};
}

bool IsInsideDirectory(const fs::path& root, const fs::path& target) {
    // 正規化後の相対パスで親への脱出を検出し、出力先の誤削除を防ぐ。
    std::error_code ec;
    fs::path canonicalRoot = fs::weakly_canonical(root, ec);

    // 基準ディレクトリを正規化できない場合、範囲内と判定しません。
    if (ec) {
        return false;
    }

    fs::path canonicalTarget = fs::weakly_canonical(target, ec);

    // 出力候補の正規化に失敗した場合も、範囲内とは扱いません。
    if (ec) {
        return false;
    }

    fs::path relative = fs::relative(canonicalTarget, canonicalRoot, ec);

    // 相対パスを取れないか空の場合は、正規化済みのパスそのものが等しいかを確認します。
    if (ec || relative.empty()) {
        return canonicalTarget == canonicalRoot;
    }

    for (const fs::path& part : relative) {
        // 相対パスに親へ遡る要素があれば、基準の外側と判定します。
        if (part == "..") {
            return false;
        }
    }

    return true;
}

bool ShouldSkipResourceDirectory(const fs::path& name) {
    std::wstring wide = name.wstring();
    std::transform(wide.begin(), wide.end(), wide.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    return wide == L".cache" || wide == L".backup" || wide == L".trash" || wide == L"tools";
}

std::wstring ToLowerWide(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    return text;
}

bool IsEditorGeneratedDirectory(const fs::path& relative) {
    const std::wstring normalized = ToLowerWide(relative.generic_wstring());
    return normalized == L"generated/editor" || normalized.rfind(L"generated/editor/", 0) == 0;
}

bool HasPathPrefix(const std::wstring& normalized, const std::wstring& prefix) {
    return normalized == prefix || normalized.rfind(prefix + L"/", 0) == 0;
}

bool IsProjectDirectoryExcluded(const fs::path& relative) {
    // 提出元の project から生成物と開発端末固有のフォルダを除外します。
    const std::wstring normalized = ToLowerWide(relative.generic_wstring());
    static constexpr std::array<const wchar_t*, 11> kExcludedRoots = {
        L".vs",
        L".git",
        L".agents",
        L".codex",
        L"output",
        L"tmp",
        L"debug",
        L"development",
        L"release",
        L"executablesets",
        L"submissionpackages"
    };

    for (const wchar_t* root : kExcludedRoots) {
        // 提出から除くルートとその配下に一致した場合は走査対象にしません。
        if (HasPathPrefix(normalized, root)) {
            return true;
        }
    }

    // 素材の作業キャッシュや生成済みエディター資産も、ソース同梱から外します。
    if (HasPathPrefix(normalized, L"resources/.cache") ||
        HasPathPrefix(normalized, L"resources/.backup") ||
        HasPathPrefix(normalized, L"resources/.trash") ||
        HasPathPrefix(normalized, L"resources/generated/editor") ||
        HasPathPrefix(normalized, L"externals/.cache")) {
        return true;
    }

    for (const fs::path& part : relative) {
        // 階層のどの位置でも、Pythonのキャッシュを含むディレクトリは除外します。
        if (ToLowerWide(part.wstring()) == L"__pycache__") {
            return true;
        }
    }

    return false;
}

bool IsProjectFileExcluded(const fs::path& relative, uint64_t fileBytes, ProjectCopyStats& stats) {
    // 配布に不要な端末固有ファイルと一時生成物を除外し、除外量も集計する。
    const std::wstring fileName = ToLowerWide(relative.filename().wstring());
    const std::wstring extension = ToLowerWide(relative.extension().wstring());
    const bool rootLocalState = relative.parent_path().empty() &&
        (fileName == L"imgui.ini" ||
         fileName == L"nodeeditor.json" ||
         fileName == L"shader_compile.log" ||
         fileName == L"system.drawing.drawing2d.graphicspath" ||
         fileName == L"スプリント振り返り_2026-07-10.md");
    const bool generatedFile =
        fileName == L"thumbs.db" ||
        fileName == L".ds_store" ||
        extension == L".user" ||
        extension == L".suo" ||
        extension == L".opendb" ||
        extension == L".ipch" ||
        extension == L".pyc" ||
        extension == L".pyo" ||
        extension == L".log" ||
        extension == L".tmp";
    // 端末固有設定にも一時生成物にも該当しない場合は、コピー候補に残します。
    if (!rootLocalState && !generatedFile) {
        return false;
    }

    ++stats.skippedFiles;
    stats.skippedBytes += fileBytes;
    return true;
}

bool IsReparsePoint(const fs::path& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

// ビルドに使わない制作環境と生成結果は、軽量提出用のprojectコピーから外す。
bool IsCompactProjectDirectoryExcluded(const std::wstring& relative) {
    static constexpr std::array<const wchar_t*, 7> kRoots{
        L"backups", L"docs", L"engine-study", L"saved", L"generated",
        L"externals/generated", L"resources/tools/blender 4.4"
    };
    return std::any_of(kRoots.begin(), kRoots.end(), [&](const wchar_t* root) {
        return HasPathPrefix(relative, root);
    });
}

// シンボリックリンクや除外対象を踏まず、提出用の project をコピーします。
bool CopyProjectFiltered(
    const fs::path& source,
    const fs::path& destination,
    const std::unordered_set<std::wstring>* compactExclusions,
    ProjectCopyStats& stats,
    std::string& errorMessage) {
    std::error_code ec;

    // コピー元が見つからないかフォルダーでなければ提出用のツリーを作りません。
    if (!fs::exists(source, ec) || !fs::is_directory(source, ec)) {
        errorMessage = "プロジェクトフォルダが見つかりません: " + PathToUtf8(source);
        return false;
    }

    fs::create_directories(destination, ec);

    // コピー先を作成しようとしてエラーが出た場合は、走査へ進まず失敗理由を返します。
    if (ec) {
        errorMessage = "projectコピー先を作成できません: " + PathToUtf8(destination);
        return false;
    }

    // 提出対象の project を相対Pathで再構成し、除外フォルダの内側へは降りません。
    fs::recursive_directory_iterator it(source, fs::directory_options::skip_permission_denied, ec);
    const fs::recursive_directory_iterator end;

    // コピー元を開けなければ、提出用ツリーのコピーを開始できません。
    if (ec) {
        errorMessage = "プロジェクトを走査できません: " + ec.message();
        return false;
    }

    for (; it != end; it.increment(ec)) {
        // コピー元の走査でエラーが出た場合、完全な提出物として扱わないよう中止します。
        if (ec) {
            errorMessage = "プロジェクトコピー中に走査エラーが発生しました: " + ec.message();
            return false;
        }

        const fs::path entryPath = it->path();
        const fs::path relative = fs::relative(entryPath, source, ec);

        // 相対パスに変換できない項目があれば、正しいコピー先を決められないため中止します。
        if (ec) {
            errorMessage = "プロジェクト内の相対パスを作れません: " + ec.message();
            return false;
        }

        // リパースポイントを辿ると元プロジェクト外へ出る可能性があるため再帰を止めます。
        // ディレクトリは再帰走査に任せ、リンクや除外先なら内側へ降りません。
        if (it->is_directory(ec)) {
            // リンクまたは除外対象のフォルダーだけを集計し、配下を走査しません。
            if (IsReparsePoint(entryPath) || IsProjectDirectoryExcluded(relative) ||
                (compactExclusions && IsCompactProjectDirectoryExcluded(ToLowerWide(relative.generic_wstring())))) {
                ++stats.skippedDirectories;
                it.disable_recursion_pending();
            }

            continue;
        }

        // 通常ファイル以外とリンクは、提出用ツリーへ複製しません。
        if (!it->is_regular_file(ec) || IsReparsePoint(entryPath)) {
            continue;
        }

        const uint64_t bytes = static_cast<uint64_t>(it->file_size(ec));

        // サイズを取得できなければ、対象名を返して集計とコピーを中止します。
        if (ec) {
            errorMessage = "プロジェクトファイルのサイズを取得できません: " + PathToUtf8(entryPath);
            return false;
        }

        // 生成物や端末固有ファイルは集計だけしてコピー対象から外します。
        if (IsProjectFileExcluded(relative, bytes, stats)) {
            continue;
        }

        // 軽量提出の素材選別はproject/Resourcesだけに適用し、外部ライブラリとビルド入力には波及させない。
        if (compactExclusions) {
            const std::wstring normalized = ToLowerWide(relative.generic_wstring());
            constexpr std::wstring_view kResourcesPrefix = L"resources/";
            const auto extension = ToLowerWide(relative.extension().wstring());
            const bool unusedResource = normalized.starts_with(kResourcesPrefix) &&
                compactExclusions->contains(normalized.substr(kResourcesPrefix.size()));
            const bool debugSymbol = HasPathPrefix(normalized, L"externals") && extension == L".pdb";
            // Debugはmtd、DevelopmentとReleaseはmtをリンクするため、mdd版は提出に不要。
            const bool unusedAssimpVariant = normalized == L"externals/assimp/lib/debug/assimp-vc143-mdd.lib";
            if (unusedResource || debugSymbol || unusedAssimpVariant) {
                ++stats.skippedFiles;
                stats.skippedBytes += bytes;
                continue;
            }
        }

        const fs::path target = destination / relative;
        fs::create_directories(target.parent_path(), ec);

        // コピー先の親フォルダーを作れなければ、ファイルの複製へ進みません。
        if (ec) {
            errorMessage = "project内のコピー先を作成できません: " + PathToUtf8(target.parent_path());
            return false;
        }

        fs::copy_file(entryPath, target, fs::copy_options::overwrite_existing, ec);

        // 複製に失敗した場合は、成功件数に加えず中断します。
        if (ec) {
            errorMessage = "プロジェクトファイルをコピーできません: " + PathToUtf8(entryPath);
            return false;
        }

        ++stats.copiedFiles;
        stats.copiedBytes += bytes;
    }

    return true;
}

void AccumulateSkippedDirectory(const fs::path& directory, ResourceCopyStats& stats) {
    // 丸ごと除外したディレクトリも元容量へ算入し、削減量を正しく示す。
    std::error_code ec;
    fs::recursive_directory_iterator it(directory, fs::directory_options::skip_permission_denied, ec);
    const fs::recursive_directory_iterator end;

    // 除外先の中身を取得できなければ、集計できる容量だけで処理を続けます。
    if (ec) {
        return;
    }

    for (; it != end; it.increment(ec)) {
        // 途中で読めない項目はエラーを解除し、この除外容量の集計から外します。
        if (ec) {
            ec.clear();
            continue;
        }

        // 通常ファイルでなければ、除外されたファイル数へ加えません。
        if (!it->is_regular_file(ec)) {
            ec.clear();
            continue;
        }

        const uint64_t bytes = static_cast<uint64_t>(it->file_size(ec));

        // 容量を読めないファイルは、件数・容量どちらにも加えません。
        if (ec) {
            ec.clear();
            continue;
        }

        ++stats.sourceFiles;
        stats.sourceBytes += bytes;
        ++stats.skippedFiles;
        stats.skippedBytes += bytes;
    }
}

// Editor上の数値を有効なテクスチャ梱包モードへ丸めて変換します。
TexturePackageMode ToTexturePackageMode(std::int32_t value) {
    return static_cast<TexturePackageMode>(std::clamp(value, 0, static_cast<std::int32_t>(TexturePackageMode::kComplete)));
}

const char* GetTextureModeId(TexturePackageMode mode) {
    // 梱包モードを、配布レポートで安定して使う文字列へ変換します。
    switch (mode) {
    case TexturePackageMode::kCompactPng: return "compact_png";

    case TexturePackageMode::kFastDds: return "fast_dds";

    case TexturePackageMode::kComplete: return "complete";
    }

    return "compact_png";
}

std::wstring GetTexturePairKey(const fs::path& relative) {
    fs::path base = relative;
    base.replace_extension();
    return ToLowerWide(base.generic_wstring());
}

// 画像の本体だけでペアを作り、除外済み画像や.metaで相方の有無を誤認しないようにします。
std::unordered_map<std::wstring, uint8_t> BuildTexturePairs(
    const std::vector<ResourceFile>& files, const std::unordered_set<std::wstring>& excluded) {
    std::unordered_map<std::wstring, uint8_t> pairs;
    for (const auto& file : files) {
        // 依存解析で省く画像は、代替画像の有無を決めるペアにも使いません。
        if (excluded.contains(ToLowerWide(file.relative.generic_wstring()))) continue;
        const auto extension = ToLowerWide(file.relative.extension().wstring());
        // 対象がDDSかPNGなら、同じ名前に対して存在する形式を別々のビットに記録します。
        if (extension == L".dds") pairs[GetTexturePairKey(file.relative)] |= 1;
        if (extension == L".png") pairs[GetTexturePairKey(file.relative)] |= 2;
    }
    return pairs;
}

// 実コピーと解析だけのプレビューが、画像とその.metaを同じ条件で省くための判定です。
bool OmitTexture(const fs::path& relative, TexturePackageMode mode,
                 const std::unordered_map<std::wstring, uint8_t>& pairs,
                 const std::unordered_set<std::wstring>& protectedTextures,
                 bool reuseExplicitDds = false) {
    fs::path texture = relative;
    // 画像の .meta は、その画像と同じ判断を使うよう外側の拡張子を除きます。
    if (texture.extension() == ".meta") texture.replace_extension();
    // 依存から形式を指定して読まれる画像は、同名の片方を残すモードでも省かない。
    if (protectedTextures.contains(ToLowerWide(texture.generic_wstring()))) {
        return false;
    }
    const auto found = pairs.find(GetTexturePairKey(texture));
    // 同じ位置にDDSとPNGの両方がそろっていなければ、元の画像を保持します。
    if (found == pairs.end() || found->second != 3) return false;
    const auto extension = ToLowerWide(texture.extension().wstring());
    // 提出用projectでDDSが明示参照されるペアは、そのDDSを使い、参照されないPNGを省く。
    if (reuseExplicitDds && extension == L".png") {
        auto dds = texture;
        dds.replace_extension(".dds");
        if (protectedTextures.contains(ToLowerWide(dds.generic_wstring()))) return true;
    }
    return (mode == TexturePackageMode::kCompactPng && extension == L".dds") ||
           (mode == TexturePackageMode::kFastDds && extension == L".png");
}

nlohmann::json BuildCopyReport(const engine::RuntimeResourcePlan& plan, TexturePackageMode mode,
                               bool reuseExplicitDds = false) {
    auto report = plan.report;
    std::vector<ResourceFile> files;
    for (const auto& entry : report.at("files"))
        files.push_back({{}, PathFromUtf8(entry.at("path").get<std::string>()), entry.at("bytes").get<uint64_t>()});
    const auto pairs = BuildTexturePairs(files, plan.excludedPaths);
    uint64_t included = 0, includedBytes = 0, excludedBytes = 0;
    for (size_t i = 0; i < files.size(); ++i) {
        auto& entry = report["files"][i];
        // 依存に必要でも、代替する画像形式が残る場合は最終コピーから省けます。
        entry["requiredByDependencies"] = entry.at("included");
        // 依存上必要な画像でも、選択する画像モードで有効な相方が残る場合は配布から省きます。
        if (entry.at("included").get<bool>() &&
            OmitTexture(files[i].relative, mode, pairs, plan.explicitTexturePaths, reuseExplicitDds)) {
            entry["included"] = false;
            entry["reason"] = "選択したPNG/DDS構成で相方を使用";
        }
        // 最終的に配布に採用する項目は、保持件数と非圧縮容量に加えます。
        if (entry.at("included").get<bool>()) { ++included; includedBytes += files[i].bytes; }
        // 配布しない項目は、除外された容量に加えます。
        else excludedBytes += files[i].bytes;
    }
    report["dependencySummary"] = report.at("summary");
    report["summary"] = {{"includedFiles", included}, {"excludedFiles", files.size() - included},
                         {"includedBytes", includedBytes}, {"excludedBytes", excludedBytes}};
    report["textureMode"] = GetTextureModeId(mode);
    return report;
}

// 提出用projectの依存と画像形式の判定を統合し、エディターが使う変換ツールも同梱する。
std::unordered_set<std::wstring> CompactProjectExclusions(const engine::RuntimeResourcePlan& plan) {
    std::unordered_set<std::wstring> excluded;
    const auto report = BuildCopyReport(plan, TexturePackageMode::kCompactPng, true);
    for (const auto& entry : report.at("files")) {
        // 既に保持される素材は、projectからも省かない。
        if (entry.at("included").get<bool>()) continue;
        const auto key = ToLowerWide(PathFromUtf8(entry.at("path").get<std::string>()).generic_wstring());
        // Blender一式と違い、これはエディターのテクスチャ変換に必要な単体ツール。
        if (key != L"tools/texconv.exe" && key != L"tools/texconv.exe.meta") excluded.insert(key);
    }
    return excluded;
}

// 使用済みの提出版で縮小を確認した3D素材から、両方の提出コピーで安全に変換できるものだけを選ぶ。
std::string SelectCompactSubmissionPngs(const fs::path& runtime, const fs::path& project) {
    static constexpr std::array<const char*, 14> kCandidates{
        "3DModel/Gimmicks/basalt_roller/basecolor.png",
        "3DModel/Gimmicks/basalt_roller/orm.png",
        "3DModel/Gimmicks/blob/bomb_baseColor.png",
        "3DModel/Gimmicks/floating_basalt_rock/basecolor.png",
        "3DModel/Gimmicks/floating_basalt_rock/orm.png",
        "3DModel/Gimmicks/sinking_basalt_long/basecolor.png",
        "3DModel/Gimmicks/sinking_basalt_short/basecolor.png",
        "3DModel/Gimmicks/sinking_basalt_short/orm.png",
        "3DModel/Gimmicks/sinking_basalt_triangle/basecolor.png",
        "3DModel/Gimmicks/sinking_basalt_triangle/normal.png",
        "3DModel/Gimmicks/sinking_basalt_triangle/orm.png",
        "3DModel/Gimmicks/sinking_basalt_wide/basecolor.png",
        "3DModel/Gimmicks/sinking_basalt_wide/orm.png",
        "3DModel/Stages/rock1/blinn3_baseColor.png"
    };

    std::string selected;
    for (const char* candidate : kCandidates) {
        const fs::path png = PathFromUtf8(candidate);
        auto dds = png;
        dds.replace_extension(".dds");
        // 明示参照でDDSが残った画像や、現在の提出セットにない画像は縮小しない。
        if (!fs::is_regular_file(runtime / png) || !fs::is_regular_file(project / png) ||
            fs::exists(runtime / dds) || fs::exists(project / dds)) continue;
        selected += candidate;
        selected += '\n';
    }
    return selected;
}

bool CopyDirectoryFiltered(
    const fs::path& source,
    const fs::path& destination,
    TexturePackageMode textureMode,
    const std::unordered_set<std::wstring>& unusedResourcePaths,
    const std::unordered_set<std::wstring>& protectedTextures,
    ResourceCopyStats& stats,
    std::string& errorMessage) {
    std::error_code ec;

    // 実行素材のフォルダーが無いかディレクトリでない場合は、コピーに進みません。
    if (!fs::exists(source, ec) || !fs::is_directory(source, ec)) {
        errorMessage = "Resourcesフォルダが見つかりません: " + PathToUtf8(source);
        return false;
    }

    fs::create_directories(destination, ec);

    // 実行用Resourcesの出力を作れない場合は、収集を中止します。
    if (ec) {
        errorMessage = "Resourcesコピー先を作成できません: " + PathToUtf8(destination);
        return false;
    }

    // 先に全ファイルを集め、同名のDDS/PNGペアを確定してからコピー方針を決めます。
    std::vector<ResourceFile> files;
    fs::recursive_directory_iterator it(source, fs::directory_options::skip_permission_denied, ec);
    const fs::recursive_directory_iterator end;

    // Resourcesの走査を開始できなければ、必要な素材の一覧を確定できません。
    if (ec) {
        errorMessage = "Resourcesを走査できません: " + ec.message();
        return false;
    }

    for (; it != end; it.increment(ec)) {
        // 走査中のエラーを受け取った時点で処理を止め、素材が欠けた出力を完成扱いにしません。
        if (ec) {
            errorMessage = "Resourcesコピー中に走査エラーが発生しました: " + ec.message();
            return false;
        }

        const fs::path entryPath = it->path();
        const fs::path relative = fs::relative(entryPath, source, ec);

        // 素材の相対パスを求められなければ、安全なコピー先を決められません。
        if (ec) {
            errorMessage = "Resources内の相対パスを作れません: " + ec.message();
            return false;
        }

        // Resources内部のリンクはコピーせず、元フォルダーの外にある素材へ処理を広げません。
        if (IsReparsePoint(entryPath)) {
            // リンクがディレクトリなら、反復子がリンク先に降りないようにします。
            if (it->is_directory(ec)) it.disable_recursion_pending();
            continue;
        }

        // Editor生成フォルダを丸ごと除外し、容量集計へも反映します。
        if (it->is_directory(ec)) {
            // キャッシュ・作業用フォルダー・エディター生成物なら、配下を素材候補に入れず除外容量を集計します。
            if (ShouldSkipResourceDirectory(entryPath.filename()) || IsEditorGeneratedDirectory(relative)) {
                ++stats.skippedDirectories;
                AccumulateSkippedDirectory(entryPath, stats);
                it.disable_recursion_pending();
                continue;
            }

            continue;
        }

        // 通常ファイルとして読める項目だけを候補に登録します。
        if (!it->is_regular_file(ec)) {
            continue;
        }

        const uint64_t bytes = static_cast<uint64_t>(it->file_size(ec));

        // 候補素材のバイト数を読めなければ、エラーを返して止めます。
        if (ec) {
            errorMessage = "ファイルサイズを取得できません: " + PathToUtf8(entryPath);
            return false;
        }

        ++stats.sourceFiles;
        stats.sourceBytes += bytes;
        files.push_back({ entryPath, relative, bytes });
    }

    const auto texturePairs = BuildTexturePairs(files, unusedResourcePaths);
    for (const auto& [key, flags] : texturePairs) {
        (void)key;
        // DDSとPNGの両方のビットが立っている場合に限り、ペア数を加算します。
        if (flags == 3) ++stats.texturePairs;
    }

    // 依存解析で除外した素材、次に指定モードで不要なテクスチャ形式を省きます。
    for (const ResourceFile& file : files) {
        const std::wstring normalizedRelative = ToLowerWide(file.relative.generic_wstring());

        // 同じ正規化相対パスが依存解析の除外集合にあれば、依存による除外へ計上します。
        if (unusedResourcePaths.find(normalizedRelative) != unusedResourcePaths.end()) {
            ++stats.skippedFiles;
            stats.skippedBytes += file.bytes;
            ++stats.omittedUnusedFiles;
            stats.omittedUnusedBytes += file.bytes;
            continue;
        }

        // 両形式のうち指定モードで不要な画像や付随ファイルは、形式選択による除外へ計上します。
        if (OmitTexture(file.relative, textureMode, texturePairs, protectedTextures)) {
            ++stats.skippedFiles;
            stats.skippedBytes += file.bytes;
            ++stats.omittedTextureFiles;
            stats.omittedTextureBytes += file.bytes;
            continue;
        }

        const fs::path target = destination / file.relative;
        fs::create_directories(target.parent_path(), ec);

        // コピー先のフォルダーを作れない場合は、その素材を配置せずエラーにします。
        if (ec) {
            errorMessage = "コピー先フォルダを作成できません: " + PathToUtf8(target.parent_path());
            return false;
        }

        fs::copy_file(file.source, target, fs::copy_options::overwrite_existing, ec);

        // ファイルをコピーできなかった場合は、元と先のパスを返して処理を止めます。
        if (ec) {
            errorMessage = "ファイルをコピーできません: " + PathToUtf8(file.source) + " -> " + PathToUtf8(target);
            return false;
        }

        ++stats.copiedFiles;
        stats.copiedBytes += file.bytes;
    }

    return true;
}

fs::path FindMSBuildPath() {
    // 既知のVisual Studio構成を順に探し、見つからなければPATH上の実行ファイルを使う。
    const std::array<fs::path, 4> candidates = {
        fs::path(L"C:\\Program Files\\Microsoft Visual Studio\\18\\Community\\MSBuild\\Current\\Bin\\MSBuild.exe"),
        fs::path(L"C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\MSBuild\\Current\\Bin\\MSBuild.exe"),
        fs::path(L"C:\\Program Files\\Microsoft Visual Studio\\2022\\BuildTools\\MSBuild\\Current\\Bin\\MSBuild.exe"),
        fs::path(L"C:\\Program Files (x86)\\Microsoft Visual Studio\\2022\\BuildTools\\MSBuild\\Current\\Bin\\MSBuild.exe")
    };

    std::error_code ec;

    for (const fs::path& candidate : candidates) {
        // 既知のVisual Studioの場所に実行ファイルがあれば、最初に見つかったものを使います。
        if (fs::exists(candidate, ec)) {
            return candidate;
        }
    }

    return fs::path(L"MSBuild.exe");
}

std::wstring Quote(const std::wstring& value) {
    return L"\"" + value + L"\"";
}

bool RunMSBuild(const fs::path& projectRoot, const std::string& configuration, std::string& errorMessage) {
    // UI に指定された構成をパッケージ作成前にビルドし、失敗時は収集を始めません。
    const fs::path solution = projectRoot / "ShimaEngine.sln";
    std::error_code ec;

    // ビルド入口のソリューションを見つけられなければ、MSBuildを起動しません。
    if (!fs::exists(solution, ec)) {
        errorMessage = "ShimaEngine.slnが見つかりません: " + PathToUtf8(solution);
        return false;
    }

    const fs::path msbuild = FindMSBuildPath();
    const std::wstring configWide = Utf8ToWide(configuration);
    const std::wstring command =
        Quote(msbuild.wstring()) + L" " +
        Quote(solution.wstring()) +
        L" /p:Configuration=" + configWide +
        L" /p:Platform=x64 /m:1";

    std::vector<wchar_t> mutableCommand(command.begin(), command.end());
    mutableCommand.push_back(L'\0');

    STARTUPINFOW startupInfo{};
    startupInfo.cb = sizeof(startupInfo);
    PROCESS_INFORMATION processInfo{};
    const std::wstring workingDir = projectRoot.wstring();

    BOOL created = CreateProcessW(
        nullptr,
        mutableCommand.data(),
        nullptr,
        nullptr,
        FALSE,
        CREATE_NO_WINDOW,
        nullptr,
        workingDir.c_str(),
        &startupInfo,
        &processInfo);

    // 外部プロセスを開始できない場合は、ビルド未完了として上位へ返します。
    if (!created) {
        errorMessage = "MSBuildを起動できませんでした。Visual StudioのMSBuildが見つからない可能性があります。";
        return false;
    }

    // ビルド子プロセスの終了を待って終了コードを取得し、結果にかかわらずハンドルを閉じます。
    WaitForSingleObject(processInfo.hProcess, INFINITE);

    DWORD exitCode = 1;
    GetExitCodeProcess(processInfo.hProcess, &exitCode);
    CloseHandle(processInfo.hThread);
    CloseHandle(processInfo.hProcess);

    // ビルドの終了コードが0以外なら、出力を収集しません。
    if (exitCode != 0) {
        errorMessage = "MSBuildが失敗しました。ExitCode: " + std::to_string(exitCode);
        return false;
    }

    return true;
}

bool WriteLaunchBatch(const fs::path& destination, const std::string& exeName, std::string& errorMessage) {
    // 配布先自身を作業ディレクトリにして起動し、日本語を含むパスもUTF-8で扱う。
    const fs::path batchPath = destination / "launch.bat";
    std::ofstream file(batchPath, std::ios::binary);

    // 起動バッチの作成先を開けなければ、パッケージ作成を続けません。
    if (!file) {
        errorMessage = "launch.batを作成できません: " + PathToUtf8(batchPath);
        return false;
    }

    const unsigned char bom[] = { 0xEF, 0xBB, 0xBF };
    file.write(reinterpret_cast<const char*>(bom), sizeof(bom));
    file << "@echo off\r\n";
    file << "chcp 65001 >nul\r\n";
    file << "cd /d \"%~dp0\"\r\n";
    file << "start \"\" \"" << exeName << "\"\r\n";
    return true;
}

std::string FormatMiB(uint64_t bytes) {
    std::ostringstream stream;
    stream << std::fixed << std::setprecision(2)
        << static_cast<double>(bytes) / (1024.0 * 1024.0) << " MiB";
    return stream.str();
}

std::string MakeLocalTimestamp() {
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm local{};
    localtime_s(&local, &now);
    std::ostringstream stream;
    stream << std::put_time(&local, "%Y-%m-%dT%H:%M:%S%z");
    return stream.str();
}

// 出力に含めた資産量と除外理由を記録し、提出後も内容を確認できるようにします。
bool WritePackageManifest(
    const fs::path& destination,
    const std::string& packageName,
    const std::string& configuration,
    bool builtBeforePackage,
    TexturePackageMode textureMode,
    bool excludeUnusedResources,
    bool zipRequested,
    const std::string& exeName,
    std::int32_t copiedDlls,
    const ResourceCopyStats& stats,
    std::string& errorMessage) {
    nlohmann::json manifest;
    manifest["formatVersion"] = 1;
    manifest["packageName"] = packageName;
    manifest["configuration"] = configuration;
    manifest["createdAt"] = MakeLocalTimestamp();
    manifest["builtBeforePackage"] = builtBeforePackage;
    manifest["executable"] = exeName;
    manifest["dllCount"] = copiedDlls;
    manifest["zipRequested"] = zipRequested;
    manifest["textureMode"] = GetTextureModeId(textureMode);
    manifest["excludeUnusedResources"] = excludeUnusedResources;
    manifest["resources"] = {
        { "sourceFiles", stats.sourceFiles },
        { "sourceBytes", stats.sourceBytes },
        { "copiedFiles", stats.copiedFiles },
        { "copiedBytes", stats.copiedBytes },
        { "skippedFiles", stats.skippedFiles },
        { "skippedBytes", stats.skippedBytes },
        { "skippedDirectories", stats.skippedDirectories },
        { "texturePairs", stats.texturePairs },
        { "omittedTextureFiles", stats.omittedTextureFiles },
        { "omittedTextureBytes", stats.omittedTextureBytes },
        { "omittedUnusedFiles", stats.omittedUnusedFiles },
        { "omittedUnusedBytes", stats.omittedUnusedBytes }
    };

    manifest["resourceExclusions"] = {
        "Resources/.cache",
        "Resources/.backup",
        "Resources/.trash",
        "Resources/tools",
        "Resources/generated/editor"
    };

    manifest["notes"] = {
        "元のResourcesは変更していません。",
        "DDSとPNGは同一フォルダ・同一ファイル名のペアだけを整理しています。",
        "片方しか存在しないテクスチャは保持しています。",
        "実行素材の選別は作成時の依存解析結果を使用し、runtime_resource_report.jsonに根拠を記録しています。"
    };

    const fs::path manifestPath = destination / "package_manifest.json";
    std::ofstream file(manifestPath, std::ios::binary);

    // マニフェストの作成先を開けなければ、出力を完成扱いにしません。
    if (!file) {
        errorMessage = "package_manifest.jsonを作成できません: " + PathToUtf8(manifestPath);
        return false;
    }

    file << manifest.dump(2);

    // JSONを書き込んだ後のストリームが失敗していれば、失敗理由を返します。
    if (!file) {
        errorMessage = "package_manifest.jsonを書き込めません: " + PathToUtf8(manifestPath);
        return false;
    }

    return true;
}

// filesystem_errorの表示はWindowsのネイティブなパスから組み立て、ImGuiにUTF-8を渡す。
std::string DescribePackageError(const std::exception& error) {
    const auto* filesystemError = dynamic_cast<const fs::filesystem_error*>(&error);
    // 独自の処理が返したエラー文は、その関数の説明をそのまま使う。
    if (!filesystemError) {
        return error.what();
    }
    std::string message = "ファイル操作に失敗しました（OSエラー " +
        std::to_string(filesystemError->code().value()) + "）";
    // 元ファイルと移動先が得られたときは、日本語のパスもUTF-8に変換して表示する。
    if (!filesystemError->path1().empty()) {
        message += " / " + PathToUtf8(filesystemError->path1());
    }
    if (!filesystemError->path2().empty()) {
        message += " → " + PathToUtf8(filesystemError->path2());
    }
    return message;
}

// パスを PowerShell のコードに埋め込まず、-Fileの引数として専用ワーカーから渡す。
bool RunPackageScript(const fs::path& projectRoot, const wchar_t* scriptName,
                      const std::vector<std::wstring>& arguments, const fs::path& errorPath,
                      std::string& errorMessage) {
    const fs::path script = projectRoot / "tools" / "packaging" / scriptName;
    // 同梱すべき処理が見つからない場合は、生成途中のパッケージを公開しない。
    if (!fs::is_regular_file(script)) {
        errorMessage = "パッケージ用スクリプトが見つかりません: " + PathToUtf8(script);
        return false;
    }

    std::wstring command = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File " + Quote(script.wstring());
    for (const auto& argument : arguments) {
        command += L" " + Quote(argument);
    }
    command += L" -ErrorReportPath " + Quote(errorPath.wstring());
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const auto workingDirectory = projectRoot.wstring();
    // エディターやユーザーの画面を切り替えないよう、子プロセスにコンソールを開かない。
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, workingDirectory.c_str(), &startup, &process)) {
        errorMessage = "パッケージ用スクリプトを起動できません: " + PathToUtf8(script.filename());
        return false;
    }
    const DWORD waited = WaitForSingleObject(process.hProcess, INFINITE);
    DWORD exitCode = 1;
    const bool succeeded = waited == WAIT_OBJECT_0 && GetExitCodeProcess(process.hProcess, &exitCode) && exitCode == 0;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);

    // 子プロセスが失敗理由を記録していれば、対象パスや上限超過をそのまま画面へ返す。
    if (!succeeded) {
        std::ifstream input(errorPath, std::ios::binary);
        std::string details((std::istreambuf_iterator<char>(input)), {});
        if (details.starts_with("\xEF\xBB\xBF")) {
            details.erase(0, 3);
        }
        errorMessage = details.empty()
            ? "処理に失敗しました: " + PathToUtf8(script.filename()) + " / 終了コード " + std::to_string(exitCode)
            : TrimAscii(details);
    }
    return succeeded;
}

// 確定の印は旧版の片付けが完全に済むまで残す。途中で中断しても確定済みの新版を復旧対象にしない。
void ClearCommittedPublication(const fs::path& transaction) {
    fs::remove_all(transaction / "package");
    fs::remove(transaction / "package.zip");
    fs::remove(transaction / "previous-state");
    fs::remove(transaction / "committed");
    fs::remove(transaction);
}

// 中断した交換を復旧する。既に確定を記録していれば、新版を残して退避分だけを片付ける。
void RecoverPackagePublication(const fs::path& transaction, const fs::path& destination, const fs::path& zipPath) {
    if (!fs::exists(transaction)) {
        return;
    }
    // 完了した交換の後片付けでは、正式な出力には触れない。
    if (fs::is_directory(transaction / "committed")) {
        ClearCommittedPublication(transaction);
        return;
    }

    // 退避前の状態を確定する前に中断した場合は、旧版を動かしていない。
    const auto marker = transaction / "previous-state";
    if (!fs::exists(marker) && !fs::exists(transaction / "package") &&
        !fs::exists(transaction / "package.zip")) {
        fs::remove_all(transaction);
        return;
    }

    std::ifstream state(marker, std::ios::binary);
    const std::int32_t previousSet = state.get();
    const std::int32_t previousZip = state.get();
    state.close();
    // 元の有無が確定できない状態では、自動削除も置き換えも行わない。
    if ((previousSet != '0' && previousSet != '1') || (previousZip != '0' && previousZip != '1')) {
        throw std::runtime_error("前回のパッケージ交換状態を確認できません: " + PathToUtf8(transaction));
    }

    const auto restore = [](const fs::path& backup, const fs::path& target, bool existed) {
        // 退避済みの旧版があれば、交換途中の新版を除いて元の名前へ戻す。
        if (fs::exists(backup)) {
            fs::remove_all(target);
            fs::rename(backup, target);
        // 元から無かった出力は、途中で設置された新版だけを取り除く。
        } else if (!existed) {
            fs::remove_all(target);
        }
    };
    restore(transaction / "package", destination, previousSet == '1');
    restore(transaction / "package.zip", zipPath, previousZip == '1');
    fs::remove_all(transaction);
}

// 検証済みのフォルダーとZIPを対で公開する。ZIPを作らない場合も旧ZIPの削除は交換の一部にする。
bool PublishPackage(const fs::path& transaction, const fs::path& staging, const fs::path& stagedZip,
                    const fs::path& destination, const fs::path& zipPath, bool createZip) {
    const bool previousSet = fs::exists(destination);
    const bool previousZip = fs::exists(zipPath);
    // 別の用途のファイルを、同名のパッケージとして退避または削除しない。
    if ((previousSet && !fs::is_directory(destination)) || (previousZip && !fs::is_regular_file(zipPath))) {
        throw std::runtime_error("同名の出力がパッケージの形式と一致しません: " + PathToUtf8(destination));
    }

    fs::create_directory(transaction);
    {
        const auto draft = transaction / "previous-state.tmp";
        std::ofstream state(draft, std::ios::binary);
        state << (previousSet ? '1' : '0') << (previousZip ? '1' : '0');
        state.close();
        // 交換前の状態を記録できた場合だけ旧版に触れる。
        if (!state) {
            fs::remove_all(transaction);
            throw std::runtime_error("パッケージ交換前の状態を記録できません。");
        }
        fs::rename(draft, transaction / "previous-state");
    }
    try {
        // 旧フォルダーと旧ZIPを別に退避し、新版の両方を設置するまで保持する。
        if (previousSet) {
            fs::rename(destination, transaction / "package");
        }
        if (previousZip) {
            fs::rename(zipPath, transaction / "package.zip");
        }
        fs::rename(staging, destination);
        // 容量・内容検証を通ったZIPだけ、正式名へ移す。
        if (createZip) {
            fs::rename(stagedZip, zipPath);
        }
        fs::create_directory(transaction / "committed");
    } catch (const std::exception& error) {
        // 交換失敗時は、途中で動かした出力を開始前の状態に戻す。
        try {
            RecoverPackagePublication(transaction, destination, zipPath);
        } catch (const std::exception& recovery) {
            throw std::runtime_error(DescribePackageError(error) + " / 旧版の復旧保留: " + DescribePackageError(recovery));
        }
        throw;
    }
    // 退避分の片付けに失敗しても新版は有効。残った旧版は次の実行で再度片付ける。
    try {
        ClearCommittedPublication(transaction);
        return true;
    } catch (const fs::filesystem_error&) {
        return false;
    }
}

}

namespace executablePackageInternal {
std::string PreviewPackageName(const std::string& input) { return SanitizePackageName(input); }
fs::path PreviewProjectRoot() { return FindProjectRoot(); }
fs::path PreviewPathFromUtf8(const std::string& text) { return PathFromUtf8(text); }
std::string PreviewPathToUtf8(const fs::path& path) { return PathToUtf8(path); }
} // namespace executablePackageInternal

ExecutablePackageWindow::PackageResult ExecutablePackageWindow::RunPackageTask(const PackageRequest& request) {
    // 検証から一時出力の完成まで実行し、成功した場合だけ既存セットと入れ替えます。
    auto makeResult = [](bool success, const std::string& message, std::string reportPath = {}) {
        PackageResult result;
        result.success = success;
        result.message = message;
        result.reportPath = std::move(reportPath);
        return result;
    };

    try {
        const std::string packageName = SanitizePackageName(request.packageName);
        const fs::path projectRoot = FindProjectRoot();

        // プロジェクトのルートを検出できない場合は、実行出力や素材の特定に進みません。
        if (projectRoot.empty()) {
            return makeResult(false, "プロジェクトルートを検出できませんでした。");
        }

        // 軽量提出では、独立した実行版とprojectを収めたRelease ZIPだけを受け付ける。
        const bool compact = request.compactSubmission;
        if (compact && (request.configuration != "Release" || !request.includeProject || !request.createZip)) {
            return makeResult(false, "軽量提出にはRelease、project同梱、ZIP作成が必要です。");
        }
        const bool excludeUnusedResources = request.excludeUnusedResources || compact;

        // 容量は10進MBで扱い、縮小が指定されたときだけ最大辺の入力を検証する。
        if (request.zipLimitMB < 0 ||
            (!TrimAscii(request.resizeTexturePaths).empty() &&
             (request.maxTextureEdge < 1 || request.maxTextureEdge > 16384))) {
            return makeResult(false, "ZIP上限またはPNGの最大辺が有効な範囲にありません。");
        }

        // 必要なら収集前に指定構成をビルドし、その後で現在の素材への依存を調べます。
        if (request.buildBeforePackage) {
            std::string buildError;

            // 指定構成のビルドに失敗した場合、既存ビルドの収集に切り替えず終了します。
            if (!RunMSBuild(projectRoot, request.configuration, buildError)) {
                return makeResult(false, buildError);
            }
        }

        const TexturePackageMode textureMode = compact ? TexturePackageMode::kCompactPng
                                                       : ToTexturePackageMode(request.textureMode);
        engine::RuntimeResourcePlan resourcePlan;
        engine::RuntimeResourcePlan projectPlan;
        std::unordered_set<std::wstring> projectExclusions;
        // 未使用除外を無効にしても、片方を省く画像モードでは直接参照の有無を確かめる。
        const bool analyzeResources = excludeUnusedResources || textureMode != TexturePackageMode::kComplete;
        if (analyzeResources) {
            std::string analysisError;
            // GPUやエディターの共有状態を使わず、この配布作成用の依存一覧を組み立てます。
            // 依存一覧を組み立てられない場合は、必要な素材を欠いた配布物を作らないよう止めます。
            auto sceneRoots = engine::RuntimeSceneRoots::kAllSceneAssets;
            // Releaseでは本編を起点にし、軽量提出時はルート直下の未使用画像も選別する。
            if (request.configuration == "Release") {
                sceneRoots = compact ? engine::RuntimeSceneRoots::kCompactGameSceneAssets
                                     : engine::RuntimeSceneRoots::kGameSceneAssets;
            }
            if (!engine::BuildRuntimeResourcePlan(projectRoot, request.additionalKeep, sceneRoots, resourcePlan, analysisError)) {
                return makeResult(false, "実行素材の依存解析に失敗しました: " + analysisError);
            }
            // 依存を使う目的が画像の保護だけなら、未使用判定はコピー時に適用しない。
            if (!excludeUnusedResources) {
                resourcePlan.excludedPaths.clear();
            }
        }
        // 依存解析を行った場合は、選んだ画像モードによる除外までレポートに反映します。
        if (excludeUnusedResources) resourcePlan.report = BuildCopyReport(resourcePlan, textureMode);

        // projectはエディターも開けるよう、本編とは別に全シーンと編集用の参照を調べる。
        if (compact) {
            std::string analysisError;
            if (!engine::BuildRuntimeResourcePlan(projectRoot, request.additionalKeep,
                    engine::RuntimeSceneRoots::kSubmissionProjectAssets, projectPlan, analysisError)) {
                return makeResult(false, "提出用projectの依存解析に失敗しました: " + analysisError);
            }
            projectExclusions = CompactProjectExclusions(projectPlan);
        }

        // 分析のみの要求なら、依存と画像モードの結果をレポートへ書き、配布物のコピーへ進みません。
        if (request.analyzeOnly) {
            // EXEや素材のコピー前に、同じ選別結果を確認できます。元Resourcesへは書き込みません。
            const auto analysisRoot = projectRoot.parent_path() / "ExecutableSets";
            fs::create_directories(analysisRoot);
            const auto reportPath = analysisRoot / PathFromUtf8(packageName + ".resource-analysis.json");
            std::ofstream report(reportPath, std::ios::binary);
            report << resourcePlan.report.dump(2);
            // 解析結果の書き込みに失敗したら、集計を成功として返しません。
            if (!report.good()) return makeResult(false, "解析レポートを保存できません。");
            const auto& summary = resourcePlan.report.at("summary");
            return makeResult(true, "解析完了: 保持 " + std::to_string(summary.at("includedFiles").get<uint64_t>()) +
                "件 / 除外 " + std::to_string(summary.at("excludedFiles").get<uint64_t>()) +
                "件 / 未解決参照 " + std::to_string(resourcePlan.report.at("unresolvedReferences").size()) +
                "件。レポートで理由を確認できます。", PathToUtf8(reportPath));
        }

        // 実行ファイルのある出力構成を確かめてから、提出Setの一時・旧版・ZIPのPathを決めます。
        const fs::path outputRoot = fs::weakly_canonical(projectRoot.parent_path() / "generated" / "outputs" / PathFromUtf8(request.configuration));
        const fs::path sourceExe = outputRoot / "ShimaEngine.exe";
        std::error_code ec;

        // 指定構成に実行ファイルが無ければ、既存の完成品に触れる前に終了します。
        if (!fs::exists(sourceExe, ec)) {
            return makeResult(false, "実行ファイルが見つかりません: " + PathToUtf8(sourceExe));
        }

        const fs::path packageRoot = projectRoot.parent_path() /
            (request.includeProject ? fs::path("SubmissionPackages") : fs::path("ExecutableSets"));
        fs::create_directories(packageRoot, ec);

        // 出力ルートを作成できなければ、一時出力を作りません。
        if (ec) {
            return makeResult(false, "パッケージ出力フォルダを作成できません: " + PathToUtf8(packageRoot));
        }

        const fs::path destination = packageRoot / PathFromUtf8(packageName);
        const fs::path zipPath = packageRoot / PathFromUtf8(packageName + ".zip");
        const fs::path previous = packageRoot / PathFromUtf8(packageName + ".previous");
        const fs::path internal = packageRoot / ".packaging";
        const fs::path packageWork = internal / destination.filename();
        const fs::path stagingRoot = packageWork / "building";
        const fs::path transaction = packageWork / "publishing";
        const fs::path staging = stagingRoot / "package";
        const fs::path stagedZip = stagingRoot / "package.zip";

        // 内部作業領域を利用者の出力名と分離し、別名のZIPとも衝突させない。
        const auto lowerName = ToLowerWide(destination.filename().wstring());
        if (lowerName == L".packaging" || lowerName.ends_with(L".zip") ||
            !IsInsideDirectory(packageRoot, destination) || !IsInsideDirectory(packageRoot, zipPath) ||
            !IsInsideDirectory(packageRoot, previous) || !IsInsideDirectory(packageRoot, packageWork) ||
            IsReparsePoint(internal) || IsReparsePoint(packageWork) || IsReparsePoint(stagingRoot) ||
            IsReparsePoint(transaction) || IsReparsePoint(previous) ||
            IsReparsePoint(destination) || IsReparsePoint(zipPath)) {
            return makeResult(false, "安全のため出力先を操作できません: " + PathToUtf8(destination));
        }

        fs::create_directories(packageWork);
        const auto lockPath = packageWork / "operation.lock";
        // 別のエディタープロセスが同名で作成中なら、復旧・削除・交換に触れない。
        const HANDLE lock = CreateFileW(lockPath.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr,
                                        OPEN_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE |
                                        FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (lock == INVALID_HANDLE_VALUE) {
            return makeResult(false, "同名パッケージの作業を開始できません: " + PathToUtf8(destination));
        }
        const std::unique_ptr<void, decltype(&CloseHandle)> packageLock(lock, CloseHandle);

        RecoverPackagePublication(transaction, destination, zipPath);
        // 旧方式で未復旧のセットがある場合は、正式版が空いている場合にだけ元へ戻す。
        if (fs::exists(previous) && !fs::exists(destination)) {
            fs::rename(previous, destination);
        }

        fs::remove_all(stagingRoot);
        fs::create_directories(staging);
        ScopedDirectoryCleanup stagingCleanup(stagingRoot);

        const fs::path runtimeDestination = request.includeProject
            ? staging / fs::path(L"実行ファイルセット")
            : staging;
        fs::create_directories(runtimeDestination, ec);

        // 実行用のサブフォルダーを作れなければ、出力先を確定できません。
        if (ec) {
            return makeResult(false, "実行ファイルセットの出力先を作成できません: " + PathToUtf8(runtimeDestination));
        }

        // 実行Setへ本体とDLLを揃えた後、選別したResourcesと起動バッチ・Manifestを追加します。
        const std::string exeFileName = packageName + ".exe";
        fs::copy_file(sourceExe, runtimeDestination / PathFromUtf8(exeFileName), fs::copy_options::overwrite_existing, ec);

        // 命名済みの実行ファイルを複製できなければ、一時出力の作成を打ち切ります。
        if (ec) {
            return makeResult(false, "実行ファイルをコピーできません: " + PathToUtf8(sourceExe));
        }

        std::int32_t copiedDlls = 0;

        for (const fs::directory_entry& entry : fs::directory_iterator(outputRoot, ec)) {
            // 出力の走査中にエラーが出た場合は、DLLの収集を打ち切ります。
            if (ec) {
                return makeResult(false, "ビルド出力フォルダを走査できません: " + PathToUtf8(outputRoot));
            }

            // ビルド出力の通常ファイルで拡張子が .dll のものだけを同梱します。
            if (!entry.is_regular_file(ec) || entry.path().extension() != ".dll") {
                continue;
            }

            fs::copy_file(entry.path(), runtimeDestination / entry.path().filename(), fs::copy_options::overwrite_existing, ec);

            // DLLの複製に失敗したら、必要なファイルを欠いたまま進めません。
            if (ec) {
                return makeResult(false, "DLLをコピーできません: " + PathToUtf8(entry.path()));
            }

            ++copiedDlls;
        }

        // DLLを一つも収集できなければ、ビルド出力が揃っていないと判断します。
        if (copiedDlls == 0) {
            return makeResult(false, "DLLが見つかりません: " + PathToUtf8(outputRoot));
        }

        // Releaseの初回起動でDXCを待たないよう、ビルド済みShader Model 6を実行セットへ含める。
        const fs::path startupShaderCache = outputRoot / "StartupShaderCache";

        // ビルド済み起動シェーダーが存在するRelease構成では、そのキャッシュもコピーします。
        if (request.configuration == "Release" && fs::is_directory(startupShaderCache, ec)) {
            fs::copy(startupShaderCache, runtimeDestination / "StartupShaderCache",
                     fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
            // 起動シェーダーのコピーに失敗した場合、正式出力へ移しません。
            if (ec) {
                return makeResult(false, "シェーダーのコピーに失敗: " + PathToUtf8(startupShaderCache));
            }
        }

        ResourceCopyStats resourceStats;
        std::string copyError;
        // 必要なResourcesの複製に失敗した場合は、まだ一時出力の段階で中止します。
        if (!CopyDirectoryFiltered(
                projectRoot / "Resources",
                runtimeDestination / "Resources",
                textureMode,
                resourcePlan.excludedPaths,
                resourcePlan.explicitTexturePaths,
                resourceStats,
                copyError)) {
            return makeResult(false, copyError);
        }

        // 依存を確かめたケースは、コピー時までに元の素材が変わっていないことを確認する。
        if (analyzeResources) {
            std::string changedInput;
            if (!engine::ValidateRuntimeResourcePlan(resourcePlan, changedInput)) {
                return makeResult(false, changedInput);
            }
        }

        // 選別を有効にした場合に限り、追加の解析情報を成果物へ残す。
        if (excludeUnusedResources) {
            // 実行用Resourcesと分けて、除外理由と解決できなかった参照を配布結果に残します。
            std::ofstream report(runtimeDestination / "runtime_resource_report.json", std::ios::binary);
            report << resourcePlan.report.dump(2);
            // レポートを最後まで書けなければ、一時出力を完成させません。
            if (!report.good()) return makeResult(false, "素材の依存解析レポートを保存できません。");
        }

        std::string batchError;

        // 起動バッチを用意できない場合は正式なパッケージには移しません。
        if (!WriteLaunchBatch(runtimeDestination, exeFileName, batchError)) {
            return makeResult(false, batchError);
        }

        // 提出形式だけはソース側の project と README も同じ一時Setへまとめます。
        ProjectCopyStats projectStats;

        // ソース同梱が選ばれている場合だけ、提出用に project ツリーも整えます。
        if (request.includeProject) {
            std::string projectCopyError;

            // 除外規則を通した project コピーが失敗した場合、提出セットの公開を中止します。
            if (!CopyProjectFiltered(projectRoot, staging / "project", compact ? &projectExclusions : nullptr,
                                     projectStats, projectCopyError)) {
                return makeResult(false, projectCopyError);
            }

            // README同梱も選ばれていれば、リポジトリ直下の案内を添えます。
            if (request.includeReadMe) {
                const fs::path readMeSource = projectRoot.parent_path() / "ReadMe.md";

                // 指定されたREADMEが見つからないか通常ファイルでなければ、作成失敗として返します。
                if (!fs::exists(readMeSource, ec) || !fs::is_regular_file(readMeSource, ec)) {
                    return makeResult(false, "プロジェクト外のReadMe.mdが見つかりません: " + PathToUtf8(readMeSource));
                }

                fs::copy_file(readMeSource, staging / "ReadMe.md", fs::copy_options::overwrite_existing, ec);

                // READMEを一時出力へコピーできなければ、提出セットの作成を止めます。
                if (ec) {
                    return makeResult(false, "ReadMe.mdを提出フォルダへコピーできません: " + PathToUtf8(readMeSource));
                }
            }
        }

        // 解析後に編集が入ったprojectを、古い選別結果で公開しない。
        if (compact) {
            std::string changedInput;
            if (!engine::ValidateRuntimeResourcePlan(projectPlan, changedInput)) return makeResult(false, changedInput);
        }

        std::string outputError;
        std::string resizePaths = request.resizeTexturePaths;
        const bool usePreset = compact && TrimAscii(resizePaths).empty();
        // 軽量提出だけに既存の実証済み縮小セットを適用する。入力があれば利用者の指定を使う。
        if (usePreset) {
            resizePaths = SelectCompactSubmissionPngs(runtimeDestination / "Resources",
                                                       staging / "project" / "Resources");
        }
        const bool resizeRequested = !TrimAscii(resizePaths).empty();
        uint64_t resizedFiles = 0;
        // 明示指定したPNGだけに適用し、両方のコピーができるまで元画像に触れない。
        if (resizeRequested) {
            const fs::path listPath = stagingRoot / "png-list.txt";
            std::ofstream list(listPath, std::ios::binary);
            list << resizePaths;
            list.close();
            // 指定一覧を保存できないときは、意図しない素材を処理しない。
            if (!list) {
                return makeResult(false, "縮小対象のPNG一覧を保存できません。");
            }

            std::vector<std::wstring> arguments = {
                L"-ProjectRoot", projectRoot.wstring(),
                L"-RuntimeDirectory", runtimeDestination.wstring(),
                L"-TextureListPath", listPath.wstring(),
                L"-MaxEdge", std::to_wstring(usePreset ? 1024 : request.maxTextureEdge),
                L"-WorkDirectory", (stagingRoot / "textures").wstring(),
                L"-ReportPath", (runtimeDestination / "texture_resize_report.json").wstring()
            };
            // 実行版のみの場合は、存在しないprojectコピーを検証対象に含めない。
            if (request.includeProject) {
                arguments.insert(arguments.end(), {L"-PackagedProjectDirectory", (staging / "project").wstring()});
            }
            // 軽量提出では解析結果から出力側のDDSを除いたことを変換側で検証する。
            if (compact) arguments.emplace_back(L"-AllowSourceDds");
            if (!RunPackageScript(projectRoot, L"Resize-PackageTextures.ps1", arguments,
                                  stagingRoot / "resize-error.txt", outputError)) {
                return makeResult(false, outputError);
            }
            // マニフェストと画面には、コピー時の大きさから縮小で減った分を反映する。
            std::ifstream resizeReport(runtimeDestination / "texture_resize_report.json", std::ios::binary);
            const auto optimized = nlohmann::json::parse(resizeReport);
            resizedFiles = optimized.at("resizedCount").get<uint64_t>();
            uint64_t savedBytes = 0;
            for (const auto& texture : optimized.at("textures")) {
                const uint64_t before = texture.at("beforeBytes").get<uint64_t>();
                const uint64_t after = texture.at("afterBytes").get<uint64_t>();
                // 縮小レポートと実際にコピーした容量が食い違うときは公開しない。
                if (after > before || before - after > resourceStats.copiedBytes - savedBytes) {
                    return makeResult(false, "PNG縮小の容量レポートがコピー結果と一致しません。");
                }
                savedBytes += before - after;
            }
            resourceStats.copiedBytes -= savedBytes;
            // projectを含む場合は、同じ縮小結果を反映したproject側も集計から差し引く。
            if (request.includeProject) {
                if (savedBytes > projectStats.copiedBytes) {
                    return makeResult(false, "projectのPNG縮小容量がコピー結果と一致しません。");
                }
                projectStats.copiedBytes -= savedBytes;
            }
        }

        std::string manifestError;
        // 資産数と作成条件を記録するマニフェストが書けなければ、作成を中止します。
        if (!WritePackageManifest(
            runtimeDestination,
            packageName,
            request.configuration,
            request.buildBeforePackage,
            textureMode,
            excludeUnusedResources,
            request.createZip,
            exeFileName,
            copiedDlls,
            resourceStats,
            manifestError)) {
            return makeResult(false, manifestError);
        }

        const fs::path runtimeRelative = runtimeDestination.lexically_relative(staging);
        std::vector<fs::path> requiredFiles{
            runtimeRelative / PathFromUtf8(exeFileName), runtimeRelative / "SDL2.dll",
            runtimeRelative / "dxcompiler.dll", runtimeRelative / "dxil.dll",
            runtimeRelative / "package_manifest.json", runtimeRelative / "launch.bat"
        };
        // 提出形式では実行ファイルと同じZIPにVisual Studioの入口が揃うことも検証する。
        if (request.includeProject) {
            requiredFiles.emplace_back("project/ShimaEngine.sln");
            requiredFiles.emplace_back("project/ShimaEngine.vcxproj");
        }
        for (const auto& relative : requiredFiles) {
            // ZIPなしの出力でも、必須ファイルのコピー漏れがあれば旧版を公開したままにする。
            if (!fs::is_regular_file(staging / relative)) {
                return makeResult(false, "同梱が必要なファイルがありません: " + PathToUtf8(relative));
            }
        }

        uint64_t zipBytes = 0;
        // 一時ZIPのサイズと読み戻し検証を通した場合だけ、旧ZIPとの差し替えへ進む。
        if (request.createZip) {
            const auto requiredPath = stagingRoot / "required-files.txt";
            std::ofstream manifest(requiredPath, std::ios::binary);
            for (const auto& relative : requiredFiles) {
                manifest << PathToUtf8(relative.lexically_normal()) << '\n';
            }
            manifest.close();
            if (!manifest) {
                return makeResult(false, "ZIPに必要なファイルの一覧を保存できません。");
            }

            // 軽量提出の上限は650 MB。利用者がさらに低く指定した場合はその値を使う。
            constexpr std::int32_t kCompactLimitMB = 650;
            const auto limitMB = compact && (request.zipLimitMB == 0 || request.zipLimitMB > kCompactLimitMB)
                ? kCompactLimitMB : request.zipLimitMB;
            const uint64_t limitBytes = static_cast<uint64_t>(limitMB) * 1000000;
            const std::vector<std::wstring> arguments = {
                L"-StagingDirectory", staging.wstring(), L"-PackageName", Utf8ToWide(packageName),
                L"-ZipPath", stagedZip.wstring(), L"-SizeLimitBytes", std::to_wstring(limitBytes),
                L"-RequiredFilesManifest", requiredPath.wstring()
            };
            if (!RunPackageScript(projectRoot, L"Write-VerifiedPackageZip.ps1", arguments,
                                  stagingRoot / "zip-error.txt", outputError)) {
                return makeResult(false, outputError);
            }
            zipBytes = fs::file_size(stagedZip);
        }

        const bool removedBackup = PublishPackage(transaction, staging, stagedZip, destination, zipPath, request.createZip);

        std::ostringstream message;
        message << "作成完了: " << PathToUtf8(destination)
            << " / DLL " << copiedDlls
            << "件 / Resources " << resourceStats.copiedFiles << "件 (" << FormatMiB(resourceStats.copiedBytes) << ")"
            << " / 除外 " << resourceStats.skippedFiles << "件 (" << FormatMiB(resourceStats.skippedBytes) << ")"
            << " / Texture Pair " << resourceStats.texturePairs << "組";
        // 依存解析を行った場合は、その理由で省いた件数と容量も結果に含めます。
        if (excludeUnusedResources) {
            message << " / 依存解析による除外 " << resourceStats.omittedUnusedFiles
                << "件 (" << FormatMiB(resourceStats.omittedUnusedBytes) << ")";
        }

        // ソースを同梱した場合は、実行素材とは別に project の集計を載せます。
        if (request.includeProject) {
            message << " / project " << projectStats.copiedFiles << "件 (" << FormatMiB(projectStats.copiedBytes) << ")"
                << " / project除外 " << projectStats.skippedFiles << "件・" << projectStats.skippedDirectories << "フォルダ";
        }

        // ZIPを作成した場合は圧縮済みファイルのサイズも表示します。
        if (request.createZip) {
            message << " / ZIP " << std::fixed << std::setprecision(1)
                    << static_cast<double>(zipBytes) / 1000000.0 << " MB（内容検証済み）";
        }

        // 片付けだけが保留なら、完成品が使えることと次回に片付けることを一緒に表示する。
        if (!removedBackup) {
            message << " / 旧版の退避分は次回作成時に片付け";
        }
        const auto completedRuntime = destination / runtimeRelative;
        // 画像を縮小したときは、従来の集計と別に変更した寸法・容量の記録を開けるようにする。
        if (resizeRequested) {
            message << " / PNG縮小 " << resizedFiles << "件";
            return makeResult(true, message.str(), PathToUtf8(completedRuntime / "texture_resize_report.json"));
        }
        return makeResult(true, message.str(), excludeUnusedResources
            ? PathToUtf8(completedRuntime / "runtime_resource_report.json") : "");
    } catch (const std::exception& e) {
        return makeResult(false, "作成中に例外が発生しました: " + DescribePackageError(e));
    }
}

} // namespace engine
