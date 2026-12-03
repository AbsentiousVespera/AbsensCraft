#include "world_preview.h"

#include "engine_sanity.h"
#include "preview_camera.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace absenscraft
{
namespace
{
    constexpr float kFixedStep = 1.0f / 60.0f;
    constexpr float kContactGap = 0.001f;
    constexpr float kFaceEpsilon = 0.0001f;
    constexpr size_t kMaxChatLines = 20;

    int FloorToInt(float value)
    {
        return static_cast<int>(std::floor(value));
    }

    bool SameChunk(ChunkPosition a, ChunkPosition b)
    {
        return a.x == b.x && a.y == b.y && a.z == b.z;
    }
}

PreviewSkyColor PreviewSkyColorFor(PreviewTimeOfDay time, PreviewWeather weather)
{
    PreviewSkyColor color{0.49f, 0.70f, 0.92f};
    switch (time)
    {
    case PreviewTimeOfDay::Day: color = {0.49f, 0.70f, 0.92f}; break;
    case PreviewTimeOfDay::Noon: color = {0.58f, 0.80f, 0.96f}; break;
    case PreviewTimeOfDay::Sunset: color = {0.86f, 0.46f, 0.28f}; break;
    case PreviewTimeOfDay::Night: color = {0.02f, 0.03f, 0.07f}; break;
    }
    if (weather == PreviewWeather::Rain)
    {
        color.r = color.r * 0.55f + 0.18f;
        color.g = color.g * 0.55f + 0.20f;
        color.b = color.b * 0.55f + 0.22f;
    }
    else if (weather == PreviewWeather::Thunder)
    {
        color.r *= 0.35f;
        color.g *= 0.35f;
        color.b *= 0.40f;
    }
    return color;
}

const char* PreviewTimeName(PreviewTimeOfDay time)
{
    switch (time)
    {
    case PreviewTimeOfDay::Day: return "Day";
    case PreviewTimeOfDay::Noon: return "Noon";
    case PreviewTimeOfDay::Sunset: return "Sunset";
    case PreviewTimeOfDay::Night: return "Night";
    }
    return "Day";
}

const char* PreviewWeatherName(PreviewWeather weather)
{
    switch (weather)
    {
    case PreviewWeather::Clear: return "Clear";
    case PreviewWeather::Rain: return "Rain";
    case PreviewWeather::Thunder: return "Thunder";
    }
    return "Clear";
}

PreviewWorld::PreviewWorld()
    : scene_("World Preview")
{
    GenerateFlat();
}

void PreviewWorld::GenerateFlat()
{
    for (int z = 0; z < kPlotSize; ++z)
    {
        for (int x = 0; x < kPlotSize; ++x)
        {
            scene_.World().SetBlock({x, 0, z}, 1);
            scene_.World().SetBlock({x, 1, z}, 2);
            scene_.World().SetBlock({x, 2, z}, 3);
        }
    }
    feetX_ = kPlotSize * 0.5f + 0.5f;
    feetZ_ = kPlotSize * 0.5f + 0.5f;
    feetY_ = 8.0f;
    RebuildMeshes();
}

namespace
{
    int PreviewBlockLight(PreviewTimeOfDay time)
    {
        switch (time)
        {
        case PreviewTimeOfDay::Day:
        case PreviewTimeOfDay::Noon: return 15;
        case PreviewTimeOfDay::Sunset: return 8;
        case PreviewTimeOfDay::Night: return 4;
        }
        return 15;
    }
}

bool PreviewWorld::ResolveBlock(const std::string& name, BlockId& block)
{
    if (name == "minecraft:air" || name == "air")
    {
        block = 0;
        return true;
    }
    struct NamedBlock
    {
        const char* name;
        BlockId id;
        std::uint32_t rgba;
    };
    static const NamedBlock known[] = {
        {"minecraft:stone", 1, 0x8a929dff},
        {"minecraft:dirt", 2, 0x795548ff},
        {"minecraft:grass_block", 3, 0x72a458ff},
        {"minecraft:oak_planks", 4, 0x986b42ff},
        {"ghostpunk:grave_soil", 5, 0x4a3b30ff},
        {"ghostpunk:dead_grass", 6, 0x8a8f62ff},
        {"ghostpunk:church_brick", 7, 0x6e675cff},
        {"ghostpunk:ember_stone", 8, 0x3a241cff},
        {"ghostpunk:ember_crust", 9, 0x5a2e22ff},
        {"ghostpunk:gate_stone", 10, 0xc6a15aff},
        {"ghostpunk:grave_marker", 11, 0xb7b1a8ff},
        {"ghostpunk:slate", 12, 0x3e4654ff},
        {"ghostpunk:lantern", 13, 0xe39a3cff},
        {"ghostpunk:rotten_planks", 14, 0x6a4a32ff},
    };
    for (const NamedBlock& entry : known)
    {
        if (name != entry.name) continue;
        block = entry.id;
        if (entry.id > 4) scene_.Blocks().Set({entry.id, entry.name, entry.rgba, true, false});
        return true;
    }
    return false;
}

bool PreviewWorld::PlaceBlock(int x, int y, int z, BlockId block)
{
    const BlockId current = scene_.World().GetBlock({x, y, z});
    if (current == block) return false;
    bool changed = false;
    if (block != 0 && current != 0) changed = scene_.World().SetBlock({x, y, z}, 0) || changed;
    changed = scene_.World().SetBlock({x, y, z}, block) || changed;
    if (!changed) return false;
    blocksDirty_ = true;
    if (editDepth_ == 0) RebuildMeshes();
    return true;
}

bool PreviewWorld::SetNamedBlock(int x, int y, int z, const std::string& name)
{
    BlockId block = 0;
    if (!ResolveBlock(name, block)) return false;
    PlaceBlock(x, y, z, block);
    return true;
}

bool PreviewWorld::FillNamed(int x, int y, int z, int sizeX, int sizeY, int sizeZ, const std::string& name)
{
    BlockId block = 0;
    if (!ResolveBlock(name, block)) return false;
    if (sizeX <= 0 || sizeY <= 0 || sizeZ <= 0) return false;
    const long long volume = static_cast<long long>(sizeX) * sizeY * sizeZ;
    if (volume > 100000) return false;
    const bool nested = editDepth_ > 0;
    if (!nested) BeginWorldEdit();
    for (int dy = 0; dy < sizeY; ++dy)
        for (int dz = 0; dz < sizeZ; ++dz)
            for (int dx = 0; dx < sizeX; ++dx)
                PlaceBlock(x + dx, y + dy, z + dz, block);
    if (!nested) EndWorldEdit();
    return true;
}

void PreviewWorld::SetPose(float x, float y, float z, float yaw, float pitch)
{
    feetX_ = x;
    feetY_ = y;
    feetZ_ = z;
    yaw_ = yaw;
    pitch_ = std::clamp(pitch, -kMaxPitch, kMaxPitch);
    velocityY_ = 0.0f;
    onGround_ = false;
}

void PreviewWorld::SavePlace(const std::string& name)
{
    if (name.empty()) return;
    SetVariable(name + "X", feetX_);
    SetVariable(name + "Y", feetY_);
    SetVariable(name + "Z", feetZ_);
    SetVariable(name + "Yaw", yaw_);
    SetVariable(name + "Pitch", pitch_);
    SetVariable(name + "Set", 1.0);
}

bool PreviewWorld::GoToPlace(const std::string& name)
{
    if (name.empty() || Variable(name + "Set") == 0.0) return false;
    SetPose(static_cast<float>(Variable(name + "X")), static_cast<float>(Variable(name + "Y")), static_cast<float>(Variable(name + "Z")),
        static_cast<float>(Variable(name + "Yaw")), static_cast<float>(Variable(name + "Pitch")));
    return true;
}

void PreviewWorld::BeginWorldEdit() { ++editDepth_; }

void PreviewWorld::EndWorldEdit()
{
    if (editDepth_ > 0) --editDepth_;
    if (editDepth_ == 0 && blocksDirty_)
    {
        RebuildMeshes();
        blocksDirty_ = false;
    }
}

void PreviewWorld::SetSanityRule(bool inRealm, double drainPerMinute)
{
    sanityArmed_ = true;
    sanityInRealm_ = inRealm;
    sanityDrain_ = drainPerMinute;
}

void PreviewWorld::LoseSanity(double amount)
{
    sanityArmed_ = true;
    sanity_ = sanity::Lose(sanity_, amount);
}

const char* PreviewWorld::SanityStage() const
{
    switch (sanity::GetStage(sanity_))
    {
    case sanity::Stage::Steady: return "Steady";
    case sanity::Stage::Uneasy: return "Uneasy";
    case sanity::Stage::Frayed: return "Frayed";
    case sanity::Stage::Broken: return "Broken";
    }
    return "Steady";
}

void PreviewWorld::Tick(double elapsedSeconds)
{
    if (!(elapsedSeconds > 0.0)) return;
    if (elapsedSeconds > 5.0) elapsedSeconds = 5.0;
    if (sanityArmed_)
    {
        sanityAccumulator_ += elapsedSeconds;
        const int wholeSeconds = static_cast<int>(sanityAccumulator_);
        if (wholeSeconds > 0)
        {
            sanity::Environment environment;
            environment.inRealm = sanityInRealm_;
            environment.drainPerMinute = sanityDrain_;
            environment.blockLight = PreviewBlockLight(time_);
            sanity_ = sanity::Step(sanity_, environment, wholeSeconds);
            sanityAccumulator_ -= wholeSeconds;
        }
    }
    accumulator_ += elapsedSeconds;
    int steps = 0;
    while (accumulator_ >= static_cast<double>(kFixedStep) && steps < 300)
    {
        Substep(kFixedStep);
        accumulator_ -= static_cast<double>(kFixedStep);
        ++steps;
    }
}

void PreviewWorld::SetMoveInput(float forward, float strafe)
{
    moveForward_ = std::clamp(forward, -1.0f, 1.0f);
    moveStrafe_ = std::clamp(strafe, -1.0f, 1.0f);
}

void PreviewWorld::SetYawPitch(float yaw, float pitch)
{
    yaw_ = yaw;
    pitch_ = std::clamp(pitch, -kMaxPitch, kMaxPitch);
}

void PreviewWorld::RequestJump()
{
    jumpRequested_ = true;
}

void PreviewWorld::AddChat(std::string line)
{
    chat_.push_back(std::move(line));
    if (chat_.size() > kMaxChatLines) chat_.erase(chat_.begin(), chat_.end() - static_cast<std::ptrdiff_t>(kMaxChatLines));
}

void PreviewWorld::GiveItem(const std::string& id)
{
    const auto existing = std::find_if(inventory_.begin(), inventory_.end(), [&](const PreviewItemStack& stack) { return stack.id == id; });
    if (existing == inventory_.end()) inventory_.push_back({id, 1});
    else ++existing->count;
}

void PreviewWorld::SetVariable(const std::string& name, double value)
{
    variables_[name] = value;
}

double PreviewWorld::Variable(const std::string& name) const
{
    const auto found = variables_.find(name);
    return found == variables_.end() ? 0.0 : found->second;
}

bool PreviewWorld::SetBlock(int x, int y, int z, BlockId block)
{
    return PlaceBlock(x, y, z, block);
}

BlockId PreviewWorld::GetBlock(int x, int y, int z) const
{
    return scene_.World().GetBlock({x, y, z});
}

void PreviewWorld::Substep(float fixedDeltaSeconds)
{
    const PreviewCameraBasis basis = PreviewCameraBasisFromYawPitch(yaw_, pitch_);
    float wishX = basis.flatForwardX * moveForward_ + basis.rightX * moveStrafe_;
    float wishZ = basis.flatForwardZ * moveForward_ + basis.rightZ * moveStrafe_;
    const float wishLength = std::sqrt(wishX * wishX + wishZ * wishZ);
    if (wishLength > 1.0f)
    {
        wishX /= wishLength;
        wishZ /= wishLength;
    }
    MoveX(wishX * kWalkSpeed * fixedDeltaSeconds);
    MoveZ(wishZ * kWalkSpeed * fixedDeltaSeconds);

    velocityY_ -= kGravity * fixedDeltaSeconds;
    if (jumpRequested_ && onGround_)
    {
        velocityY_ = kJumpSpeed;
        onGround_ = false;
    }
    jumpRequested_ = false;
    MoveY(velocityY_ * fixedDeltaSeconds);
}

void PreviewWorld::RebuildMeshes()
{
    for (const ChunkPosition& chunk : scene_.World().ConsumeDirtyChunks())
    {
        meshes_.erase(std::remove_if(meshes_.begin(), meshes_.end(), [&](const VoxelChunkMesh& mesh) { return SameChunk(mesh.chunk, chunk); }), meshes_.end());
        if (!scene_.World().HasChunk(chunk)) continue;
        VoxelChunkMesh mesh = scene_.World().BuildChunkMesh(chunk);
        if (!mesh.indices.empty()) meshes_.push_back(std::move(mesh));
    }
}

bool PreviewWorld::IsSolid(int x, int y, int z) const
{
    const BlockId block = scene_.World().GetBlock({x, y, z});
    if (block == 0) return false;
    const EngineBlockDefinition* definition = scene_.Blocks().Find(block);
    return definition == nullptr || definition->solid;
}

bool PreviewWorld::VolumeSolid(int x0, int x1, int y0, int y1, int z0, int z1) const
{
    if (x1 < x0 || y1 < y0 || z1 < z0) return false;
    for (int y = y0; y <= y1; ++y)
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x)
                if (IsSolid(x, y, z)) return true;
    return false;
}

void PreviewWorld::MoveX(float delta)
{
    if (delta == 0.0f) return;
    const float start = feetX_;
    const int y0 = FloorToInt(feetY_);
    const int y1 = FloorToInt(feetY_ + kPlayerHeight - kFaceEpsilon);
    const int z0 = FloorToInt(feetZ_ - kPlayerHalfWidth);
    const int z1 = FloorToInt(feetZ_ + kPlayerHalfWidth - kFaceEpsilon);
    if (delta > 0.0f)
    {
        const int first = FloorToInt(start + kPlayerHalfWidth - kFaceEpsilon) + 1;
        const int last = FloorToInt(start + delta + kPlayerHalfWidth - kFaceEpsilon);
        for (int blockX = first; blockX <= last; ++blockX)
        {
            if (VolumeSolid(blockX, blockX, y0, y1, z0, z1))
            {
                feetX_ = static_cast<float>(blockX) - kPlayerHalfWidth - kContactGap;
                return;
            }
        }
    }
    else
    {
        const int first = FloorToInt(start - kPlayerHalfWidth) - 1;
        const int last = FloorToInt(start + delta - kPlayerHalfWidth);
        for (int blockX = first; blockX >= last; --blockX)
        {
            if (VolumeSolid(blockX, blockX, y0, y1, z0, z1))
            {
                feetX_ = static_cast<float>(blockX + 1) + kPlayerHalfWidth + kContactGap;
                return;
            }
        }
    }
    feetX_ = start + delta;
}

void PreviewWorld::MoveZ(float delta)
{
    if (delta == 0.0f) return;
    const float start = feetZ_;
    const int y0 = FloorToInt(feetY_);
    const int y1 = FloorToInt(feetY_ + kPlayerHeight - kFaceEpsilon);
    const int x0 = FloorToInt(feetX_ - kPlayerHalfWidth);
    const int x1 = FloorToInt(feetX_ + kPlayerHalfWidth - kFaceEpsilon);
    if (delta > 0.0f)
    {
        const int first = FloorToInt(start + kPlayerHalfWidth - kFaceEpsilon) + 1;
        const int last = FloorToInt(start + delta + kPlayerHalfWidth - kFaceEpsilon);
        for (int blockZ = first; blockZ <= last; ++blockZ)
        {
            if (VolumeSolid(x0, x1, y0, y1, blockZ, blockZ))
            {
                feetZ_ = static_cast<float>(blockZ) - kPlayerHalfWidth - kContactGap;
                return;
            }
        }
    }
    else
    {
        const int first = FloorToInt(start - kPlayerHalfWidth) - 1;
        const int last = FloorToInt(start + delta - kPlayerHalfWidth);
        for (int blockZ = first; blockZ >= last; --blockZ)
        {
            if (VolumeSolid(x0, x1, y0, y1, blockZ, blockZ))
            {
                feetZ_ = static_cast<float>(blockZ + 1) + kPlayerHalfWidth + kContactGap;
                return;
            }
        }
    }
    feetZ_ = start + delta;
}

void PreviewWorld::MoveY(float delta)
{
    onGround_ = false;
    if (delta == 0.0f) return;
    const int x0 = FloorToInt(feetX_ - kPlayerHalfWidth);
    const int x1 = FloorToInt(feetX_ + kPlayerHalfWidth - kFaceEpsilon);
    const int z0 = FloorToInt(feetZ_ - kPlayerHalfWidth);
    const int z1 = FloorToInt(feetZ_ + kPlayerHalfWidth - kFaceEpsilon);
    if (delta > 0.0f)
    {
        const float start = feetY_;
        const int first = FloorToInt(start + kPlayerHeight - kFaceEpsilon) + 1;
        const int last = FloorToInt(start + delta + kPlayerHeight - kFaceEpsilon);
        for (int blockY = first; blockY <= last; ++blockY)
        {
            if (VolumeSolid(x0, x1, blockY, blockY, z0, z1))
            {
                feetY_ = static_cast<float>(blockY) - kPlayerHeight - kContactGap;
                velocityY_ = 0.0f;
                return;
            }
        }
        feetY_ = start + delta;
        return;
    }

    const float newFeet = feetY_ + delta;
    const int yStart = FloorToInt(feetY_ - kFaceEpsilon);
    const int yEnd = FloorToInt(newFeet);
    for (int blockY = yStart; blockY >= yEnd; --blockY)
    {
        if (VolumeSolid(x0, x1, blockY, blockY, z0, z1))
        {
            feetY_ = static_cast<float>(blockY + 1);
            velocityY_ = 0.0f;
            onGround_ = true;
            return;
        }
    }
    feetY_ = newFeet;
}
}
