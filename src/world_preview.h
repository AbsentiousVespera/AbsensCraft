#pragma once

#include "engine_scene.h"

#include <map>
#include <string>
#include <vector>

namespace absenscraft
{
    enum class PreviewTimeOfDay
    {
        Day,
        Noon,
        Sunset,
        Night
    };

    enum class PreviewWeather
    {
        Clear,
        Rain,
        Thunder
    };

    struct PreviewSkyColor
    {
        float r = 0.49f;
        float g = 0.70f;
        float b = 0.92f;
    };

    struct PreviewItemStack
    {
        std::string id;
        int count = 0;
    };

    PreviewSkyColor PreviewSkyColorFor(PreviewTimeOfDay time, PreviewWeather weather);
    const char* PreviewTimeName(PreviewTimeOfDay time);
    const char* PreviewWeatherName(PreviewWeather weather);

    // A small walkable world. Block coordinates match VoxelWorld: a block at
    // integer (x, y, z) fills [x, x + 1) × [y, y + 1) × [z, z + 1). The flat
    // plot uses stone at y = 0, dirt at y = 1, and grass at y = 2, so feet
    // resting on the grass sit at y = 3.
    class PreviewWorld
    {
    public:
        static constexpr int kPlotSize = 32;
        static constexpr float kPlayerHalfWidth = 0.3f;
        static constexpr float kPlayerHeight = 1.8f;
        static constexpr float kEyeHeight = 1.62f;
        static constexpr float kWalkSpeed = 4.317f;
        static constexpr float kGravity = 32.0f;
        static constexpr float kJumpSpeed = 8.4f;
        static constexpr float kMaxPitch = 1.40f;

        PreviewWorld();

        void Tick(double elapsedSeconds);
        void SetMoveInput(float forward, float strafe);
        void SetYawPitch(float yaw, float pitch);
        void RequestJump();

        float Yaw() const { return yaw_; }
        float Pitch() const { return pitch_; }
        float FeetX() const { return feetX_; }
        float FeetY() const { return feetY_; }
        float FeetZ() const { return feetZ_; }
        float EyeX() const { return feetX_; }
        float EyeY() const { return feetY_ + kEyeHeight; }
        float EyeZ() const { return feetZ_; }
        bool OnGround() const { return onGround_; }

        PreviewTimeOfDay TimeOfDay() const { return time_; }
        PreviewWeather Weather() const { return weather_; }
        void SetTimeOfDay(PreviewTimeOfDay time) { time_ = time; }
        void SetWeather(PreviewWeather weather) { weather_ = weather; }

        void AddChat(std::string line);
        const std::vector<std::string>& Chat() const { return chat_; }
        void GiveItem(const std::string& id);
        const std::vector<PreviewItemStack>& Inventory() const { return inventory_; }

        void SetVariable(const std::string& name, double value);
        double Variable(const std::string& name) const;

        bool SetBlock(int x, int y, int z, BlockId block);
        BlockId GetBlock(int x, int y, int z) const;
        bool SetNamedBlock(int x, int y, int z, const std::string& name);
        bool FillNamed(int x, int y, int z, int sizeX, int sizeY, int sizeZ, const std::string& name);

        void SetPose(float x, float y, float z, float yaw, float pitch);
        void SavePlace(const std::string& name);
        bool GoToPlace(const std::string& name);
        void BeginWorldEdit();
        void EndWorldEdit();

        void SetSanityRule(bool inRealm, double drainPerMinute);
        void LoseSanity(double amount);
        bool SanityArmed() const { return sanityArmed_; }
        double Sanity() const { return sanity_; }
        bool SanityInRealm() const { return sanityInRealm_; }
        const char* SanityStage() const;

        const std::vector<VoxelChunkMesh>& Meshes() const { return meshes_; }
        const EngineBlockCatalog& Blocks() const { return scene_.Blocks(); }

    private:
        void GenerateFlat();
        bool PlaceBlock(int x, int y, int z, BlockId block);
        bool ResolveBlock(const std::string& name, BlockId& block);
        void Substep(float fixedDeltaSeconds);
        void RebuildMeshes();
        bool IsSolid(int x, int y, int z) const;
        bool VolumeSolid(int x0, int x1, int y0, int y1, int z0, int z1) const;
        void MoveX(float delta);
        void MoveZ(float delta);
        void MoveY(float delta);

        EngineScene scene_;
        std::vector<VoxelChunkMesh> meshes_;
        float feetX_ = 16.5f;
        float feetY_ = 8.0f;
        float feetZ_ = 16.5f;
        float yaw_ = 0.0f;
        float pitch_ = 0.35f;
        float velocityY_ = 0.0f;
        float moveForward_ = 0.0f;
        float moveStrafe_ = 0.0f;
        bool onGround_ = false;
        bool jumpRequested_ = false;
        double accumulator_ = 0.0;
        PreviewTimeOfDay time_ = PreviewTimeOfDay::Day;
        PreviewWeather weather_ = PreviewWeather::Clear;
        std::vector<std::string> chat_;
        std::vector<PreviewItemStack> inventory_;
        std::map<std::string, double> variables_;
        bool sanityArmed_ = false;
        bool sanityInRealm_ = false;
        double sanity_ = 100.0;
        double sanityDrain_ = 0.0;
        double sanityAccumulator_ = 0.0;
        int editDepth_ = 0;
        bool blocksDirty_ = false;
    };
}
