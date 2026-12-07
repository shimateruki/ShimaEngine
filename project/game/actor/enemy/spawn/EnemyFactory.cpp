#include "engine/graphics/3d/material/MaterialType.h"
#include <cstdint>
#include "game/actor/enemy/spawn/EnemyFactory.h"
#include "EnemySlime.h"
#include "EnemyBomb.h"
#include "EnemyFireSlime.h"
#include "EnemyThunderSlime.h"
#include "EnemyWindSlime.h"
#include "EnemyGiantSlime.h"
#include "game/actor/enemy/boss/prism/EnemyPrismSlime.h"
#include "game/actor/enemy/boss/magma/EnemyMagmaSlime.h"
#include "game/actor/enemy/boss/false_king/EnemyFalseKingSlime.h"
#include "EnemyRingBurner.h"
#include <EnemyBomber.h>
#include "game/system/rules/GameplayStatusManager.h"
#include <algorithm>
#include <iterator>
#include <optional>
#include <string_view>

namespace {

// 敵ID、生成方法、配置時のモデルと共通上書き用の材質を同じ行で管理する。
struct EnemyTypeEntry {
    std::string_view id;
    std::unique_ptr<BaseEnemy> (*create)(engine::Object3DCommon*, const char*);
    const char* model;
    std::optional<engine::MaterialType> defaultMaterial;
};

template <class Enemy>
std::unique_ptr<BaseEnemy> CreateEnemyWithModel(engine::Object3DCommon* common, const char* model) {
    auto enemy = std::make_unique<Enemy>();
    enemy->Initialize(common, model);
    return enemy;
}

// 個別材質を持つ敵は材質の上書きを省略し、Initializeで設定した材質を使用する。
constexpr EnemyTypeEntry kEnemyTypes[] = {
    {"Slime", CreateEnemyWithModel<EnemySlime>, "Characters/slime_pink", engine::MaterialType::kSlimeSoft},
    {"Bomb", CreateEnemyWithModel<EnemyBomb>, "Gimmicks/blob", std::nullopt},
    {"Bomber", CreateEnemyWithModel<EnemyBomber>, "Characters/slime_black", engine::MaterialType::kSlimeSoft},
    {"FireSlime", CreateEnemyWithModel<EnemyFireSlime>, "Characters/slime_red", engine::MaterialType::kSlimeSoft},
    {"ThunderSlime", CreateEnemyWithModel<EnemyThunderSlime>, "Characters/slime_yellow", engine::MaterialType::kSlimeSoft},
    {"WindSlime", CreateEnemyWithModel<EnemyWindSlime>, "Characters/slime_wind", engine::MaterialType::kSlimeSoft},
    {"GiantSlime", CreateEnemyWithModel<EnemyGiantSlime>, "Characters/slime", engine::MaterialType::kSlimeSoft},
    {"PrismSlime", CreateEnemyWithModel<EnemyPrismSlime>, "Characters/prism_slime", engine::MaterialType::kPrismCrystal},
    {"MagmaSlime", CreateEnemyWithModel<EnemyMagmaSlime>, "Characters/magma_slime", std::nullopt},
    {"FalseKingSlime", CreateEnemyWithModel<EnemyFalseKingSlime>, "Characters/false_king_slime", engine::MaterialType::kSlimeSoft},
    {"RingBurner", CreateEnemyWithModel<EnemyRingBurner>, "Characters/ring_burner", std::nullopt},
};

} // namespace

EnemyFactory* EnemyFactory::GetInstance() {
    // 生成経路を一つにまとめ、敵タイプの登録先を共有する。
    static EnemyFactory sInstance;
    return &sInstance;
}

// 敵タイプ名ごとに専用クラスを生成します。共通ステータスはGameplayStatusManagerが設定します。
std::unique_ptr<BaseEnemy> EnemyFactory::CreateEnemy(const std::string& enemyName, engine::Object3DCommon* common) {
    const auto entry = std::ranges::find(kEnemyTypes, std::string_view(enemyName), &EnemyTypeEntry::id);
    // 旧データで未知の種別を指定していても、配置位置を確認できる仮の敵を返す。
    if (entry == std::end(kEnemyTypes)) {
        auto enemy = CreateEnemyWithModel<BaseEnemy>(common, "Primitives/cube");
        enemy->SetEnemyType("");
        return enemy;
    }

    auto enemy = entry->create(common, entry->model);
    enemy->SetEnemyType(enemyName);
    enemy->SetClassName("Enemy");

    // マグマの複数PBR材質など、独自材質は個別の初期化結果を優先する。
    if (entry->defaultMaterial) {
        enemy->SetMaterialType(*entry->defaultMaterial);
    }

    // 設定の照合に敵IDを使うため、IDと標準材質を確定してからステータスを適用する。
    auto* statusManager = GameplayStatusManager::GetInstance();
    statusManager->Initialize();
    statusManager->ApplyEnemyStatus(enemy.get(), true);
    return enemy;
}
