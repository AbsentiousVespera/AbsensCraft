#pragma once

#include "engine_block_catalog.h"
#include "voxel_engine.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace absenscraft
{
    using EngineObjectId = uint64_t;

    struct EngineTransform
    {
        float position[3]{0.0f,0.0f,0.0f};
        float rotation[4]{0.0f,0.0f,0.0f,1.0f}; // Quaternion (x, y, z, w).
        float scale[3]{1.0f,1.0f,1.0f};
    };

    struct EngineObject
    {
        EngineObjectId id = 0;
        std::string name;
        EngineTransform transform;
        bool enabled = true;
    };

    struct SceneResult
    {
        bool ok = false;
        std::string code;
        std::string message;
    };

    // Engine-owned scene data, independent of editor widgets and ImGui.
    // Object IDs remain stable until the scene is cleared. Pointers returned
    // from lookup are short-lived and must not be kept across scene mutations.
    class EngineScene
    {
    public:
        explicit EngineScene(std::string name = "Untitled Scene");
        static EngineScene Load(const std::filesystem::path& path);
        void Save(const std::filesystem::path& path) const;

        EngineObjectId CreateObject(std::string name);
        SceneResult DestroyObject(EngineObjectId id);
        SceneResult SetTransform(EngineObjectId id, EngineTransform transform);
        SceneResult SetEnabled(EngineObjectId id, bool enabled);
        const EngineObject* FindObject(EngineObjectId id) const;
        const std::vector<EngineObject>& Objects() const { return objects_; }

        const std::string& Name() const { return name_; }
        void SetName(std::string name);
        uint64_t Revision() const { return revision_; }
        void Clear();

        VoxelWorld& World() { return world_; }
        const VoxelWorld& World() const { return world_; }
        EngineBlockCatalog& Blocks() { return blocks_; }
        const EngineBlockCatalog& Blocks() const { return blocks_; }

    private:
        std::string name_;
        std::vector<EngineObject> objects_;
        VoxelWorld world_;
        EngineBlockCatalog blocks_;
        EngineObjectId nextObjectId_ = 1;
        uint64_t revision_ = 0;
        EngineObject* FindMutableObject(EngineObjectId id);
    };
}
