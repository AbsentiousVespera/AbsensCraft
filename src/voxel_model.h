#pragma once

#include <cstdint>
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace absenscraft
{
    struct VoxelCoord
    {
        int x = 0, y = 0, z = 0;
        bool operator==(const VoxelCoord& other) const { return x == other.x && y == other.y && z == other.z; }
    };

    struct VoxelDimensions { int x = 32, y = 32, z = 32; };
    struct VoxelBounds
    {
        bool empty = true;
        VoxelCoord min;
        VoxelCoord max;
    };
    struct VoxelMaterial
    {
        uint16_t id = 1;
        std::string name = "Stone";
        uint32_t rgba = 0x8a929dff;
    };
    struct VoxelValue
    {
        VoxelCoord position;
        uint16_t material = 0;
    };
    struct VoxelEdit
    {
        VoxelCoord position;
        uint16_t material = 0; // 0 removes the voxel; non-zero IDs place or paint it.
    };
    struct VoxelResult
    {
        bool ok = false;
        std::string code;
        std::string message;
        size_t affected = 0;
    };

    class VoxelModel
    {
    public:
        static constexpr uint64_t MaxCells = 32ull * 1024ull * 1024ull;
        static VoxelModel Create(std::string id, std::string name, VoxelDimensions dimensions);
        static VoxelModel Deserialize(const std::string& json);
        static VoxelModel Load(const std::filesystem::path& path);

        std::string Serialize(bool pretty = true) const;
        void Save(const std::filesystem::path& path) const;
        VoxelResult Validate() const;
        VoxelResult Resize(VoxelDimensions dimensions);
        VoxelResult SetOrigin(VoxelCoord origin);
        VoxelResult ApplyBatch(const std::vector<VoxelEdit>& edits);
        VoxelResult SetVoxel(VoxelCoord position, uint16_t material);
        VoxelResult RemoveVoxel(VoxelCoord position);
        VoxelResult SetVoxelMaterial(VoxelCoord position, uint16_t material);
        VoxelResult Undo();
        VoxelResult Redo();
        VoxelResult AddMaterial(VoxelMaterial material);

        uint16_t GetVoxel(VoxelCoord position) const;
        VoxelBounds Bounds() const;
        std::vector<VoxelValue> QueryVoxels(VoxelCoord min, VoxelCoord max, size_t limit, bool& truncated) const;
        uint64_t VoxelCount() const;
        uint64_t CellCount() const;
        uint64_t Revision() const { return revision_; }
        bool CanUndo() const { return historyCursor_ > 0; }
        bool CanRedo() const { return historyCursor_ < history_.size(); }
        void ClearHistory() { history_.clear(); historyCursor_ = 0; }
        bool Contains(VoxelCoord position) const;
        const std::string& Id() const { return id_; }
        const std::string& Name() const { return name_; }
        const VoxelDimensions& Dimensions() const { return dimensions_; }
        const VoxelCoord& Origin() const { return origin_; }
        const std::vector<VoxelMaterial>& Materials() const { return materials_; }

    private:
        struct Change { size_t index; uint16_t before; uint16_t after; };
        struct HistoryEntry
        {
            bool resized = false;
        bool originChanged = false;
            VoxelDimensions beforeDimensions, afterDimensions;
        VoxelCoord beforeOrigin, afterOrigin;
            std::vector<uint16_t> beforeCells, afterCells;
            std::vector<Change> changes;
        };
        std::string id_ = "voxel-model";
        std::string name_ = "Untitled Voxel Model";
        VoxelDimensions dimensions_;
        VoxelCoord origin_;
        std::vector<VoxelMaterial> materials_{{1, "Stone", 0xff8a929d}};
        std::vector<uint16_t> cells_;
        uint64_t voxelCount_ = 0;
        uint64_t revision_ = 0;
        mutable uint64_t boundsRevision_ = UINT64_MAX;
        mutable VoxelBounds cachedBounds_;
        std::vector<HistoryEntry> history_;
        size_t historyCursor_ = 0;

        size_t Index(VoxelCoord position) const;
        bool HasMaterial(uint16_t id) const;
        void PushHistory(HistoryEntry entry);
    };

    void ExportVoxelObj(const VoxelModel& model, const std::filesystem::path& path);
}
