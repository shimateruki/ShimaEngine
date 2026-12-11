#define NOMINMAX
#include <cstdint>
#include "KeyConfig.h"
#include <dinput.h>
#include <Xinput.h>

namespace engine {

KeyConfig* KeyConfig::GetInstance() {
    // 入力割当をゲーム全体で共有し、シーン切替で消さない。
    static KeyConfig sInstance;
    return &sInstance;
}

void KeyConfig::Initialize() {
    // 再初期化でも独自アクションが残らないよう、固定の操作表を作り直す。
    bindings_.clear();
    bindings_["Forward"] = { 0x11, -1, XINPUT_GAMEPAD_DPAD_UP };       // W / 上十字
    bindings_["Backward"] = { 0x1F, -1, XINPUT_GAMEPAD_DPAD_DOWN };    // S / 下十字
    bindings_["Left"] = { 0x1E, -1, XINPUT_GAMEPAD_DPAD_LEFT };        // A / 左十字
    bindings_["Right"] = { 0x20, -1, XINPUT_GAMEPAD_DPAD_RIGHT };      // D / 右十字
    bindings_["Jump"] = { 0x39, -1, XINPUT_GAMEPAD_A };                // Space / Aボタン
    bindings_["Attack"] = { 0x2C, -1, XINPUT_GAMEPAD_X };              // Z / Xボタン
    bindings_["Dash"] = { 0x2A, -1, XINPUT_GAMEPAD_RIGHT_SHOULDER };   // L-Shift / RB

    // 能力・解除とロックオンは移動系と別のアクションへ割り当てる。
    bindings_["Ability"] = { 0x12, -1, XINPUT_GAMEPAD_Y };
    bindings_["MorphRelease"] = { 0x13, -1, XINPUT_GAMEPAD_B };        // R / Bボタン

    bindings_["LockOn"] = { DIK_Q, -1, XINPUT_GAMEPAD_RIGHT_THUMB };
    bindings_["LockOnNext"] = { DIK_G, -1, XINPUT_GAMEPAD_LEFT_THUMB };
    // 主・副操作はキーボード未割当とし、左右のマウスボタンと対応するパッド入力を指定する。
    bindings_["PrimaryAttack"] = { 0, 0, XINPUT_GAMEPAD_X };
    bindings_["SecondaryAction"] = { 0, 1, XINPUT_GAMEPAD_LEFT_SHOULDER };

}

std::int32_t KeyConfig::GetKeyCode(const std::string& actionName) const {
    // 未登録アクションはキーなしを意味する0で返す。
    auto it = bindings_.find(actionName);
    return (it != bindings_.end()) ? it->second.keyCode : 0;
}

WORD KeyConfig::GetPadCode(const std::string& actionName) const {
    // 未登録アクションのゲームパッド割当は空にする。
    auto it = bindings_.find(actionName);
    return (it != bindings_.end()) ? it->second.padCode : 0;
}

// キーコードを操作ガイドや設定画面で表示できる名称に変換する。
std::string KeyConfig::GetKeyName(std::int32_t keyCode) const {
    // 0は未割当。対応表のない非ゼロ値だけを末尾で16進表示する。
    if (keyCode == 0)
        return "None";

    switch (keyCode) {
        // --- メイン文字 ---
    case 0x01: return "Esc";

    case 0x02: return "1";
    case 0x03: return "2";
    case 0x04: return "3";
    case 0x05: return "4";

    case 0x06: return "5";
    case 0x07: return "6";
    case 0x08: return "7";
    case 0x09: return "8";

    case 0x0A: return "9";
    case 0x0B: return "0";

    case 0x0C: return "-";
    case 0x0D: return "=";
    case 0x0E: return "Backspace";

    case 0x0F: return "Tab";

    case 0x10: return "Q";
    case 0x11: return "W";
    case 0x12: return "E";
    case 0x13: return "R";

    case 0x14: return "T";
    case 0x15: return "Y";
    case 0x16: return "U";
    case 0x17: return "I";

    case 0x18: return "O";
    case 0x19: return "P";
    case 0x1A: return "[";
    case 0x1B: return "]";

    case 0x1C: return "Enter";
    case 0x1D: return "L-Ctrl";

    case 0x1E: return "A";
    case 0x1F: return "S";
    case 0x20: return "D";
    case 0x21: return "F";

    case 0x22: return "G";
    case 0x23: return "H";
    case 0x24: return "J";
    case 0x25: return "K";

    case 0x26: return "L";
    case 0x27: return ";";
    case 0x28: return "'";
    case 0x29: return "`";

    case 0x2A: return "L-Shift";
    case 0x2B: return "\\";

    case 0x2C: return "Z";
    case 0x2D: return "X";
    case 0x2E: return "C";
    case 0x2F: return "V";

    case 0x30: return "B";
    case 0x31: return "N";
    case 0x32: return "M";

    case 0x33: return ",";
    case 0x34: return ".";
    case 0x35: return "/";
    case 0x36: return "R-Shift";

    case 0x37: return "Numpad *";
    case 0x38: return "L-Alt";
    case 0x39: return "Space";

    case 0x3A: return "Caps Lock";

        // --- ファンクションキー ---
    case 0x3B: return "F1";
    case 0x3C: return "F2";
    case 0x3D: return "F3";
    case 0x3E: return "F4";

    case 0x3F: return "F5";
    case 0x40: return "F6";
    case 0x41: return "F7";
    case 0x42: return "F8";

    case 0x43: return "F9";
    case 0x44: return "F10";
    case 0x57: return "F11";
    case 0x58: return "F12";

        // --- テンキー関連 ---
    case 0x45: return "Num Lock";
    case 0x46: return "Scroll Lock";

    case 0x47: return "Num 7";
    case 0x48: return "Num 8";
    case 0x49: return "Num 9";
    case 0x4A: return "Num -";

    case 0x4B: return "Num 4";
    case 0x4C: return "Num 5";
    case 0x4D: return "Num 6";
    case 0x4E: return "Num +";

    case 0x4F: return "Num 1";
    case 0x50: return "Num 2";
    case 0x51: return "Num 3";
    case 0x52: return "Num 0";

    case 0x53: return "Num .";
    case 0x9C: return "Num Enter";
    case 0xB5: return "Num /";

        // --- 特殊・移動系 ---
    case 0x9D: return "R-Ctrl";

    case 0xB8: return "R-Alt";

    case 0xC7: return "Home";
    case 0xC8: return "Up Arrow";
    case 0xC9: return "PgUp";

    case 0xCB: return "Left Arrow";
    case 0xCD: return "Right Arrow";

    case 0xCF: return "End";
    case 0xD0: return "Down Arrow";
    case 0xD1: return "PgDn";

    case 0xD2: return "Insert";
    case 0xD3: return "Delete";

        // --- その他(メディア等) ---
    case 0xDB: return "L-Win";
    case 0xDC: return "R-Win";
    case 0xDD: return "Apps";
    }

    // リストにない場合は内部コードを表示
    char hex[16];
    sprintf_s(hex, "0x%02X", keyCode);
    return "Unknown (" + std::string(hex) + ")";
}

// XInputのボタン値を案内表示名に変換する。未登録の値は数値付きで返す。
std::string KeyConfig::GetPadName(WORD padCode) const {
    // 0はパッドの操作が未割当であることを表す。未知の非ゼロ値は数値付きで表示する。
    if (padCode == 0)
        return "None";
    // ボタン単体のXInput値を案内名へ変換する。ここでは複数ボタンの組み合わせを分解しない。
    switch (padCode) {
    case XINPUT_GAMEPAD_A: return "A";

    case XINPUT_GAMEPAD_B: return "B";

    case XINPUT_GAMEPAD_X: return "X";

    case XINPUT_GAMEPAD_Y: return "Y";

    case XINPUT_GAMEPAD_RIGHT_SHOULDER: return "RB";

    case XINPUT_GAMEPAD_LEFT_SHOULDER:  return "LB";

    case XINPUT_GAMEPAD_DPAD_UP:    return "D-Up";

    case XINPUT_GAMEPAD_DPAD_DOWN:  return "D-Down";

    case XINPUT_GAMEPAD_DPAD_LEFT:  return "D-Left";

    case XINPUT_GAMEPAD_DPAD_RIGHT: return "D-Right";

    case XINPUT_GAMEPAD_START: return "Start";

    case XINPUT_GAMEPAD_BACK:  return "Back";

    case XINPUT_GAMEPAD_LEFT_THUMB:  return "L3 (Stick)";

    case XINPUT_GAMEPAD_RIGHT_THUMB: return "R3 (Stick)";
    }

    // 個別に対応していないボタン値は、組み合わせを分解せず元の数値で表示する。
    return "Pad:" + std::to_string(padCode);
}

// 登録表の割り当てを参照で返す。未登録ならnullptr。
const BindData* KeyConfig::GetBindData(const std::string& actionName) const {
    // 呼び出し側へ所有権を渡さず、登録済みの割当だけ参照させる。
    auto it = bindings_.find(actionName);

    // 登録された操作だけ、保持している割当への参照を返す。
    if (it != bindings_.end()) {
        return &it->second;
    }

    return nullptr;
}

// 実際のDIKキーコードが固定入力表にあるかを調べる。
bool KeyConfig::IsKeyAssigned(std::int32_t keyCode) const {
    // エディターのショートカットと固定ゲーム操作が競合しないよう調べる。
    for (const auto& [action, binding] : bindings_) {
        // 固定のゲーム操作と同じキーを見つけたら、割当済みとして返す。
        if (binding.keyCode == keyCode)
            return true;
    }

    return false;
}

} // namespace engine
