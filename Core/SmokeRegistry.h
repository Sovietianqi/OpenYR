#pragma once

// 第十轮起统一的受控 smoke 场景注册器。
//
// 每个功能模块把自己的场景函数注册进来即可，无需修改公共每帧调度文件、
// 也不会互相抢 TechnoClass::Update 的插入点。场景函数必须自行完成
// 「env 开关检查 + 一次性 s_done 门控」，默认路径零副作用、零输出。
namespace OpenYRSmoke
{
    using SmokeFn = void (*)();

    // 静态构造期注册，最多 32 个场景。
    void Register(SmokeFn fn);

    // 每帧调用全部已注册场景（各场景内部自行门控）。
    void RunAll();
}

// 用法（放在场景函数定义之后）：
//   #include <Core/SmokeRegistry.h>
//   static void My9_Smoke() {
//       if (std::getenv("OPENYR_MY9_SMOKE") == nullptr) return;
//       static bool s_done = false; if (s_done) return; s_done = true;
//       ... 探针输出 ...
//   }
//   OPENYR_SMOKE_REGISTER(My9_Smoke)
#define OPENYR_SMOKE_REGISTER(fn)                                        \
    namespace {                                                          \
    struct OpenYRSmokeReg_##fn {                                         \
        OpenYRSmokeReg_##fn() { OpenYRSmoke::Register(&fn); }             \
    } s_openyr_smoke_reg_##fn;                                           \
    }
