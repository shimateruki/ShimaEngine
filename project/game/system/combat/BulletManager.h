#pragma once
#include "engine/graphics/3d/material/MaterialType.h"
#include "game/actor/bullet/Bullet.h"
#include <list>
#include <memory>
#include <string>

// 前方宣言
namespace engine { class Object3DCommon; }
namespace engine { class CollisionManager; }

// 弾の描画と追跡・着弾演出をまとめて指定します。衝突半径と寿命は Fire() の引数です。
struct BulletVisualConfig {
    std::string debugLabel; // 攻撃の構成名。生成元の弾部品をプレビューで識別します。
    bool previewOnly = false;
    const engine::Object3D* previewOwner = nullptr; // プレビュー生成元の借用参照。終了時にその所有者の弾だけを回収するための識別子。

    bool collisionRadiusIsWorld = false; // 新しい弾部品では表示スケールと判定半径を独立させます。
    float explosionRadius = 0.0f; // 0なら爆発範囲を付けない。正値は爆風判定の半径。

    engine::MaterialType materialType = engine::MaterialType::kStandard;
    engine::BlendMode blendMode = engine::BlendMode::kNormal;
    engine::Vector4 color = engine::colors::kWhite;
    float emissive = 1.0f;
    float visualScale = 1.0f;

    float waveSpeed = 2.0f;
    float waveHeight = 0.5f;
    float waveFrequency = 1.5f;

    float effectType = 0.0f;
    float effectScale = 1.0f;
    float effectSoftness = 0.55f;
    float effectIntensity = 1.0f;
    float billboardScale = 0.55f;

    std::string texturePath = "";

    std::string trailPreset = "";
    std::string trailSecondaryPreset = "";

    std::string impactPreset = "";
    std::string impactSecondaryPreset = "";
    std::string impactDebrisPreset = "";
    std::string impactDebrisSecondaryPreset = "";
    float impactDebrisScale = 1.0f;
    bool impactOnExpiry = false;
    bool destroyOnSolidCastHit = false; // 通常の衝突通知に加え、移動経路の遮蔽物Castでも弾を終了させる。

    // 炎をまとわせる弾の専用プリセット。弾の半径に合わせて粒子を拡大します。
    std::string burningPreset = "";

    float trailInterval = 0.05f; // 軌跡粒子を出す間隔（秒）。
    float trailSpeedScale = 1.0f;
    bool trailReverseDirection = false;

    bool impactDirected = true;

    // マグマ噴出弾の液面クリップ、専用の伸縮と影の扱いを有効にします。
    bool magmaHopperPresentation = false;
};

/// <summary>
/// ゲーム中の弾の生成、更新、描画を管理します。
/// </summary>
// 関連：Bulletを所有し、本編とEditorのプレビュー弾を分けて更新・描画する。
// 主な入口：Initialize / Update / Clear / Finalize
class BulletManager {
  public:
    static BulletManager* GetInstance();

    /// <summary>
    /// 描画と衝突管理への参照を受け取る。どちらも所有しない。
    /// </summary>
    void Initialize(engine::Object3DCommon* common, engine::CollisionManager* colManager);

    /// <summary>
    /// 終了処理
    /// </summary>
    void Finalize();

    // リプレイ分岐など、時間軸を切り替える際に残存弾を安全に破棄します。
    void Clear();
    // 編集を止めた砲台の弾だけ消し、他の砲台やゲーム用の弾を保ちます。
    void ClearPreviewForOwner(const engine::Object3D* owner);

    /// <summary>
    /// 全ての弾を更新し、死亡した弾を衝突管理から解除して破棄する。
    /// </summary>
    void Update(float deltaTime);
#ifdef USE_IMGUI
    // 停止中の Editor では、無害なプレビュー弾だけを実時間で進めます。
    void UpdatePreview(float deltaTime);
    bool HasPreviewBullets() const;
#ifdef USE_IMGUI
    // 元の再生状態を退避し、確認用の生成物だけを更新・破棄する。
    void BeginEditorSession();
    void EndEditorSession();
#endif

#endif

    /// <summary>
    /// 全ての弾を描画
    /// </summary>
    void Draw(ID3D12Resource* pointLightResource, ID3D12Resource* spotLightResource);

    bool HasSpecialMaterialBullets() const;

    // 深度や画面コピーが揃った段階で特殊マテリアル弾だけ描く。
    void DrawSpecial(uint32_t depthSrvHandle, uint32_t grabSrvHandle);

    /// <summary>
    /// 指定した当たり判定と演出を持つ弾を生成し、衝突管理へ登録します。
    /// </summary>
    /// <param name="radius">ワールド座標での衝突半径</param>
    /// <param name="life">弾の寿命（秒）</param>
    /// <param name="gravity">下向きの加速度。負値は 0 に補正します。</param>
    /// <param name="attr">弾自身の衝突属性。</param>
    /// <param name="mask">衝突対象にする属性マスク。</param>
    void Fire(const engine::Vector3& pos, const engine::Vector3& vel, uint32_t attr, uint32_t mask,
              const std::string& model = "Primitives/sphere", float radius = 0.2f, float life = 120,
              const BulletVisualConfig& visualConfig = {}, float damage = 1.0f,
              const StatusEffectApplication& statusEffect = {}, DamageType damageType = DamageType::kPhysical,
              float gravity = 0.0f);

    const std::list<std::unique_ptr<Bullet>>& GetBullets() const { return bullets_; }

  private:
    BulletManager() = default;

    ~BulletManager() = default;

    BulletManager(const BulletManager&) = delete;

    BulletManager& operator=(const BulletManager&) = delete;

    std::list<std::unique_ptr<Bullet>> bullets_;
#ifdef USE_IMGUI
    bool editorSession_ = false;
    decltype(bullets_) savedEditorBullets_;
#endif

    engine::Object3DCommon* common_ = nullptr;
    engine::CollisionManager* colManager_ = nullptr;
};
