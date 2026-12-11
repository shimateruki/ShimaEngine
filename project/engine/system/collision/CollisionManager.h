#pragma once
#include "Object3D.h"
#include <cstdint>
#include <functional>
#include <list>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace engine {

/// <summary>空間分割グリッドの整数座標です。</summary>
// 関連：CollisionManager（この型を使う機能の本体）
struct Vector3i {
    std::int32_t x, y, z;
};

/// <summary>順序を統一したオブジェクトペアをハッシュ化します。</summary>
// 関連：CollisionManager（この型を使う機能の本体）
struct PairHash {
    std::size_t operator()(const std::pair<engine::Object3D*, engine::Object3D*>& p) const {
        auto hashA = std::hash<engine::Object3D*>{}(p.first);
        auto hashB = std::hash<engine::Object3D*>{}(p.second);
        // ハッシュの合成はペアの並び順に依存するため、キーにする前に同じ順序へ揃えておく。
        return hashA ^ (hashB << 1);
    }
};

/// <summary>レイキャストで最初に見つかった衝突情報です。</summary>
// 関連：CollisionManager（この型を使う機能の本体）
struct RaycastHit {
    bool isHit = false;            // 衝突したか。
    engine::Object3D* hitObject = nullptr; // 衝突したオブジェクト。
    engine::Vector3 hitPoint;              // 衝突座標。
    float distance = 0.0f;         // レイ始点からの距離。
    engine::Vector3 normal;                // 衝突面の法線。
};

/// <summary>Physics Query の対象レイヤーや除外条件を指定します。</summary>
// クエリ専用の絞り込み条件。Object同士の接触通知用マスクを書き換える設定ではない。
// 関連：CollisionManager（この型を使う機能の本体）
struct PhysicsQueryFilter {
    uint32_t mask = 0xFFFFFFFFu;
    engine::Object3D* ignoredObject = nullptr;
    bool ignoreDescendants = true;
    bool includeTriggers = false;
    bool includeDisabled = false;
    bool refineSphereCastHit = false; // 高速弾など、最初の接触位置を細かく求める場合に指定する。
    // 用途固有の除外はこのクエリだけに適用し、接触判定や他のクエリへ波及させない。
    std::function<bool(const engine::Object3D*)> acceptsObject;
    // 球の接触結果だけを選別します。未指定なら従来どおり全接触を採用します。
    // SphereCastの各サンプルと接触位置の絞り込みにも同じ条件を適用します。
    std::function<bool(const engine::Object3D*, const CollisionInfo&)> acceptsSphereContact;
};

/// <summary>Overlap Query の対象と、押し戻し情報です。</summary>
// 関連：CollisionManager（この型を使う機能の本体）
struct PhysicsOverlapHit {
    engine::Object3D* object = nullptr;
    CollisionInfo collision;
};

// 担当：登録Objectの接触を判定して通知し、レイ・重なり照会を提供する。
// 関連：Object3D（接触通知先）、Collider（形状判定）、PhysicsQueryFilter（照会条件）
// 主な入口：AddObject / Update / RemoveObject / ClearObjects
class CollisionManager {
public:
    /// <summary>エンジンで共有する衝突管理インスタンスを取得します。</summary>
    static CollisionManager* GetInstance();
#ifdef USE_IMGUI
    // 既存の検索条件へ一時条件を重ね、終了時に元の条件へ戻せるよう交換する。
    std::function<bool(const engine::Object3D*)> ExchangeEditorQueryFilter(
        std::function<bool(const engine::Object3D*)> filter) {
        editorQueryFilter_.swap(filter); return filter;
    }
#endif

    /// <summary>空間グリッドを使って登録オブジェクトの接触を更新します。</summary>
    void Update();

    /// <summary>オブジェクトを衝突管理対象から外します。</summary>
    void RemoveObject(engine::Object3D* object);

    /// <summary>オブジェクトを衝突管理対象へ追加します。</summary>
    /// <remarks>所有権は受け取らない。破棄前に RemoveObject で登録を解除する。</remarks>
    void AddObject(engine::Object3D* object);

    /// <summary>登録オブジェクトと接触状態をすべてクリアします。</summary>
    void ClearObjects();

    /// <summary>静的オブジェクトが変化したことを通知し、次回の再構築を予約します。</summary>
    void MarkStaticGridDirty() { needsStaticGridRebuild_ = true; }

    /// <summary>空間グリッドのセル幅を設定し、静的グリッドを再構築対象にします。</summary>
    /// <param name="size">正の有限値で指定するセル幅。無効値は無視します。</param>
    void SetGridSize(float size);

    /// <summary>指定レイヤーマスクの対象へレイを飛ばし、最初の衝突を返します。</summary>
    RaycastHit Raycast(const engine::Vector3& start, const engine::Vector3& direction,
        float maxDistance, uint32_t mask = 0xFFFFFFFF);

    /// <summary>Trigger や除外対象も指定して、レイの最初の衝突を返します。</summary>
    RaycastHit Raycast(const engine::Vector3& start, const engine::Vector3& direction,
        float maxDistance, const PhysicsQueryFilter& filter);

    /// <summary>球と重なる対象の押し戻し情報を取得します。</summary>
    std::vector<PhysicsOverlapHit> OverlapSphere(
        const engine::Vector3& center, float radius,
        const PhysicsQueryFilter& filter = PhysicsQueryFilter{}) const;

    /// <summary>Aabb と重なる対象の押し戻し情報を取得します。</summary>
    std::vector<PhysicsOverlapHit> OverlapAabb(
        const Aabb& bounds,
        const PhysicsQueryFilter& filter = PhysicsQueryFilter{}) const;

    /// <summary>カプセルと重なる対象の押し戻し情報を取得します。</summary>
    /// <remarks>線分上に並べた球で近似する。同一 Object の結果は重複を除いて返す。</remarks>
    std::vector<PhysicsOverlapHit> OverlapCapsule(
        const engine::Vector3& pointA, const engine::Vector3& pointB, float radius,
        const PhysicsQueryFilter& filter = PhysicsQueryFilter{}) const;

    /// <summary>球を一定間隔で移動させ、最初に重なったサンプル位置の衝突を返します。</summary>
    /// <remarks>連続時間の厳密な接触時刻ではない。刻みは半径に依存し、薄い形状等には近似誤差がある。</remarks>
    RaycastHit SphereCast(
        const engine::Vector3& start, float radius, const engine::Vector3& direction, float maxDistance,
        const PhysicsQueryFilter& filter = PhysicsQueryFilter{}) const;

    // 呼出元が絞った候補だけを渡す球掃引。借用参照はこの呼び出し中だけ使います。
    // 候補順は同じ深さの命中優先順位になります。空なら未命中を返します。
    RaycastHit SphereCastFromCandidates(
        const engine::Vector3& start, float radius, const engine::Vector3& direction, float maxDistance,
        std::span<engine::Object3D* const> candidates, const PhysicsQueryFilter& filter) const;

    /// <summary>カプセルの近似 Overlap を一定間隔で評価し、最初のヒットを返します。</summary>
    /// <remarks>球の列による形状近似と移動の離散化を使う。方向は内部で正規化する。</remarks>
    RaycastHit CapsuleCast(
        const engine::Vector3& pointA, const engine::Vector3& pointB, float radius,
        const engine::Vector3& direction, float maxDistance,
        const PhysicsQueryFilter& filter = PhysicsQueryFilter{}) const;

    /// <summary>登録中のオブジェクト一覧を取得します。</summary>
    // 登録中の借用一覧。Add/Remove/Clearで変化し、列挙中に登録内容を変更しない。
    const std::list<engine::Object3D*>& GetObjects() const { return objects_; }

private:
#ifdef USE_IMGUI
    std::function<bool(const engine::Object3D*)> editorQueryFilter_;
#endif
    CollisionManager() = default;

    ~CollisionManager() = default;

    CollisionManager(const CollisionManager&) = delete;

    CollisionManager& operator=(const CollisionManager&) = delete;

    // セル幅と静的オブジェクト用の再構築フラグは同時に更新します。
    float gridSize_ = 5.0f;

    // ワールド座標とグリッド座標の変換に使用します。
    int64_t GetGridId(const engine::Vector3& pos);

    // ワールド座標を整数のセル座標へ、またセル座標を格納用IDへ変換します。
    Vector3i GetGridIndices(const engine::Vector3& pos);

    int64_t GetGridIdFromIndices(std::int32_t x, std::int32_t y, std::int32_t z);

    // 2 つの Collider を調べ、当フレームの接触ペアへ登録します。
    void CheckCollisionPair(engine::Object3D* objA, engine::Object3D* objB);

    // 前フレームとの差から Enter、Stay、Exit を通知します。
    void DispatchContactEvents();

    // 各 Query で共通のレイヤー・親子・Trigger 条件を評価します。
    bool PassesQueryFilter(engine::Object3D* object, const PhysicsQueryFilter& filter) const;

    // レイキャストのオーバーロードから共通処理へ合流します。
    RaycastHit RaycastInternal(
        const engine::Vector3& start, const engine::Vector3& direction, float maxDistance,
        const PhysicsQueryFilter& filter, bool excludePlayerHierarchy) const;

    // 候補を共有し、通常の全体検索と候補指定で同じ接触・接触位置の計算を行います。
    RaycastHit SphereCastInternal(
        const engine::Vector3& start, float radius, const engine::Vector3& direction, float maxDistance,
        const PhysicsQueryFilter& filter, const std::span<engine::Object3D* const>* searchObjects) const;

    // centerはワールド中心、radiusはワールド単位の半径です。
    // 1回のCast内で絞った候補を再利用します。nullptrなら登録順に全対象を調べます。
    std::vector<PhysicsOverlapHit> OverlapSphereCandidates(
        const engine::Vector3& center, float radius, const PhysicsQueryFilter& filter,
        const std::vector<engine::Object3D*>* candidates) const;

    // 静的オブジェクトをセルへ登録し直します。
    void BuildStaticGrid();

    std::unordered_map<int64_t, std::list<engine::Object3D*>> staticGrid_;
    bool needsStaticGridRebuild_ = true;

private:
    // 動的な衝突ペアの候補と、前・現在フレームの接触状態を分けて保持します。
    std::list<engine::Object3D*> objects_;
    std::unordered_map<int64_t, std::list<engine::Object3D*>> grid_;
    std::unordered_set<std::pair<engine::Object3D*, engine::Object3D*>, PairHash> checkedPairs_;

    /// <summary>前後フレームで比較する接触情報とTrigger種別。</summary>
    // 関連：CollisionManager（この型を使う機能の本体）
    struct ContactState {
        CollisionInfo firstInfo;
        bool isTrigger = false;
    };

    std::unordered_map<std::pair<engine::Object3D*, engine::Object3D*>, ContactState, PairHash> previousContacts_;
    std::unordered_map<std::pair<engine::Object3D*, engine::Object3D*>, ContactState, PairHash> currentContacts_;
};

} // namespace engine
