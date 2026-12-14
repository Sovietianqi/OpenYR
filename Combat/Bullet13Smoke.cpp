// ============================================================================
// BULLET13 受控 smoke 场景（wp13 剩余孤儿函数接线验证）
//
// 单独成 TU：CMake GLOB 会把它编进 gamerecon，而 tools 下的最小 TU 集合不含
// 本文件，避免静态注册器引用未链接的 OpenYRSmoke::Register。
//
// 真实消费链：构造真实的弹头 / 武器 / 弹道类型与一枚子弹实例，把 Type/Weapon
// 指针挂到子弹上 -> 逐项调用 9 个 BulletClass getter + 1 个 WeaponTypeClass
// 查询 -> [BULLET13] 探针。全部收进 OPENYR_BULLET13_SMOKE 门控，默认路径
// 零副作用、零输出。
// ============================================================================
#include "BulletClass.h"
#include "BulletTypeClass.h"
#include "WeaponTypeClass.h"
#include "WarheadTypeClass.h"
#include "../Math/CoordStruct.h"
#include <Core/SmokeRegistry.h>

#include <cstdio>
#include <cstdlib>

static void Bullet13_Smoke()
{
    if (std::getenv("OPENYR_BULLET13_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    // 用 FindOrAllocate 取得与实战同类的真实类型实例；各属性取非默认值，
    // 使 getter 返回可辨识的结果（而非构造默认）。
    WarheadTypeClass* pWH = WarheadTypeClass::FindOrAllocate("B13WH");
    BulletTypeClass*  pBT = BulletTypeClass::FindOrAllocate("B13BT");
    WeaponTypeClass*  pW  = WeaponTypeClass::FindOrAllocate("B13WG");
    if (pWH == nullptr || pBT == nullptr || pW == nullptr) {
        std::fprintf(stderr, "[BULLET13] smoke skip: type alloc failed\n");
        return;
    }

    // Dropping + Inaccurate + ROT>0：让 Motion/IsGravity/IsInaccurate/
    // IsHoming_obsolete 都落到非默认分支。
    pWH->Wall = true;                 // CanHitWall -> true
    pBT->Dropping = true;
    pBT->Inaccurate = true;
    pBT->ROT = 4;
    pBT->ProjectileSpeed = 100;
    pW->Warhead = pWH;
    pW->Projectile = pBT;
    pW->Damage = 37;

    BulletClass* pBullet = new BulletClass(pBT);
    if (pBullet == nullptr) {
        std::fprintf(stderr, "[BULLET13] smoke skip: bullet alloc failed\n");
        return;
    }
    // 把 Weapon 指针挂到实例上；Damage / Location 取非默认值。
    pBullet->SetWeaponType(pW);
    pBullet->Damage = 41;
    pBullet->Location = CoordStruct(100, 200, 300);

    // ① IsHoming_obsolete —— 读 Class->ROT > 0。
    std::fprintf(stderr, "[BULLET13] IsHoming_obsolete=%d ROT=%d\n",
                 pBullet->IsHoming_obsolete() ? 1 : 0, pBT->ROT);
    // ② Get_Bullet_Size —— 转发 Size()，恒为 0x160。
    std::fprintf(stderr, "[BULLET13] Get_Bullet_Size=%d\n",
                 pBullet->Get_Bullet_Size());
    // ③ GetLocation —— 返回实例坐标副本。
    const CoordStruct loc = pBullet->GetLocation();
    std::fprintf(stderr, "[BULLET13] GetLocation=(%d,%d,%d)\n",
                 static_cast<int>(loc.X), static_cast<int>(loc.Y),
                 static_cast<int>(loc.Z));
    // ④ GetDamage —— 返回实例 Damage。
    std::fprintf(stderr, "[BULLET13] GetDamage=%d\n", pBullet->GetDamage());
    // ⑤ IsBulletGravity —— 读取构造期由 type->Dropping 派生的 IsGravity。
    std::fprintf(stderr, "[BULLET13] IsBulletGravity=%d\n",
                 pBullet->IsBulletGravity() ? 1 : 0);
    // ⑥ IsBulletInaccurate —— 读取构造期由 type->Inaccurate 派生的 IsInaccurate。
    std::fprintf(stderr, "[BULLET13] IsBulletInaccurate=%d\n",
                 pBullet->IsBulletInaccurate() ? 1 : 0);
    // ⑦ GetBulletType —— 返回 Class 指针（核对 ID）。
    BulletTypeClass* pGotBT = pBullet->GetBulletType();
    std::fprintf(stderr, "[BULLET13] GetBulletType=%s match=%d\n",
                 (pGotBT != nullptr) ? pGotBT->ID : "?",
                 (pGotBT == pBT) ? 1 : 0);
    // ⑧ GetMotion —— 返回构造期由类型标志派生的 Motion。
    std::fprintf(stderr, "[BULLET13] GetMotion=%d\n",
                 static_cast<int>(pBullet->GetMotion()));
    // ⑨ GetWeaponType —— 返回 WeaponType 指针（核对 ID）。
    WeaponTypeClass* pGotW = pBullet->GetWeaponType();
    std::fprintf(stderr, "[BULLET13] GetWeaponType=%s match=%d\n",
                 (pGotW != nullptr) ? pGotW->ID : "?",
                 (pGotW == pW) ? 1 : 0);
    // ⑩ CanHitWall —— WeaponTypeClass 查询：Warhead->Wall。
    std::fprintf(stderr, "[BULLET13] CanHitWall=%d wh=%s\n",
                 pW->CanHitWall() ? 1 : 0,
                 (pW->Warhead != nullptr) ? pW->Warhead->ID : "?");

    delete pBullet;
}
OPENYR_SMOKE_REGISTER(Bullet13_Smoke)
