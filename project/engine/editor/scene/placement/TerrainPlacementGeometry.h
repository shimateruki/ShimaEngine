#pragma once

#include <cstdint>
#include "engine/utility/math/Math.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <numbers>
#include <optional>
#include <random>
#include <span>
#include <vector>

namespace engine {

// 配置エディターの道と散布範囲をワールド座標で計算する。地面の選択と投影は呼出側が担当する。
// 主な入口は SampleRoad / SampleScatter。描画、シーン変更、保存は行わない。
namespace terrainPlacementGeometry {

struct ScatterPoint {
    engine::Vector3 position{}; // 選択した地面へ投影済みのワールド位置。
    bool secondary = false;     // 第2候補のプリセットを使う場合はtrue。
    float yaw = 0.0f;           // Y軸回りの角度。ラジアン。
};

namespace detail {

inline constexpr float kRoadStep = 0.8f;
inline constexpr std::size_t kRoadSampleLimit = 4096;
inline constexpr std::int32_t kScatterLimit = 200;

inline bool IsFinite(const engine::Vector3& point) {
    return std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z);
}

inline double DistanceSquaredXZ(const engine::Vector3& a, const engine::Vector3& b) {
    const double x = static_cast<double>(a.x) - b.x;
    const double z = static_cast<double>(a.z) - b.z;
    return x * x + z * z;
}

// XZ平面で線分への距離を求める。長さがほぼ0の辺は端点への距離として扱う。
inline double SegmentDistanceSquaredXZ(const engine::Vector3& point,
    const engine::Vector3& a, const engine::Vector3& b) {
    const double x = static_cast<double>(b.x) - a.x;
    const double z = static_cast<double>(b.z) - a.z;
    const double px = static_cast<double>(point.x) - a.x;
    const double pz = static_cast<double>(point.z) - a.z;
    const double lengthSquared = x * x + z * z;
    const double t = lengthSquared > 1.0e-12 ? std::clamp((px * x + pz * z) / lengthSquared, 0.0, 1.0) : 0.0;
    const double ex = px - x * t;
    const double ez = pz - z * t;
    return ex * ex + ez * ez;
}

inline double ClosedBoundaryDistanceSquaredXZ(const engine::Vector3& point,
    std::span<const engine::Vector3> boundary) {
    double best = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0, previous = boundary.size() - 1; i < boundary.size(); previous = i++) {
        best = (std::min)(best, SegmentDistanceSquaredXZ(point, boundary[previous], boundary[i]));
    }
    return best;
}

// 交差数の奇偶で判定する。境界付近の判定は呼出側で距離を使う。
inline bool IsInsidePolygonXZ(const engine::Vector3& point, std::span<const engine::Vector3> area) {
    bool inside = false;
    for (std::size_t i = 0, previous = area.size() - 1; i < area.size(); previous = i++) {
        const auto& a = area[previous];
        const auto& b = area[i];

        // 水平辺と同じ側の辺を除き、頂点を横切る際の二重カウントを避ける。
        if ((a.z > point.z) != (b.z > point.z)) {
            const double u = (static_cast<double>(point.z) - a.z) / (static_cast<double>(b.z) - a.z);
            const double cutX = std::lerp(static_cast<double>(a.x), static_cast<double>(b.x), u);
            inside ^= static_cast<double>(point.x) < cutX;
        }
    }
    return inside;
}

inline bool IsValidArea(std::span<const engine::Vector3> area) {
    // 距離を測る辺を持たない入力や非有限値を除く。
    if (area.size() < 3 || !std::ranges::all_of(area, IsFinite)) {
        return false;
    }

    // 原点から遠い地形にも使えるよう、先頭頂点からの変位で面積を計算する。
    const auto& origin = area.front();
    double doubleArea = 0.0;
    for (std::size_t i = 1; i + 1 < area.size(); ++i) {
        const double ax = static_cast<double>(area[i].x) - origin.x;
        const double az = static_cast<double>(area[i].z) - origin.z;
        const double bx = static_cast<double>(area[i + 1].x) - origin.x;
        const double bz = static_cast<double>(area[i + 1].z) - origin.z;
        doubleArea += ax * bz - az * bx;
    }
    return std::abs(doubleArea) > 1.0e-6;
}

inline double RoadDistanceSquaredXZ(const engine::Vector3& point, std::span<const engine::Vector3> road) {
    double best = std::numeric_limits<double>::infinity();
    for (std::size_t i = 1; i < road.size(); ++i) {
        best = (std::min)(best, SegmentDistanceSquaredXZ(point, road[i - 1], road[i]));
    }
    return best;
}

// XZ間隔の平方根を節点の間隔にすることで、間隔の異なる制御点でも曲線の折り返しを抑える。
inline engine::Vector3 CatmullRomTangent(const engine::Vector3& a, const engine::Vector3& b,
    const engine::Vector3& c, double interval) {
    const auto previous = std::sqrt(std::sqrt(DistanceSquaredXZ(a, b)));
    const auto next = std::sqrt(std::sqrt(DistanceSquaredXZ(b, c)));
    const auto component = [&](float av, float bv, float cv) {
        return static_cast<float>(interval * (
            (static_cast<double>(bv) - av) / previous -
            (static_cast<double>(cv) - av) / (previous + next) +
            (static_cast<double>(cv) - bv) / next));
    };
    return { component(a.x, b.x, c.x), component(a.y, b.y, c.y), component(a.z, b.z, c.z) };
}

inline engine::Vector3 Midpoint(const engine::Vector3& a, const engine::Vector3& b) {
    return { std::lerp(a.x, b.x, 0.5f), std::lerp(a.y, b.y, 0.5f), std::lerp(a.z, b.z, 0.5f) };
}

// 制御多角形の長さを上界に使い、端点だけでは拾えない強い曲がりも細かく近似する。
inline bool AppendBezierSamples(const engine::Vector3& a, const engine::Vector3& b,
    const engine::Vector3& c, const engine::Vector3& d, std::int32_t depth, std::vector<engine::Vector3>& out) {
    // 不正座標や上限超過を途中結果として渡すと、道の途中までが保存されるため全体を失敗させる。
    if (out.size() >= kRoadSampleLimit || !IsFinite(a) || !IsFinite(b) || !IsFinite(c) || !IsFinite(d)) {
        return false;
    }

    const double lengthBound = std::sqrt(DistanceSquaredXZ(a, b)) +
        std::sqrt(DistanceSquaredXZ(b, c)) + std::sqrt(DistanceSquaredXZ(c, d));
    // 十分短ければ末端を採用する。浮動小数点の丸めで重なったサンプルは加えない。
    if (lengthBound <= kRoadStep) {
        if (DistanceSquaredXZ(out.back(), d) > 1.0e-10) {
            out.push_back(d);
        }
        return true;
    }

    // 大きすぎる入力などで分割が終わらない場合は、深さを制限する。
    if (depth >= 20) {
        return false;
    }

    // De Casteljauの中点で前半と後半を作り、始点側から順に並べる。
    const auto ab = Midpoint(a, b);
    const auto bc = Midpoint(b, c);
    const auto cd = Midpoint(c, d);
    const auto abc = Midpoint(ab, bc);
    const auto bcd = Midpoint(bc, cd);
    const auto middle = Midpoint(abc, bcd);
    return AppendBezierSamples(a, ab, abc, middle, depth + 1, out) &&
        AppendBezierSamples(middle, bcd, cd, d, depth + 1, out);
}

// 標準ライブラリの分布実装には依存せず、同じシードの出力を [0, 1) に変換する。
inline float NextUnit(std::mt19937& generator) {
    constexpr float kScale = 1.0f / 16777216.0f;
    return static_cast<float>(generator() >> 8) * kScale;
}

} // namespace detail

// ワールド座標の制御点列を、XZで隣同士が約0.8m以下のサンプル列へ変換する。
// 点数不足、非有限入力、または生成上限を超える道路では空配列を返す。
inline std::vector<engine::Vector3> SampleRoad(std::span<const engine::Vector3> points) {
    std::vector<engine::Vector3> knots;
    knots.reserve((std::min)(points.size(), detail::kRoadSampleLimit));
    for (const auto& point : points) {
        // 不正な点を無視して別の場所を結ばない。近接した連続点だけを間引く。
        if (!detail::IsFinite(point) || knots.size() >= detail::kRoadSampleLimit) {
            return {};
        }
        if (knots.empty() || detail::DistanceSquaredXZ(knots.back(), point) > 1.0e-6) {
            knots.push_back(point);
        }
    }

    // XZで異なる点が2つ揃うまでは道の区間が存在しない。
    if (knots.size() < 2) {
        return {};
    }

    std::vector<engine::Vector3> samples;
    samples.push_back(knots.front());
    for (std::size_t i = 0; i + 1 < knots.size(); ++i) {
        const auto& start = knots[i];
        const auto& end = knots[i + 1];
        const engine::Vector3 chord = { end.x - start.x, end.y - start.y, end.z - start.z };
        const double interval = std::sqrt(std::sqrt(detail::DistanceSquaredXZ(start, end)));

        // 両端だけは隣の区間がないので、現在の区間の勾配を接線に使う。
        const auto startTangent = i == 0 ? chord : detail::CatmullRomTangent(knots[i - 1], start, end, interval);
        const auto endTangent = i + 2 == knots.size() ? chord : detail::CatmullRomTangent(start, end, knots[i + 2], interval);
        const engine::Vector3 b = {
            start.x + startTangent.x / 3.0f, start.y + startTangent.y / 3.0f, start.z + startTangent.z / 3.0f };
        const engine::Vector3 c = {
            end.x - endTangent.x / 3.0f, end.y - endTangent.y / 3.0f, end.z - endTangent.z / 3.0f };

        // 曲線を描画用と配置除外用の両方で使える同じ折れ線へ変換する。
        if (!detail::AppendBezierSamples(start, b, c, end, 0, samples)) {
            return {};
        }
    }
    return samples;
}

// XZで道路までの距離をmで返す。有効な区間がない場合は無限大を返す。
inline float DistanceToRoadXZ(const engine::Vector3& point, std::span<const engine::Vector3> road) {
    // 不正な座標を道の近くと判定しない。
    if (!detail::IsFinite(point) || !std::ranges::all_of(road, detail::IsFinite)) {
        return std::numeric_limits<float>::infinity();
    }
    return static_cast<float>(std::sqrt(detail::RoadDistanceSquaredXZ(point, road)));
}

// 有効な多角形に含まれるかをXZだけで判定する。辺上も含む。
inline bool IsInsideAreaXZ(const engine::Vector3& point, std::span<const engine::Vector3> area) {
    return detail::IsFinite(point) && detail::IsValidArea(area) &&
        (detail::IsInsidePolygonXZ(point, area) || detail::ClosedBoundaryDistanceSquaredXZ(point, area) <= 1.0e-12);
}

// 半幅＋ぼかし幅(m)とプリセット半径を用いて道と範囲の端を空ける。
// projectは候補を対象地面へ落とし、接地できない場所ではnulloptを返す。
// spacingは中心間の最小距離(m)、secondaryRateは第2プリセットを選ぶ比較値(0～1)。
inline std::vector<ScatterPoint> SampleScatter(std::span<const engine::Vector3> area,
    std::span<const engine::Vector3> road, float roadOuterWidth, std::uint32_t seed, std::int32_t targetCount,
    float spacing, float primaryRadius, float secondaryRadius, float secondaryRate,
    const std::function<std::optional<engine::Vector3>(const engine::Vector3&)>& project) {
    // 無効な範囲や投影先では候補を作らない。道路の制御点が未指定なら除外帯なしで使える。
    if (!project || !detail::IsValidArea(area) || !std::ranges::all_of(road, detail::IsFinite) ||
        !std::isfinite(roadOuterWidth) || !std::isfinite(spacing) || !std::isfinite(primaryRadius) ||
        !std::isfinite(secondaryRadius) || !std::isfinite(secondaryRate) || targetCount <= 0) {
        return {};
    }

    // 多角形を囲む矩形で候補を作り、必要な点数まで範囲内の安全な位置を採用する。
    float minX = area.front().x, maxX = minX;
    float minZ = area.front().z, maxZ = minZ;
    double sumY = 0.0;
    for (const auto& point : area) {
        minX = (std::min)(minX, point.x);
        maxX = (std::max)(maxX, point.x);
        minZ = (std::min)(minZ, point.z);
        maxZ = (std::max)(maxZ, point.z);
        sumY += point.y;
    }
    const float referenceY = static_cast<float>(sumY / area.size());
    const float pathMargin = (std::max)(0.0f, roadOuterWidth);
    spacing = (std::max)(0.0f, spacing);
    primaryRadius = (std::max)(0.0f, primaryRadius);
    secondaryRadius = (std::max)(0.0f, secondaryRadius);
    secondaryRate = std::clamp(secondaryRate, 0.0f, 1.0f);
    const std::int32_t count = (std::min)(targetCount, detail::kScatterLimit);
    const std::int32_t attempts = (std::max)(512, count * 48);
    std::mt19937 generator(seed);
    std::vector<ScatterPoint> result;
    result.reserve(count);

    const auto canPlace = [&](const engine::Vector3& point, float radius) {
        const double edgeDistance = static_cast<double>(radius);
        const double roadDistance = static_cast<double>(pathMargin) + radius;
        // 候補中心とモデルの半径が、範囲と道路帯の両方に収まることを確認する。
        if (!detail::IsInsidePolygonXZ(point, area) ||
            detail::ClosedBoundaryDistanceSquaredXZ(point, area) < edgeDistance * edgeDistance ||
            detail::RoadDistanceSquaredXZ(point, road) < roadDistance * roadDistance) {
            return false;
        }

        // 最小間隔に加え、半径の異なるプリセット同士の重なりも防ぐ。
        return std::ranges::none_of(result, [&](const ScatterPoint& other) {
            const float otherRadius = other.secondary ? secondaryRadius : primaryRadius;
            const double minimum = (std::max)(static_cast<double>(spacing), static_cast<double>(radius) + otherRadius);
            return detail::DistanceSquaredXZ(point, other.position) < minimum * minimum;
        });
    };

    for (std::int32_t attempt = 0; attempt < attempts && result.size() < static_cast<std::size_t>(count); ++attempt) {
        // 棄却する候補についても同じ個数の乱数を読み、再試行や描画の順番から乱数を独立させる。
        const float x = std::lerp(minX, maxX, detail::NextUnit(generator));
        const float z = std::lerp(minZ, maxZ, detail::NextUnit(generator));
        const bool secondary = detail::NextUnit(generator) < secondaryRate;
        const float yaw = 2.0f * std::numbers::pi_v<float> * detail::NextUnit(generator);
        const engine::Vector3 candidate = { x, referenceY, z };
        const float radius = secondary ? secondaryRadius : primaryRadius;

        // 面への投影は高価なので、平面上で棄却できる候補には実行しない。
        if (!canPlace(candidate, radius)) {
            continue;
        }

        const auto hit = project(candidate);
        // 地面から外れた候補や非有限な結果は保存しない。
        if (!hit || !detail::IsFinite(*hit)) {
            continue;
        }

        // 面の投影がXZも変えた場合は、移動した後の位置について余白と間隔を確認する。
        if ((hit->x != candidate.x || hit->z != candidate.z) && !canPlace(*hit, radius)) {
            continue;
        }
        result.push_back({ *hit, secondary, yaw });
    }
    return result;
}

} // namespace terrainPlacementGeometry

} // namespace engine
