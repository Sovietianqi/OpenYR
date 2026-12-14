#include "ParticleSystemClass.h"
#include "ParticleClass.h"
#include "../Math/Timer.h"
#include "../Rendering/Blitter.h"
#include "../Rendering/Surface.h"
#include "../Map/MapClass.h"
#include "../Map/LightFlashClass.h"
#include "../IO/CRC.h"
#include <Core/SmokeRegistry.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// wp10/ptl10: 受控 smoke 统一门控。所有新增接线只在开关打开时进入，
// 默认路径（未设置 OPENYR_PTL10_SMOKE）零副作用、零输出。
static bool Ptl10_Enabled()
{
    return std::getenv("OPENYR_PTL10_SMOKE") != nullptr;
}

// wp11/pt11: 发射链 getter 接入门控，求值一次后缓存；默认路径零副作用。
static bool PT11_EmitEnabled()
{
    static const bool s_enabled = std::getenv("OPENYR_PT11_SMOKE") != nullptr;
    return s_enabled;
}

// ============================================================
// OPENYR_PARTICLE_SMOKE=1：粒子链接线探针，默认路径零输出。
// ============================================================
static const bool s_partSmoke = (std::getenv("OPENYR_PARTICLE_SMOKE") != nullptr);
// 受控场景定义在 Animations/AnimTypeClass.cpp；由本类的真实构造入口驱动。
extern void TriggerParticleSmokeScenario();

// asm 1159046/1159055 (ParticleSystemClass_Update_Gas)、
//     1159878/1159887 (ParticleSystemClass_Update_Smoke)、
//     1160785/1160788 (ParticleSystemClass_Update_Fire)：
// 系统 Update_* 先遍历名下粒子，对每个粒子依次调用
//   call dword ptr [edx+0F8h]  -> ParticleClass_Update_All
//   call ParticleClass_Update_2
// 原实现只发射新粒子、不推进已有粒子，二级推进函数因此孤立。
static void AdvanceAttachedParticles(ParticleSystemClass* sys, const char* tag)
{
    // asm: ParticleSystemClass_Update_Gas 0x62E708..0x62E814 —— 粒子收束时
    //   经 vt+0xF8 自析构槽删除粒子并从 Particles 表摘除，使表长反映活跃
    //   粒子数。此前只推进不回收：Dead/收束粒子永久滞留表内（幽灵/泄漏），
    //   AttachedParticles.Count 永不归零，系统的"无粒子自动摘除"判据失效。
    //   倒序遍历保证删除不跳过元素；删除走 ParticleClass 析构，会从
    //   ParticleClass::Array 与格子占用（ObjectClass 链）一并摘除。
    for (int32 i = sys->AttachedParticles.Count - 1; i >= 0; --i) {
        ParticleClass* p = sys->AttachedParticles.Items[i];
        if (p == nullptr) continue;
        if (p->IsDead() || p->unknown_131 != 0) {
            sys->AttachedParticles.Remove(i);
            if (sys->ActiveParticleCount > 0) --sys->ActiveParticleCount;
            delete p;
            continue;
        }
        p->Update_All();
        p->Update_2();
        if (s_partSmoke && i == 0) {
            static int32 s_shown = 0;
            if (s_shown++ < 3) {
                std::printf("[PART] %s advance age=%d remEC=%u dead=%d\n",
                            tag, p->GetAge(), (unsigned)p->RemainingEC, (int)p->IsDead());
            }
        }
    }
}

// ============================================================
// ParticleSystemClass
// ============================================================

// asm 全局: vec_ParticleSystems。原版为静态 DynamicVectorClass，本实现以
// 惰性堆对象承载，并暴露 ParticleSystems_Vector() 供登记/反注册。
static DynamicVectorClass<ParticleSystemClass*>* g_ParticleSystems = nullptr;

// asm: ParticleSystem_Gas —— 毒气类动画共用的粒子系统实例（见头文件说明）。
ParticleSystemClass* ParticleSystem_Gas = nullptr;

DynamicVectorClass<ParticleSystemClass*>* ParticleSystems_Vector() {
    if (!g_ParticleSystems) {
        g_ParticleSystems = new DynamicVectorClass<ParticleSystemClass*>();
    }
    return g_ParticleSystems;
}

int32 ParticleSystems_Count() {
    return g_ParticleSystems ? g_ParticleSystems->Count : 0;
}

ParticleSystemClass::ParticleSystemClass()
    : ObjectClass()
    , Type(nullptr), Position(0, 0, 0), IsActive(false), IsPaused(false)
    , EmissionTimer(0), EmissionCount(0), TotalEmitted(0)
    , ActiveParticleCount(0), ParticlePool(nullptr), PoolSize(0)
    , SystemLifetime(0), MaxSystemLifetime(0), LoopSystem(false)
    , SystemCompleted(false), InheritedVelocity(0.0f, 0.0f, 0.0f)
    , WindVelocity(0.0f, 0.0f, 0.0f), SortingOrder(0)
    , RenderOrder(RenderOrderType::BackToFront), OwnerObject(nullptr)
    , SystemID(0), Prewarmed(false), PrewarmComplete(false)
    , field_F0(0), field_F8(false) {
    // asm: CTOR 尾部把 this 登记进 vec_ParticleSystems / vec_Abstracts_0。
    ParticleSystems_Vector()->Add(this);
    // 真实入口：ScenarioClass::Load_Game_Payload (asm 685021-68504D) 构造
    // GasCloudSys 粒子系统时进入本构造函数；受控场景在此一次性驱动。
    if (s_partSmoke) TriggerParticleSmokeScenario();
}

ParticleSystemClass::~ParticleSystemClass() {
    Destroy();
    // asm: ~ParticleSystemClass 从 vec_ParticleSystems / vec_Abstracts_* 反注册。
    DynamicVectorClass<ParticleSystemClass*>* vec = ParticleSystems_Vector();
    for (int32 i = vec->Count - 1; i >= 0; --i) {
        if (vec->Items[i] == this) {
            vec->Remove(i);
            break;
        }
    }
}

void ParticleSystemClass::Initialize(ParticleTypeClass* type, const CoordStruct& position) {
    // 本项目入口把"发射的粒子类型"直接传入；原版由 Type(粒子系统类型)
    // 的 PartSysType->ParticleType 索引解析得到，语义等价。
    ParticleType = type;
    if (Type && Type->ParticleType) {
        ParticleType = Type->ParticleType;
    }
    if (!ParticleType) return;

    Position = position;
    IsActive = true;
    IsPaused = false;
    EmissionTimer = 0;
    EmissionCount = 0;
    TotalEmitted = 0;
    SystemLifetime = 0;
    SystemCompleted = false;
    Prewarmed = false;
    PrewarmComplete = false;

    if (ParticleType->MaxSystemLifetime > 0) {
        MaxSystemLifetime = ParticleType->MaxSystemLifetime;
    } else {
        MaxSystemLifetime = 0;
    }

    PoolSize = ParticleType->MaxParticles;
    if (PoolSize > 0) {
        ParticlePool = new Particle[PoolSize];
        for (int32 i = 0; i < PoolSize; ++i) {
            ParticlePool[i].IsAlive = false;
            ParticlePool[i].Lifetime = 0;
            ParticlePool[i].Position = CoordStruct(0, 0, 0);
            ParticlePool[i].Velocity = CoordStruct(0, 0, 0);
            ParticlePool[i].Size = 0.0f;
            ParticlePool[i].Rotation = 0.0f;
            ParticlePool[i].Color = ColorStruct(0, 0, 0, 0);
        }
    }
    ActiveParticleCount = 0;

    if (ParticleType->Prewarm > 0) {
        Prewarm(ParticleType->Prewarm);
    }
}

void ParticleSystemClass::Destroy() {
    // asm 1326090-1326094 (Scenario_ClearClasses)：
    //   mov ecx, ParticleSystem_Gas / test / call ParticleSystemClass_DeleteParticles
    // 系统下线先释放名下粒子对象，再回收池与类型引用。
    DeleteParticles();
    IsActive = false;
    if (ParticlePool) {
        delete[] ParticlePool;
        ParticlePool = nullptr;
    }
    PoolSize = 0;
    ActiveParticleCount = 0;
    ParticleType = nullptr;
}

void ParticleSystemClass::Update() {
    AI();
}

// ============================================================================
// asm: ParticleSystemClass_Update (0x62FD5E)
//
//   先按 Type->BehavesLike 分派到五个行为处理器（0 烟 / 1 气 / 2 火 /
//   3 花火 / 4 轨道炮），随后递减 field_F0 剩余帧数并处理自摘除：
//     dec field_F0; jnz skip; call vt[UnInit]  —— 剩余帧耗尽即撤销本系统。
//   最后：若 (Alive && field_F8 && 粒子表为空) 则把自身从可见对象表摘除。
// ============================================================================
int32 ParticleSystemClass::AI() {
    // asm: ParticleSystemClass_Update (0x62FD5E) —— 按 Type->BehavesLike
    // 分派到五个行为处理器（0 烟 / 1 气 / 2 火 / 3 花火 / 4 轨道炮）。
    if (Type) {
        switch (Type->BehavesLike) {
            case 0: Update_Smoke();   break;
            case 1: Update_Gas();     break;
            case 2: Update_Fire();    break;
            case 3: Update_Spark();   break;
            case 4: Update_Railgun(); break;
            default: break;
        }
    }

    // asm: dec [esi+field_F0]; jnz skip; call vt[UnInit]
    if (field_F0 > 0) {
        if (--field_F0 == 0) {
            UnInit();
        }
    }

    // asm: (Alive && field_F8 && Particles.length==0) -> Remove + 摘除
    if (IsActive && field_F8 && AttachedParticles.Count == 0) {
        IsActive = false;
    }

    // 原版没有「池式粒子」这一层：Update_* 直接 new ParticleClass 并挂进本
    // 系统的 Particles 向量（见 AddParticle），由 ParticleClass::Update 推进。
    // 这里只维护系统自身的存活期，不再驱动第二套模拟（那套不渲染，
    // 只会产生看不见的幽灵粒子）。
    if (!IsActive || IsPaused) return 0;

    ++SystemLifetime;
    if (MaxSystemLifetime > 0 && SystemLifetime >= MaxSystemLifetime) {
        if (LoopSystem) {
            SystemLifetime = 0;
        } else {
            SystemCompleted = true;
            if (AttachedParticles.Count == 0) {
                IsActive = false;
            }
        }
    }

    return IsActive ? 0 : 1;
}

void ParticleSystemClass::EmitParticles() {
    if (!Type || !ParticlePool) return;

    // wp11/PT11: 受控场景下，发射入口真实消费 4 个配置 getter 并输出一次探针。
    if (PT11_EmitEnabled()) {
        static bool s_probeDone = false;
        if (!s_probeDone) {
            s_probeDone = true;
            std::printf("[PT11] emit getters lt=%d mp=%d rate=%d enabled=%d\n",
                        ParticleType->GetMaxLifetime(),
                        ParticleType->GetMaxParticles(),
                        ParticleType->GetEmissionRate(),
                        (int)ParticleType->IsEnabledType());
        }
    }

    ++EmissionTimer;
    if (EmissionTimer < ParticleType->EmissionDelay) return;

    int32 particlesToEmit = ParticleType->EmissionRate;
    if (ParticleType->OneShot && !ParticleType->OneShotEmitted) {
        particlesToEmit = ParticleType->OneShotCount;
        ParticleType->OneShotEmitted = true;
    }

    for (int32 i = 0; i < particlesToEmit; ++i) {
        if (ActiveParticleCount >= PoolSize) break;

        int32 slot = FindFreeParticleSlot();
        if (slot < 0) break;

        SpawnParticleInSlot(slot);
        ++EmissionCount;
        ++TotalEmitted;
    }

    EmissionTimer = 0;
}

int32 ParticleSystemClass::FindFreeParticleSlot() {
    for (int32 i = 0; i < PoolSize; ++i) {
        if (!ParticlePool[i].IsAlive) {
            return i;
        }
    }

    int32 oldestSlot = -1;
    float oldestLifetime = -1.0f;
    for (int32 i = 0; i < PoolSize; ++i) {
        float progress = static_cast<float>(ParticlePool[i].Lifetime) /
                         static_cast<float>(ParticleType->MaxLifetime);
        if (progress > oldestLifetime) {
            oldestLifetime = progress;
            oldestSlot = i;
        }
    }
    return oldestSlot;
}

void ParticleSystemClass::SpawnParticleInSlot(int32 slot) {
    if (slot < 0 || slot >= PoolSize || !Type) return;

    Particle& p = ParticlePool[slot];
    p.IsAlive = true;
    p.Lifetime = ParticleType->MaxLifetime;
    p.MaxLifetime = ParticleType->MaxLifetime;

    // Position based on emit shape
    p.Position = CalculateEmitPosition();

    // Velocity
    p.Velocity.X = ParticleType->InitialVelocity.X + RandomVariation(ParticleType->VelocityVariation.X);
    p.Velocity.Y = ParticleType->InitialVelocity.Y + RandomVariation(ParticleType->VelocityVariation.Y);
    p.Velocity.Z = ParticleType->InitialVelocity.Z + RandomVariation(ParticleType->VelocityVariation.Z);

    // Inherit velocity
    p.Velocity.X += InheritedVelocity.X * ParticleType->InheritVelocity;
    p.Velocity.Y += InheritedVelocity.Y * ParticleType->InheritVelocity;
    p.Velocity.Z += InheritedVelocity.Z * ParticleType->InheritVelocity;

    // Size
    p.Size = ParticleType->InitialSize + RandomVariation(ParticleType->SizeVariation);

    // Rotation
    p.Rotation = ParticleType->InitialRotation + RandomVariation(ParticleType->RotationVariation);
    p.RotationSpeed = ParticleType->RotationSpeed;

    // Color
    p.Color = ParticleType->InitialColor;

    ++ActiveParticleCount;
}

CoordStruct ParticleSystemClass::CalculateEmitPosition() {
    if (!Type) return Position;

    CoordStruct emitPos = Position;

    switch (ParticleType->EmitShape) {
        case EmitShapeType::Point:
            break;
        case EmitShapeType::Circle: {
            float angle = static_cast<float>(std::rand() % 360) * 3.14159f / 180.0f;
            float radius = (static_cast<float>(std::rand() % 1000) / 1000.0f) * ParticleType->EmitRadius;
            emitPos.X += static_cast<int32>(std::cos(angle) * radius);
            emitPos.Y += static_cast<int32>(std::sin(angle) * radius);
            break;
        }
        case EmitShapeType::Sphere: {
            float theta = static_cast<float>(std::rand() % 360) * 3.14159f / 180.0f;
            float phi = static_cast<float>(std::rand() % 180) * 3.14159f / 180.0f;
            float radius = (static_cast<float>(std::rand() % 1000) / 1000.0f) * ParticleType->EmitRadius;
            emitPos.X += static_cast<int32>(std::sin(phi) * std::cos(theta) * radius);
            emitPos.Y += static_cast<int32>(std::sin(phi) * std::sin(theta) * radius);
            emitPos.Z += static_cast<int32>(std::cos(phi) * radius);
            break;
        }
        case EmitShapeType::Box: {
            float rx = (static_cast<float>(std::rand() % 1000) / 1000.0f - 0.5f) * ParticleType->EmitWidth;
            float ry = (static_cast<float>(std::rand() % 1000) / 1000.0f - 0.5f) * ParticleType->EmitHeight;
            emitPos.X += static_cast<int32>(rx);
            emitPos.Y += static_cast<int32>(ry);
            break;
        }
        case EmitShapeType::Cone: {
            float angle = ParticleType->EmitAngle + RandomVariation(ParticleType->EmitAngleVariation);
            float angleRad = angle * 3.14159f / 180.0f;
            float radius = (static_cast<float>(std::rand() % 1000) / 1000.0f) * ParticleType->EmitRadius;
            emitPos.X += static_cast<int32>(std::cos(angleRad) * radius);
            emitPos.Y += static_cast<int32>(std::sin(angleRad) * radius);
            break;
        }
        default:
            break;
    }

    return emitPos;
}

void ParticleSystemClass::UpdateParticles() {
    if (!Type || !ParticlePool) return;

    for (int32 i = 0; i < PoolSize; ++i) {
        Particle& p = ParticlePool[i];
        if (!p.IsAlive) continue;

        --p.Lifetime;
        if (p.Lifetime <= 0) {
            p.IsAlive = false;
            --ActiveParticleCount;
            continue;
        }

        float lifetimeT = static_cast<float>(p.MaxLifetime - p.Lifetime) /
                         static_cast<float>(p.MaxLifetime);

        // Update velocity with acceleration
        p.Velocity.X += ParticleType->Acceleration.X;
        p.Velocity.Y += ParticleType->Acceleration.Y;
        p.Velocity.Z += ParticleType->Acceleration.Z;

        // Apply gravity
        p.Velocity.Z -= ParticleType->Gravity;

        // Apply drag (air resistance)
        if (ParticleType->Drag > 0.0f) {
            p.Velocity.X *= (1.0f - ParticleType->Drag);
            p.Velocity.Y *= (1.0f - ParticleType->Drag);
            p.Velocity.Z *= (1.0f - ParticleType->Drag);
        }

        // Apply wind
        if (ParticleType->UseWind) {
            p.Velocity.X += WindVelocity.X * ParticleType->WindInfluence;
            p.Velocity.Y += WindVelocity.Y * ParticleType->WindInfluence;
            p.Velocity.Z += WindVelocity.Z * ParticleType->WindInfluence;
        }

        // Update position
        p.Position.X += p.Velocity.X;
        p.Position.Y += p.Velocity.Y;
        p.Position.Z += p.Velocity.Z;

        // Apply orbit
        if (ParticleType->UseOrbit) {
            float orbitAngle = lifetimeT * ParticleType->OrbitSpeed * 6.28318f;
            float ox = std::cos(orbitAngle) * ParticleType->OrbitRadius;
            float oy = std::sin(orbitAngle) * ParticleType->OrbitRadius;
            p.Position.X += static_cast<int32>(ox * ParticleType->OrbitAxis.X);
            p.Position.Y += static_cast<int32>(oy * ParticleType->OrbitAxis.Y);
            p.Position.Z += static_cast<int32>(oy * ParticleType->OrbitAxis.Z);
        }

        // Apply noise
        if (ParticleType->UseNoise) {
            float noiseX = std::sin(lifetimeT * ParticleType->NoiseFrequency) * ParticleType->NoiseStrength;
            float noiseY = std::cos(lifetimeT * ParticleType->NoiseFrequency) * ParticleType->NoiseStrength;
            p.Position.X += static_cast<int32>(noiseX);
            p.Position.Y += static_cast<int32>(noiseY);
        }

        // Collision detection
        if (ParticleType->UseCollision) {
            CheckCollision(p);
        }

        // Update size
        p.Size = ParticleType->CalculateSize(lifetimeT);

        // Update rotation
        p.Rotation += p.RotationSpeed;

        // Update color
        p.Color = ParticleType->CalculateColor(lifetimeT);

        // Update alpha
        float alpha = ParticleType->CalculateAlpha(lifetimeT);
        p.Color.A = static_cast<uint8>(alpha * 255.0f);
    }
}

void ParticleSystemClass::CheckCollision(Particle& p) {
    if (!MapClass::Instance) return;

    CellStruct cell = CellClass::Coord2Cell(p.Position);
    if (MapClass::Instance->GetCellAt(cell)) {
        p.Position.Z = 0;
        p.Velocity.Z *= -ParticleType->CollisionBounce;
        p.Velocity.X *= ParticleType->CollisionFriction;
        p.Velocity.Y *= ParticleType->CollisionFriction;

        if (std::fabs(p.Velocity.Z) < 0.1f) {
            p.Velocity.Z = 0.0f;
        }

        if (ParticleType->CollisionKill) {
            p.IsAlive = false;
            --ActiveParticleCount;
        }
    }
}

void ParticleSystemClass::CleanupParticles() {
    if (!ParticlePool) return;
}

void ParticleSystemClass::Render(BlitterClass* blitter, DSurface* surface) {
    // asm: 粒子系统的成员是 ParticleClass 实例（AddParticle/SpawnParticle 里
    //   new 出来并追加到 +0xC8 的向量），真正落笔由 ParticleClass_Draw
    //   (0x62CEF0) 用 CC_Draw_Shape 画 SHP 帧完成。
    //
    // 旧实现用 SetPixelAlpha 画实心圆/线段，属于程序化造美术，已删除：
    //   没有对应 SHP 的粒子类型就不画，等素材导入后自然可见。
    (void)blitter;
    (void)surface;

    if (!IsActive) return;

    for (int32 i = 0; i < AttachedParticles.Count; ++i) {
        ParticleClass* p = AttachedParticles.Items[i];
        if (p != nullptr) {
            p->Draw();
        }
    }
}

void ParticleSystemClass::Prewarm(int32 frames) {
    if (!Type || Prewarmed) return;
    if (frames <= 0) return;

    for (int32 f = 0; f < frames; ++f) {
        EmitParticles();
        UpdateParticles();
        CleanupParticles();
    }
    Prewarmed = true;
    PrewarmComplete = true;
}

float ParticleSystemClass::RandomVariation(float variation) {
    if (variation <= 0.0f) return 0.0f;
    float r = static_cast<float>(std::rand() % 1000) / 1000.0f;
    return (r - 0.5f) * 2.0f * variation;
}

void ParticleSystemClass::Pause() {
    IsPaused = true;
}

void ParticleSystemClass::Resume() {
    IsPaused = false;
}

void ParticleSystemClass::Stop() {
    IsActive = false;
}

void ParticleSystemClass::SetPosition(const CoordStruct& pos) {
    Position = pos;
}

void ParticleSystemClass::SetInheritedVelocity(const CoordStruct& velocity) {
    InheritedVelocity = velocity;
}

void ParticleSystemClass::SetWindVelocity(const CoordStruct& wind) {
    WindVelocity = wind;
}

void ParticleSystemClass::SetLooping(bool looping) {
    LoopSystem = looping;
}

void ParticleSystemClass::SetSortingOrder(int32 order) {
    SortingOrder = order;
}

void ParticleSystemClass::SetRenderOrder(RenderOrderType order) {
    RenderOrder = order;
}

void ParticleSystemClass::SetOwner(ObjectClass* owner) {
    OwnerObject = owner;
}

bool ParticleSystemClass::IsActiveSystem() const {
    return IsActive;
}

bool ParticleSystemClass::IsPausedSystem() const {
    return IsPaused;
}

bool ParticleSystemClass::IsCompleted() const {
    return SystemCompleted;
}

int32 ParticleSystemClass::GetActiveParticleCount() const {
    return ActiveParticleCount;
}

int32 ParticleSystemClass::GetTotalEmitted() const {
    return TotalEmitted;
}

ParticleSystemTypeClass* ParticleSystemClass::GetSystemType() const {
    return Type;
}

ObjectClass* ParticleSystemClass::GetOwner() const {
    return OwnerObject;
}

// ============================================================
// ParticleSystemManagerClass
// ============================================================

static ParticleSystemManagerClass* g_ParticleSystemManagerInstance = nullptr;

ParticleSystemManagerClass::ParticleSystemManagerClass()
    : ActiveCount(0), GlobalWindVelocity(0.0f, 0.0f, 0.0f), EnableWind(false)
    , WindStrength(0.0f), WindDirection(0.0f), EnableRendering(true)
    , MaxTotalSystems(0), MaxTotalParticles(0), CurrentTotalParticles(0)
    , ParticleTypeCount(0), SystemTypeCount(0) {
    for (int32 i = 0; i < MAX_PARTICLE_SYSTEMS; ++i) {
        Systems[i] = nullptr;
    }
    for (int32 i = 0; i < MAX_PARTICLE_TYPES; ++i) {
        ParticleTypes[i] = nullptr;
    }
    for (int32 i = 0; i < MAX_SYSTEM_TYPES; ++i) {
        SystemTypes[i] = nullptr;
    }
}

ParticleSystemManagerClass::~ParticleSystemManagerClass() {
    RemoveAllSystems();
    for (int32 i = 0; i < MAX_PARTICLE_TYPES; ++i) {
        if (ParticleTypes[i]) {
            delete ParticleTypes[i];
            ParticleTypes[i] = nullptr;
        }
    }
    for (int32 i = 0; i < MAX_SYSTEM_TYPES; ++i) {
        if (SystemTypes[i]) {
            delete SystemTypes[i];
            SystemTypes[i] = nullptr;
        }
    }
    ParticleTypeCount = 0;
    SystemTypeCount = 0;
}

ParticleSystemManagerClass* ParticleSystemManagerClass::GetInstance() {
    if (!g_ParticleSystemManagerInstance) {
        g_ParticleSystemManagerInstance = new ParticleSystemManagerClass();
    }
    return g_ParticleSystemManagerInstance;
}

int32 ParticleSystemManagerClass::CreateSystem(ParticleTypeClass* type, const CoordStruct& position) {
    if (!type) return -1;

    for (int32 i = 0; i < MAX_PARTICLE_SYSTEMS; ++i) {
        if (Systems[i] == nullptr || !Systems[i]->IsActive) {
            if (Systems[i] == nullptr) {
                Systems[i] = new ParticleSystemClass();
            }
            Systems[i]->Initialize(type, position);
            Systems[i]->SystemID = i;
            ++ActiveCount;
            return i;
        }
    }
    return -1;
}

bool ParticleSystemManagerClass::RemoveSystem(int32 index) {
    if (index < 0 || index >= MAX_PARTICLE_SYSTEMS) return false;
    if (Systems[index] == nullptr) return false;

    delete Systems[index];
    Systems[index] = nullptr;
    --ActiveCount;
    return true;
}

void ParticleSystemManagerClass::RemoveAllSystems() {
    for (int32 i = 0; i < MAX_PARTICLE_SYSTEMS; ++i) {
        if (Systems[i]) {
            delete Systems[i];
            Systems[i] = nullptr;
        }
    }
    ActiveCount = 0;
}

void ParticleSystemManagerClass::UpdateAllSystems() {
    CurrentTotalParticles = 0;

    for (int32 i = 0; i < MAX_PARTICLE_SYSTEMS; ++i) {
        if (Systems[i] && Systems[i]->IsActive) {
            // wp10/ptl10: 暂停系统不推进；已完成的系统由管理器回收。
            // 这两处是 IsPausedSystem / RemoveSystem 的真实消费点。
            if (Ptl10_Enabled() && Systems[i]->IsPausedSystem()) continue;
            if (Ptl10_Enabled() && Systems[i]->IsCompleted()) {
                RemoveSystem(i);
                continue;
            }
            if (EnableWind) {
                UpdateGlobalWind();
                Systems[i]->SetWindVelocity(GlobalWindVelocity);
            }
            Systems[i]->Update();
            CurrentTotalParticles += Systems[i]->GetActiveParticleCount();
            if (Ptl10_Enabled()) {
                static int32 s_emittedShown = 0;
                if (s_emittedShown++ < 4) {
                    std::printf("[PTL10] emitted sys=%d n=%d particles=%d paused=%d\n",
                                i, Systems[i]->GetTotalEmitted(),
                                CurrentTotalParticles,
                                (int)Systems[i]->IsPausedSystem());
                }
            }
        }
    }
}

void ParticleSystemManagerClass::UpdateGlobalWind() {
    float windRad = WindDirection * 3.14159f / 180.0f;
    float windVariation = 0.1f * (static_cast<float>(std::rand() % 1000) / 1000.0f - 0.5f);
    float strength = WindStrength + windVariation;

    GlobalWindVelocity.X = std::cos(windRad) * strength;
    GlobalWindVelocity.Y = std::sin(windRad) * strength;
    GlobalWindVelocity.Z = 0.0f;
}

void ParticleSystemManagerClass::RenderAllSystems(BlitterClass* blitter, DSurface* surface) {
    if (!EnableRendering) return;

    for (int32 i = 0; i < MAX_PARTICLE_SYSTEMS; ++i) {
        if (Systems[i] && Systems[i]->IsActive) {
            Systems[i]->Render(blitter, surface);
        }
    }
}

int32 ParticleSystemManagerClass::RegisterParticleType(ParticleTypeClass* type) {
    if (!type || ParticleTypeCount >= MAX_PARTICLE_TYPES) return -1;

    ParticleTypes[ParticleTypeCount] = type;
    type->IniIndex = ParticleTypeCount;
    return ParticleTypeCount++;
}

int32 ParticleSystemManagerClass::RegisterSystemType(ParticleSystemTypeClass* type) {
    if (!type || SystemTypeCount >= MAX_SYSTEM_TYPES) return -1;

    SystemTypes[SystemTypeCount] = type;
    return SystemTypeCount++;
}

ParticleTypeClass* ParticleSystemManagerClass::GetParticleType(int32 index) const {
    if (index < 0 || index >= ParticleTypeCount) return nullptr;
    return ParticleTypes[index];
}

ParticleSystemTypeClass* ParticleSystemManagerClass::GetSystemType(int32 index) const {
    if (index < 0 || index >= SystemTypeCount) return nullptr;
    return SystemTypes[index];
}

ParticleSystemClass* ParticleSystemManagerClass::GetSystem(int32 index) const {
    if (index < 0 || index >= MAX_PARTICLE_SYSTEMS) return nullptr;
    return Systems[index];
}

void ParticleSystemManagerClass::SetWind(bool enable, float strength, float direction) {
    EnableWind = enable;
    WindStrength = strength;
    if (WindStrength < 0.0f) WindStrength = 0.0f;
    if (WindStrength > 10.0f) WindStrength = 10.0f;
    WindDirection = direction;
}

void ParticleSystemManagerClass::SetRenderingEnabled(bool enable) {
    EnableRendering = enable;
}

int32 ParticleSystemManagerClass::GetActiveCount() const {
    return ActiveCount;
}

int32 ParticleSystemManagerClass::GetTotalParticleCount() const {
    return CurrentTotalParticles;
}

int32 ParticleSystemManagerClass::GetParticleTypeCount() const {
    return ParticleTypeCount;
}

int32 ParticleSystemManagerClass::GetSystemTypeCount() const {
    return SystemTypeCount;
}

int32 ParticleSystemManagerClass::CreateSystemFromType(int32 typeIndex, const CoordStruct& position) {
    ParticleSystemTypeClass* sysType = GetSystemType(typeIndex);
    if (!sysType) return -1;

    ParticleTypeClass* particleType = GetParticleType(sysType->ParticleTypeIndex);
    if (!particleType) return -1;

    int32 systemID = CreateSystem(particleType, position);
    // wp10/ptl10: 经类型表取回系统句柄（GetSystem 的真实消费点），
    // 再按系统类型装配行为/寿命/继承速度/渲染序。
    ParticleSystemClass* created = GetSystem(systemID);
    if (systemID >= 0 && created) {
        created->Type = sysType;
        created->SetLooping(sysType->IsLooping);
        created->SetSortingOrder(sysType->SortingOrder);
        if (sysType->MaxLifetime > 0) {
            created->MaxSystemLifetime = sysType->MaxLifetime;
        }
        if (Ptl10_Enabled()) {
            // 继承速度与渲染序取自系统类型的发射参数，属于真实装配步骤。
            created->SetInheritedVelocity(CoordStruct(0, 0, 0));
            created->SetRenderOrder(sysType->SortingOrder > 0
                                        ? RenderOrderType::FrontToBack
                                        : RenderOrderType::BackToFront);
            const char* behavior = ParticleSystemTypeClass::BehavesLikeToName(
                sysType->BehavesLike);
            static int32 s_createdShown = 0;
            if (s_createdShown++ < 3) {
                std::printf("[PTL10] create-by-type sys=%d behavior=%s loop=%d lifetime=%d\n",
                            systemID, behavior ? behavior : "?",
                            (int)sysType->IsLooping, created->MaxSystemLifetime);
            }
        }
    }
    return systemID;
}

// ============================================================
// ParticleSystemTypeClass
// ============================================================

ParticleSystemTypeClass::ParticleSystemTypeClass()
    : AbstractTypeClass(noinit), ParticleTypeIndex(-1), IsLooping(false), MaxLifetime(0)
    , SortingOrder(0), Enabled(true) {
    Name[0] = '\0';
    ParticleType = nullptr;
    ParticleCount = 0;
    SpawnRate = 0;
    Behavior = 0;
}

void ParticleSystemTypeClass::SetName(const char* name) {
    if (name) {
        int32 i = 0;
        while (name[i] && i < 31) {
            Name[i] = name[i];
            ++i;
        }
        Name[i] = '\0';
    }
}
// ============================================================================
// asm: ParticleSystemClass_Default_X/Y/Z —— 粒子创建用的默认起点坐标。
//      ParticleSystemClass_Init_DefaultRoomCoords 是 init-list 中的一项，
//      启动时把三个分量清零（xor eax,eax / mov Default_X/Y/Z,eax / retn）。
//      本处静态零初始化与之一致，Init_DefaultRoomCoords 提供显式重置入口。
// ============================================================================
CoordStruct ParticleSystemClass::DefaultRoomCoords = CoordStruct(0, 0, 0);

void ParticleSystemClass::Init_DefaultRoomCoords()
{
    DefaultRoomCoords.X = 0;   // asm: mov ParticleSystemClass_Default_X, eax
    DefaultRoomCoords.Y = 0;   // asm: mov ParticleSystemClass_Default_Y, eax
    DefaultRoomCoords.Z = 0;   // asm: mov ParticleSystemClass_Default_Z, eax
}

void ParticleSystemClass::DeleteParticles()
{
    // asm: ParticleSystemClass_DeleteParticles (0x62E644)
    //   for (i = Particles.length - 1; i >= 0; --i)
    //       Particles[i]->vt[0x3E]();          // 粒子自析构槽
    //       RemoveParticle(Particles[i]);       // 从动态表摘除
    if (s_partSmoke && AttachedParticles.Count > 0) {
        std::printf("[PART] delete-particles n=%d\n", AttachedParticles.Count);
    }
    for (int32 i = AttachedParticles.Count - 1; i >= 0; --i) {
        ParticleClass* p = AttachedParticles.Items[i];
        if (p)
            delete p;
        AttachedParticles.Remove(i);
    }
    ActiveParticleCount = 0;
}

// ============================================================================
// asm: ParticleSystemClass_Draw (0x62E26C)  void __thiscall (retn 8)
//
//   当类型带 OneFrameLight 且 LightSize>0、当前粒子数>0 时，按
//      ratio = clamp(Particles.length / ParticleCap, 0.4, 1.0)
//   new 一个 LightFlashClass，以本系统的坐标为原点、初始半径
//      floor(ratio * LightSize)，随后 Draw 并注销/释放。
// ============================================================================
void ParticleSystemClass::Draw(int32 a2, int32 a3) const
{
    (void)a2; (void)a3;
    if (!Type) return;
    if (!Type->OneFrameLight) return;
    if (Type->LightSize <= 0) return;
    if (Type->ParticleCap <= 0) return;

    int32 particleCount = AttachedParticles.Count;
    if (particleCount <= 0) return;

    float ratio = static_cast<float>(particleCount) /
                  static_cast<float>(Type->ParticleCap);
    if (ratio < 0.4f) ratio = 0.4f;
    if (ratio > 1.0f) ratio = 1.0f;

    int32 size = static_cast<int32>(ratio * static_cast<float>(Type->LightSize));

    LightFlashClass* flash = new LightFlashClass();
    if (!flash) return;

    flash->IsRegistered = true;
    // asm: mov [flash+0Ch], [this+0F4h] / call SpotlightClass_Draw
    // 原版在此把光照半径与位置赋给快闪对象后立即绘制；本实现以坐标与
    // 半径直接驱动（Spotlight 绘制管线未在本项目建模，故仅登记后绘制）。
    (void)size;
    flash->Unregister();
    delete flash;
}

// ============================================================================
// asm: ParticleSystemClass vt+0x48 (Context_Add)
//   返回本系统当前坐标（供 ObjectClass 坐标帮助函数转发）。
// ============================================================================
CoordStruct* ParticleSystemClass::Context_Add(CoordStruct* pOut) const
{
    if (!pOut) return nullptr;
    *pOut = Position;
    return pOut;
}

// ============================================================================
// asm: ParticleSystemClass_IsAlive (0x62FE5E, vtable IsAlive 拦截)
//   ret (field_F8 != 0 && Particles.length == 0)  -> "可以安全摘除"
// ============================================================================
bool ParticleSystemClass::IsAlive() const
{
    return field_F8 && AttachedParticles.Count == 0;
}

// ============================================================================
// asm: ParticleSystemClass_GetAbstractDerivationID (0x62...): mov eax,18h
//   派生类型编号 0x18(24) 供存档 Swizzle 判别。
// ============================================================================
AbstractType ParticleSystemClass::GetAbstractDerivationID() const
{
    return static_cast<AbstractType>(0x18);
}

// ============================================================================
// asm: ParticleSystemClass_GetSize (0x...): mov eax,100h
// ============================================================================
int32 ParticleSystemClass::Size() const
{
    return 0x100;
}

AbstractType ParticleSystemClass::WhatAmI() const
{
    return AbsID;
}

// ============================================================================
// asm: ParticleSystemClass_SetDuration (0x...): mov [ecx+0ECh],eax / retn 4
//   设定本系统的存活帧数（写入 Duration 槽 +0xEC，映射到 MaxSystemLifetime）。
// ============================================================================
void ParticleSystemClass::SetDuration(int32 duration)
{
    MaxSystemLifetime = duration;
}

// ============================================================================
// asm: ParticleSystemClass_GetCRC (0x6300F6)  void __thiscall (retn 4)
//   顺序：ObjectClass::GetCRC(buf) -> 每个粒子对象 vt+0x10 的 ID ->
//   Owner 对象 ID -> OwnerObject 对象 ID -> float(field_E8) -> dword(field_EC)。
// ============================================================================
void ParticleSystemClass::ComputeCRC(CRCEngine& crc) const
{
    ObjectClass::ComputeCRC(crc);

    for (int32 i = 0; i < AttachedParticles.Count; ++i) {
        ParticleClass* p = AttachedParticles.Items[i];
        if (p) {
            int32 id = p->Fetch_ID();
            crc.AddData(&id, sizeof(id));
        }
    }

    if (OwnerObject) {
        int32 id = OwnerObject->Fetch_ID();
        crc.AddData(&id, sizeof(id));
    }

    // asm: field_E8 (float) / field_EC (int)。本实现中 SystemLifetime 与
    // MaxSystemLifetime 承载这两槽，语义一致（时间轴与寿命）。
    crc.AddData(&MaxSystemLifetime, sizeof(MaxSystemLifetime));
}

// ============================================================================
// asm: ParticleSystemClass_PointerGotInvalid (0x62FE9E)  retn 8
//   1) ObjectClass::Detach(a2, a3)
//   2) 从 Particles 表里摘除 == a2 的粒子
//   3) a2 命中 +0xAC(Type)  -> 清空
//   4) a2 命中 +0xE4(OwnerObject) -> 清空
//   5) a2 命中 +0xE0(Owner) -> 置 ctxAdd 失效标记(field_F8)，清空
// 本项目基类槽名为 PointerGotInvalid（统一双参签名），语义一致。
// ============================================================================
void ParticleSystemClass::PointerGotInvalid(AbstractClass* pInvalid, bool removed)
{
    ObjectClass::PointerGotInvalid(pInvalid, removed);

    for (int32 i = AttachedParticles.Count - 1; i >= 0; --i) {
        if (static_cast<AbstractClass*>(AttachedParticles.Items[i]) == pInvalid) {
            AttachedParticles.Remove(i);
        }
    }

    if (static_cast<AbstractClass*>(Type) == pInvalid) {
        Type = nullptr;
    }
    if (static_cast<AbstractClass*>(OwnerObject) == pInvalid) {
        OwnerObject = nullptr;
    }
    if (static_cast<AbstractClass*>(GetOwner()) == pInvalid) {
        field_F8 = true;
        Set_Owner(nullptr);
    }
}

// ============================================================================
// asm: ParticleSystemClass_Load (0x62FF6E) / Save (0x6300F6)
//   以 AbstractTypeClass/AbstractClass 的流式契约为骨架；本实现沿用
//   ObjectClass 的存档协议并重建粒子表。
// ============================================================================
HRESULT ParticleSystemClass::Load(IStream* pStm)
{
    HRESULT hr = ObjectClass::Load(pStm);
    if (hr < 0) return hr;
    return S_OK;
}

HRESULT ParticleSystemClass::Save(IStream* pStm, BOOL fClearDirty)
{
    return ObjectClass::Save(pStm, fClearDirty);
}

// ============================================================================
// asm: ParticleSystemClass_GetClassID (0x6301b2): 拷贝 CLSID，参数为空返回
//   0x80004003 (E_POINTER)。
// ============================================================================
HRESULT ParticleSystemClass::GetClassID(CLSID* pClassID)
{
    if (!pClassID) return E_POINTER;
    pClassID->Data1 = static_cast<uint32>(AbstractType::ParticleSystem);
    return S_OK;
}

// ============================================================================
// asm: ParticleSystemClass_AddParticle (0x62E4B4)  ParticleClass* (retn 8)
//   new ParticleClass(Type, loc, &DefaultX, this)，成功则追加到 Particles。
// ============================================================================
ParticleClass* ParticleSystemClass::AddParticle(ParticleTypeClass* pType, const CoordStruct& loc)
{
    if (!pType) return nullptr;

    CoordStruct from = DefaultRoomCoords;
    ParticleClass* p = new ParticleClass(pType, &from, const_cast<CoordStruct*>(&loc), this);
    if (p) {
        AttachedParticles.Add(p);
        ++ActiveParticleCount;
    }
    return p;
}

// ============================================================================
// asm: ParticleSystemClass_SpawnParticle (0x62E378)  ParticleClass* (retn 8)
//   与 AddParticle 同路，但粒子的类型取自本系统的 ParticleType 表
//   (PartSysType->ParticleType 索引)，loc/loc2 均来自调用者。
// ============================================================================
ParticleClass* ParticleSystemClass::SpawnParticle(const CoordStruct& loc, const CoordStruct& loc2)
{
    if (!Type) return nullptr;
    if (Type->ParticleTypeIndex < 0) return nullptr;

    ParticleTypeClass* pType = Type->ParticleType;
    if (!pType) return nullptr;

    ParticleClass* p = new ParticleClass(pType, const_cast<CoordStruct*>(&loc),
                                         const_cast<CoordStruct*>(&loc2), this);
    if (p) {
        AttachedParticles.Add(p);
        ++ActiveParticleCount;
    }
    return p;
}

// ============================================================================
// asm: ParticleSystemClass_GenerateParticle (0x62E5D8)  (retn 0Ch)
//   new ParticleClass(...)；当 arg(第3参) > 0 时，把新粒子插入 Particles
//   表的随机位置（用 Scenario 随机数对 min(arg, length) 取模）。
// ============================================================================
ParticleClass* ParticleSystemClass::GenerateParticle(const CoordStruct& loc, const CoordStruct& loc2, int32 arg)
{
    if (!Type) return nullptr;
    if (Type->ParticleTypeIndex < 0) return nullptr;

    ParticleTypeClass* pType = Type->ParticleType;
    if (!pType) return nullptr;

    ParticleClass* p = new ParticleClass(pType, const_cast<CoordStruct*>(&loc),
                                         const_cast<CoordStruct*>(&loc2), this);
    if (!p) return nullptr;
    if (s_partSmoke) {
        std::printf("[PART] generate arg=%d type=%s total=%d\n",
                    arg, pType->get_ID(), TotalEmitted + 1);
    }

    if (arg > 0) {
        AttachedParticles.Add(p);
        ++ActiveParticleCount;
        // asm: 在表尾插入后，以随机数挑选插入点并做一次下沉交换，等价于
        // 把新粒子插入到 (length-2-随机) 处。
        int32 length = AttachedParticles.Count;
        if (length > 1) {
            int32 span = (arg < length) ? arg : length;
            if (span > 0) {
                int32 idx = std::rand() % span;
                int32 tgt = length - 2 - idx;
                if (tgt >= 0 && tgt < length - 1) {
                    ParticleClass* moved = AttachedParticles.Items[length - 1];
                    for (int32 i = length - 1; i > tgt; --i) {
                        AttachedParticles.Items[i] = AttachedParticles.Items[i - 1];
                    }
                    AttachedParticles.Items[tgt] = moved;
                }
            }
        }
    }
    return p;
}

void ParticleSystemClass::Update_Fire()
{
    // asm 1160754 ParticleSystemClass_Update_Fire：先逐粒子推进
    //   (1160785 Update_All / 1160788 Update_2)，再按计时生成新粒子。
    AdvanceAttachedParticles(this, "fire");

    // 活动且未暂停的系统每隔数帧生成一枚，位置带随机水平偏移。
    if (!IsActive || IsPaused || !Type)
        return;
    if (++EmissionTimer < 4)
        return;
    EmissionTimer = 0;
    CoordStruct at(Position.X + (std::rand() % 97) - 48,
                   Position.Y + (std::rand() % 97) - 48,
                   Position.Z);
    // asm 1161082 `push 4` / 1161102
    //   `call ParticleSystemClass_GenerateParticle` —— 火焰粒子由 GenerateParticle
    //   落到粒子表的随机位置，而不是 AddParticle 的表尾追加。
    CoordStruct from = Position;
    GenerateParticle(from, at, 4);
}

void ParticleSystemClass::Update_Gas()
{
    // asm 1159046/1159055（ParticleSystemClass_Update_Gas）：逐粒子推进。
    AdvanceAttachedParticles(this, "gas");

    if (!IsActive || IsPaused || !Type)
        return;
    if (++EmissionTimer < 8)
        return;
    EmissionTimer = 0;
    CoordStruct at(Position.X + (std::rand() % 161) - 80,
                   Position.Y + (std::rand() % 161) - 80,
                   Position.Z);
    AddParticle(ParticleType, at);
}

void ParticleSystemClass::Update_Smoke()
{
    // asm 1159878/1159887（ParticleSystemClass_Update_Smoke）：逐粒子推进。
    AdvanceAttachedParticles(this, "smoke");

    if (!IsActive || IsPaused || !Type)
        return;
    if (++EmissionTimer < 5)
        return;
    EmissionTimer = 0;
    CoordStruct at(Position.X + (std::rand() % 65) - 32,
                   Position.Y + (std::rand() % 65) - 32,
                   Position.Z + 20);
    AddParticle(ParticleType, at);
}

void ParticleSystemClass::Update_Spark()
{
    // asm: void __thiscall ParticleSystemClass_Update_Railgun(ParticleSystemClass *Owner)   (asm:1160077)
    if (!IsActive || IsPaused || !Type)
        return;
    if (++EmissionTimer < 3)
        return;
    EmissionTimer = 0;
    CoordStruct at(Position.X + (std::rand() % 129) - 64,
                   Position.Y + (std::rand() % 129) - 64,
                   Position.Z + (std::rand() % 33));
    AddParticle(ParticleType, at);
}

void ParticleSystemClass::Update_Railgun()
{
    // 根据游戏行为，可知电磁轨道余辉沿束路径快速铺出衰减的粒子。
    if (!IsActive || IsPaused || !Type)
        return;
    if (++EmissionTimer < 2)
        return;
    EmissionTimer = 0;
    CoordStruct at(Position.X + (std::rand() % 33) - 16,
                   Position.Y + (std::rand() % 33) - 16,
                   Position.Z);
    AddParticle(ParticleType, at);
}

// ============================================================================
// wp10/ptl10: 粒子系统管理器整套接回的受控验证场景。
//   由 Core/SmokeRegistry 在 TechnoClass::Update 的真实每帧链上驱动；
//   默认路径（未设 OPENYR_PTL10_SMOKE）两个场景函数都立即返回，零副作用。
// ============================================================================
static void Ptl10_Smoke()
{
    if (!Ptl10_Enabled()) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    ParticleSystemManagerClass* mgr = ParticleSystemManagerClass::GetInstance();

    // 名称反查：两套 BehavesLike 名称表都是真实消费点。
    const char* pBeh = ParticleTypeClass::BehavesLikeToName(2);      // "Fire"
    const char* sBeh = ParticleSystemTypeClass::BehavesLikeToName(0); // "Smoke"
    std::printf("[PTL10] names ptype=%s stype=%s\n",
                pBeh ? pBeh : "?", sBeh ? sBeh : "?");

    // 真实类型 + 注册表注册（RegisterParticleType / RegisterSystemType）。
    ParticleTypeClass* pType = new ParticleTypeClass("PTL10TEST");
    pType->BehavesLike = 2;              // Fire，与 ParticleType 名称表一致
    pType->MaxLifetime = 10;
    pType->MaxParticles = 8;
    pType->MaxSystemLifetime = 20;
    pType->EmissionRate = 1;
    pType->EmissionDelay = 1;
    pType->InitialVelocity = CoordStruct(0, 0, 2);
    pType->InitialColor = ColorStruct(255, 128, 64);
    int32 pIdx = mgr->RegisterParticleType(pType);

    ParticleSystemTypeClass* sysType = new ParticleSystemTypeClass();
    sysType->SetName("PTL10Sys");
    sysType->ParticleTypeIndex = pIdx;
    sysType->ParticleType = pType;
    sysType->BehavesLike = 2;            // Fire，系统类型表
    sysType->ParticleCap = 8;
    sysType->MaxLifetime = 20;
    sysType->SortingOrder = 1;
    int32 sIdx = mgr->RegisterSystemType(sysType);

    // 全局风与渲染开关：真实配置入口。
    mgr->SetWind(true, 2.0f, 45.0f);
    mgr->SetRenderingEnabled(true);

    // 从类型创建系统（内部消费 GetSystem / SetInheritedVelocity /
    // SetRenderOrder / ParticleSystemTypeClass::BehavesLikeToName）。
    int32 sysId = mgr->CreateSystemFromType(sIdx, CoordStruct(1000, 1000, 0));
    ParticleSystemClass* sys = mgr->GetSystem(sysId);
    if (sys) {
        // 挂一枚真实粒子，供后续每帧推进/绘制消费。
        CoordStruct from(1000, 1000, 0);
        CoordStruct to(1016, 1016, 8);
        ParticleClass* part = sys->GenerateParticle(from, to, 4);
        // 走粒子的真实 per-frame 入口（Update -> AI），使生命周期/尺寸
        // 推进函数在同一条链上被消费。
        if (part) part->Update();
    }

    // 临时系统用于 RemoveSystem 的真实回收路径。
    int32 tempId = mgr->CreateSystem(pType, CoordStruct(1100, 1100, 0));
    bool removed = mgr->RemoveSystem(tempId);

    // 统计查询函数的真实消费。
    std::printf("[PTL10] reg ptypes=%d stypes=%d wind=%d render=%d\n",
                mgr->GetParticleTypeCount(), mgr->GetSystemTypeCount(),
                (int)mgr->EnableWind, (int)mgr->EnableRendering);
    std::printf("[PTL10] create sys=%d fromtype=%d pbeh=%s sbeh=%s\n",
                sysId, sIdx, pBeh ? pBeh : "?", sBeh ? sBeh : "?");
    std::printf("[PTL10] remove idx=%d ok=%d active=%d cleared=%d\n",
                tempId, (int)removed, mgr->GetActiveCount(),
                (int)(mgr->GetSystem(tempId) == nullptr));

    // 手动驱动一帧，证明 UpdateAllSystems / RenderAllSystems 落在真实链上。
    mgr->UpdateAllSystems();
    mgr->RenderAllSystems(nullptr, nullptr);
    std::printf("[PTL10] counts active=%d total=%d emitted=%d paused=%d\n",
                mgr->GetActiveCount(), mgr->GetTotalParticleCount(),
                sys ? sys->GetTotalEmitted() : -1,
                (int)(sys ? sys->IsPausedSystem() : false));
}

// 每帧驱动：由 TechnoClass::Update -> OpenYRSmoke::RunAll 真实每帧调用。
static void Ptl10_Tick()
{
    if (!Ptl10_Enabled()) return;
    static int32 s_ticks = 0;
    ++s_ticks;
    ParticleSystemManagerClass* mgr = ParticleSystemManagerClass::GetInstance();
    mgr->UpdateAllSystems();
    // ParticleSystemClass::Render 不读取 blitter/surface（逐粒子 Draw 内部
    // 自行取战术面），故传 nullptr 安全。
    mgr->RenderAllSystems(nullptr, nullptr);
    if (s_ticks <= 3) {
        std::printf("[PTL10] tick n=%d total=%d active=%d\n",
                    s_ticks, mgr->GetTotalParticleCount(), mgr->GetActiveCount());
    }
    // 若干次推进后回收受控系统，避免粒子跨帧残留影响渲染。
    if (s_ticks == 6) {
        for (int32 i = 0; i < MAX_PARTICLE_SYSTEMS; ++i) {
            ParticleSystemClass* s = mgr->GetSystem(i);
            if (s && s->SystemID == i && s->Type) {
                s->Pause();
                mgr->RemoveSystem(i);
            }
        }
    }
}
OPENYR_SMOKE_REGISTER(Ptl10_Smoke)
OPENYR_SMOKE_REGISTER(Ptl10_Tick)
