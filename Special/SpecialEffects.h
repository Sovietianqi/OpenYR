#pragma once

// ============================================================================
// Special/SpecialEffects.h
//
// 铁幕 / 力场 / EMP 三种"打在单位身上的临时状态"的统一写入与查询。
//
// 为什么需要这一层
// ----------------
// 这三套状态在二进制里都是 TechnoClass 自己的字段：
//   * IronCurtainTimer / ForceShieldTimer   (Abstract/TechnoClass.h:1260-1261)
//   * EMPDurationRemaining                  (Abstract/TechnoClass.h:1486)
// 伤害判定（TechnoClass::TakeDamage_Impl:855）和逐帧递减
// （TechnoClass::Update_AI:269 / TechnoClass::Update:6590 / :6603）
// **都已经建立在字段上**。所以本层只做封装，不另建旁路表 ——
// 旁路表会和既有字段双份状态，一旦不同步就出现"看着罩住了却照样掉血"。
// 这里的函数只改字段值，不动任何类的成员布局。
// ============================================================================

#include "../Core/Definitions.h"
#include "../Math/CoordStruct.h"

class TechnoClass;
class ObjectClass;

// Unit / Aircraft / Building / Infantry 四种才是 TechnoClass。
// （AbstractType 的枚举顺序里 Infantry=15 排在 Building=6 之后，
//   所以不能只写 `>= Unit && <= Building`，那会漏掉步兵 —— 见
//   audits/01_战斗与伤害.md 记录的同类错误。）
bool Is_Techno_Object(ObjectClass* pObject);

// ── 铁幕 ───────────────────────────────────────────────────────────────────
// 是否处于铁幕无敌期。空指针返回 false。
bool Is_Iron_Curtained(TechnoClass* pTechno);

// 给单个对象打铁幕计时（取大，不缩短已有的更长计时）。
// 返回写入后该对象的剩余帧数。
int32 Apply_Iron_Curtain(TechnoClass* pTechno, int32 frames);

// 以 centerCoord 为中心、cellRadius 格为半径，给范围内所有 TechnoClass 打铁幕。
// 原版铁幕对范围内的敌我单位一律生效（不是只对自己人），所以这里不筛归属。
// 返回受影响的对象数。
int32 Apply_Iron_Curtain_At(const CoordStruct& centerCoord, int32 cellRadius,
                            int32 frames);

// ── EMP ────────────────────────────────────────────────────────────────────
// 是否处于 EMP 瘫痪期（等价于 TechnoClass::IsUnderEMP）。
bool Is_Under_EMP(TechnoClass* pTechno);

// 给单个对象写 EMP 瘫痪帧数（取大）。递减与到期恢复由
// TechnoClass::Update() 里既有的 EMP 段负责（Abstract/TechnoClass.cpp:6603），
// 本函数不重复递减。
void Apply_EMP(TechnoClass* pTechno, int32 frames);

// ── 逐帧泵 ─────────────────────────────────────────────────────────────────
// 目前只做一件事：让每个阵营的超武实例与其"建成在线的超武建筑"对齐
// （SuperClass::Sync_House_SuperWeapons）。充能本身走既有链
// HouseClass::Update → UpdateSWs → SuperClass::Update → AI，不在这里重复推进。
//
// 调用点：Special/DiskLaserClass.cpp 的 DiskLaserManagerClass::UpdateAllLasers()
// 末尾（见该处注释：它是 LogicClass_Update 里唯一无条件可达的 Special/ 帧入口）。
void SpecialEffects_PerFrameTick();
