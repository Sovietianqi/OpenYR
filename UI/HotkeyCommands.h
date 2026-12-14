#pragma once

#include "../Core/Definitions.h"
#include "../Core/Macros.h"
#include "KeyboardClass.h"

class HouseClass;

// ============================================================================
// Command classes recovered from the vtable procs
// CheerCommandClass / DeployCommandClass / StopCommandClass all expose an
// `Executer` slot that immediately forwards to the matching `Execute`
// implementation (asm: retn 4 thunks at 0x4AB940 / 0x4ABA50 / 0x5688F0).
// ============================================================================
class CheerCommandClass {
public:
    // asm: CheerCommandClass_Executer -> CheerCommandClass_Execute
    static void Executer(uint32 flags) { Execute(flags); }

    // Causes every owned infantry unit to play its cheer animation.
    static void Execute(uint32 flags);
};

class DeployCommandClass {
public:
    // asm: DeployCommandClass_Executer -> DeployCommandClass_Execute
    static void Executer(uint32 flags) { Execute(flags); }

    // Issues the deploy/undeploy order to the currently selected units.
    static void Execute(uint32 flags);
};

class StopCommandClass {
public:
    // asm: StopCommandClass_Executer -> StopCommandClass_Execute
    static void Executer(uint32 flags) { Execute(flags); }

    // Halts the currently selected units' current activity.
    static void Execute(uint32 flags);
};

// ============================================================================
// wp22: 键盘命令登记适配器。
//
//  CommandClass 的原版接口只有 vtable+4 的 Get_Name（见 KeyboardClass.h），
//  KEYBOARDMD.INI 的 [Hotkey] 节按这个名字匹配命令。三个内建命令的可执行
//  入口是各自的静态 Executer；这里只提供注册表需要的名字面，不改上面三个
//  既有类的成员布局。
// ============================================================================
class CheerHotkeyCommand : public CommandClass {
public:
    const char* Get_Name() const override { return "Cheer"; }
};
class DeployHotkeyCommand : public CommandClass {
public:
    const char* Get_Name() const override { return "Deploy"; }
};
class StopHotkeyCommand : public CommandClass {
public:
    const char* Get_Name() const override { return "Stop"; }
};
