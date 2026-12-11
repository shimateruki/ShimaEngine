#pragma once

#include "Event.h"
#include "engine/utility/math/Math.h"
#include <memory>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>
#include <utility>

class BaseEnemy;
namespace engine { class BaseScene; }
struct EnemyAttackDefinition;
namespace engine { class Object3D; class ParticleSystem; }
using PreviewEnemySpawn = std::function<void(std::unique_ptr<BaseEnemy>)>;

// 一回の準備・更新にだけ渡す非所有参照です。生成物の所有権はspawn経由でSceneへ移します。
struct EnemyAttackPreviewContext {
    engine::Object3D* target = nullptr;
    engine::ParticleSystem* particles = nullptr;
    engine::Vector3 ground{};
    std::string optionId;
    bool preparationOnly = false; // 準備だけの呼出しか。通常の毎フレーム再生と同じ処理を重ねないために使う。
};

// 保存用の攻撃定義とは分離した、プレビュー専用の追加確認項目です。
struct EnemyAttackPreviewOption {
    std::string id;
    std::string displayName;
    float targetDistance = 6.0f; // 確認用の対象距離（ワールド単位）。
    std::function<float()> duration;
    bool suppressProfile = false;
};

// 敵の実装はゲーム側のコールバックへ閉じ込め、エディターは種類名で分岐しません。
struct EnemyAttackPreviewDescriptor {
    std::string type;
    std::string displayName;
    std::function<bool(BaseEnemy&, const std::string&)> selectAttack;
    std::function<const char*(const BaseEnemy&)> phaseName;
    std::function<bool(const EnemyAttackDefinition*, bool)> canEditSequence;
    std::function<void(BaseEnemy&, const EnemyAttackPreviewContext&)> prepare;
    std::function<void(BaseEnemy&, PreviewEnemySpawn)> connectSpawns;
    std::function<bool(BaseEnemy&, float, const EnemyAttackPreviewContext&)> updateInteraction;
    bool canAuthor = false;
    bool supportsPlayerBinding = false;
    bool supportsActorControl = false;
    std::string sequenceHelp;
    DamageType damageType = DamageType::kPhysical;
    float targetDistance = 6.0f;
    float duration = 4.6f;
    std::vector<EnemyAttackPreviewOption> options;
};

// 関連：ゲーム側の登録関数とActorDebugPanelをつなぎ、敵固有処理をコールバックとして保持する。
// 主な入口：Register / Find / FindOption
class EnemyAttackPreviewRegistry {
public:
    // ステータス編集対象の内部タイプIDと、一覧へ表示する名前。
    struct StatusTarget { std::string type, displayName; };

    // 編集内容と保存先はゲーム側に任せます。空のtypeはPlayer共通値を表します。
    struct StatusEditor {
        std::function<std::vector<StatusTarget>()> targets;
        std::function<bool(engine::BaseScene*, const std::string&)> draw;
        std::function<void()> savePending;
    };
    // 共通のステータス編集サービスをゲーム側の実装へ差し替える。登録情報は値で保持する。
    static void RegisterStatusEditor(StatusEditor editor) { StatusServices() = std::move(editor); }
    static const StatusEditor& GetStatusEditor() { return StatusServices(); }

    // 一括検証後に追記します。不正な登録や重複では、既存の一覧を変更しません。
    static bool Register(std::vector<EnemyAttackPreviewDescriptor> entries) {
        std::unordered_set<std::string> types;
        for (const auto& entry : Entries()) types.insert(entry.type);
        for (const auto& entry : entries) {
            // 敵タイプ、表示名、技を選ぶ処理は必須。同じ敵タイプの重複も受け付けない。
            if (entry.type.empty() || entry.displayName.empty() || !entry.selectAttack ||
                !types.insert(entry.type).second) return false;
            // 同じ敵の中で確認モードIDが重複しないよう、型ごとに別の集合で検証します。
            std::unordered_set<std::string> options;
            for (const auto& option : entry.options) {
                // 追加の確認項目にはID、表示名、再生尺の取得処理が揃っている必要があり、同じ敵内のID重複も拒否する。
                if (option.id.empty() || option.displayName.empty() || !option.duration ||
                    !options.insert(option.id).second) return false;
            }
        }
        // 全候補を検証できたときだけ一覧へ移し、途中で失敗した型が残らないようにします。
        for (auto& entry : entries) Entries().push_back(std::move(entry));
        return true;
    }

    static const std::vector<EnemyAttackPreviewDescriptor>& GetEntries() { return Entries(); }

    // 未登録なら nullptr。定義は内部一覧の借用参照で、追加登録後は取得し直す。
    static const EnemyAttackPreviewDescriptor* Find(const std::string& type) {
        // 対象の敵タイプが登録されている場合だけ、対応するプレビュー設定を借用する。
        for (const auto& entry : Entries()) if (entry.type == type) return &entry;
        return nullptr;
    }

    static const EnemyAttackPreviewOption* FindOption(const std::string& type, const std::string& id) {
        // 指定した敵が登録済みの場合だけ、その敵の追加モードを検索する。
        if (const auto* entry = Find(type))
            // 追加モードのIDが一致した項目だけを返す。
            for (const auto& option : entry->options) if (option.id == id) return &option;
        return nullptr;
    }

private:
    static StatusEditor& StatusServices() {
        static StatusEditor sEditor;
        return sEditor;
    }
    static std::vector<EnemyAttackPreviewDescriptor>& Entries() {
        static std::vector<EnemyAttackPreviewDescriptor> sEntries;
        return sEntries;
    }
};
