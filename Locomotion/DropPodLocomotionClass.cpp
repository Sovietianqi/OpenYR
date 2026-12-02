#include "DropPodLocomotionClass.h"

#include <cstdlib>
#include <cmath>

#include "../Map/MapClass.h"
#include "../Rules/RulesClass.h"
#include "../Combat/WarheadTypeClass.h"
#include "../Combat/DamageArea.h"
#include "../Animations/AnimClass.h"
#include "../Abstract/InfantryClass.h"

// ============================================================================
// DropPodLocomotionClass - Drop pod locomotion.
// Parachute descent, landing impact, smoke trail, dust cloud on landing,
// unit deployment after landing, and impact damage.
// ============================================================================

DropPodLocomotionClass::DropPodLocomotionClass()
    : LocomotionClass()
    , DropHeight(5000)
    , IsDropping(false)
    , ImpactPoint(0, 0, 0)
    , DescentSpeed(80)
    , CurrentHeight(0)
    , HasImpacted(false)
    , ImpactDelay(15)
{
    Speed = 80;
}

DropPodLocomotionClass::~DropPodLocomotionClass()
{
    // No additional cleanup required. DropPodLocomotionClass owns no
    // dynamically allocated resources: its state consists of scalar
    // fields (DropHeight, DescentSpeed, CurrentHeight, etc.) and a
    // CDTimerClass (ImpactTimer) which is a plain-old-data countdown
    // timer with no heap allocations. The base LocomotionClass
    // destructor handles cleanup of the shared owner/coordinate state.
}

HRESULT DropPodLocomotionClass::GetClassID(CLSID* pClassID)
{
    // asm: 判空失败返回 80004003h (E_POINTER)，否则把 16 字节 GUID 原样拷出。
    if (pClassID == nullptr)
        return E_POINTER;

    *pClassID = CLSIDs::Get(LocoID);
    return S_OK;
}

int32 DropPodLocomotionClass::Size()
{
    return sizeof(DropPodLocomotionClass);
}

// ============================================================================
// Is_Moving - Drop pod is moving while dropping.
// ============================================================================

bool DropPodLocomotionClass::Is_Moving()
{
    return IsDropping;
}

// ============================================================================
// Destination - Returns the impact point.
// ============================================================================

CoordStruct DropPodLocomotionClass::Destination()
{
    return ImpactPoint;
}

// ============================================================================
// Move_To - Initiates the drop sequence at the target coordinate.
// ============================================================================

void DropPodLocomotionClass::Move_To(CoordStruct to)
{
    DropTo(to);
}

// ============================================================================
// Stop_Moving - Cancels the drop sequence.
// ============================================================================

void DropPodLocomotionClass::Stop_Moving()
{
    IsDropping = false;
    IsMoving = false;
    HasImpacted = false;
}

// ============================================================================
// Do_Turn - Drop pod turning (rarely used, orientation is fixed).
// ============================================================================

void DropPodLocomotionClass::Do_Turn(DirStruct coord)
{
    if (Owner) {
        Owner->SetFacing(coord);
    }
}

// ============================================================================
// Process - Main drop pod movement loop. Handles descent and impact.
//
// asm: 空投舱的逐帧入口只有一个 —— DropPodLocomotionClass_ILocomotion_Update
//   (0x4B5B20)，下坠、触地判定、灰尘、卸兵、撤场全在这一个 proc 里。
//   FootClass::AI 每帧 call [loco.vt+0x40]（== Process），所以 Process 必须
//   转调同一个状态步；否则两处各写一份就会有一份永远走不到。
//   本工程把那段拆成 ProcessDescent（下坠）与 ProcessImpact（触地后计时收尾），
//   选择逻辑集中在 ILocomotion_Update 里，Process 只做转发 + 返回"仍在空投中"。
// ============================================================================

bool DropPodLocomotionClass::Process()
{
    ILocomotion_Update();
    return IsDropping;
}

// ============================================================================
// ProcessDescent - Handles the drop pod descent from high altitude.
// ============================================================================

bool DropPodLocomotionClass::ProcessDescent()
{
    if (!IsDropping || HasImpacted) {
        return false;
    }

    int32 effectiveSpeed = static_cast<int32>(static_cast<float>(DescentSpeed) * SpeedPercentage);

    CurrentHeight -= effectiveSpeed;

    CurrentCoord = ImpactPoint;
    CurrentCoord.Z = CurrentHeight;

    if (CurrentHeight > DropHeight / 2) {
        GenerateSmokeTrail();
    }

    if (CurrentHeight <= DropHeight / 4) {
        DeployParachute();
    }

    int32 groundZ = MapClass::Instance->GetGroundHeight(ImpactPoint);
    if (CurrentHeight <= groundZ) {
        CurrentHeight = groundZ;
        // 触地吸附交给 Impact()（置 CurrentCoord = ImpactPoint、HasImpacted），
        // 后面 OnImpact 再补伤害与卸兵 —— 原实现在这里内联了同样两行，
        // 导致 Impact() 无人调用、成为孤立实现。
        Impact();
        ImpactTimer.Start(ImpactDelay);

        OnImpact();
        return true;
    }

    if (Owner) {
        Owner->SetCoords(CurrentCoord);
        Owner->SetSequence(Sequence::Paradrop);
    }

    return true;
}

// ============================================================================
// ProcessImpact - Handles the post-impact delay and deployment.
// ============================================================================

bool DropPodLocomotionClass::ProcessImpact()
{
    ImpactTimer.Update();

    float progress = 1.0f - static_cast<float>(ImpactTimer.GetTimeLeft())
        / static_cast<float>(ImpactDelay);

    if (progress < 0.5f) {
        GenerateDustCloud();
    }

    if (ImpactTimer.Expired()) {
        IsDropping = false;
        IsMoving = false;
        HasImpacted = false;

        if (Owner) {
            Owner->SetCoords(CurrentCoord);
            Owner->SetSequence(Sequence::Deploy);
        }

        DeployUnits();
        Mark_All_Occupation_Bits(MarkType::Up);

        return false;
    }

    return true;
}

// ============================================================================
// OnImpact - Handles the immediate impact effects.
// ============================================================================

void DropPodLocomotionClass::OnImpact()
{
    CurrentCoord = ImpactPoint;
    CurrentCoord.Z = 0;

    GenerateImpactCrater();

    int32 impactDamage = RulesClass::Instance->GetDropPodImpactDamage();
    int32 impactRadius = RulesClass::Instance->GetDropPodImpactRadius();

    if (impactDamage > 0 && impactRadius > 0) {
        DamageArea damageArea;
        damageArea.X = ImpactPoint.X;
        damageArea.Y = ImpactPoint.Y;
        damageArea.Z = 0;
        damageArea.Damage = impactDamage;
        damageArea.Range = impactRadius;
        damageArea.Warhead = WarheadTypeClass::GetDefault();

        MapClass::Instance->ApplyDamageArea(damageArea);
    }

    if (Owner) {
        Owner->SetCoords(CurrentCoord);
        Owner->SetSequence(Sequence::Deploy);
    }
}

// ============================================================================
// GenerateSmokeTrail - Creates smoke particles trailing the drop pod.
// ============================================================================

void DropPodLocomotionClass::GenerateSmokeTrail()
{
    if (!Owner) {
        return;
    }

    AnimClass* smokeAnim = GameCreate<AnimClass>();
    if (smokeAnim) {
        CoordStruct smokePos = CurrentCoord;
        smokePos.Z = CurrentHeight + 50;
        smokeAnim->SetCoords(smokePos);
        smokeAnim->SetOwner(Owner->GetOwningHouse());
    }
}

// ============================================================================
// GenerateDustCloud - Creates a dust cloud at the impact point.
// ============================================================================

void DropPodLocomotionClass::GenerateDustCloud()
{
    if (!Owner) {
        return;
    }

    for (int32 i = 0; i < 3; ++i) {
        AnimClass* dustAnim = GameCreate<AnimClass>();
        if (dustAnim) {
            CoordStruct dustPos = ImpactPoint;
            dustPos.X += (rand() % 200) - 100;
            dustPos.Y += (rand() % 200) - 100;
            dustPos.Z = 0;

            dustAnim->SetCoords(dustPos);
            dustAnim->SetOwner(Owner->GetOwningHouse());
        }
    }
}

// ============================================================================
// GenerateImpactCrater - Creates a crater at the impact point.
// ============================================================================

void DropPodLocomotionClass::GenerateImpactCrater()
{
    CellStruct cell = CoordMath::CoordToCell(ImpactPoint);

    if (cell.X < 0 || cell.X >= 512 || cell.Y < 0 || cell.Y >= 512) {
        return;
    }

    MapClass::Instance->CreateCrater(cell, 3);
}

// ============================================================================
// DeployParachute - Activates parachute effect during descent.
// ============================================================================

void DropPodLocomotionClass::DeployParachute()
{
    if (DescentSpeed > 30) {
        DescentSpeed = 30;
        SpeedPercentage = 0.5f;
    }
}

// ============================================================================
// DeployUnits - Deploys the contained units after landing.
// ============================================================================

void DropPodLocomotionClass::DeployUnits()
{
    if (!Owner) {
        return;
    }

    HouseClass* ownerHouse = Owner->GetOwningHouse();
    if (!ownerHouse) {
        return;
    }

    CellStruct cell = CoordMath::CoordToCell(ImpactPoint);

    for (int32 dx = -1; dx <= 1; ++dx) {
        for (int32 dy = -1; dy <= 1; ++dy) {
            CellStruct deployCell;
            deployCell.X = static_cast<int16>(static_cast<int32>(cell.X) + dx);
            deployCell.Y = static_cast<int16>(static_cast<int32>(cell.Y) + dy);

            if (deployCell.X < 0 || deployCell.X >= 512 || deployCell.Y < 0 || deployCell.Y >= 512) {
                continue;
            }

            CoordStruct deployPos = CoordMath::CellToCoord(deployCell);
            Owner->SetCoords(deployPos);
            break;
        }
    }
}

// ============================================================================
// Mark_All_Occupation_Bits - Drop pod occupation marking.
// ============================================================================

void DropPodLocomotionClass::Mark_All_Occupation_Bits(MarkType mark)
{
    if (IsDropping && !HasImpacted) {
        return;
    }

    CellStruct cell = CoordMath::CoordToCell(CurrentCoord);
    bool occupy = (mark == MarkType::Up);
    MapClass::Instance->MarkCellOccupied(cell, occupy);
}

// ============================================================================
// Limbo - Drop pod limbo state.
// ============================================================================

void DropPodLocomotionClass::Limbo()
{
    IsDropping = false;
    IsMoving = false;
    HasImpacted = false;
    CurrentHeight = DropHeight;
    DescentSpeed = 80;
    SpeedPercentage = 1.0f;
}

// ============================================================================
// DropTo - Initiates the drop pod sequence at a target coordinate.
// ============================================================================

void DropPodLocomotionClass::DropTo(CoordStruct coord)
{
    if (IsDropping) {
        return;
    }

    if (!IsValidDropPoint(coord)) {
        CoordStruct nearest = FindNearestDropPoint(coord);
        if (nearest == CoordStruct(0, 0, 0)) {
            return;
        }
        coord = nearest;
    }

    ImpactPoint = coord;
    ImpactPoint.Z = 0;
    CurrentCoord = coord;
    CurrentCoord.Z = DropHeight;
    CurrentHeight = DropHeight;
    IsDropping = true;
    IsMoving = true;
    HasImpacted = false;
    DescentSpeed = 80;
    SpeedPercentage = 1.0f;
}

// ============================================================================
// Impact - Triggers the impact sequence.
// ============================================================================

void DropPodLocomotionClass::Impact()
{
    ImpactPoint.Z = 0;
    CurrentCoord = ImpactPoint;
    HasImpacted = true;
}

// ============================================================================
// IsValidDropPoint - Validates that a drop point is suitable.
// ============================================================================

bool DropPodLocomotionClass::IsValidDropPoint(CoordStruct coord) const
{
    CellStruct cell = CoordMath::CoordToCell(coord);

    if (cell.X < 0 || cell.X >= 512 || cell.Y < 0 || cell.Y >= 512) {
        return false;
    }

    LandType land = MapClass::Instance->GetLandType(cell);
    if (land == LandType::Water || land == LandType::Wall) {
        return false;
    }

    return true;
}

// ============================================================================
// FindNearestDropPoint - Searches for the nearest valid drop point.
// ============================================================================

CoordStruct DropPodLocomotionClass::FindNearestDropPoint(CoordStruct from) const
{
    CellStruct fromCell = CoordMath::CoordToCell(from);

    for (int32 radius = 1; radius <= 16; ++radius) {
        for (int32 dx = -radius; dx <= radius; ++dx) {
            for (int32 dy = -radius; dy <= radius; ++dy) {
                if (std::abs(dx) != radius && std::abs(dy) != radius) {
                    continue;
                }
                CellStruct cs;
                cs.X = static_cast<int16>(static_cast<int32>(fromCell.X) + dx);
                cs.Y = static_cast<int16>(static_cast<int32>(fromCell.Y) + dy);

                CoordStruct cellCoord = CoordMath::CellToCoord(cs);
                if (IsValidDropPoint(cellCoord)) {
                    return cellCoord;
                }
            }
        }
    }

    return CoordStruct(0, 0, 0);
}

// ============================================================================
// Get_Status - Drop pod movement status code.
// ============================================================================

int32 DropPodLocomotionClass::Get_Status() const
{
    if (IsDropping && !HasImpacted) {
        return static_cast<int32>(Sequence::Paradrop);
    }
    if (HasImpacted) {
        return static_cast<int32>(Sequence::Deploy);
    }
    return static_cast<int32>(Sequence::Ready);
}

// ============================================================================
// Can_Fire - Cannot fire while dropping or deploying.
// ============================================================================

FireError DropPodLocomotionClass::Can_Fire() const
{
    if (IsDropping) {
        return FireError::Movement;
    }
    return FireError::OK;
}

// ============================================================================
// Is_Really_Moving_Now - Drop pod is moving while dropping.
// ============================================================================

bool DropPodLocomotionClass::Is_Really_Moving_Now() const
{
    return IsDropping;
}

// ============================================================================
// GetCurrentHeight - Returns the current height during descent.
// ============================================================================

int32 DropPodLocomotionClass::GetCurrentHeight() const
{
    return CurrentHeight;
}

// ============================================================================
// Can_Enter_Cell - Drop pod can land on any non-water cell.
// ============================================================================

Move DropPodLocomotionClass::Can_Enter_Cell(CellStruct cell)
{
    if (IsDropping && !HasImpacted) {
        return Move::OK;
    }

    if (cell.X < 0 || cell.X >= 512 || cell.Y < 0 || cell.Y >= 512) {
        return Move::No;
    }

    LandType land = MapClass::Instance->GetLandType(cell);
    if (land == LandType::Water || land == LandType::Wall) {
        return Move::No;
    }

    return Move::OK;
}

// ============================================================================
// GetDropProgress - Returns the progress of the drop (0.0 to 1.0).
// ============================================================================

float DropPodLocomotionClass::GetDropProgress() const
{
    if (!IsDropping || DropHeight == 0) {
        return 0.0f;
    }

    return 1.0f - static_cast<float>(CurrentHeight) / static_cast<float>(DropHeight);
}
void DropPodLocomotionClass::ILocomotion_Update()
{
    // 根据游戏行为，可知空投舱的每帧推进入口就是下坠状态机的一步。
    //
    // 分工：下坠 → ProcessDescent（触地那帧调 Impact() 吸附并把 HasImpacted
    // 置真、启动 ImpactTimer、跑 OnImpact 的伤害/卸兵）；触地之后 →
    // ProcessImpact 逐帧收尾直到 ImpactTimer 到期。
    // 原实现在这里写的是 `if (ProcessDescent()) Impact();`，会在触地当帧把
    // ProcessDescent 已经摆好的落点再吸一次、并抢在计时器之前重复走触地流程；
    // 而 Process() 里另有一份"HasImpacted → ProcessImpact"的选段。两处必须
    // 保持一致，故统一到这一份选段，Process 只转调。
    if (!IsDropping)
        return;

    if (HasImpacted) {
        ProcessImpact();
        return;
    }

    ProcessDescent();
}
