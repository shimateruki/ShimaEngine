#pragma once

#include "json.hpp"
#include <algorithm>
#include <fstream>
#include <cmath>

// 最終戦の攻撃・演出値。偽王のAI、GamePlaySceneの継承演出、ActorDebugPanelの調整で共有する。
// 主な入口は Get()、Load()、Save()。演出時刻の順序と攻撃値の範囲は Sanitize() が保証する。
struct CrownFinaleTuning {
    // 封印攻撃の当たり判定と予告・回避タイミング。
    float sealRadius = 14.0f;
    float sealHitRadius = 3.0f;
    float sealAimTime = 1.25f;
    float sealDodgeTime = 0.85f;
    float sealRecoveryTime = 1.6f;

    // 第2形態の攻撃圧と、プレイヤーが封印を押し返すまでの蓄積量です。
    float sealArmorDamageRate = 0.25f;
    float sealBreakDamage = 48.0f;
    float sealTargetAssistRadius = 5.0f;
    float sealSatelliteSpread = 5.5f;
    float sealJumpHeight = 7.5f;
    float sealRushSpeed = 16.0f;

    // 第二形態の中央詠唱。クリスタルは同時に壊せ、時間切れで全域攻撃になります。
    float sealCenterOffsetZ = 15.0f;
    float sealCastTime = 18.0f;
    float sealCrystalHp = 23.0f;

    float sealBarrierRadius = 6.5f;
    float sealBarrierHeight = 9.0f;

    float sealBarrageRadius = 41.0f;
    float sealBarrageSkyHeight = 11.2f;
    float sealChantSkyHeight = 31.0f; // 大紋章の高さ。槍の出現高度とは別に調整します。
    float sealBarrageSkyRadiusRate = 0.88f;
    float sealBarrageSpearScale = 1.0f;

    float sealBarrageMovieDuration = 3.55f;
    float sealBarrageCameraDistance = 1.0f;
    float sealBarrageCameraHeight = 1.0f;

    float sealBarrageDamage = 12.0f;
    float sealBarrageRecovery = 3.5f;

    // 決着演出の長さ、移動量、カメラ揺れ。
    float movieDuration = 18.0f;
    float movieShake = 1.0f;
    float movieWingScale = 1.0f;
    float destinationX = 160.0f;

    // 中央装飾の破断・着地・吸い込み。時刻はムービー全体に対する割合です。
    float movieFragmentBreakTime = 0.092f;
    float movieFragmentLandTime = 0.20f;
    float movieFragmentPullTime = 0.35f;
    float movieFragmentAbsorbTime = 0.46f;
    float movieFragmentDistance = 3.0f;
    float movieFragmentCameraDistance = 1.0f;


    // 見せ場の開始時刻。欠片を見せてから暴走し、身体・王冠・翼を別々に形成します。
    float movieRageTime = 0.27f;
    float movieBodyTime = 0.51f;
    float movieCrownTime = 0.6f;
    float movieWingsTime = 0.68f;
    float movieEscapeTime = 0.76f;
    float movieArriveTime = 0.93f;

    // 決着中の攻撃ダメージと防御解除時間。
    float lanceDamage = 12.0f;
    float waveDamage = 20.0f;
    float dashDamage = 16.0f;
    float armorOpenTime = 5.0f;

    static constexpr const char* kConfigPath = "Resources/json/scenario/stage3/crown_finale_tuning.json";

    // 外部設定の NaN や範囲外の値を除き、演出と判定を有効な範囲に保ちます。
    void Sanitize() {
        auto limit = [](float& v, float lo, float hi, float fallback) {
            v = std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
        };
        limit(sealRadius, 8.0f, 22.0f, 14.0f);
        limit(sealHitRadius, 1.5f, 5.0f, 3.0f);
        limit(sealAimTime, 0.8f, 3.0f, 1.25f);
        limit(sealDodgeTime, 0.4f, 2.0f, 0.85f);
        limit(sealRecoveryTime, 1.0f, 4.0f, 1.6f);
        limit(sealArmorDamageRate, 0.05f, 1.0f, 0.25f);
        limit(sealBreakDamage, 10.0f, 200.0f, 48.0f);
        limit(sealTargetAssistRadius, 0.0f, 10.0f, 5.0f);
        limit(sealSatelliteSpread, 3.0f, 10.0f, 5.5f);
        limit(sealJumpHeight, 4.0f, 12.0f, 7.5f);
        limit(sealRushSpeed, 8.0f, 24.0f, 16.0f);
        limit(sealCenterOffsetZ, 5.0f, 24.0f, 15.0f);
        limit(sealCastTime, 8.0f, 40.0f, 18.0f);
        limit(sealCrystalHp, 5.0f, 200.0f, 30.0f);
        limit(sealBarrierRadius, 3.0f, 12.0f, 6.5f);
        limit(sealBarrierHeight, 5.0f, 20.0f, 9.0f);
        limit(sealBarrageRadius, 25.0f, 44.0f, 41.0f);
        limit(sealBarrageSkyHeight, 8.0f, 18.0f, 11.2f);
        limit(sealChantSkyHeight, 24.0f, 42.0f, 31.0f);
        limit(sealBarrageSkyRadiusRate, 0.45f, 0.95f, 0.88f);
        limit(sealBarrageSpearScale, 0.65f, 1.45f, 1.0f);
        limit(sealBarrageMovieDuration, 3.1f, 5.0f, 3.55f);
        limit(sealBarrageCameraDistance, 0.7f, 1.5f, 1.0f);
        limit(sealBarrageCameraHeight, 0.7f, 1.5f, 1.0f);
        limit(sealBarrageDamage, 1.0f, 40.0f, 12.0f);
        limit(sealBarrageRecovery, 1.0f, 8.0f, 3.5f);
        limit(movieDuration, 12.0f, 24.0f, 14.0f);
        limit(movieShake, 0.0f, 2.0f, 1.0f);
        limit(movieWingScale, 0.5f, 2.0f, 1.0f);
        limit(destinationX, 130.0f, 240.0f, 160.0f);
        limit(movieFragmentBreakTime, 0.03f, 0.1f, 0.065f);
        limit(movieFragmentLandTime, 0.14f, 0.28f, 0.23f);
        limit(movieFragmentPullTime, 0.28f, 0.40f, 0.35f);
        limit(movieFragmentAbsorbTime, 0.40f, 0.49f, 0.46f);
        limit(movieFragmentDistance, 1.5f, 5.5f, 3.0f);
        limit(movieFragmentCameraDistance, 0.7f, 1.5f, 1.0f);

        // ムービー全体に対する比率に下限の間隔を加え、着地・吸収・形成・移動の順を守ります。
        movieFragmentLandTime = (std::max)(movieFragmentLandTime, movieFragmentBreakTime + 0.07f);
        movieFragmentPullTime = (std::max)(movieFragmentPullTime, movieFragmentLandTime + 0.025f);
        movieFragmentAbsorbTime = (std::max)(movieFragmentAbsorbTime, movieFragmentPullTime + 0.05f);
        limit(movieRageTime, 0.24f, 0.33f, 0.27f);
        movieRageTime = (std::max)(movieRageTime, movieFragmentLandTime + 0.035f);
        movieFragmentPullTime = (std::max)(movieFragmentPullTime, movieRageTime + 0.035f);
        movieFragmentAbsorbTime = (std::max)(movieFragmentAbsorbTime, movieFragmentPullTime + 0.05f);
        limit(movieBodyTime, 0.475f, 0.545f, 0.510f);
        movieBodyTime = (std::max)(movieBodyTime, movieFragmentAbsorbTime + 0.055f);
        limit(movieCrownTime, 0.565f, 0.635f, 0.600f);
        movieCrownTime = (std::max)(movieCrownTime, movieBodyTime + 0.055f);
        limit(movieWingsTime, 0.645f, 0.715f, 0.680f);
        movieWingsTime = (std::max)(movieWingsTime, movieCrownTime + 0.055f);
        limit(movieEscapeTime, 0.725f, 0.795f, 0.760f);
        movieEscapeTime = (std::max)(movieEscapeTime, movieWingsTime + 0.055f);
        limit(movieArriveTime, 0.895f, 0.965f, 0.930f);
        movieArriveTime = (std::max)(movieArriveTime, movieEscapeTime + 0.055f);
        limit(lanceDamage, 1.0f, 40.0f, 12.0f);
        limit(waveDamage, 1.0f, 60.0f, 20.0f);
        limit(dashDamage, 1.0f, 60.0f, 16.0f);
        limit(armorOpenTime, 2.0f, 12.0f, 5.0f);
    }

    // 設定ファイルを読み込みます。存在しない場合は既定値を維持します。
    bool Load() {
        // 省略や型違いの調整項目は現在値を保ち、読み込み後に値の範囲と演出の順序を補正する。
        std::ifstream stream(kConfigPath);
        // 保存された設定を開けなければ、現在の内容のまま失敗を返す。
        if (!stream)
            return false;
        auto data = nlohmann::json::parse(stream, nullptr, false);
        // 解析に失敗するかJSONオブジェクト以外の場合は、個別の項目を適用しない。
        if (!data.is_object())
            return false;
        for (const auto& field : kJsonFields) {
            const auto it = data.find(field.key);
            // 省略・型違いを含む旧設定を読んだ場合は、現在の値を維持する。
            if (it != data.end() && it->is_number()) {
                this->*field.value = it->get<float>();
            }
        }
        Sanitize();
        return true;
    }

    // 現在の調整値をエディターから再利用できる JSON に保存します。
    bool Save() const {
        // 読み込み側と同じキー名で全項目を書き、エディターでの調整値を再現する。
        auto data = nlohmann::json::object();
        for (const auto& field : kJsonFields) {
            data[field.key] = this->*field.value;
        }
        std::ofstream stream(kConfigPath);
        // 保存ファイルを開けなければ、出力せず失敗を返す。
        if (!stream)
            return false;
        stream << data.dump(2) << '\n';
        return stream.good();
    }

    // 初回アクセス時にだけファイルを読み込む共有の調整値です。
    static CrownFinaleTuning& Get() {
        static CrownFinaleTuning sTuning;
        static const bool kLoaded = sTuning.Load();
        (void)kLoaded;
        return sTuning;
    }

private:
    // 旧JSONキーと対応する数値を並べる。項目を追加したときに読み込みと書き込みを揃える。
    struct JsonField {
        const char* key;
        float CrownFinaleTuning::*value;
    };

    static constexpr JsonField kJsonFields[] = {
        {"sealRadius", &CrownFinaleTuning::sealRadius},
        {"sealHitRadius", &CrownFinaleTuning::sealHitRadius},
        {"sealAimTime", &CrownFinaleTuning::sealAimTime},
        {"movieDuration", &CrownFinaleTuning::movieDuration},
        {"sealDodgeTime", &CrownFinaleTuning::sealDodgeTime},
        {"sealRecoveryTime", &CrownFinaleTuning::sealRecoveryTime},
        {"sealArmorDamageRate", &CrownFinaleTuning::sealArmorDamageRate},
        {"sealBreakDamage", &CrownFinaleTuning::sealBreakDamage},
        {"sealTargetAssistRadius", &CrownFinaleTuning::sealTargetAssistRadius},
        {"sealSatelliteSpread", &CrownFinaleTuning::sealSatelliteSpread},
        {"sealJumpHeight", &CrownFinaleTuning::sealJumpHeight},
        {"sealRushSpeed", &CrownFinaleTuning::sealRushSpeed},
        {"sealCenterOffsetZ", &CrownFinaleTuning::sealCenterOffsetZ},
        {"sealCastTime", &CrownFinaleTuning::sealCastTime},
        {"sealCrystalHp", &CrownFinaleTuning::sealCrystalHp},
        {"sealBarrierRadius", &CrownFinaleTuning::sealBarrierRadius},
        {"sealBarrierHeight", &CrownFinaleTuning::sealBarrierHeight},
        {"sealBarrageRadius", &CrownFinaleTuning::sealBarrageRadius},
        {"sealBarrageSkyHeight", &CrownFinaleTuning::sealBarrageSkyHeight},
        {"sealChantSkyHeight", &CrownFinaleTuning::sealChantSkyHeight},
        {"sealBarrageSkyRadiusRate", &CrownFinaleTuning::sealBarrageSkyRadiusRate},
        {"sealBarrageSpearScale", &CrownFinaleTuning::sealBarrageSpearScale},
        {"sealBarrageMovieDuration", &CrownFinaleTuning::sealBarrageMovieDuration},
        {"sealBarrageCameraDistance", &CrownFinaleTuning::sealBarrageCameraDistance},
        {"sealBarrageCameraHeight", &CrownFinaleTuning::sealBarrageCameraHeight},
        {"sealBarrageDamage", &CrownFinaleTuning::sealBarrageDamage},
        {"sealBarrageRecovery", &CrownFinaleTuning::sealBarrageRecovery},
        {"destinationX", &CrownFinaleTuning::destinationX},
        {"movieShake", &CrownFinaleTuning::movieShake},
        {"movieWingScale", &CrownFinaleTuning::movieWingScale},
        {"movieFragmentBreakTime", &CrownFinaleTuning::movieFragmentBreakTime},
        {"movieFragmentLandTime", &CrownFinaleTuning::movieFragmentLandTime},
        {"movieFragmentPullTime", &CrownFinaleTuning::movieFragmentPullTime},
        {"movieFragmentAbsorbTime", &CrownFinaleTuning::movieFragmentAbsorbTime},
        {"movieFragmentDistance", &CrownFinaleTuning::movieFragmentDistance},
        {"movieFragmentCameraDistance", &CrownFinaleTuning::movieFragmentCameraDistance},
        {"movieRageTime", &CrownFinaleTuning::movieRageTime},
        {"movieBodyTime", &CrownFinaleTuning::movieBodyTime},
        {"movieCrownTime", &CrownFinaleTuning::movieCrownTime},
        {"movieWingsTime", &CrownFinaleTuning::movieWingsTime},
        {"movieEscapeTime", &CrownFinaleTuning::movieEscapeTime},
        {"movieArriveTime", &CrownFinaleTuning::movieArriveTime},
        {"lanceDamage", &CrownFinaleTuning::lanceDamage},
        {"waveDamage", &CrownFinaleTuning::waveDamage},
        {"dashDamage", &CrownFinaleTuning::dashDamage},
        {"armorOpenTime", &CrownFinaleTuning::armorOpenTime},
    };
};
