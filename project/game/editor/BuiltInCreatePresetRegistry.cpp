#include "BuiltInCreatePresetRegistry.h"

#include "engine/graphics/3d/material/MaterialType.h"
#include <cstdint>
#include "EditorObjectFactoryRegistry.h"
#include "Object3D.h"
#include "Object3DCommon.h"
#include "engine/editor/assets/preset/PresetManager.h"
#include "json.hpp"

#include <array>
#include <fstream>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

using json = nlohmann::json;

namespace {
// 自動更新される組み込み定義でも、ユーザーの表示名・用途・お気に入りを保ちます。
void PreservePresetCatalogFields(const json& current, json& replacement) {
    // プリセット一覧の表示順や分類を再生成で失わないよう、従来の preset 接頭辞を持つ項目を移します。
    for (auto it = current.begin(); it != current.end(); ++it) {
        // キーの先頭が preset の場合だけ、旧設定のカタログ項目を優先してコピーする。
        if (it.key().rfind("preset", 0) == 0)
            replacement[it.key()] = it.value();
    }
}

// Factory で作った敵を組み込みテンプレートとして登録する。登録内容が変化したら true。
bool RegisterOrRefreshEnemyPreset(const std::string& presetName, std::unique_ptr<engine::Object3D> object, const std::string& displayName) {
    // 敵を生成できなければ、既存データを維持して登録を止める。
    if (!object) {
        return false;
    }

    engine::PresetManager* manager = engine::PresetManager::GetInstance();

    // 同じ名前が登録済みなら、まず自動更新してよい組み込み定義か調べる。
    if (manager->HasPreset(presetName)) {
        const json& current = manager->GetPreset(presetName);

        // 組み込みの印がないデータはユーザー側の内容として保護する。
        if (!current.value("builtinCreateTemplate", false)) {
            return false;
        }
    }

    // 組み込み定義だけを更新対象とし、ユーザーが同名で作った Preset は上書きしません。
    object->SetName(displayName);
    object->UpdateLocalMatrix();
    object->UpdateWorldMatrix();

    json data = object->ExportToJson();
    data["name"] = displayName;
    data["builtinCreateTemplate"] = true;

    // 再生成しても表示用メタデータは保ち、内容が同じなら不要な保存を避けます。
    if (manager->HasPreset(presetName))
        PreservePresetCatalogFields(manager->GetPreset(presetName), data);
    // 表示用の設定も含めて既存値と一致したら、保存対象にはしない。
    if (manager->HasPreset(presetName) && manager->GetPreset(presetName) == data) {
        return false;
    }

    manager->GetPreset(presetName) = data;
    return true;
}

bool RegisterPresetOnce(const std::string& presetName, std::unique_ptr<engine::Object3D> object, const std::string& displayName) {
    // 既存のユーザープリセットを保護し、未登録の内蔵テンプレートだけ追加する。
    if (!object || engine::PresetManager::GetInstance()->HasPreset(presetName)) {
        return false;
    }

    // 表示名と変形を確定した実体を、エディターから再生成できるJSON形式へ書き出します。
    object->SetName(displayName);
    object->UpdateLocalMatrix();
    object->UpdateWorldMatrix();

    json data = object->ExportToJson();
    data["name"] = displayName;
    data["builtinCreateTemplate"] = true;
    engine::PresetManager::GetInstance()->GetPreset(presetName) = data;
    return true;
}

// 用意済みの JSON を組み込みライブラリーへ登録する。ユーザー定義や同一内容の場合は false。
bool RegisterOrRefreshPresetData(const std::string& presetName, json data) {
    // 内蔵テンプレートだけ更新し、カタログ側の表示情報は維持する。
    engine::PresetManager* manager = engine::PresetManager::GetInstance();

    // 同名のデータがある場合は由来を確認し、更新前のカタログ設定を引き継ぐ。
    if (manager->HasPreset(presetName)) {
        const json& current = manager->GetPreset(presetName);

        // 元が組み込みテンプレートでなければ、置き換えを中止する。
        if (!current.value("builtinCreateTemplate", false)) {
            return false;
        }

        PreservePresetCatalogFields(current, data);

        // 引き継ぎ後の値まで一致すれば、再保存は不要。
        if (current == data) {
            return false;
        }
    }

    manager->GetPreset(presetName) = std::move(data);
    return true;
}

enum class Stage1PresetVariant {
    kDirect,
    kFixedPlatform,
};

// ステージ配置から生成ライブラリーへ取り込む定義。経路・対象 ID を引き継ぐかも個別に指定する。
struct Stage1PresetDefinition {
    const char* presetName;
    const char* sourceObjectName;
    const char* displayName;
    const char* section;
    const char* description;
    std::int32_t sectionOrder;
    std::int32_t presetOrder;
    bool preserveRecorder = false;
    bool preserveTargetId = false;
    Stage1PresetVariant variant = Stage1PresetVariant::kDirect;
};

// ステージ1の配置ファイルをオブジェクト名で索引化する。利用できない場合は空を返す。
std::unordered_map<std::string, json> LoadStage1PresetSources() {
    std::unordered_map<std::string, json> sources;
    std::ifstream file("Resources/json/3Dobject/stage1_object.json", std::ios::binary);

    // ステージ配置を開けない場合は空の参照表を返し、後続の個別登録を無理に行いません。
    if (!file.is_open()) {
        return sources;
    }

    try {
        json root;
        file >> root;

        // objects 配列を持たない配置形式は、取り込み元として扱わない。
        if (!root.contains("objects") || !root["objects"].is_array()) {
            return sources;
        }

        // 配置名をキーに、後続の Preset 定義が参照する元オブジェクトを探せるようにします。
        for (const json& object : root["objects"]) {
            // オブジェクト以外の要素は名前を読めないため飛ばす。
            if (!object.is_object()) {
                continue;
            }

            const std::string name = object.value("name", "");

            // 名前がある配置だけを参照候補とし、同名なら最初の配置を残す。
            if (!name.empty()) {
                sources.emplace(name, object);
            }
        }
    // 構造の不正で途中までしか読み込めなかった場合は、取得済みの配置も破棄します。
    } catch (...) {
        sources.clear();
    }

    return sources;
}

// ステージ1の実配置からScene固有IDと位置を外し、再配置可能な内蔵Presetへ変換します。
// 経路とリンク先IDだけは定義側の指定に従って保持します。
json BuildStage1PresetData(const json& source, const Stage1PresetDefinition& definition) {
    json data = source;

    // Scene固有の識別子と配置値を外し、安全な新規配置テンプレートへ変換する。
    data.erase("guid");
    data.erase("prefabInstance");
    data.erase("prefabObjectId");
    data["name"] = definition.displayName;
    data["position"] = { 0.0f, 0.0f, 0.0f };
    data["translate"] = { 0.0f, 0.0f, 0.0f };
    data["rotation"] = { 0.0f, 0.0f, 0.0f };
    data["rotate"] = { 0.0f, 0.0f, 0.0f };
    data["quaternion"] = { 0.0f, 0.0f, 0.0f, 1.0f };
    data["parentGuid"] = "";
    data["parentName"] = "";
    data["isLocked"] = false;
    data["myEventID"] = -1;

    // 収集物などで ID を持ち越す場合を除き、新規配置が既存 Event と接続しないよう解除します。
    if (!definition.preserveTargetId) {
        data["targetID"] = -1;
        // 新形式の GameplayLink がすでにあれば、その接続先も未設定へ戻す。
        if (data.contains("components") && data["components"].is_object() &&
            data["components"].contains("GameplayLink") &&
            data["components"]["GameplayLink"].is_object()) {
            data["components"]["GameplayLink"]["targetId"] = -1;
        }
    }

    // 移動床だけは記録経路を再利用します。その他は元ステージの軌道を引き継ぎません。
    if (!definition.preserveRecorder) {
        data["recorder"] = {
            { "isRecordLoop", false },
            { "isRecordRelative", false },
            { "recordPathName", "" }
        };
    }

    // 元が移動床でも固定足場 Preset では振る舞いと Recorder を取り除きます。
    if (definition.variant == Stage1PresetVariant::kFixedPlatform) {
        data["type"] = "Model";
        data["gimmickType"] = "";
        data["enemyType"] = "";
        data["itemType"] = "";
        data["isStatic"] = true;
        data.erase("param");
        data["recorder"] = {
            { "isRecordLoop", false },
            { "isRecordRelative", false },
            { "recordPathName", "" }
        };
    }

    data["builtinCreateTemplate"] = true;
    data["presetCollection"] = "Stage1";
    data["presetSection"] = definition.section;
    data["presetSectionOrder"] = definition.sectionOrder;
    data["presetOrder"] = definition.presetOrder;
    data["presetDescription"] = definition.description;
    data["presetSourceObject"] = definition.sourceObjectName;
    data["presetRecommended"] = true;
    return data;
}

// 元配置が存在する定義だけ登録・更新し、保存が必要な変更の有無を返します。
bool RegisterStage1LibraryPresets() {
    const std::unordered_map<std::string, json> sources = LoadStage1PresetSources();

    // 取り込める配置がない場合は、新規登録も更新も行わない。
    if (sources.empty()) {
        return false;
    }

    // カタログの表示順と元配置名をここで対応付けます。元配置がなければ該当 Preset は作りません。
    const std::vector<Stage1PresetDefinition> definitions = {
        {
            "Stage1/Terrain/FixedGardenPlatform",
            "Stage1_V4_MovingIntro_A",
            "庭園足場（固定）",
            "地形・足場",
            "標準サイズの見える足場。当たり判定込みで安全地帯や着地点に使えます。",
            100,
            100,
            false,
            false,
            Stage1PresetVariant::kFixedPlatform
        },
        {
            "Stage1/Gimmick/MovingPlatformHorizontal",
            "Stage1_V4_MovingIntro_A",
            "移動床（横移動）",
            "移動・床ギミック",
            "ステージ1の横移動記録を設定済み。配置後にGhost Recorderで軌道を調整できます。",
            200,
            200,
            true
        },
        {
            "Stage1/Gimmick/MovingPlatformVertical",
            "Stage1_V4_MovingIntro_C",
            "昇降リフト（上下移動）",
            "移動・床ギミック",
            "上下移動用のリフトモデルと記録を設定済み。高低差ルート向けです。",
            200,
            210,
            true
        },
        {
            "Stage1/Gimmick/BlinkPlatform",
            "Stage1_V4_BlinkFloor_Intro_01",
            "点滅床",
            "移動・床ギミック",
            "一定周期でON/OFFする庭園床。複数枚を並べて周期ルートを作れます。",
            200,
            220
        },
        {
            "Stage1/Gimmick/JumpFlipPair",
            "Stage1_RingCourt_EntryFlipPair_0",
            "ジャンプ反転床（青・赤ペア）",
            "移動・床ギミック",
            "ジャンプごとに中央の軸で板が反転。speedで回転速度、colorTypeで初期面を調整できます。",
            200,
            225
        },
        {
            "Stage1/Gimmick/LinkedCollapsePlatform",
            "Stage1_V4_LinkedFloor_Approach_01",
            "連動崩れ床",
            "移動・床ギミック",
            "自分IDと送信先IDを設定して順番に崩す床。連動ルート用です。",
            200,
            230
        },
        {
            "Stage1/Gimmick/DashPanel",
            "Stage1_V4_DashPanel_01",
            "ダッシュパネル",
            "移動・床ギミック",
            "進行方向が分かる専用モデルと加速設定を持つダッシュパネルです。",
            200,
            240
        },
        {
            "Stage1/Gimmick/GiantBreakGate",
            "Stage1_V4_GiantRushGate",
            "巨大スライム破壊ゲート",
            "攻略・進行",
            "巨大スライムの突進能力で壊す専用ゲート。能力ルートの出口向けです。",
            300,
            300
        },
        {
            "Stage1/Progress/Checkpoint",
            "Stage1_V4_Checkpoint_PreBoss",
            "チェックポイント",
            "攻略・進行",
            "復帰地点として使う発光チェックポイント。イベント設定を含みます。",
            300,
            310
        },
        {
            "Stage1/Progress/EntranceGate",
            "Stage1_EntranceGate",
            "ステージ入口ゲート",
            "攻略・進行",
            "ステージ開始演出で使用している王冠ゲートです。",
            300,
            320
        },
        {
            "Stage1/Progress/PrismBarrier",
            "Stage1_V4_PrismBarrier_East",
            "中ボス封鎖バリア",
            "攻略・進行",
            "クリスタルスライム戦で通路を封鎖する大型バリア。イベントIDは配置後に設定します。",
            300,
            330
        },
        {
            "Stage1/Collectible/Coin",
            "Stage1_V4_MovingGuide_01",
            "コイン（ルート誘導）",
            "収集物・誘導",
            "ステージ1標準サイズのコイン。進行方向やジャンプ軌道の誘導に使います。",
            400,
            400
        },
        {
            "Stage1/Collectible/StarCoin01",
            "Stage1_StarCoin_01",
            "スターコイン 1",
            "収集物・誘導",
            "ステージ内スターの1個目。取得番号1のリンク設定を保持しています。",
            400,
            410,
            false,
            true
        },
        {
            "Stage1/Collectible/StarCoin02",
            "Stage1_StarCoin_02",
            "スターコイン 2",
            "収集物・誘導",
            "ステージ内スターの2個目。取得番号2のリンク設定を保持しています。",
            400,
            420,
            false,
            true
        },
        {
            "Stage1/Collectible/StarCoin03",
            "Stage1_StarCoin_03",
            "スターコイン 3",
            "収集物・誘導",
            "ステージ内スターの3個目。取得番号3のリンク設定を保持しています。",
            400,
            430,
            false,
            true
        },
        {
            "Stage1/Decoration/SoftTree",
            "Stage1_Decor_V4_01",
            "庭園の樹木",
            "背景・装飾",
            "ルートの境界や視線誘導に使う、当たり判定なしの庭園樹木です。",
            500,
            500
        },
        {
            "Stage1/Decoration/RuinPillar",
            "Stage1_Decor_V4_02",
            "遺跡の柱",
            "背景・装飾",
            "高低差や曲がり角の目印に使う、当たり判定なしの遺跡柱です。",
            500,
            510
        },
        {
            "Stage1/Decoration/Brazier",
            "Stage1_EntryDecor_Brazier_1",
            "遺跡の篝火台",
            "背景・装飾",
            "入口や重要地点を強調する篝火台。炎エフェクトは別途配置します。",
            500,
            520
        },
    };

    // 選択した元データだけをテンプレート化し、変更の有無を上位の保存処理へ返します。
    bool changed = false;

    for (const Stage1PresetDefinition& definition : definitions) {
        const auto source = sources.find(definition.sourceObjectName);

        // 指定された元配置が欠けている定義は、代替を作らず飛ばす。
        if (source == sources.end()) {
            continue;
        }

        changed |= RegisterOrRefreshPresetData(
            definition.presetName,
            BuildStage1PresetData(source->second, definition));
    }

    return changed;
}

std::unique_ptr<engine::Object3D> CreateSpriteCardPreset(engine::Object3DCommon* common) {
    // 初期状態は白い板にし、配置後に任意の画像を張れる透過描画の設定を用意します。
    auto object = std::make_unique<engine::Object3D>();
    object->Initialize(common);
    object->SetClassName("Model");
    object->SetModel("Primitives/plane");
    object->SetName("SpriteCard_2_5D");
    object->SetScale({ 1.8f, 1.8f, 1.0f });
    object->SetTexture("Resources/sprite/common/white.png");
    object->SetBlendMode(engine::BlendMode::kNormal);
    object->SetMaterialType(engine::MaterialType::kStandard);
    object->SetColor({ 1.0f, 1.0f, 1.0f, 1.0f });
    object->SetEnableLighting(false);
    object->SetEnableEnvMap(false);
    object->SetEmissive(1.35f);
    object->SetCollisionAttribute(0);
    object->SetCollisionMask(0);

    // 2.5D 板は描画専用なので、既定の Collider と衝突カテゴリを持たせません。
    engine::ColliderConfig colliderConfig = object->GetColliderConfig();
    colliderConfig.type = engine::ColliderType::kNone;
    object->SetColliderConfig(colliderConfig);

    return object;
}
}

// ゲームの Factory とステージ1配置を使ってエディターの作成候補を登録し、必要な場合だけ保存する。
void BuiltInCreatePresetRegistry::EnsureRegistered(engine::Object3DCommon* common) {
    // モデルの初期化に必要な共通部が準備できるまでは登録を始めません。
    if (!common) {
        return;
    }

    bool changed = false;

    // Enemy は実体を再生成して組み込み Preset を更新します。
    const std::vector<std::pair<std::string, std::string>> enemies = {
        { "FireSlime", "ファイアスライム" },
        { "ThunderSlime", "サンダースライム" },
        { "WindSlime", "風スライム" },
        { "Slime", "ピンクスライム" },
        { "Bomb", "ボム" },
        { "Bomber", "ボムスライム" },
        { "GiantSlime", "巨大スライム" },
        { "PrismSlime", "プリズムスライム（中ボス）" },
        { "MagmaSlime", "マグマスライム（中ボス）" },
        { "FalseKingSlime", "偽王スライム（ステージ3ボス）" },
        { "RingBurner", "リングバーナー" },
    };

    for (const auto& [type, label] : enemies) {
        changed |= RegisterOrRefreshEnemyPreset("Builtin/Enemy/" + type,
            engine::EditorObjectFactoryRegistry::Create(engine::EditorObjectFactoryRegistry::Kind::kEnemy, type, common), label);
    }

    // Gimmick は初回だけ登録し、Editor 上で編集した内容を以後の起動で保持します。
    for (const auto& type : engine::EditorObjectFactoryRegistry::GetTypes(engine::EditorObjectFactoryRegistry::Kind::kGimmick)) {
        // 既存Presetのために同じギミックや内部エフェクトを毎回生成しません。
        if (engine::PresetManager::GetInstance()->HasPreset("Builtin/Gimmick/" + type.id)) continue;
        changed |= RegisterPresetOnce("Builtin/Gimmick/" + type.id,
            engine::EditorObjectFactoryRegistry::Create(engine::EditorObjectFactoryRegistry::Kind::kGimmick, type.id, common), type.displayName);
    }

    // コピー台は一台ごとに配置・移動できるよう、通常の五能力を個別Presetにします。
    constexpr std::array<std::pair<const char*, const char*>, 5> kCopyStations = {{
        {"Slime", "コピー台・ピンク"},
        {"FireSlime", "コピー台・炎"},
        {"ThunderSlime", "コピー台・雷"},
        {"WindSlime", "コピー台・風"},
        {"Bomber", "コピー台・ボム"},
    }};
    for (const auto& [copyType, label] : kCopyStations) {
        // 設定済みの能力別プリセットを保持するため、同名があれば台を生成しない。
        if (engine::PresetManager::GetInstance()->HasPreset("Builtin/Gimmick/CopyMemoryStation/" + std::string(copyType))) continue;
        auto station = engine::EditorObjectFactoryRegistry::Create(
            engine::EditorObjectFactoryRegistry::Kind::kGimmick, "CopyMemoryStation", common);
        // 共通のコピー台を生成できなかった能力については、登録を省く。
        if (!station) {
            continue;
        }
        // 単体のコピー台には選択された能力だけを設定し、残りの枠を空にします。
        if (!station->GetParameters()) {
            station->ResetParameters();
        }
        station->SetParameter(&engine::EntityParameter::copyMemoryTypeA, copyType);
        station->SetParameter(&engine::EntityParameter::copyMemoryTypeB, {});
        station->SetParameter(&engine::EntityParameter::copyMemoryTypeC, {});
        station->SetParameter(&engine::EntityParameter::copyMemoryTypeD, {});
        station->SetModel("Gimmicks/copy_memory_station_single");
        changed |= RegisterPresetOnce("Builtin/Gimmick/CopyMemoryStation/" + std::string(copyType),
                                      std::move(station), label);
    }

    // 単体 Preset と Stage1 の配置由来 Preset を追加し、実変更があったときだけ書き出します。
    changed |= RegisterPresetOnce("Builtin/Utility/SpriteCard2_5D", CreateSpriteCardPreset(common), "2.5Dスプライト板");
    changed |= RegisterStage1LibraryPresets();

    // 少なくとも1件の登録内容が変わった場合だけ全プリセットを書き出す。
    if (changed) {
        engine::PresetManager::GetInstance()->SaveAll();
    }
}
