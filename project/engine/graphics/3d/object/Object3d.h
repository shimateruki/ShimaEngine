#pragma once
#include "engine/graphics/3d/material/MaterialType.h"
#include <type_traits>
#include <utility>
#include "engine/utility/math/Math.h"
#include "Object3DCommon.h"
#include "Model.h"
#include <functional>
#include <wrl.h>
#include <cstdint>
#include <string>
#include <memory>
#include <optional>
#include "Event.h"
#include <vector>
#include <string_view>
#include <unordered_map>
#include "Transform.h" 
#include "json.hpp"
#include "Collider.h"
#include "GameplayLinkComponent.h"
#include "MeshEffectComponent.h"
#include "MeshRenderer.h" 
#include "ParticleEmitterComponent.h"
#include "PathMoverComponent.h"
#include "NavAgentComponent.h"
#include "engine/graphics/3d/camera/SceneCameraSettings.h"
#include "engine/animation/AnimatorController.h"
#include "engine/animation/BodyAnimationClip.h"
#include "engine/system/collision/CollisionEvent.h"

using json = nlohmann::json;

namespace engine { class GhostRecorder; }
namespace engine { class SceneManager; }
namespace engine { class Camera; }
#include "GpuParticleEmitter.h"
namespace engine { class EffectObject3D; }

namespace engine {

// 3Dオブジェクトの姿勢・階層・フレーム更新と、シーン保存やComponent連携を管理する。
// Transformで姿勢を計算し、MeshRendererに描画、Colliderに形状判定を委ねる。配置先はBaseScene。
// 主な入口：Initialize / Update / Draw / ExportToJson / ImportFromJson
class Object3D {
public:
    /// <summary>遮蔽物の視界確保。自動は従来動作、透過は装飾の個別許可、維持は攻撃予告などに使う。</summary>
    enum class CameraOcclusionMode { kAutomatic = 0, kFade = 1, kKeepVisible = 2 };

    // DecalSettingsは、通常のObject3dを地面・壁へ沿う永続/一時Decalとして扱う設定です。
    struct DecalSettings {
        // sizeは投影面上の全幅と全高をワールド単位で指定する。
        bool enabled = false;
        engine::Vector2 size = { 2.0f, 2.0f };
        // 投影面と重なって表示がちらつくのを避けるため、面の法線側へずらす距離。
        float depthOffset = 0.012f;
        // 寿命は秒。0では永続表示し、正なら指定秒数に達したとき非表示にする。
        float lifetime = 0.0f;
        // フェードイン・アウトの長さは秒。
        float fadeIn = 0.0f;
        float fadeOut = 0.35f;
        // 寿命終了時にシーンから削除する一時デカールの場合はtrue。
        bool transient = false;
    };

    /// 既存機能をComponentとして公開するための軽量な型情報です。
    /// 実データはObject3Dに保持し、EditorPropertyRegistryが内蔵Componentの編集可否を確認するのに使う。
    struct BuiltInComponentInfo {
        std::string_view typeId;
        std::string_view displayName;
        bool isPresent = false;
        bool removable = false;
    };

    static constexpr std::string_view kTransformComponentType = "Transform";
    static constexpr std::string_view kMeshRendererComponentType = "MeshRenderer";
    static constexpr std::string_view kColliderComponentType = "Collider";
    static constexpr std::string_view kParticleEmitterComponentType = ParticleEmitterComponent::kTypeId;
    static constexpr std::string_view kMeshEffectComponentType = MeshEffectComponent::kTypeId;
    static constexpr std::string_view kPathMoverComponentType = PathMoverComponent::kTypeId;
    static constexpr std::string_view kGameplayLinkComponentType = GameplayLinkComponent::kTypeId;
    static constexpr std::string_view kNavAgentComponentType = NavAgentComponent::kTypeId;

    // 互換性維持のためエイリアスを作成
    using TransformationMatrix = engine::MeshRenderer::TransformationMatrix;
    using DirectionalLight = engine::MeshRenderer::DirectionalLight;
    using CameraForGpu = engine::MeshRenderer::CameraForGpu;
    using Material = engine::MeshRenderer::MaterialData;
    using MaterialState = engine::MeshRenderer::MaterialState;
    using PortalClipSettings = engine::MeshRenderer::PortalClipSettings;

    // キャラクターやギミックの設定と現在値を保持する。所有するObject3Dや派生クラスから参照する。
    struct EntityParameter {
        float hp = 100.0f;
        float maxHp = 100.0f;
        float attackPower = 1.0f;

        // 速度はワールド単位毎秒、重力は毎秒の速度変化量。
        float speed = 1.0f;
        float gravity = 50.0f;
        float maxFallSpeed = 60.0f;
        float jumpPower = 10.0f;

        bool morphLimited = true;
        // コピー能力が制限付きの場合の持続秒数。
        float morphDuration = 5.0f;

        std::string enemyType = "";
        std::string gimmickType = "";
        std::string itemType = "";

        float healAmount = 1.0f;

        float interval = 3.0f;
        std::int32_t maxCount = 5;

        float detectionRange = 20.0f;
        float projectileLifetime = 2.0f; // 砲弾が消えるまでの時間（秒）。

        float shakeDuration = 1.0f;
        float fallDuration = 2.0f;

        std::int32_t colorType = 0; // 0は青、1は赤。
        std::int32_t switchMode = 0; // 0は押下維持、1は切替、2は時間指定。
        std::int32_t actionMode = 0; // 0は出現、1～3はY・X・Z移動、4は有効化、5は無効化、6は王冠落下。

        std::string targetScene = "SELECT";
        std::string cinematicPath; // 配置Objectから再生する演出JSON

        float moveAmount = 10.0f;
        float moveSpeed = 6.0f;
        float ringWaveSpeed = 1.0f; // リング攻撃の拡大速度倍率。配置ごとに調整する。
        bool startActive = false;
        bool returnOnOff = true;
        bool editorPreviewFiring = true; // 砲台の編集画面だけで弾道を確認します。

        // CharacterMotorの掃引・接地設定。坂の角度は度、段差・床探索・余白はワールド単位。
        bool motorContinuousCollision = false;
        bool motorSnapToGround = false;
        float motorMaxSlopeDegrees = 45.573f;
        float motorStepHeight = 0.0f;
        float motorGroundProbeDistance = 0.18f;
        float motorSkinWidth = 0.025f;

        std::int32_t volumeMode = 0; // 0は汎用イベント、1は復活地点、2は落下死、3は演出、4はBGM、5は環境。
        std::string volumePayload = "";
        bool volumeTriggerOnce = true;
        bool volumeTriggerOnExit = false;
        // 再受付までの待ちと演出の補間は秒。
        float volumeRearmDelay = 0.0f;
        float volumeBlendDuration = 0.75f;

        std::string copyMemoryTypeA = "FireSlime";
        std::string copyMemoryTypeB = "ThunderSlime";
        std::string copyMemoryTypeC = "WindSlime";
        std::string copyMemoryTypeD; // 空欄なら従来の3台構成を維持します。

        // 記憶台の受付半径と浮遊幅はワールド単位。
        float copyMemoryActivationRadius = 0.9f;
        float copyMemoryEssenceScale = 1.0f;
        float copyMemoryHoverAmount = 0.10f;
        float copyMemoryGlow = 0.45f;
        bool copyMemoryUnlimitedDuration = true;

        EntityParameter() = default;
    };

    // デバッグリプレイで1フレーム分の実行状態を保持します。
    // シーン保存用JSONとは分離し、実行中だけ変化するHPやアニメーション時刻も扱います。
    struct ReplayState {
        engine::Vector3 scale = { 1.0f, 1.0f, 1.0f };
        engine::Vector3 rotation = engine::Vector3::kZero;
        engine::Vector3 translation = engine::Vector3::kZero;
        engine::Quaternion quaternion = { 0.0f, 0.0f, 0.0f, 1.0f };
        bool quaternionMaster = true;

        bool visible = true;
        bool dead = false;
        bool collecting = false;
        // 取得演出とモデルアニメーションの経過は秒。
        float collectTimer = 0.0f;
        float animationTime = 0.0f;
        std::string animationName;
        bool animationLoop = true;
        std::string animatorControllerPath;
        AnimatorControllerRuntime::Snapshot animatorSnapshot;

        bool hasParameter = false;
        EntityParameter parameter;
        uint32_t collisionAttribute = 0;
        uint32_t collisionMask = 0;

        std::string modelName;
        std::string texturePath;
        engine::MaterialType materialType = engine::MaterialType::kStandard;
        engine::Vector4 color = engine::colors::kWhite;
        float emissive = 1.0f;
        float vegetationBrightness = 0.0f; // 0で従来どおりの植生描画。

        // 実体Componentの有無と実行状態も巻き戻し対象にします。
        // ParticleEmitterComponentには発生間隔タイマーも含まれます。
        std::optional<ParticleEmitterComponent> particleEmitterComponent;
        std::optional<MeshEffectComponent> meshEffectComponent;
        std::optional<PathMoverComponent> pathMoverComponent;
        std::optional<GameplayLinkComponent> gameplayLinkComponent;
        std::optional<NavAgentComponent> navAgentComponent;

        bool replayRemoved = false;
        json custom = json::object();
    };

    /// Prefab Asset内の元Objectと、Scene上のInstanceを結び付ける情報です。
    struct PrefabInstanceInfo {
        std::string assetId;
        std::string prefabName;
        std::string instanceId;
        std::string sourceObjectId;
        bool isRoot = false;

        /// <summary>Prefab Asset、配置Instance、元ObjectのIDがそろっているか返す。</summary>
        bool IsLinked() const {
            return !assetId.empty() && !instanceId.empty() && !sourceObjectId.empty();
        }
    };

    using ColliderConfig = engine::ColliderConfig;

public:
    /// <summary>描画や衝突の実行基盤をInitializeで受け取る前の状態を作る。</summary>
    Object3D();

    /// <summary>所有する描画・衝突コンポーネントを破棄する。</summary>
    virtual ~Object3D();

    /// <summary>描画共通機能を受け取り、オブジェクトの実行用コンポーネントを初期化する。</summary>
    virtual void Initialize(engine::Object3DCommon* common);

    /// <summary>1フレーム分のアニメーション、移動、付随効果を更新する。</summary>
    // deltaTimeは秒。派生クラスの操作はそれぞれの更新から呼ぶ。
    virtual void Update(float deltaTime);

    /// <summary>派生クラスが固定刻みの物理・ゲーム処理を行う拡張点。基底では何もしない。</summary>
    virtual void FixedUpdate(float fixedDeltaTime) { (void)fixedDeltaTime; }

    /// <summary>ステータス管理からタイプ共通スケールを反映する。</summary>
    /// <remarks>伸縮アニメーションを持つ派生クラスは基準スケールも更新すること。</remarks>
    virtual void ApplyManagedScale(const engine::Vector3& scale) { SetScale(scale); }

    /// <summary>このオブジェクトに接続されたパーティクルの状態を更新する。</summary>
    void UpdateParticle();

    /// <summary>有効な描画コンポーネントで通常の3Dモデルを描画する。</summary>
    virtual void Draw(ID3D12Resource* pointLightResource, ID3D12Resource* spotLightResource);

    /// <summary>通常描画定数を上書きせず、指定カメラのプレビューに描画する。</summary>
    virtual void DrawForCamera(engine::Camera* camera, ID3D12Resource* pointLightResource, ID3D12Resource* spotLightResource, std::int32_t previewBufferIndex = 0);

    /// <summary>指定カメラのプレビューに特殊マテリアルを描画する。</summary>
    virtual void DrawSpecialMaterialForCamera(engine::Camera* camera, uint32_t depthSrvHandle, uint32_t grabSrvHandle, std::int32_t previewBufferIndex = 0);

    /// <summary>現在の材質に対応する特殊描画を、深度と画面色を使う描画区間で行う。</summary>
    void DrawSpecialMaterial(uint32_t depthSrvHandle, uint32_t grabSrvHandle);

    /// <summary>このオブジェクトの影マップ用形状を描画する。</summary>
    void DrawShadow();

    /// <summary>複数オブジェクトの影描画に共通するGPU状態を設定する。</summary>
    void SetShadowCommonState();

    /// <summary>設定済みの影描画状態で、このオブジェクトの形状だけを描画する。</summary>
    void DrawShadowOnly();

    /// <summary>シーン深度を参照してローカルフォグを描画する。</summary>
    void DrawLocalFog(uint32_t depthSrvHandle);

    /// <summary>ローカルフォグのGPUパラメータを編集用に取得する。</summary>
    engine::MeshRenderer::LocalFogData* GetLocalFogData();

    /// <summary>基底型の実体を複製する。派生型は実体の型に対応する実装を用意する。</summary>
    virtual std::unique_ptr<Object3D> Clone() const;

    /// <summary>Scene保存・Prefab・Undoで共通利用する永続GUIDを新規発行する。</summary>
    /// <remarks>Replay ID、Prefab内のSource ID、ゲームイベントIDとは別の識別子。</remarks>
    static std::string GeneratePersistentGuid();

    /// <summary>永続GUIDが想定する形式か確認する。</summary>
    static bool IsPersistentGuidValid(std::string_view guid);

    /// <summary>未設定なら永続GUIDを生成し、現在の値を返す。</summary>
    const std::string& EnsurePersistentGuid();

    /// <summary>現在の永続GUIDを返す。未設定なら空文字列。</summary>
    const std::string& GetPersistentGuid() const { return persistentGuid_; }

    /// <summary>検証済みGUIDを設定する。形式が不正ならfalse。</summary>
    bool SetPersistentGuid(const std::string& guid);

    /// <summary>永続GUIDを新しく発行し直す。</summary>
    void RegeneratePersistentGuid();

    /// <summary>内蔵コンポーネントの型と現在の有無を一覧にする。</summary>
    std::vector<BuiltInComponentInfo> GetBuiltInComponentInfos() const;

    /// <summary>指定型の内蔵コンポーネントがあるか調べる。</summary>
    bool HasBuiltInComponent(std::string_view typeId) const;

    /// <summary>登録された型IDと実体が揃う内蔵Componentを借用する。見つからなければnullptr。</summary>
    void* FindBuiltInComponent(std::string_view typeId);

    /// <summary>指定型の内蔵コンポーネントを読み取り専用で探す。</summary>
    const void* FindBuiltInComponent(std::string_view typeId) const;

    /// <summary>未発行ならReplay用の安定IDを割り当てて返す。</summary>
    uint64_t EnsureReplayId();

    /// <summary>現在のReplay用IDを返す。未発行なら0。</summary>
    uint64_t GetReplayId() const { return replayId_; }

    /// <summary>巻き戻しに必要な実行状態を記録する。</summary>
    ReplayState CaptureReplayState() const;

    /// <summary>記録済みの実行状態を復元する。</summary>
    void RestoreReplayState(const ReplayState& state);

    /// <summary>通常の記録対象に含まれないフレームでも、このObjectを保持する設定を変更する。</summary>
    void SetReplayRetained(bool retained) { replayRetained_ = retained; }

    bool IsReplayRetained() const { return replayRetained_; }

    /// <summary>Replay上の削除状態を変更する。シーンの所有権は維持する。</summary>
    void SetReplayRemoved(bool removed) { replayRemoved_ = removed; }

    bool IsReplayRemoved() const { return replayRemoved_; }

    // トランスフォーム
    /// <summary>ローカルの拡縮、回転、移動から変換行列を更新する。</summary>
    void UpdateLocalMatrix();

    /// <summary>親階層を含むワールド行列を更新する。</summary>
    /// <param name="refreshRenderer">falseなら描画定数の反映を後の一括更新まで遅らせる。</param>
    void UpdateWorldMatrix(bool refreshRenderer = true);

    /// <summary>現在のカメラに合わせて描画定数だけを更新する。</summary>
    void RefreshRenderCameraData();

    /// <summary>ローカル姿勢と計算済み行列を読み取り専用で返す。</summary>
    const Transform* GetTransform() { return &transform_; }

    const Transform& GetTransform() const { return transform_; }

    /// <summary>現在のワールド行列から位置を取り出す。</summary>
    engine::Vector3 GetWorldPosition() const {
        return {
            transform_.matWorld.m[3][0],
            transform_.matWorld.m[3][1],
            transform_.matWorld.m[3][2],
        };
    }

    /// <summary>最後に計算した親階層込みのワールド行列を返す。</summary>
    const engine::Matrix4x4& GetWorldMatrix() const { return transform_.matWorld; }

    /// <summary>ローカル空間での拡縮値を返す。</summary>
    const engine::Vector3& GetScale() const { return transform_.scale; }

    /// <summary>ローカル空間のオイラー角をラジアンで返す。</summary>
    const engine::Vector3& GetRotation() const { return transform_.rotate; }

    /// <summary>ローカル空間での移動量を返す。</summary>
    const engine::Vector3& GetTranslate() const { return transform_.translate; }

    /// <summary>ローカル空間の移動量を設定する。行列への反映は次の更新時に行う。</summary>
    void SetTranslate(const engine::Vector3& translate) { transform_.translate = translate; }

    /// <summary>ローカル移動量のX成分を設定する。</summary>
    void SetTranslateX(float x) { transform_.translate.x = x; }

    /// <summary>ローカル移動量のY成分を設定する。</summary>
    void SetTranslateY(float y) { transform_.translate.y = y; }

    /// <summary>ローカル移動量のZ成分を設定する。</summary>
    void SetTranslateZ(float z) { transform_.translate.z = z; }

    /// <summary>ローカル空間の拡縮値を設定する。</summary>
    void SetScale(const engine::Vector3& scale) { transform_.scale = scale; }

    /// <summary>Euler角を更新し、次の行列更新で実際の回転へ反映する。</summary>
    void SetEulerAngles(const engine::Vector3& rotate) { SetRotation(rotate); }

    /// <summary>Euler角のX成分を変更し、次の行列更新で実際の回転へ反映する。</summary>
    void SetEulerX(float x) { auto rotation = transform_.rotate; rotation.x = x; SetRotation(rotation); }

    /// <summary>Euler角のY成分を変更し、次の行列更新で実際の回転へ反映する。</summary>
    void SetEulerY(float y) { auto rotation = transform_.rotate; rotation.y = y; SetRotation(rotation); }

    /// <summary>Euler角のZ成分を変更し、次の行列更新で実際の回転へ反映する。</summary>
    void SetEulerZ(float z) { auto rotation = transform_.rotate; rotation.z = z; SetRotation(rotation); }

    /// <summary>Quaternionを設定し、次の行列更新で優先する。</summary>
    void SetQuaternion(const engine::Quaternion& quaternion) { transform_.quaternion = quaternion; transform_.isQuaternionMaster = true; }

    /// <summary>行列分解で得たQuaternionとEditor表示用のラジアン角を同時に設定し、Quaternionを優先する。</summary>
    void SetQuaternionWithEulerHint(const engine::Quaternion& quaternion, const engine::Vector3& displayAngles) {
        transform_.rotate = displayAngles;
        SetQuaternion(quaternion);
    }

    /// <summary>falseを指定すると次の行列更新でEuler角からQuaternionを作る。</summary>
    void SetQuaternionMaster(bool isQuaternionMaster) { transform_.isQuaternionMaster = isQuaternionMaster; }

    /// <summary>位置・回転・拡縮を一括設定する。行列と親はコピーしない。</summary>
    void SetLocalTransform(const Transform& transform) {
        transform_.translate = transform.translate;
        transform_.rotate = transform.rotate;
        transform_.scale = transform.scale;
        transform_.quaternion = transform.quaternion;
        transform_.isQuaternionMaster = transform.isQuaternionMaster;
    }

    /// <summary>オブジェクト階層に属さない外部アンカーを親行列として参照する。</summary>
    // アンカーは借用する。この操作は親Objectや子一覧を変えず、次の行列計算で参照するTransformだけを差し替える。
    void SetTransformAnchor(const Transform* anchor) { transform_.parent = anchor; }

    /// <summary>ラジアンのオイラー角を設定し、回転の主表現をオイラー角に切り替える。</summary>
    void SetRotation(const engine::Vector3& rotate) { transform_.rotate = rotate; transform_.isQuaternionMaster = false;
    }

    /// <summary>Euler角のY成分を設定し、回転の主表現をEuler角へ切り替える。</summary>
    void SetRotationY(float y) { transform_.rotate.y = y; transform_.isQuaternionMaster = false;
    }

    /// <summary>親オブジェクトを設定する。keepWorldTransformが真なら現在の世界姿勢を維持する。</summary>
    void SetParent(Object3D* parent, bool keepWorldTransform = false);

    /// <summary>現在の親Objectへの非所有参照を返す。親がなければnullptr。</summary>
    Object3D* GetParent() const { return parent_; }

    // モデルと材質の設定はMeshRendererへ委譲する。描画器の作成前に呼んでも適用されない操作がある。
    /// <summary>描画マテリアルを扱うレンダラーを返す。</summary>
    engine::MeshRenderer* GetMeshRenderer() const { return meshRenderer_.get(); }

    /// <summary>借用モデルを描画対象にし、モデルとColliderが揃えば境界から衝突形状を更新する。</summary>
    void SetModel(engine::Model* model);

    /// <summary>モデル名から描画と衝突形状を設定する。名前が空なら現在のモデルを外す。</summary>
    void SetModel(const std::string& modelName);

    /// <summary>レンダラーに設定されたモデルを借用する。描画器やモデルがなければnullptr。</summary>
    engine::Model* GetModel() const;

    /// <summary>現在のモデル名を返す。</summary>
    std::string GetModelName() const;

    /// <summary>描画対象のメッシュ番号を設定する。-1は全メッシュ。</summary>
    void SetMeshDrawIndex(std::int32_t meshIndex);

    /// <summary>描画対象のメッシュ番号を返す。</summary>
    std::int32_t GetMeshDrawIndex() const;

    /// <summary>特定メッシュだけを描画する設定か返す。</summary>
    bool IsMeshDrawFiltered() const;

    /// <summary>描画マテリアルの色を返す。</summary>
    engine::Vector4 GetColor() const;

    /// <summary>描画マテリアルの色を設定する。</summary>
    void SetColor(const engine::Vector4& color);

    /// <summary>描画時のブレンドモードを設定する。</summary>
    void SetBlendMode(BlendMode blendMode);

    /// <summary>現在のブレンドモードを返す。</summary>
    BlendMode GetBlendMode() const;

    /// <summary>共有Material Instanceを適用し、Scene再読込時も同じAssetへ追従させる。</summary>
    /// <param name="assetPath">適用する材質Assetのパス。</param>
    /// <param name="errorMessage">失敗理由を受け取る任意の出力先。</param>
    /// <returns>材質Assetを読み込み、レンダラーへ適用できた場合はtrue。</returns>
    bool ApplyMaterialInstance(const std::string& assetPath, std::string* errorMessage = nullptr);

    /// <summary>現在のマテリアル設定を共有Material Instanceとして保存する。</summary>
    bool SaveMaterialInstance(const std::string& assetPath, std::string* errorMessage = nullptr);

    /// <summary>共有材質の参照パスを消す。現在の材質の見た目は保持する。</summary>
    void ClearMaterialInstanceLink() { materialInstancePath_.clear(); }

    /// <summary>現在リンクしているMaterial Instance Assetのパスを返す。</summary>
    const std::string& GetMaterialInstancePath() const { return materialInstancePath_; }

    /// <summary>デカールの投影範囲と再生時間を設定する。</summary>
    void SetDecalSettings(const DecalSettings& settings);

    /// <summary>現在のデカール投影・再生設定を返す。</summary>
    const DecalSettings& GetDecalSettings() const { return decalSettings_; }

    /// <summary>設定または互換用クラス名でデカールとして扱うObjectか返す。</summary>
    bool IsDecal() const { return decalSettings_.enabled || className_ == "Decal"; }

    /// <summary>デカールの経過時間を戻して再生し直す。</summary>
    void RestartDecalPlayback();

    /// <summary>デカール再生の経過秒数を返す。</summary>
    float GetDecalElapsedTime() const { return decalElapsedTime_; }

    /// <summary>平行光源の強度を設定する。</summary>
    void SetIntensity(float intensity);

    /// <summary>平行光源の強度を返す。</summary>
    float GetIntensity() const;

    /// <summary>互換用の平行光源データへの非所有参照を返す。</summary>
    DirectionalLight* GetDirectionalLightData();

    /// <summary>描画マテリアルを読み取り専用で取得する。</summary>
    const Material* GetMaterialData() const;
    // 演出用に描画材質を値で退避する。Objectやテクスチャの複製ではない。
    MaterialState CaptureMaterialState() const;
    // 退避した材質を MeshRenderer 経由で戻す。見た目の一時変更の復元に使う。
    void RestoreMaterialState(const MaterialState& state);
    // 形成・消滅演出用のクリップ設定を描画器へ渡す。物理Colliderは変更しない。
    void SetPortalClip(const PortalClipSettings& settings);
    // ポータル用のクリップ演出を無効にする。
    void ClearPortalClip();
    // 特殊材質の演出時計を秒で指定する。通常のObject更新とは独立したシークにも使う。
    void SetMaterialTime(float time);

    /// <summary>特殊マテリアルの種類を設定する。</summary>
    void SetMaterialType(engine::MaterialType type);
    // 描画器を作成済みで通常材質タイプ0の場合のみ、Registryの追加シェーダーIDを設定する。
    void SetShaderMaterialId(const std::string& id);
    // 現在の追加シェーダーIDを取得する。描画器がなければ空文字列。
    std::string GetShaderMaterialId() const;

    /// <summary>鏡面反射の強さを設定する。</summary>
    void SetShininess(float shininess);

    /// <summary>現在のマテリアル種類を返す。</summary>
    engine::MaterialType GetMaterialType() const;

    /// <summary>適用するライティング方式を設定する。</summary>
    void SetSelectedLighting(int32_t type);

    /// <summary>SceneとEditorで使うObject名を設定・取得する。</summary>
    void SetName(const std::string& name) { name_ = name; }

    const std::string& GetName() const { return name_; }

    /// <summary>Prefab Assetの元Objectと配置Instanceを結び付ける情報を取得・設定する。</summary>
    const PrefabInstanceInfo& GetPrefabInstanceInfo() const { return prefabInstanceInfo_; }

    void SetPrefabInstanceInfo(const PrefabInstanceInfo& info) { prefabInstanceInfo_ = info; }

    /// <summary>Prefabとの接続情報をすべて解除する。</summary>
    void ClearPrefabInstanceInfo() { prefabInstanceInfo_ = PrefabInstanceInfo{}; }

    /// <summary>有効なPrefab Instance接続情報があるか返す。</summary>
    bool IsPrefabInstance() const { return prefabInstanceInfo_.IsLinked(); }

    /// <summary>このObjectが所有するColliderへの非所有参照を返す。</summary>
    engine::Collider* GetCollider() const { return collider_.get(); }

    /// <summary>衝突形状と判定設定をまとめて変更する。</summary>
    void SetColliderConfig(const engine::ColliderConfig& config);

    /// <summary>現在の衝突判定設定を返す。</summary>
    const engine::ColliderConfig& GetColliderConfig() const;

    /// <summary>衝突形状の種類を設定する。</summary>
    void SetColliderType(engine::ColliderType type);

    /// <summary>衝突形状の種類を返す。</summary>
    engine::ColliderType GetColliderType() const;

    /// <summary>各軸の衝突寸法を設定する。静的なColliderの場合は衝突グリッドの再構築を予約する。</summary>
    void SetCollisionSize(const engine::Vector3& size);

    /// <summary>衝突形状の大きさを返す。</summary>
    engine::Vector3 GetCollisionSize() const;

    /// <summary>球などの等方的な形状向けに、半径を衝突寸法の全軸へ設定する。</summary>
    void SetCollisionRadius(float radius);

    /// <summary>衝突形状の半径を返す。</summary>
    float GetCollisionRadius() const;

    /// <summary>自身が属する衝突カテゴリのビットを設定する。</summary>
    void SetCollisionAttribute(uint32_t attribute);

    /// <summary>自身が属する衝突カテゴリのビットを返す。</summary>
    uint32_t GetCollisionAttribute() const;

    /// <summary>判定対象となる衝突カテゴリのビットを設定する。</summary>
    void SetCollisionMask(uint32_t mask);

    /// <summary>判定対象となる衝突カテゴリのビットを返す。</summary>
    uint32_t GetCollisionMask() const;

    // 接触通知だけに使う実行時マスクです。保存値とPhysics Queryの条件は変えません。
    virtual uint32_t GetContactCollisionMask() const { return GetCollisionMask(); }


    /// <summary>地形の衝突データをファイルから読み込む。</summary>
    bool LoadTerrainCollisionFromFile(const std::string& path);

    /// <summary>地形の衝突データと参照元パスを設定する。</summary>
    void SetTerrainCollisionData(const engine::TerrainCollisionData& data, const std::string& path = "");

    /// <summary>地形の衝突データを返す。未設定ならnullptr。</summary>
    const engine::TerrainCollisionData* GetTerrainCollisionData() const;

    /// <summary>地形衝突データの参照元パスを設定・取得する。データの読込は行わない。</summary>
    void SetTerrainCollisionPath(const std::string& path) { terrainCollisionPath_ = path; }

    const std::string& GetTerrainCollisionPath() const { return terrainCollisionPath_; }

    /// <summary>描画器がある場合だけ金属度を変更する。取得時に描画器がなければ0。</summary>
    void SetMetallic(float metallic) { if (meshRenderer_) meshRenderer_->SetMetallic(metallic); }

    float GetMetallic() const { return meshRenderer_ ? meshRenderer_->GetMetallic() : 0.0f; }

    /// <summary>描画器がある場合だけ粗さを変更する。取得時に描画器がなければ0.3。</summary>
    void SetRoughness(float roughness) { if (meshRenderer_) meshRenderer_->SetRoughness(roughness); }

    float GetRoughness() const { return meshRenderer_ ? meshRenderer_->GetRoughness() : 0.3f; }

    /// <summary>衝突形状のワールド空間AABBを返す。</summary>
    engine::Aabb GetAabb() const;

    /// <summary>衝突形状のワールド空間OBBを返す。</summary>
    engine::Obb GetObb() const;

    /// <summary>モデルのローカル境界をワールドへ変換したAABB。モデルがなければローカル位置を中心に各軸を±0.5広げた箱。</summary>
    engine::Aabb GetModelWorldAabb() const;

    /// <summary>双方の形状とカテゴリが判定可能な場合に狭域判定を行い、接触結果を返す。</summary>
    engine::CollisionInfo CheckCollision(Object3D* other);

    /// <summary>衝突時に派生クラスの応答を受け取る拡張点。基底では未処理を返す。</summary>
    virtual bool OnCollision(Object3D* other) { (void)other; return false; }

    /// <summary>衝突開始フレームのイベントを派生クラスへ通知する。</summary>
    virtual void OnCollisionEnter(const engine::CollisionEvent& event) { (void)event; }

    /// <summary>衝突継続中のイベントを派生クラスへ通知する。</summary>
    virtual void OnCollisionStay(const engine::CollisionEvent& event) { (void)event; }

    /// <summary>衝突終了フレームのイベントを派生クラスへ通知する。</summary>
    virtual void OnCollisionExit(const engine::CollisionEvent& event) { (void)event; }

    /// <summary>トリガー侵入時のイベントを派生クラスへ通知する。</summary>
    virtual void OnTriggerEnter(const engine::CollisionEvent& event) { (void)event; }

    /// <summary>トリガー内にいる間のイベントを派生クラスへ通知する。</summary>
    virtual void OnTriggerStay(const engine::CollisionEvent& event) { (void)event; }

    /// <summary>トリガー退出時のイベントを派生クラスへ通知する。</summary>
    virtual void OnTriggerExit(const engine::CollisionEvent& event) { (void)event; }

    /// <summary>静的Objectとして扱う設定を取得・変更する。</summary>
    // 静的判定用の分類だけを切り替える。既に登録されている衝突グリッドはこの関数では更新しない。
    void SetStatic(bool isStatic) { isStatic_ = isStatic; }

    bool IsStatic() const { return isStatic_; }

    // ゲームロジック
    /// <summary>パラメータの有無と内容を読み取り専用で取得する。未設定時の状態も保持する。</summary>
    const std::optional<EntityParameter>& GetParameters() const { return param_; }

    /// <summary>保存・複製・初期設定のパラメータ一式を適用する。</summary>
    void SetParameters(const std::optional<EntityParameter>& parameters) { param_ = parameters; }

    /// <summary>パラメータを既定値で作り直す。既存値があっても初期化する。</summary>
    void ResetParameters() { param_.emplace(); }

    /// <summary>パラメータを未設定へ戻す。</summary>
    void ClearParameters() { param_.reset(); }

    /// <summary>初期化済みのパラメーターから指定項目だけを変更し、設定した値を返す。</summary>
    template<class Value>
    Value SetParameter(Value EntityParameter::* member, std::type_identity_t<Value> value) {
        // 設定済みのパラメータが前提。未設定から編集を始める呼び出し元は先に ResetParameters() などで作成する。
        param_.value().*member = std::move(value);
        return param_.value().*member;
    }

    /// <summary>死亡・削除対象として扱うフラグを取得する。</summary>
    bool IsDead() const { return isDead_; }

    /// <summary>死亡フラグだけを変更する。演出開始や即時削除は行わない。</summary>
    void SetDead(bool dead) { isDead_ = dead; }

    /// <summary>ゲームイベントの種別を設定・取得する。</summary>
    void SetEventType(EventType type) { eventType_ = type; }

    EventType GetEventType() const { return eventType_; }

    /// <summary>子Objectへの非所有参照一覧を返す。</summary>
    const std::vector<Object3D*>& GetChildren() const { return children_; }

    /// <summary>Scene保存や生成処理で使う分類名を設定・取得する。C++の実体の型は変更しない。</summary>
    void SetClassName(const std::string& name) { className_ = name; }

    std::string GetClassName() const { return className_; }

    /// <summary>クラス名が通常または演出用カメラを示すか返す。</summary>
    bool IsCameraObject() const { return className_ == "Camera" || className_ == "CinematicCamera"; }

    /// <summary>Scene Cameraの設定を編集用または読み取り専用で返す。</summary>
    SceneCameraSettings& GetSceneCameraSettings() { return sceneCameraSettings_; }

    const SceneCameraSettings& GetSceneCameraSettings() const { return sceneCameraSettings_; }

    /// <summary>Scene Cameraの設定をまとめて置き換える。</summary>
    void SetSceneCameraSettings(const SceneCameraSettings& settings) { sceneCameraSettings_ = settings; }

    /// <summary>Editorやゲーム条件で使う単一タグを設定・取得する。</summary>
    void SetTag(const std::string& tag) { tag_ = tag; }

    const std::string& GetTag() const { return tag_; }

    /// <summary>設定中のタグと指定文字列が一致するか返す。</summary>
    bool HasTag(const std::string& tag) const { return tag_ == tag; }

    /// <summary>所属レイヤーを設定・取得する。空文字の設定はDefaultへ戻す。</summary>
    void SetLayer(const std::string& layer) { layer_ = layer.empty() ? "Default" : layer; }

    const std::string& GetLayer() const { return layer_; }

    /// <summary>所属レイヤーと指定文字列が一致するか返す。</summary>
    bool IsLayer(const std::string& layer) const { return layer_ == layer; }

    /// <summary>Scene上の基本表示状態を設定・取得する。</summary>
    void SetIsVisible(bool visible) { isVisible_ = visible; }

    bool GetIsVisible() const { return isVisible_; }

    /// <summary>Editorでの一時非表示理由をビット単位で追加・解除する。Scene保存値は変えない。</summary>
    void SetEditorHiddenReason(std::uint32_t reasonMask, bool hidden) {
        // 非表示指定では、既にある理由を保ちながら指定ビットを足す。
        if (hidden) {
            editorHiddenReasonMask_ |= reasonMask;
        }
        else {
            // 指定した非表示理由だけを取り除き、他のエディター操作で付いた理由は残す。
            editorHiddenReasonMask_ &= ~reasonMask;
        }
    }

    /// <summary>Editorで一時的に隠した理由をすべて解除する。</summary>
    void ClearEditorHiddenReasons() { editorHiddenReasonMask_ = 0; }

    /// <summary>Editor側の理由で一時的に非表示になっているか返す。</summary>
    bool IsEditorTemporarilyHidden() const { return editorHiddenReasonMask_ != 0; }

    /// <summary>Sceneの表示設定とEditorの一時非表示理由を合わせた描画可否を返す。</summary>
    bool GetIsRenderVisible() const { return isVisible_ && !IsEditorTemporarilyHidden(); }

    /// <summary>影を落とす設定を取得・変更する。</summary>
    void SetCastShadow(bool enabled) { castShadow_ = enabled; }

    bool GetCastShadow() const { return castShadow_; }

    /// <summary>視界を遮った際の透過方針を指定する。プレイヤーと敵本体の保護は解除しない。</summary>
    void SetCameraOcclusionMode(CameraOcclusionMode mode) {
        // 整数から復元した値が定義外なら、旧データと同じ自動判定へ戻す。
        cameraOcclusionMode_ = mode >= CameraOcclusionMode::kAutomatic && mode <= CameraOcclusionMode::kKeepVisible
            ? mode : CameraOcclusionMode::kAutomatic;
    }
    /// <summary>遮蔽物の個別設定を返す。未指定の旧データでは自動を返す。</summary>
    CameraOcclusionMode GetCameraOcclusionMode() const { return cameraOcclusionMode_; }

    /// <summary>ゲームイベント連携コンポーネントを取得し、なければ追加する。</summary>
    GameplayLinkComponent* EnsureGameplayLinkComponent();

    /// <summary>ゲームイベント連携コンポーネントを取り外す。</summary>
    bool RemoveGameplayLinkComponent();

    /// <summary>ゲームイベント連携コンポーネントが追加済みか返す。</summary>
    bool HasGameplayLinkComponent() const { return gameplayLinkComponent_.has_value(); }

    /// <summary>ゲームイベント連携コンポーネントを返す。なければnullptr。</summary>
    GameplayLinkComponent* GetGameplayLinkComponent();

    /// <summary>ゲームイベント連携コンポーネントを読み取り専用で返す。</summary>
    const GameplayLinkComponent* GetGameplayLinkComponent() const;

    /// <summary>ナビゲーションコンポーネントを取得し、なければ追加する。</summary>
    NavAgentComponent* EnsureNavAgentComponent();

    /// <summary>ナビゲーションコンポーネントを取り外す。</summary>
    bool RemoveNavAgentComponent();

    /// <summary>ナビゲーションコンポーネントが追加済みか返す。</summary>
    bool HasNavAgentComponent() const { return navAgentComponent_.has_value(); }

    /// <summary>ナビゲーションコンポーネントを返す。なければnullptr。</summary>
    NavAgentComponent* GetNavAgentComponent();

    /// <summary>ナビゲーションコンポーネントを読み取り専用で返す。</summary>
    const NavAgentComponent* GetNavAgentComponent() const;

    /// <summary>発行するゲームイベントのIDを設定する。</summary>
    void SetEventId(std::int32_t id);

    /// <summary>発行するゲームイベントのIDを返す。</summary>
    std::int32_t GetEventId() const;

    /// <summary>イベントの接続先IDを設定する。</summary>
    void SetTargetId(std::int32_t id);

    /// <summary>イベントの接続先IDを返す。</summary>
    std::int32_t GetTargetId() const;

    /// <summary>パーティクル発生器を取得し、なければ追加する。</summary>
    ParticleEmitterComponent* EnsureParticleEmitterComponent();

    /// <summary>パーティクル発生器を取り外す。</summary>
    bool RemoveParticleEmitterComponent();

    /// <summary>パーティクル発生器コンポーネントが追加済みか返す。</summary>
    bool HasParticleEmitterComponent() const { return particleEmitterComponent_.has_value(); }

    /// <summary>パーティクル発生器を返す。なければnullptr。</summary>
    ParticleEmitterComponent* GetParticleEmitterComponent();

    /// <summary>パーティクル発生器を読み取り専用で返す。</summary>
    const ParticleEmitterComponent* GetParticleEmitterComponent() const;

    /// <summary>通常パーティクルの設定名を指定する。</summary>
    void SetParticleName(const std::string& name);

    /// <summary>通常パーティクルの設定名を返す。</summary>
    const std::string& GetParticleName() const;

    /// <summary>GPUパーティクルの設定名を指定する。</summary>
    void SetGpuParticleName(const std::string& name);

    /// <summary>GPUパーティクルの設定名を返す。</summary>
    const std::string& GetGpuParticleName() const;

    /// <summary>メッシュエフェクトを取得し、なければ追加する。</summary>
    MeshEffectComponent* EnsureMeshEffectComponent();

    /// <summary>メッシュエフェクトを取り外す。</summary>
    bool RemoveMeshEffectComponent();

    /// <summary>メッシュエフェクトコンポーネントが追加済みか返す。</summary>
    bool HasMeshEffectComponent() const { return meshEffectComponent_.has_value(); }

    /// <summary>メッシュエフェクトを返す。なければnullptr。</summary>
    MeshEffectComponent* GetMeshEffectComponent();

    /// <summary>メッシュエフェクトを読み取り専用で返す。</summary>
    const MeshEffectComponent* GetMeshEffectComponent() const;

    /// <summary>第一メッシュエフェクトの設定名を指定する。</summary>
    void SetMeshEffect1Name(const std::string& name);

    /// <summary>第一メッシュエフェクトの設定名を返す。</summary>
    const std::string& GetMeshEffect1Name() const;

    /// <summary>第二メッシュエフェクトの設定名を指定する。</summary>
    void SetMeshEffect2Name(const std::string& name);

    /// <summary>第二メッシュエフェクトの設定名を返す。</summary>
    const std::string& GetMeshEffect2Name() const;

    /// <summary>経路移動コンポーネントを取得し、なければ追加する。</summary>
    PathMoverComponent* EnsurePathMoverComponent();

    /// <summary>経路移動コンポーネントを取り外す。</summary>
    bool RemovePathMoverComponent();

    /// <summary>経路移動コンポーネントが追加済みか返す。</summary>
    bool HasPathMoverComponent() const { return pathMoverComponent_.has_value(); }

    /// <summary>経路移動コンポーネントを返す。なければnullptr。</summary>
    PathMoverComponent* GetPathMoverComponent();

    /// <summary>経路移動コンポーネントを読み取り専用で返す。</summary>
    const PathMoverComponent* GetPathMoverComponent() const;

    /// <summary>記録済み経路の名前を設定する。</summary>
    void SetRecordPathName(const std::string& name);

    /// <summary>記録済み経路の名前を返す。</summary>
    const std::string& GetRecordPathName() const;

    /// <summary>経路のループ再生を切り替える。</summary>
    void SetRecordLoop(bool loop);

    /// <summary>経路のループ再生が有効か返す。</summary>
    bool IsRecordLoop() const;

    /// <summary>経路座標をオブジェクト相対として扱うか設定する。</summary>
    void SetRecordRelative(bool relative);

    /// <summary>経路座標がオブジェクト相対か返す。</summary>
    bool IsRecordRelative() const;

    /// <summary>接続されたパーティクルとメッシュエフェクトを更新する。</summary>
    void UpdateAttachedEffects(float deltaTime);

    /// <summary>接続されたエフェクトを現在の光源で描画する。</summary>
    void DrawAttachedEffects(ID3D12Resource* pointLightResource, ID3D12Resource* spotLightResource);

    /// <summary>取得時のアニメーションを先頭から開始する。</summary>
    void StartCollectionAnimation() { isCollecting_ = true; collectTimer_ = 0.0f; }

    /// <summary>取得アニメーションを再生中か返す。</summary>
    bool IsCollecting() const { return isCollecting_; }

    // Animator Controllerは状態、条件、補間を管理し、Model Animationを滑らかに切り替えます。
    using AnimatorEventCallback = std::function<void(const AnimatorEventInstance&)>;

    /// <summary>アニメーター定義を読み込み、状態遷移を有効にする。</summary>
    bool SetAnimatorController(const std::string& assetPath);

    /// <summary>アニメーター定義と実行状態を解除する。</summary>
    void ClearAnimatorController();

    /// <summary>読み込んだAnimator Controller Assetのパスを返す。</summary>
    const std::string& GetAnimatorControllerPath() const { return animatorControllerPath_; }

    /// <summary>Animator Controllerの読み込みが成功しているか返す。</summary>
    bool HasAnimatorController() const { return animatorControllerLoaded_; }

    /// <summary>読み込み済みAnimator Controller定義を返す。未読込ならnullptr。</summary>
    AnimatorControllerAsset* GetAnimatorControllerAsset() { return animatorControllerLoaded_ ? &animatorControllerAsset_ : nullptr; }

    /// <summary>Animator Controllerの可変実行状態を返す。未読込ならnullptr。</summary>
    AnimatorControllerRuntime* GetAnimatorControllerRuntime() { return animatorControllerLoaded_ ? &animatorControllerRuntime_ : nullptr; }

    /// <summary>Animator Controllerの実行状態を読み取り専用で返す。</summary>
    const AnimatorControllerRuntime* GetAnimatorControllerRuntime() const { return animatorControllerLoaded_ ? &animatorControllerRuntime_ : nullptr; }

    /// <summary>指定状態へ遷移する。負の補間時間・イージング値なら定義側の設定を使う。</summary>
    bool PlayAnimatorState(const std::string& stateName, float blendDuration = -1.0f, std::int32_t easing = -1);

    /// <summary>指定Animator状態の再生を設定し、プレビューなどで演出時刻に対応する姿勢を適用する。</summary>
    /// <param name="exactPreview">trueなら通常遷移を進めず、指定した時刻の姿勢を評価する。</param>
    /// <returns>指定状態の評価と反映に成功した場合はtrue。</returns>
    bool EvaluateAnimatorState(
        const std::string& stateName,
        float timeSeconds,
        bool loop,
        float blendDuration,
        std::int32_t easing,
        bool exactPreview);

    /// <summary>現在再生中のアニメーター状態名を返す。</summary>
    std::string GetAnimatorCurrentStateName() const;

    /// <summary>アニメーターのイベント発火時に呼ぶ関数を登録する。</summary>
    void SetAnimatorEventCallback(const AnimatorEventCallback& callback) { animatorEventCallback_ = callback; }

    /// <summary>アニメーターの再生時刻と遷移状態を保存する。</summary>
    AnimatorControllerRuntime::Snapshot CaptureAnimatorSnapshot() const;

    /// <summary>保存したアニメーター状態を復元する。</summary>
    void RestoreAnimatorSnapshot(const AnimatorControllerRuntime::Snapshot& snapshot);

    /// <summary>モデルアニメーションの現在の再生時刻を秒で返す。</summary>
    float GetAnimationTime() const { return animationTime_; }

    /// <summary>モデルアニメーションの名前、再生秒、ループ設定を復元する。</summary>
    void RestoreAnimationPlayback(const std::string& animationName, float timeSeconds, bool loop);

    // 現在のスケルトン姿勢から、指定ジョイントのワールド行列を取得します。
    bool TryGetJointWorldMatrix(const std::string& jointName, engine::Matrix4x4& outMatrix) const;

    /// <summary>指定ジョイントのワールド位置を取得する。見つからなければfalse。</summary>
    bool TryGetJointWorldPosition(const std::string& jointName, engine::Vector3& outPosition) const;

    // ボーンソケットなど、外部で求めたワールド行列をTransformへ反映します。
    void ApplyWorldMatrix(const engine::Matrix4x4& worldMatrix);

    /// <summary>シーン保存に使うオブジェクト設定をJSONへ書き出す。</summary>
    json ExportToJson();

    /// <summary>シーンJSONからオブジェクト設定を読み込む。</summary>
    void ImportFromJson(const json& j);

    /// <summary>実体Componentをcomponents Payloadへ直列化し、未知のデータも保持する。</summary>
    json SerializeFeatureComponents() const;

    /// <summary>components Payloadを優先し、旧Top-Level JSONも読み込む。</summary>
    void DeserializeFeatureComponents(const json& objectData);

    /// <summary>解釈できなかったComponentのJSONを再保存用に返す。</summary>
    const json& GetOpaqueComponents() const { return opaqueComponents_; }

    /// <summary>未解釈のコンポーネント情報をオブジェクト形式で保持する。</summary>
    void SetOpaqueComponents(const json& components) {
        opaqueComponents_ = components.is_object() ? components : json::object();
    }

    /// <summary>値が未設定でもComponentが追加済みであることを示すMarkerを確認する。</summary>
    bool HasComponentPresenceMarker(const std::string& componentTypeId) const;

    /// <summary>Componentの有無だけを更新し、未知のComponentデータは保持する。</summary>
    void SetComponentPresenceMarker(const std::string& componentTypeId, bool present);

    /// <summary>イベント発火時に派生クラスが応答する拡張点。基底では非表示にする。</summary>
    virtual void OnTrigger() { isVisible_ = false; }

    /// <summary>有効を受けたときだけ既定のトリガー処理に渡し、無効通知では現在の状態を保つ。</summary>
    virtual void OnSwitchEvent(bool active) { if (active) OnTrigger(); }

    /// <summary>経路の録画と再生を行うGhostRecorderを作り直し、このObjectを対象へ設定する。</summary>
    void InitializeRecorder(engine::SceneManager* sceneManager);

    /// <summary>別オブジェクトから複製対象の設定をコピーする。</summary>
    void CopyFrom(const Object3D* other);

    /// <summary>シーン保存や生成に使う敵の種別名を設定・取得する。</summary>
    void SetEnemyType(const std::string& type) { enemyType_ = type; }

    std::string GetEnemyType() const { return enemyType_; }

    /// <summary>シーン保存や生成に使うギミックの種別名を設定・取得する。</summary>
    void SetGimmickType(const std::string& type) { gimmickType_ = type; }

    std::string GetGimmickType() const { return gimmickType_; }

    /// <summary>シーン保存や生成に使うアイテムの種別名を設定・取得する。</summary>
    void SetItemType(const std::string& type) { itemType_ = type; }

    std::string GetItemType() const { return itemType_; }

    /// <summary>録画イベントを派生クラスへ通知する拡張点。基底では何もしない。</summary>
    virtual void OnRecordEvent(std::int32_t eventId) {}

    /// <summary>描画器がある場合だけ法線マップを有効化できる。描画器がなければ無効を返す。</summary>
    void SetEnableNormalMap(bool enable) { if (meshRenderer_) meshRenderer_->SetEnableNormalMap(enable); }

    bool GetEnableNormalMap() const { return meshRenderer_ ? meshRenderer_->GetEnableNormalMap() : false; }

    /// <summary>描画器がある場合は法線マップの画像パスを設定する。取得時に描画器がなければ空文字列。</summary>
    void SetNormalMap(const std::string& texturePath) { if (meshRenderer_) meshRenderer_->SetNormalMap(texturePath); }

    std::string GetNormalMapPath() const { return meshRenderer_ ? meshRenderer_->GetNormalMapPath() : ""; }

    /// <summary>描画器がある場合はOcclusion・Roughness・Metallic画像を指定する。描画器なしの取得値は空文字列。</summary>
    void SetOrmMap(const std::string& texturePath) { if (meshRenderer_) meshRenderer_->SetOrmMap(texturePath); }

    std::string GetOrmMapPath() const { return meshRenderer_ ? meshRenderer_->GetOrmMapPath() : ""; }

    /// <summary>描画器がある場合はベース色のテクスチャパスを設定する。描画器なしの取得値は空文字列。</summary>
    void SetTexture(const std::string& texturePath) { if (meshRenderer_) meshRenderer_->SetTexture(texturePath); }

    std::string GetTexturePath() const { return meshRenderer_ ? meshRenderer_->GetTexturePath() : ""; }

    /// <summary>描画器がある場合はUVの繰り返し倍率を設定する。描画器なしの取得値は各軸1。</summary>
    void SetTextureTiling(const engine::Vector2& tiling) { if (meshRenderer_) meshRenderer_->SetTextureTiling(tiling); }

    engine::Vector2 GetTextureTiling() const { return meshRenderer_ ? meshRenderer_->GetTextureTiling() : engine::Vector2{ 1.0f, 1.0f }; }

    /// <summary>描画器がある場合はモデル寸法によるUVの自動調整を変更する。描画器がなければ無効を返す。</summary>
    void SetAutoTextureTiling(bool enabled) { if (meshRenderer_) meshRenderer_->SetAutoTextureTiling(enabled); }

    bool GetAutoTextureTiling() const { return meshRenderer_ ? meshRenderer_->GetAutoTextureTiling() : false; }

    /// <summary>描画器がある場合だけ、材質に光源による計算を適用するか指定する。</summary>
    void SetEnableLighting(bool enable) { if (meshRenderer_) meshRenderer_->SetEnableLighting(enable); }

    /// <summary>描画器がある場合だけ環境マップの使用状態を変更する。</summary>
    void SetEnableEnvMap(bool enable) { if (meshRenderer_) meshRenderer_->SetEnableEnvMap(enable); }

    // 描画器の初期化前は反射ありを既定として返す。
    bool GetEnableEnvMap() const { return meshRenderer_ ? meshRenderer_->GetEnableEnvMap() : true; }

    /// <summary>ライティング計算の有効状態を返す。レンダラー未初期化時はfalse。</summary>
    bool GetEnableLighting() const { return meshRenderer_ ? meshRenderer_->GetEnableLighting() : false; }

    /// <summary>描画器がある場合だけ環境マップの反映強度を変更する。描画器なしの取得値は1。</summary>
    void SetEnvIntensity(float intensity) { if (meshRenderer_) meshRenderer_->SetEnvIntensity(intensity); }

    float GetEnvIntensity() const { return meshRenderer_ ? meshRenderer_->GetEnvIntensity() : 1.0f; }

    /// <summary>描画器がある場合だけ発光量を変更する。描画器なしの取得値は1。</summary>
    void SetEmissive(float emissive) { if (meshRenderer_) meshRenderer_->SetEmissive(emissive); }

    float GetEmissive() const { return meshRenderer_ ? meshRenderer_->GetEmissive() : 1.0f; }

    // 芝や葉の配色と間接光を調整する。描画器がないオブジェクトでは既定値の0を返す。
    void SetVegetationBrightness(float brightness) {
        // 描画器を持つオブジェクトだけが材質定数を持つ。
        if (meshRenderer_) meshRenderer_->SetVegetationBrightness(brightness);
    }
    float GetVegetationBrightness() const { return meshRenderer_ ? meshRenderer_->GetVegetationBrightness() : 0.0f; }

    /// <summary>描画器がある場合だけUIプレビュー用の描画へ切り替える。</summary>
    void SetIsUiPreview(bool isPreview) { 
        if (meshRenderer_)
            meshRenderer_->SetIsUiPreview(isPreview);
    }

    // 以下の特殊マテリアル描画はMeshRendererへ委譲する。第一引数はシーン深度、
    // 第二引数は画面カラーを参照するSRV番号（旧名grabSrvHandleを含む）。
    /// <summary>水面マテリアルで描画する。</summary>
    void DrawWater(uint32_t depthSrvHandle, uint32_t grabSrvHandle);

    /// <summary>マグママテリアルで描画する。</summary>
    void DrawMagma(uint32_t depthSrvHandle, uint32_t colorSrvHandle);

    /// <summary>氷マテリアルで描画する。</summary>
    void DrawIce(uint32_t depthSrvHandle, uint32_t colorSrvHandle);  

    /// <summary>炎マテリアルで描画する。</summary>
    void DrawFire(uint32_t depthSrvHandle, uint32_t grabSrvHandle);

    /// <summary>レーザーマテリアルで描画する。</summary>
    void DrawLaser(uint32_t depthSrvHandle, uint32_t grabSrvHandle);

    /// <summary>衝撃波の特殊マテリアルで描画する。</summary>
    void DrawShockwave(uint32_t depthSrvHandle, uint32_t grabSrvHandle);

    /// <summary>スタン拘束の特殊マテリアルで描画する。</summary>
    void DrawStunBind(uint32_t depthSrvHandle, uint32_t grabSrvHandle);

    /// <summary>王冠解放の特殊マテリアルで描画する。</summary>
    void DrawCrownUnlock(uint32_t depthSrvHandle, uint32_t grabSrvHandle);

    /// <summary>ゲートポータルの特殊マテリアルで描画する。</summary>
    void DrawGatePortal(uint32_t depthSrvHandle, uint32_t grabSrvHandle);

    /// <summary>風の球の特殊マテリアルで描画する。</summary>
    void DrawWindOrb(uint32_t depthSrvHandle, uint32_t grabSrvHandle);

    /// <summary>派生クラスが独自の特殊マテリアル表示を所有するか返す。基底ではfalse。</summary>
    virtual bool HasOwnedSpecialMaterialVisuals() const { return false; }

    /// <summary>派生クラスが所有する特殊マテリアル演出を描画する拡張点。</summary>
    virtual void DrawOwnedSpecialMaterialVisuals(uint32_t depthSrvHandle, uint32_t grabSrvHandle) {
        (void)depthSrvHandle;
        (void)grabSrvHandle;
    }

    /// <summary>指定カメラのプレビューへ、派生クラス所有の特殊材質演出を描く拡張点。</summary>
    virtual void DrawOwnedSpecialMaterialVisualsForCamera(
        engine::Camera* camera,
        uint32_t depthSrvHandle,
        uint32_t grabSrvHandle,
        std::int32_t previewBufferIndex = 0) {
        (void)camera;
        (void)depthSrvHandle;
        (void)grabSrvHandle;
        (void)previewBufferIndex;
    }

    /// <summary>地形の深度確定後に、派生クラスが所有する半透明表示物を描く。</summary>
    virtual void DrawOwnedTransparentVisuals(ID3D12Resource* pointLightResource, ID3D12Resource* spotLightResource) {
        (void)pointLightResource;
        (void)spotLightResource;
    }

    /// <summary>指定カメラの半透明パスで、派生クラスが所有する表示物を描く。</summary>
    virtual void DrawOwnedTransparentVisualsForCamera(
        engine::Camera* camera, ID3D12Resource* pointLightResource, ID3D12Resource* spotLightResource,
        std::int32_t previewBufferIndex = 0) {
        (void)camera;
        (void)pointLightResource;
        (void)spotLightResource;
        (void)previewBufferIndex;
    }

    /// <summary>保存されているアニメーション名を取得・設定する。再生開始は行わない。</summary>
    const std::string& GetAnimationName() const { return animName_; }
    void SetAnimationName(const std::string& name) { animName_ = name; }
    // 次の更新から適用するモデルアニメーションのループ設定。
    bool IsAnimationLoop() const { return isAnimLoop_; }
    void SetAnimationLoop(bool loop) { isAnimLoop_ = loop; }

    /// <summary>Object所有の経路再生器を借用する。所有権は移さない。</summary>
    GhostRecorder* GetRecorder() { return recorder_.get(); }
    const GhostRecorder* GetRecorder() const { return recorder_.get(); }

    /// <summary>生成時に使用する描画環境を借用する。</summary>
    engine::Object3DCommon* GetObjectCommon() const { return common_; }

    /// <summary>Scene保存先のカテゴリ名を設定・取得する。</summary>
    void SetSaveCategory(const std::string& category) { saveCategory_ = category; }

    std::string GetSaveCategory() const { return saveCategory_; }

    /// <summary>Editor上での編集ロック状態を取得・変更する。</summary>
    bool GetIsLocked() const { return isLocked_; }

    void SetIsLocked(bool locked) { isLocked_ = locked; }

    /// <summary>Editor専用の補助Objectか設定・取得する。通常の選択・保存対象から除外する。</summary>
    void SetEditorInternal(bool editorInternal) { isEditorInternal_ = editorInternal; }

    bool IsEditorInternal() const { return isEditorInternal_; }

protected:
    /// <summary>派生クラス固有の実行状態をリプレイ用JSONへ書き込む。</summary>
    virtual void CaptureReplayCustomState(json& state) const;

    /// <summary>派生クラス固有の実行状態をリプレイ用JSONから戻す。</summary>
    virtual void RestoreReplayCustomState(const json& state);


    /// <summary>派生クラスがアニメーションを先頭から再生するときに使用する。</summary>
    void ResetAnimationTime() { animationTime_ = 0.0f; }

    /// <summary>派生クラスの複製で、行列と外部アンカーを含む姿勢を引き継ぐ。</summary>
    void CopyTransformStateFrom(const Object3D& source) { transform_ = source.transform_; }

private:
    // --- ボーンアニメーション用 ---
    std::string animName_ = "";
    bool isAnimLoop_ = true;

    // 経路の録画・再生はObject所有のGhostRecorderへ任せる。PathMoverComponentは参照する経路の設定を持つ。
    std::unique_ptr<GhostRecorder> recorder_;

    engine::Object3DCommon* common_ = nullptr;

    // ゲーム設定と実行値。読み取りと更新の入口を分けて保持する。
    std::optional<EntityParameter> param_;

    // 死亡フラグとイベント分類。外部・派生クラスは公開関数を通して扱う。
    bool isDead_ = false;
    EventType eventType_ = EventType::kNone;

    // シーン内で人が識別する名前と、保存・Prefab照合に使う永続ID。
    std::string name_ = "Object";
    std::string persistentGuid_;

    // 未知Componentを読み込んでも再保存時に失わないための透過データです。
    json opaqueComponents_ = json::object();

    // 本体の位置・回転・倍率。ワールド行列を計算する元になる。
    Transform transform_ = { {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f} };

    // エフェクトを本体からずらして表示するためのローカル姿勢。
    Transform effectAnchor_ = { {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f} };

    // 階層の親への非所有参照。子の所有権はchildren_にも持たせない。
    Object3D* parent_ = nullptr;

    // 現在再生中のアニメーションの経過秒数。
    float animationTime_ = 0.0f;

    // Animator Controllerの設定ファイルと読み込み済み定義。
    std::string animatorControllerPath_;
    AnimatorControllerAsset animatorControllerAsset_;

    // 遷移・再生時刻など、毎フレーム変わるAnimatorの実行状態。
    AnimatorControllerRuntime animatorControllerRuntime_;

    // Body Animation名から読み込み済みクリップを引くキャッシュ。
    std::unordered_map<std::string, BodyAnimationClip> animatorBodyClips_;

    // アニメーションイベントをゲーム側へ通知するコールバック。
    AnimatorEventCallback animatorEventCallback_;

    // Controllerを読み込んだか、姿勢をモデルへ適用したかを分けて記録する。
    bool animatorControllerLoaded_ = false;
    bool animatorBodyPoseApplied_ = false;

    /// <summary>Animator Controllerの状態時刻と遷移を進める。</summary>
    bool UpdateAnimatorController(float deltaTime, engine::Model* model);

    /// <summary>評価済みのAnimator姿勢をモデルへ反映する。</summary>
    bool ApplyAnimatorControllerPose(engine::Model* model, bool forceModelUpdate);

    // 当たり判定と描画の実体をObject3dが所有する。
    std::unique_ptr<engine::Collider> collider_;
    std::unique_ptr<engine::MeshRenderer> meshRenderer_;

    // 地形用の衝突メッシュを読み込む元ファイル。
    std::string terrainCollisionPath_;

    // モデル変更やCollider設定変更時に上面判定用の三角形を更新する。
    void RefreshModelSurfaceCollision();

    // Editorや実行時最適化で静的オブジェクトとして扱う設定。
    bool isStatic_ = false;

    // 階層に登録された子への非所有参照。親子関係の変更時に更新する。
    std::vector<Object3D*> children_;

    // 配置JSONに保存する実行クラス識別子。
    std::string className_ = "Model";

    // カメラObjectとして使う場合の画角・追従などの設定。
    SceneCameraSettings sceneCameraSettings_;

    // 検索・レイヤー判定・描画可否に使うEditor/Scene属性。
    std::string tag_;
    std::string layer_ = "Default";
    bool isVisible_ = true;

    // Editorで非表示にする理由をビットごとに保持し、個別解除できるようにする。
    std::uint32_t editorHiddenReasonMask_ = 0;

    // 影パスへの参加可否。通常の表示状態とは独立している。
    bool castShadow_ = true;
    CameraOcclusionMode cameraOcclusionMode_ = CameraOcclusionMode::kAutomatic;

    // Prefabの元アセット、元Object、配置インスタンスを照合する情報。差分の取得はPresetManagerが担当する。
    PrefabInstanceInfo prefabInstanceInfo_;

    // ゲーム側Factoryが具体的な敵・ギミック・アイテムを選ぶための種別名。
    std::string enemyType_ = "";
    std::string gimmickType_ = "";
    std::string itemType_ = "";

    // 個別マテリアル設定を読み込むファイルのパス。
    std::string materialInstancePath_;

    // デカールの編集値と、再生中の経過時間・元の不透明度。
    DecalSettings decalSettings_;
    float decalElapsedTime_ = 0.0f;
    float decalAuthoredAlpha_ = 1.0f;

    // 保存データの読み込みやEditorの操作により生成される任意Component。
    std::optional<ParticleEmitterComponent> particleEmitterComponent_;
    std::optional<MeshEffectComponent> meshEffectComponent_;
    std::optional<PathMoverComponent> pathMoverComponent_;
    std::optional<GameplayLinkComponent> gameplayLinkComponent_;
    std::optional<NavAgentComponent> navAgentComponent_;

    // 保存先カテゴリとEditor上の編集制限・内部オブジェクト判定。
    std::string saveCategory_ = "Object";
    bool isLocked_ = false;
    bool isEditorInternal_ = false;

    // 取得演出が動いているかと、開始後の経過秒数。
    bool isCollecting_ = false;
    float collectTimer_ = 0.0f;

    // Replay内で同じObjectを追跡するIDと、保持・削除の一時状態。
    uint64_t replayId_ = 0;
    bool replayRetained_ = false;
    bool replayRemoved_ = false;

    // 有効化されたGPUパーティクル発生器をObject3dが所有する。
    std::unique_ptr<GpuParticleEmitter> gpuEmitter_;

    // MeshEffectComponentの再生中InstanceはObject3d側の描画Runtimeとして保持します。
    std::string currentMeshEffect1_ = "";
    std::string currentMeshEffect2_ = "";

    // それぞれのエフェクト枠で生成した子Objectを再生中だけ所有する。
    std::vector<std::unique_ptr<Object3D>> attachedEffects1_;
    std::vector<std::unique_ptr<Object3D>> attachedEffects2_;


    // 直近フレームの更新・描画・アニメーション・行列更新のCPU時間（ミリ秒）。
    float cpuUpdateTimeMs_ = 0.0f;
    float cpuDrawTimeMs_ = 0.0f;
    float cpuAnimTimeMs_ = 0.0f;
    float cpuMatrixTimeMs_ = 0.0f;

public:
    /// <summary>直近フレームのObject更新に使ったCPU時間をミリ秒で返す。</summary>
    float GetCpuUpdateTimeMs() const { return cpuUpdateTimeMs_; }

    /// <summary>直近フレームのObject描画に使ったCPU時間をミリ秒で返す。</summary>
    float GetCpuDrawTimeMs() const { return cpuDrawTimeMs_; }

    /// <summary>直近フレームのアニメーション計算に使ったCPU時間をミリ秒で返す。</summary>
    float GetCpuAnimTimeMs() const { return cpuAnimTimeMs_; }

    /// <summary>直近フレームの行列計算に使ったCPU時間をミリ秒で返す。</summary>
    float GetCpuMatrixTimeMs() const { return cpuMatrixTimeMs_; }
};

// 共通登録や派生クラスから、保存用パラメータ型を短い名前で参照する。
using EntityParameter = Object3D::EntityParameter;

} // namespace engine
