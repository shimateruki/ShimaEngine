#pragma once
#include <cstdint>
#include "CopyAbilitySupport.h"
#include "CrownPresentationSettings.h"
#include "EffectObject3D.h"
#include "ModelManager.h"
#include <deque>
#include <numbers>

// 近接・射撃・回避の一過性演出。攻撃終了後の残光も所有し、共有プリセットは変更しません。
// Ring/Hitが発生の入口です。EffectObject3dの残光をUpdate/Drawで処理し、攻撃判定は呼び出し側に任せます。
// 関連：王冠の攻撃から発生位置を受け、MeshEffect・GPU粒子の表示をまとめる。
// 主な入口：Update / Hit
class CrownAbilityEffects {
    using Vec = engine::Vector3;
    // 発生済みの効果と経過時間・寿命を保持する。負のageは表示開始までの待機秒数。
    struct Pulse {
        std::unique_ptr<engine::EffectObject3D> visual;
        Vec position, normal;
        float age, duration, size; // 経過秒数・寿命秒数・表示倍率。ageが負なら発生待ち。
        bool fragments;
    };
    std::unique_ptr<engine::Model> ring_;
    std::deque<Pulse> pulses_;
    float hitCooldown_ = 0.0f;
    static Vec Unit(Vec v) {
        const float length = engine::Math::Length(v);
        return length > 0.0001f ? v / length : Vec{0, 1, 0};
    }
    // 初回だけXZ平面の輪メッシュを生成・保持します。commonが未指定なら生成しません。
    void EnsureRing(engine::Object3DCommon* common) {
        // リングのメッシュを作成済みの場合は再利用し、共有資源を取得できない場合は生成を見送る。
        if (ring_ || !common) return;
        std::vector<engine::Model::VertexData> vertices;
        std::vector<uint32_t> indices;
        constexpr std::int32_t kCount = 96;
        constexpr float kFullTurn = 2.0f * std::numbers::pi_v<float>; // 1周分の角度（ラジアン）。
        // 終点にも最初と同じ角度の頂点対を作り、帯を一周で閉じる。
        for (std::int32_t i = 0; i <= kCount; ++i) {
            const float a = float(i) / kCount * kFullTurn;
            for (std::int32_t side = 0; side < 2; ++side) {
                engine::Model::VertexData v{};
                const float radius = side ? 1.0f : 0.95f;
                v.position = {std::cos(a) * radius, 0, std::sin(a) * radius, 1};
                v.normal = {0, 1, 0}; v.texcoord = {float(i) / kCount, float(side)};
                vertices.push_back(v);
            }
            // 次の頂点対がある区間だけ、内周と外周を二枚の三角形でつなぐ。
            if (i < kCount) {
                const uint32_t n = uint32_t(i * 2);
                for (auto v : {n,n+2,n+1,n+1,n+2,n+3}) indices.push_back(v);
            }
        }
        ring_ = std::make_unique<engine::Model>();
        ring_->CreateFromVertices(engine::ModelManager::GetInstance()->GetModelCommon(), vertices, indices);
    }
public:
    // 共有プリセットを値コピーし、位置・方向・倍率を変更して一回発生する。原本は編集しない。
    static void Emit(const char* name, Vec position, Vec direction, float size = 1.0f, float speed = 1.0f) {
        auto* particles = engine::GpuParticleManager::GetInstance();
        // エフェクト管理側が存在し、初期化も済んでいる場合だけ、リング用のプリセットを探す。
        if (!particles || !particles->IsInitialized()) return;
        const auto& presets = particles->GetPresets();
        // 目的の名前のプリセットが見つかった場合は、その設定を使う。
        const auto found = presets.find(name); if (found == presets.end()) return;
        // 発生領域と粒の寸法を同じ倍率で補正し、元の速度の大きさだけを指定方向へ向ける。
        auto c = found->second;
        c.emitPos = position;
        c.baseSize *= size; c.midSize *= size; c.endSize *= size;
        c.emitArea = c.emitArea * size; c.shapeRadius *= size; c.fieldRadius *= size;
        c.emitVelocity = Unit(direction) * engine::Math::Length(c.emitVelocity) * speed;
        c.isLooping = false;
        particles->EmitFromConfig(c);
    }
    // delayは発生までの秒数。輪の表示を所有し、寿命に達したらUpdateで回収する。
    void Ring(Vec position, Vec normal, float size, bool fragments = false, float delay = 0.0f) {
        auto* scene = engine::SceneManager::GetInstance()->GetCurrentScene();
        auto* common = scene ? scene->GetObject3DCommon() : nullptr;
        // 必要なリングを用意してから、使用できるメッシュと共有資源がそろった場合に生成する。
        EnsureRing(common); if (!ring_ || !common) return;
        // 同時に所有できる輪の数を制限し、上限に達していれば新しい輪だけ省く。
        if (pulses_.size() >= 8) return;
        Pulse pulse;
        pulse.visual = std::make_unique<engine::EffectObject3D>();
        pulse.visual->Initialize(common); pulse.visual->SetModel(ring_.get());
        pulse.visual->SetColliderType(engine::ColliderType::kNone);
        pulse.visual->SetProceduralType(17); pulse.visual->SetBlendMode(engine::BlendMode::kNormal);
        pulse.visual->SetQuaternionMaster(true);
        normal = Unit(normal);
        // XZ平面の輪を接触面へ向けます。床では必ず床に沿って広がります。
        const float dot = std::clamp(normal.y, -1.0f, 1.0f);
        // 法線がほぼ真下なら、通常の式では分母がほぼゼロになるため、X軸周りに180度回した姿勢を使う。
        if (dot < -0.9999f) pulse.visual->SetQuaternion({1,0,0,0});
        // 真下に近くなければ、上向きのリングを地面の法線へ向けるクォータニオンを求める。
        else {
            const float q = std::sqrt((1 + dot) * 2);
            pulse.visual->SetQuaternion({normal.z/q,0,-normal.x/q,q*0.5f});
        }
        // 地面とリングの描画が重ならないよう、法線方向へ0.06だけ浮かせる。
        pulse.position = position + normal * 0.06f; pulse.normal = normal;
        pulse.age = -delay; pulse.duration = fragments ? 0.38f : 0.25f;
        pulse.size = size; pulse.fragments = fragments;
        pulse.visual->SetIsVisible(false);
        pulses_.push_back(std::move(pulse));
    }
    // 命中位置と方向から粒子・破片・輪を発生する。ダメージの適用は呼出側が行う。
    void Hit(std::int32_t stage, Vec position, Vec normal, Vec swing, const CrownPresentationSettings& style) {
        // 複数敵への同時命中でも発光の総量を抑えます。ダメージ判定とは独立です。
        if (hitCooldown_ > 0) return;
        hitCooldown_ = 0.045f;
        const float weight = stage == 2 ? 1.35f : stage == 1 ? 1.05f : 0.90f;
        Emit("player/copy/crown/player_crown_melee_flash", position + Unit(normal)*0.07f, normal, style.particleScale*weight);
        Emit("player/copy/crown/player_crown_melee_sparks", position, swing, style.particleScale*weight, weight);
        // 三段目の着地では、リングに加えて破片用のパルスを登録する。
        if (stage == 2) Emit("player/copy/crown/player_crown_melee_shards", position, normal, style.particleScale);
    }
    // dtは秒。遅延を含む効果の時間を進め、寿命を終えた表示物を取り除く。
    void Update(float deltaTime) {
        hitCooldown_ = (std::max)(0.0f, hitCooldown_ - deltaTime);
        for (auto& pulse : pulses_) {
            const float before = pulse.age;
            pulse.age += deltaTime;
            // 遅延中と寿命切れの表示は触らず、表示開始を跨いだときだけ破片を出す。
            if (pulse.age < 0 || pulse.age >= pulse.duration) continue;
            // 待機を終えて初めて表示するフレームに、破片の生成も一度だけ行う。
            if (before <= 0 && pulse.fragments)
                Emit("player/copy/crown/player_crown_melee_shards", pulse.position, pulse.normal, 1.2f);
            // 輪の外周を広げながら透明にし、同じ経過時間で材質の消散も進める。
            const float t = pulse.age / pulse.duration;
            const float radius = pulse.size * (0.18f + 0.82f * (1 - (1-t)*(1-t)));
            pulse.visual->SetTranslate(pulse.position);
            pulse.visual->SetScale({radius,1,radius});
            pulse.visual->SetIsVisible(true);
            pulse.visual->SetColor({1.25f,0.88f,0.34f,(1-t)*(1-t)*0.85f});
            pulse.visual->GetMaterialData()->time = pulse.age;
            pulse.visual->GetMaterialData()->dissolveFade = t;
        }
        // 寿命に達したパルスを保持リストから除く。
        std::erase_if(pulses_, [](const Pulse& pulse) { return pulse.age >= pulse.duration; });
    }
    void Draw(ID3D12Resource* point, ID3D12Resource* spot, engine::Camera* camera, std::int32_t index) {
        for (auto& pulse : pulses_) {
            // 待機中のパルスにはまだ描画を依頼しない。
            if (!pulse.visual->GetIsVisible()) continue;
            pulse.visual->UpdateWorldMatrix(true);
            // カメラが明示された場合は、その視点を使って描画する。
            if (camera) pulse.visual->DrawForCamera(camera,point,spot,index);
            // カメラが省略された場合は、シーン側で設定しているカメラを使う。
            else { pulse.visual->RefreshRenderCameraData(); pulse.visual->Draw(point,spot); }
        }
    }
    // 所有する一時効果をすべて解放し、命中演出の再使用待ちも戻す。
    void Clear() { pulses_.clear(); hitCooldown_ = 0; }
};
