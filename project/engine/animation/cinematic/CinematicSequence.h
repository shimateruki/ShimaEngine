#pragma once
#include <cstdint>

#include "engine/utility/math/Math.h"
#include "engine/animation/cinematic/CinematicPresentation.h"

#include <string>
#include <vector>
#include <array>
#include <filesystem>

namespace engine {

// Timeline上のトラックとシーンObjectを、名前またはイベントIDで結び付けます。
// 関連：CinematicSequence（この型を使う機能の本体）
struct CinematicObjectBinding {
    std::string targetName;
    std::int32_t targetEventId = -1; // イベントIDによる対象指定。-1は未指定。
};

// 対象Objectへ適用する変形の時間列。relative 系フラグは座標の基準を指定します。
// 各トラックの startTime・duration・ブレンド時間、およびマーカーの time は秒単位。
// 関連：CinematicSequence（この型を使う機能の本体）
struct CinematicTransformTrack {
    std::string name;
    CinematicObjectBinding binding;
    std::string legacyPathFile;
    float startTime = 0.0f; // シーケンス先頭からの開始秒数。
    bool enabled = true;
    bool muted = false; // 再生評価から一時的に除外するか。
    bool locked = false; // Editorでの変更を抑止するか。
    // 開始時の姿勢に記録値を足し、拡縮は倍率として掛けます。アンカー基準の指定があればそちらを優先します。
    bool relative = false;
    // 指定アンカーの位置とY回転を基準にします。対象とアンカーは親を持たないことが前提です。
    bool anchorRelative = false;
    // ローカルのキーフレーム時刻と、対応する演出上の合図。
    std::vector<std::pair<float, std::string>> timingSignals;
    // クリップの終端を越えた後も最後の姿勢を使用します。falseなら開始前の姿勢へ戻します。
    bool holdLast = true;
    std::vector<CinematicTransformKey> keys;
};

// 指定時刻から VFX シーケンスを再生するトラックです。
// 関連：CinematicSequence（この型を使う機能の本体）
struct CinematicVfxTrackData {
    std::string name;
    std::string startSignal; // 指定時は同名の合図を使う。
    CinematicObjectBinding binding;
    std::string sequenceName;
    std::string alternateSequenceName; // 差替条件成立時に使う素材。空なら通常素材を使う。
    float startTime = 0.0f; // シーケンス先頭からの開始秒数。
    float duration = 0.1f; // トラック・クリップの長さ（秒）。
    // trueなら開始時の対象位置をワールド座標で確定し、対象の拡縮・回転をVFXへ継承しない。
    bool snapshotTargetPosition = false;
    engine::Vector3 rootOffset = engine::Vector3::kZero;
    engine::Vector3 rootScale = {1.0f, 1.0f, 1.0f};
    bool enabled = true;
    bool muted = false; // 再生評価から一時的に除外するか。
};

// Camera Objectを使用する1つのカメラカットです。
// カメラ自身の追従・注視設定はCamera Object側、カット固有の時間とBlendはTimeline側で管理します。
// 関連：CinematicSequence（この型を使う機能の本体）
struct CinematicCameraShot {
    std::string name;
    CinematicObjectBinding binding;
    float startTime = 0.0f; // シーケンス先頭からの開始秒数。
    float duration = 1.0f; // トラック・クリップの長さ（秒）。
    float blendInDuration = 0.3f;
    float blendOutDuration = 0.3f;
    std::int32_t easing = 4;
    bool enabled = true;
    bool muted = false; // 再生評価から一時的に除外するか。
};

// Runtime側のAnimation Driverへ渡すAnimation Clipです。
// 関連：CinematicSequence（この型を使う機能の本体）
struct CinematicAnimationClipData {
    std::string name;
    CinematicObjectBinding binding;

    std::string driver;
    std::string clipName;

    float startTime = 0.0f; // シーケンス先頭からの開始秒数。
    float duration = 1.0f; // トラック・クリップの長さ（秒）。
    // 素材内の評価秒に掛ける倍率です。タイムラインに占める長さは duration が決めます。
    float playbackSpeed = 1.0f;

    float blendInDuration = 0.12f;
    std::int32_t easing = 4;

    bool loop = false;
    bool restoreOnStop = true;

    bool enabled = true;
    bool muted = false; // 再生評価から一時的に除外するか。
};

// 再生開始時刻・長さ・音量を持つ音声クリップです。
// 関連：CinematicSequence（この型を使う機能の本体）
struct CinematicAudioClipData {
    std::string name;
    std::string audioId;
    float startTime = 0.0f; // シーケンス先頭からの開始秒数。
    float duration = 0.1f; // トラック・クリップの長さ（秒）。
    float volume = 1.0f;
    bool loop = false;
    bool enabled = true;
    bool muted = false; // 再生評価から一時的に除外するか。
};

// シーン固有処理をTimelineの時刻へ接続する名前付きSignalです。
// 関連：CinematicSequence（この型を使う機能の本体）
struct CinematicSignalMarker {
    float time = 0.0f;
    std::string name;
    std::string signal;
    std::string payload;
    CinematicObjectBinding binding;
    bool enabled = true;
};

// イベントIDを持つObjectに対して、指定時刻のイベントを通知します。
// 関連：CinematicSequence（この型を使う機能の本体）
struct CinematicEventMarker {
    float time = 0.0f;
    std::int32_t eventId = 0;
    std::string name;
    CinematicObjectBinding binding;
};

// 担当：カットシーンのトラック・マーカーと対象の対応を保存する。
// 関連：CinematicPlayer（再生）、GhostDirector（編集）、CinematicPresentation（演出部品）
// 時刻・長さは秒。カメラ自身の追従設定はCamera Object側で保持する。
struct CinematicSequence {
  public:
    static constexpr std::int32_t kCurrentVersion = 8;

    // 各トラックを消去して制作時の初期値へ戻します。
    void Clear();

    // 時刻順で評価するトラックとマーカーを並べ替えます。
    void Sort();

    /// <summary>設定された長さと全トラックの最終時刻から、必要な再生時間を求めます。</summary>
    /// <returns>少なくとも 0.1 秒の再生時間。</returns>
    float GetAuthoredDuration() const;

    // ゲーム処理と見た目で同じSignal時刻を使い、別のタイマー設定を持たない。
    float GetSignalTime(const std::string& name, float fallback = 0.0f) const;
    // VFXの開始時刻を再生・尺の計算・Editor表示で共有する。
    float GetVfxStartTime(const CinematicVfxTrackData& track) const;

    // 合図を使って、トラックのキー時刻とタイムライン上の秒を相互変換する。
    float GetTransformTimelineTime(const CinematicTransformTrack& track, float keyTime) const;
    float GetTransformKeyTime(const CinematicTransformTrack& track, float timelineTime) const;
    // 終了指定を解決する。指定がなければ負数を返す。

    /// <summary>現在のシーケンスを JSON ファイルへ保存します。</summary>
    /// <param name="filePath">保存先のファイルパス。</param>
    /// <returns>ファイルを開いて保存できた場合は true。</returns>


    /// <summary>現在のシーケンスを JSON ファイルへ保存します。</summary>
    /// <param name="filePath">保存先のファイルパス。</param>
    /// <returns>ファイルを開いて保存できた場合は true。</returns>
    bool Save(const std::filesystem::path& filePath) const;

    // 保存内容をメモリ上で比較するため、同じJSONを文字列に変換する。
    std::string ToJsonText(std::int32_t indent = -1) const;

    /// <summary>JSON ファイルを読み込み、各トラックの時刻順を整えます。</summary>
    /// <param name="filePath">読み込むファイルパス。</param>
    /// <returns>読み込みと形式の検証に成功した場合は true。</returns>
    bool Load(const std::filesystem::path& filePath);

    std::int32_t version = kCurrentVersion;
    std::string name = "cinematic_sequence";
    float duration = 0.0f; // トラック・クリップの長さ（秒）。

    // ゲート等を共通原点にする。大きさや傾きは引き継がず、水平方向だけ使用する。
    CinematicObjectBinding anchor;
    float anchorYawOffset = 0.0f;

    // 役割名で作った演出を実シーンへ接続する。プレビュー専用Object名は保存しない。
    bool useContactSubjects = false; // 接触通知中の再生では起点・相手を優先。通常プレビューは保存した割り当て。
    std::array<CinematicObjectBinding, 3> roleBindings;

    // 制作空間の仮モデル。ゲーム側の対象モデルは変更しない。
    std::array<std::string, 2> previewModels = {"Characters/slime_pink", "Primitives/cube"};

    // 編集と保存の対象となるトラックと時刻マーカーです。
    std::vector<CinematicTransformTrack> transformTracks;
    std::vector<CinematicVfxTrackData> vfxTracks;
    std::vector<CinematicCameraShot> cameraShots;
    std::vector<CinematicAnimationClipData> animationClips;
    std::vector<CinematicAudioClipData> audioClips;
    std::vector<CinematicSignalMarker> signals;
    std::vector<CinematicEventMarker> events;
    CinematicPresentation presentation;
};

// エディターの軌跡表示・キー記録と再生器で同じ座標変換を使用する。
// local と world を水平アンカー基準で相互変換する。yaw はラジアン。
engine::Vector3 CinematicAnchorPosition(const engine::Vector3& local, const engine::Vector3& origin, float yaw);
// ワールド位置を、基準位置とヨー回転に対するローカル位置へ戻す。
engine::Vector3 CinematicAnchorLocalPosition(const engine::Vector3& world, const engine::Vector3& origin, float yaw);

} // namespace engine

// 既存呼び出しとの互換名。新規コードは engine:: の正式名を使用する。
using engine::CinematicObjectBinding;
using engine::CinematicTransformKey;
using engine::CinematicTransformTrack;
using engine::CinematicVfxTrackData;
using engine::CinematicCameraShot;
using engine::CinematicAnimationClipData;
using engine::CinematicAudioClipData;
using engine::CinematicSignalMarker;
using engine::CinematicEventMarker;
using engine::CinematicSequence;
using engine::CinematicAnchorPosition;
using engine::CinematicAnchorLocalPosition;
