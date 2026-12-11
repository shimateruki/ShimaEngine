#pragma once
#include <cstdint>

#include "EffectObject3D.h"
#include "engine/utility/math/Math.h"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

// 敵の攻撃予兆を円形・線形などのメッシュエフェクトとして表示します。
// 位置はワールド座標、半径・長さ・幅はワールド距離、progress は 0～1 の予兆進行率です。
// 関連：BaseEnemyが予告を指定し、MeshEffectとDecalで形・タイミングを表示する。
// 主な入口：Initialize / ShowCircle / ShowLine / Hide / Update
class AttackTelegraph {
  public:
    // 予兆として表示する形状の種類です。
    enum class Shape { kCircle, kImpactDisc, kLine, kDecalCircle };

    // 描画用エフェクトを必要時に生成するための共有コンテキストを借ります。
    void Initialize(engine::Object3DCommon* common);

    // 円形範囲攻撃の予兆を表示します。
    void ShowCircle(const engine::Vector3& center, float radius, float progress, const engine::Vector4& color);

    // 専用テクスチャを使い、攻撃半径を固定した地面デカールとして表示します。
    void ShowDecalCircle(const engine::Vector3& center, float radius, float progress, const engine::Vector4& color,
                         const std::string& texturePath);

    // 直線範囲攻撃の予兆を表示します。
    void ShowLine(const engine::Vector3& center, const engine::Vector3& direction, float length, float width, float progress,
                  const engine::Vector4& color);

    // ブレスや扇状弾など、先端へ向かって広がる攻撃範囲を表示します。
    void ShowCone(const engine::Vector3& origin, const engine::Vector3& direction, float length, float startWidth, float endWidth,
                  float progress, const engine::Vector4& color);

    // 連続落雷など、実際に攻撃が発生する複数地点をまとめて表示します。
    void ShowImpactAreas(const engine::Vector3* centers, std::size_t centerCount, float radius, float progress,
                         const engine::Vector4& color);

    // 多数の着弾地点を、薄い危険面と収束リングに分けて読みやすく表示します。
    void ShowReadableImpactAreas(const engine::Vector3* centers, std::size_t centerCount, float radius, float progress,
                                 const engine::Vector4& color);

    // 複数の飛び道具が通るレーンを、本数と間隔に合わせて表示します。
    void ShowLaneFan(const engine::Vector3& origin, const engine::Vector3& direction, float length, float width, std::int32_t laneCount,
                     float lateralSpacing, float angleStep, float progress, const engine::Vector4& color);

    // 攻撃直前の強調表示を直近の予兆位置で再生します。
    void TriggerCue(const engine::Vector4& color);

    // 汎用の円形合図は、事前の予告がなくても指定地点に生成できる。
    void TriggerCueAt(const engine::Vector3& center, float radius, const engine::Vector4& color);

    // 敵本体の上へ、回避入力の瞬間を伝える短い共通フラッシュを表示します。
    void TriggerWarningCue(engine::Object3D* target, const engine::Vector3& offset, float size, const engine::Vector4& accentColor);

    // 表示中の予兆を非表示にします。
    void Hide();

    // deltaTime は秒。予兆の脈動と短い強調表示の残り時間を更新します。
    void Update(float deltaTime);

    // 地面上の範囲予兆と、対象の頭上に出す警告を別パスで描画します。
    void DrawGround(ID3D12Resource* pointLightResource, ID3D12Resource* spotLightResource);

    // 頭上の警告は地面の予告とは別パスで描く。
    void DrawWarning(ID3D12Resource* pointLightResource, ID3D12Resource* spotLightResource);

    bool IsVisible() const { return isVisible_; }

  private:
    // 必要数だけ予兆・強調用Effectを遅延生成する。
    void EnsureEffect(engine::Object3DCommon* common);

    // 命中直前の強調表示を本体の予告と別の寿命で管理する。
    void EnsureCueEffect(engine::Object3DCommon* common);

    void EnsureWarningEffect(engine::Object3DCommon* common);

    // 複数着弾地点に必要な数だけ表示物を増やし、既存分は再利用する。
    void EnsurePatternEffects(std::size_t count);

    // 時間表示の数を攻撃パターンへ合わせ、毎フレームの生成を避ける。
    void EnsureTimingEffects(std::size_t count);

    // 表示する形状と有効個数を切り替え、前の予兆を片付ける。
    void BeginPattern(Shape shape, std::size_t count);

    // 形状変更時だけ描画設定を作り直し、タイミング表示の個数を揃える。
    void BeginTiming(Shape shape, std::size_t count);

    // パターンとタイミング表示をまとめて消す。
    void HidePatternEffects();

    // 時間表示が次の攻撃へ残らないよう、再利用物を全て隠す。
    void HideTimingEffects();

    // 頭上警告の追従位置と残り時間を更新する。
    void UpdateWarningEffect(float deltaTime);

    // 使用する形状が変わったときにメッシュ構成を更新する。
    void ConfigureShape(Shape shape);

    // 強調表示の形状を予告範囲へ揃え、直前の攻撃形状を引きずらない。
    void ConfigureCueShape(Shape shape);

    // EffectObject3dの手続き生成形状を予兆用に設定します。
    void ConfigureEffectShape(engine::EffectObject3D* effect, Shape shape);

    // 発動タイミング表示は範囲本体より細く明るい形状に設定します。
    void ConfigureTimingEffectShape(engine::EffectObject3D* effect, Shape shape);

    // 個別Effectへ円、デカール、線の寸法と進行率を反映する。
    void ApplyCircle(engine::EffectObject3D* effect, const engine::Vector3& center, float radius, float progress, const engine::Vector4& color,
                     float scaleMultiplier) const;

    // 地面から僅かに浮かせ、深度競合でデカールがちらつくのを避ける。
    void ApplyDecalCircle(engine::EffectObject3D* effect, const engine::Vector3& center, float radius, float progress,
                          const engine::Vector4& color, float scaleMultiplier) const;

    // 始点を固定したまま前方へ伸ばし、射線の向きを予告から読めるようにする。
    void ApplyLine(engine::EffectObject3D* effect, const engine::Vector3& center, const engine::Vector3& direction, float length, float width,
                   float progress, const engine::Vector4& color, float scaleMultiplier) const;

    // 残り時間を線上の移動マーカーに変え、端を越えないよう位置を制限する。
    void ApplyLineTimingMarker(engine::EffectObject3D* effect, const engine::Vector3& origin, const engine::Vector3& direction, float length,
                               float width, float progress, const engine::Vector4& color) const;

    // 予兆本体とは別に発動タイミング用のマーカーを表示する。
    void ShowCircleTiming(const engine::Vector3& center, float radius, float progress, const engine::Vector4& color);

    // 射線上を進むマーカーで、線状攻撃の発生までの時間を示す。
    void ShowLineTiming(const engine::Vector3& origin, const engine::Vector3& direction, float length, float width, float progress,
                        const engine::Vector4& color);

    // 予兆、デカール、強調、タイミングごとの透明度と発光色を計算する。
    engine::Vector4 MakeDisplayColor(const engine::Vector4& color, float progress) const;

    // デカールは地面との重なりを保ちつつ、発生が近いほど目立たせる。
    engine::Vector4 MakeDecalColor(const engine::Vector4& color, float progress) const;

    // 命中合図を短時間で消し、次の警告と混ざらないようにする。
    engine::Vector4 MakeCueColor(const engine::Vector4& color, float progress) const;

    // 発生が近づく後半ほど色を強め、攻撃の直前を判別しやすくする。
    engine::Vector4 MakeTimingColor(const engine::Vector4& color, float progress) const;

    std::unique_ptr<engine::EffectObject3D> effect_;
    std::unique_ptr<engine::EffectObject3D> cueEffect_;
    std::unique_ptr<engine::EffectObject3D> warningEffect_;
    std::vector<std::unique_ptr<engine::EffectObject3D>> patternEffects_;
    std::vector<std::unique_ptr<engine::EffectObject3D>> timingEffects_;

    engine::Object3DCommon* common_ = nullptr;

    Shape shape_ = Shape::kCircle;
    Shape cueShape_ = Shape::kCircle;
    Shape lastShape_ = Shape::kCircle;
    Shape patternShape_ = Shape::kLine;
    Shape timingShape_ = Shape::kCircle;

    engine::Vector3 lastCenter_ = engine::Vector3::kZero;
    engine::Vector3 lastDirection_ = {0.0f, 0.0f, 1.0f};

    engine::Vector4 lastColor_ = {1.0f, 0.1f, 0.04f, 1.0f};
    engine::Vector4 cueColor_ = {1.0f, 0.05f, 0.02f, 1.0f};

    float lastRadius_ = 1.0f;
    float lastLength_ = 1.0f;
    float lastWidth_ = 1.0f;

    std::string decalTexturePath_;

    bool isVisible_ = false;
    bool hasLastShape_ = false;

    bool isShapeConfigured_ = false;
    bool isCueShapeConfigured_ = false;
    bool isPatternShapeConfigured_ = false;
    bool isTimingShapeConfigured_ = false;

    std::size_t patternActiveCount_ = 0;
    std::size_t timingActiveCount_ = 0;

    float pulseTimer_ = 0.0f;
    float cueTimer_ = 0.0f;
    float cueDuration_ = 0.18f;

    float patternCueTimer_ = 0.0f;
    engine::Vector4 patternCueColor_ = {1.0f, 0.05f, 0.02f, 1.0f};

    engine::Vector3 warningCenter_ = engine::Vector3::kZero;
    engine::Vector3 warningOffset_ = engine::Vector3::kZero;
    engine::Vector4 warningAccentColor_ = {1.0f, 0.45f, 0.08f, 1.0f};
    float warningSize_ = 1.0f;

    // シーンが所有する対象への非所有参照。予告を対象に追従させる間だけ使います。
    engine::Object3D* warningTarget_ = nullptr;
};
