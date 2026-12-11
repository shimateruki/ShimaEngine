#define NOMINMAX
#include <cstdint>
#include "game/scene/gameplay/GamePlayScene.h"
#include "game/actor/gimmick/movement/GimmickPlayerCannon.h"
#include "ParticleCommon.h"
#include "Text.h"
#include "game/ui/ControlsGuideOverlay.h"
#include "game/ui/PauseMenuOverlay.h"
#include "game/ui/SettingsMenuOverlay.h"
#include "game/ui/SaveIndicatorOverlay.h"
#include "ScenePreloader.h"
#include "SceneController.h"
#include "SceneManager.h"
#include "GimmickStageGate.h"

#include "AudioPlayer.h"
#include "game/system/combat/BulletManager.h"
#include "engine/editor/graphics/camera/CameraEditor.h"
#include "CameraManager.h"
#include "CollisionManager.h"
#include "DebrisEffectManager.h"
#include "game/system/rules/EventManager.h"
#include "Fade.h"
#include "game/system/progress/GameDataManager.h"
#include "game/system/progress/StarCoinPresentation.h"
#include "game/actor/gimmick/trigger/GimmickArenaEncounter.h"
#include "game/actor/enemy/boss/magma/MagmaAttackVfx.h"
#include "game/actor/enemy/boss/core/MidbossEncounterEffects.h"
#include <string_view>
#include "game/system/rules/GameRule.h"
#include "GpuParticleManager.h"
#include "game/system/scene/LevelLoader.h"
#include "LightEditor.h"
#include "LightManager.h"
#include "Log.h"
#include "game/system/combat/LockOnSystem.h"
#include "MeshEffectManager.h"
#include "Object3D.h"
#include "Object3DCommon.h"
#include "game/system/scene/ObjectManager.h"
#include "ParticleManager.h"
#include "ParticleSystem.h"
#include "Skybox.h"
#include "Sprite.h"
#include "SpriteCommon.h"
#include "game/system/progress/StageManager.h"
#include "TextureManager.h"
#include "VfxSequencer.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace {

// ここはエフェクト定義の所有リストです。Stage JSONに現れない攻撃演出も、
// 初回発動時のファイル読込を避けるためGameplay開始前に登録します。
constexpr const char* kGameplayMeshEffectsToPreload[] = {
    // 爆発と通常／属性ダメージ。
    "Resources/json/effect/shared/effect_bakuhatu.json",
    "Resources/json/effect/shared/effect_bomb_core_flash.json",
    "Resources/json/effect/shared/effect_bomb_shockwave_ring.json",
    "Resources/json/effect/shared/effect_damage_puni_flash.json",
    "Resources/json/effect/shared/effect_damage_puni_ring.json",
    "Resources/json/effect/shared/effect_damage_galaxy_core_flash.json",
    "Resources/json/effect/shared/effect_damage_galaxy_star_slash.json",
    "Resources/json/effect/shared/effect_damage_galaxy_impact_ring.json",
    "Resources/json/effect/shared/effect_hitfx_kickpunch_center_flash.json",
    "Resources/json/effect/shared/effect_hitfx_kickpunch_star_burst.json",
    "Resources/json/effect/shared/effect_hitfx_kickpunch_ground_glow.json",
    "Resources/json/effect/shared/effect_hitfx_kickpunch_shock_arc.json",
    "Resources/json/effect/shared/effect_hitfx_kickpunch_thin_streak.json",

    // 雷の常時表現、予兆、回避、着弾。
    "Resources/json/effect/shared/effect_thunder_slime_constant_aura.json",
    "Resources/json/effect/shared/effect_player_thunder_warning.json",
    "Resources/json/effect/shared/effect_player_thunder_bolt.json",
    "Resources/json/effect/shared/effect_player_thunder_core.json",
    "Resources/json/effect/shared/effect_player_thunder_impact_ring.json",
    "Resources/json/effect/player/copy/thunder/effect_player_thunder_evade_trail.json",
    "Resources/json/effect/player/copy/thunder/effect_player_thunder_evade_cross.json",
    "Resources/json/effect/player/copy/thunder/effect_player_thunder_evade_seal.json",
    "Resources/json/effect/player/copy/thunder/effect_player_thunder_evade_burst.json",
    "Resources/json/effect/enemy/thunder_slime/effect_thunder_charge_ground.json",
    "Resources/json/effect/shared/effect_thunder_scorch_mark.json",

    // 中ボスの召喚・結界と撃破時の共通演出。
    "Resources/json/effect/enemy/prism_slime/effect_prism_spike_ground_flash.json",
    "Resources/json/effect/enemy/prism_slime/effect_prism_arena_seal_ring.json",
    "Resources/json/effect/enemy/prism_slime/effect_prism_midboss_summon_pillar.json",
    "Resources/json/effect/enemy/prism_slime/effect_prism_arena_release_wave.json",
    "Resources/json/effect/shared/effect_enemy_defeat_core_flash.json",
    "Resources/json/effect/shared/effect_enemy_defeat_pop_ring.json",

    // 運搬した敵とピンク形態の攻撃。
    "Resources/json/effect/shared/effect_carry_bomber_throw_burst.json",
    "Resources/json/effect/player/base/effect_carry_eye_charge_ring.json",
    "Resources/json/effect/player/base/effect_carry_eye_beam_muzzle.json",
    "Resources/json/effect/player/base/effect_carry_bat_glide_ring.json",
    "Resources/json/effect/shared/effect_pink_slime_charge_pulse_ring.json",
    "Resources/json/effect/player/copy/pink/effect_pink_slime_charge_core_flash.json",
    "Resources/json/effect/player/copy/pink/effect_pink_slime_charge_vortex_streak.json",
    "Resources/json/effect/player/copy/pink/effect_pink_slime_launch_kick_ring.json",
    "Resources/json/effect/player/copy/pink/effect_pink_slime_apex_focus_flash.json",
    "Resources/json/effect/shared/effect_pink_slime_dive_streak.json",
    "Resources/json/effect/shared/effect_pink_slime_landing_burst_ring.json",
    "Resources/json/effect/player/copy/pink/effect_pink_slime_landing_core_flash.json",
    "Resources/json/effect/player/copy/pink/effect_pink_slime_landing_shock_arc.json",

    // ステージ進行で使用するゲート、王冠、ゴール、チェックポイント。
    "Resources/json/effect/shared/effect_warp_gate_floor.json",
    "Resources/json/effect/shared/effect_warp_gate_pillar.json",
    "Resources/json/effect/shared/effect_crown_idle_shell.json",
    "Resources/json/effect/shared/effect_crown_get_flash_ring.json",
    "Resources/json/effect/shared/effect_goal_clear_gold_ring.json",
    "Resources/json/effect/shared/effect_goal_clear_gold_pillar.json",
    "Resources/json/effect/shared/effect_goal_clear_silver_ring.json",
    "Resources/json/effect/shared/effect_goal_clear_silver_pillar.json",
    "Resources/json/effect/player/copy/thunder/effect_player_thunder_discharge_charge.json",
    "Resources/json/effect/player/copy/thunder/effect_player_thunder_discharge_burst.json",
    "Resources/json/effect/player/copy/fire/effect_player_fire_blaze_trail.json",
    "Resources/json/effect/player/copy/fire/effect_player_fire_blaze_core.json",
    "Resources/json/effect/player/copy/fire/effect_player_fire_blaze_burst.json",
    "Resources/json/effect/player/copy/fire/effect_player_fire_blaze_body.json",
    "Resources/json/effect/player/copy/fire/effect_player_fire_blaze_ground_wake.json",
    "Resources/json/effect/player/copy/pink/effect_player_pink_straight_arc.json",
    "Resources/json/effect/player/copy/pink/effect_player_pink_straight_impact.json",
    "Resources/json/effect/player/copy/pink/effect_player_pink_bounce_launch.json",
    "Resources/json/effect/player/copy/pink/effect_player_pink_bounce_land.json",
    "Resources/json/effect/player/base/effect_player_base_bash_arc.json",
    "Resources/json/effect/player/base/effect_player_base_bash_impact.json",
    "Resources/json/effect/player/base/effect_player_base_press_impact.json",
    "Resources/json/effect/shared/effect_checkpoint_activate_ring.json",
    "Resources/json/effect/shared/effect_checkpoint_idle_ring.json",
    "Resources/json/effect/shared/effect_checkpoint_activate_pillar.json",
    "Resources/json/effect/shared/effect_copy_memory_transfer_ring.json",
    "Resources/json/effect/shared/effect_copy_memory_transfer_pillar.json",

    // プレイヤーの防御・設置・変身・風移動。
    "Resources/json/effect/player/copy/pink/effect_player_pink_guard_start.json",
    "Resources/json/effect/player/copy/pink/effect_player_pink_guard_shell.json",
    "Resources/json/effect/player/copy/pink/effect_player_pink_guard_release.json",
    "Resources/json/effect/shared/effect_player_bomb_place.json",
    "Resources/json/effect/shared/effect_player_bomb_blast_jump.json",
    "Resources/json/effect/shared/effect_player_bomb_blast_jump_trail.json",
    "Resources/json/effect/shared/effect_player_bomb_blast_jump_land.json",
    "Resources/json/effect/player/copy/bomb/effect_player_bomb_morph_pulse.json",
    "Resources/json/effect/player/copy/fire/effect_player_fire_morph_pulse.json",
    "Resources/json/effect/player/copy/wind/effect_player_wind_morph_pulse.json",
    "Resources/json/effect/shared/effect_wind_gust_ring.json",
    "Resources/json/effect/shared/effect_player_wind_updraft_spiral.json",
    "Resources/json/effect/shared/effect_player_wind_updraft_spiral_counter.json",
    "Resources/json/effect/shared/effect_player_wind_soar_launch.json",
    "Resources/json/effect/shared/effect_player_wind_slow_fall.json",
    "Resources/json/effect/shared/effect_player_wind_soar_land.json",

    // リングバーナーの溜め・放出・攻撃の輪を事前に読み込みます。
    "Resources/json/effect/enemy/ring_burner/effect_ring_burner_charge.json",
    "Resources/json/effect/enemy/ring_burner/effect_ring_burner_launch.json",
    "Resources/json/effect/enemy/ring_burner/effect_ring_burner_wave.json",
    "Resources/json/effect/enemy/ring_burner/effect_ring_burner_wave_heat.json"};

// GPU粒子はMeshEffectと読込経路が異なるため、同名の攻撃に属しても別一覧で管理します。
constexpr const char* kGameplayGpuParticlePresetsToPreload[] = {starCoinPresentation::kSilverIdle,
                                                                starCoinPresentation::kSilverGet,
                                                                "shared/hit_bomb_fire_core",
                                                                "shared/hit_bomb_flash_core",
                                                                "shared/hit_bomb_fire_mushroom",
                                                                "shared/hit_bomb_fire_sparks",
                                                                "shared/hit_bomb_golden_sparks",
                                                                "shared/hit_bomb_black_smoke",
                                                                "shared/hit_bomb_orange_smoke",
                                                                "shared/hit_bomb_gray_smoke",

                                                                // 命中、撃破、運搬時の粒子。
                                                                "shared/hit_damage_puni_mist",
                                                                "shared/hit_damage_puni_splash",
                                                                "shared/hit_damage_pop_stars",
                                                                "shared/hit_damage_galaxy_streaks",
                                                                "shared/hit_damage_galaxy_glints",
                                                                "shared/hitfx_kickpunch_spark_particles",
                                                                "shared/hitfx_kickpunch_thin_streaks",
                                                                "shared/enemy_defeat_pop_smoke",
                                                                "shared/enemy_defeat_smoke_trail",
                                                                "shared/enemy_defeat_gold_stars",
                                                                "shared/enemy_defeat_rainbow_twinkles",
                                                                "shared/enemy_defeat_after_twinkle",
                                                                "shared/hit_enemy_ability",
                                                                "shared/hit_pull_bind",
                                                                "shared/hit_pull_catch",
                                                                "shared/hit_slime_elastic",
                                                                "player/base/player_base_bash_droplets",
                                                                "player/base/player_base_press_splash",
                                                                // いかだの着水と水柱の飛沫。使うシーンで事前に確保する。
                                                                "shared/raft_water_landing",
                                                                "shared/raft_water_spray",
                                                                "shared/hit_throw_slam_dust",
                                                                "shared/carry_bomber_throw_sparks",
                                                                "player/base/carry_eye_charge_sparks",
                                                                "player/base/carry_eye_beam_sparks",
                                                                "player/base/carry_bat_glide_wisp",

                                                                // 雷・プリズム・火の敵攻撃と状態異常。
                                                                "enemy/thunder_slime/thunder_slime_aura",
                                                                "enemy/thunder_slime/thunder_slime_radial_charge",
                                                                "shared/thunder_slime_charge",
                                                                "shared/thunder_slime_discharge",
                                                                "shared/thunder_slime_idle_spark",
                                                                "shared/player_thunder_strike_impact",
                                                                "player/copy/thunder/player_thunder_evade_sparks",
                                                                "enemy/prism_slime/prism_slime_charge",
                                                                "shared/prism_slime_pulse",
                                                                "enemy/prism_slime/prism_spell_motes",
                                                                "enemy/prism_slime/prism_chant_glints",
                                                                "enemy/prism_slime/prism_lance_release",
                                                                "enemy/prism_slime/prism_spike_warning",
                                                                "enemy/prism_slime/prism_spike_burst",
                                                                "enemy/prism_slime/prism_spike_shatter",
                                                                "shared/fire_slime_breath",
                                                                "shared/fire_slime_breath_embers",
                                                                "shared/fire_slime_cast",
                                                                "shared/fireball_trail_flame",
                                                                "shared/cannon_burning_flame",
                                                                "shared/fireball_trail_embers",
                                                                "shared/fireball_impact_flame",
                                                                "shared/fireball_impact_sparks",
                                                                "enemy/fire_slime/fire_slime_head_flame",
                                                                "enemy/fire_slime/fire_slime_head_embers",
                                                                "shared/status_burning_flame",
                                                                "player/copy/fire/hit_player_fire_flame",
                                                                "player/copy/fire/hit_player_fire_embers",
                                                                "shared/hit_player_explosion_core",
                                                                "shared/hit_player_explosion_sparks",
                                                                "shared/hit_player_explosion_smoke",

                                                                // プレイヤーの移動、王冠、ゴール、各コピー能力。
                                                                "player/base/player_jump_dust",
                                                                "shared/player_land_dust",
                                                                "shared/crown_get_burst",
                                                                "shared/crown_get_rays",
                                                                "shared/crown_get_twinkle_fountain",
                                                                "shared/crown_get_afterglow",
                                                                "shared/crown_idle_twinkle",
                                                                "shared/crown_idle_sparkle",
                                                                "player/copy/crown/crown_goal_idle_sparkle",
                                                                "shared/goal_clear_gold_burst",
                                                                "shared/goal_clear_gold_motes",
                                                                "shared/goal_clear_silver_burst",
                                                                "shared/goal_clear_silver_motes",
                                                                "player/copy/thunder/player_thunder_discharge_charge",
                                                                "player/copy/thunder/player_thunder_discharge_burst",
                                                                "player/copy/fire/player_fire_blaze_trail",
                                                                "player/copy/fire/player_fire_blaze_burst",
                                                                "player/copy/pink/player_pink_straight_splash",
                                                                "player/copy/pink/player_pink_bounce_droplets",
                                                                "player/copy/pink/pink_slime_morph_glint",
                                                                "shared/player_bomb_place_fuse",
                                                                "shared/player_bomb_blast_jump",
                                                                "player/copy/bomb/player_bomb_morph_aura",
                                                                "player/copy/fire/player_fire_morph_aura",
                                                                "player/copy/wind/player_wind_morph_aura",
                                                                "shared/player_wind_updraft",
                                                                "shared/player_wind_dash",
                                                                "player/copy/wind/player_wind_lift_burst",
                                                                "player/copy/wind/player_wind_lift_glide",
                                                                "shared/wind_slime_gust_impact",

                                                                // チェックポイント、記憶台、リングバーナー。
                                                                "shared/checkpoint_active_motes",
                                                                "shared/copy_memory_transfer_sparks",
                                                                "shared/checkpoint_flag_capture_stars",
                                                                "enemy/ring_burner/ring_burner_charge_sparks",
                                                                "enemy/ring_burner/ring_burner_discharge_embers",

                                                                // マグマと偽王の多段攻撃。途中の演出段階も先読みします。
                                                                "enemy/magma_slime/magma_slime_core_embers",
                                                                "enemy/magma_slime/magma_slime_charge",
                                                                magmaAttackVfx::kMortar.defaultName,
                                                                "enemy/magma_slime/magma_slime_impact",
                                                                "enemy/magma_slime/magma_slime_rush_wake",
                                                                "shared/magma_slime_rush_splash",
                                                                "enemy/magma_slime/magma_slime_slam_burst",
                                                                "enemy/magma_slime/magma_slime_geyser_burst",
                                                                "enemy/magma_slime/magma_slime_geyser_stream",
                                                                "enemy/magma_slime/magma_slime_spiral_surge",
                                                                "enemy/magma_slime/magma_slime_spiral_trail",
                                                                "player/copy/crown/player_crown_melee_flash",
                                                                "player/copy/crown/player_crown_melee_sparks",
                                                                "player/copy/crown/player_crown_melee_shards",
                                                                "player/copy/crown/player_crown_portal_dust",
                                                                "player/copy/crown/player_crown_portal_exit",
                                                                "player/copy/crown/player_crown_charge",
                                                                "player/copy/crown/player_crown_ready",
                                                                "player/copy/crown/player_crown_muzzle",
                                                                "player/copy/crown/player_crown_muzzle_full",
                                                                "player/copy/crown/player_crown_launch_streak",
                                                                "player/copy/crown/player_crown_trail",
                                                                "player/copy/crown/player_crown_impact",
                                                                "player/copy/crown/player_crown_impact_full",
                                                                "player/copy/crown/player_crown_impact_sparks",
                                                                "player/copy/crown/player_crown_impact_shards",
                                                                "player/copy/crown/player_crown_dissolve_flakes",
                                                                "enemy/false_king/false_king_intro_wisp",
                                                                "enemy/false_king/false_king_intro_gold",
                                                                "enemy/false_king/false_king_charge",
                                                                "enemy/false_king/false_king_lance_trail",
                                                                "enemy/false_king/false_king_lance_impact",
                                                                "enemy/false_king/false_king_astral_reaver_charge",
                                                                "enemy/false_king/false_king_astral_reaver_trail",
                                                                "enemy/false_king/false_king_astral_reaver_impact",
                                                                "enemy/false_king/false_king_nightfall_lances_charge",
                                                                "enemy/false_king/false_king_nightfall_lances_trail",
                                                                "enemy/false_king/false_king_nightfall_lances_impact",
                                                                "shared/false_king_rush_wake",
                                                                "enemy/false_king/false_king_shockwave",
                                                                "enemy/false_king/false_king_shockwave_charge_ring",
                                                                "enemy/false_king/false_king_dominion"};

// マグマの技で指定された粒子を、シーンの読込と実行時の先読みへ渡す。
std::vector<std::string> LoadMagmaAttackPresets() {
    EnemyAttackProfile profile;
    EnemyAttackProfile::LoadCachedForEnemy("MagmaSlime", profile);

    // 技の設定から解決したプリセット名を、共通の先読み一覧にも今回の追加一覧にもない場合だけ拾う。
    std::vector<std::string> names;
    names.reserve(magmaAttackVfx::kProfilePresets.size());
    for (const auto& preset : magmaAttackVfx::kProfilePresets) {
        const std::string_view name = preset.Resolve(profile.FindAttack(preset.attackId));
        const auto end = std::end(kGameplayGpuParticlePresetsToPreload);
        if (std::find(std::begin(kGameplayGpuParticlePresetsToPreload), end, name) == end &&
            std::find(names.begin(), names.end(), name) == names.end()) {
            names.emplace_back(name);
        }
    }
    return names;
}

// VFX Sequenceは個々の粒子・メッシュを束ねる発火順を持つため、素材とは別にロードします。
const auto& GameplayVfxSequencesToPreload() {
    const auto& prism = MidbossEncounterEffects::Prism();
    const auto& magma = MidbossEncounterEffects::Magma();
    static const std::string kSequences[] = {
        "shared/bomb_explosion_cue",
        "player/base/player_base_bash_hit_cue",
        "player/base/player_base_press_enemy_hit_cue",
        "player/base/player_base_press_land_cue",
        "player/copy/pink/player_pink_bounce_slam_cue",
        "player/copy/fire/player_fire_dash_hit_cue",
        "player/copy/wind/player_wind_soar_land_cue",
        "shared/damage_puni_burst_cue",
        "shared/enemy_defeat_pop_cue",
        "shared/slime_elastic_hit_cue",
        "shared/pull_bind_cue",
        "shared/pull_catch_cue",
        "shared/throw_slam_cue",
        "shared/enemy_ability_hit_cue",

        // 王冠取得とゴールの色違いは個別シーケンスです。
        "shared/crown_get_cue",
        "shared/crown_get_clear_cue",
        "shared/crown_result_cue",
        "shared/crown_victory_land_cue",
        "shared/crown_get_clear_silver_cue",
        "shared/crown_get_silver_cue",
        "shared/crown_result_silver_cue",
        "shared/crown_victory_land_silver_cue",
        "shared/crown_victory_land_slime_cue",
        "shared/crown_result_slime_cue",

        // ボス部屋の封鎖から解放、チェックポイントまで。
        prism.seal,
        prism.appearance,
        prism.release,
        magma.seal,
        magma.appearance,
        magma.release,
        "enemy/false_king/false_king_appear_cue",
        "enemy/false_king/false_king_phase_shift_cue",
        "enemy/false_king/false_king_dominion_cue",
        "shared/checkpoint_activate_cue",
        "shared/checkpoint_idle_cue",
        "shared/copy_memory_station_activate_cue"
    };
    return kSequences;
}

// 破片はGPU粒子とは別のランタイムで生成され、最初の衝突で待たないよう予熱します。
constexpr const char* kGameplayDebrisPresetsToPreload[] = {"shared/bomb_hit_fragment_burst",
                                                           "shared/cannon_shell_basalt_shatter",
                                                           "shared/cannon_shell_ember_shatter",
                                                           "enemy/prism_slime/prism_crystal_shatter",
                                                           "shared/throw_slam_pebble_burst",
                                                           "player/copy/pink/pink_slime_charge_pebble_pull",
                                                           "player/copy/pink/pink_slime_landing_pebble_burst",
                                                           "shared/rock_burst",
                                                           "shared/small_pebble_scatter",
                                                           "shared/wood_splinter_burst"};
} // namespace

// 非同期ロードは段階ごとに依存を満たしてから進めます。再入場時の状態復元はロード完了後に行います。

engine::SceneLoadManifest GamePlayScene::BuildAsyncLoadManifest() const {
    // Scene Assetの空でない配置パスを優先する。通常のステージ入場ではStageManagerの有効な番号から選ぶ。
    // ここで列挙するのは「ロード画面中に読ませる」対象で、ゲーム中の使用可否ではありません。
    engine::SceneLoadManifest manifest;

    bool preloadMovieSkip = GetSceneLoadContext().sceneAssetId == "stage3";
    std::string objectLayoutPath = "Resources/json/3Dobject/stage1.json";
    std::string spriteLayoutPath = "Resources/json/sprite/stage1_sprite.json";
    std::string skyboxPath = GetSceneLoadContext().skyboxPath;

    // Scene Assetの指定があれば、ObjectとSpriteそれぞれについて明示された配置だけを採用する。
    if (HasSceneAssetContext()) {
        if (!GetSceneLoadContext().objectLayoutPath.empty()) {
            objectLayoutPath = GetSceneLoadContext().objectLayoutPath;
        }

        if (!GetSceneLoadContext().spriteLayoutPath.empty()) {
            spriteLayoutPath = GetSceneLoadContext().spriteLayoutPath;
        }
    } else {
        const auto& stages = StageManager::GetInstance()->GetStages();
        const std::int32_t stageIndex = StageManager::GetInstance()->GetCurrentStageIndex();

        // ステージ番号が一覧の範囲内なら、対応する配置を採用する。空のSkybox指定もこの段階で補う。
        if (stageIndex >= 0 && stageIndex < static_cast<std::int32_t>(stages.size())) {
            preloadMovieSkip = stages[stageIndex].id == "stage3";
            objectLayoutPath = stages[stageIndex].levelPath;
            spriteLayoutPath = stages[stageIndex].spritePath;

            if (skyboxPath.empty()) {
                skyboxPath = stages[stageIndex].skyboxPath;
            }
        }
    }

    // 配置JSONと常設HUDは生成の前提です。ステージごとのSpriteは上で解決したパスを使います。
    manifest.AddObjectLayout(objectLayoutPath);
    manifest.AddSpriteLayout(spriteLayoutPath);
    // ステージ3だけ、初回の入場カットより先に確認画面と選択色を読み込む。
    if (preloadMovieSkip) {
        manifest.AddSpriteLayout(SkipConfirmationOverlay::kMovieLayoutPath);
        manifest.AddTexture("Resources/sprite/ui/settings/settings_footer_button_selected.png");
    }
    manifest.AddSpriteLayout(GimmickStageGate::kEntryPromptLayout);
    manifest.AddSpriteLayout("Resources/json/sprite/gameplayHUD.json");
    manifest.AddSpriteLayout("Resources/json/sprite/controlsGuide.json");
    manifest.AddJson("Resources/json/animator/player_slime.json");
    manifest.AddJson("Resources/json/cinematic/goal_clear.json");

    // 実行時の管理器ごとに読込APIが違うため、同じ演出でも種類別にManifestへ登録します。
    for (const char* presetName : kGameplayGpuParticlePresetsToPreload) {
        manifest.AddJson("Resources/json/gpu_particles/" + std::string(presetName) + ".json");
    }

    for (const auto& presetName : LoadMagmaAttackPresets()) {
        manifest.AddJson("Resources/json/gpu_particles/" + presetName + ".json");
    }

    for (const char* path : kGameplayMeshEffectsToPreload) {
        manifest.AddJson(path);
    }

    for (const char* presetName : kGameplayDebrisPresetsToPreload) {
        manifest.AddJson("Resources/json/debris/" + std::string(presetName) + ".json");
    }

    for (const auto& sequenceName : GameplayVfxSequencesToPreload()) {
        manifest.AddJson("Resources/json/vfx_sequence/" + sequenceName + ".json");
    }

    // 操作ガイドとコピー能力HUDの画像はcontrolsGuide.jsonの参照から収集します。
    // 演出カメラやゴール画面で使う固定素材は、Scene JSONに参照がなくても必要です。
    manifest.AddTexture("Resources/sprite/common/circle2.png");
    manifest.AddTexture("Resources/sprite/common/white.png");
    manifest.AddTexture("Resources/sprite/ui/hud/lockOn.png");
    manifest.AddTexture("Resources/sprite/effect/dash_panel_speed_lines.png");
    manifest.AddTexture(skyboxPath.empty() ? "Resources/output_skybox.dds" : skyboxPath);
    manifest.AddTexture("Resources/sprite/particle/glow_core.png");
    manifest.AddTexture("Resources/sprite/particle/diamond_shard.png");
    manifest.AddTexture("Resources/sprite/effect/prism/prism_spell_circle.dds");
    manifest.AddTexture("Resources/sprite/effect/prism/prism_spike_ground_flash.dds");
    manifest.AddModel("Gimmicks/checkpoint_beacon_active");
    manifest.AddModel("Effects/prism_crystal_spike");
    manifest.AddModel("Effects/prism_crystal_fragment_a");
    manifest.AddModel("Effects/prism_crystal_fragment_b");
    manifest.AddModel("Effects/prism_crystal_fragment_c");
    manifest.AddTexture("Resources/sprite/fade/fade_sparkle.png");
    manifest.AddTexture("Resources/sprite/ui/result/clear/slime_letters/letter_s.png");
    manifest.AddTexture("Resources/sprite/ui/result/clear/slime_letters/letter_t.png");
    manifest.AddTexture("Resources/sprite/ui/result/clear/slime_letters/letter_a.png");
    manifest.AddTexture("Resources/sprite/ui/result/clear/slime_letters/letter_g.png");
    manifest.AddTexture("Resources/sprite/ui/result/clear/slime_letters/letter_e.png");
    manifest.AddTexture("Resources/sprite/ui/result/clear/slime_letters/letter_c.png");
    manifest.AddTexture("Resources/sprite/ui/result/clear/slime_letters/letter_l.png");
    manifest.AddTexture("Resources/sprite/ui/result/clear/slime_letters/letter_r.png");
    manifest.AddTexture("Resources/sprite/ui/result/clear/returning_select_text.png");

    // BGMはScene Assetの指定を優先する。空欄なら有効なステージ番号に紐づくBGMを使う。
    std::string preloadBgmPath = GetSceneLoadContext().bgmPath;

    if (preloadBgmPath.empty()) {
        const auto& preloadStages = StageManager::GetInstance()->GetStages();
        const std::int32_t preloadStageIndex = StageManager::GetInstance()->GetCurrentStageIndex();

        if (preloadStageIndex >= 0 && preloadStageIndex < static_cast<std::int32_t>(preloadStages.size())) {
            preloadBgmPath = preloadStages[preloadStageIndex].bgmPath;
        }
    }

    // いずれかでBGMパスが確定した場合だけ、先読み一覧へ登録する。
    if (!preloadBgmPath.empty()) {
        manifest.AddAudio(preloadBgmPath);
    }

    return manifest;
}

void GamePlayScene::Initialize() {
    // 同期起動時も段階ロードと同じ依存順を通す。
    BeginLoadingInitialize();

    while (!InitializeLoadingStep()) {
    }
}

void GamePlayScene::BeginLoadingInitialize() {
    // 再入場時にロード進捗と開始演出を両方戻します。演出側を残すと、
    // 新しい配置ができる前に前ステージの門・カメラを参照してしまいます。
    loadingInitializePhase_ = LoadingPhase::kSelectStage;
    loadingInitializeItemIndex_ = 0;
    loadingInitializeCompletedUnits_ = 0;
    loadingStageObjectsStarted_ = false;
    stageCoinPickups_ = 0;
    stageElapsedSeconds_ = 0.0;
    goalResultClearSeconds_ = 0;
#ifdef USE_IMGUI
    pendingDebugTeleport_.reset();
#endif
    stageEntryPresentationActive_ = false;
    stageEntryPresentationPending_ = true;
    stageEntryPresentationCompleted_ = false;
    stageEntryRuntimeWasPlaying_ = false;
    stageEntryPlayerEmergenceStarted_ = false;
    stageEntryPresentationTimer_ = 0.0f;
    stageEntryPresentationRetryTimer_ = 0.0f;
    stageEntryGate_ = nullptr;

    // 固定段階の完了通知14件に、1件ずつ処理する素材の件数を足す。マグマの追加粒子一式は固定の1件に含める。
    // フェーズ追加時はInitializeLoadingStepのcompleteUnitとの対応も更新が必要です。
    loadingInitializeTotalUnits_ =
        14 + std::size(kGameplayGpuParticlePresetsToPreload) + std::size(kGameplayMeshEffectsToPreload) +
        std::size(kGameplayDebrisPresetsToPreload) + std::size(GameplayVfxSequencesToPreload());
}

// 段階初期化を進め、まだ作業が残る間はfalse、最後の段階を終えたらtrueを返す。
bool GamePlayScene::InitializeLoadingStep() {
    // 1回の呼び出しで原則1単位だけ進め、ロード画面の描画機会を残します。
    // 配列を使い切った境界だけ同じ呼び出しで次のフェーズへ進むため、
    // 各caseのreturn/continueは進捗表示と依存順の両方に関わります。
    auto completeUnit = [this]() { ++loadingInitializeCompletedUnits_; };

    for (;;) {
        switch (loadingInitializePhase_) {
        // ステージの選択と描画基盤を先に確定します。後続のObject生成はこれらを借用します。
        case LoadingPhase::kSelectStage:
            // エディターから開いたシーンを、通常のステージ選択より優先する。
            if (HasSceneAssetContext()) {
                StageManager::GetInstance()->SetCurrentStageById(GetSceneLoadContext().sceneAssetId);
            }

            LoadGoalPresentationTuning();
            loadingInitializePhase_ = LoadingPhase::kCoreSystems;
            completeUnit();
            return false;

        case LoadingPhase::kCoreSystems:
            // 選択したステージの設定から、後続の描画とオブジェクトに必要なシステムを準備する。
            InitializeCoreSystems(StageManager::GetInstance()->GetCurrentStage());
            loadingInitializePhase_ = LoadingPhase::kSceneParticles;
            completeUnit();
            return false;

        case LoadingPhase::kSceneParticles:
            // 配置の生成前にシーンの粒子システムを作り、演出が同じ生成先を参照できるようにする。
            InitializeSceneParticles();

            loadingInitializePhase_ = LoadingPhase::kObjectSystems;
            completeUnit();
            return false;

        case LoadingPhase::kObjectSystems:
            // プレイヤーやカメラが使うオブジェクト管理を、ステージ配置の復元より先に用意する。
            InitializeGameplayObjectSystems();
            loadingInitializePhase_ = LoadingPhase::kGpuParticleRuntime;
            completeUnit();
            return false;

        case LoadingPhase::kGpuParticleRuntime:
            // 管理器本体を初期化してから、各素材を1件ずつ登録します。
            InitializeGameplayParticleRuntime();
            loadingInitializePhase_ = LoadingPhase::kGpuParticlePresets;
            loadingInitializeItemIndex_ = 0;
            completeUnit();
            return false;

        case LoadingPhase::kGpuParticlePresets:
            // GPU粒子は通常のプリセットを1件ずつ準備し、リストが尽きたらマグマの技設定からも取り込む。
            if (loadingInitializeItemIndex_ < std::size(kGameplayGpuParticlePresetsToPreload)) {
                engine::GpuParticleManager::GetInstance()->PreloadPresetSystem(
                    kGameplayGpuParticlePresetsToPreload[loadingInitializeItemIndex_++]);
                completeUnit();
                return false;
            }

            loadingInitializePhase_ = LoadingPhase::kMeshEffects;
            loadingInitializeItemIndex_ = 0;
            engine::GpuParticleManager::GetInstance()->PreloadPresetSystems(LoadMagmaAttackPresets());
            completeUnit();
            return false;

        case LoadingPhase::kMeshEffects:
            // メッシュエフェクトを1件ずつ先読みする。リスト終了時は作業件数を増やさず次の段階へ渡す。
            if (loadingInitializeItemIndex_ < std::size(kGameplayMeshEffectsToPreload)) {
                engine::MeshEffectManager::GetInstance()->PreloadEffect(
                    kGameplayMeshEffectsToPreload[loadingInitializeItemIndex_++]);
                completeUnit();
                return false;
            }

            loadingInitializePhase_ = LoadingPhase::kDebrisRuntime;
            loadingInitializeItemIndex_ = 0;
            continue;

        case LoadingPhase::kDebrisRuntime:
            // 次の段階で破片の素材を先読みできるよう、先に破片の生成先を初期化する。
            InitializeGameplayDebrisRuntime();
            loadingInitializePhase_ = LoadingPhase::kDebrisPresets;
            loadingInitializeItemIndex_ = 0;
            completeUnit();
            return false;

        case LoadingPhase::kDebrisPresets:
            // 破片の予熱は1件ずつ数え、一覧が終わったら同じ呼び出しで次の段階へ進む。
            if (loadingInitializeItemIndex_ < std::size(kGameplayDebrisPresetsToPreload)) {
                engine::DebrisEffectManager::GetInstance()->PrewarmPreset(
                    kGameplayDebrisPresetsToPreload[loadingInitializeItemIndex_++]);
                completeUnit();
                return false;
            }

            loadingInitializePhase_ = LoadingPhase::kVfxSequences;
            loadingInitializeItemIndex_ = 0;
            continue;

        case LoadingPhase::kVfxSequences:
            // VFXシーケンスを一覧の末尾まで1件ずつ読み、すべて終えたらSkyboxの準備へ進む。
            if (loadingInitializeItemIndex_ < std::size(GameplayVfxSequencesToPreload())) {
                engine::VfxSequencer sequence;
                sequence.Load(GameplayVfxSequencesToPreload()[loadingInitializeItemIndex_++]);
                completeUnit();
                return false;
            }

            loadingInitializePhase_ = LoadingPhase::kSkybox;
            loadingInitializeItemIndex_ = 0;
            continue;

        case LoadingPhase::kSkybox:
            // Skyboxと実配置は先読みが済んでから作ります。
            InitializeGameplaySkybox();
            loadingInitializePhase_ = LoadingPhase::kStageObjects;
            completeUnit();
            return false;

        case LoadingPhase::kStageObjects:
            // この段階の最初の呼び出しでだけ読込器を作り、次の呼び出しからも同じ復元処理を継続する。
            if (!loadingStageObjectsStarted_) {
                levelLoader_ = std::make_unique<LevelLoader>();
                levelLoader_->BeginObjectLayoutLoad(
                    this, StageManager::GetInstance()->GetCurrentStage().levelPath);
                loadingStageObjectsStarted_ = true;
            }

            // 一度に最大4件ずつ生成を進め、復元が途中なら王冠や取得状態の反映を次回まで待つ。
            if (!levelLoader_->ContinueObjectLayoutLoad(this, 4)) {
                return false;
            }

            // 配置をすべて復元してから、王冠とスターコインに取得状況を反映する。
            ApplyGoalCrownState();
            ApplyStageStarCoinState();
            loadingInitializePhase_ = LoadingPhase::kSpritesAndView;
            completeUnit();
            return false;

        case LoadingPhase::kSpritesAndView:
            // Objectの生成完了後にSpriteとHUDを作ることで、Player参照とSceneの表示値を使えます。
            LoadCurrentStageSpritesAndView(StageManager::GetInstance()->GetCurrentStage());
            loadingInitializePhase_ = LoadingPhase::kHud;
            completeUnit();
            return false;

        case LoadingPhase::kHud:
            // Spriteが読み込まれた後で、HUDの更新先を配置済みの部品に結び付ける。
            InitializeGameplayHUD();
            loadingInitializePhase_ = LoadingPhase::kOverlays;
            completeUnit();
            return false;

        case LoadingPhase::kOverlays:
            // HUDに続いて、ポーズや操作ガイドのオーバーレイを作る。
            InitializeGameplayOverlays();
            loadingInitializePhase_ = LoadingPhase::kSceneController;
            completeUnit();
            return false;

        case LoadingPhase::kSceneController: {
            // Scene Asset側の任意Controllerが未登録なら、操作不能を避けるためDEFAULTへ戻します。
            const std::string controllerName =
                GetSceneLoadContext().controllerName.empty() ? "DEFAULT" : GetSceneLoadContext().controllerName;
            sceneController_ = SceneControllerFactory::GetInstance()->Create(controllerName);

            // 未登録の名前では標準操作を使えるようにする。
            if (!sceneController_) {
                LOG("Scene Controller not registered: " + controllerName + ". Falling back to DEFAULT.");
                sceneController_ = SceneControllerFactory::GetInstance()->Create("DEFAULT");
            }

            // シーン固有の初期化は、ステージ配置とUIを利用できる段階で呼ぶ。
            if (sceneController_) {
                sceneController_->OnInitialize(*this);
            }

            loadingInitializePhase_ = LoadingPhase::kCinematicPreviews;
            completeUnit();
            return false;
        }

        case LoadingPhase::kCinematicPreviews:
            // 最後に演出タイムラインを接続し、完了をLoadingSceneへ返します。
            InitializeGoalCinematicTimeline();
            InitializeDebugAnimationPreview();
            loadingInitializePhase_ = LoadingPhase::kComplete;
            completeUnit();
            return true;

        // すべての段階が完了していれば再初期化せず、完了を返す。
        case LoadingPhase::kComplete:
            return true;
        }
    }
}

float GamePlayScene::GetLoadingInitializeProgress() const {
    // 総作業数がゼロなら割り算を避けて完了扱いにする。通常は完了件数を総数で割った0～1の割合。
    if (loadingInitializeTotalUnits_ == 0) {
        return 1.0f;
    }

    // 分割生成中のステージ配置だけは、1作業単位の途中経過として合算する。
    const float stageProgress = loadingInitializePhase_ == LoadingPhase::kStageObjects && loadingStageObjectsStarted_ && levelLoader_
        ? levelLoader_->GetObjectLayoutLoadProgress()
        : 0.0f;
    return std::clamp((static_cast<float>(loadingInitializeCompletedUnits_) +
                           stageProgress) /
                          static_cast<float>(loadingInitializeTotalUnits_),
                      0.0f, 1.0f);
}

void GamePlayScene::OnActivated() {
    // 非同期ロード中はLoadingSceneも共有のライト状態を使用するため、
    // 現在シーンへ切り替わった時点でゲーム用の状態をもう一度確定します。
    ApplyGameplayRenderState(StageManager::GetInstance()->GetCurrentStage());
    engine::BaseScene::OnActivated();

#ifdef USE_IMGUI
    // 編集停止中はdeltaTimeが0になるため、開始演出を再生するとカメラ固定が解除されません。
    // 残っている演出カメラも解除し、保存済みの自由カメラへ確実に戻します。
    engine::SceneManager* sceneManager = GetSceneManager();

    // シーン管理があり編集停止中なら、通常カメラへ操作を戻して入場演出を次の再生まで待つ。
    if (sceneManager && !sceneManager->IsPlaying()) {
        // 入場演出が動き始めていた場合は、先に専用の完了経路で状態を戻す。
        if (stageEntryPresentationActive_) {
            FinishStageEntryPresentation();
        }

        // 主カメラがあれば追従・ロックオン・一時上書きを外し、入力を許可する。
        if (engine::Camera* camera = engine::CameraManager::GetInstance()->GetMainCamera()) {
            camera->EndOverride(0.0f);
            camera->SetInputEnabled(true);
            camera->SetFollowTarget(nullptr);
            camera->SetLockOnTarget(nullptr);
        }

        engine::CameraEditor* cameraEditor = engine::CameraEditor::GetInstance();
        cameraEditor->SetMode(engine::CameraEditor::Mode::kEditor);
        cameraEditor->Update(player_, false);
        // 入場演出の開始は次のプレイまで保留し、再生再開として検出できる状態にする。
        stageEntryPresentationPending_ = true;
        stageEntryRuntimeWasPlaying_ = false;
        stageEntryPresentationRetryTimer_ = 0.0f;
        return;
    }
#endif

    stageEntryRuntimeWasPlaying_ = true;

    // チェックポイント復帰の演出が始まった場合は、通常の入場演出を重ねない。
    if (StartRespawnIrisInIfNeeded()) {
        stageEntryPresentationPending_ = false;
    } else {
        // 通常入場では前回の一時的な撃破状態を持ち越しません。
        GameDataManager::GetInstance()->ConsumeStageCheckpointRespawn();
        stageEntryHadPlayerControl_ = player_ ? player_->IsControlActive() : true;
        stageEntryPresentationPending_ = true;
        stageEntryPresentationRetryTimer_ = 0.0f;
    }
}

// ステージゲートのシーン参照を外し、Controllerへ通知した後に所有物と共通ランタイムを片付ける。
void GamePlayScene::Finalize() {
    // 砲台やプレイヤーを破棄する前に、乗降中の操作と衝突を復元する。
    if (objectManager_) {
        GimmickPlayerCannon::ResetScene(*this);
    }

    movieSkip_.reset();
    GimmickStageGate::ResetSceneEntries(*this);
    // Controllerを生成済みなら、依存するシーン資源を破棄する前に終了を通知する。
    if (sceneController_) {
        sceneController_->OnFinalize(*this);
        sceneController_.reset();
    }

    FinalizeGameplayResources();
}

void GamePlayScene::InitializeCoreSystems(const StageData& currentStage) {
    // 入力の共通クラスを借用し、ゲーム用CameraManagerへ接続する。
    inputManager_ = engine::InputManager::GetInstance();

    LOG("Game Initialized!");

    engine::CameraManager::GetInstance()->Initialize();
    engine::CameraManager::GetInstance()->SetInputManager(inputManager_);
}

void GamePlayScene::InitializeSceneParticles() {
    // 生成済みの描画基盤を借用して、シーン所有のCPU粒子とGameRuleを作る。
    particleSystem_ = std::make_unique<engine::ParticleSystem>();
    particleSystem_->Initialize(GetParticleCommon(), "Resources/sprite/common/circle2.png");
    engine::ParticleManager::GetInstance()->Initialize(particleSystem_.get());
    // ステージイベントを扱うGameRuleを初期化し、ライト編集からも同じ3D基盤を参照できるようにする。
    gameRule_ = std::make_unique<GameRule>();
    gameRule_->Initialize(this);
    engine::LightEditor::GetInstance()->SetObject3DCommon(GetObject3DCommon());
}

void GamePlayScene::InitializeGameplayObjectSystems() {
    // オブジェクト管理・ロックオン・弾管理が同じシーンの入力と描画器を参照する。
    objectManager_ = std::make_unique<ObjectManager>();

    lockOnSystem_ = std::make_unique<LockOnSystem>();
    lockOnSystem_->Initialize(inputManager_);

    uint32_t lockOnTex = engine::TextureManager::GetInstance()->Load("Resources/sprite/ui/hud/lockOn.png");
    lockOnSprite_ = std::make_unique<engine::Sprite>();
    lockOnSprite_->Initialize(GetSpriteCommon(), lockOnTex);
    lockOnSprite_->SetName("HUD_LockOn");
    lockOnSprite_->SetTextureName("ui/hud/lockOn.png");
    lockOnSprite_->SetAnchorPoint({0.5f, 0.5f});
    lockOnSprite_->SetSize({64.0f, 64.0f});
    lockOnSprite_->SetVisible(false);

    BulletManager::GetInstance()->Initialize(GetObject3DCommon(), engine::CollisionManager::GetInstance());
}

void GamePlayScene::InitializeGameplayParticleRuntime() {
    // プリセット JSON を読み、シーン描画用の粒子テクスチャを確保する。
    PrepareGpuParticles();
    gpuParticleTexHandle_ = engine::TextureManager::GetInstance()->Load("Resources/sprite/common/white.png");
}

void GamePlayScene::InitializeGameplayDebrisRuntime() {
    // 破片演出を現在の 3D 描画器へ結び、プリセットを読み込む。
    engine::DebrisEffectManager::GetInstance()->Initialize(GetObject3DCommon());
    engine::DebrisEffectManager::GetInstance()->LoadAllPresets("Resources/json/debris/");
}

void GamePlayScene::InitializeGameplaySkybox() {
    // 空の画像パスをScene Asset、ステージ、既定画像の順で解決し、sRGBのSkybox画像としてロードする。
    std::string skyboxPath = GetSceneLoadContext().skyboxPath;

    if (skyboxPath.empty()) {
        const StageData& stage = StageManager::GetInstance()->GetCurrentStage();
        skyboxPath = stage.skyboxPath;
    }

    // ステージ側にも指定がなければ、共通の既定DDSを使う。
    if (skyboxPath.empty()) {
        skyboxPath = "Resources/output_skybox.dds";
    }

    skyboxTextureHandle_ = engine::TextureManager::GetInstance()->Load(skyboxPath, engine::TextureManager::TextureColorSpace::kSRGB);
    skybox_ = std::make_unique<engine::Skybox>();
    skybox_->Initialize(GetObject3DCommon(), skyboxTextureHandle_);
}

void GamePlayScene::ApplyGameplayRenderState(const StageData& currentStage) {
    // ロード画面と共有するライトを、ゲーム画面へ切り替わった時点で再適用する。
    const std::string defaultLightPath =
        currentStage.lightPath.empty() ? "Resources/json/light/light_layout.json" : currentStage.lightPath;

    engine::LightManager* lightManager = engine::LightManager::GetInstance();
    lightManager->LoadState(ResolveSceneLightPath(defaultLightPath));

    std::string skyboxPath = ResolveSceneSkyboxPath(currentStage.skyboxPath);

    // Skyboxのパスが空でなく、共有ライトへ適用できなかった場合に既定画像を再試行する。
    if (!skyboxPath.empty() && !lightManager->SetSkyboxTexturePath(skyboxPath)) {
        lightManager->SetSkyboxTexturePath("Resources/output_skybox.dds");
    }

    skyboxTextureHandle_ = lightManager->GetSkyboxTextureHandle();

    // シーン側のSkyboxを作成済みなら、共有ライトが保持するハンドルへそろえる。
    if (skybox_) {
        skybox_->SetTextureHandle(skyboxTextureHandle_);
    }
}

void GamePlayScene::LoadCurrentStageSpritesAndView(const StageData& currentStage) {
    // ステージ固有の画面配置とカメラ JSON を同じロード段階で確定する。
    levelLoader_->LoadSpriteLayout(this, currentStage.spritePath);

    ApplyGameplayRenderState(currentStage);
    engine::CameraEditor::GetInstance()->Initialize();
    // Editorのシーン指定を優先し、通常起動ではステージ一覧の指定へそろえる。
    const std::string defaultCameraPath = currentStage.cameraPath.empty() ? "game_camera.json" : currentStage.cameraPath;
    engine::CameraEditor::GetInstance()->LoadFile(ResolveSceneCameraPath(defaultCameraPath));
}

void GamePlayScene::InitializeGameplayOverlays() {
    // ステージ3の本編だけムービー用のレイアウトをロードする。
    if (StageManager::GetInstance()->GetCurrentStage().id == "stage3") {
        movieSkip_ = std::make_unique<SkipConfirmationOverlay>();
        movieSkip_->Initialize(*this, SkipConfirmationOverlay::kMovieLayoutPath);
    }
    // プレイヤー参照と SpriteCommon が揃ってから操作ガイドとメニューを作る。
    pauseGuideSession_ = false;
    pausePageSliding_ = false;
    pausePageSlideTime_ = 0.0f;
    controlsGuideOverlay_ = std::make_unique<ControlsGuideOverlay>();
    controlsGuideOverlay_->Initialize(GetSpriteCommon(), player_);

    pauseMenuOverlay_ = std::make_unique<PauseMenuOverlay>();
    pauseMenuOverlay_->Initialize(GetSpriteCommon());

    settingsOverlay_ = std::make_unique<SettingsMenuOverlay>();
    settingsOverlay_->Initialize(GetSpriteCommon());

    saveIndicatorOverlay_ = std::make_unique<SaveIndicatorOverlay>();
    saveIndicatorOverlay_->Initialize(GetSpriteCommon());

    // 加速線の画像が読めたときだけ二枚を用意し、パネルで加速するまで非表示にする。
    const auto dashLinesTexture = engine::Sprite::LoadTexture("effect/dash_panel_speed_lines.png");
    if (dashLinesTexture) {
        for (auto& line : dashSpeedLineSprites_) {
            line = std::make_unique<engine::Sprite>();
            line->Initialize(GetSpriteCommon(), dashLinesTexture);
            line->SetAnchorPoint({0.5f, 0.5f});
            line->SetVisible(false);
        }
    }
    dashSpeedLineAlpha_ = dashSpeedLinePhase_ = 0.0f;

    InitializeGoalPresentationOverlay();
}

void GamePlayScene::ApplyGoalCrownState() {
    // 待機素材の適用前に、ゴール配置に残る旧エミッターを解除する。
    if (!objectManager_) {
        return;
    }

    for (auto& object : objectManager_->GetObjects()) {
        // ゴールの粒子は演出素材から発生させるため、配置時の自動エミッターを外す。
        if (object && object->GetEventType() == EventType::kGoal) object->SetGpuParticleName("");
    }
}

void GamePlayScene::ApplyStageStarCoinState() {
    // 保存済みのスターは銀色で残す。新規取得の集計は保存記録と分けて扱う。
    // ステージのObject一覧がなければ、取得状態を反映する対象がない。
    if (!objectManager_) {
        return;
    }

    const std::int32_t stageIndex = StageManager::GetInstance()->GetCurrentStageIndex();

    for (auto& object : objectManager_->GetObjects()) {
        // スターコインイベントを持つObjectだけ、保存された番号を調べる。
        if (!object || object->GetEventType() != EventType::kStarCoin) {
            continue;
        }

        const std::int32_t starCoinIndex = object->GetTargetId();

        // 未取得の場合は、編集データに残る銀色があれば未取得の表示へ戻して次へ進む。
        if (!GameDataManager::GetInstance()->IsStarCoinCollected(stageIndex, starCoinIndex)) {
            starCoinPresentation::RestoreUncollectedIfSilver(*object);
            continue;
        }

        // 遭遇クリアで出すスターの可視性と、編集済みの判定サイズは維持する。
        starCoinPresentation::ApplyPreviouslyCollected(*object);
    }
}

bool GamePlayScene::StartRespawnIrisInIfNeeded() {
    // 復活要求を一度だけ消費し、位置・コピー能力・クリア済み遭遇を戻してから開幕する。
    if (!GameDataManager::GetInstance()->ConsumeRespawnIrisInRequest()) {
        return false;
    }

    const GameDataManager::StageCheckpointRespawn checkpoint =
        GameDataManager::GetInstance()->ConsumeStageCheckpointRespawn();
    // 別のステージの記録やプレイヤー不在時は座標を書き換えず、アイリスインだけ開始する。
    if (checkpoint.active && player_ && checkpoint.stageIndex == StageManager::GetInstance()->GetCurrentStageIndex()) {
        const engine::Vector3 respawnPosition{checkpoint.positionX, checkpoint.positionY, checkpoint.positionZ};
        player_->SetTranslate(respawnPosition);
        player_->ActivateCheckpoint(respawnPosition, checkpoint.checkpointObjectName);

        // GameRuleが存在するときだけ、点灯などチェックポイントの表示も戻す。
        if (gameRule_) {
            gameRule_->RestoreCheckpointPresentation(checkpoint.checkpointObjectName);
        }

        // 通過済みの戦闘を進行データと配置ギミックの両方へ戻し、ロード直後に再戦させない。
        for (std::int32_t id : checkpoint.clearedEncounterIds) {
            GameDataManager::GetInstance()->RememberCheckpointEncounter(checkpoint.stageIndex, id);
            // イベントIDに対応する遭遇ギミックが復元されている場合は、ギミック側もクリア済みに戻す。
            if (auto* encounter = dynamic_cast<GimmickArenaEncounter*>(FindObjectByEventId(id)))
                encounter->RestoreCheckpointClear();
        }

        player_->SetVelocity({0.0f, 0.0f, 0.0f});

        if (!checkpoint.morphEnemyType.empty()) {
            // 保存した敵種からコピーを直接復元し、復元用に敵を生成する必要はない。
            player_->ApplyStoredCopy(checkpoint.morphEnemyType, true);
        }
    }

    // 復活したプレイヤーの周辺から画面を開く。投影できない場合は画面中央を使う。
    engine::Camera* cam = engine::CameraManager::GetInstance()->GetActiveCamera();
    engine::Vector2 irisCenter = {0.5f, 0.5f};

    // カメラとPlayerが揃ったら、復活位置の少し上をアイリスの中心候補として投影する。
    if (cam && player_) {
        cam->Update();
        engine::Vector3 worldPos = player_->GetWorldPosition();
        worldPos.y += 1.0f;
        engine::Vector3 ndc = engine::Math::Transform(worldPos, cam->GetViewProjectionMatrix());
        const bool isOnScreen = std::isfinite(ndc.x) && std::isfinite(ndc.y) && std::isfinite(ndc.z) && ndc.z >= 0.0f &&
                                std::abs(ndc.x) <= 1.15f && std::abs(ndc.y) <= 1.15f;
        // 画面端に近くてもアイリスの中心が端に寄り切らないよう、画面内の許容範囲に収める。
        if (isOnScreen) {
            irisCenter = {std::clamp((ndc.x + 1.0f) * 0.5f, 0.15f, 0.85f),
                          std::clamp((1.0f - ndc.y) * 0.5f, 0.12f, 0.88f)};
        }
    }

    engine::Fade::GetInstance()->StartIrisIn(1.25f, irisCenter);
    return true;
}

void GamePlayScene::InitializeDebugAnimationPreview() {
    // 旧プレビューの初期化フック。現在のプレビューは独立した編集画面で管理する。
}

// 演出とカメラを先に解除し、衝突管理が実体を指さない状態にしてからステージとUIを破棄する。
void GamePlayScene::FinalizeGameplayResources() {
    for (auto& line : dashSpeedLineSprites_)
        line.reset();
    // カメラ・演出・当たり判定を先に解除し、シーンが所有する描画資源を後で破棄する。
    EndCrownMoviePreview();
    FinishSealBarrageMovie();
    ResetCrownDefeat();
    ResetCrownFinaleWorld();

    for (auto& message : crownFinaleMessages_)
        message.reset();
#ifdef USE_IMGUI
    ClearDebugPlayerMorph();
#endif
    // 進行中の入場、ボス登場、撃破報酬を個別の終了処理で戻してからカメラを手放す。
    if (stageEntryPresentationActive_) {
        FinishStageEntryPresentation();
    }

    if (arenaBossIntroActive_) {
        FinishArenaBossIntro();
    }

    if (arenaBossRewardActive_) {
        FinishArenaBossDefeatReward();
    }

    stageEntryPresentationPending_ = false;
    stageEntryRuntimeWasPlaying_ = false;
    stageEntryPresentationRetryTimer_ = 0.0f;

    if (engine::Camera* camera = engine::CameraManager::GetInstance()->GetMainCamera()) {
        // シーン演出が入力を止めたまま次のシーンへ渡さない。
        camera->SetInputEnabled(true);
    }

    // 通常ゴールの再生を完了扱いにせず停止し、専用カメラへ移す前の入力設定を復元する。
    goalCinematicPlayer_.Stop(false);
    goalCinematicPlayer_.RestorePresentationCamera();
    goalTimelineClock_ = {};
    RestoreGoalPresentationCameraInput();
    goalPresentationCamera_.reset();
    goalCameraSnapshotValid_ = false;
    engine::CameraManager::GetInstance()->SetActiveCamera(nullptr);

    // 演出が参照していたステージ資産を破棄する前に、共有の一時エフェクトを止める。
    engine::MeshEffectManager::GetInstance()->Clear();
    engine::VfxSequencer::ClearOneShots();
    engine::GpuParticleManager::GetInstance()->ClearSceneRuntime();

    // Managerが保持する参照を先に外し、その後でScene所有のObjectとSpriteを破棄する。
    engine::CollisionManager::GetInstance()->ClearObjects();
    BulletManager::GetInstance()->Finalize();

    // 単独で所有するリザルト・操作案内のSpriteとOverlayを順に解放する。
    saveIndicatorOverlay_.reset();
    goalOverlayReturnPrompt_.reset();
    goalOverlayReturnGlyph_.reset();
    goalOverlayResultPanel_.reset();
    goalOverlayFalseKingCrown_.reset();
    goalOverlayClearTimeLabel_.reset();
    for (auto& glyph : goalOverlayClearTimeGlyphs_) glyph.reset();
    goalOverlayRewardCoin_.reset();
    for (auto& trail : goalOverlayCoinTrails_) trail.reset();
    goalOverlayCoinMultiplier_.reset();
    for (auto& star : goalOverlayRewardStars_) star.reset();
    for (auto& star : goalOverlayNewStars_) star.reset();
    for (auto& digit : goalOverlayRewardDigits_) digit.reset();

    for (auto& letter : goalOverlayStageClearLetters_) {
        letter.reset();
    }

    for (auto& sparkle : goalOverlaySparkles_) {
        sparkle.reset();
    }

    // 再入場時にゴール中の状態や前の王冠参照から再開しないよう、計測と関連フラグを戻す。
    goalPresentationState_ = GoalPresentationState::kInactive;
    goalWasStageCleared_ = false;
    goalPresentationTimer_.Stop();
    goalStarEmitTimer_ = 0.0f;
    goalBurstEmitTimer_ = 0.0f;
    goalPlayerSnapshotValid_ = false;
    goalCrownSnapshotValid_ = false;
    goalReturnFadeStarted_ = false;
    goalCrownObject_ = nullptr;
    goalClearPlayerAnimator_.Reset();

    controlsGuideOverlay_.reset();
    settingsOverlay_.reset();
    pauseMenuOverlay_.reset();

    // HUDはScene内Spriteへの非所有参照なので、レイアウト破棄前に参照と演出時間を無効化する。
    healthHud_.Reset();

    hudLifeIcon_ = {};
    hudLifeXIcon_ = {};

    for (auto& digit : hudLifeDigits_) {
        digit = {};
    }

    hudCoinIcon_ = {};
    hudCoinXIcon_ = {};

    for (auto& digit : hudCoinDigits_) {
        digit = {};
    }

    for (auto& slot : hudStageStarSlots_) {
        slot = {};
    }

    hudStageStarFlyParticles_.clear();
    hudStageStarPulseTimers_ = {0.0f, 0.0f, 0.0f};
    hudStageStarVisualCollected_ = {false, false, false};

    hudLifeGainPulseTimer_ = 0.0f;
    hudCoinPulseTimer_ = 0.0f;
    hudPreviousLives_ = 0;
    hudPreviousCoins_ = 0;

    // 残機喪失の表示参照と専用カメラを外し、最後にシーンの所有オブジェクトを破棄する。
    lifeLostIcon_ = {};
    lifeLostXIcon_ = {};

    for (auto& digit : lifeLostDigits_) {
        digit = {};
    }

    lifeLostBackdrop_ = {};
    lifeLostSlimeObject_.reset();
    lifeLostStunObject_.reset();
    lifeLostCamera_.reset();

    particleSystem_.reset();

    sprites_.clear();

    objectManager_.reset();

    lockOnSystem_.reset();
}
