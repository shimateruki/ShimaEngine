#pragma once

#include "json.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace engine { class Object3D; }

namespace engine {

/// Component追加時に選べる初期設定Presetです。
/// Inspector側はこの登録を列挙するだけで、Component固有の分岐を持ちません。
// 関連：EditorPropertyRegistry（この型を使う機能の本体）
struct EditorComponentPresetDescriptor {
    std::string id;
    std::string displayName;
    std::string description;
    std::function<bool(engine::Object3D&)> apply;
};


/// ComponentのProperty欄を自動生成するか、既存の専用UIへ任せるかを表します。
enum class EditorComponentInspectorMode {
    kAutomatic,
    kCustom,
};


/// Editorと保存処理が共有するComponent型情報です。
// 関連：EditorPropertyRegistry（この型を使う機能の本体）
struct EditorComponentDescriptor {
    std::string typeId;
    std::string displayName;
    std::string description;
    std::int32_t displayOrder = 0;
    bool required = false;
    bool removable = false;
    std::function<bool(const engine::Object3D&)> applicable;
    std::function<bool(const engine::Object3D&)> present;
    EditorComponentInspectorMode inspectorMode = EditorComponentInspectorMode::kAutomatic;
    std::function<bool(engine::Object3D&)> add;
    std::function<bool(engine::Object3D&)> remove;

    /// Prefab/Scene JSONからComponentの存在状態を判定します。旧形式は値から推測し、明示Markerを優先します。
    std::function<bool(const nlohmann::json&)> serializedPresent;

    /// Prefab継承用にComponentの存在状態をJSONへ明示します。削除時は実行時機能も無効化します。
    std::function<void(nlohmann::json&, bool)> setSerializedPresent;

    /// Collider Presetなど、Component固有の追加候補です。
    std::vector<EditorComponentPresetDescriptor> presets;

    /// 専用Inspectorだけで扱う内部Componentはfalseにします。
    bool showInInspector = true;
};


/// Editor上で扱うObject3dプロパティの型です。
enum class EditorPropertyType {
    kBool,
    kInteger,
    kNumber,
    kString,
    kVector2,
    kVector3,
    kVector4,
};

/// Registryから共通ImGui Drawerへ渡す表示方法です。
/// Property固有の見た目をDrawer側のPath分岐に増やさないため、型情報と一緒に管理します。
enum class EditorPropertyAssetEditor { kNone, kScenario };


// Propertyの操作形式・表示単位とAsset選択先の補助設定。
// 関連：EditorPropertyRegistry（この型を使う機能の本体）
struct EditorPropertyUiHints {
    bool configured = false;
    bool useSlider = false;
    bool displayAsDegrees = false;
    bool useColorPicker = false;
    float speed = 0.05f;
    float minValue = 0.0f;
    float maxValue = 0.0f;
    std::string format;
    // 整数の表示だけに加える差。内部値や JSON の値には含めない。
    std::int32_t integerDisplayOffset = 0;
    std::string assetDirectory;
    EditorPropertyAssetEditor assetEditor = EditorPropertyAssetEditor::kNone;
};


enum class EditorPropertyFlags : std::uint32_t {
    kNone = 0,
    kMultiEdit = 1u << 0,
    kPrefabOverride = 1u << 1,
    kAnimatable = 1u << 2,
    kReadOnly = 1u << 3,
    // クラス側で公開した専用設定をcomponentsへ保存します。既存paramは従来の保存経路を使います。
    kClassStorage = 1u << 4,
};

inline EditorPropertyFlags operator|(EditorPropertyFlags lhs, EditorPropertyFlags rhs) {
    return static_cast<EditorPropertyFlags>(
        static_cast<std::uint32_t>(lhs) | static_cast<std::uint32_t>(rhs));
}

inline bool HasEditorPropertyFlag(EditorPropertyFlags value, EditorPropertyFlags flag) {
    return (static_cast<std::uint32_t>(value) & static_cast<std::uint32_t>(flag)) != 0;
}


/// 1つの編集可能プロパティを、安定したパスとGetter/Setterで表します。
// 関連：EditorPropertyRegistry（この型を使う機能の本体）
struct EditorPropertyDescriptor {
    std::string path;
    std::string displayName;
    std::string category;
    EditorPropertyType type = EditorPropertyType::kString;
    EditorPropertyFlags flags = EditorPropertyFlags::kNone;
    std::function<nlohmann::json(const engine::Object3D&)> getter;
    std::function<bool(engine::Object3D&, const nlohmann::json&)> setter;

    /// ObjectのClassやComponent状態に応じて、このPropertyを表示できるか判定します。
    std::function<bool(const engine::Object3D&)> applicable;

    /// Integer PropertyをCombo表示する場合の選択肢です。
    std::vector<std::string> enumLabels;

    /// Propertyが属する安定したComponent Type IDです。
    std::string componentTypeId;

    /// Scene/Prefab JSONで使う保存パスです。空なら保存対象外です。
    std::string serializedPath;

    /// 旧Assetに値が存在しない場合の既定値です。nullは未定義を表します。
    nlohmann::json defaultValue;

    /// Inspectorなどの編集画面で共有するUI表示情報です。
    EditorPropertyUiHints ui;

    /// 入力欄だけの表示条件です。非表示でも値の保存・複製・復元は行います。
    std::function<bool(const engine::Object3D&)> visible;

    // 表示名と保存値の対応も台帳に持ち、未選択の旧値を書き換えません。
    std::vector<nlohmann::json> enumValues;
    std::function<bool(const engine::Object3D&)> enabled;
    std::function<float(const engine::Object3D&)> maximum;
    std::function<std::string(const engine::Object3D&)> help;
    std::function<nlohmann::json(const engine::Object3D&)> displayValue;
};


// 担当：Objectの編集項目とComponentを、安定パスとGetter・Setterで登録する。
// 関連：EditorPropertyDescriptor / EditorComponentDescriptor（定義）、InspectorWindow / PresetManager
// 主な入口：InitializeBuiltInProperties / Find / GetValue / SetValue / SetComponentPresent
class EditorPropertyRegistry {
public:
    /// <summary>共有のプロパティ台帳を返します。</summary>
    static EditorPropertyRegistry* GetInstance();

    /// <summary>標準コンポーネントとプロパティを定義順に一度だけ登録します。</summary>
    void InitializeBuiltInProperties();

    /// <summary>コンポーネントの型情報を登録します。</summary>
    /// <param name="descriptor">安定した型IDと追加・削除処理を含む定義。</param>
    bool RegisterComponent(EditorComponentDescriptor descriptor);

    /// <summary>編集可能なプロパティを登録します。</summary>
    /// <param name="descriptor">保存パス、値の取得・設定処理を含む定義。</param>
    bool Register(EditorPropertyDescriptor descriptor);

    /// <summary>型IDからコンポーネント定義を探します。</summary>
    // 以下の定義検索は内部配列への借用参照を返す。登録で配列が伸びる場合は取得し直す。
    const EditorComponentDescriptor* FindComponent(const std::string& typeId) const;

    /// <summary>コンポーネントに属する追加用プリセットを探します。</summary>
    const EditorComponentPresetDescriptor* FindComponentPreset(
        const std::string& typeId,
        const std::string& presetId) const;

    /// <summary>パスからプロパティ定義を探します。</summary>
    const EditorPropertyDescriptor* Find(const std::string& path) const;

    /// <summary>登録順のコンポーネント定義とプロパティ定義を返します。</summary>
    const std::vector<EditorComponentDescriptor>& GetComponents() const { return components_; }

    const std::vector<EditorPropertyDescriptor>& GetProperties() const { return properties_; }

    /// <summary>対象に適用できるコンポーネントを表示順で返します。</summary>
    std::vector<const EditorComponentDescriptor*> GetApplicableComponentsForObject(const engine::Object3D* object) const;

    /// <summary>対象に実際に存在するコンポーネントを返します。</summary>
    std::vector<const EditorComponentDescriptor*> GetComponentsForObject(const engine::Object3D* object) const;

    /// <summary>指定した型に属するプロパティを登録順で返します。</summary>
    std::vector<const EditorPropertyDescriptor*> GetPropertiesForComponent(const std::string& typeId) const;

    /// <summary>対象の種類にコンポーネントを適用できるか調べます。</summary>
    bool IsComponentApplicable(const engine::Object3D* object, const std::string& typeId) const;

    /// <summary>実体または保存JSONにコンポーネントが存在するか調べます。</summary>
    bool IsComponentPresent(const engine::Object3D* object, const std::string& typeId) const;

    bool IsComponentPresent(const nlohmann::json& serializedObject, const std::string& typeId) const;

    /// <summary>保存JSONのコンポーネント存在マーカーを更新します。</summary>
    bool SetComponentPresent(nlohmann::json& serializedObject, const std::string& typeId, bool present) const;

    /// <summary>対象へコンポーネントを追加し、存在マーカーも反映します。</summary>
    bool AddComponent(engine::Object3D* object, const std::string& typeId) const;

    /// <summary>追加済みコンポーネントに選択したプリセットを適用します。</summary>
    bool ApplyComponentPreset(
        engine::Object3D* object,
        const std::string& typeId,
        const std::string& presetId) const;

    /// <summary>削除可能なコンポーネントを対象から外します。</summary>
    bool RemoveComponent(engine::Object3D* object, const std::string& typeId) const;

    /// <summary>対象のプロパティ値を取得・設定します。</summary>
    nlohmann::json GetValue(const engine::Object3D* object, const std::string& path) const;

    bool SetValue(engine::Object3D* object, const std::string& path, const nlohmann::json& value) const;

    /// <summary>対象にプロパティを表示・編集できるか調べます。</summary>
    bool IsApplicable(const engine::Object3D* object, const std::string& path) const;

    /// <summary>複数対象のプロパティ値に差があるか調べます。</summary>
    bool HasMixedValue(const std::vector<engine::Object3D*>& objects, const std::string& path) const;

    /// クラスで宣言した専用設定を、未知のComponent項目を保持したまま読み書きします。
    /// 型に登録された保存項目を調べます。描画材質とは別に使う材質設定も往復させます。
    bool HasSerializedProperties(const engine::Object3D& object, const std::string& prefix) const;

    // クラス側で登録した保存項目を components に書き込む。既存の未知項目は残す。
    void WriteClassProperties(const engine::Object3D& object, nlohmann::json& components) const;
    // components 内の登録項目を setter 経由で対象へ戻す。保存経路の param とは区別する。
    void ReadClassProperties(engine::Object3D& object, const nlohmann::json& components) const;

private:
    /// <summary>標準定義を所有領域ごとに登録します。登録順はInspectorの表示順に影響します。</summary>
    void RegisterBuiltInComponents();

    // 位置・階層などの組込基本Propertyを登録する。
    void RegisterBuiltInBaseProperties();

    // 描画と付加機能の組込Propertyを登録する。
    void RegisterBuiltInRenderAndComponentProperties();

    // カメラとゲーム連携の組込Propertyを登録する。
    void RegisterBuiltInCameraAndGameplayProperties();

    // 重複登録を防ぎ、各種IDから定義を定数時間で探すための索引を保持します。
    bool initialized_ = false;
    std::vector<EditorComponentDescriptor> components_;
    std::unordered_map<std::string, std::size_t> componentIndices_;
    std::vector<EditorPropertyDescriptor> properties_;
    std::unordered_map<std::string, std::size_t> propertyIndices_;
};

} // namespace engine
