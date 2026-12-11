#include "engine/graphics/3d/material/MaterialType.h"
#include <cstdint>
#include "MaterialInstance.h"

#include "Object3D.h"
#include "engine/graphics/3d/MeshRenderer.h"
#include "engine/graphics/3d/material/ShaderMaterialRegistry.h"
#include "json.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <unordered_set>

namespace {
namespace fs = std::filesystem;
using json = nlohmann::json;

// パスの冗長な区切りや相対要素を整理し、表示と比較に使う表記へ揃える。
std::string NormalizePath(const fs::path& path) {
    return path.lexically_normal().generic_string();
}

void SetError(std::string* destination, const std::string& message) {
    // エラー文の受け取り先が指定されている場合だけ、メッセージを格納する。
    if (destination) {
        *destination = message;
    }
}

bool ReadVector2(const json& value, engine::Vector2& destination) {
    // 配列でなければ、または二成分に満たなければ、現在の値を維持する。
    if (!value.is_array() || value.size() < 2)
        return false;
    destination = { value[0].get<float>(), value[1].get<float>() };
    return true;
}

bool ReadVector4(const json& value, engine::Vector4& destination) {
    // RGBA の四成分が取れない形なら、継承した色をそのまま残す。
    if (!value.is_array() || value.size() < 4)
        return false;
    destination = {
        value[0].get<float>(), value[1].get<float>(),
        value[2].get<float>(), value[3].get<float>()
    };

    return true;
}

template <typename T>
// JSONに非nullの項目があるときだけ継承済みの材質値を置き換えます。
void ReadValue(const json& source, const char* key, T& destination) {
    // 子が項目を省略した場合や null の場合は、親の値を維持する。
    if (source.contains(key) && !source[key].is_null()) {
        destination = source[key].get<T>();
    }
}

// 親から継承した材質値を維持し、子JSONにある項目だけ上書きします。
void OverlayMaterial(const json& source, engine::MaterialInstanceData& material) {
    ReadValue(source, "displayName", material.displayName);
    // 色が記述されている場合だけ、RGBA 配列としての読み込みを試す。
    if (source.contains("color"))
        ReadVector4(source["color"], material.color);
    ReadValue(source, "blendMode", material.blendMode);
    // 子のJSONに材質番号があるときだけ、親から継承した材質を置き換える。
    if (source.contains("materialType") && !source["materialType"].is_null()) {
        material.materialType = static_cast<engine::MaterialType>(source["materialType"].get<std::int32_t>());
    }
    ReadValue(source, "shaderMaterialId", material.shaderMaterialId);
    ReadValue(source, "metallic", material.metallic);
    ReadValue(source, "roughness", material.roughness);
    ReadValue(source, "emissive", material.emissive);
    ReadValue(source, "vegetationBrightness", material.vegetationBrightness);
    ReadValue(source, "enableLighting", material.enableLighting);
    ReadValue(source, "enableNormalMap", material.enableNormalMap);
    ReadValue(source, "enableEnvMap", material.enableEnvMap);
    ReadValue(source, "envIntensity", material.envIntensity);
    ReadValue(source, "texturePath", material.texturePath);
    ReadValue(source, "normalMapPath", material.normalMapPath);
    ReadValue(source, "ormMapPath", material.ormMapPath);
    // タイリングが記述されている場合だけ、二成分の設定として読み込む。
    if (source.contains("textureTiling"))
        ReadVector2(source["textureTiling"], material.textureTiling);
    ReadValue(source, "autoTextureTiling", material.autoTextureTiling);

    // special が存在し、オブジェクトになっている場合だけ、水面・特殊効果の項目を上書きする。
    if (!source.contains("special") || !source["special"].is_object())
        return;
    const json& special = source["special"];
    ReadValue(special, "waveSpeed", material.waveSpeed);
    ReadValue(special, "waveHeight", material.waveHeight);
    ReadValue(special, "waveFrequency", material.waveFrequency);
    ReadValue(special, "flowSpeedX", material.flowSpeedX);
    ReadValue(special, "flowSpeedY", material.flowSpeedY);
    ReadValue(special, "effectType", material.effectType);
    ReadValue(special, "effectScale", material.effectScale);
    ReadValue(special, "effectSoftness", material.effectSoftness);
    ReadValue(special, "effectIntensity", material.effectIntensity);
    ReadValue(special, "billboardScale", material.billboardScale);
    ReadValue(special, "effectScaleX", material.effectScaleX);
    ReadValue(special, "effectScaleY", material.effectScaleY);
    ReadValue(special, "effectScaleZ", material.effectScaleZ);
}

fs::path ResolveBasePath(const fs::path& ownerPath, const std::string& baseAsset) {
    // 作業ディレクトリから参照できるパスを優先し、次に子アセットからの相対パスを試す。
    fs::path basePath(baseAsset);
    // 絶対パスか作業ディレクトリから存在するパスなら、そのまま親の候補にする。
    if (basePath.is_absolute() || fs::exists(basePath))
        return basePath;
    const fs::path relativeToOwner = ownerPath.parent_path() / basePath;
    // 子アセットと同じフォルダーを基準に見つかった場合は、そちらを使う。
    if (fs::exists(relativeToOwner))
        return relativeToOwner;
    return basePath;
}

// 親材質を再帰的に読み込み、循環と過度な継承深度を拒否します。
bool LoadResolvedInternal(
    const fs::path& assetPath,
    engine::MaterialInstanceData& material,
    std::unordered_set<std::string>& loading,
    std::int32_t depth,
    std::string* errorMessage) {
    // 継承の深さと再帰経路を制限し、循環または異常に長い参照を拒否する。
    if (depth > 16) {
        SetError(errorMessage, "Material Instanceの継承が16段を超えています: " + NormalizePath(assetPath));
        return false;
    }

    const std::string normalizedPath = NormalizePath(assetPath);

    // 現在の再帰経路だけを記録し、親子の循環参照を検出する。
    if (!loading.insert(normalizedPath).second) {
        SetError(errorMessage, "Material Instanceの継承が循環しています: " + normalizedPath);
        return false;
    }

    // 途中で失敗したときは経路集合から現在のパスを外し、次回の読み込みに影響させない。
    std::ifstream file(assetPath);

    // ファイルを開けなければ、再帰経路から現在の項目を除いて失敗を返す。
    if (!file) {
        loading.erase(normalizedPath);
        SetError(errorMessage, "Material Instanceを開けません: " + normalizedPath);
        return false;
    }

    json root;
    try {
        file >> root;
    }
    catch (const std::exception& exception) {
        loading.erase(normalizedPath);
        SetError(errorMessage, "Material Instance JSONが不正です: " + std::string(exception.what()));
        return false;
    }

    // JSON のルートがオブジェクトでなければ、継承の指定や材質項目を読み取れない。
    if (!root.is_object()) {
        loading.erase(normalizedPath);
        SetError(errorMessage, "Material InstanceのルートはObjectである必要があります: " + normalizedPath);
        return false;
    }

    const std::string baseAsset = root.value("baseAsset", "");

    // 親の解決済み値へ子の明示フィールドを重ねる。
    // 親アセットの指定がある場合は、子より先に親の値を読み込む。
    if (!baseAsset.empty()) {
        // 親を解決できなければ子の設定に進まず、失敗を呼出元へ返す。
        if (!LoadResolvedInternal(ResolveBasePath(assetPath, baseAsset), material, loading, depth + 1, errorMessage)) {
            loading.erase(normalizedPath);
            return false;
        }
    }

    // 親の解決を終えたあと、子の共通項目とpropertiesを重ねる。
    material.version = root.value("version", material.version);
    material.baseAsset = baseAsset;
    // 新形式はpropertiesの中、旧形式はルート直下の値を使います。親から受け取った値への上書き順は同じです。
    const json& properties = root.contains("properties") && root["properties"].is_object()
        ? root["properties"] : root;
    OverlayMaterial(properties, material);
    loading.erase(normalizedPath);
    return true;
}
}

namespace engine {

MaterialInstanceData MaterialInstanceAsset::Capture(const engine::Object3D& object) {
    MaterialInstanceData material;

    // Object3D の共通材質から、色・テクスチャ・照明などを取得する。
    material.color = object.GetColor();
    material.blendMode = static_cast<std::int32_t>(object.GetBlendMode());
    material.materialType = object.GetMaterialType();
    material.shaderMaterialId = object.GetShaderMaterialId();
    material.metallic = object.GetMetallic();
    material.roughness = object.GetRoughness();
    material.emissive = object.GetEmissive();
    material.vegetationBrightness = object.GetVegetationBrightness();
    material.enableLighting = object.GetEnableLighting();
    material.enableNormalMap = object.GetEnableNormalMap();
    material.enableEnvMap = object.GetEnableEnvMap();
    material.envIntensity = object.GetEnvIntensity();
    material.texturePath = object.GetTexturePath();
    material.normalMapPath = object.GetNormalMapPath();
    material.ormMapPath = object.GetOrmMapPath();
    material.textureTiling = object.GetTextureTiling();
    material.autoTextureTiling = object.GetAutoTextureTiling();

    // Rendererが特殊GPUパラメータを持つ場合だけ追加項目を取得する。
    if (const engine::MeshRenderer* renderer = object.GetMeshRenderer()) {
        // 特殊材質のバッファがある場合だけ、波や流れの値も取り出す。
        if (const engine::MeshRenderer::WaterParamForGpu* special = renderer->GetWaterParamData()) {
            material.waveSpeed = special->waveSpeed;
            material.waveHeight = special->waveHeight;
            material.waveFrequency = special->waveFrequency;
            material.flowSpeedX = special->flowSpeedX;
            material.flowSpeedY = special->flowSpeedY;
            material.effectType = special->effectType;
            material.effectScale = special->effectScale;
            material.effectSoftness = special->effectSoftness;
            material.effectIntensity = special->effectIntensity;
            material.billboardScale = special->billboardScale;
            material.effectScaleX = special->effectScaleX;
            material.effectScaleY = special->effectScaleY;
            material.effectScaleZ = special->effectScaleZ;
        }
    }

    return material;
}

void MaterialInstanceAsset::Apply(const MaterialInstanceData& material, engine::Object3D& object) {
    // Setter を通して Object3D の材質・テクスチャ・照明の設定を更新する。
    object.SetColor(material.color);
    object.SetBlendMode(static_cast<BlendMode>(std::clamp(material.blendMode, 0, 5)));
    object.SetMaterialType(material.materialType);
    // 追加シェーダーIDの受け付け可否は材質番号で決まるので、番号を確定してから適用します。
    object.SetShaderMaterialId(material.shaderMaterialId);
    object.SetMetallic(material.metallic);
    object.SetRoughness(material.roughness);
    object.SetEmissive(material.emissive);
    object.SetVegetationBrightness(material.vegetationBrightness);
    object.SetEnableLighting(material.enableLighting);
    object.SetEnableNormalMap(material.enableNormalMap);
    object.SetEnableEnvMap(material.enableEnvMap);
    object.SetEnvIntensity(material.envIntensity);
    object.SetTexture(material.texturePath);
    object.SetNormalMap(material.normalMapPath);
    object.SetOrmMap(material.ormMapPath);
    object.SetTextureTiling(material.textureTiling);
    object.SetAutoTextureTiling(material.autoTextureTiling);

    // 特殊パラメータはRendererのGPU用データに対応するものだけ反映する。
    if (engine::MeshRenderer* renderer = object.GetMeshRenderer()) {
        // GPU 用データが作成されている場合だけ、特殊効果の値を書き込む。
        if (engine::MeshRenderer::WaterParamForGpu* special = renderer->GetWaterParamData()) {
            special->waveSpeed = material.waveSpeed;
            special->waveHeight = material.waveHeight;
            special->waveFrequency = material.waveFrequency;
            special->flowSpeedX = material.flowSpeedX;
            special->flowSpeedY = material.flowSpeedY;
            special->effectType = material.effectType;
            special->effectScale = material.effectScale;
            special->effectSoftness = material.effectSoftness;
            special->effectIntensity = material.effectIntensity;
            special->billboardScale = material.billboardScale;
            special->effectScaleX = material.effectScaleX;
            special->effectScaleY = material.effectScaleY;
            special->effectScaleZ = material.effectScaleZ;
        }
    }
}

bool MaterialInstanceAsset::LoadResolved(
    const std::string& assetPath,
    MaterialInstanceData& material,
    std::string* errorMessage) {
    // 空パスでは読み込み先を解決できないため、エラーを返す。
    if (assetPath.empty()) {
        SetError(errorMessage, "Material Instanceのパスが空です。");
        return false;
    }

    material = MaterialInstanceData{};
    std::unordered_set<std::string> loading;
    // 親から順に値を解決できなかった場合は、シェーダーの検証へ進まない。
    if (!LoadResolvedInternal(fs::path(assetPath), material, loading, 0, errorMessage))
        return false;
    // 予約済み番号との併用と未登録IDを拒否し、書かれた材質を描画側で解決できることを確認します。
    if (!material.shaderMaterialId.empty() &&
        (material.materialType != engine::MaterialType::kStandard || !ShaderMaterialRegistry::Instance().Find(material.shaderMaterialId))) {
        SetError(errorMessage, "Shader Material IDが未登録か、材質番号と併用されています: " + material.shaderMaterialId);
        return false;
    }
    return true;
}

bool MaterialInstanceAsset::Save(
    const std::string& assetPath,
    const MaterialInstanceData& material,
    std::string* errorMessage) {
    // 保存名が空欄では書き込み先を決められないので、先に検証する。
    if (assetPath.empty()) {
        SetError(errorMessage, "Material Instanceの保存先が空です。");
        return false;
    }

    // 保存先の階層を作ってから、通常項目と特殊項目をJSONにまとめる。
    const fs::path path(assetPath);
    std::error_code error;

    // ファイル名に親フォルダーが付いている場合は、その階層を作成する。
    if (!path.parent_path().empty()) {
        fs::create_directories(path.parent_path(), error);
    }

    // フォルダー作成時にエラーがあれば、ファイルを書き込まず失敗を返す。
    if (error) {
        SetError(errorMessage, "Material Instanceの保存フォルダーを作れません: " + error.message());
        return false;
    }

    json properties;
    properties["displayName"] = material.displayName;
    properties["color"] = { material.color.x, material.color.y, material.color.z, material.color.w };
    properties["blendMode"] = material.blendMode;
    properties["materialType"] = ToMaterialId(material.materialType);
    // 派生したShader Materialを使わない場合も空文字を保存して上書きする。
    properties["shaderMaterialId"] = material.shaderMaterialId;
    properties["metallic"] = material.metallic;
    properties["roughness"] = material.roughness;
    properties["emissive"] = material.emissive;
    properties["vegetationBrightness"] = material.vegetationBrightness;
    properties["enableLighting"] = material.enableLighting;
    properties["enableNormalMap"] = material.enableNormalMap;
    properties["enableEnvMap"] = material.enableEnvMap;
    properties["envIntensity"] = material.envIntensity;
    properties["texturePath"] = material.texturePath;
    properties["normalMapPath"] = material.normalMapPath;
    properties["ormMapPath"] = material.ormMapPath;
    properties["textureTiling"] = { material.textureTiling.x, material.textureTiling.y };
    properties["autoTextureTiling"] = material.autoTextureTiling;
    properties["special"] = {
        { "waveSpeed", material.waveSpeed },
        { "waveHeight", material.waveHeight },
        { "waveFrequency", material.waveFrequency },
        { "flowSpeedX", material.flowSpeedX },
        { "flowSpeedY", material.flowSpeedY },
        { "effectType", material.effectType },
        { "effectScale", material.effectScale },
        { "effectSoftness", material.effectSoftness },
        { "effectIntensity", material.effectIntensity },
        { "billboardScale", material.billboardScale },
        { "effectScaleX", material.effectScaleX },
        { "effectScaleY", material.effectScaleY },
        { "effectScaleZ", material.effectScaleZ }
    };

    // 親アセットを指定した場合も、現在値はpropertiesとして保存する。
    json root;
    root["assetType"] = "MaterialInstance";
    root["version"] = material.version;
    // 親の参照を保持している場合は、現在値と別に baseAsset として記録する。
    if (!material.baseAsset.empty())
        root["baseAsset"] = material.baseAsset;
    root["properties"] = std::move(properties);

    std::ofstream file(path);

    // 出力を開けない場合は、ファイルへの書き込みを開始しない。
    if (!file) {
        SetError(errorMessage, "Material Instanceを書き込めません: " + NormalizePath(path));
        return false;
    }

    file << root.dump(2) << '\n';
    return true;
}

std::vector<std::string> MaterialInstanceAsset::Discover(const std::string& rootDirectory) {
    std::vector<std::string> assets;
    std::error_code error;
    const fs::path root(rootDirectory);
    // 素材を探すルートが存在しない場合は、空一覧を返す。
    if (!fs::exists(root, error))
        return assets;

    // 拡張子で候補だけを集め、内容がMaterialInstanceかどうかはここでは判定しない。
    for (fs::recursive_directory_iterator iterator(root, error), end; iterator != end && !error; iterator.increment(error)) {
        // 通常ファイルで、拡張子が小文字の .json の項目だけを候補にする。
        if (!iterator->is_regular_file() || iterator->path().extension() != ".json")
            continue;
        assets.push_back(NormalizePath(iterator->path()));
    }

    std::sort(assets.begin(), assets.end());
    return assets;
}


bool Object3D::ApplyMaterialInstance(const std::string& assetPath, std::string* errorMessage) {
    // 継承を解決した材質が読めた場合だけ適用し、参照パスを更新する。
    MaterialInstanceData material;

    // 継承やシェーダー設定の検証に失敗した場合は、Object 側の材質と参照先を変更しない。
    if (!MaterialInstanceAsset::LoadResolved(assetPath, material, errorMessage)) {
        return false;
    }

    MaterialInstanceAsset::Apply(material, *this);
    materialInstancePath_ = std::filesystem::path(assetPath).lexically_normal().generic_string();
    return true;
}

bool Object3D::SaveMaterialInstance(const std::string& assetPath, std::string* errorMessage) {
    // 現在の材質を保存できた場合だけ、Objectの参照先を新しいアセットへ切り替える。
    MaterialInstanceData material = MaterialInstanceAsset::Capture(*this);
    material.displayName = std::filesystem::path(assetPath).stem().string();

    // 保存に失敗した場合は、Object の参照先を現在のまま残す。
    if (!MaterialInstanceAsset::Save(assetPath, material, errorMessage)) {
        return false;
    }

    materialInstancePath_ = std::filesystem::path(assetPath).lexically_normal().generic_string();
    return true;
}

} // namespace engine
