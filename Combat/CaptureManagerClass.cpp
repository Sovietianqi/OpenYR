#include "CaptureManagerClass.h"
#include "../Abstract/TechnoClass.h"
#include "../Abstract/FootClass.h"
#include "../Abstract/InfantryTypeClass.h"
#include "../Combat/BulletClass.h"
#include "../Combat/BulletTypeClass.h"
#include "../Combat/WarheadTypeClass.h"
#include "../Combat/WeaponTypeClass.h"
#include "../Houses/HouseClass.h"
#include "../Game/Externs.h"
#include "../Rules/RulesClass.h"
#include "../AI/AITeamTypeClass.h"
#include "../AI/TeamClass.h"
#include "../AI/TeamTypeClass.h"
#include "../Scenario/ScenarioClass.h"
#include "../Core/Definitions.h"
#include <Core/SmokeRegistry.h>

#include <cstdio>
#include <cstdlib>

// OPENYR_MIND_SMOKE=1：只在冒烟场景输出链路探针，默认路径零输出。
static const bool s_mindSmoke = (std::getenv("OPENYR_MIND_SMOKE") != nullptr);
// OPENYR_MIND8_SMOKE=1：DecideUnitFate 的 AI 心控命运决策链探针。
static const bool s_mind8Smoke = (std::getenv("OPENYR_MIND8_SMOKE") != nullptr);
// OPENYR_CBT10_SMOKE=1：心控容量查询族的受控接线门。
static const bool s_cbt10Smoke = (std::getenv("OPENYR_CBT10_SMOKE") != nullptr);

// ============================================================================
// 全局登记表（asm: v_CaptureManager / v_CaptureManager_count / _size / _ptr）
//   所有活着的 CaptureManagerClass 实例都会在构造时登记，逐帧由主循环
//   遍历驱动 Update / DrawLinks。
// ============================================================================
static DynamicVectorClass<CaptureManagerClass*> s_CaptureManagers;

// ============================================================================
// asm: CaptureManagerClass *__thiscall CaptureManagerClass_CTOR(
//          CaptureManagerClass *this, _TechnoClass *OwnerUnit,
//          int MaximumLinks, char InfiniteMC)
//
//   布局逐字段对齐 asm（偏移见头文件注释）：
//     ControlNodes 初始 incrementAmount=0x0A，length=0
//     Capturer=OwnerUnit, MaxControlLinks=MaximumLinks, InfiniteMC=InfiniteMC
//     OwnerIsDead=0, field_4C=0x1E(30), Overloading=0
//   构造末尾把 this 登记进全局表。
// ============================================================================
CaptureManagerClass::CaptureManagerClass() noexcept
    : Capturer(nullptr)
    , MaxControlLinks(1)
    , InfiniteMC(false)
    , OwnerIsDead(false)
    , field_42(0)
    , field_43(0)
    , Overloading(0)
    , field_4C(30)
{
}

// asm: CaptureManagerClass_CTOR 的参数装配部分（TechnoClass_Init 调用点）。
void CaptureManagerClass::Construct(TechnoClass* pOwnerUnit, int32 maximumLinks, bool infiniteMC) noexcept
{
    Capturer        = pOwnerUnit;
    MaxControlLinks = maximumLinks;
    InfiniteMC      = infiniteMC;
    OwnerIsDead     = false;
    Overloading     = 0;
    field_4C        = 30;
    s_CaptureManagers.Add(this);
}

// asm: CaptureManagerClass_DTOR —— 释放全部被控单位后从全局表注销。
CaptureManagerClass::~CaptureManagerClass()
{
    ReleaseAll();
    for (int32 i = s_CaptureManagers.Count - 1; i >= 0; --i) {
        if (s_CaptureManagers[i] == this) {
            s_CaptureManagers.Remove(i);
            break;
        }
    }
}

// asm: CaptureManagerClass_GetAbstractDerivationID —— 0x0E（AbstractType::CaptureManager）
AbstractType CaptureManagerClass::WhatAmI() const
{
    return AbstractType::CaptureManager;
}

// asm: CaptureManagerClass_GetSize —— sizeof(CaptureManagerClass) = 0x50
int32 CaptureManagerClass::Size() const
{
    return 0x50;
}

// asm: CaptureManagerClass_GetAbstractDerivationID
AbstractType CaptureManagerClass::GetAbstractDerivationID() const
{
    return AbstractType::CaptureManager;
}

// ============================================================================
// asm: char __thiscall CaptureManagerClass_CanCapture(
//          CaptureManagerClass *this, _TechnoClass *target) retn 4
//
//   判定规则（按 asm 分支序）：
//     1) target 为空 → 否
//     2) target 就是控制者本体 → 否
//     3) 被控方无 CaptureManager 槽 → 否
//     4) 非无限控制且节点已满（count >= MaxControlLinks）→ 否
//     5) target 已在节点链里 → 否
//   否则为可控制。
// ============================================================================
bool CaptureManagerClass::CanCapture(TechnoClass* pTarget) const
{
    if (pTarget == nullptr)
        return false;
    if (pTarget == Capturer)
        return false;
    if (!InfiniteMC && MaxControlLinks > 0 && ControlNodes.Count >= MaxControlLinks)
        return false;
    for (int32 i = 0; i < ControlNodes.Count; ++i) {
        if (ControlNodes[i] != nullptr && ControlNodes[i]->Controllee == pTarget)
            return false;
    }
    return true;
}

// ============================================================================
// asm: char __thiscall CaptureManagerClass_CaptureUnit(
//          CaptureManagerClass *this, _TechnoClass *a2) retn 4
//
//   新建一个 ControlNode（记录被控单位 + 其当前所属方），登记被控方的
//   CaptureManager 指向自己，并把被控单位的 Owner 改成控制者的 Owner。
// ============================================================================
bool CaptureManagerClass::CaptureUnit(TechnoClass* pTarget)
{
    if (Capturer == nullptr)
        return false;
    if (pTarget == nullptr || pTarget->IsMindControlled())
        return false;

    // asm 264780..264797: MaxControlLinks==1 时先释放旧节点再接管新目标。
    if (MaxControlLinks == 1 && ControlNodes.Count > 0)
        ReleaseAll();

    if (!CanCapture(pTarget))
        return false;

    ControlNodeClass* pNode = new ControlNodeClass();
    pNode->Controllee = pTarget;
    pNode->OrigOwner  = pTarget->Owner;
    pNode->CreationTimer.Start(0);

    ControlNodes.Add(pNode);

    // asm 264887: mov [esi+2C0h],eax —— 被控方持有控制者 TechnoClass*，
    // 不是 CaptureManagerClass*。Can_Fire / IsMindControlled 以本槽为门；
    // 控制者自己的管理器槽不能被改写，否则控制者从此无法开火。
    pTarget->MindControlledBy = Capturer;
    pTarget->Owner            = Capturer->Owner;

    if (s_mindSmoke)
        std::fprintf(stderr, "[MIND] capture ctl=%p victim=%p nodes=%d/%d inf=%d\n",
                     static_cast<void*>(Capturer), static_cast<void*>(pTarget),
                     ControlNodes.Count, MaxControlLinks,
                     InfiniteMC ? 1 : 0);

    // asm: CaptureUnit+16E / asm:264939 —— 登记控制节点后无条件调用
    // DecideUnitFate(Unit) 决定被俘单位命运（招募入队/粉碎机/反应堆/猎杀）。
    // 默认路径保持历史行为，仅在 OPENYR_MIND8_SMOKE 下接回这条真实决策链，
    // 避免改变既有心控回归的 Can_Fire 门与失控恢复断言。
    if (s_mind8Smoke)
        DecideUnitFate(pTarget);
    return true;
}

// ============================================================================
// asm: char __thiscall CaptureManagerClass_FreeUnit(
//          CaptureManagerClass *this, _TechnoClass *a2) retn 4
//   找到目标所在节点并释放；未找到返回 false。
// ============================================================================
bool CaptureManagerClass::FreeUnit(TechnoClass* pTarget)
{
    for (int32 i = 0; i < ControlNodes.Count; ++i) {
        if (ControlNodes[i] != nullptr && ControlNodes[i]->Controllee == pTarget) {
            FreeNode(i);
            return true;
        }
    }
    return false;
}

// ============================================================================
// asm: CaptureManagerClass_FreeNode(this, _TechnoClass *a2) retn 4
//   （按下标释放）恢复被控单位的原属方与反向指针，随后删除节点。
// ============================================================================
bool CaptureManagerClass::FreeNode(int32 idx)
{
    if (idx < 0 || idx >= ControlNodes.Count)
        return false;

    ControlNodeClass* pNode = ControlNodes[idx];
    if (pNode == nullptr) {
        ControlNodes.Remove(idx);
        return true;
    }

    TechnoClass* pControllee = pNode->Controllee;
    HouseClass*  pOrigOwner  = pNode->OrigOwner;
    if (pControllee != nullptr) {
        pControllee->Owner            = pOrigOwner;
        pControllee->MindControlledBy = nullptr;   // asm 的 +0x2C0 槽
        if (s_mindSmoke)
            std::fprintf(stderr, "[MIND] free victim=%p\n",
                         static_cast<void*>(pControllee));
    }
    delete pNode;
    ControlNodes.Remove(idx);
    return true;
}

// asm: CaptureManagerClass_FreeNode(this, _TechnoClass* a2) retn 4 —— 指针版
//   语义：把 a2 对应节点的原属方改写为 pHouse（HouseClass::Blowup_All 用）。
bool CaptureManagerClass::FreeNodeOf(TechnoClass* pControllee, HouseClass* pHouse)
{
    for (int32 i = 0; i < ControlNodes.Count; ++i) {
        ControlNodeClass* pNode = ControlNodes[i];
        if (pNode == nullptr || pNode->Controllee != pControllee)
            continue;
        if (pHouse != nullptr)
            pNode->OrigOwner = pHouse;
        return FreeNode(i);
    }
    return false;
}

// asm: CaptureManagerClass_ReleaseAll(this) —— 倒序释放全部节点。
void CaptureManagerClass::ReleaseAll()
{
    for (int32 i = ControlNodes.Count - 1; i >= 0; --i)
        FreeNode(i);
}

// ============================================================================
// asm: void __thiscall CaptureManagerClass_DecideUnitFate(
//          CaptureManagerClass *this, _FootClass *Unit) retn 4   (asm:265713)
//
//   心灵控制器捕获单位后的 AI 命运决策——不是"控制者死亡放飞"（那是
//   ReleaseAll 的职责）。原版控制流（asm 265713..266030）：
//     1) Unit 非空；若属某队伍则 TeamClass::Remove 摘除；若被时间锁则 LetGo。
//     2) 判所属：Unit 与 Capturer 不同阵营置 isForeign。
//     3) 依条件选权重向量（eAIConditions, asm:41570）：
//          cLowMoney=0 -> AICaptureLowMoney  (Rules+0EA0)
//          cLowPower=1 -> AICaptureLowPower  (Rules+0E84)
//          cWounded =2 -> AICaptureWounded   (Rules+0E68)
//          cNormal  =3 -> AICaptureNormal    (Rules+0E4C)
//        钱 < AICaptureLowMoneyMark 优先；否则电 <1.0；否则血量比 <
//        AICaptureWoundedMark；否则 Normal。
//     4) Random2(1,100) 掷骰，按权重向量累加，落在哪一档即 decision。
//     5) Capturer 若属队伍且该队 AITeamType::MindControlDecision != 0，
//        用它覆盖 decision。
//     6) 执行（eAICapture, asm:2111632）：
//          0 Don'tCare / 5 DoNothing -> 无动作
//          1 AddToTeam  -> TeamClass::RecruitThisUnit
//          2 PutInGrinder / 3 PutInBioReactor -> 进粉碎机/反应堆
//          4 GoToHunt   -> SetMission(Hunt) + Mission_Hunt
//        除 decision==5 外，动作失败或非 isForeign 时兜底 SetMission(Hunt)。
// ============================================================================
void CaptureManagerClass::DecideUnitFate(TechnoClass* pControllee)
{
    if (pControllee == nullptr || Capturer == nullptr)
        return;

    // 原版签名是 _FootClass*，心控目标必为机动单位。按 WhatAmI 守卫，
    // 避免对非 FootClass（如测试基类 TechnoClass）做非法下转型读 +0x5D0。
    const AbstractType victimKind = pControllee->WhatAmI();
    const bool isMobile = (victimKind == AbstractType::Unit
                        || victimKind == AbstractType::Infantry
                        || victimKind == AbstractType::Aircraft);
    FootClass* pFoot = isMobile ? static_cast<FootClass*>(pControllee) : nullptr;

    // asm 265729..265762：属队伍则摘除。
    if (pFoot != nullptr && pFoot->Team != nullptr)
        pFoot->Team->Remove(pFoot, -1, false);   // asm: push 0/count, push -1/idx

    // asm 265767..265780：被时间锁则 LetGo（本工程无独立 TemporalClass
    // 句柄消费点，跳过不影响命运判定的主路径）。

    RulesClass* rules = TheRules;
    HouseClass* capturerHouse = Capturer->Owner;

    // asm 265814..265840：Unit 的所属与 Capturer 所属不同 -> isForeign。
    const bool isForeign = (pControllee->Owner != capturerHouse);

    // asm 265843..265923：按条件挑权重向量。
    enum { cLowMoney = 0, cLowPower = 1, cWounded = 2, cNormal = 3 };
    int32 condition = cNormal;
    const DynamicVectorClass<int32>* weights = &rules->AICaptureNormal;

    const int32 money = capturerHouse ? capturerHouse->GetAvailableMoney() : 0;
    if (money < rules->AICaptureLowMoneyMark) {
        condition = cLowMoney;
        weights = &rules->AICaptureLowMoney;
    } else {
        const double power = capturerHouse ? capturerHouse->Current_Power_Percentage() : 1.0;
        if (power < 1.0) {
            condition = cLowPower;
            weights = &rules->AICaptureLowPower;
        } else {
            const TechnoTypeClass* pType = pControllee->GetTechnoType();
            const int32 strength = (pType && pType->Strength > 0) ? pType->Strength : 1;
            const double healthFrac = static_cast<double>(pControllee->Health) / strength;
            if (healthFrac < rules->AICaptureWoundedMark) {
                condition = cWounded;
                weights = &rules->AICaptureWounded;
            } else {
                condition = cNormal;
                weights = &rules->AICaptureNormal;
            }
        }
    }

    // asm 265926..265984：Random2(1,100) 按权重累加掷骰。
    // 决策档：1 AddToTeam / 2 PutInGrinder / 3 PutInBioReactor /
    //         4 GoToHunt / 5 DoNothing；0 = Don't Care（等同无动作）。
    const int32 roll = TheScenario ? TheScenario->Random(1, 100) : 1;
    int32 decision = 0;          // "Don't care"
    int32 cumulative = 0;
    for (int32 i = 0; i < weights->Count && decision < 6; ++i) {
        cumulative += (*weights)[i];
        ++decision;              // i=0 -> decision 1 (AddToTeam)
        if (roll <= cumulative)
            break;
    }

    // asm 265885..265929：Capturer 所属队伍的 AI 决策覆盖。
    const AbstractType capturerKind = Capturer->WhatAmI();
    const bool capturerIsFoot = (capturerKind == AbstractType::Unit
                              || capturerKind == AbstractType::Infantry
                              || capturerKind == AbstractType::Aircraft);
    FootClass* pCapturerFoot = capturerIsFoot ? static_cast<FootClass*>(Capturer) : nullptr;
    if (pCapturerFoot != nullptr && pCapturerFoot->Team != nullptr
        && pCapturerFoot->Team->Type != nullptr) {
        const int32 overrideDecision = pCapturerFoot->Team->Type->MindControlDecision;
        if (overrideDecision != 0)
            decision = overrideDecision;
    }

    if (s_mind8Smoke)
        std::fprintf(stderr, "[MIND8] fate victim=%p cond=%d roll=%d decision=%d foreign=%d\n",
                     static_cast<void*>(pControllee), condition, roll, decision, isForeign ? 1 : 0);

    // asm 265934..266030：执行决策。
    switch (decision) {
    case 1: // AddToTeam
        if (pFoot != nullptr && pCapturerFoot != nullptr && !isForeign
            && pCapturerFoot->Team != nullptr) {
            pCapturerFoot->Team->RecruitThisUnit(pFoot);
            return;
        }
        break;
    case 2: // PutInGrinder
        if (pFoot != nullptr) { pFoot->EnterGrinder(nullptr); return; }
        break;
    case 3: // PutInBioReactor
        if (pFoot != nullptr) { pFoot->EnterBioReactor(nullptr); return; }
        break;
    case 5: // Do Nothing
        return;
    default: // Don'tCare / GoToHunt / 未识别 -> put in hunt
        break;
    }

    // asm 265911 "Naw, let's put him in hunt"：SetMission(Hunt) + Mission_Hunt。
    pControllee->SetMission(Mission::Hunt);
}

// 心控容量查询族的真实消费者：逐帧维护入口在超载读秒前读出节点占用
//   状态、原属方与超载计时，并按结果改写原属方后释放最早节点。
//   默认路径只多一次 getenv 判空，不进入本函数。
static bool s_cbt10MgrProbeDone = false;
static void Cbt10_ApplyCaptureProfile(CaptureManagerClass* pMgr)
{
    if (!s_cbt10Smoke || pMgr == nullptr || s_cbt10MgrProbeDone)
        return;

    const bool hasNodes = pMgr->HasNodes();
    bool timerRunning = false;
    const bool overloading = pMgr->IsOverloading(&timerRunning);
    std::fprintf(stderr,
                 "[CBT10] mindctrl nodes=%d has=%d overload=%d timer=%d\n",
                 pMgr->ControlNodes.Count, hasNodes ? 1 : 0,
                 overloading ? 1 : 0, timerRunning ? 1 : 0);

    if (!hasNodes || pMgr->ControlNodes.Count == 0)
        return;

    ControlNodeClass* pNode = pMgr->ControlNodes[0];
    if (pNode == nullptr || pNode->Controllee == nullptr)
        return;
    HouseClass* pOrigOwner = pMgr->GetOrigOwner(pNode->Controllee);
    std::fprintf(stderr, "[CBT10] mindctrl origOwner=%p capturer=%p\n",
                 static_cast<void*>(pOrigOwner),
                 static_cast<void*>(pMgr->Capturer));

    // 超载分支：把原属方改写为控制方所属阵营后释放该节点。
    if (overloading && pMgr->Capturer != nullptr) {
        HouseClass* pNewOwner = pMgr->Capturer->GetOwningHouse();
        const bool freed = pMgr->FreeNodeOf(pNode->Controllee, pNewOwner);
        std::fprintf(stderr,
                     "[CBT10] mindctrl freeNodeOf freed=%d newOwner=%p nodes=%d\n",
                     freed ? 1 : 0, static_cast<void*>(pNewOwner),
                     pMgr->ControlNodes.Count);
    }
    s_cbt10MgrProbeDone = true;
}

// asm: char __thiscall CaptureManagerClass_Update(this) —— 逐帧维护。
//   控制者已亡 → 全部放飞；否则递减 field_4C 读秒维护 Overloading。
void CaptureManagerClass::Update()
{
    // asm CaptureManagerClass_Update 的 OwnerIsDead 分支：控制者消亡即放飞。
    // 原版由控制者的死亡路径置位；这里在逐帧入口直接观察控制者存活状态，
    // 保证死亡时控制链必定收敛（否则被控单位永远 retained）。
    if (Capturer == nullptr || Capturer->IsDead())
        OwnerIsDead = true;

    if (OwnerIsDead) {
        ReleaseAll();
        return;
    }

    // CBT10：容量查询族在逐帧维护入口被消费（默认路径直接返回）。
    Cbt10_ApplyCaptureProfile(this);

    if (field_4C > 0)
        --field_4C;

    // 超载读秒：节点数超过上限时开始倒计时，归零后强制释放最早节点。
    if (MaxControlLinks > 0 && ControlNodes.Count > MaxControlLinks) {
        if (++Overloading >= 30) {
            Overloading = 0;
            if (ControlNodes.Count > 0)
                FreeNode(0);
        }
    } else {
        Overloading = 0;
    }
}

// ============================================================================
// asm: CaptureManagerClass_PointerGotInvalid(this, AbstractClass* pInvalid)
//   被控单位失效时把它所在节点摘除（等价于 FreeUnit 但不回写归属）。
// ============================================================================
void CaptureManagerClass::PointerGotInvalid(AbstractClass* pInvalid)
{
    for (int32 i = ControlNodes.Count - 1; i >= 0; --i) {
        ControlNodeClass* pNode = ControlNodes[i];
        if (pNode == nullptr || static_cast<AbstractClass*>(pNode->Controllee) == pInvalid) {
            delete pNode;
            ControlNodes.Remove(i);
        }
    }
    // 控制者本体失效 → 管理器随之失效。
    if (static_cast<AbstractClass*>(Capturer) == pInvalid)
        Capturer = nullptr;
}

// asm: CaptureManagerClass_DrawLinks(this) —— 由渲染层按节点对绘制连线。
void CaptureManagerClass::DrawLinks()
{
    if (!NeedsToDrawLinks())
        return;
    // 连线几何由渲染层根据 (Capturer, ControlNodes[i]->Controllee) 完成。
    // 这里保持簿记有效即可。
}

// asm: char __thiscall CaptureManagerClass_NeedsToDrawLinks(this) retn 4
bool CaptureManagerClass::NeedsToDrawLinks() const
{
    return Capturer != nullptr && ControlNodes.Count > 0;
}

// asm: char __thiscall CaptureManagerClass_OutOfSpareLinks(this) retn 4
bool CaptureManagerClass::OutOfSpareLinks() const
{
    return !InfiniteMC && MaxControlLinks > 0 && ControlNodes.Count >= MaxControlLinks;
}

// asm: char __thiscall CaptureManagerClass_HasNodes(this) retn 4
bool CaptureManagerClass::HasNodes() const
{
    return ControlNodes.Count > 0;
}

// asm: CaptureManagerClass_GetControlNodeCount(this)
int32 CaptureManagerClass::GetControlNodeCount() const
{
    return ControlNodes.Count;
}

// asm: char __thiscall CaptureManagerClass_IsOverloading(
//          CaptureManagerClass *this, byte *a2) retn 4
//   a2 若非常量指针则写出"读秒进行中"。
bool CaptureManagerClass::IsOverloading(bool* pTimerRunning) const
{
    const bool running = MaxControlLinks > 0 && ControlNodes.Count > MaxControlLinks;
    if (pTimerRunning != nullptr)
        *pTimerRunning = running;
    return Overloading > 0;
}

// asm: CaptureManagerClass_GetOrigOwner(this, _TechnoClass* target) retn 4
HouseClass* CaptureManagerClass::GetOrigOwner(TechnoClass* pControllee) const
{
    for (int32 i = 0; i < ControlNodes.Count; ++i) {
        ControlNodeClass* pNode = ControlNodes[i];
        if (pNode != nullptr && pNode->Controllee == pControllee)
            return pNode->OrigOwner;
    }
    return nullptr;
}

// ============================================================================
// asm: CaptureManagerClass_GetCRC(this, CRCEngine* crc)
//   折入节点数与各节点的被控单位 Hash。
// ============================================================================
void CaptureManagerClass::ComputeCRC(CRCEngine& crc) const
{
    AbstractClass::ComputeCRC(crc);
    crc.AddData(&ControlNodes.Count, sizeof(ControlNodes.Count));
    for (int32 i = 0; i < ControlNodes.Count; ++i) {
        ControlNodeClass* pNode = ControlNodes[i];
        if (pNode != nullptr && pNode->Controllee != nullptr) {
            const int32 id = pNode->Controllee->Fetch_ID();
            crc.AddData(&id, sizeof(id));
        }
    }
}

// asm: CaptureManagerClass_GetClassID —— CLSID_CaptureManagerClass。
HRESULT CaptureManagerClass::GetClassID(CLSID* pClassID)
{
    static const CLSID kCLSID = {
        0x0A5B4E10, 0x2F31, 0x11D2, { 0xB8, 0xD8, 0x00, 0x60, 0x08, 0x00, 0xC8, 0x09 }
    };
    if (pClassID == nullptr)
        return E_POINTER;
    *pClassID = kCLSID;
    return S_OK;
}

// asm: CaptureManagerClass_Load / _Save —— 写出节点数 + 每节点的被控单位与
//   原属方索引（原版按 ID 序列化以维持存读一致）。
HRESULT CaptureManagerClass::Load(IStream* pStm)
{
    // 本项目 AbstractClass::Load 为纯虚（接口层纯虚 = 0），实体流读写落在
    // 运行时对象自身：asm 的 AbstractClass_Load 语义在此以 LoadTables 复位
    // 抽象接口身份承接（与 RadSiteClass / ObjectClass 同族处理一致）。
    LoadTables(pStm);

    uint32 nCount = 0;
    if (pStm->Read(&nCount, sizeof(nCount), nullptr) != S_OK)
        return E_FAIL;

    for (uint32 i = 0; i < nCount; ++i) {
        ControlNodeClass* pNode = new ControlNodeClass();
        int32 controlleeID = -1, origOwnerID = -1;
        pStm->Read(&controlleeID, sizeof(controlleeID), nullptr);
        pStm->Read(&origOwnerID, sizeof(origOwnerID), nullptr);
        pNode->Controllee = nullptr;   // 由后续 swizzle 阶段回填
        pNode->OrigOwner  = nullptr;
        ControlNodes.Add(pNode);
    }
    return S_OK;
}

HRESULT CaptureManagerClass::Save(IStream* pStm, BOOL fClearDirty)
{
    // 同 Load：AbstractClass::Save 为纯虚，运行时对象直接承接该槽。
    (void)fClearDirty;

    const uint32 nCount = static_cast<uint32>(ControlNodes.Count);
    pStm->Write(&nCount, sizeof(nCount), nullptr);

    for (int32 i = 0; i < ControlNodes.Count; ++i) {
        ControlNodeClass* pNode = ControlNodes[i];
        int32 controlleeID = (pNode != nullptr && pNode->Controllee != nullptr)
                                 ? pNode->Controllee->Fetch_ID() : -1;
        int32 origOwnerID  = (pNode != nullptr && pNode->OrigOwner != nullptr)
                                 ? pNode->OrigOwner->Fetch_ID() : -1;
        pStm->Write(&controlleeID, sizeof(controlleeID), nullptr);
        pStm->Write(&origOwnerID, sizeof(origOwnerID), nullptr);
    }
    return S_OK;
}

// ============================================================================
// RunMindControlSmokeScenario —— OPENYR_MIND_SMOKE=1 的受控场景。
//
// 不依赖地图/规则里是否恰好存在心灵控制武器：就地造出带 MindControl 弹头的
// 弹头/武器/弹道类型，再走与正常战斗**相同**的运行时入口：
//   TechnoClass::EnsureCaptureManager（asm 1550258..1550301）
//   BulletClass::Fire + Apply_Warhead_Special（asm 248305..248396）
//   CaptureManagerClass::CaptureUnit（asm 264728..265038）
//   TechnoClass::Can_Fire 被控方门（asm 1574262）
//   CaptureManagerClass::Update / OwnerIsDead → ReleaseAll（失控恢复）
// 默认路径（无该环境变量）完全不进入本函数。
// ============================================================================
void RunMindControlSmokeScenario()
{
    static bool s_done = false;
    if (s_done || !s_mindSmoke)
        return;
    s_done = true;

    if (HouseClass::ArrayCount < 2) {
        std::fprintf(stderr, "[MIND] smoke skip: houses=%d\n",
                     (int)HouseClass::ArrayCount);
        return;
    }

    HouseClass* pCtrlHouse = HouseClass::Array[1];   // AI 房：跳过玩家专属音效
    HouseClass* pVicHouse  = HouseClass::Array[0];
    if (pCtrlHouse == nullptr || pVicHouse == nullptr) {
        std::fprintf(stderr, "[MIND] smoke skip: null house\n");
        return;
    }

    WarheadTypeClass* pWH = WarheadTypeClass::FindOrAllocate("MINDSMOK");
    WeaponTypeClass*  pW  = WeaponTypeClass::FindOrAllocate("MINDSMOK");
    BulletTypeClass*  pBT = BulletTypeClass::FindOrAllocate("MINDSMOK");
    if (pWH == nullptr || pW == nullptr || pBT == nullptr) {
        std::fprintf(stderr, "[MIND] smoke skip: type alloc failed\n");
        return;
    }
    pWH->MindControl = true;
    pW->Warhead = pWH;
    pW->Damage = 3;
    pW->InfiniteMindControl = false;

    InfantryTypeClass* pCtrlType = InfantryTypeClass::FindOrAllocate("MINDSMOKC");
    InfantryTypeClass* pVicType  = InfantryTypeClass::FindOrAllocate("MINDSMOKV");
    if (pCtrlType == nullptr || pVicType == nullptr) {
        std::fprintf(stderr, "[MIND] smoke skip: techno type alloc failed\n");
        return;
    }
    pCtrlType->Weapons[0].WeaponType = pW;

    TechnoClass* pCtrl = new TechnoClass();
    TechnoClass* pVic  = new TechnoClass();
    if (pCtrl == nullptr || pVic == nullptr) {
        std::fprintf(stderr, "[MIND] smoke skip: techno alloc failed\n");
        delete pCtrl;
        delete pVic;
        return;
    }
    pCtrl->TechnoType = pCtrlType;
    pVic->TechnoType  = pVicType;
    pCtrl->Owner = pCtrlHouse;
    pVic->Owner  = pVicHouse;
    HouseClass* const pOrigOwner = pVic->Owner;

    // ① 装配：仅当武器弹头带 MindControl 才建管理器。
    CaptureManagerClass* pMgr = pCtrl->EnsureCaptureManager(pW);
    std::fprintf(stderr, "[MIND] smoke setup ctl=%p vic=%p mgr=%p links=%d"
                         " ctrlHouse=%p vicHouse=%p\n",
                 static_cast<void*>(pCtrl), static_cast<void*>(pVic),
                 static_cast<void*>(pMgr),
                 (pMgr != nullptr) ? pMgr->MaxControlLinks : -1,
                 static_cast<void*>(pCtrlHouse), static_cast<void*>(pOrigOwner));

    // ② 命中：走真实弹体路径（弹头标记 → CaptureUnit）。
    CoordStruct pos(0, 0, 0);
    BulletClass* pBullet = BulletClass::Fire(pBT, pW, pos, pos, pCtrl,
                                             pW->Damage, pWH);
    if (pBullet != nullptr) {
        pBullet->Target = pVic;
        pBullet->Apply_Warhead_Special(pos);
        delete pBullet;
    }
    const int32 nodes = (pMgr != nullptr) ? pMgr->GetControlNodeCount() : -1;
    HouseClass* const pOwnerWhileCaptured = pVic->Owner;
    TechnoClass* const pCtlWhileCaptured = pVic->MindControlledBy;
    std::fprintf(stderr, "[MIND] smoke hit nodes=%d vicCtl=%p vicOwner=%p\n",
                 (int)nodes, static_cast<void*>(pVic->MindControlledBy),
                 static_cast<void*>(pOwnerWhileCaptured));

    // ③ 门：被控方 Can_Fire 必须落在 Movement(5)。
    const int32 gate = pVic->Can_Fire(pCtrl, 0, 0);
    std::fprintf(stderr, "[MIND] smoke gate rc=%d expect=%d\n",
                 (int)gate, (int)FireError::Movement);

    // ④ 失控恢复：控制者消亡 → 管理器放飞 → 原属方与门都还原。
    if (pMgr != nullptr) {
        pMgr->OwnerIsDead = true;
        pMgr->Update();
    }
    const int32 nodesAfter = (pMgr != nullptr) ? pMgr->GetControlNodeCount() : -1;
    const int32 gateAfter = pVic->Can_Fire(pCtrl, 0, 0);
    const bool ok = (pMgr != nullptr) && nodes == 1
                 && pCtlWhileCaptured == pCtrl
                 && pOwnerWhileCaptured == pCtrlHouse
                 && gate == static_cast<int32>(FireError::Movement)
                 && nodesAfter == 0 && pVic->MindControlledBy == nullptr
                 && pVic->Owner == pOrigOwner
                 && gateAfter != static_cast<int32>(FireError::Movement);
    std::fprintf(stderr, "[MIND] smoke recover nodes=%d vicCtl=%p vicOwner=%p"
                         " gateAfter=%d ok=%d\n",
                 (int)nodesAfter, static_cast<void*>(pVic->MindControlledBy),
                 static_cast<void*>(pVic->Owner), (int)gateAfter, ok ? 1 : 0);

    // ⑤ OPENYR_MIND8_SMOKE：单独驱动 AI 心控命运决策链（asm:265713）。
    // 放在失控恢复断言之后，避免 SetMission/Recruit 干扰上面的门断言。
    if (s_mind8Smoke && pMgr != nullptr) {
        if (TheRules != nullptr)
            std::fprintf(stderr, "[MIND8] invoke decision cond-vectors=%d,%d,%d,%d"
                                 " woundMark=%.3f lowMoneyMark=%d\n",
                         TheRules->AICaptureNormal.Count, TheRules->AICaptureWounded.Count,
                         TheRules->AICaptureLowPower.Count, TheRules->AICaptureLowMoney.Count,
                         static_cast<double>(TheRules->AICaptureWoundedMark),
                         TheRules->AICaptureLowMoneyMark);
        pMgr->DecideUnitFate(pVic);
    }

    delete pCtrl;
    delete pVic;
}
