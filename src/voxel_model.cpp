#include "voxel_model.h"
#include "json_value.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

namespace absenscraft
{
namespace
{
    constexpr int MaxAxis = 2048;
    constexpr size_t MaxBatch = 1'000'000;

    uint64_t CellCountFor(VoxelDimensions dimensions)
    {
        if (dimensions.x <= 0 || dimensions.y <= 0 || dimensions.z <= 0 ||
            dimensions.x > MaxAxis || dimensions.y > MaxAxis || dimensions.z > MaxAxis)
            throw std::invalid_argument("dimensions must be between 1 and 2048 on each axis");
        const uint64_t count = static_cast<uint64_t>(dimensions.x) * static_cast<uint64_t>(dimensions.y) * static_cast<uint64_t>(dimensions.z);
        if (count > VoxelModel::MaxCells) throw std::invalid_argument("grid exceeds the 32-million-cell safety limit");
        return count;
    }

    int ReadInt(const JsonValue* value, const char* field)
    {
        if (!value || !std::holds_alternative<double>(value->value)) throw std::runtime_error(std::string("Missing or invalid integer field: ") + field);
        const double number = value->NumberOr();
        if (number < static_cast<double>(std::numeric_limits<int>::min()) || number > static_cast<double>(std::numeric_limits<int>::max()) || number != static_cast<double>(static_cast<int>(number)))
            throw std::runtime_error(std::string("Expected an integer for field: ") + field);
        return static_cast<int>(number);
    }

    uint32_t ReadU32(const JsonValue* value, const char* field)
    {
        if (!value || !std::holds_alternative<double>(value->value)) throw std::runtime_error(std::string("Missing or invalid integer field: ") + field);
        const double number = value->NumberOr();
        if (number < 0.0 || number > static_cast<double>(std::numeric_limits<uint32_t>::max()) || number != std::floor(number))
            throw std::runtime_error(std::string("Expected a non-negative 32-bit integer for field: ") + field);
        return static_cast<uint32_t>(number);
    }

    JsonValue CoordJson(VoxelCoord coord)
    {
        return JsonValue::Array{coord.x, coord.y, coord.z};
    }

    VoxelCoord ReadCoord(const JsonValue* value, const char* field)
    {
        const auto* array = value ? value->AsArray() : nullptr;
        if (!array || array->size() != 3) throw std::runtime_error(std::string("Expected [x,y,z] for field: ") + field);
        return {ReadInt(&(*array)[0], field), ReadInt(&(*array)[1], field), ReadInt(&(*array)[2], field)};
    }

    std::string ReadString(const JsonValue* value, const char* field)
    {
        if (!value || !std::holds_alternative<std::string>(value->value)) throw std::runtime_error(std::string("Missing or invalid string field: ") + field);
        return value->StringOr();
    }
}

VoxelModel VoxelModel::Create(std::string id, std::string name, VoxelDimensions dimensions)
{
    const uint64_t count = CellCountFor(dimensions);
    if (id.empty()) throw std::invalid_argument("model id must not be empty");
    if (name.empty()) throw std::invalid_argument("model name must not be empty");
    VoxelModel model;
    model.id_ = std::move(id);
    model.name_ = std::move(name);
    model.dimensions_ = dimensions;
    model.cells_.assign(static_cast<size_t>(count), 0);
    return model;
}

uint64_t VoxelModel::CellCount() const
{
    return static_cast<uint64_t>(dimensions_.x) * static_cast<uint64_t>(dimensions_.y) * static_cast<uint64_t>(dimensions_.z);
}

size_t VoxelModel::Index(VoxelCoord p) const
{
    return static_cast<size_t>(p.x) + static_cast<size_t>(dimensions_.x) * (static_cast<size_t>(p.y) + static_cast<size_t>(dimensions_.y) * static_cast<size_t>(p.z));
}

bool VoxelModel::Contains(VoxelCoord p) const
{
    return p.x >= 0 && p.y >= 0 && p.z >= 0 && p.x < dimensions_.x && p.y < dimensions_.y && p.z < dimensions_.z;
}

bool VoxelModel::HasMaterial(uint16_t id) const
{
    return std::any_of(materials_.begin(), materials_.end(), [id](const VoxelMaterial& material) { return material.id == id; });
}

uint16_t VoxelModel::GetVoxel(VoxelCoord position) const
{
    if (!Contains(position)) return 0;
    return cells_[Index(position)];
}

VoxelResult VoxelModel::ApplyBatch(const std::vector<VoxelEdit>& edits)
{
    if (edits.empty()) return {true, "Ok", "No changes requested."};
    if (edits.size() > MaxBatch) return {false, "BatchTooLarge", "Batch is limited to one million edits."};
    std::map<size_t, Change> changes;
    for (const VoxelEdit& edit : edits)
    {
        if (!Contains(edit.position)) return {false, "OutOfBounds", "A voxel coordinate is outside the grid; no changes were applied."};
        if (edit.material != 0 && !HasMaterial(edit.material)) return {false, "UnknownMaterial", "A batch references a material not present in the model palette; no changes were applied."};
        const size_t index = Index(edit.position);
        const auto found = changes.find(index);
        const uint16_t before = found == changes.end() ? cells_[index] : found->second.after;
        if (before == edit.material) continue;
        if (found == changes.end()) changes.emplace(index, Change{index, cells_[index], edit.material});
        else found->second.after = edit.material;
    }
    HistoryEntry entry;
    for (const auto& item : changes)
        if (item.second.before != item.second.after) entry.changes.push_back(item.second);
    if (entry.changes.empty()) return {true, "Ok", "Model already matches the requested edits."};
    for (const Change& change : entry.changes)
    {
        if (change.before == 0 && change.after != 0) ++voxelCount_;
        else if (change.before != 0 && change.after == 0) --voxelCount_;
        cells_[change.index] = change.after;
    }
    ++revision_;
    const size_t affected=entry.changes.size();
    PushHistory(std::move(entry));
    return {true, "Ok", "Batch applied.", affected};
}

VoxelResult VoxelModel::SetVoxel(VoxelCoord position, uint16_t material)
{
    if (material == 0) return {false, "InvalidMaterial", "Material 0 represents empty space; use RemoveVoxel to clear a cell."};
    return ApplyBatch({VoxelEdit{position, material}});
}

VoxelResult VoxelModel::RemoveVoxel(VoxelCoord position)
{
    return ApplyBatch({VoxelEdit{position, 0}});
}

VoxelResult VoxelModel::SetVoxelMaterial(VoxelCoord position, uint16_t material)
{
    if (!Contains(position)) return {false, "OutOfBounds", "Voxel coordinate is outside the grid."};
    if (GetVoxel(position) == 0) return {false, "EmptyVoxel", "Cannot paint an empty grid cell."};
    return SetVoxel(position, material);
}

void VoxelModel::PushHistory(HistoryEntry entry)
{
    if (historyCursor_ < history_.size()) history_.erase(history_.begin() + static_cast<std::ptrdiff_t>(historyCursor_), history_.end());
    history_.push_back(std::move(entry));
    constexpr size_t MaxHistory = 128;
    if (history_.size() > MaxHistory) history_.erase(history_.begin());
    historyCursor_ = history_.size();
}

VoxelResult VoxelModel::Undo()
{
    if (historyCursor_ == 0) return {false, "NothingToUndo", "There are no edits to undo."};
    const HistoryEntry& entry = history_[--historyCursor_];
    if (entry.resized) { dimensions_ = entry.beforeDimensions; cells_ = entry.beforeCells; voxelCount_=static_cast<uint64_t>(std::count_if(cells_.begin(),cells_.end(),[](uint16_t v){return v!=0;})); }
    else if (entry.originChanged) origin_ = entry.beforeOrigin;
    else for (auto it = entry.changes.rbegin(); it != entry.changes.rend(); ++it)
    {
        if (it->after == 0 && it->before != 0) ++voxelCount_;
        else if (it->after != 0 && it->before == 0) --voxelCount_;
        cells_[it->index] = it->before;
    }
    ++revision_;
    return {true, "Ok", "Last operation undone."};
}

VoxelResult VoxelModel::Redo()
{
    if (historyCursor_ >= history_.size()) return {false, "NothingToRedo", "There are no edits to redo."};
    const HistoryEntry& entry = history_[historyCursor_++];
    if (entry.resized) { dimensions_ = entry.afterDimensions; cells_ = entry.afterCells; voxelCount_=static_cast<uint64_t>(std::count_if(cells_.begin(),cells_.end(),[](uint16_t v){return v!=0;})); }
    else if (entry.originChanged) origin_ = entry.afterOrigin;
    else for (const Change& change : entry.changes)
    {
        if (change.before == 0 && change.after != 0) ++voxelCount_;
        else if (change.before != 0 && change.after == 0) --voxelCount_;
        cells_[change.index] = change.after;
    }
    ++revision_;
    return {true, "Ok", "Last operation redone."};
}

VoxelResult VoxelModel::Resize(VoxelDimensions dimensions)
{
    uint64_t newCount = 0;
    try { newCount = CellCountFor(dimensions); }
    catch (const std::exception& e) { return {false, "InvalidDimensions", e.what()}; }
    if (dimensions.x == dimensions_.x && dimensions.y == dimensions_.y && dimensions.z == dimensions_.z)
        return {true, "Ok", "Grid dimensions are unchanged."};
    std::vector<uint16_t> resized(static_cast<size_t>(newCount), 0);
    const int copyX = std::min(dimensions.x, dimensions_.x);
    const int copyY = std::min(dimensions.y, dimensions_.y);
    const int copyZ = std::min(dimensions.z, dimensions_.z);
    for (int z = 0; z < copyZ; ++z)
        for (int y = 0; y < copyY; ++y)
            for (int x = 0; x < copyX; ++x)
                resized[static_cast<size_t>(x) + static_cast<size_t>(dimensions.x) * (static_cast<size_t>(y) + static_cast<size_t>(dimensions.y) * z)] = GetVoxel({x, y, z});
    HistoryEntry entry;
    entry.resized = true;
    entry.beforeDimensions = dimensions_;
    entry.afterDimensions = dimensions;
    entry.beforeCells = cells_;
    entry.afterCells = resized;
    dimensions_ = dimensions;
    cells_ = std::move(resized);
    voxelCount_=static_cast<uint64_t>(std::count_if(cells_.begin(),cells_.end(),[](uint16_t v){return v!=0;}));
    ++revision_;
    PushHistory(std::move(entry));
    return {true, "Ok", "Grid resized; overlapping local coordinates were preserved."};
}

VoxelResult VoxelModel::SetOrigin(VoxelCoord origin)
{
    const int64_t endX=static_cast<int64_t>(origin.x)+dimensions_.x;
    const int64_t endY=static_cast<int64_t>(origin.y)+dimensions_.y;
    const int64_t endZ=static_cast<int64_t>(origin.z)+dimensions_.z;
    if(endX>std::numeric_limits<int>::max()||endY>std::numeric_limits<int>::max()||endZ>std::numeric_limits<int>::max())
        return {false,"InvalidOrigin","Origin plus grid dimensions must fit signed 32-bit world coordinates."};
    if (origin == origin_) return {true, "Ok", "Model origin is unchanged."};
    HistoryEntry entry;
    entry.originChanged = true;
    entry.beforeOrigin = origin_;
    entry.afterOrigin = origin;
    origin_ = origin;
    ++revision_;
    PushHistory(std::move(entry));
    return {true, "Ok", "Model origin updated."};
}

VoxelResult VoxelModel::AddMaterial(VoxelMaterial material)
{
    if (material.id == 0) return {false, "InvalidMaterial", "Material ID 0 is reserved for empty cells."};
    if (material.name.empty()) return {false, "InvalidMaterial", "Material name must not be empty."};
    if (HasMaterial(material.id)) return {false, "MaterialExists", "A material with this ID already exists."};
    materials_.push_back(std::move(material));
    std::sort(materials_.begin(), materials_.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    ++revision_;
    return {true, "Ok", "Material added to the palette."};
}

uint64_t VoxelModel::VoxelCount() const
{
    return voxelCount_;
}

VoxelBounds VoxelModel::Bounds() const
{
    if(boundsRevision_==revision_) return cachedBounds_;
    VoxelBounds bounds;
    for (int z = 0; z < dimensions_.z; ++z)
        for (int y = 0; y < dimensions_.y; ++y)
            for (int x = 0; x < dimensions_.x; ++x)
                if (GetVoxel({x, y, z}) != 0)
                {
                    const VoxelCoord p{x, y, z};
                    if (bounds.empty) { bounds.min = bounds.max = p; bounds.empty = false; }
                    else
                    {
                        bounds.min.x = std::min(bounds.min.x, x); bounds.min.y = std::min(bounds.min.y, y); bounds.min.z = std::min(bounds.min.z, z);
                        bounds.max.x = std::max(bounds.max.x, x); bounds.max.y = std::max(bounds.max.y, y); bounds.max.z = std::max(bounds.max.z, z);
                    }
                }
    cachedBounds_=bounds;
    boundsRevision_=revision_;
    return cachedBounds_;
}

std::vector<VoxelValue> VoxelModel::QueryVoxels(VoxelCoord min, VoxelCoord max, size_t limit, bool& truncated) const
{
    truncated = false;
    std::vector<VoxelValue> result;
    if (limit == 0)
    {
        for(int z=std::max(0,min.z);z<=std::min(dimensions_.z-1,max.z)&&!truncated;++z)
            for(int y=std::max(0,min.y);y<=std::min(dimensions_.y-1,max.y)&&!truncated;++y)
                for(int x=std::max(0,min.x);x<=std::min(dimensions_.x-1,max.x);++x)
                    if(GetVoxel({x,y,z})!=0){truncated=true;break;}
        return result;
    }
    for (int z = std::max(0, min.z); z <= std::min(dimensions_.z - 1, max.z); ++z)
        for (int y = std::max(0, min.y); y <= std::min(dimensions_.y - 1, max.y); ++y)
            for (int x = std::max(0, min.x); x <= std::min(dimensions_.x - 1, max.x); ++x)
            {
                const uint16_t material = GetVoxel({x, y, z});
                if (!material) continue;
                if (result.size() == limit) { truncated = true; return result; }
                result.push_back({{x, y, z}, material});
            }
    return result;
}

VoxelResult VoxelModel::Validate() const
{
    try { if (CellCountFor(dimensions_) != cells_.size()) return {false, "CorruptModel", "Cell storage does not match grid dimensions."}; }
    catch (const std::exception& e) { return {false, "CorruptModel", e.what()}; }
    if (id_.empty() || name_.empty()) return {false, "CorruptModel", "Model ID and name must not be empty."};
    if(static_cast<int64_t>(origin_.x)+dimensions_.x>std::numeric_limits<int>::max() ||
       static_cast<int64_t>(origin_.y)+dimensions_.y>std::numeric_limits<int>::max() ||
       static_cast<int64_t>(origin_.z)+dimensions_.z>std::numeric_limits<int>::max())
        return {false,"InvalidOrigin","Origin plus grid dimensions exceeds signed 32-bit world coordinates."};
    std::set<uint16_t> ids;
    for (const auto& material : materials_)
        if (material.id == 0 || material.name.empty() || !ids.insert(material.id).second)
            return {false, "CorruptPalette", "Palette IDs must be unique and nonzero, with nonempty names."};
    uint64_t countedVoxels=0;
    for (uint16_t material : cells_)
    {
        if(material!=0) ++countedVoxels;
        if (material != 0 && ids.count(material) == 0) return {false, "UnknownMaterial", "A voxel references a material missing from the palette."};
    }
    if(countedVoxels!=voxelCount_) return {false,"CorruptModel","Cached voxel count does not match cell storage."};
    return {true, "Ok", "Model is valid."};
}

std::string VoxelModel::Serialize(bool pretty) const
{
    const VoxelResult validation = Validate();
    if (!validation.ok) throw std::runtime_error(validation.message);
    JsonValue::Array materials;
    for (const auto& material : materials_)
        materials.emplace_back(JsonValue::Object{{"id", material.id}, {"name", material.name}, {"rgba", material.rgba}});
    JsonValue::Array runs;
    for (size_t i = 0; i < cells_.size();)
    {
        const uint16_t material = cells_[i];
        size_t end = i + 1;
        while (end < cells_.size() && cells_[end] == material) ++end;
        runs.emplace_back(JsonValue::Array{static_cast<double>(end - i), material});
        i = end;
    }
    JsonValue::Object root{
        {"format", "absenscraft-voxel"}, {"formatVersion", 1}, {"id", id_}, {"name", name_},
        {"dimensions", JsonValue::Array{dimensions_.x, dimensions_.y, dimensions_.z}},
        {"origin", CoordJson(origin_)}, {"palette", std::move(materials)}, {"voxelRuns", std::move(runs)}
    };
    return WriteJson(root, pretty);
}

VoxelModel VoxelModel::Deserialize(const std::string& json)
{
    const JsonValue root = ParseJson(json);
    if (ReadString(root.Find("format"), "format") != "absenscraft-voxel") throw std::runtime_error("Not an AbsensCraft voxel model.");
    if (ReadInt(root.Find("formatVersion"), "formatVersion") != 1) throw std::runtime_error("Unsupported voxel model format version.");
    const std::string id = ReadString(root.Find("id"), "id");
    const std::string name = ReadString(root.Find("name"), "name");
    const VoxelCoord d = ReadCoord(root.Find("dimensions"), "dimensions");
    VoxelModel model = Create(id, name, {d.x, d.y, d.z});
    const VoxelResult originResult=model.SetOrigin(ReadCoord(root.Find("origin"), "origin"));
    if(!originResult.ok) throw std::runtime_error(originResult.message);
    const auto* palette = root.Find("palette") ? root.Find("palette")->AsArray() : nullptr;
    if (!palette || palette->empty()) throw std::runtime_error("Model palette is missing or empty.");
    model.materials_.clear();
    for (const JsonValue& item : *palette)
    {
        VoxelMaterial material;
        const uint32_t materialId = ReadU32(item.Find("id"), "palette.id");
        if (materialId > std::numeric_limits<uint16_t>::max()) throw std::runtime_error("Palette material ID exceeds 65535.");
        material.id = static_cast<uint16_t>(materialId);
        material.name = ReadString(item.Find("name"), "palette.name");
        material.rgba = ReadU32(item.Find("rgba"), "palette.rgba");
        model.materials_.push_back(std::move(material));
    }
    const auto* runs = root.Find("voxelRuns") ? root.Find("voxelRuns")->AsArray() : nullptr;
    if (!runs) throw std::runtime_error("Model voxelRuns array is missing.");
    size_t index = 0;
    for (const JsonValue& run : *runs)
    {
        const auto* pair = run.AsArray();
        if (!pair || pair->size() != 2) throw std::runtime_error("Each voxel run must be [length, materialId].");
        const uint32_t length = ReadU32(&(*pair)[0], "voxelRuns.length");
        const uint32_t material = ReadU32(&(*pair)[1], "voxelRuns.materialId");
        if (length == 0 || material > std::numeric_limits<uint16_t>::max() || length > model.cells_.size() - index)
            throw std::runtime_error("Voxel run length or material ID is invalid.");
        std::fill_n(model.cells_.begin() + static_cast<std::ptrdiff_t>(index), length, static_cast<uint16_t>(material));
        index += length;
    }
    if (index != model.cells_.size()) throw std::runtime_error("Voxel run lengths do not match the declared grid dimensions.");
    model.voxelCount_=static_cast<uint64_t>(std::count_if(model.cells_.begin(),model.cells_.end(),[](uint16_t v){return v!=0;}));
    ++model.revision_;
    const VoxelResult validation = model.Validate();
    if (!validation.ok) throw std::runtime_error(validation.message);
    model.ClearHistory();
    return model;
}

void VoxelModel::Save(const std::filesystem::path& path) const
{
    if (path.empty()) throw std::runtime_error("Save path must not be empty.");
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) throw std::runtime_error("Could not open model file for writing.");
    const std::string contents = Serialize(true);
    file.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    file.flush();
    if (!file) throw std::runtime_error("Could not write complete model file.");
}

VoxelModel VoxelModel::Load(const std::filesystem::path& path)
{
    std::error_code sizeError;
    const uintmax_t fileSize=std::filesystem::file_size(path,sizeError);
    if(!sizeError && fileSize>512ull*1024ull*1024ull) throw std::runtime_error("Voxel model file exceeds the 512 MiB safety limit.");
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("Could not open model file.");
    std::ostringstream contents;
    contents << file.rdbuf();
    if (!file.good() && !file.eof()) throw std::runtime_error("Could not read model file.");
    return Deserialize(contents.str());
}

void ExportVoxelObj(const VoxelModel& model, const std::filesystem::path& path)
{
    const auto valid = model.Validate();
    if (!valid.ok) throw std::runtime_error(valid.message);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("Could not open OBJ export path.");
    out << "# AbsensCraft voxel mesh export\no " << model.Name() << "\n";
    uint64_t vertexBase = 1;
    const auto& dimensions = model.Dimensions();
    const auto& origin = model.Origin();
    const int offsets[6][3] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    const int corners[6][4][3] = {
        {{1,0,0},{1,1,0},{1,1,1},{1,0,1}}, {{0,0,1},{0,1,1},{0,1,0},{0,0,0}},
        {{0,1,0},{0,1,1},{1,1,1},{1,1,0}}, {{0,0,1},{0,0,0},{1,0,0},{1,0,1}},
        {{0,0,1},{1,0,1},{1,1,1},{0,1,1}}, {{1,0,0},{0,0,0},{0,1,0},{1,1,0}}
    };
    for (int z = 0; z < dimensions.z; ++z)
        for (int y = 0; y < dimensions.y; ++y)
            for (int x = 0; x < dimensions.x; ++x)
            {
                const uint16_t material = model.GetVoxel({x,y,z});
                if (material == 0) continue;
                out << "g material_" << material << "\n";
                for (int face = 0; face < 6; ++face)
                {
                    if (model.GetVoxel({x + offsets[face][0], y + offsets[face][1], z + offsets[face][2]}) != 0) continue;
                    for (int corner = 0; corner < 4; ++corner)
                        out << "v " << origin.x + x + corners[face][corner][0] << ' ' << origin.y + y + corners[face][corner][1] << ' ' << origin.z + z + corners[face][corner][2] << "\n";
                    out << "f " << vertexBase << ' ' << vertexBase + 1 << ' ' << vertexBase + 2 << "\n";
                    out << "f " << vertexBase << ' ' << vertexBase + 2 << ' ' << vertexBase + 3 << "\n";
                    vertexBase += 4;
                }
            }
    out.flush();
    if (!out) throw std::runtime_error("Could not write complete OBJ export.");
}
}
