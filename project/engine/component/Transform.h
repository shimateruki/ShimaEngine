#pragma once
#include "engine/utility/math/Math.h"

namespace engine {

// 担当：ローカル姿勢と親子関係から、ローカル・ワールド行列を計算する。
// 関連：Object3D / Collider（姿勢を参照）、Math（行列計算）
// 主な入口：UpdateMatrix
struct Transform {
    // scale・rotate・translateは親に対するローカル値。Euler回転の単位はラジアン。
    engine::Vector3 scale = { 1.0f, 1.0f, 1.0f };
    engine::Vector3 rotate = engine::Vector3::kZero; // インスペクター表示・操作用
    engine::Vector3 translate = engine::Vector3::kZero;

    engine::Quaternion quaternion = { 0.0f, 0.0f, 0.0f, 1.0f };
    bool isQuaternionMaster = true; // falseの場合、次のUpdateMatrixでEuler角から再計算する。

    engine::Matrix4x4 matLocal = engine::Math::MakeIdentity4x4();
    engine::Matrix4x4 matWorld = engine::Math::MakeIdentity4x4();
    // 親Transformは借用し、親のmatWorldを先に更新した状態でUpdateMatrixを呼ぶ。
    const Transform* parent = nullptr;

    /// <summary>拡縮、回転、移動と親行列からローカル/ワールド行列を更新する。</summary>
    void UpdateMatrix() {
        engine::Math math;
        engine::Matrix4x4 matScale = math.MakeScaleMatrix(scale);

        // オイラー角を設定してそちらが優先になっている間だけ、回転クォータニオンを作り直す。
        if (!isQuaternionMaster) {
            quaternion = math.EulerToQuaternion(rotate);
            isQuaternionMaster = true; // 一度作ったらクォータニオン優先に戻す
        }

        engine::Matrix4x4 matRot = math.MakeRotateQuaternionMatrix(quaternion);
        engine::Matrix4x4 matTrans = math.MakeTranslateMatrix(translate);

        // 頂点を物体原点から拡縮し、その結果を回転してから親に対する位置へ移す。
        matLocal = math.Multiply(math.Multiply(matScale, matRot), matTrans);

        // 行ベクトルの順序に合わせ、ローカル姿勢の後ろへ親のワールド姿勢を掛ける。
        // 親が設定されていれば、先に更新済みの親行列を合成してワールド姿勢へ変換する。
        if (parent) {
            matWorld = math.Multiply(matLocal, parent->matWorld);
        // 親を持たないときは、ローカル姿勢がそのままワールド姿勢になる。
        } else {
            matWorld = matLocal;
        }
    }
};

} // namespace engine
