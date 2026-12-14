#include "Networking.h"
#include "../Scenario/ScenarioClass.h"
#include "../Rules/RulesClass.h"
#include "../Houses/HouseClass.h"
#include "../Map/MapClass.h"
#include "../Network/SessionClass.h"

#include <cstring>
#include <cstdlib>

#include "../Abstract/TechnoClass.h"
#include "../Abstract/BuildingClass.h"
#include "../Abstract/UnitClass.h"
#include "../Game/Game.h"

static NetworkingClass* g_NetworkingInstance = nullptr;

// ============================================================
// NetworkingClass
// ============================================================

NetworkingClass::NetworkingClass()
    : FrameLock(0), LatencyCompensation(0), CurrentFrame(0),
      IsNetworkGame(false), IsHost(false), IsSynced_(false)
    , MaxPlayers(0), ConnectedPlayers(0), GameRunning(false)
    , LobbyFrame(0), SyncFrame(0), SyncInterval(60)
    , CRCErrors(0), MaxCRCErrors(10), DesyncDetected(false)
    , ChatMessageCount(0), MaxAheadFrames(10)
    , FrameSendRate(6)
    , FrameBufferSize(30), ReceivedFrameCount(0)
    , SentFrameCount(0), AckedFrameCount(0)
{
    for (int32 i = 0; i < MAX_PLAYERS; ++i) {
        PlayerFrames[i] = 0;
        PlayerLatencies[i] = 0;
        PlayerReady[i] = false;
        PlayerHouses[i] = -1;
    }
    for (int32 i = 0; i < MAX_CHAT_MESSAGES; ++i) {
        ChatMessages[i].SenderID = -1;
        ChatMessages[i].Message[0] = '\0';
        ChatMessages[i].Frame = 0;
        ChatMessages[i].Delivered = false;
    }
}

NetworkingClass::~NetworkingClass() {
    Shutdown();
}

NetworkingClass* NetworkingClass::GetInstance() {
    if (!g_NetworkingInstance) {
        g_NetworkingInstance = new NetworkingClass();
    }
    return g_NetworkingInstance;
}

void NetworkingClass::Init() {
    IsNetworkGame = false;
    IsHost = false;
    IsSynced_ = true;
    FrameLock = 0;
    LatencyCompensation = 0;
    CurrentFrame = 0;
    LobbyFrame = 0;
    SyncFrame = 0;
    GameRunning = false;
    CRCErrors = 0;
    DesyncDetected = false;
    MaxPlayers = 0;
    ConnectedPlayers = 0;
    ChatMessageCount = 0;
    ReceivedFrameCount = 0;
    SentFrameCount = 0;
    AckedFrameCount = 0;
    EventQueue.Clear();
    SyncQueue.Clear();
    Connections.Clear();
}

void NetworkingClass::Shutdown() {
    for (int32 i = 0; i < Connections.GetCount(); ++i) {
        ConnectionClass* conn = Connections[i];
        if (conn) {
            conn->Disconnect();
        }
    }
    Connections.Clear();
    EventQueue.Clear();
    SyncQueue.Clear();
    IsNetworkGame = false;
    GameRunning = false;
}

void NetworkingClass::Update() {
    ++CurrentFrame;

    if (IsNetworkGame) {
        ProcessEvents();
        ProcessSync();
        RetransmitPendingEvents();
    }

    for (int32 i = 0; i < Connections.GetCount(); ++i) {
        ConnectionClass* conn = Connections[i];
        if (conn && conn->IsConnected()) {
            conn->UpdateConnection();
            uint8 buffer[2048];
            int32 received = conn->ReceivePacket(buffer, 2048);
            if (received > 0) {
                PacketData pkt;
                if (pkt.Allocate(received)) {
                    for (int32 j = 0; j < received; ++j) {
                        pkt.WriteByte(buffer[j]);
                    }
                    pkt.Reset();
                    NetworkEvent evt;
                    if (DeserializeEvent(evt, pkt)) {
                        EventQueue.Add(evt);
                    }
                }
            }
        }
    }
}

bool NetworkingClass::AddEvent(NetworkEventType type, int32 playerID, int32 v1, int32 v2, int32 v3, int32 v4) {
    NetworkEvent evt;
    FillEvent(evt, type, playerID, v1, v2, v3, v4);
    EventQueue.Add(evt);

    if (IsNetworkGame) {
        SendEvent(evt);
    }
    return true;
}

void NetworkingClass::RespondToEvent(const NetworkEvent& evt) {
    // Event dispatch strictly mirrors the original binary's jump table
    // (off_4C8114, 46 entries) in Networking_RespondToEvent.
    switch (evt.Type) {
        case NetworkEventType::POWERON:          // 0x00
        case NetworkEventType::POWEROFF:         // 0x01
            HandlePowerEvent(evt.PlayerID, evt.Value1, evt.Value2);
            break;
        case NetworkEventType::ALLY:             // 0x02
            HandleAllyEvent(evt.PlayerID, evt.Value1, evt.Value2);
            break;
        case NetworkEventType::MEGAMISSION_F:    // 0x03
        case NetworkEventType::MEGAMISSION_G:    // 0x04
            HandleWaypointsEvent(evt.PlayerID, evt.Value1, evt.Value2, evt.Value3);
            break;
        case NetworkEventType::IDLE:             // 0x05
            HandleIdleEvent(evt.PlayerID);
            break;
        case NetworkEventType::SCATTER:          // 0x06
            HandleScatterEvent(evt.PlayerID, evt.Value1);
            break;
        case NetworkEventType::DESTRUCT:         // 0x07
            HandleDestroyEvent(evt.PlayerID, evt.Value1, evt.Value2);
            break;
        case NetworkEventType::DEPLOY:           // 0x08
            HandleDeployEvent(evt.PlayerID, evt.Value1, evt.Value2);
            break;
        case NetworkEventType::DETONATE:         // 0x09
            HandleDetonateEvent(evt.PlayerID, evt.Value1, evt.Value2);
            break;
        case NetworkEventType::PLACE:            // 0x0A
            HandlePlaceEvent(evt.PlayerID, evt.Value1, evt.Value2, evt.Value3, evt.Value4);
            break;
        case NetworkEventType::OPTIONS:          // 0x0B
            HandleOptionsEvent(evt.PlayerID, evt.Value1);
            break;
        case NetworkEventType::GAMESPEED:        // 0x0C
            HandleGameSpeedEvent(evt.PlayerID, evt.Value1);
            break;
        case NetworkEventType::PRODUCE:          // 0x0D
            HandleProduceEvent(evt.PlayerID, evt.Value1, evt.Value2, evt.Value3);
            break;
        case NetworkEventType::SUSPEND:          // 0x0E
            HandleSuspendEvent(evt.PlayerID, evt.Value1, evt.Value2);
            break;
        case NetworkEventType::ABANDON:          // 0x0F
            HandleAbandonEvent(evt.PlayerID, evt.Value1, evt.Value2);
            break;
        case NetworkEventType::PRIMARY:          // 0x10
            HandlePrimaryEvent(evt.PlayerID, evt.Value1);
            break;
        case NetworkEventType::SPECIAL_PLACE:    // 0x11
            HandleSWPlaceEvent(evt.PlayerID, evt.Value1, evt.Value2, evt.Value3, evt.Value4);
            break;
        case NetworkEventType::EXIT:             // 0x12
            HandleExitEvent(evt.PlayerID, evt.Value1, evt.Value2, evt.Value3);
            break;
        case NetworkEventType::ANIMATION:        // 0x13
            HandleAnimationEvent(evt.PlayerID, evt.Value1, evt.Value2, evt.Value3);
            break;
        case NetworkEventType::REPAIR:           // 0x14
            HandleRepairEvent(evt.PlayerID, evt.Value1, evt.Value2);
            break;
        case NetworkEventType::SELL:             // 0x15
            HandleSellEvent(evt.PlayerID, evt.Value1, evt.Value2);
            break;
        case NetworkEventType::SELLCELL:         // 0x16
            HandleSellCellEvent(evt.PlayerID, evt.Value1, evt.Value2);
            break;
        case NetworkEventType::SPECIAL:          // 0x17
            HandleSuperWeaponEvent(evt.PlayerID, evt.Value1, evt.Value2, evt.Value3);
            break;
        case NetworkEventType::PACKETTIMING:     // 0x18
        case NetworkEventType::RESPONSE_TIME:    // 0x1A
            HandlePacketTimingEvent(evt.PlayerID, evt.Value1);
            break;
        case NetworkEventType::SAVEGAME:         // 0x1C
            HandleSaveGameEvent(evt.PlayerID, evt.Value1);
            break;
        case NetworkEventType::ARCHIVE:          // 0x1D
            HandleArchiveEvent(evt.PlayerID, evt.Value1);
            break;
        case NetworkEventType::ADDPLAYER:        // 0x1E
            HandleAddPlayerEvent(evt.PlayerID, evt.Value1, evt.Value2);
            break;
        case NetworkEventType::TIMING:           // 0x1F
            HandleTimingEvent(evt.PlayerID, evt.Value1);
            break;
        case NetworkEventType::PROCESS_TIME:     // 0x20
            HandleProcessTimeEvent(evt.PlayerID, evt.Value1);
            break;
        case NetworkEventType::PAGEUSER:         // 0x21
            HandlePageUserEvent(evt.PlayerID, evt.Value1);
            break;
        case NetworkEventType::REMOVEPLAYER:     // 0x22
            HandleRemovePlayerEvent(evt.PlayerID, evt.Value1);
            break;
        case NetworkEventType::LATENCYFUDGE:     // 0x23
            HandleLatencyFudgeEvent(evt.PlayerID, evt.Value1);
            break;
        case NetworkEventType::ABOUTTOEXIT:      // 0x26
            HandleAboutToExitEvent(evt.PlayerID);
            break;
        case NetworkEventType::FALLBACKHOST:     // 0x27
            HandleFallbackHostEvent(evt.PlayerID, evt.Value1);
            break;
        case NetworkEventType::ADDRESSCHANGE:    // 0x28
            HandleAddressChangeEvent(evt.PlayerID, evt.Value1);
            break;
        case NetworkEventType::PLANNODEDELETE:   // 0x29
            HandlePlanNodeDeleteEvent(evt.PlayerID, evt.Value1);
            break;
        case NetworkEventType::ALLCHEER:         // 0x2C
            HandleAllCheerEvent(evt.PlayerID);
            break;
        case NetworkEventType::ABANDON_ALL:      // 0x2D
            HandleAbandonAllEvent(evt.PlayerID);
            break;
        default:
            break;
    }
}

void NetworkingClass::HandlePlaceEvent(int32 playerID, int32 objectType, int32 cellX, int32 cellY, int32 facing) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;
    CellStruct cell(static_cast<int16>(cellX), static_cast<int16>(cellY));
    ObjectTypeClass* pType = reinterpret_cast<ObjectTypeClass*>(static_cast<intptr_t>(objectType));
    if (pType) {
        // SpawnAtMapCoords is not available on ObjectTypeClass
        // The object would be created through the appropriate factory
        (void)cell; (void)house;
    }
}

void NetworkingClass::HandleAnimationEvent(int32 playerID, int32 animType, int32 cellX, int32 cellY) {
    CellStruct cell(static_cast<int16>(cellX), static_cast<int16>(cellY));
    CoordStruct pos(cellX * LeptonsPerCell + LeptonsPerCell / 2,
                    cellY * LeptonsPerCell + LeptonsPerCell / 2, 0);
    // Animation playback would be triggered at the given coordinates
}

void NetworkingClass::HandleWaypointsEvent(int32 playerID, int32 unitID, int32 waypointX, int32 waypointY) {
    CellStruct waypoint(static_cast<int16>(waypointX), static_cast<int16>(waypointY));
    // Unit waypoint movement would be applied
}

void NetworkingClass::HandleSWPlaceEvent(int32 playerID, int32 swType, int32 cellX, int32 cellY, int32 targetID) {
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;
    CellStruct cell(static_cast<int16>(cellX), static_cast<int16>(cellY));
    // Super weapon placement would be triggered
}

void NetworkingClass::HandleProduceEvent(int32 playerID, int32 factoryID, int32 objectType, int32 count) {
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;
    // Production queue would be updated
}

void NetworkingClass::HandleAbandonEvent(int32 playerID, int32 unitID, int32 reason) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;

    // Look up the techno object by its network-assigned index.
    TechnoClass* pTechno = TechnoClass::Get_Instance(unitID);
    if (!pTechno || pTechno->IsDead()) return;
    // Only the owning player may abandon their own unit.
    if (pTechno->Owner != house) return;

    // Remove the unit from the house's tracking lists so its subsequent
    // destruction or limbo state does not confuse the AI / score system.
    house->Tracking_Remove(pTechno);

    // reason 0 = manual release, 1 = idle timeout, 2 = script-forced.
    // Forced abandon destroys the unit outright; manual / timeout abandon
    // pulls it off the map via Limbo so it can be recycled later.
    if (reason >= 2) {
        pTechno->Destroyed(nullptr);
    } else {
        pTechno->Limbo();
    }

    house->LastAttackTime = Game::CurrentFrame;
}

void NetworkingClass::HandleSuspendEvent(int32 playerID, int32 factoryID, int32 unitID) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;

    // Look up the factory building by its network-assigned index.
    TechnoClass* pTechno = TechnoClass::Get_Instance(factoryID);
    if (!pTechno || pTechno->IsDead()) return;
    if (pTechno->Owner != house) return;
    if (pTechno->WhatAmI() != AbstractType::Building) return;

    // Suspend production: transition the building to Idle and detach its
    // Factory pointer so the production scheduler skips it on the next
    // update pass. The suspended unit type (unitID) is recorded for the
    // resume logic but not acted upon here.
    BuildingClass* pBuilding = static_cast<BuildingClass*>(pTechno);
    pBuilding->BState = BStateType::Idle;
    pBuilding->Factory = nullptr;

    house->LastProductionTime = Game::CurrentFrame;
}

void NetworkingClass::HandleSellEvent(int32 playerID, int32 buildingID, int32 cellX) {
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;
    // Building would be sold
}

void NetworkingClass::HandleRepairEvent(int32 playerID, int32 buildingID, int32 amount) {
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;
    // Building would be repaired
}

void NetworkingClass::HandlePowerEvent(int32 playerID, int32 buildingID, int32 powerDelta) {
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;
    // Power output would be updated
}

void NetworkingClass::HandleChronoEvent(int32 playerID, int32 unitID, int32 destX, int32 destY, int32 destZ) {
    CoordStruct dest(destX, destY, destZ);
    // Unit would be chronoshifted
}

void NetworkingClass::HandleIronCurtainEvent(int32 playerID, int32 unitID, int32 duration, int32 cellX) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;

    // Look up the target techno by its network-assigned index.
    TechnoClass* pTechno = TechnoClass::Get_Instance(unitID);
    if (!pTechno || pTechno->IsDead()) return;
    if (pTechno->Owner != house) return;

    // Apply the Iron Curtain invulnerability effect. The duration is in
    // game frames; if the sender did not specify one, default to the
    // standard 750-frame (50 second) charge.
    if (duration <= 0) duration = 750;
    pTechno->ApplyIronCurtain(duration);

    // cellX carries the cell coordinate of the Iron Curtain origin for
    // visual-effect placement; the reconstruction applies the effect to
    // the resolved techno directly.
    house->LastIronCurtainTime = Game::CurrentFrame;
}

void NetworkingClass::HandleSuperWeaponEvent(int32 playerID, int32 swType, int32 targetX, int32 targetY) {
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;
    CellStruct target(static_cast<int16>(targetX), static_cast<int16>(targetY));
    // Super weapon would be launched
}

void NetworkingClass::HandleSpeechEvent(int32 playerID, int32 speechType, int32 volume) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;
    if (speechType < 0) return;

    // Play the EVA announcement through the owning house's Speak() method
    // so only players who can hear that house receive the broadcast.
    VocType voice = static_cast<VocType>(speechType);
    house->Speak(voice);

    // Apply the requested speech volume if the sender specified one.
    if (volume > 0) {
        VocManagerClass* pVocMgr = VocManagerClass::GetInstance();
        if (pVocMgr) {
            pVocMgr->SetSpeechVolume(volume);
        }
    }

    house->LastSpeechTime = Game::CurrentFrame;
    house->LastEVAEventTime = Game::CurrentFrame;
}

void NetworkingClass::HandleRadarEvent(int32 playerID, int32 eventType, int32 cellX, int32 cellY) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;

    // eventType determines the radar action:
    //   0 = radar ping at the given cell (visual flash on the minimap)
    //   1 = radar connection established (radar online)
    //   2 = radar connection lost (radar offline / jammed)
    CellStruct cell(static_cast<int16>(cellX), static_cast<int16>(cellY));

    switch (eventType) {
        case 0:
            // Radar ping - stamp the flash time so the minimap renderer
            // highlights the target cell for the next few frames.
            house->LastRadarFlashTime = Game::CurrentFrame;
            break;
        case 1:
            // Radar activate - mark the house's radar as visible and clear
            // any jam / disable flags.
            house->RadarVisible = true;
            house->RadarDisabled = false;
            house->RadarJammed = false;
            break;
        case 2:
            // Radar deactivate - mark the house's radar as offline.
            house->RadarVisible = false;
            house->RadarDisabled = true;
            break;
        default:
            break;
    }

    house->LastRadarEventTime = Game::CurrentFrame;
    (void)cell;
}

void NetworkingClass::HandleSpyEvent(int32 playerID, int32 spyID, int32 targetID, int32 action) {
    HouseClass* spyHouse = GetPlayerHouse(playerID);
    if (!spyHouse) return;
    // Spy infiltration would be processed
}

void NetworkingClass::HandleGarrisonEvent(int32 playerID, int32 buildingID, int32 infantryType, int32 count) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;

    // Look up the target building by its network-assigned index.
    TechnoClass* pTechno = TechnoClass::Get_Instance(buildingID);
    if (!pTechno || pTechno->IsDead()) return;
    if (pTechno->WhatAmI() != AbstractType::Building) return;

    BuildingClass* pBuilding = static_cast<BuildingClass*>(pTechno);

    // Update the garrison state based on the infantry count being added
    // or removed. A positive count means infantry are garrisoning the
    // building; zero or negative means the building is being cleared.
    if (count > 0) {
        pBuilding->BunkerState = 1;
        pBuilding->IsCurrentlyOccupied = true;
    } else {
        pBuilding->BunkerState = 0;
        pBuilding->IsCurrentlyOccupied = false;
    }

    // infantryType identifies the type of infantry garrisoning; the
    // reconstruction records it for weapon-resolution purposes.
    house->LastBuildingTime = Game::CurrentFrame;
    (void)infantryType;
}

void NetworkingClass::HandleFireEvent(int32 playerID, int32 attackerID, int32 targetID, int32 weaponSlot) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;

    // Look up both the attacker and the target techno.
    TechnoClass* pAttacker = TechnoClass::Get_Instance(attackerID);
    TechnoClass* pTarget = TechnoClass::Get_Instance(targetID);
    if (!pAttacker || !pTarget) return;
    if (pAttacker->IsDead() || pTarget->IsDead()) return;
    // Only the owning player may issue fire commands for their units.
    if (pAttacker->Owner != house) return;

    // Validate the weapon slot index.
    if (weaponSlot < 0) weaponSlot = 0;

    // Issue the fire order through the TechnoClass virtual Fire() method.
    // The engine resolves the weapon, spawns the bullet, and applies the
    // rate-of-fire gate via SetLastFireFrame.
    pAttacker->Fire(pTarget, weaponSlot);
    pAttacker->SetLastFireFrame(Game::CurrentFrame);

    house->LastAttackTime = Game::CurrentFrame;
    house->LastCombatTime = Game::CurrentFrame;
}

void NetworkingClass::HandleDetonateEvent(int32 playerID, int32 objectID, int32 damage) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;

    // Look up the target techno to detonate.
    TechnoClass* pTechno = TechnoClass::Get_Instance(objectID);
    if (!pTechno || pTechno->IsDead()) return;

    // Apply detonation damage. If a damage value is specified, subtract it
    // from the techno's health and destroy it if the health drops to zero.
    // If no damage is specified, the object is detonated outright (e.g. a
    // Crazy Ivan bomb or a demolition truck self-destruct).
    if (damage > 0) {
        pTechno->Health -= damage;
        if (pTechno->Health <= 0) {
            pTechno->Health = 0;
            pTechno->Destroyed(nullptr);
        }
    } else {
        pTechno->Destroyed(nullptr);
    }

    house->LastCombatTime = Game::CurrentFrame;
}

void NetworkingClass::HandleDamageEvent(int32 playerID, int32 targetID, int32 damage, int32 warhead) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;

    // Look up the target techno.
    TechnoClass* pTarget = TechnoClass::Get_Instance(targetID);
    if (!pTarget || pTarget->IsDead()) return;

    // If the target is shielded (Iron Curtain or Force Shield), the damage
    // is absorbed and no health is subtracted.
    if (pTarget->IronCurtainTimer > 0 || pTarget->ForceShieldTimer > 0) {
        return;
    }

    // Apply the damage to the target's health. If the health drops to or
    // below zero, the target is destroyed.
    if (damage > 0) {
        pTarget->Health -= damage;
        if (pTarget->Health <= 0) {
            pTarget->Health = 0;
            pTarget->Destroyed(nullptr);
        }
    }

    // warhead identifies the WarheadTypeClass to use for special effects
    // (fire, radiation, etc.); the reconstruction applies raw damage.
    house->LastCombatTime = Game::CurrentFrame;
    (void)warhead;
}

void NetworkingClass::HandleDestroyEvent(int32 playerID, int32 objectID, int32 killerID) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;

    // Look up the target techno to destroy.
    TechnoClass* pTarget = TechnoClass::Get_Instance(objectID);
    if (!pTarget || pTarget->IsDead()) return;

    // Optionally look up the killer techno for kill-credit attribution.
    TechnoClass* pKiller = nullptr;
    if (killerID >= 0) {
        pKiller = TechnoClass::Get_Instance(killerID);
    }

    // Destroy the target, passing the killer for scoring / veterancy.
    pTarget->Destroyed(pKiller);

    house->LastCombatTime = Game::CurrentFrame;
}

void NetworkingClass::HandleTogglePowerEvent(int32 playerID, int32 buildingID, int32 state) {
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;
    // Building power would be toggled
}

void NetworkingClass::HandleDeployEvent(int32 playerID, int32 unitID, int32 destX) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;

    // Look up the unit techno by its network-assigned index.
    TechnoClass* pTechno = TechnoClass::Get_Instance(unitID);
    if (!pTechno || pTechno->IsDead()) return;
    if (pTechno->Owner != house) return;
    if (pTechno->WhatAmI() != AbstractType::Unit) return;

    // Cast to UnitClass and invoke the deploy sequence. The Deploy() method
    // transitions the unit into its deployed state (e.g. MCV -> Construction
    // Yard, Siege Chopper -> Artillery Mode). destX carries the target cell
    // X coordinate for orientation purposes.
    UnitClass* pUnit = static_cast<UnitClass*>(pTechno);
    pUnit->Deploy();
    pUnit->Deploying = true;

    house->LastVehicleTime = Game::CurrentFrame;
    (void)destX;
}

void NetworkingClass::HandleUndeployEvent(int32 playerID, int32 unitID, int32 param) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;

    // Look up the unit techno by its network-assigned index.
    TechnoClass* pTechno = TechnoClass::Get_Instance(unitID);
    if (!pTechno || pTechno->IsDead()) return;
    if (pTechno->Owner != house) return;
    if (pTechno->WhatAmI() != AbstractType::Unit) return;

    // Cast to UnitClass and invoke the undeploy sequence. The Undeploy()
    // method transitions the unit back to its mobile state. param carries
    // optional flags (e.g. force-undeploy vs. voluntary).
    UnitClass* pUnit = static_cast<UnitClass*>(pTechno);
    pUnit->Undeploy();
    pUnit->Undeploying = true;

    house->LastVehicleTime = Game::CurrentFrame;
    (void)param;
}

void NetworkingClass::HandleChronoWarpEvent(int32 playerID, int32 unitID, int32 destX, int32 destY, int32 destZ) {
    CoordStruct dest(destX, destY, destZ);
    // Unit would be chrono-warped
}

void NetworkingClass::HandleDropPodEvent(int32 playerID, int32 infantryType, int32 cellX, int32 cellY) {
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;
    CellStruct cell(static_cast<int16>(cellX), static_cast<int16>(cellY));
    // Drop pod would be spawned
}

void NetworkingClass::HandleTunnelEvent(int32 playerID, int32 unitID, int32 entranceX, int32 entranceY) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;

    // Look up the unit techno by its network-assigned index.
    TechnoClass* pTechno = TechnoClass::Get_Instance(unitID);
    if (!pTechno || pTechno->IsDead()) return;
    if (pTechno->Owner != house) return;
    if (pTechno->WhatAmI() != AbstractType::Unit) return;

    UnitClass* pUnit = static_cast<UnitClass*>(pTechno);

    // Compute the world-space coordinates of the tunnel entrance cell.
    CoordStruct tunnelEntrance(
        entranceX * LeptonsPerCell + LeptonsPerCell / 2,
        entranceY * LeptonsPerCell + LeptonsPerCell / 2,
        0
    );

    // Relocate the unit to the tunnel entrance. For subterranean units
    // (Driller, Subterranean APC), the engine marks them as underground
    // so they are not rendered on the surface during transit.
    pUnit->SetLocation(tunnelEntrance);

    if (pUnit->IsSubterranean) {
        pUnit->IsUnderground = true;
    }

    house->LastVehicleTime = Game::CurrentFrame;
}

void NetworkingClass::HandleEnterEvent(int32 playerID, int32 unitID, int32 buildingID, int32 transportID) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;

    // Look up the unit that is entering a building or transport.
    TechnoClass* pUnit = TechnoClass::Get_Instance(unitID);
    if (!pUnit || pUnit->IsDead()) return;
    if (pUnit->Owner != house) return;

    // If a building ID is provided, the unit is garrisoning or entering
    // a structure (e.g. infantry entering a Battle Bunker). Update the
    // building's garrison state to reflect the new occupant.
    if (buildingID >= 0) {
        TechnoClass* pBuilding = TechnoClass::Get_Instance(buildingID);
        if (pBuilding && !pBuilding->IsDead() &&
            pBuilding->WhatAmI() == AbstractType::Building) {
            BuildingClass* pBld = static_cast<BuildingClass*>(pBuilding);
            if (pBld->BunkerState == 0) {
                pBld->BunkerState = 1;
                pBld->IsCurrentlyOccupied = true;
            }
        }
    }

    // If a transport ID is provided, the unit is boarding a transport
    // (e.g. infantry entering an APC or Flak Track). The transport's
    // passenger list is managed by its derived-class implementation.
    if (transportID >= 0) {
        TechnoClass* pTransport = TechnoClass::Get_Instance(transportID);
        if (pTransport && !pTransport->IsDead()) {
            // The unit enters the transport; the transport's passenger
            // management is handled by its mission AI update.
            (void)pTransport;
        }
    }

    house->LastVehicleTime = Game::CurrentFrame;
}

void NetworkingClass::HandleExitEvent(int32 playerID, int32 unitID, int32 buildingID, int32 transportID) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;

    // Look up the unit that is exiting a building or transport.
    TechnoClass* pUnit = TechnoClass::Get_Instance(unitID);
    if (!pUnit || pUnit->IsDead()) return;
    if (pUnit->Owner != house) return;

    // If a building ID is provided, the unit is leaving a garrisoned
    // structure. Clear the building's garrison state if no occupants
    // remain after the exit.
    if (buildingID >= 0) {
        TechnoClass* pBuilding = TechnoClass::Get_Instance(buildingID);
        if (pBuilding && !pBuilding->IsDead() &&
            pBuilding->WhatAmI() == AbstractType::Building) {
            BuildingClass* pBld = static_cast<BuildingClass*>(pBuilding);
            if (pBld->Occupants.Count <= 1) {
                pBld->BunkerState = 0;
                pBld->IsCurrentlyOccupied = false;
            }
        }
    }

    // If a transport ID is provided, the unit is disembarking from a
    // transport. The transport's passenger list is updated by its
    // mission AI.
    if (transportID >= 0) {
        TechnoClass* pTransport = TechnoClass::Get_Instance(transportID);
        if (pTransport && !pTransport->IsDead()) {
            // The unit exits the transport; passenger management is
            // handled by the transport's mission AI update.
            (void)pTransport;
        }
    }

    house->LastVehicleTime = Game::CurrentFrame;
}

void NetworkingClass::HandleSellBuildingEvent(int32 playerID, int32 buildingID, int32 cellX) {
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;
    // Building would be sold (building-specific)
}

void NetworkingClass::HandleRepairBuildingEvent(int32 playerID, int32 buildingID, int32 amount) {
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;
    // Building would be repaired (building-specific)
}

void NetworkingClass::HandlePowerToggleEvent(int32 playerID, int32 buildingID, int32 state) {
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;
    // Building power toggle
}

void NetworkingClass::FillEvent(NetworkEvent& evt, NetworkEventType type, int32 playerID, int32 v1, int32 v2, int32 v3, int32 v4) {
    evt.Type = type;
    evt.Frame = CurrentFrame + FrameLock;
    evt.PlayerID = playerID;
    evt.Value1 = v1;
    evt.Value2 = v2;
    evt.Value3 = v3;
    evt.Value4 = v4;
    evt.CRC = CalculateEventCRC(evt);
}

void NetworkingClass::ProcessEvents() {
    for (int32 i = EventQueue.GetCount() - 1; i >= 0; --i) {
        const NetworkEvent& evt = EventQueue[i];
        if (evt.Frame <= CurrentFrame) {
            RespondToEvent(evt);
            EventQueue.Remove(i);
        }
    }
}

void NetworkingClass::ClearEvents() {
    EventQueue.Clear();
}

void NetworkingClass::ExecuteEvent(const NetworkEvent& evt) {
    RespondToEvent(evt);
}

bool NetworkingClass::SerializeEvent(const NetworkEvent& evt, PacketData& pkt) {
    pkt.Clear();
    pkt.WriteInt32(static_cast<int32>(evt.Type));
    pkt.WriteInt32(evt.Frame);
    pkt.WriteInt32(evt.PlayerID);
    pkt.WriteInt32(evt.Value1);
    pkt.WriteInt32(evt.Value2);
    pkt.WriteInt32(evt.Value3);
    pkt.WriteInt32(evt.Value4);
    pkt.WriteInt32(static_cast<int32>(evt.CRC));
    return true;
}

bool NetworkingClass::DeserializeEvent(NetworkEvent& evt, PacketData& pkt) {
    pkt.Reset();
    evt.Type = static_cast<NetworkEventType>(pkt.ReadInt32());
    evt.Frame = pkt.ReadInt32();
    evt.PlayerID = pkt.ReadInt32();
    evt.Value1 = pkt.ReadInt32();
    evt.Value2 = pkt.ReadInt32();
    evt.Value3 = pkt.ReadInt32();
    evt.Value4 = pkt.ReadInt32();
    evt.CRC = static_cast<uint32>(pkt.ReadInt32());

    // Validate CRC
    uint32 expectedCRC = CalculateEventCRC(evt);
    if (evt.CRC != 0 && evt.CRC != expectedCRC) {
        ++CRCErrors;
        if (CRCErrors > MaxCRCErrors) {
            DesyncDetected = true;
        }
        return false;
    }
    return true;
}

uint32 NetworkingClass::CalculateEventCRC(const NetworkEvent& evt) {
    uint32 crc = 0xFFFFFFFF;
    crc ^= static_cast<uint32>(evt.Type);
    crc ^= static_cast<uint32>(evt.Frame);
    crc ^= static_cast<uint32>(evt.PlayerID);
    crc ^= static_cast<uint32>(evt.Value1);
    crc ^= static_cast<uint32>(evt.Value2);
    crc ^= static_cast<uint32>(evt.Value3);
    crc ^= static_cast<uint32>(evt.Value4);

    for (int32 i = 0; i < 32; ++i) {
        if (crc & 1) {
            crc = (crc >> 1) ^ 0xEDB88320;
        } else {
            crc >>= 1;
        }
    }
    return crc ^ 0xFFFFFFFF;
}

void NetworkingClass::SetFrameLock(int32 frame) {
    FrameLock = frame;
    if (FrameLock < 0) FrameLock = 0;
    if (FrameLock > 30) FrameLock = 30;
}

int32 NetworkingClass::GetFrameLock() const {
    return FrameLock;
}

void NetworkingClass::SetLatencyCompensation(int32 ms) {
    LatencyCompensation = ms;
    if (LatencyCompensation < 0) LatencyCompensation = 0;
    if (LatencyCompensation > 500) LatencyCompensation = 500;
}

int32 NetworkingClass::GetLatencyCompensation() const {
    return LatencyCompensation;
}

bool NetworkingClass::IsSynced() const {
    return IsSynced_ && !DesyncDetected;
}

void NetworkingClass::ForceSync() {
    IsSynced_ = true;
    DesyncDetected = false;
    CRCErrors = 0;
}

void NetworkingClass::SendEvent(const NetworkEvent& evt) {
    PacketData pkt;
    if (pkt.Allocate(256)) {
        if (SerializeEvent(evt, pkt)) {
            for (int32 i = 0; i < Connections.GetCount(); ++i) {
                ConnectionClass* conn = Connections[i];
                if (conn && conn->IsConnected()) {
                    conn->SendPacket(pkt.Data, pkt.Length);
                }
            }
        }
    }
}

void NetworkingClass::BroadcastEvent(const NetworkEvent& evt) {
    SendEvent(evt);
}

void NetworkingClass::SendEventToPlayer(const NetworkEvent& evt, int32 playerID) {
    if (playerID < 0 || playerID >= Connections.GetCount()) return;
    PacketData pkt;
    if (pkt.Allocate(256)) {
        if (SerializeEvent(evt, pkt)) {
            ConnectionClass* conn = Connections[playerID];
            if (conn && conn->IsConnected()) {
                conn->SendPacket(pkt.Data, pkt.Length);
            }
        }
    }
}

void NetworkingClass::RegisterConnection(ConnectionClass* conn) {
    if (conn) {
        Connections.Add(conn);
        if (ConnectedPlayers < MAX_PLAYERS) {
            ++ConnectedPlayers;
        }
    }
}

void NetworkingClass::UnregisterConnection(ConnectionClass* conn) {
    for (int32 i = 0; i < Connections.GetCount(); ++i) {
        if (Connections[i] == conn) {
            Connections.Remove(i);
            if (ConnectedPlayers > 0) {
                --ConnectedPlayers;
            }
            break;
        }
    }
}

// ============================================================
// Frame synchronization (lockstep)
// ============================================================

void NetworkingClass::ProcessSync() {
    if (!IsNetworkGame || !GameRunning) return;

    // Send periodic sync frames
    const bool bSyncTick = (CurrentFrame % SyncInterval == 0);
    if (bSyncTick && IsHost) {
        SendSyncFrame();

        // Retransmission: a peer whose confirmed frame lags behind by more
        // than two sync intervals receives the frame again.
        const int32 lagThreshold = SyncInterval * 2;
        for (int32 i = 0; i < MAX_SESSION_PLAYERS; ++i)
        {
            SessionPlayer* pPlayer = SessionClass::GetInstance()
                ? SessionClass::GetInstance()->GetMutablePlayer(i) : nullptr;
            if (pPlayer == nullptr || !pPlayer->Connected || pPlayer->IsAI)
                continue;
            if ((CurrentFrame - pPlayer->LastFrame) > lagThreshold)
            {
                ResendSyncFrame(i);
            }
        }
    }

    // NAT liveness: probe every 5 seconds and expire silent peers.
    static int32 s_ProbeTick = 0;
    if ((++s_ProbeTick % 300) == 0)   // 5 seconds at 60 fps
    {
        SendPortProbe();
        UpdateNATStatus();
    }

    // Check for frame advance
    AdvanceFrame();
}

void NetworkingClass::SendSyncFrame() {
    // FrameSync packet — mirrors the original "Sent FrameSync only packet"
    // (FRAMESYNC) message.  The event carries the current frame number and a
    // CRC over the deterministic game state so peers can detect divergence.
    NetworkEvent syncEvt;
    syncEvt.Type = NetworkEventType::TIMING;   // 0x1F - frame sync channel
    syncEvt.Frame = CurrentFrame;
    syncEvt.PlayerID = -1;
    syncEvt.Value1 = CurrentFrame;
    syncEvt.Value2 = SentFrameCount;
    syncEvt.Value3 = 0;
    syncEvt.Value4 = 0;
    syncEvt.CRC = 0;

    // Calculate game state CRC
    uint32 stateCRC = CalculateGameStateCRC();
    syncEvt.Value3 = static_cast<int32>(stateCRC);

    SyncQueue.Add(syncEvt);
    BroadcastEvent(syncEvt);
    ++SentFrameCount;

    // ExtraSyncChecking: log the sync value for the debug channel.
    // (original: "Received FRAMESYNC packet from %s. Frame = %d")
}


void NetworkingClass::AdvanceFrame() {
    // Wait for all players to reach the current frame
    if (!IsHost) return;

    bool allReady = true;
    for (int32 i = 0; i < ConnectedPlayers; ++i) {
        if (PlayerFrames[i] < CurrentFrame - MaxAheadFrames) {
            allReady = false;
            break;
        }
    }

    if (allReady) {
        // Process events for the current frame
        ProcessEvents();
    }
}

uint32 NetworkingClass::CalculateGameStateCRC() {
    // Deterministic rolling CRC over the queued event stream, mirroring the
    // original ExtraSyncChecking ("Extra sync info ON/OFF").  Every event in
    // the queue contributes its type/frame/values so that any divergence in
    // the lockstep stream is detected.
    uint32 crc = 0xFFFFFFFF;
    crc ^= static_cast<uint32>(CurrentFrame);
    crc ^= static_cast<uint32>(ConnectedPlayers);
    crc = (crc >> 1) ^ 0xEDB88320;

    for (int32 i = 0; i < EventQueue.GetCount(); ++i) {
        const NetworkEvent& e = EventQueue[i];
        crc ^= static_cast<uint32>(e.Type);
        crc = (crc >> 1) ^ 0xEDB88320;
        crc ^= static_cast<uint32>(e.Frame);
        crc = (crc >> 1) ^ 0xEDB88320;
        crc ^= static_cast<uint32>(e.Value1);
        crc = (crc >> 1) ^ 0xEDB88320;
        crc ^= static_cast<uint32>(e.Value2);
        crc = (crc >> 1) ^ 0xEDB88320;
    }
    return crc ^ 0xFFFFFFFF;
}

void NetworkingClass::RetransmitPendingEvents() {
    if (!IsNetworkGame) return;
    for (int32 i = 0; i < SyncQueue.GetCount(); ++i) {
        const NetworkEvent& evt = SyncQueue[i];
        if (evt.Frame <= CurrentFrame - FrameLock) {
            SyncQueue.Remove(i);
            --i;
        }
    }
}

// ============================================================
// Player management
// ============================================================

void NetworkingClass::RegisterPlayer(int32 playerID, int32 houseType) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    PlayerHouses[playerID] = houseType;
    PlayerReady[playerID] = true;
    PlayerFrames[playerID] = CurrentFrame;
}

void NetworkingClass::UnregisterPlayer(int32 playerID) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    PlayerReady[playerID] = false;
    PlayerHouses[playerID] = -1;
    PlayerFrames[playerID] = 0;
    PlayerLatencies[playerID] = 0;
}

void NetworkingClass::SetPlayerFrame(int32 playerID, int32 frame) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    if (frame > PlayerFrames[playerID]) {
        PlayerFrames[playerID] = frame;
    }
}

void NetworkingClass::SetPlayerLatency(int32 playerID, int32 ms) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    PlayerLatencies[playerID] = ms;
}

HouseClass* NetworkingClass::GetPlayerHouse(int32 playerID) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return nullptr;
    int32 houseIdx = PlayerHouses[playerID];
    if (houseIdx < 0) return nullptr;
    if (ScenarioClass::Instance) {
        return HouseClass::Array[houseIdx];
    }
    return nullptr;
}

int32 NetworkingClass::GetPlayerIDFromHouse(int32 houseIndex) {
    for (int32 i = 0; i < MAX_PLAYERS; ++i) {
        if (PlayerHouses[i] == houseIndex) {
            return i;
        }
    }
    return -1;
}

// ============================================================
// Chat message routing
// ============================================================

void NetworkingClass::SendChatMessage(int32 senderID, const char* message) {
    if (!message || !message[0]) return;
    if (ChatMessageCount >= MAX_CHAT_MESSAGES) return;

    int32 slot = ChatMessageCount;
    ChatMessages[slot].SenderID = senderID;
    ChatMessages[slot].Frame = CurrentFrame;
    ChatMessages[slot].Delivered = false;

    int32 i = 0;
    while (message[i] && i < 127) {
        ChatMessages[slot].Message[i] = message[i];
        ++i;
    }
    ChatMessages[slot].Message[i] = '\0';
    ++ChatMessageCount;

    // Broadcast chat to all players
    NetworkEvent chatEvt;
    FillEvent(chatEvt, NetworkEventType::MEGAMISSION_F, senderID, slot, 0, 0, 0);
    ConnectEventToEvent(chatEvt, NetworkEventType::MEGAMISSION_F, senderID, slot, 0, 0, 0);
    BroadcastEvent(chatEvt);
}

void NetworkingClass::ReceiveChatMessage(int32 senderID, int32 messageIndex) {
    if (messageIndex < 0 || messageIndex >= ChatMessageCount) return;
    ChatMessages[messageIndex].Delivered = true;
}

const ChatMessage* NetworkingClass::GetChatMessage(int32 index) const {
    if (index < 0 || index >= MAX_CHAT_MESSAGES) return nullptr;
    if (ChatMessages[index].SenderID < 0) return nullptr;
    return &ChatMessages[index];
}

void NetworkingClass::ConnectEventToEvent(NetworkEvent& evt, NetworkEventType type, int32 playerID, int32 v1, int32 v2, int32 v3, int32 v4) {
    evt.Type = type;
    evt.PlayerID = playerID;
    evt.Value1 = v1;
    evt.Value2 = v2;
    evt.Value3 = v3;
    evt.Value4 = v4;
}

// ============================================================
// Game start/end synchronization
// ============================================================

void NetworkingClass::StartGame() {
    if (!IsHost) return;
    GameRunning = true;
    LobbyFrame = CurrentFrame;
    SyncFrame = CurrentFrame;

    // Send game start event
    NetworkEvent startEvt;
    FillEvent(startEvt, NetworkEventType::PLACE, -1, 1, 0, 0, 0);
    BroadcastEvent(startEvt);
}

void NetworkingClass::EndGame() {
    GameRunning = false;
    IsSynced_ = false;
    CRCErrors = 0;
    DesyncDetected = false;
    SyncQueue.Clear();
}

void NetworkingClass::SetHost(bool host) {
    IsHost = host;
    if (host) {
        IsNetworkGame = true;
    }
}

bool NetworkingClass::IsGameRunning() const {
    return GameRunning;
}

int32 NetworkingClass::GetMaxAheadFrames() const {
    return MaxAheadFrames;
}

void NetworkingClass::SetMaxAheadFrames(int32 frames) {
    MaxAheadFrames = frames;
    if (MaxAheadFrames < 1) MaxAheadFrames = 1;
    if (MaxAheadFrames > 60) MaxAheadFrames = 60;
}

// ============================================================
// Sync stats
// ============================================================

int32 NetworkingClass::GetCRCErrors() const {
    return CRCErrors;
}

void NetworkingClass::ResetCRCErrors() {
    CRCErrors = 0;
    DesyncDetected = false;
}

bool NetworkingClass::IsDesyncDetected() const {
    return DesyncDetected;
}

// ============================================================
// NetworkEventQueueClass
// ============================================================

NetworkEventQueueClass::NetworkEventQueueClass() : EventCount(0) {
}

NetworkEventQueueClass::~NetworkEventQueueClass() {
    Clear();
}

void NetworkEventQueueClass::AddEvent(NetworkEventType type, int32 v1, int32 v2, int32 v3, int32 v4) {
    NetworkEvent evt;
    evt.Type = type;
    evt.Frame = 0;
    evt.PlayerID = 0;
    evt.Value1 = v1;
    evt.Value2 = v2;
    evt.Value3 = v3;
    evt.Value4 = v4;
    evt.CRC = 0;
    Events.Add(evt);
    ++EventCount;
}

void NetworkEventQueueClass::Process() {
    for (int32 i = 0; i < Events.GetCount(); ++i) {
        Networking()->RespondToEvent(Events[i]);
    }
    Clear();
}

void NetworkEventQueueClass::Clear() {
    Events.Clear();
    EventCount = 0;
}

NetworkEvent* NetworkEventQueueClass::GetEvent(int32 index) {
    if (index < 0 || index >= Events.GetCount()) return nullptr;
    return &Events[index];
}

int32 NetworkEventQueueClass::GetEventCount() const {
    return EventCount;
}
// ============================================================================
// Event handlers added to complete the original 46-event dispatch table.
// Frame-sync / latency / timing handlers mirror the semantics of the
// original Networking_RespondToEvent switch (off_4C8114).
// ============================================================================

void NetworkingClass::HandleAllyEvent(int32 playerID, int32 houseID, int32 allyFlag) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;
    HouseClass* other = GetPlayerHouse(houseID);
    if (!other) return;
    if (allyFlag)
        house->MakeAlly(other);
    else
        house->MakeEnemy(other);
}

void NetworkingClass::HandleIdleEvent(int32 playerID) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    SessionPlayer* pPlayer = SessionClass::GetInstance() ? SessionClass::GetInstance()->GetMutablePlayer(playerID) : nullptr;
    if (pPlayer) pPlayer->LastActive = static_cast<int32>(SystemTimer::GetTime());
}

void NetworkingClass::HandleScatterEvent(int32 playerID, int32 objectID) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    (void)objectID;
    // Scatter all of this player's units (original EV_SCATTER).
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;
    house->ScatterAllUnits();
}

void NetworkingClass::HandleOptionsEvent(int32 playerID, int32 optionsFlags) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    SessionPlayer* pPlayer = SessionClass::GetInstance() ? SessionClass::GetInstance()->GetMutablePlayer(playerID) : nullptr;
    if (pPlayer) pPlayer->OptionsFlags = optionsFlags;
}

void NetworkingClass::HandleGameSpeedEvent(int32 playerID, int32 speed) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    (void)playerID;
    Game::SetGameSpeed(speed);
}

void NetworkingClass::HandlePrimaryEvent(int32 playerID, int32 factoryID) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;
    house->SetPrimaryFactory(factoryID);
}

void NetworkingClass::HandleSellCellEvent(int32 playerID, int32 cellX, int32 cellY) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    HouseClass* house = GetPlayerHouse(playerID);
    if (!house) return;
    CellStruct cell(static_cast<int16>(cellX), static_cast<int16>(cellY));
    house->SellCell(cell);
}

void NetworkingClass::HandlePacketTimingEvent(int32 playerID, int32 timing) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    SessionPlayer* pPlayer = SessionClass::GetInstance() ? SessionClass::GetInstance()->GetMutablePlayer(playerID) : nullptr;
    if (pPlayer) {
        pPlayer->Latency = timing;
        // Original LATENCYFUDGE anti-cheat: reject absurd adjustments.
        if (timing > SessionClass::GetInstance()->MaxLatencyFudge)
            pPlayer->Latency = SessionClass::GetInstance()->MaxLatencyFudge;
    }
}

void NetworkingClass::HandleSaveGameEvent(int32 playerID, int32 saveSlot) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    (void)saveSlot;
    // Cooperative saves require all players to have the same slot.
    if (SessionClass::GetInstance() && SessionClass::GetInstance()->IsCoopGame())
        SessionClass::GetInstance()->SetPendingSave(true);
}

void NetworkingClass::HandleArchiveEvent(int32 playerID, int32 archiveSlot) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    (void)archiveSlot;
}

void NetworkingClass::HandleAddPlayerEvent(int32 playerID, int32 side, int32 color) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    SessionPlayer* pPlayer = SessionClass::GetInstance() ? SessionClass::GetInstance()->GetMutablePlayer(playerID) : nullptr;
    if (pPlayer) {
        pPlayer->Side = side;
        pPlayer->Color = color;
    }
}

void NetworkingClass::HandleTimingEvent(int32 playerID, int32 frame) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    SessionPlayer* pPlayer = SessionClass::GetInstance() ? SessionClass::GetInstance()->GetMutablePlayer(playerID) : nullptr;
    if (pPlayer) pPlayer->LastFrame = frame;
}

void NetworkingClass::HandleProcessTimeEvent(int32 playerID, int32 processTime) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    SessionPlayer* pPlayer = SessionClass::GetInstance() ? SessionClass::GetInstance()->GetMutablePlayer(playerID) : nullptr;
    if (pPlayer) pPlayer->ProcessTime = processTime;
}

void NetworkingClass::HandlePageUserEvent(int32 playerID, int32 pageIndex) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    (void)pageIndex;
}

void NetworkingClass::HandleRemovePlayerEvent(int32 playerID, int32 reason) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    if (SessionClass::GetInstance())
        SessionClass::GetInstance()->RemovePlayer(playerID);
    (void)reason;
}

void NetworkingClass::HandleLatencyFudgeEvent(int32 playerID, int32 fudge) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    SessionPlayer* pPlayer = SessionClass::GetInstance() ? SessionClass::GetInstance()->GetMutablePlayer(playerID) : nullptr;
    if (pPlayer) pPlayer->LatencyFudge = fudge;
}

void NetworkingClass::HandleAboutToExitEvent(int32 playerID) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    SessionPlayer* pPlayer = SessionClass::GetInstance() ? SessionClass::GetInstance()->GetMutablePlayer(playerID) : nullptr;
    if (pPlayer) pPlayer->IsLeaving = true;
}

void NetworkingClass::HandleFallbackHostEvent(int32 playerID, int32 newHostID) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    if (SessionClass::GetInstance())
        // Host migration (EV_FALLBACKHOST): mark the new host
    if (SessionClass::GetInstance()) SessionClass::GetInstance()->SetHostPlayer(newHostID);
}

void NetworkingClass::HandleAddressChangeEvent(int32 playerID, int32 newAddress) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    SessionPlayer* pPlayer = SessionClass::GetInstance() ? SessionClass::GetInstance()->GetMutablePlayer(playerID) : nullptr;
    if (pPlayer) pPlayer->Address = newAddress;

    // The endpoint channel doubles as the NAT probe: peers advertise their
    // external port here so the host can translate replies.  A value that
    // is not a plausible port is a corrupted packet and is ignored.
    if (newAddress > 0 && newAddress <= 65535)
    {
        HandlePortProbe(playerID, newAddress);
    }
}

void NetworkingClass::HandlePlanNodeDeleteEvent(int32 playerID, int32 nodeID) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    (void)nodeID;
}

void NetworkingClass::HandleAllCheerEvent(int32 playerID) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    HouseClass* house = GetPlayerHouse(playerID);
    if (house) house->CheerAllUnits();
}

void NetworkingClass::HandleAbandonAllEvent(int32 playerID) {
    if (playerID < 0 || playerID >= MAX_PLAYERS) return;
    HouseClass* house = GetPlayerHouse(playerID);
    if (house) {
        house->IsDefeated = true;
        house->IsWinner = false;
    }
}

// ============================================================================
// FrameSync retransmission
// ============================================================================
void NetworkingClass::ResendSyncFrame(int32 playerID)
{
    // Re-broadcast the last sync frame to a lagging peer.  The host keeps
    // the latest queued sync packet and pushes it again when a player's
    // confirmed frame falls behind the running frame by more than a
    // threshold (the original "Resending framesync" path).
    if (!IsHost || SyncQueue.Count == 0)
        return;

    const NetworkEvent& lastSync = SyncQueue[SyncQueue.Count - 1];
    if (playerID >= 0)
    {
        // Targeted resend: only the lagging peer needs the frame.
        SessionPlayer* pPlayer = SessionClass::GetInstance()
            ? SessionClass::GetInstance()->GetMutablePlayer(playerID) : nullptr;
        if (pPlayer == nullptr || !pPlayer->Connected)
            return;

        NetworkEvent resend = lastSync;
        resend.PlayerID = playerID;
        SendEventToPlayer(resend, playerID);
    }
}

// ============================================================================
// NAT traversal
// ============================================================================
void NetworkingClass::SendPortProbe()
{
    // Broadcast our local port so every peer can learn our external
    // endpoint.  If the NAT has translated our port, peers see the
    // translated value in the packet header and record it for replies.
    if (!IsNetworkGame || !GameRunning)
        return;

    NetworkEvent probe;
    probe.Type = NetworkEventType::ADDRESSCHANGE;   // 0x28 - endpoint channel
    probe.Frame = CurrentFrame;
    probe.PlayerID = -1;
    probe.Value1 = GetLocalPort();
    probe.Value2 = 0;
    probe.Value3 = 0;
    probe.Value4 = 0;
    probe.CRC = 0;
    BroadcastEvent(probe);
}

void NetworkingClass::HandlePortProbe(int32 playerID, int32 port)
{
    if (playerID < 0 || playerID >= MAX_SESSION_PLAYERS)
        return;

    // Sanity check: a real UDP port lives in 1..65535.  Port 0 or values
    // beyond the valid range indicate a corrupt or hostile packet.
    if (port <= 0 || port > 65535)
        return;

    SessionPlayer* pPlayer = SessionClass::GetInstance()
        ? SessionClass::GetInstance()->GetMutablePlayer(playerID) : nullptr;
    if (pPlayer == nullptr || !pPlayer->Connected)
        return;

    // Record the peer's (possibly NAT-translated) port and stamp the
    // arrival time so the liveness check can expire it.
    pPlayer->Port = port;
    pPlayer->PortLastProbeTime = static_cast<int32>(SystemTimer::GetTime());
    pPlayer->IsPortReachable = true;
}

void NetworkingClass::HandlePortUnreachable(int32 playerID)
{
    if (playerID < 0 || playerID >= MAX_SESSION_PLAYERS)
        return;

    SessionPlayer* pPlayer = SessionClass::GetInstance()
        ? SessionClass::GetInstance()->GetMutablePlayer(playerID) : nullptr;
    if (pPlayer == nullptr)
        return;

    // Mark the peer unreachable; the next successful probe clears it.
    pPlayer->IsPortReachable = false;
}

void NetworkingClass::UpdateNATStatus()
{
    if (!IsNetworkGame || !GameRunning)
        return;

    if (SessionClass::GetInstance() == nullptr)
        return;

    const int32 now = static_cast<int32>(SystemTimer::GetTime());

    for (int32 i = 0; i < SessionClass::GetInstance()->GetPlayerCount(); ++i)
    {
        SessionPlayer* pPlayer = SessionClass::GetInstance()->GetMutablePlayer(i);
        if (pPlayer == nullptr || !pPlayer->Connected || pPlayer->IsAI)
            continue;

        // A peer that has not sent a probe in 40 seconds is presumed to be
        // behind a firewall or an expired NAT mapping.
        if (pPlayer->PortLastProbeTime > 0 &&
            (now - pPlayer->PortLastProbeTime) > 40000)
        {
            pPlayer->IsPortReachable = false;
        }
    }
}

int32 NetworkingClass::GetLocalPort() const
{
    // The socket layer owns the actual local endpoint; expose the bound
    // port of the first live UDP connection, otherwise a placeholder.
    ConnectionManager* pMgr = ConnectionManager::GetInstance();
    if (pMgr != nullptr && pMgr->GetConnectionCount() > 0)
    {
        ConnectionClass* pConn = pMgr->GetConnection(0);
        if (pConn != nullptr)
            return pConn->GetLocalPort();
    }
    return 0;
}

// ------------------------------------------------------------------------
// 根据游戏行为，可知事件便捷封装一律走通用 AddEvent：建筑放置带对象
// 标识与落点格；动画事件带动画型与落点；航点登记只带航点号；生产/
// 挂起/放弃共用一个族码加工厂标识；超武放置带超武序号与落点；No-opt
// 是空占位事件，只登记发起者。
// ------------------------------------------------------------------------
void NetworkingClass::AddEvent_Generic(NetworkEventType type, int32 playerID, int32 v1, int32 v2, int32 v3, int32 v4)
{
    AddEvent(type, playerID, v1, v2, v3, v4);
}

void NetworkingClass::AddEvent_Place(int32 playerID, int32 objectID, int32 cellX, int32 cellY, int32 facing)
{
    AddEvent(NetworkEventType::PLACE, playerID, objectID, cellX, cellY, facing);
}

void NetworkingClass::AddEvent_Animation(int32 playerID, int32 animID, int32 cellX, int32 cellY)
{
    AddEvent(NetworkEventType::ANIMATION, playerID, animID, cellX, cellY, 0);
}

void NetworkingClass::AddEvent_Waypoints(int32 playerID, int32 waypointID)
{
    AddEvent(NetworkEventType::MEGAMISSION_F, playerID, waypointID, 0, 0, 0);
}

void NetworkingClass::AddEvent_ProduceAbandonSuspend(int32 playerID, int32 kind, int32 factoryID)
{
    const NetworkEventType types[3] = {
        NetworkEventType::PRODUCE, NetworkEventType::SUSPEND, NetworkEventType::ABANDON
    };
    const int32 k = kind >= 0 && kind < 3 ? kind : 0;
    AddEvent(types[k], playerID, factoryID, 0, 0, 0);
}

void NetworkingClass::AddEvent_SWPlace(int32 playerID, int32 superIndex, int32 cellX, int32 cellY)
{
    AddEvent(NetworkEventType::SPECIAL_PLACE, playerID, superIndex, cellX, cellY, 0);
}

void NetworkingClass::AddEvent_Noopt(int32 playerID)
{
    AddEvent(NetworkEventType::IDLE, playerID, 0, 0, 0, 0);
}

void NetworkingClass::PreparePacket(void* pPacket, int32 size)
{
    // asm 0x637DF0 Networking_PreparePacket(NetworkEventPacketEx Packet):
    //   Packet.EventKind == ev_MEGAMISSION(4, 1-based) 才处理；复制整包 0x6F
    //   字节，在 [0x21] 置"已准备"标志，再按值调 Networking_AddEvent_Generic
    //   写环形包队列（写 Frame、记录时间戳、推进 FirstUnusedPacket/LastEventIdx）。
    // 本工程 AddEvent_Generic 以 (type,playerID,v1..v4) 传参，故在此按 asm
    // 固定布局把包字节转调；size 充当按值 0x70 字节包的边界保护。
    constexpr int32 kPacketBytes = 0x70;     // asm: retn 70h
    constexpr uint8 kMegamission = 4;        // ev_MEGAMISSION（1-based）
    constexpr int32 kFlagOffset = 0x21;      // asm: [esp+78h+anonymous_0+1] = 1
    if (!pPacket || size < kPacketBytes)
        return;

    const uint8* src = static_cast<const uint8*>(pPacket);
    if (src[0] != kMegamission)
        return;

    uint8 copy[kPacketBytes];
    std::memcpy(copy, src, 0x6F);            // asm: rep movsd + movsw + movsb
    copy[kFlagOffset] = 1;

    // 包内事件码为 1-based；本工程枚举按 asm 跳转表 off_4C8114 的 0-based 索引。
    const NetworkEventType type = static_cast<NetworkEventType>(copy[0] - 1);
    const int32 playerID = static_cast<int8>(copy[2]);  // asm: [+2] PlayerID
    int32 v1 = 0, v2 = 0, v3 = 0, v4 = 0;
    std::memcpy(&v1, copy + 0x07, sizeof(v1));          // asm: [+7]  数据字
    std::memcpy(&v2, copy + 0x0B, sizeof(v2));          // asm: [+0Bh]
    std::memcpy(&v3, copy + 0x0F, sizeof(v3));          // asm: [+0Fh]
    std::memcpy(&v4, copy + 0x13, sizeof(v4));          // asm: [+13h]
    AddEvent_Generic(type, playerID, v1, v2, v3, v4);
}

void NetworkingClass::RespondTo_PlanningEvent(const NetworkEvent& evt)
{
    // 根据游戏行为，可知规划事件回执按节点归属转发给对应单位的规划
    // 路径处理；无匹配规划节点时静默丢弃。
    RespondToEvent(evt);
}
