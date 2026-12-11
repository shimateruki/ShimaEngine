#include "TerrainRoadMesh.h"

#include <DirectXTex.h>
#include <wincodec.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <locale>
#include <vector>

namespace engine {

namespace terrainRoadMesh {
namespace {

constexpr char kModelFolder[] = "Generated/TerrainRoads";
constexpr char kSandStrip[] = "Resources/3DModel/Generated/TerrainRoads/road_sand.dds";
constexpr wchar_t kSandSource[] = L"Resources/3DModel/Stages/tutorial_intro_island/coastal_shore.png";
constexpr float kCellSize = 0.65f;       // 地面を調べる格子の最大間隔。
constexpr float kDepthOffset = 0.02f;    // 地面と深度値が重ならないよう、法線方向へ浮かせる距離。
constexpr float kCenterHeightGap = 0.35f; // 格子の四隅と中心で許容する高低差。
constexpr float kOpaqueUv = 0.24f;      // 画像の左右端から不透明な砂に到達するUV。
constexpr std::size_t kMaximumRows = 2048;
constexpr std::size_t kMaximumVertices = 65536;

struct Row {
    engine::Vector3 point;   // 道中心のワールド座標。
    engine::Vector3 tangent; // 道沿いのXZ単位ベクトル。
    float length;            // 始点からの距離。丸い始端は負の値になる。
    float widthFactor;       // 丸い端部で断面を縮める割合。
};

struct Column {
    float offset; // 中心線からの符号付き横幅。
    float u;      // 端を透明にする砂画像の横座標。
};

struct Vertex {
    engine::Vector3 point;
    engine::Vector3 normal;
    engine::Vector2 uv;
};

using Project = std::function<std::optional<engine::RayResult>(const engine::Vector3&)>;

bool IsFinite(const engine::Vector3& point) {
    return std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z);
}

float HorizontalLength(const engine::Vector3& value) {
    return std::hypot(value.x, value.z);
}

engine::Vector3 HorizontalDirection(const engine::Vector3& a, const engine::Vector3& b) {
    const auto offset = b - a;
    const float length = HorizontalLength(offset);
    return length > 0.0001f ? engine::Vector3{offset.x / length, 0.0f, offset.z / length}
                            : engine::Vector3{};
}

// すべての格子を同じ上限間隔で調べられるよう、曲線の各線分を細分する。
std::vector<engine::Vector3> Resample(std::span<const engine::Vector3> points) {
    std::vector<engine::Vector3> result;
    result.push_back(points.front());
    for (std::size_t index = 1; index < points.size(); ++index) {
        const engine::Vector3 previous = result.back();
        const auto offset = points[index] - previous;
        const float length = HorizontalLength(offset);

        // 水平方向が同じ点は、幅を左右に広げる向きを作れないため除く。
        if (length <= 0.001f) continue;
        // 広すぎる道を途中まで生成せず、行数の上限を越える前に呼び出し元へ知らせる。
        if (length > kCellSize * static_cast<float>(kMaximumRows - result.size())) return {};
        const auto count = static_cast<std::size_t>(std::ceil(length / kCellSize));
        for (std::size_t step = 1; step <= count; ++step) {
            result.push_back(previous + offset * (static_cast<float>(step) / static_cast<float>(count)));
        }
    }
    return result;
}

// 曲線方向に直交する断面を作り、始終端には同じ半径の丸い部分を足す。
std::vector<Row> BuildRows(const std::vector<engine::Vector3>& points, float radius) {
    const engine::Vector3 frontDirection = HorizontalDirection(points[0], points[1]);
    const engine::Vector3 backDirection = HorizontalDirection(points[points.size() - 2], points.back());
    const auto capSteps = static_cast<std::size_t>(std::ceil(radius / kCellSize));
    std::vector<Row> rows;
    rows.reserve(points.size() + capSteps * 2);

    // 端の最後はごく細い断面で閉じ、幅0による退化した面を避ける。
    const auto capWidth = [](float fraction) {
        return std::sqrt((std::max)(0.0004f, 1.0f - fraction * fraction));
    };
    for (std::size_t step = capSteps; step > 0; --step) {
        const float fraction = static_cast<float>(step) / static_cast<float>(capSteps);
        const float distance = -radius * fraction;
        rows.push_back({points.front() + frontDirection * distance, frontDirection, distance, capWidth(fraction)});
    }

    // 前後の点の差で接線を求め、ひとつ前の断面との距離をUVに累積する。
    float length = 0.0f;
    for (std::size_t index = 0; index < points.size(); ++index) {
        const auto previous = index == 0 ? 0 : index - 1;
        const auto next = (std::min)(index + 1, points.size() - 1);
        engine::Vector3 tangent = HorizontalDirection(points[previous], points[next]);
        // 折り返しで接線が相殺される点では、次の線分の方向を利用する。
        if (HorizontalLength(tangent) <= 0.0001f) tangent = HorizontalDirection(points[index], points[next]);
        length += HorizontalLength(points[index] - points[previous]);
        rows.push_back({points[index], tangent, length, 1.0f});
    }

    // 末尾側も同じ幅の半円とし、道を避ける距離と広がりの基準を揃える。
    for (std::size_t step = 1; step <= capSteps; ++step) {
        const float fraction = static_cast<float>(step) / static_cast<float>(capSteps);
        const float distance = radius * fraction;
        rows.push_back({points.back() + backDirection * distance, backDirection, length + distance, capWidth(fraction)});
    }
    return rows;
}

// 見えている道幅とぼかし幅を、それぞれ画像の不透明な中央と透明へ向かう左右端に割り当てる。
std::vector<Column> BuildColumns(float halfWidth, float feather) {
    std::vector<Column> columns;
    const auto band = [&columns](float left, float right, float startU, float endU) {
        const auto count = static_cast<std::size_t>(std::ceil((right - left) / kCellSize));
        // 幅0の帯を追加すると頂点が重複するため、隣接帯の端だけを利用する。
        if (count == 0) return;
        for (std::size_t index = columns.empty() ? 0 : 1; index <= count; ++index) {
            const float t = static_cast<float>(index) / static_cast<float>(count);
            columns.push_back({std::lerp(left, right, t), std::lerp(startU, endU, t)});
        }
    };
    constexpr float kTextureInset = 0.001f;
    band(-halfWidth - feather, -halfWidth, kTextureInset, kOpaqueUv);
    band(-halfWidth, halfWidth, kOpaqueUv, 1.0f - kOpaqueUv);
    band(halfWidth, halfWidth + feather, 1.0f - kOpaqueUv, 1.0f - kTextureInset);
    return columns;
}

// 地形に届く頂点だけを短い深度差で地面から浮かせる。急な側壁には道を貼らない。
std::optional<Vertex> ProjectVertex(const Project& project, const engine::Vector3& sample, engine::Vector2 uv) {
    const auto hit = project(sample);
    // 地形外や裏面の頂点を補間すると崖をまたぐため、この頂点を未配置にする。
    if (!hit || !hit->isHit || !IsFinite(hit->point) || !IsFinite(hit->normal) || hit->normal.y < 0.25f) return std::nullopt;
    const float length = std::hypot(hit->normal.x, hit->normal.y, hit->normal.z);
    const engine::Vector3 normal = hit->normal * (1.0f / length);
    return Vertex{hit->point + normal * kDepthOffset, normal, uv};
}

// 元の砂画像の模様を残したまま、道端の左右へ向けてαを下げる共用画像を一度だけ登録する。
bool SaveSandStrip(std::string_view id, std::string& error) {
    const std::filesystem::path destination(kSandStrip);
    std::error_code ec;
    const bool exists = std::filesystem::is_regular_file(destination, ec);
    // 確定済みの道との参照を共有するため、最初に保存した画像は再利用する。
    if (exists) return true;

    // WICの取り込み形式が違っていても、RGBAのチャンネル順を揃えて処理する。
    DirectX::ScratchImage source;
    const auto flags = static_cast<DirectX::WIC_FLAGS>(DirectX::WIC_FLAGS_FORCE_RGB | DirectX::WIC_FLAGS_IGNORE_SRGB);
    if (FAILED(DirectX::LoadFromWICFile(kSandSource, flags, nullptr, source))) {
        error = "砂の元画像を読み込めません。";
        return false;
    }
    DirectX::ScratchImage rgba;
    const DirectX::Image* image = source.GetImage(0, 0, 0);
    // ピクセルを取得できなければアルファを準備できないため中止する。
    if (!image) {
        error = "砂画像のピクセルを取得できません。";
        return false;
    }
    // 元からRGBA8の場合はDirectXTexが同形式への変換を受け付けないため、そのまま使用する。
    if (image->format != DXGI_FORMAT_R8G8B8A8_UNORM) {
        // 共用画像を変換できなければファイルを公開せずに失敗を返す。
        if (FAILED(DirectX::Convert(*image, DXGI_FORMAT_R8G8B8A8_UNORM, DirectX::TEX_FILTER_DEFAULT, 0.5f, rgba))) {
            error = "砂画像をRGBAに変換できません。";
            return false;
        }
        image = rgba.GetImage(0, 0, 0);
    }
    // 変換後の先頭画像を取得できなければ、生成途中の画像を使わない。
    if (!image) {
        error = "砂画像をRGBAに変換できません。";
        return false;
    }

    // 両端のアルファを滑らかに落とし、V軸の繰り返しで境界が目立たない周期の揺らぎを重ねる。
    for (std::size_t y = 0; y < image->height; ++y) {
        auto* row = image->pixels + y * image->rowPitch;
        const float phase = (static_cast<float>(y) + 0.5f) / static_cast<float>(image->height) * 6.28318530718f;
        const float variation = 0.24f * std::sin(phase * 5.0f) + 0.19f * std::sin(phase * 13.0f);
        for (std::size_t x = 0; x < image->width; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(image->width);
            const float edge = std::clamp((std::min)(u, 1.0f - u) / kOpaqueUv, 0.0f, 1.0f);
            const float t = std::clamp(edge + edge * (1.0f - edge) * variation, 0.0f, 1.0f);
            row[x * 4 + 3] = static_cast<std::uint8_t>(std::lround(t * t * (3.0f - 2.0f * t) * 255.0f));
        }
    }

    // 初回の確定時からアルファ付きの全ミップを読めるよう、描画で使うDDSをここで生成する。
    DirectX::ScratchImage mips;
    if (FAILED(DirectX::GenerateMipMaps(*image, DirectX::TEX_FILTER_SRGB, 0, mips))) {
        error = "道の砂画像のミップを生成できません。";
        return false;
    }

    // DDSを書き切ってから公開する。別の道が先に共用画像を作った場合もその資産を使う。
    auto temporary = destination;
    temporary += std::string(".") + std::string(id) + ".tmp";
    const HRESULT saved = DirectX::SaveToDDSFile(mips.GetImages(), mips.GetImageCount(), mips.GetMetadata(),
        DirectX::DDS_FLAGS_NONE, temporary.c_str());
    // 不完全な一時画像は公開せずに片付ける。
    if (FAILED(saved)) {
        std::filesystem::remove(temporary, ec);
        error = "道の砂画像を保存できません。";
        return false;
    }
    std::filesystem::rename(temporary, destination, ec);
    // 同じ名前の共用画像を他の処理が登録済みなら、その画像を上書きしない。
    if (ec) {
        std::filesystem::remove(temporary, ec);
        if (std::filesystem::is_regular_file(destination, ec)) return true;
        error = "道の砂画像を登録できません。";
        return false;
    }
    return true;
}

// 頂点、UV、法線を同一のインデックスで書き、読み込み時の左手系変換と向きを揃える。
bool WriteObj(const std::filesystem::path& file, std::span<const Vertex> vertices,
    std::span<const std::array<std::size_t, 3>> faces, const engine::Vector3& origin) {
    std::ofstream output(file, std::ios::binary | std::ios::trunc);
    // 保存先が書けない場合は、書き込み済みと見なさない。
    if (!output) return false;
    output.imbue(std::locale::classic());
    output << std::fixed << std::setprecision(7) << "o TerrainRoad\n";
    for (const auto& vertex : vertices) {
        const auto local = vertex.point - origin;
        output << "v " << local.x << ' ' << local.y << ' ' << -local.z << '\n';
    }
    for (const auto& vertex : vertices) output << "vt " << vertex.uv.x << ' ' << 1.0f - vertex.uv.y << '\n';
    for (const auto& vertex : vertices) output << "vn " << vertex.normal.x << ' ' << vertex.normal.y << ' ' << -vertex.normal.z << '\n';
    for (const auto& face : faces) {
        output << "f";
        for (const std::size_t index : {face[0], face[2], face[1]}) {
            const auto objIndex = index + 1;
            output << ' ' << objIndex << '/' << objIndex << '/' << objIndex;
        }
        output << '\n';
    }
    output.close();
    return !output.fail();
}

} // namespace

std::optional<BakedRoad> Bake(std::span<const engine::Vector3> samples, float halfWidth, float feather,
    const std::function<std::optional<engine::RayResult>(const engine::Vector3&)>& project,
    std::string_view stableId, std::string& error) {
    // 不足した制御点や無効なファイル名を受け取った場合は、生成先に手を付けずに中止する。
    error.clear();
    const bool validId = !stableId.empty() && stableId.size() <= 80 &&
        std::all_of(stableId.begin(), stableId.end(), [](char c) {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '-';
        });
    if (!project || !validId || samples.size() < 2 || samples.size() > kMaximumRows ||
        !std::all_of(samples.begin(), samples.end(), IsFinite) || !std::isfinite(halfWidth) ||
        !std::isfinite(feather) || halfWidth < 0.1f || feather < 0.0f || halfWidth + feather > 32.0f) {
        error = "道の座標、幅、または生成先が無効です。";
        return std::nullopt;
    }

    // 道の長さに合わせて格子を作り、投影する点数に上限を設ける。
    const auto points = Resample(samples);
    if (points.size() < 2) {
        error = "道の点が重なっているか、一区画の長さの上限を超えています。";
        return std::nullopt;
    }
    const auto rows = BuildRows(points, halfWidth + feather);
    const auto columns = BuildColumns(halfWidth, feather);
    if (rows.size() * columns.size() > kMaximumVertices) {
        error = "道が長すぎるか広すぎます。一区画を短くして作成してください。";
        return std::nullopt;
    }

    // 有効な格子点だけを頂点へ変換し、どの点が投影できたかを索引に保持する。
    const engine::Vector3 origin = points.front();
    constexpr auto kMissing = static_cast<std::size_t>(-1);
    std::vector<std::size_t> grid(rows.size() * columns.size(), kMissing);
    std::vector<Vertex> vertices;
    std::vector<std::array<std::size_t, 3>> faces;
    vertices.reserve(grid.size() * 2);
    for (std::size_t y = 0; y < rows.size(); ++y) {
        const Row& row = rows[y];
        const engine::Vector3 lateral{-row.tangent.z, 0.0f, row.tangent.x};
        for (std::size_t x = 0; x < columns.size(); ++x) {
            const Column& column = columns[x];
            const auto vertex = ProjectVertex(project, row.point + lateral * (row.widthFactor * column.offset),
                {column.u, row.length / 5.0f});
            // 地形に届かない格子点を後段で除外できるよう、索引を未設定にする。
            if (!vertex) continue;
            grid[y * columns.size() + x] = vertices.size();
            vertices.push_back(*vertex);
        }
    }

    // 四隅と中心が同じ連続した地面にある区画だけ三角形にし、端・穴・段差をまたがないようにする。
    for (std::size_t y = 1; y < rows.size(); ++y) {
        for (std::size_t x = 1; x < columns.size(); ++x) {
            const std::array corner{
                grid[(y - 1) * columns.size() + x - 1], grid[y * columns.size() + x - 1],
                grid[y * columns.size() + x], grid[(y - 1) * columns.size() + x]
            };
            // 一つでも地形に接地しない区画は描かない。
            if (std::find(corner.begin(), corner.end(), kMissing) != corner.end()) continue;
            engine::Vector3 center{};
            engine::Vector2 centerUv{};
            for (const auto index : corner) {
                center += vertices[index].point * 0.25f;
                centerUv.x += vertices[index].uv.x * 0.25f;
                centerUv.y += vertices[index].uv.y * 0.25f;
            }
            const auto vertex = ProjectVertex(project, center, centerUv);
            // 角だけが別々の床に乗る場合を中央の高さで弾き、崖を覆う橋状の面を作らない。
            if (!vertex || std::abs(vertex->point.y - center.y) > kCenterHeightGap) continue;

            const std::size_t centerIndex = vertices.size();
            for (std::size_t side = 0; side < corner.size(); ++side) {
                const auto a = corner[side];
                const auto b = corner[(side + 1) % corner.size()];
                const auto normal = engine::Math::Cross(vertices[b].point - vertices[a].point, vertex->point - vertices[a].point);
                // 折り返しで潰れた三角形やきわめて狭い端の面は除く。
                if (std::abs(normal.y) < 0.00001f) continue;
                faces.push_back(normal.y > 0.0f ? std::array{a, b, centerIndex} : std::array{b, a, centerIndex});
            }
            vertices.push_back(*vertex);
        }
    }
    // 有効な面がない場合は地面を選び直せるよう、画像もモデルも生成しない。
    if (faces.empty()) {
        error = "地面に沿う道を作れませんでした。地形の上に道を引いてください。";
        return std::nullopt;
    }

    // ユニークなモデル名を採用し、既存の道やUndoが参照中のモデルを上書きしない。
    const std::string modelName = std::string(kModelFolder) + "/road_" + std::string(stableId) + ".obj";
    const std::filesystem::path destination = std::filesystem::path("Resources/3DModel") / modelName;
    std::error_code ec;
    std::filesystem::create_directories(destination.parent_path(), ec);
    if (ec) {
        error = "道のモデルの生成先を用意できません。";
        return std::nullopt;
    }
    const bool occupied = std::filesystem::exists(destination, ec);
    // 同じ名前の旧モデルがあれば、そのモデルと編集履歴を守って処理を止める。
    if (ec || occupied) {
        error = "道のモデルの生成先を用意できません。";
        return std::nullopt;
    }
    auto temporary = destination;
    temporary += ".tmp";
    // OBJと画像の準備が揃うまでは、シーンから参照するモデル名を公開しない。
    if (!WriteObj(temporary, vertices, faces, origin) || !SaveSandStrip(stableId, error)) {
        std::filesystem::remove(temporary, ec);
        if (error.empty()) error = "道のモデルを保存できません。";
        return std::nullopt;
    }
    std::filesystem::rename(temporary, destination, ec);
    // 公開に失敗しても既存資産には触れず、今回の一時ファイルだけを取り除く。
    if (ec) {
        std::filesystem::remove(temporary, ec);
        error = "道のモデルを登録できません。";
        return std::nullopt;
    }
    return BakedRoad{modelName, kSandStrip, origin};
}

} // namespace terrainRoadMesh

} // namespace engine
