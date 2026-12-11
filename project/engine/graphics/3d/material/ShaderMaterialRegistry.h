#pragma once

#include "json.hpp"
#include "MaterialRenderPolicy.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace engine {

// 担当：通常3D描画へ追加するPixel ShaderのIDと定義をJSONから管理する。
// 関連：Object3DCommon（パイプライン）、MeshRenderer（材質指定）
// 主な入口：Instance / Find / Reload / Generation
// 通常3Dと同じ入力で描けるPixel Shaderのみ対象。専用資源が必要な材質は特殊描画経路を使う。
class ShaderMaterialRegistry final {
public:
    // 不透明な通常3D描画へ追加する材質の保存ID、表示名、Pixel Shaderパス。
    // 関連：ShaderMaterialRegistry（この型を使う機能の本体）
    struct Definition {
        std::string id;
        std::string displayName;
        std::string pixelShader;
    };

    // 通常材質の追加定義を管理する共有台帳を返す。
    static ShaderMaterialRegistry& Instance() {
        static ShaderMaterialRegistry sInstance;
        return sInstance;
    }

    // 初回にJSON一覧を読む。未登録なら nullptr、返す定義は Reload まで有効な借用参照。
    const Definition* Find(const std::string& id) {
        EnsureLoaded();
        const auto it = definitions_.find(id);
        return it == definitions_.end() ? nullptr : &it->second;
    }

    // ID順の値コピーを返す。一覧を呼び出し側で保持しても内部定義の寿命に依存しない。
    std::vector<Definition> List() {
        EnsureLoaded();
        std::vector<Definition> result;
        for (const auto& [id, definition] : definitions_)
            result.push_back(definition);
        return result;
    }

    // 直近の読込で拒否した形式・パス・重複IDの診断。Reload 後は再取得する。
    const std::vector<std::string>& Errors() {
        EnsureLoaded();
        return errors_;
    }

    // 登録済み一覧と診断を破棄してJSONを読み直す。GPUのPSO生成は呼び出し側が担当する。
    void Reload() {
        loaded_ = false;
        EnsureLoaded();
    }

    // 再読込ごとに増える世代番号。呼び出し側はキャッシュ更新の判定に使う。
    std::uint64_t Generation() {
        EnsureLoaded();
        return generation_;
    }

private:
    // 未読込の場合だけ材質定義を読み込む。
    void EnsureLoaded() {
        // 初回または明示的な再読込でだけ走査し、毎フレームのファイル探索を避ける。
        if (loaded_)
            return;
        loaded_ = true;
        ++generation_;
        definitions_.clear();
        errors_.clear();
        namespace fs = std::filesystem;
        const fs::path root = "Resources/json/shader_materials";
        std::error_code ec;
        // 材質の定義フォルダーを見つけられない場合は、空の一覧のまま終了する。
        if (!fs::exists(root, ec))
            return;
        for (fs::recursive_directory_iterator it(root, ec), end; it != end && !ec; it.increment(ec)) {
            // 通常ファイルかつJSONだけを材質定義として読み込む。
            if (!it->is_regular_file() || it->path().extension() != ".json")
                continue;
            try {
                std::ifstream file(it->path());
                nlohmann::json data = nlohmann::json::parse(file);
                // 既存の描画入力で扱える形式と不透明パスだけを受け付ける。
                if (data.value("assetType", "") != "ShaderMaterial" || data.value("version", 0) != 1 ||
                    data.value("renderPass", "") != "opaque") {
                    errors_.push_back(it->path().generic_string() + ": 未対応の形式・描画パス");
                    continue;
                }
                Definition value{data.at("id").get<std::string>(), data.value("displayName", ""),
                                 data.at("pixelShader").get<std::string>()};
                const fs::path shader = fs::path(std::u8string(value.pixelShader.begin(), value.pixelShader.end())).lexically_normal();
                const std::string shaderName = shader.generic_string();
                std::error_code shaderError;
                // 予約IDと絶対パス・範囲外参照を拒否し、実在するシェーダーファイルだけ登録する。
                if (value.id.empty() || materialRenderPolicy::Find(value.id) != nullptr ||
                    shader.is_absolute() || shaderName.rfind("Resources/shader/", 0) != 0 ||
                    shaderName.find("..") != std::string::npos || shader.extension() != ".hlsl" ||
                    !fs::is_regular_file(shader, shaderError)) {
                    errors_.push_back(it->path().generic_string() + ": IDまたはPixel Shaderのパスが不正");
                    continue;
                }
                value.pixelShader = shaderName;
                // 表示名を省略した材質は、Editorで識別できるよう保存IDを表示にも使う。
                if (value.displayName.empty())
                    value.displayName = value.id;
                // 同じIDを複数読んだ場合、すでに登録した定義を残して後から読んだファイルを診断に記録します。
                if (!definitions_.emplace(value.id, value).second)
                    errors_.push_back(it->path().generic_string() + ": 材質IDが重複: " + value.id);
            } catch (const std::exception& error) {
                errors_.push_back(it->path().generic_string() + ": " + error.what());
            }
        }
        // ディレクトリの走査が最後まで進まなかった場合は、その理由を診断に残す。
        if (ec)
            errors_.push_back(root.generic_string() + ": 一覧の読み込みに失敗: " + ec.message());
    }

    bool loaded_ = false;
    std::uint64_t generation_ = 0;
    std::map<std::string, Definition> definitions_;
    std::vector<std::string> errors_;
};

} // namespace engine
