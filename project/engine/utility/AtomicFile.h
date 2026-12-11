#pragma once

#include <filesystem>
#include <functional>
#include <string_view>

namespace engine {

// 一時ファイルへの出力と同一ディレクトリ内の置換を担当する。保存形式や復旧候補は呼び出し元が決める。
namespace atomicFile {

// destinationの親は呼び出し元で用意する。直前の条件確認がfalseまたは失敗した場合は既存ファイルを保持する。
bool Write(const std::filesystem::path& destination, std::string_view bytes,
           const std::function<bool()>& canReplace = {});

} // namespace atomicFile

} // namespace engine
