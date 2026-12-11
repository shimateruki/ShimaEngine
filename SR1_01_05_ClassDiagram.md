# SR1_01_05 UMLクラス図

プレイヤーの待機・走行・ジャンプと、それらを切り替える State パターンを示します。

![プレイヤーの状態と処理の分担](SR1_01_05_ClassDiagram.png)

[提出用PDF](project/submission/SR1_01_05/PlayerClassDiagram.pdf)

## クラス図のテキスト定義

```mermaid
classDiagram
    class Player {
        -unique_ptr~IAnimationState~ state_
        -unique_ptr~PlayerMover~ mover_
        -unique_ptr~PlayerBaseCombatController~ baseCombatController_
        -unique_ptr~PlayerCopyAbilityController~ copyAbilityController_
        +Update(float deltaTime) void
        +ChangeState(unique_ptr~IAnimationState~ newState) void
    }

    class IAnimationState {
        <<abstract>>
        +Enter(Player* player) void
        +Update(Player* player, float deltaTime) void
        +Exit(Player* player) void
    }

    class PlayerStateIdle
    class PlayerStateRun
    class PlayerStateJump

    class PlayerMover {
        +Update(float deltaTime) void
    }
    class PlayerBaseCombatController {
        +Update(Player& player, float deltaTime) void
    }
    class PlayerCopyAbilityController {
        +Update(Player& player, float deltaTime) void
    }

    IAnimationState <|-- PlayerStateIdle
    IAnimationState <|-- PlayerStateRun
    IAnimationState <|-- PlayerStateJump
    Player *-- "0..1" IAnimationState : state_
    Player *-- PlayerMover : mover_
    Player *-- PlayerBaseCombatController : baseCombatController_
    Player *-- PlayerCopyAbilityController : copyAbilityController_
```

## クラスと関係

- **継承（白抜きの三角、先端は基底クラス側）**。待機を担当する `PlayerStateIdle`、地上走行を担当する `PlayerStateRun`、空中での動作を担当する `PlayerStateJump` は、いずれも `engine::IAnimationState` を public 継承します。状態の開始・更新・終了を、それぞれ `Enter`・`Update`・`Exit` で実装します。 [状態クラスの宣言](project/game/actor/player/state/PlayerState.Basic.h#L8) · [基底クラスの宣言](project/engine/utility/state/IAnimationState.h#L10)
- **コンポジション（黒いひし形は所有側の `Player`）**。`Player` は現在の状態を `state_` に `std::unique_ptr<engine::IAnimationState>` で所有します。多重度の `0..1` は、状態が空か、1つだけ入っていることを示します。移動・ジャンプを担当する `PlayerMover`、通常攻撃を担当する `PlayerBaseCombatController`、コピー能力の入力を担当する `PlayerCopyAbilityController` も、`Player` が `std::unique_ptr` で保持します。 [所有メンバーの宣言](project/game/actor/player/Player.h#L546)
- **状態の切り替え**。`Player::ChangeState()` は切り替えを受理すると、現在の状態があれば `Exit(this)` を呼び、新しい状態を `state_` へ移し、新しい状態があれば `Enter(this)` を呼びます。 [状態の切り替え処理](project/game/actor/player/Player.cpp#L1211)
