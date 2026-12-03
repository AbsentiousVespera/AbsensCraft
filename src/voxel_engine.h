#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace absenscraft
{
    using BlockId = uint16_t;

    struct WorldPosition
    {
        int32_t x = 0;
        int32_t y = 0;
        int32_t z = 0;
        bool operator==(const WorldPosition& other) const
        {
            return x == other.x && y == other.y && z == other.z;
        }
    };

    struct ChunkPosition
    {
        int32_t x = 0;
        int32_t y = 0;
        int32_t z = 0;
        bool operator==(const ChunkPosition& other) const
        {
            return x == other.x && y == other.y && z == other.z;
        }
    };

    struct ChunkPositionHash
    {
        size_t operator()(const ChunkPosition& position) const noexcept;
    };

    struct VoxelMeshVertex
    {
        float x = 0;
        float y = 0;
        float z = 0;
        float nx = 0;
        float ny = 0;
        float nz = 0;
        BlockId material = 0;
    };

    struct VoxelChunkMesh
    {
        ChunkPosition chunk;
        std::vector<VoxelMeshVertex> vertices;
        std::vector<uint32_t> indices;
        size_t quadCount = 0;
    };

    struct WorldBlock
    {
        WorldPosition position;
        BlockId block = 0;
    };

    // Runtime storage for an unbounded, sparse voxel world. Chunk ownership and
    // rendering are deliberately separate: callers consume dirty chunks and
    // build meshes on the thread that owns their graphics context.
    class VoxelWorld
    {
    public:
        static constexpr int ChunkSize = 64;
        static constexpr size_t CellsPerChunk = ChunkSize * ChunkSize * ChunkSize;

        BlockId GetBlock(WorldPosition position) const;
        bool SetBlock(WorldPosition position, BlockId block);
        bool HasChunk(ChunkPosition position) const;
        size_t ChunkCount() const { return chunks_.size(); }
        std::vector<WorldBlock> OccupiedBlocks() const;

        // Returns and clears chunks whose render mesh must be rebuilt.
        std::vector<ChunkPosition> ConsumeDirtyChunks();
        VoxelChunkMesh BuildChunkMesh(ChunkPosition position) const;

    private:
        struct Chunk
        {
            std::array<BlockId, CellsPerChunk> cells{};
            size_t solidCount = 0;
        };

        std::unordered_map<ChunkPosition, Chunk, ChunkPositionHash> chunks_;
        std::unordered_set<ChunkPosition, ChunkPositionHash> dirtyChunks_;

        static ChunkPosition ToChunk(WorldPosition position);
        static size_t ToIndex(WorldPosition position);
        static bool OffsetChunk(ChunkPosition source, int axis, int amount, ChunkPosition& result);
        void MarkDirty(ChunkPosition position);
    };
}
