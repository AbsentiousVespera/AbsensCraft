#include "voxel_engine.h"

#include <algorithm>
#include <array>
#include <limits>

namespace absenscraft
{
namespace
{
    int32_t FloorDiv(int32_t value, int32_t divisor)
    {
        int32_t quotient = value / divisor;
        const int32_t remainder = value % divisor;
        if (remainder < 0) --quotient;
        return quotient;
    }

    int32_t LocalCoord(int32_t value)
    {
        int32_t remainder = value % VoxelWorld::ChunkSize;
        return remainder < 0 ? remainder + VoxelWorld::ChunkSize : remainder;
    }

    uint64_t Mix(uint64_t value)
    {
        value ^= value >> 30;
        value *= 0xbf58476d1ce4e5b9ull;
        value ^= value >> 27;
        value *= 0x94d049bb133111ebull;
        return value ^ (value >> 31);
    }

    constexpr int FaceNormals[6][3] = {
        {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}
    };

    constexpr int FaceCorners[6][4][3] = {
        {{1,0,0},{1,1,0},{1,1,1},{1,0,1}},
        {{0,0,1},{0,1,1},{0,1,0},{0,0,0}},
        {{0,1,0},{0,1,1},{1,1,1},{1,1,0}},
        {{0,0,1},{0,0,0},{1,0,0},{1,0,1}},
        {{0,0,1},{1,0,1},{1,1,1},{0,1,1}},
        {{1,0,0},{0,0,0},{0,1,0},{1,1,0}}
    };

    bool NeighborPosition(WorldPosition origin, const int normal[3], WorldPosition& neighbor)
    {
        const int64_t x = static_cast<int64_t>(origin.x) + normal[0];
        const int64_t y = static_cast<int64_t>(origin.y) + normal[1];
        const int64_t z = static_cast<int64_t>(origin.z) + normal[2];
        if (x < std::numeric_limits<int32_t>::min() || x > std::numeric_limits<int32_t>::max() ||
            y < std::numeric_limits<int32_t>::min() || y > std::numeric_limits<int32_t>::max() ||
            z < std::numeric_limits<int32_t>::min() || z > std::numeric_limits<int32_t>::max()) return false;
        neighbor = {static_cast<int32_t>(x), static_cast<int32_t>(y), static_cast<int32_t>(z)};
        return true;
    }
}

size_t ChunkPositionHash::operator()(const ChunkPosition& position) const noexcept
{
    const uint64_t x = Mix(static_cast<uint32_t>(position.x));
    const uint64_t y = Mix(static_cast<uint32_t>(position.y) + 0x9e3779b9u);
    const uint64_t z = Mix(static_cast<uint32_t>(position.z) + 0x85ebca6bu);
    return static_cast<size_t>(x ^ (y << 1) ^ (z << 7));
}

ChunkPosition VoxelWorld::ToChunk(WorldPosition position)
{
    return {FloorDiv(position.x, ChunkSize), FloorDiv(position.y, ChunkSize), FloorDiv(position.z, ChunkSize)};
}

size_t VoxelWorld::ToIndex(WorldPosition position)
{
    const size_t x = static_cast<size_t>(LocalCoord(position.x));
    const size_t y = static_cast<size_t>(LocalCoord(position.y));
    const size_t z = static_cast<size_t>(LocalCoord(position.z));
    return x + ChunkSize * (y + ChunkSize * z);
}

BlockId VoxelWorld::GetBlock(WorldPosition position) const
{
    const auto found = chunks_.find(ToChunk(position));
    return found == chunks_.end() ? 0 : found->second.cells[ToIndex(position)];
}

bool VoxelWorld::HasChunk(ChunkPosition position) const
{
    return chunks_.find(position) != chunks_.end();
}

std::vector<WorldBlock> VoxelWorld::OccupiedBlocks() const
{
    std::vector<WorldBlock> blocks;
    size_t count=0;
    for(const auto& entry:chunks_) count+=entry.second.solidCount;
    blocks.reserve(count);
    for(const auto& entry:chunks_)
    {
        const ChunkPosition chunk=entry.first;
        const int64_t baseX=static_cast<int64_t>(chunk.x)*ChunkSize;
        const int64_t baseY=static_cast<int64_t>(chunk.y)*ChunkSize;
        const int64_t baseZ=static_cast<int64_t>(chunk.z)*ChunkSize;
        for(int z=0;z<ChunkSize;++z)
            for(int y=0;y<ChunkSize;++y)
                for(int x=0;x<ChunkSize;++x)
                {
                    const BlockId block=entry.second.cells[static_cast<size_t>(x+ChunkSize*(y+ChunkSize*z))];
                    if(block!=0) blocks.push_back({
                        {static_cast<int32_t>(baseX+x),static_cast<int32_t>(baseY+y),static_cast<int32_t>(baseZ+z)},block});
                }
    }
    std::sort(blocks.begin(),blocks.end(),[](const WorldBlock& a,const WorldBlock& b)
    {
        if(a.position.z!=b.position.z) return a.position.z<b.position.z;
        if(a.position.y!=b.position.y) return a.position.y<b.position.y;
        return a.position.x<b.position.x;
    });
    return blocks;
}

void VoxelWorld::MarkDirty(ChunkPosition position)
{
    dirtyChunks_.insert(position);
}

bool VoxelWorld::OffsetChunk(ChunkPosition source, int axis, int amount, ChunkPosition& result)
{
    int32_t* component = axis == 0 ? &source.x : axis == 1 ? &source.y : &source.z;
    const int64_t offset = static_cast<int64_t>(*component) + amount;
    if (offset < std::numeric_limits<int32_t>::min() || offset > std::numeric_limits<int32_t>::max()) return false;
    *component = static_cast<int32_t>(offset);
    result = source;
    return true;
}

bool VoxelWorld::SetBlock(WorldPosition position, BlockId block)
{
    const ChunkPosition chunkPosition = ToChunk(position);
    auto found = chunks_.find(chunkPosition);
    const BlockId before = found == chunks_.end() ? 0 : found->second.cells[ToIndex(position)];
    if (before == block) return false;

    if (block != 0)
    {
        if (found == chunks_.end()) found = chunks_.emplace(chunkPosition, Chunk{}).first;
        found->second.cells[ToIndex(position)] = block;
        ++found->second.solidCount;
    }
    else
    {
        found->second.cells[ToIndex(position)] = 0;
        --found->second.solidCount;
        if (found->second.solidCount == 0) chunks_.erase(found);
    }

    MarkDirty(chunkPosition);
    const int local[3] = {LocalCoord(position.x), LocalCoord(position.y), LocalCoord(position.z)};
    for (int axis = 0; axis < 3; ++axis)
    {
        if (local[axis] == 0)
        {
            ChunkPosition neighbor;
            if (OffsetChunk(chunkPosition, axis, -1, neighbor)) MarkDirty(neighbor);
        }
        if (local[axis] == ChunkSize - 1)
        {
            ChunkPosition neighbor;
            if (OffsetChunk(chunkPosition, axis, 1, neighbor)) MarkDirty(neighbor);
        }
    }
    return true;
}

std::vector<ChunkPosition> VoxelWorld::ConsumeDirtyChunks()
{
    std::vector<ChunkPosition> result;
    result.reserve(dirtyChunks_.size());
    for (const ChunkPosition& position : dirtyChunks_) result.push_back(position);
    dirtyChunks_.clear();
    return result;
}

VoxelChunkMesh VoxelWorld::BuildChunkMesh(ChunkPosition position) const
{
    VoxelChunkMesh mesh;
    mesh.chunk = position;
    const auto chunk = chunks_.find(position);
    if (chunk == chunks_.end()) return mesh;
    mesh.vertices.reserve(chunk->second.solidCount * 12);
    mesh.indices.reserve(chunk->second.solidCount * 18);

    const int64_t baseX = static_cast<int64_t>(position.x) * ChunkSize;
    const int64_t baseY = static_cast<int64_t>(position.y) * ChunkSize;
    const int64_t baseZ = static_cast<int64_t>(position.z) * ChunkSize;
    for (int z = 0; z < ChunkSize; ++z)
        for (int y = 0; y < ChunkSize; ++y)
            for (int x = 0; x < ChunkSize; ++x)
            {
                const BlockId material = chunk->second.cells[static_cast<size_t>(x + ChunkSize * (y + ChunkSize * z))];
                if (material == 0) continue;
                const WorldPosition world{
                    static_cast<int32_t>(baseX + x),
                    static_cast<int32_t>(baseY + y),
                    static_cast<int32_t>(baseZ + z)
                };
                for (int face = 0; face < 6; ++face)
                {
                    WorldPosition neighbor;
                    if (NeighborPosition(world, FaceNormals[face], neighbor) && GetBlock(neighbor) != 0) continue;
                    const uint32_t first = static_cast<uint32_t>(mesh.vertices.size());
                    for (int corner = 0; corner < 4; ++corner)
                    {
                        mesh.vertices.push_back({
                            static_cast<float>(x + FaceCorners[face][corner][0]),
                            static_cast<float>(y + FaceCorners[face][corner][1]),
                            static_cast<float>(z + FaceCorners[face][corner][2]),
                            static_cast<float>(FaceNormals[face][0]),
                            static_cast<float>(FaceNormals[face][1]),
                            static_cast<float>(FaceNormals[face][2]),
                            material
                        });
                    }
                    mesh.indices.insert(mesh.indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
                    ++mesh.quadCount;
                }
            }
    return mesh;
}
}
