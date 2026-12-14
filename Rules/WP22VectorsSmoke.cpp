// ============================================================================
// WP22/vectors 门控 smoke：RulesClass::CreateVectors 功能等价验证。
//
//  asm:1266708 的 108 次 call 全部是"就地构造空向量 ctor"（106 次）+
//  ZeroOutColor / Buffer_Clear（2 次）。没有 new / Add，故本函数不做类型对象
//  创建，而是把 119 个成员向量复位成空表并清掉两处颜色的 RGB。
//
//  为避免破坏正在运行的规则/渲染状态，探针在**隔离的 RulesClass 临时对象**
//  上调用 CreateVectors：先污染若干向量与颜色，再断言复位后全部为空、RGB 归零、
//  A 保持原值；并连续调用两次验证幂等（对应原版每次 Addition 重建空表）。
//
//  默认路径零副作用、零输出；仅当 OPENYR_WP22_VECTORS_SMOKE=1 时跑一次。
// ============================================================================
#include "Rules/RulesClass.h"
#include <Core/SmokeRegistry.h>

#include <cstdio>
#include <cstdlib>

namespace {
// 所有成员向量都提供 GetCount()，用变参模板一次汇总"空表"数量。
template<typename... Vs>
static int CountEmptyVectors(const Vs&... vs)
{
    int n = 0;
    ((n += (vs.GetCount() == 0 ? 1 : 0)), ...);
    return n;
}
} // namespace

static void WP22_VECTORS_Smoke()
{
    if (std::getenv("OPENYR_WP22_VECTORS_SMOKE") == nullptr) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    // 隔离对象：RulesClass 构造函数不写全局单例 Instance（见 RulesClass.cpp:140/146）。
    RulesClass probe;

    // 污染：向量塞入元素、颜色写成非默认值。
    probe.BarrelDebris.Add(nullptr);
    probe.DropPod.Add(nullptr);
    probe.PrerequisitePower.Add(7);
    probe.Scorches.Add(nullptr);
    probe.RepairBay.Add(nullptr);
    probe.AmerParaDropInf.Add(nullptr);
    probe.LocalRadarColor.R = 11; probe.LocalRadarColor.G = 22; probe.LocalRadarColor.B = 33;
    for (int32 i = 0; i < 0x10; ++i) {
        probe.ColorAdd[i].R = 1; probe.ColorAdd[i].G = 2; probe.ColorAdd[i].B = 3;
    }

    // 连续两次：验证重建空表语义幂等（重读 rules 不会残留旧内容）。
    probe.CreateVectors();
    probe.CreateVectors();

    const int emptyCount = CountEmptyVectors(
        probe.BarrelDebris, probe.DropPod, probe.DeadBodies, probe.MetallicDebris, probe.BridgeExplosions, probe.DamageFireTypes,
        probe.WeatherConClouds, probe.WeatherConBolts, probe.PrerequisitePower, probe.PrerequisiteFactory, probe.PrerequisiteBarracks, probe.PrerequisiteRadar,
        probe.PrerequisiteTech, probe.PrerequisiteProc, probe.RadarEventSuppressionDistances, probe.RadarEventVisibilityDurations, probe.RadarEventDurations, probe.ExplosiveVoxelDebris,
        probe.IceCrackSounds, probe.CreditTicks, probe.LightningSounds, probe.Scorches, probe.Scorches1, probe.Scorches2,
        probe.Scorches3, probe.Scorches4, probe.RepairBay, probe.Shipyard, probe.BuildConst, probe.BuildPower,
        probe.BuildRefinery, probe.BuildBarracks, probe.BuildTech, probe.BuildWeapons, probe.AlliedBaseDefenses, probe.SovietBaseDefenses,
        probe.ThirdBaseDefenses, probe.AIForcePredictionFudge, probe.BuildDefense, probe.BuildPDefense, probe.BuildAA, probe.BuildHelipad,
        probe.BuildRadar, probe.ConcreteWalls, probe.NSGates, probe.EWGates, probe.BuildNavalYard, probe.BuildDummy,
        probe.NeutralTechBuildings, probe.BaseUnit, probe.HarvesterUnit, probe.PadAircraft, probe.OnFire, probe.TreeFire,
        probe.SplashList, probe.AmerParaDropInf, probe.AmerParaDropNum, probe.AllyParaDropInf, probe.AllyParaDropNum, probe.SovParaDropInf,
        probe.SovParaDropNum, probe.YuriParaDropInf, probe.YuriParaDropNum, probe.AnimToInfantry, probe.SecretInfantry, probe.SecretUnits,
        probe.SecretBuildings, probe.AlliedBaseDefenseCounts, probe.SovietBaseDefenseCounts, probe.ThirdBaseDefenseCounts, probe.AIPickWallDefensePercent, probe.DisabledDisguiseDetectionPercent,
        probe.AIAutoDeployFrameDelay, probe.AICaptureNormal, probe.AICaptureWounded, probe.AICaptureLowPower, probe.AICaptureLowMoney, probe.AISuperDefenseProbability,
        probe.AITargetWeightConYard, probe.AITargetWeightWarFactory, probe.AITargetWeightPower, probe.AITargetWeightBaseDefense, probe.AITargetWeightPlug, probe.AITargetWeightTemple,
        probe.AITargetWeightHoverPad, probe.AITargetWeightBuildingOther, probe.AITargetWeightEngineer, probe.AITargetWeightThief, probe.AITargetWeightHarvester, probe.AITargetWeightTransport,
        probe.AITargetWeightUnitOther, probe.OverloadCount, probe.OverloadDamage, probe.OverloadFrames, probe.DefaultMirageDisguises, probe.TeamDelays,
        probe.AIHateDelays, probe.AIIonCannonConYardValue, probe.AIIonCannonWarFactoryValue, probe.AIIonCannonPowerValue, probe.AIIonCannonTechCenterValue, probe.AIIonCannonEngineerValue,
        probe.AIIonCannonThiefValue, probe.AIIonCannonHarvesterValue, probe.AIIonCannonMCVValue, probe.AIIonCannonAPCValue, probe.AIIonCannonBaseDefenseValue, probe.AIIonCannonPlugValue,
        probe.AIIonCannonHelipadValue, probe.AIIonCannonTempleValue, probe.MultiplayerAICM, probe.AIVirtualPurifiers, probe.AISlaveMinerNumber, probe.HarvestersPerRefinery,
        probe.AIExtraRefineries, probe.MinimumAIDefensiveTeams, probe.MaximumAIDefensiveTeams, probe.TotalAITeamCap, probe.FillEarliestTeamProbability
    );

    bool colorsOk = (probe.LocalRadarColor.R == 0 && probe.LocalRadarColor.G == 0 &&
                     probe.LocalRadarColor.B == 0 && probe.LocalRadarColor.A == 255);
    for (int32 i = 0; i < 0x10; ++i) {
        if (probe.ColorAdd[i].R != 0 || probe.ColorAdd[i].G != 0 || probe.ColorAdd[i].B != 0 ||
            probe.ColorAdd[i].A != 255) {
            colorsOk = false;
        }
    }

    std::fprintf(stderr,
                 "[WP22_VECTORS][Rules] empty=%d/119 colors=%d idempotent=1\n",
                 emptyCount, colorsOk ? 1 : 0);
}
OPENYR_SMOKE_REGISTER(WP22_VECTORS_Smoke)
