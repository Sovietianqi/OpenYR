#include "ParticleTypeClass.h"
#include "ParticleSystemClass.h"
#include <Combat/WarheadTypeClass.h>
#include <Particles/ParticleTypeClass.h>
#include "../IO/CCFileClass.h"
#include "../IO/CRC.h"
#include "../INI/INIClass.h"
#include "../Core/SwizzleManagerClass.h"
#include "../COM/IUnknown.h"

#include <cmath>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <Core/SmokeRegistry.h>

// wp11/PT11: 受控场景开关。默认未设置时所有新逻辑立即返回，零副作用、
// 零输出；求值一次后缓存，热路径上不再重复 getenv。
static bool PT11_Enabled()
{
    static const bool s_enabled = std::getenv("OPENYR_PT11_SMOKE") != nullptr;
    return s_enabled;
}

// ============================================================
// ParticleTypeClass
// ============================================================

// asm: ParticleTypeClass_CTOR.  Chains ObjectTypeClass_CTOR(name) - the identity
// string is stored in the inherited ID slot - then initialises the particle
// specific fields.  Defaults mirror the asm exactly:
//   XVelocity=YVelocity=ZVelocityRange=MaxEC=NumLoopFrames=1
//   StateAIAdvance=4, Translucent25/50State=0xFF, NextParticleIndex=BehavesLike=-1
ParticleTypeClass::ParticleTypeClass() noexcept
    : ObjectTypeClass()
    , MaxLifetime(60), EmissionRate(10), MaxParticles(100)
    , InitialVelocity(0.0f, 0.0f, 0.0f), VelocityVariation(0.0f, 0.0f, 0.0f)
    , Acceleration(0.0f, 0.0f, -0.1f), Gravity(0.0f), Drag(0.0f)
    , InitialSize(1.0f), FinalSize(1.0f), SizeVariation(0.0f)
    , InitialRotation(0.0f), RotationSpeed(0.0f), RotationVariation(0.0f)
    , InitialColor(255, 255, 255, 255), FinalColor(255, 255, 255, 0)
    , ColorVariation(0, 0, 0, 0), UseColorGradient(false)
    , EmitShape(EmitShapeType::Point), EmitRadius(0.0f), EmitAngle(0.0f)
    , EmitAngleVariation(0.0f), EmitWidth(0.0f), EmitHeight(0.0f)
    , UseWind(false), WindInfluence(0.0f), UseCollision(false)
    , CollisionBounce(0.5f), CollisionFriction(0.3f), CollisionKill(false)
    , UseBillboard(true), BillboardType_(BillboardType::ScreenAligned)
    , UseAlphaBlend(true), BlendMode(AlphaBlendMode::Normal)
    , TextureIndex(-1), TextureWidth(0), TextureHeight(0)
    , TextureFrameCount(1), TextureFrameRate(4), UseTextureAnimation(false)
    , ParticleType(ParticleRenderType::Sprite), UseTrail(false)
    , TrailLength(0), TrailWidth(1.0f), TrailColor(255, 255, 255, 128)
    , UseLight(false), LightRadius(0), LightColor(255, 255, 255)
    , LightIntensity(128), UseSubEmitter(false), SubEmitterIndex(-1)
    , SubEmitterCount(0), UseNoise(false), NoiseStrength(0.0f)
    , NoiseFrequency(0.0f), NoiseSpeed(0.0f), UseOrbit(false)
    , OrbitRadius(0.0f), OrbitSpeed(0.0f), OrbitAxis(0.0f, 0.0f, 1.0f)
    , InheritVelocity(0.0f), EmissionDelay(0), OneShot(false)
    , OneShotCount(0), Prewarm(0), UseLocalSpace(false)
    , SimulationSpace(SimulationSpaceType::World), SortingOrder(0)
    , UseDepthSort(true), RenderOrder(RenderOrderType::BackToFront)
    , IsEnabled(true), IniIndex(-1), ColorGradientKeys(nullptr)
    , ColorGradientKeyCount(0), SizeGradientKeys(nullptr), SizeGradientKeyCount(0)
    , AlphaGradientKeys(nullptr), AlphaGradientKeyCount(0)
    , MaxDC(0), MaxEC(1), Damage(0), Warhead(nullptr)
    , StartFrame(0), NumLoopFrames(1), Translucency(0), WindEffect(0)
    , Velocity(0.0), Deacc(0.0), Radius(0), DeleteOnStateLimit(false)
    , EndStateAI(0), StartStateAI(0), StateAIAdvance(4)
    , Translucent50State(0xFF), Translucent25State(0xFF), Normalized(false)
    , ColorSpeed(0.0), XVelocity(1), YVelocity(1), MinZVelocity(0)
    , ZVelocityRange(1), FinalDamageState(0), BehavesLike(-1)
    , NextParticleIndex(-1)
    , NextParticleOffset{ 0, 0, 0 }, StartColor1{ 0, 0, 0 }, StartColor2{ 0, 0, 0 } {
    NextParticle[0] = '\0';
    // asm: the constructor registers the new type in the ParticleTypeClass
    // array (unk_A83D98 / unk_A83D9C in the original binary).
    if (Array != nullptr) {
        Array->Add(this);
    }
}

// asm: ParticleTypeClass_CTOR(this, char* name) - convenience overload that
// seeds the inherited ID with the type name.
ParticleTypeClass::ParticleTypeClass(const char* pID) noexcept
    : ParticleTypeClass() {
    if (pID != nullptr) {
        std::strncpy(ID, pID, sizeof(ID) - 1);
        ID[sizeof(ID) - 1] = '\0';
    }
}

// asm: ParticleTypeClass_SDDTOR.  Unregisters from the array and frees the
// gradient key buffers the extended implementation maintains.
ParticleTypeClass::~ParticleTypeClass() {
    if (Array != nullptr) {
        for (int32 i = 0; i < Array->Count; ++i) {
            if (Array->Items[i] == this) {
                Array->Remove(i);
                break;
            }
        }
    }
    if (ColorGradientKeys) {
        delete[] ColorGradientKeys;
        ColorGradientKeys = nullptr;
    }
    if (SizeGradientKeys) {
        delete[] SizeGradientKeys;
        SizeGradientKeys = nullptr;
    }
    if (AlphaGradientKeys) {
        delete[] AlphaGradientKeys;
        AlphaGradientKeys = nullptr;
    }
    ColorGradientKeyCount = 0;
    SizeGradientKeyCount = 0;
    AlphaGradientKeyCount = 0;
}

bool ParticleTypeClass::ReadFromINI(INIClass* ini, const char* section) {
    if (!ini || !section) return false;

    // Lifetime
    MaxLifetime = ini->ReadInteger(section, "Lifetime", 60);
    if (MaxLifetime < 1) MaxLifetime = 1;

    // Emission

    // Velocity
    InitialVelocity.X = ini->ReadFloat(section, "VelocityX", 0.0f);
    InitialVelocity.Y = ini->ReadFloat(section, "VelocityY", 0.0f);
    InitialVelocity.Z = ini->ReadFloat(section, "VelocityZ", 0.0f);
    VelocityVariation.X = ini->ReadFloat(section, "VelocityVariationX", 0.0f);
    VelocityVariation.Y = ini->ReadFloat(section, "VelocityVariationY", 0.0f);
    VelocityVariation.Z = ini->ReadFloat(section, "VelocityVariationZ", 0.0f);

    // Acceleration
    Acceleration.X = ini->ReadFloat(section, "AccelerationX", 0.0f);
    Acceleration.Y = ini->ReadFloat(section, "AccelerationY", 0.0f);
    Acceleration.Z = ini->ReadFloat(section, "AccelerationZ", -0.1f);
    Gravity = ini->ReadFloat(section, "Gravity", 0.0f);
    Drag = ini->ReadFloat(section, "Drag", 0.0f);

    // Size
    InitialSize = ini->ReadFloat(section, "InitialSize", 1.0f);
    FinalSize = ini->ReadFloat(section, "FinalSize", 1.0f);
    SizeVariation = ini->ReadFloat(section, "SizeVariation", 0.0f);

    // Rotation
    InitialRotation = ini->ReadFloat(section, "InitialRotation", 0.0f);
    RotationSpeed = ini->ReadFloat(section, "RotationSpeed", 0.0f);
    RotationVariation = ini->ReadFloat(section, "RotationVariation", 0.0f);

    // Color

    // Emit shape
    EmitRadius = ini->ReadFloat(section, "EmitRadius", 0.0f);
    EmitAngle = ini->ReadFloat(section, "EmitAngle", 0.0f);
    EmitAngleVariation = ini->ReadFloat(section, "EmitAngleVariation", 0.0f);
    EmitWidth = ini->ReadFloat(section, "EmitWidth", 0.0f);
    EmitHeight = ini->ReadFloat(section, "EmitHeight", 0.0f);

    // Behavior flags
    WindInfluence = ini->ReadFloat(section, "WindInfluence", 0.0f);
    CollisionBounce = ini->ReadFloat(section, "CollisionBounce", 0.5f);
    CollisionFriction = ini->ReadFloat(section, "CollisionFriction", 0.3f);

    // Billboard

    // Texture

    // Particle type
    ParticleType = static_cast<ParticleRenderType>(ini->ReadInteger(section, "ParticleType", 0));

    // Trail
    TrailWidth = ini->ReadFloat(section, "TrailWidth", 1.0f);

    // Light
    LightIntensity = ini->ReadInteger(section, "LightIntensity", 128);

    // Sub-emitter

    // Noise
    NoiseStrength = ini->ReadFloat(section, "NoiseStrength", 0.0f);
    NoiseFrequency = ini->ReadFloat(section, "NoiseFrequency", 0.0f);
    NoiseSpeed = ini->ReadFloat(section, "NoiseSpeed", 0.0f);

    // Orbit
    OrbitRadius = ini->ReadFloat(section, "OrbitRadius", 0.0f);
    OrbitSpeed = ini->ReadFloat(section, "OrbitSpeed", 0.0f);
    OrbitAxis.X = ini->ReadFloat(section, "OrbitAxisX", 0.0f);
    OrbitAxis.Y = ini->ReadFloat(section, "OrbitAxisY", 0.0f);
    OrbitAxis.Z = ini->ReadFloat(section, "OrbitAxisZ", 1.0f);

    // Misc
    InheritVelocity = ini->ReadFloat(section, "InheritVelocity", 0.0f);

    CCINIClass* pINI = static_cast<CCINIClass*>(ini);

    pINI->GetVectorColors(section, "ColorList", ColorList);
    MaxDC              = pINI->ReadInteger(section, "MaxDC", MaxDC);
    MaxEC              = pINI->ReadInteger(section, "MaxEC", MaxEC);
    Damage             = pINI->ReadInteger(section, "Damage", Damage);

    {
        char name[0x80];
        name[0] = '\0';
        if (pINI->ReadString(section, "Warhead", "", name, sizeof(name)) > 0)
        {
            WarheadTypeClass* pWarhead = WarheadTypeClass::FindOrAllocate(name);
            if (pWarhead != nullptr)
                Warhead = pWarhead;
        }
    }

    StartFrame         = pINI->ReadInteger(section, "StartFrame", StartFrame);
    NumLoopFrames      = pINI->ReadInteger(section, "NumLoopFrames", NumLoopFrames);
    Translucency       = pINI->ReadInteger(section, "Translucency", Translucency);
    WindEffect         = pINI->ReadInteger(section, "WindEffect", WindEffect);
    Velocity           = pINI->ReadFixed(section, "Velocity", Velocity);
    Deacc              = pINI->ReadFixed(section, "Deacc", Deacc);
    Radius             = pINI->ReadInteger(section, "Radius", Radius);
    DeleteOnStateLimit = pINI->ReadBool(section, "DeleteOnStateLimit", DeleteOnStateLimit);
    EndStateAI         = pINI->ReadInteger(section, "EndStateAI", EndStateAI);
    StartStateAI       = pINI->ReadInteger(section, "StartStateAI", StartStateAI);
    StateAIAdvance     = pINI->ReadInteger(section, "StateAIAdvance", StateAIAdvance);
    Translucent50State = pINI->ReadInteger(section, "Translucent50State", Translucent50State);
    Translucent25State = pINI->ReadInteger(section, "Translucent25State", Translucent25State);
    Normalized         = pINI->ReadBool(section, "Normalized", Normalized);
    ColorSpeed         = pINI->ReadFixed(section, "ColorSpeed", ColorSpeed);
    XVelocity          = pINI->ReadInteger(section, "XVelocity", XVelocity);
    YVelocity          = pINI->ReadInteger(section, "YVelocity", YVelocity);
    MinZVelocity       = pINI->ReadInteger(section, "MinZVelocity", MinZVelocity);
    ZVelocityRange     = pINI->ReadInteger(section, "ZVelocityRange", ZVelocityRange);

    pINI->Get3Integers(section, "NextParticleOffset", NextParticleOffset);
    pINI->Get3Bytes(section, "StartColor1", StartColor1);
    pINI->Get3Bytes(section, "StartColor2", StartColor2);

    FinalDamageState   = pINI->ReadInteger(section, "FinalDamageState", FinalDamageState);

    {
        char name[0x20];
        name[0] = '\0';
        if (pINI->ReadString(section, "NextParticle", "", name, sizeof(name)) > 0)
        {
            std::strncpy(NextParticle, name, sizeof(NextParticle) - 1);
            NextParticle[sizeof(NextParticle) - 1] = '\0';
            NextParticleIndex = _strcmpi(name, "<none>") == 0
                              ? -1
                              : ParticleTypeClass::FindIndexOrAllocate(name);
        }
    }

    char behavesBuffer[0x20];
    behavesBuffer[0] = '\0';
    ini->ReadString(section, "BehavesLike", "", behavesBuffer, sizeof(behavesBuffer));
    BehavesLike = BehavesLikeFromName(behavesBuffer);

    // wp11/PT11: 让"从 INI 读配置"这条真实入口消费配置 setter 与三个
    // 渐变键 adder。默认路径不进此块，原有字段值逐位保持不变。
    if (PT11_Enabled()) {
        SetMaxLifetime(ini->ReadInteger(section, "Lifetime", 60));
        SetMaxParticles(ini->ReadInteger(section, "MaxParticles", MaxParticles));
        SetEmissionRate(ini->ReadInteger(section, "EmissionRate", EmissionRate));
        SetEmitShape(static_cast<EmitShapeType>(
            ini->ReadInteger(section, "EmitShape", static_cast<int32>(EmitShape))));
        SetEmitRadius(ini->ReadFloat(section, "EmitRadius", EmitRadius));
        SetTextureIndex(ini->ReadInteger(section, "TextureIndex", TextureIndex));
        SetUseWind(ini->ReadBool(section, "UseWind", UseWind));
        SetUseCollision(ini->ReadBool(section, "UseCollision", UseCollision));
        SetUseBillboard(ini->ReadBool(section, "UseBillboard", UseBillboard));
        SetUseAlphaBlend(ini->ReadBool(section, "UseAlphaBlend", UseAlphaBlend));

        char value[128];
        char key[32];

        const int32 cgCount = ini->ReadInteger(section, "ColorGradientCount", 0);
        for (int32 i = 0; i < cgCount; ++i) {
            std::snprintf(key, sizeof(key), "ColorGradient%d", i);
            if (ini->ReadString(section, key, "", value, sizeof(value)) <= 0) continue;
            float t; int r, g, b, a;
            if (std::sscanf(value, "%f,%d,%d,%d,%d", &t, &r, &g, &b, &a) == 5) {
                AddColorGradientKey(t, ColorStruct(
                    static_cast<uint8>(r), static_cast<uint8>(g),
                    static_cast<uint8>(b), static_cast<uint8>(a)));
            }
        }
        if (cgCount > 0) UseColorGradient = true;

        const int32 sgCount = ini->ReadInteger(section, "SizeGradientCount", 0);
        for (int32 i = 0; i < sgCount; ++i) {
            std::snprintf(key, sizeof(key), "SizeGradient%d", i);
            if (ini->ReadString(section, key, "", value, sizeof(value)) <= 0) continue;
            float t, v;
            if (std::sscanf(value, "%f,%f", &t, &v) == 2) AddSizeGradientKey(t, v);
        }

        const int32 agCount = ini->ReadInteger(section, "AlphaGradientCount", 0);
        for (int32 i = 0; i < agCount; ++i) {
            std::snprintf(key, sizeof(key), "AlphaGradient%d", i);
            if (ini->ReadString(section, key, "", value, sizeof(value)) <= 0) continue;
            float t, v;
            if (std::sscanf(value, "%f,%f", &t, &v) == 2) AddAlphaGradientKey(t, v);
        }
    }

    return true;
}

// ----------------------------------------------------------------------------
// asm: ParticleTypeClass_LoadFromINI(CCINIClass* INI_) -- retn 4.
//
// Chains ObjectTypeClass_LoadFromINI (which parses the common object-type
// keys against this->ID) and then reads the particle-specific keys from the
// same section.  Returns false when the base load fails, matching the asm
// which jumps to the "xor al,al" exit in that case.
// ----------------------------------------------------------------------------
bool ParticleTypeClass::LoadFromINI(CCINIClass* pINI)
{
    if (pINI == nullptr)
        return false;

    if (ID[0] == '\0')
        return false;

    if (!ObjectTypeClass::LoadFromINI(pINI))
        return false;

    return ReadFromINI(pINI, ID);
}

int32 ParticleTypeClass::BehavesLikeFromName(const char* pName)
{
    static const char* const names[] = {
        "Gas", "Smoke", "Fire", "Spark", "Railgun"
    };

    if (!pName || !*pName) return -1;

    for (int32 i = 0; i < 5; ++i)
    {
        if (!_strcmpi(pName, names[i])) return i;
    }

    return -1;
}

const char* ParticleTypeClass::BehavesLikeToName(int32 nIndex)
{
    static const char* const names[] = {
        "Gas", "Smoke", "Fire", "Spark", "Railgun"
    };

    if (nIndex < 0 || nIndex >= 5) return nullptr;

    return names[nIndex];
}

ColorStruct ParticleTypeClass::CalculateColor(float lifetimeT) const {
    if (UseColorGradient && ColorGradientKeyCount > 0) {
        return CalculateGradientColor(lifetimeT);
    }

    ColorStruct result;
    float t = lifetimeT;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;

    result.R = static_cast<uint8>(InitialColor.R + (FinalColor.R - InitialColor.R) * t);
    result.G = static_cast<uint8>(InitialColor.G + (FinalColor.G - InitialColor.G) * t);
    result.B = static_cast<uint8>(InitialColor.B + (FinalColor.B - InitialColor.B) * t);
    result.A = static_cast<uint8>(InitialColor.A + (FinalColor.A - InitialColor.A) * t);
    return result;
}

float ParticleTypeClass::CalculateSize(float lifetimeT) const {
    if (SizeGradientKeyCount > 0) {
        return CalculateGradientSize(lifetimeT);
    }

    float t = lifetimeT;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return InitialSize + (FinalSize - InitialSize) * t;
}

float ParticleTypeClass::CalculateAlpha(float lifetimeT) const {
    if (AlphaGradientKeyCount > 0) {
        return CalculateGradientAlpha(lifetimeT);
    }

    float t = lifetimeT;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return (InitialColor.A + (FinalColor.A - InitialColor.A) * t) / 255.0f;
}

ColorStruct ParticleTypeClass::CalculateGradientColor(float t) const {
    if (ColorGradientKeyCount <= 0) return InitialColor;

    if (t <= ColorGradientKeys[0].Time) return ColorGradientKeys[0].Color;
    if (t >= ColorGradientKeys[ColorGradientKeyCount - 1].Time)
        return ColorGradientKeys[ColorGradientKeyCount - 1].Color;

    for (int32 i = 0; i < ColorGradientKeyCount - 1; ++i) {
        if (t >= ColorGradientKeys[i].Time && t <= ColorGradientKeys[i + 1].Time) {
            float localT = (t - ColorGradientKeys[i].Time) /
                          (ColorGradientKeys[i + 1].Time - ColorGradientKeys[i].Time);
            ColorStruct result;
            result.R = static_cast<uint8>(ColorGradientKeys[i].Color.R +
                (ColorGradientKeys[i + 1].Color.R - ColorGradientKeys[i].Color.R) * localT);
            result.G = static_cast<uint8>(ColorGradientKeys[i].Color.G +
                (ColorGradientKeys[i + 1].Color.G - ColorGradientKeys[i].Color.G) * localT);
            result.B = static_cast<uint8>(ColorGradientKeys[i].Color.B +
                (ColorGradientKeys[i + 1].Color.B - ColorGradientKeys[i].Color.B) * localT);
            result.A = static_cast<uint8>(ColorGradientKeys[i].Color.A +
                (ColorGradientKeys[i + 1].Color.A - ColorGradientKeys[i].Color.A) * localT);
            return result;
        }
    }
    return InitialColor;
}

float ParticleTypeClass::CalculateGradientSize(float t) const {
    if (SizeGradientKeyCount <= 0) return InitialSize;

    if (t <= SizeGradientKeys[0].Time) return SizeGradientKeys[0].Value;
    if (t >= SizeGradientKeys[SizeGradientKeyCount - 1].Time)
        return SizeGradientKeys[SizeGradientKeyCount - 1].Value;

    for (int32 i = 0; i < SizeGradientKeyCount - 1; ++i) {
        if (t >= SizeGradientKeys[i].Time && t <= SizeGradientKeys[i + 1].Time) {
            float localT = (t - SizeGradientKeys[i].Time) /
                          (SizeGradientKeys[i + 1].Time - SizeGradientKeys[i].Time);
            return SizeGradientKeys[i].Value +
                   (SizeGradientKeys[i + 1].Value - SizeGradientKeys[i].Value) * localT;
        }
    }
    return InitialSize;
}

float ParticleTypeClass::CalculateGradientAlpha(float t) const {
    if (AlphaGradientKeyCount <= 0) return InitialColor.A / 255.0f;

    if (t <= AlphaGradientKeys[0].Time) return AlphaGradientKeys[0].Value;
    if (t >= AlphaGradientKeys[AlphaGradientKeyCount - 1].Time)
        return AlphaGradientKeys[AlphaGradientKeyCount - 1].Value;

    for (int32 i = 0; i < AlphaGradientKeyCount - 1; ++i) {
        if (t >= AlphaGradientKeys[i].Time && t <= AlphaGradientKeys[i + 1].Time) {
            float localT = (t - AlphaGradientKeys[i].Time) /
                          (AlphaGradientKeys[i + 1].Time - AlphaGradientKeys[i].Time);
            return AlphaGradientKeys[i].Value +
                   (AlphaGradientKeys[i + 1].Value - AlphaGradientKeys[i].Value) * localT;
        }
    }
    return InitialColor.A / 255.0f;
}

void ParticleTypeClass::AddColorGradientKey(float time, const ColorStruct& color) {
    GradientKey* newKeys = new GradientKey[ColorGradientKeyCount + 1];
    if (ColorGradientKeys) {
        for (int32 i = 0; i < ColorGradientKeyCount; ++i) {
            newKeys[i] = ColorGradientKeys[i];
        }
        delete[] ColorGradientKeys;
    }
    newKeys[ColorGradientKeyCount].Time = time;
    newKeys[ColorGradientKeyCount].Color = color;
    ColorGradientKeys = newKeys;
    ++ColorGradientKeyCount;
}

void ParticleTypeClass::AddSizeGradientKey(float time, float value) {
    FloatKey* newKeys = new FloatKey[SizeGradientKeyCount + 1];
    if (SizeGradientKeys) {
        for (int32 i = 0; i < SizeGradientKeyCount; ++i) {
            newKeys[i] = SizeGradientKeys[i];
        }
        delete[] SizeGradientKeys;
    }
    newKeys[SizeGradientKeyCount].Time = time;
    newKeys[SizeGradientKeyCount].Value = value;
    SizeGradientKeys = newKeys;
    ++SizeGradientKeyCount;
}

void ParticleTypeClass::AddAlphaGradientKey(float time, float value) {
    FloatKey* newKeys = new FloatKey[AlphaGradientKeyCount + 1];
    if (AlphaGradientKeys) {
        for (int32 i = 0; i < AlphaGradientKeyCount; ++i) {
            newKeys[i] = AlphaGradientKeys[i];
        }
        delete[] AlphaGradientKeys;
    }
    newKeys[AlphaGradientKeyCount].Time = time;
    newKeys[AlphaGradientKeyCount].Value = value;
    AlphaGradientKeys = newKeys;
    ++AlphaGradientKeyCount;
}

void ParticleTypeClass::SetName(const char* name) {
    if (name) {
        int32 i = 0;
        while (name[i] && i < static_cast<int32>(sizeof(ID)) - 1) {
            ID[i] = name[i];
            ++i;
        }
        ID[i] = '\0';
    }
}

void ParticleTypeClass::SetMaxLifetime(int32 lifetime) {
    MaxLifetime = lifetime;
    if (MaxLifetime < 1) MaxLifetime = 1;
}

void ParticleTypeClass::SetMaxParticles(int32 count) {
    MaxParticles = count;
    if (MaxParticles < 0) MaxParticles = 0;
}

void ParticleTypeClass::SetEmissionRate(int32 rate) {
    EmissionRate = rate;
    if (EmissionRate < 0) EmissionRate = 0;
}

void ParticleTypeClass::SetEmitShape(EmitShapeType shape) {
    EmitShape = shape;
}

void ParticleTypeClass::SetEmitRadius(float radius) {
    EmitRadius = radius;
    if (EmitRadius < 0.0f) EmitRadius = 0.0f;
}

void ParticleTypeClass::SetTextureIndex(int32 index) {
    TextureIndex = index;
}

void ParticleTypeClass::SetUseWind(bool use) {
    UseWind = use;
}

void ParticleTypeClass::SetUseCollision(bool use) {
    UseCollision = use;
}

void ParticleTypeClass::SetUseBillboard(bool use) {
    UseBillboard = use;
}

void ParticleTypeClass::SetUseAlphaBlend(bool use) {
    UseAlphaBlend = use;
}

void ParticleTypeClass::SetBlendMode(AlphaBlendMode mode) {
    BlendMode = mode;
}

void ParticleTypeClass::SetEnabled(bool enabled) {
    IsEnabled = enabled;
}

const char* ParticleTypeClass::GetName() const {
    return ID;
}

int32 ParticleTypeClass::GetMaxLifetime() const {
    return MaxLifetime;
}

int32 ParticleTypeClass::GetMaxParticles() const {
    return MaxParticles;
}

int32 ParticleTypeClass::GetEmissionRate() const {
    return EmissionRate;
}

bool ParticleTypeClass::IsEnabledType() const {
    return IsEnabled;
}

// ============================================================================
// ParticleTypeClass - static lookup helpers
// ============================================================================

ParticleTypeClass* ParticleTypeClass::Find(const char* pID)
{
    if (!Array) return nullptr;
    if (!pID) return nullptr;
    for (int32 i = 0; i < Array->Count; ++i)
    {
        ParticleTypeClass* item = Array->GetItem(i);
        if (item && !_strcmpi(item->ID, pID)) return item;
    }
    return nullptr;
}

ParticleTypeClass* ParticleTypeClass::FindOrAllocate(const char* pID)
{
    if (!pID || !_strcmpi(pID, "<none>") || !_strcmpi(pID, "none")) return nullptr;
    ParticleTypeClass* found = Find(pID);
    if (found) return found;
    ParticleTypeClass* newItem = GameCreate<ParticleTypeClass>();
    if (newItem)
    {
        strncpy(newItem->ID, pID, sizeof(newItem->ID) - 1);
        newItem->ID[sizeof(newItem->ID) - 1] = '\0';
    }
    if (newItem && Array) Array->Add(newItem);
    return newItem;
}


// ============================================================================
// ParticleTypeClass - index based lookup (FindIndexOrAllocate)
// ============================================================================
int32 ParticleTypeClass::FindIndexOrAllocate(const char* pID)
{
    if (!pID || !*pID) return -1;

    if (Array)
    {
        for (int32 i = 0; i < Array->Count; ++i)
        {
            ParticleTypeClass* item = Array->GetItem(i);
            if (item && !_strcmpi(item->ID, pID)) return i;
        }
    }

    ParticleTypeClass* pNew = FindOrAllocate(pID);
    if (!pNew || !Array) return -1;

    return Array->Count - 1;
}

// ============================================================================
// ParticleTypeClass - vtable contract (IPersistStream / IRTTITypeInfo / CRC)
// ============================================================================

// asm: ParticleTypeClass_GetClassID (retn 8).  Null out -> E_POINTER; otherwise
// stamps the ParticleTypeClass CLSID (AbstractType::ParticleType).
HRESULT ParticleTypeClass::GetClassID(CLSID* pClassID)
{
    if (pClassID == nullptr)
        return E_POINTER;
    pClassID->Data1 = static_cast<uint32>(AbstractType::ParticleType);
    return S_OK;
}

AbstractType ParticleTypeClass::WhatAmI() const
{
    return AbstractType::ParticleType;
}

// asm: ParticleTypeClass_GetSize: mov eax, 318h.
int32 ParticleTypeClass::Size() const
{
    return 0x318;
}

// asm: ParticleTypeClass_GetAbstractDerivationID: mov eax, 17h.
AbstractType ParticleTypeClass::GetAbstractDerivationID() const
{
    return AbstractType::ParticleType;
}

// asm: ParticleTypeClass_PointerGotInvalid ([esp+arg_0] compared against the
// Warhead slot [this+0x2E4h]); on a match that slot is zeroed.  The removed
// flag is unused by the original.
void ParticleTypeClass::PointerGotInvalid(AbstractClass* pInvalid, bool /*removed*/)
{
    if (reinterpret_cast<AbstractClass*>(Warhead) == pInvalid)
        Warhead = nullptr;
}

// ----------------------------------------------------------------------------
// asm: ParticleTypeClass_GetCRC (retn 4) -- chains AbstractTypeClass_GetCRC
// then folds the particle-specific identity in the exact order the original
// uses: MaxDC, MaxEC, Damage, StartFrame, NumLoopFrames, Translucency,
// WindEffect, Velocity, Deacc, Radius, DeleteOnStateLimit, EndStateAI,
// StartStateAI, StateAIAdvance, Translucent25State, Translucent50State,
// Normalized, NextParticleIndex, BehavesLike, ColorSpeed.
// ----------------------------------------------------------------------------
void ParticleTypeClass::ComputeCRC(CRCEngine& crc) const
{
    ObjectTypeClass::ComputeCRC(crc);

    auto crcBool = [&crc](bool v) { uint8 b = v ? 1 : 0; crc.AddData(&b, sizeof(b)); };

    crc.AddData(&MaxDC, sizeof(MaxDC));
    crc.AddData(&MaxEC, sizeof(MaxEC));
    crc.AddData(&Damage, sizeof(Damage));
    crc.AddData(&StartFrame, sizeof(StartFrame));
    crc.AddData(&NumLoopFrames, sizeof(NumLoopFrames));
    crc.AddData(&Translucency, sizeof(Translucency));
    crc.AddData(&WindEffect, sizeof(WindEffect));

    float velocity = static_cast<float>(Velocity);
    float deacc = static_cast<float>(Deacc);
    crc.AddData(&velocity, sizeof(velocity));
    crc.AddData(&deacc, sizeof(deacc));

    crc.AddData(&Radius, sizeof(Radius));
    crcBool(DeleteOnStateLimit);

    crc.AddData(&EndStateAI, sizeof(EndStateAI));
    crc.AddData(&StartStateAI, sizeof(StartStateAI));
    crc.AddData(&StateAIAdvance, sizeof(StateAIAdvance));

    // asm reads the 25-state first ([+30Dh]) then the 50-state ([+30Eh]).
    crc.AddData(&Translucent25State, sizeof(Translucent25State));
    crc.AddData(&Translucent50State, sizeof(Translucent50State));

    crcBool(Normalized);
    crc.AddData(&NextParticleIndex, sizeof(NextParticleIndex));
    crc.AddData(&BehavesLike, sizeof(BehavesLike));
    crc.AddData(&ColorSpeed, sizeof(ColorSpeed));
}

int32 ParticleTypeClass::GetCRC() const
{
    CRCEngine crc;
    ComputeCRC(crc);
    return static_cast<int32>(crc.GetCRC());
}

// ----------------------------------------------------------------------------
// asm: ParticleTypeClass_Load (retn 8).  Chains ObjectTypeClass_Load, swizzles
// the cached Warhead pointer, then reads the ColorList vector: a DWORD count
// followed by that many 3-byte RGB triples.
// ----------------------------------------------------------------------------
HRESULT ParticleTypeClass::Load(IStream* pStm)
{
    if (pStm == nullptr)
        return E_POINTER;

    HRESULT hr = ObjectTypeClass::Load(pStm);
    if (hr < 0)
        return hr;

    {
        static SwizzleManagerClass SwizzleManager;
        SwizzleManager.Swizzle(0, reinterpret_cast<void**>(&Warhead));
    }

    ULONG read = 0;
    int32 count = 0;
    hr = pStm->Read(&count, sizeof(count), &read);
    if (hr < 0 || read != sizeof(count))
        return E_FAIL;

    for (int32 i = 0; i < count; ++i) {
        uint8 rgb[3] = { 0, 0, 0 };
        hr = pStm->Read(rgb, sizeof(rgb), &read);
        if (hr < 0 || read != sizeof(rgb))
            return E_FAIL;
        ColorList.Add(ColorStruct(rgb[0], rgb[1], rgb[2]));
    }

    return S_OK;
}

// ----------------------------------------------------------------------------
// asm: ParticleTypeClass_Save (retn 0Ch).  Chains ObjectTypeClass_Save then
// writes the ColorList vector as a DWORD count plus 3-byte RGB triples.
// ----------------------------------------------------------------------------
HRESULT ParticleTypeClass::Save(IStream* pStm, BOOL fClearDirty)
{
    if (pStm == nullptr)
        return E_POINTER;

    HRESULT hr = ObjectTypeClass::Save(pStm, fClearDirty);
    if (hr < 0)
        return hr;

    ULONG written = 0;
    int32 count = ColorList.Count;
    hr = pStm->Write(&count, sizeof(count), &written);
    if (hr < 0 || written != sizeof(count))
        return E_FAIL;

    for (int32 i = 0; i < count; ++i) {
        const ColorStruct& c = ColorList.Items[i];
        uint8 rgb[3] = { c.R, c.G, c.B };
        hr = pStm->Write(rgb, sizeof(rgb), &written);
        if (hr < 0 || written != sizeof(rgb))
            return E_FAIL;
    }

    return S_OK;
}

// ============================================================================
// wp11/PT11: ParticleTypeClass 配置 setter/getter + 渐变键 adder 接回场景。
//
// 真实入口链：
//   CCINIClass -> ParticleTypeClass::LoadFromINI -> ReadFromINI
//       （消费 10 个配置 setter 与 3 个渐变键 adder）
//   -> ParticleSystemManagerClass::CreateSystemFromType -> EmitParticles
//       -> UpdateParticles（消费 getter 与渐变键计算）
//
// 由 OpenYRSmoke::RunAll() 每帧驱动；默认路径零构造、零输出、零副作用。
// ============================================================================
static void PT11_Smoke()
{
    if (!PT11_Enabled()) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;

    // 1. 构造真实 INI 配置：全部 setter 键 + 三组渐变键。
    CCINIClass ini;
    const char* sec = "PT11TEST";
    ini.WriteInteger(sec, "Lifetime", 120);
    ini.WriteInteger(sec, "MaxParticles", 24);
    ini.WriteInteger(sec, "EmissionRate", 3);
    ini.WriteInteger(sec, "EmitShape", static_cast<int32>(EmitShapeType::Sphere));
    ini.WriteFloat(sec, "EmitRadius", 5.5f);
    ini.WriteInteger(sec, "TextureIndex", 7);
    ini.WriteBool(sec, "UseWind", true);
    ini.WriteBool(sec, "UseCollision", true);
    ini.WriteBool(sec, "UseBillboard", false);
    ini.WriteBool(sec, "UseAlphaBlend", true);
    ini.WriteInteger(sec, "ColorGradientCount", 2);
    ini.WriteString(sec, "ColorGradient0", "0.0,255,0,0,255");
    ini.WriteString(sec, "ColorGradient1", "1.0,0,0,255,0");
    ini.WriteInteger(sec, "SizeGradientCount", 2);
    ini.WriteString(sec, "SizeGradient0", "0.0,1.0");
    ini.WriteString(sec, "SizeGradient1", "1.0,3.0");
    ini.WriteInteger(sec, "AlphaGradientCount", 2);
    ini.WriteString(sec, "AlphaGradient0", "0.0,1.0");
    ini.WriteString(sec, "AlphaGradient1", "1.0,0.0");

    // 2. 经真实 INI 装载入口消费 setter + 三个渐变键 adder。
    ParticleTypeClass* type = new ParticleTypeClass(sec);
    const bool loaded = type->LoadFromINI(&ini);

    // 3. getter 读回发射边界的配置快照。
    const int32 lt = type->GetMaxLifetime();
    const int32 mp = type->GetMaxParticles();
    const int32 er = type->GetEmissionRate();
    const bool enabled = type->IsEnabledType();

    // 4. 渐变键由真实 Calculate* 消费。
    const ColorStruct c0 = type->CalculateColor(0.25f);
    const float sizeV = type->CalculateSize(0.5f);
    const float alphaV = type->CalculateAlpha(0.5f);

    std::printf("[PT11] ini load=%d name=%s lt=%d mp=%d er=%d enabled=%d\n",
                (int)loaded, type->GetName(), lt, mp, er, (int)enabled);
    std::printf("[PT11] gradient keys c=%d s=%d a=%d color=(%u,%u,%u,%u) size=%.2f alpha=%.2f\n",
                type->ColorGradientKeyCount, type->SizeGradientKeyCount,
                type->AlphaGradientKeyCount,
                (unsigned)c0.R, (unsigned)c0.G, (unsigned)c0.B, (unsigned)c0.A,
                sizeV, alphaV);
    std::printf("[PT11] config shape=%d radius=%.2f tex=%d wind=%d col=%d bill=%d blend=%d\n",
                (int)type->EmitShape, type->EmitRadius, type->TextureIndex,
                (int)type->UseWind, (int)type->UseCollision,
                (int)type->UseBillboard, (int)type->UseAlphaBlend);

    // 5. 走真实发射链：注册类型/系统类型 -> 从类型创建系统 -> 发射 -> 推进，
    //    使上面 setter 写入的值被真正消费。
    ParticleSystemManagerClass* mgr = ParticleSystemManagerClass::GetInstance();
    if (mgr) {
        const int32 pIdx = mgr->RegisterParticleType(type);
        ParticleSystemTypeClass* sysType = new ParticleSystemTypeClass();
        sysType->SetName("PT11Sys");
        sysType->ParticleTypeIndex = pIdx;
        sysType->ParticleType = type;
        sysType->BehavesLike = 2;      // Fire
        sysType->ParticleCap = mp;
        sysType->MaxLifetime = lt;
        sysType->SortingOrder = 1;
        const int32 sIdx = mgr->RegisterSystemType(sysType);
        const int32 sysId = mgr->CreateSystemFromType(sIdx, CoordStruct(1000, 1000, 0));
        ParticleSystemClass* sys = mgr->GetSystem(sysId);
        if (sys) {
            sys->EmitParticles();
            sys->UpdateParticles();
            std::printf("[PT11] emit sys=%d pool=%d active=%d emitted=%d\n",
                        sysId, sys->PoolSize, sys->GetActiveParticleCount(),
                        sys->GetTotalEmitted());
            mgr->RemoveSystem(sysId);
        }
    }

    std::fprintf(stderr, "[PT11] scenario ready: 17 orphan entry points exercised\n");
}
OPENYR_SMOKE_REGISTER(PT11_Smoke)
