#include "GpuParticleEmitter.h"
#include "GpuParticleManager.h"
#include "Object3D.h" 
#include "Model.h"    
#include <cmath>

namespace {
// エミッターが空の親に付いていても、子階層にある描画メッシュを使う。
engine::Object3D* FindModelObject(engine::Object3D* obj) {
    // 空の子参照は探索できないため、モデルなしを返す。
    if (!obj)
        return nullptr;
    // 現在のオブジェクトにモデルがあれば、子を探索せず発生元に選ぶ。
    if (obj->GetModel())
        return obj;
    for (auto child : obj->GetChildren()) {
        engine::Object3D* found = FindModelObject(child);
        // 一つの子階層でモデルが見つかったら、残りの子を調べず返す。
        if (found)
            return found;
    }

    return nullptr;
}
} // namespace

namespace engine {

// 発生設定名と追従先を保持し、停止状態から開始します。
void GpuParticleEmitter::Initialize(const std::string& presetName, engine::Object3D* targetObject) {
    presetName_ = presetName;
    targetObject_ = targetObject;
    isPlaying_ = false;
    emitTimer_ = 0.0f;
}


// 再生中は経過秒数を積み、条件が揃えばこのフレームに一度だけ発生させます。
void GpuParticleEmitter::Update(float deltaTime) {
    // 停止中または設定名なしの場合は、発生時刻を進めない。
    if (!isPlaying_ || presetName_.empty())
        return;
    // 非有限か負の経過秒数では、発生時刻を更新しない。
    if (!std::isfinite(deltaTime) || deltaTime < 0.0f)
        return;

    // 0以下や非数の間隔では剰余が定義できないため、各更新で一度だけ発生させる。
    if (!std::isfinite(emitInterval_) || emitInterval_ <= 0.0f) {
        EmitOnce();
        emitTimer_ = 0.0f;
        return;
    }

    emitTimer_ += deltaTime;

    // 発生間隔に達した場合は一回だけ発生させ、次回のために端数を残す。
    if (emitTimer_ >= emitInterval_) {
        EmitOnce();
        // 長いフレームでも発生要求は一回に絞り、次回へは間隔未満の経過時間だけを持ち越します。
        emitTimer_ = std::fmod(emitTimer_, emitInterval_);
    }
}

// 初回の発生を一周期待たず、次の有効なUpdateで発生するようにタイマーを進めておく。
void GpuParticleEmitter::Play() { isPlaying_ = true; emitTimer_ = emitInterval_; }
// 次回開始に停止前の端数を持ち越さない。放出済みの粒子はGPU側の寿命で消える。
void GpuParticleEmitter::Stop() { isPlaying_ = false; emitTimer_ = 0.0f; }

// 発生元Objectのモデル情報と姿勢を収集し、設定済みSystemへ一回分の粒子を発生させます。
void GpuParticleEmitter::EmitOnce() {
    engine::Vector3 spawnPos = engine::Vector3::kZero;
    ID3D12Resource* vb = nullptr;
    uint32_t vCount = 0;
    uint32_t vStride = 0;
    uint32_t boneSrv = 0;
    engine::Matrix4x4 worldMat = { 1.0f,0.0f,0.0f,0.0f, 0.0f,1.0f,0.0f,0.0f, 0.0f,0.0f,1.0f,0.0f, 0.0f,0.0f,0.0f,1.0f };

    // 追従先がある場合は、その階層からメッシュを探して発生位置も求める。
    if (targetObject_) {
        // ルートにメッシュがない場合は、子階層のモデルを発生元として使う。
        engine::Object3D* modelObj = FindModelObject(targetObject_);

        // モデルを見つけた場合は、実際のモデルのワールド行列を使う。
        if (modelObj && modelObj->GetModel()) {
            worldMat = modelObj->GetWorldMatrix();
            engine::Model* model = modelObj->GetModel();
            const auto& modelData = model->GetModelData();

            // メッシュが存在する場合だけ、先頭メッシュの頂点とスキニング用の情報を渡す。
            if (!modelData.meshes.empty()) {
                vb = modelData.meshes[0].vertexResource.Get();
                vCount = static_cast<uint32_t>(modelData.meshes[0].vertices.size());
                vStride = sizeof(engine::Model::VertexData);
                boneSrv = model->GetBoneSrvIndex();
            }
        }
        // モデルが無ければ、追従先の行列だけを発生位置に使う。
        else {
            worldMat = targetObject_->GetWorldMatrix();
        }

        engine::Math math;
        // 平行移動を含めず、追従先の回転と拡縮でローカルオフセットを変換してから、発生元のワールド位置へ足します。
        engine::Vector3 worldOffset = math.TransformNormal(offset_, worldMat);
        spawnPos.x = worldMat.m[3][0] + worldOffset.x;
        spawnPos.y = worldMat.m[3][1] + worldOffset.y;
        spawnPos.z = worldMat.m[3][2] + worldOffset.z;
    }
    // 追従先が無ければ、オフセットをそのままワールド発生位置に使う。
    else {
        spawnPos = offset_;
    }

    // 頂点がない場合もメッシュ情報を渡し、直前の別エミッターのモデルを使い回さないようにします。
    GpuParticleManager::GetInstance()->SetEmitterMesh(vb, vCount, vStride, boneSrv);
    GpuParticleManager::GetInstance()->Emit(presetName_, spawnPos, worldMat);
}

} // namespace engine
