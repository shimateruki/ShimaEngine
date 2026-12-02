# ShimaEngine

DirectX 12 を使用した Windows 向けの 3D ゲームと、そのシーンや演出を調整するエディターです。

## Visual Studio からの起動

1. Visual Studio 2022 または対応する後継版に「C++ によるデスクトップ開発」と Windows SDK をインストールします。
2. [ShimaEngine.sln](project/ShimaEngine.sln) を開き、プラットフォームに x64 を選びます。
3. エディターで調整するときは Development または Debug、配布用は Release を選んでビルドします。
4. Visual Studio から起動します。素材の相対パスは project フォルダーを基準とします。

## タイトル演出の調整

[タイトル演出の設定](project/Resources/json/title/presentation.json)で、コントローラー案内、ロゴ、メニュー、セーブ選択、主人公の動きを調整できます。タイトルに入り直すと再読み込みします。時刻と時間は秒（`glyphIntervalMs` のみミリ秒）、UIの移動量はピクセルです。`patrolOffsetsXZ` は主人公の配置位置からの相対経路で、最初と最後を `[0, 0]` にします。

## テクスチャ読み込み

* 自動DDS変換・キャッシュシステム
    * PNG・JPG・JPEG・TGA・HDR形式の元画像を、用途に合ったDDS形式へ自動変換します。
    * DDSの有無・更新日時・SHA-256ハッシュ・圧縮形式を比較し、必要な画像だけを変換します。
    * 最新のDDSがある場合は元画像よりDDSを優先して読み込み、テクスチャ読み込み時の負荷を軽減します。
    * DDSがない、または古い場合は元画像を読み込み、処理に時間がかかった画像をバックグラウンド変換キューへ登録します。
    * マニフェストとMutexを利用し、不要な再変換や変換処理の多重実行を防ぎます。

[![DebugBuild](https://github.com/shimateruki/DirectXGame/actions/workflows/DebugBulid.yml/badge.svg)](https://github.com/shimateruki/DirectXGame/actions/workflows/DebugBulid.yml)
[![ReleaseBuild](https://github.com/shimateruki/DirectXGame/actions/workflows/main.yml/badge.svg)](https://github.com/shimateruki/DirectXGame/actions/workflows/main.yml)
[![DevelopmentBuild](https://github.com/shimateruki/DirectXGame/actions/workflows/DevelopmentBuild.yml/badge.svg)](https://github.com/shimateruki/DirectXGame/actions/workflows/DevelopmentBuild.yml)
