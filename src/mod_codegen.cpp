#include "mod_codegen.h"

#include "voxel_model.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <set>
#include <sstream>

namespace absenscraft
{
namespace
{
std::string Field(const ProcedureBlock& block, const char* name, const std::string& fallback = {})
{
    const auto it = block.fields.find(name);
    if (it == block.fields.end()) return fallback;
    if (const auto* value = std::get_if<std::string>(&it->second.value)) return *value;
    if (const auto* value = std::get_if<double>(&it->second.value))
    {
        std::ostringstream text;
        text.precision(15);
        text << *value;
        return text.str();
    }
    if (const auto* value = std::get_if<bool>(&it->second.value)) return *value ? "true" : "false";
    return fallback;
}

bool ValidId(const std::string& id)
{
    if (id.empty() || id.size() > 64 || !std::islower(static_cast<unsigned char>(id.front()))) return false;
    return std::all_of(id.begin(), id.end(), [](unsigned char c) { return std::islower(c) || std::isdigit(c) || c == '_'; });
}

bool ValidPackage(const std::string& name)
{
    if (name.empty()) return false;
    bool segmentStart = true;
    for (unsigned char c : name)
    {
        if (c == '.') { if (segmentStart) return false; segmentStart = true; continue; }
        if (segmentStart ? !(std::islower(c) || c == '_') : !(std::islower(c) || std::isdigit(c) || c == '_')) return false;
        segmentStart = false;
    }
    return !segmentStart;
}

bool Number(const std::string& raw, double& value, double low, double high)
{
    char* end = nullptr;
    value = std::strtod(raw.c_str(), &end);
    return end && *end == '\0' && !raw.empty() && value >= low && value <= high;
}

std::string JavaFloat(double value)
{
    std::ostringstream text;
    text << value;
    std::string result = text.str();
    if (result.find('.') == std::string::npos && result.find('e') == std::string::npos) result += ".0";
    return result + "F";
}

std::string Upper(std::string id)
{
    for (char& c : id) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return id;
}

bool ParseColor(std::string text, uint32_t& rgba)
{
    if (!text.empty() && text.front() == '#') text.erase(0, 1);
    if (text.size() != 6 && text.size() != 8) return false;
    for (unsigned char c : text) if (!std::isxdigit(c)) return false;
    rgba = static_cast<uint32_t>(std::strtoul(text.c_str(), nullptr, 16));
    if (text.size() == 6) rgba = (rgba << 8) | 0xff;
    return true;
}

std::string Quoted(const std::string& text)
{
    return WriteJson(JsonValue(text));
}

uint32_t Crc32(const std::string& bytes)
{
    static uint32_t table[256];
    static bool ready = false;
    if (!ready)
    {
        for (uint32_t i = 0; i < 256; ++i)
        {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        ready = true;
    }
    uint32_t crc = 0xffffffffu;
    for (unsigned char byte : bytes) crc = table[(crc ^ byte) & 0xff] ^ (crc >> 8);
    return crc ^ 0xffffffffu;
}

void Put32(std::string& out, uint32_t value)
{
    out.push_back(static_cast<char>(value >> 24));
    out.push_back(static_cast<char>(value >> 16));
    out.push_back(static_cast<char>(value >> 8));
    out.push_back(static_cast<char>(value));
}

void Chunk(std::string& png, const char* type, const std::string& data)
{
    Put32(png, static_cast<uint32_t>(data.size()));
    const std::string body = std::string(type, 4) + data;
    png += body;
    Put32(png, Crc32(body));
}

struct BlockDefinition
{
    std::string id, name, shape, sound, texture, base, textureTop;
    double strength = 1.0, resistance = 1.0;
    int light = 0;
    uint32_t color = 0x808080ff;
};

struct ItemDefinition
{
    std::string id, name, texture, lore;      // lore: tooltip lines separated by |
    uint32_t color = 0xb0b0b0ff;
};

struct PatchDefinition
{
    std::string id, block;
    std::vector<std::string> ground;
    int count = 16, rarity = 1, spread = 5;
    bool lake = false;                // a lake feature rather than a plant patch
    std::string fluid, barrier;
    int step = 9;                     // generation step: 1 = lakes, 9 = vegetal decoration
};

struct TimelineDefinition
{
    std::string id, clock;
    int period = 24000;
    std::vector<std::pair<std::string, int>> markers;
    JsonValue::Array unused;
    JsonValue::Object tracks;
};

struct DimensionDefinition
{
    std::string id;
    std::string sky, fog, cloud, ambient, water;
    double fogStart = 0.0, fogEnd = 100.0;
    std::string clock;
    std::vector<std::string> timelines;
};

struct StructureDefinition
{
    std::string id, nbt;
    std::vector<std::string> biomes;
    int spacing = 0, separation = 0, sink = 0;
    std::string adapt = "beard_thin";
    std::string heightmap = "WORLD_SURFACE_WG";
    std::string set;       // structure set it belongs to (defaults to its own id)
    int weight = 1;
    std::string avoid;     // "otherset:chunks" - keep this many chunks away from another set
};

struct BiomeDefinition
{
    std::string id, dimension, fog, water, top, filler;
    double continentMin = -1.2, continentMax = 1.2, erosionMin = -1.0, erosionMax = 1.0;
    std::vector<std::string> features;
    std::string road;                  // a block laid along winding roads (a ridged-noise band) instead of the top block
    double roadWidth = 0.045;          // half-width of the noise band: wider means wider roads
};

using Json = JsonValue;
using Obj = JsonValue::Object;
using Arr = JsonValue::Array;

Json BlockRule(const std::string& id)
{
    return Obj{{"type", "minecraft:block"}, {"result_state", Obj{{"Name", id}}}};
}

Json Condition(Json ifTrue, Json thenRun)
{
    return Obj{{"type", "minecraft:condition"}, {"if_true", std::move(ifTrue)}, {"then_run", std::move(thenRun)}};
}

Json Sequence(Arr rules)
{
    return Obj{{"type", "minecraft:sequence"}, {"sequence", std::move(rules)}};
}

Json Range(double low, double high)
{
    return Arr{Json(low), Json(high)};
}

// Surface rule: bedrock floor, then each biome's top block at the surface and filler beneath it.
Json SurfaceRule(const std::string& modId, const std::vector<BiomeDefinition>& biomes)
{
    Arr perBiome;
    for (const auto& biome : biomes)
    {
        const Json topDepth = Obj{{"type", "minecraft:stone_depth"}, {"offset", 0}, {"add_surface_depth", false}, {"secondary_depth_range", 0}, {"surface_type", "floor"}};
        const Json fillDepth = Obj{{"type", "minecraft:stone_depth"}, {"offset", 0}, {"add_surface_depth", true}, {"secondary_depth_range", 0}, {"surface_type", "floor"}};
        Json topRule = BlockRule(biome.top);
        if (!biome.road.empty())
            topRule = Sequence(Arr{Condition(Obj{{"type", "minecraft:noise_threshold"}, {"noise", modId + ":road"}, {"min_threshold", -biome.roadWidth}, {"max_threshold", biome.roadWidth}},
                                             BlockRule(biome.road)), BlockRule(biome.top)});
        perBiome.push_back(Condition(Obj{{"type", "minecraft:biome"}, {"biome_is", Arr{Json(modId + ":" + biome.id)}}},
            Sequence(Arr{Condition(topDepth, std::move(topRule)), Condition(fillDepth, BlockRule(biome.filler))})));
    }
    return Sequence(Arr{
        Condition(Obj{{"type", "minecraft:vertical_gradient"}, {"random_name", "minecraft:bedrock_floor"},
                      {"true_at_and_below", Obj{{"above_bottom", 0}}}, {"false_at_and_above", Obj{{"above_bottom", 5}}}},
                  BlockRule("minecraft:bedrock")),
        Condition(Obj{{"type", "minecraft:above_preliminary_surface"}}, Sequence(std::move(perBiome)))});
}

std::string HashColor(const std::string& hex)
{
    return "#" + (hex.front() == '#' ? hex.substr(1) : hex);
}

const std::set<std::string>& Sounds()
{
    static const std::set<std::string> values{"stone", "wood", "gravel", "grass", "mud", "glass", "sand", "metal"};
    return values;
}
}

namespace
{
// --- minimal NBT writer for Minecraft structure templates ---
void NbtByte(std::string& out, uint8_t v) { out.push_back(static_cast<char>(v)); }
void NbtShort(std::string& out, uint16_t v) { out.push_back(static_cast<char>(v >> 8)); out.push_back(static_cast<char>(v)); }
void NbtInt(std::string& out, uint32_t v) { Put32(out, v); }
void NbtName(std::string& out, uint8_t type, const std::string& name) { NbtByte(out, type); NbtShort(out, static_cast<uint16_t>(name.size())); out += name; }
void NbtString(std::string& out, const std::string& v) { NbtShort(out, static_cast<uint16_t>(v.size())); out += v; }

// gzip container holding stored (uncompressed) deflate blocks; valid for every gzip reader.
std::string Gzip(const std::string& raw)
{
    std::string out = std::string("\x1f\x8b\x08\x00\x00\x00\x00\x00\x00\xff", 10);
    size_t offset = 0;
    do
    {
        const size_t length = std::min<size_t>(65535, raw.size() - offset);
        const bool last = offset + length >= raw.size();
        out.push_back(last ? 1 : 0);
        out.push_back(static_cast<char>(length & 0xff));
        out.push_back(static_cast<char>(length >> 8));
        out.push_back(static_cast<char>(~length & 0xff));
        out.push_back(static_cast<char>((~length >> 8) & 0xff));
        out.append(raw, offset, length);
        offset += length;
    } while (offset < raw.size());
    const uint32_t crc = Crc32(raw);
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>(crc >> (8 * i)));
    const uint32_t size = static_cast<uint32_t>(raw.size());
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>(size >> (8 * i)));
    return out;
}

constexpr uint32_t StructureDataVersion = 4903;  // matches the game version the test world was created on

// A vanilla structure template (.nbt) from the occupied part of a voxel model.
bool VoxelModelToStructure(const VoxelModel& model, const std::map<std::string, std::string>& palette, std::string& nbt, std::string& error)
{
    const VoxelBounds bounds = model.Bounds();
    if (bounds.empty) { error = "the voxel model is empty"; return false; }
    std::vector<std::string> paletteNames;
    std::map<uint16_t, int> paletteIndex;
    for (const auto& material : model.Materials())
    {
        const auto found = palette.find(material.name);
        if (found == palette.end()) continue;
        paletteIndex[material.id] = static_cast<int>(paletteNames.size());
        paletteNames.push_back(found->second);
    }
    bool truncated = false;
    const auto voxels = model.QueryVoxels(bounds.min, bounds.max, 4000000, truncated);
    if (truncated) { error = "the voxel model is too large for one structure"; return false; }
    std::string missing;
    uint32_t count = 0;
    for (const auto& voxel : voxels)
    {
        const auto index = paletteIndex.find(voxel.material);
        if (index == paletteIndex.end())
        {
            for (const auto& material : model.Materials())
                if (material.id == voxel.material && missing.find(material.name) == std::string::npos) missing += (missing.empty() ? "" : ", ") + material.name;
            continue;
        }
        ++count;
    }
    if (!missing.empty()) { error = "the palette has no block for material(s): " + missing; return false; }

    std::string out;
    NbtName(out, 10, "");
    NbtName(out, 3, "DataVersion"); NbtInt(out, StructureDataVersion);
    NbtName(out, 9, "size"); NbtByte(out, 3); NbtInt(out, 3);
    NbtInt(out, static_cast<uint32_t>(bounds.max.x - bounds.min.x + 1));
    NbtInt(out, static_cast<uint32_t>(bounds.max.y - bounds.min.y + 1));
    NbtInt(out, static_cast<uint32_t>(bounds.max.z - bounds.min.z + 1));
    NbtName(out, 9, "palette"); NbtByte(out, 10); NbtInt(out, static_cast<uint32_t>(paletteNames.size()));
    for (const auto& full : paletteNames)
    {
        // "ns:block[facing=north,half=bottom]" -> Name plus a Properties compound of string tags.
        const auto open = full.find('[');
        NbtName(out, 8, "Name"); NbtString(out, open == std::string::npos ? full : full.substr(0, open));
        if (open != std::string::npos && full.back() == ']')
        {
            NbtName(out, 10, "Properties");
            std::stringstream props(full.substr(open + 1, full.size() - open - 2));
            std::string pair;
            while (std::getline(props, pair, ','))
            {
                const auto equals = pair.find('=');
                if (equals == std::string::npos) continue;
                NbtName(out, 8, pair.substr(0, equals)); NbtString(out, pair.substr(equals + 1));
            }
            NbtByte(out, 0);
        }
        NbtByte(out, 0);
    }
    NbtName(out, 9, "blocks"); NbtByte(out, 10); NbtInt(out, count);
    for (const auto& voxel : voxels)
    {
        const auto index = paletteIndex.find(voxel.material);
        if (index == paletteIndex.end()) continue;
        NbtName(out, 9, "pos"); NbtByte(out, 3); NbtInt(out, 3);
        NbtInt(out, static_cast<uint32_t>(voxel.position.x - bounds.min.x));
        NbtInt(out, static_cast<uint32_t>(voxel.position.y - bounds.min.y));
        NbtInt(out, static_cast<uint32_t>(voxel.position.z - bounds.min.z));
        NbtName(out, 3, "state"); NbtInt(out, static_cast<uint32_t>(index->second));
        NbtByte(out, 0);
    }
    NbtName(out, 9, "entities"); NbtByte(out, 0); NbtInt(out, 0);
    NbtByte(out, 0);
    nbt = Gzip(out);
    return true;
}

// "Stone=minecraft:stone_bricks, Wood=acpunk:rotten_planks" -> map
bool ParsePalette(const std::string& text, std::map<std::string, std::string>& palette)
{
    std::vector<std::string> items;
    {
        std::string current;
        int depth = 0;
        for (const char ch : text)
        {
            if (ch == '[') ++depth;
            if (ch == ']') --depth;
            if (ch == ',' && depth == 0) { items.push_back(current); current.clear(); continue; }
            current.push_back(ch);
        }
        items.push_back(current);
    }
    for (const std::string& item : items)
    {
        const auto equals = item.find('=');
        if (equals == std::string::npos) return false;
        const auto trim = [](std::string value)
        {
            const auto first = value.find_first_not_of(" \t");
            if (first == std::string::npos) return std::string();
            return value.substr(first, value.find_last_not_of(" \t") - first + 1);
        };
        const std::string name = trim(item.substr(0, equals)), block = trim(item.substr(equals + 1));
        if (name.empty() || block.empty() || block.find(':') == std::string::npos) return false;
        if (palette.count(name)) return false;     // a repeated material name would silently drop the first block
        palette[name] = block;
    }
    return !palette.empty();
}
}

std::string MakeGrainPng(uint32_t rgba, uint32_t seed)
{
    constexpr int Size = 16;
    std::string raw;
    uint32_t state = seed * 2654435761u + 12345u;
    for (int y = 0; y < Size; ++y)
    {
        raw.push_back(0);  // filter: none
        for (int x = 0; x < Size; ++x)
        {
            state = state * 1664525u + 1013904223u;
            const int shift = static_cast<int>((state >> 24) % 21) - 10;  // -10..+10 grain
            const auto channel = [&](int shiftBits)
            {
                const int value = static_cast<int>((rgba >> shiftBits) & 0xff) + shift;
                return static_cast<char>(std::clamp(value, 0, 255));
            };
            raw.push_back(channel(24));
            raw.push_back(channel(16));
            raw.push_back(channel(8));
            raw.push_back(static_cast<char>(rgba & 0xff));
        }
    }
    return EncodeRgbaPng(Size, Size, raw);
}

std::string EncodeRgbaPng(int width, int height, const std::string& raw)
{
    // zlib stream made of stored (uncompressed) deflate blocks.
    std::string zlib;
    zlib.push_back(0x78);
    zlib.push_back(0x01);
    size_t offset = 0;
    do
    {
        const size_t length = std::min<size_t>(65535, raw.size() - offset);
        const bool last = offset + length >= raw.size();
        zlib.push_back(last ? 1 : 0);
        zlib.push_back(static_cast<char>(length & 0xff));
        zlib.push_back(static_cast<char>(length >> 8));
        zlib.push_back(static_cast<char>(~length & 0xff));
        zlib.push_back(static_cast<char>((~length >> 8) & 0xff));
        zlib.append(raw, offset, length);
        offset += length;
    } while (offset < raw.size());
    uint32_t a = 1, b = 0;
    for (unsigned char byte : raw) { a = (a + byte) % 65521; b = (b + a) % 65521; }
    Put32(zlib, (b << 16) | a);

    std::string png = "\x89PNG\r\n\x1a\n";
    std::string header;
    Put32(header, static_cast<uint32_t>(width));
    Put32(header, static_cast<uint32_t>(height));
    header.push_back(8);   // bit depth
    header.push_back(6);   // RGBA
    header.push_back(0);
    header.push_back(0);
    header.push_back(0);
    Chunk(png, "IHDR", header);
    Chunk(png, "IDAT", zlib);
    Chunk(png, "IEND", "");
    return png;
}

namespace
{
void AddFile(ModCompileResult& result, std::string path, std::string content)
{
    result.files.push_back({std::move(path), std::move(content), {}});
}

std::string LootTable(const std::string& modId, const std::string& id, bool slab)
{
    const std::string name = modId + ":" + id;
    const std::string functions = slab
        ? ",\"functions\":[{\"function\":\"minecraft:set_count\",\"count\":2,\"add\":false,\"conditions\":[{\"condition\":\"minecraft:block_state_property\","
          "\"block\":\"" + name + "\",\"properties\":{\"type\":\"double\"}}]},{\"function\":\"minecraft:explosion_decay\"}]"
        : "";
    const std::string condition = slab ? "" : ",\"conditions\":[{\"condition\":\"minecraft:survives_explosion\"}]";
    return "{\"type\":\"minecraft:block\",\"pools\":[{\"rolls\":1,\"entries\":[{\"type\":\"minecraft:item\",\"name\":\"" + name + "\"" + functions +
           "}]" + condition + "}],\"random_sequence\":\"" + modId + ":blocks/" + id + "\"}\n";
}

// Blockstates, models and item definition for one block, by shape. Stairs and slabs wear their base block's texture.
void EmitBlockAssets(ModCompileResult& result, const BlockDefinition& def, const std::string& modId, const std::string& assets, uint32_t& seed)
{
    const std::string self = modId + ":block/" + def.id;
    const std::string texture = modId + ":block/" + (def.shape == "stairs" || def.shape == "slab" ? def.base : def.id);
    const auto item = [&](const std::string& model) { AddFile(result, assets + "items/" + def.id + ".json", "{\"model\":{\"type\":\"minecraft:model\",\"model\":\"" + model + "\"}}\n"); };
    const auto model = [&](const std::string& suffix, const std::string& parent, const std::string& textures)
    { AddFile(result, assets + "models/block/" + def.id + suffix + ".json", "{\"parent\":\"" + parent + "\",\"textures\":{" + textures + "}}\n"); };
    const auto writeTexture = [&](const std::string& name, const std::string& source)
    {
        if (source.empty()) result.files.push_back({assets + "textures/block/" + name + ".png", MakeGrainPng(def.color, seed++), {}});
        else result.files.push_back({assets + "textures/block/" + name + ".png", {}, source});
    };

    if (def.shape == "stairs")
    {
        const std::string faces = "\"bottom\":\"" + texture + "\",\"top\":\"" + texture + "\",\"side\":\"" + texture + "\"";
        model("", "minecraft:block/stairs", faces);
        model("_inner", "minecraft:block/inner_stairs", faces);
        model("_outer", "minecraft:block/outer_stairs", faces);
        std::ostringstream states;
        states << "{\"variants\":{";
        const char* facings[] = {"east", "south", "west", "north"};
        const char* halves[] = {"bottom", "top"};
        const char* shapes[] = {"straight", "inner_left", "inner_right", "outer_left", "outer_right"};
        bool first = true;
        for (int f = 0; f < 4; ++f)
            for (const char* half : halves)
                for (const char* shape : shapes)
                {
                    const bool top = std::string(half) == "top";
                    const std::string kind = std::string(shape) == "straight" ? "" : std::string(shape).rfind("inner", 0) == 0 ? "_inner" : "_outer";
                    const bool left = std::string(shape).find("left") != std::string::npos;
                    int y = f * 90;
                    if (left && !top) y -= 90;
                    if (!left && top && kind != "") y += 90;
                    y = ((y % 360) + 360) % 360;
                    states << (first ? "" : ",") << "\"facing=" << facings[f] << ",half=" << half << ",shape=" << shape << "\":{\"model\":\"" << self << kind << "\"";
                    if (top) states << ",\"x\":180";
                    if (y != 0) states << ",\"y\":" << y;
                    states << ",\"uvlock\":true}";
                    first = false;
                }
        states << "}}\n";
        AddFile(result, assets + "blockstates/" + def.id + ".json", states.str());
        item(self);
    }
    else if (def.shape == "slab")
    {
        const std::string faces = "\"bottom\":\"" + texture + "\",\"top\":\"" + texture + "\",\"side\":\"" + texture + "\"";
        model("", "minecraft:block/slab", faces);
        model("_top", "minecraft:block/slab_top", faces);
        AddFile(result, assets + "blockstates/" + def.id + ".json",
            "{\"variants\":{\"type=bottom\":{\"model\":\"" + self + "\"},\"type=double\":{\"model\":\"" + modId + ":block/" + def.base + "\"},\"type=top\":{\"model\":\"" + self + "_top\"}}}\n");
        item(self);
    }
    else if (def.shape == "fence")
    {
        const std::string tex = "\"texture\":\"" + texture + "\"";
        model("_post", "minecraft:block/fence_post", tex);
        model("_side", "minecraft:block/fence_side", tex);
        model("_inventory", "minecraft:block/fence_inventory", tex);
        const std::string side = "\"model\":\"" + self + "_side\",\"uvlock\":true";
        AddFile(result, assets + "blockstates/" + def.id + ".json",
            "{\"multipart\":[{\"apply\":{\"model\":\"" + self + "_post\"}},"
            "{\"when\":{\"north\":\"true\"},\"apply\":{" + side + "}},"
            "{\"when\":{\"east\":\"true\"},\"apply\":{" + side + ",\"y\":90}},"
            "{\"when\":{\"south\":\"true\"},\"apply\":{" + side + ",\"y\":180}},"
            "{\"when\":{\"west\":\"true\"},\"apply\":{" + side + ",\"y\":270}}]}\n");
        item(self + "_inventory");
        writeTexture(def.id, def.texture);
    }
    else if (def.shape == "log")
    {
        const std::string faces = "\"end\":\"" + self + "_top\",\"side\":\"" + self + "\"";
        model("", "minecraft:block/cube_column", faces);
        model("_horizontal", "minecraft:block/cube_column_horizontal", faces);
        AddFile(result, assets + "blockstates/" + def.id + ".json",
            "{\"variants\":{\"axis=y\":{\"model\":\"" + self + "\"},\"axis=z\":{\"model\":\"" + self + "_horizontal\",\"x\":90},"
            "\"axis=x\":{\"model\":\"" + self + "_horizontal\",\"x\":90,\"y\":90}}}\n");
        item(self);
        writeTexture(def.id, def.texture);
        writeTexture(def.id + "_top", def.textureTop);
    }
    else
    {
        AddFile(result, assets + "blockstates/" + def.id + ".json", "{\"variants\":{\"\":{\"model\":\"" + self + "\"}}}\n");
        model("", def.shape == "plant" ? "minecraft:block/cross" : "minecraft:block/cube_all", def.shape == "plant" ? "\"cross\":\"" + self + "\"" : "\"all\":\"" + self + "\"");
        item(self);
        writeTexture(def.id, def.texture);
    }
}
}

ModCompileResult CompileModContent(const BlockWorkspace& workspace, const std::string& modId, const std::string& javaPackage,
                                   const std::string& vanillaNoiseSettings)
{
    ModCompileResult result;
    if (!ValidId(modId)) { result.errors.push_back("The mod id must be lowercase letters, digits or '_' and start with a letter."); return result; }
    if (!ValidPackage(javaPackage)) { result.errors.push_back("The Java package must be lowercase dotted identifiers such as com.example.mod."); return result; }

    std::vector<BlockDefinition> blocks;
    std::set<std::string> seen;
    for (const auto& block : workspace.Blocks())
    {
        if (block.type != "define.block") continue;
        BlockDefinition def;
        def.id = Field(block, "id");
        def.name = Field(block, "name");
        def.shape = Field(block, "shape", "cube");
        def.sound = Field(block, "sound", "stone");
        def.texture = Field(block, "texture");
        const std::string where = "Block definition " + block.id + " (" + def.id + ")";
        double light = 0;
        if (!ValidId(def.id)) { result.errors.push_back(where + " needs an id of lowercase letters, digits and '_'."); continue; }
        if (!seen.insert(def.id).second) { result.errors.push_back(where + " repeats an id already defined."); continue; }
        if (def.name.empty()) { result.errors.push_back(where + " needs a display name."); continue; }
        if (def.shape != "cube" && def.shape != "plant" && def.shape != "stairs" && def.shape != "slab" && def.shape != "fence" && def.shape != "log")
        { result.errors.push_back(where + " has an unsupported shape (use cube, plant, stairs, slab, fence or log)."); continue; }
        def.base = Field(block, "base");
        def.textureTop = Field(block, "texture_top");
        if (def.shape == "stairs" || def.shape == "slab")
        {
            const auto found = std::find_if(blocks.begin(), blocks.end(), [&](const BlockDefinition& other) { return other.id == def.base && other.shape == "cube"; });
            if (found == blocks.end()) { result.errors.push_back(where + " is a " + def.shape + " so it needs 'base' to name a cube block defined before it."); continue; }
        }
        if (!Sounds().count(def.sound)) { result.errors.push_back(where + " has an unsupported sound."); continue; }
        if (!Number(Field(block, "strength", "1"), def.strength, 0.0, 100.0)) { result.errors.push_back(where + " needs a strength of 0 to 100."); continue; }
        const std::string resistance = Field(block, "resistance");
        if (resistance.empty()) def.resistance = def.strength;
        else if (!Number(resistance, def.resistance, 0.0, 3600000.0)) { result.errors.push_back(where + " needs a blast resistance of 0 to 3600000."); continue; }
        if (!Number(Field(block, "light", "0"), light, 0.0, 15.0) || light != static_cast<int>(light)) { result.errors.push_back(where + " needs a whole light level of 0 to 15."); continue; }
        def.light = static_cast<int>(light);
        if (!ParseColor(Field(block, "color", "808080"), def.color)) { result.errors.push_back(where + " needs a colour like 6b7280."); continue; }
        blocks.push_back(std::move(def));
    }
    std::vector<ItemDefinition> items;
    for (const auto& block : workspace.Blocks())
    {
        if (block.type != "define.item") continue;
        ItemDefinition item;
        item.id = Field(block, "id");
        item.name = Field(block, "name");
        item.texture = Field(block, "texture");
        item.lore = Field(block, "lore");
        const std::string where = "Item definition " + block.id + " (" + item.id + ")";
        if (!ValidId(item.id)) { result.errors.push_back(where + " needs an id of lowercase letters, digits and '_'."); continue; }
        if (!seen.insert(item.id).second) { result.errors.push_back(where + " repeats an id already defined (blocks and items share names)."); continue; }
        if (item.name.empty()) { result.errors.push_back(where + " needs a display name."); continue; }
        if (!ParseColor(Field(block, "color", "b0b0b0"), item.color)) { result.errors.push_back(where + " needs a colour like b0b0b0."); continue; }
        items.push_back(std::move(item));
    }
    std::vector<TimelineDefinition> timelines;
    const auto trimmed = [](std::string value)
    {
        const auto first = value.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return std::string();
        return value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
    };
    for (const auto& block : workspace.Blocks())
    {
        if (block.type != "define.timeline") continue;
        TimelineDefinition timeline;
        timeline.id = Field(block, "id");
        timeline.clock = Field(block, "clock");
        const std::string where = "Timeline " + block.id + " (" + timeline.id + ")";
        double period = 0;
        if (!ValidId(timeline.id) || !ValidId(timeline.clock)) { result.errors.push_back(where + " needs an id and a clock of lowercase letters, digits and '_'."); continue; }
        if (!seen.insert("timeline:" + timeline.id).second) { result.errors.push_back(where + " repeats an id already defined."); continue; }
        if (!Number(Field(block, "period", "24000"), period, 1.0, 100000000.0) || period != static_cast<int>(period)) { result.errors.push_back(where + " needs a whole period in ticks."); continue; }
        timeline.period = static_cast<int>(period);
        bool markersOk = true;
        std::stringstream markerList(Field(block, "markers"));
        std::string markerText;
        while (std::getline(markerList, markerText, ','))
        {
            markerText = trimmed(markerText);
            if (markerText.empty()) continue;
            const auto equals = markerText.find('=');
            double ticks = 0;
            if (equals == std::string::npos || !ValidId(markerText.substr(0, equals)) || !Number(markerText.substr(equals + 1), ticks, 0.0, timeline.period) || ticks != static_cast<int>(ticks))
            { result.errors.push_back(where + " has a marker that is not name=ticks within the period (" + markerText + ")."); markersOk = false; break; }
            timeline.markers.push_back({markerText.substr(0, equals), static_cast<int>(ticks)});
        }
        if (!markersOk) continue;
        // tracks: "name|modifier|ease|tick=value, tick=value; next track..." (ease is blank, constant, or cubic:a b c d)
        std::stringstream trackList(Field(block, "tracks"));
        std::string trackText;
        bool tracksOk = true;
        while (tracksOk && std::getline(trackList, trackText, ';'))
        {
            trackText = trimmed(trackText);
            if (trackText.empty()) continue;
            std::vector<std::string> parts;
            std::stringstream partStream(trackText);
            std::string part;
            while (std::getline(partStream, part, '|')) parts.push_back(trimmed(part));
            if (parts.size() != 4 || parts[0].empty()) { result.errors.push_back(where + " has a track that is not 'name|modifier|ease|keyframes': " + trackText); tracksOk = false; break; }
            std::string trackName = parts[0];
            if (trackName.find(':') == std::string::npos) trackName = "minecraft:visual/" + trackName;
            JsonValue::Array keyframes;
            std::stringstream keyList(parts[3]);
            std::string keyText;
            int lastTick = -1;
            while (std::getline(keyList, keyText, ','))
            {
                keyText = trimmed(keyText);
                if (keyText.empty()) continue;
                const auto equals = keyText.find('=');
                double ticks = 0;
                if (equals == std::string::npos || !Number(keyText.substr(0, equals), ticks, 0.0, timeline.period) || ticks != static_cast<int>(ticks) || static_cast<int>(ticks) < lastTick)
                { result.errors.push_back(where + " track " + parts[0] + " has a keyframe that is out of order or malformed (" + keyText + ")."); tracksOk = false; break; }
                lastTick = static_cast<int>(ticks);
                const std::string valueText = trimmed(keyText.substr(equals + 1));
                char* end = nullptr;
                const double number = std::strtod(valueText.c_str(), &end);
                keyframes.push_back(Obj{{"ticks", lastTick}, {"value", (end && *end == '\0' && !valueText.empty() && valueText[0] != '#') ? Json(number) : Json(valueText)}});
            }
            if (!tracksOk) break;
            if (keyframes.empty()) { result.errors.push_back(where + " track " + parts[0] + " has no keyframes."); tracksOk = false; break; }
            Obj track{{"keyframes", std::move(keyframes)}};
            if (!parts[1].empty()) track["modifier"] = parts[1];
            if (parts[2] == "constant") track["ease"] = "constant";
            else if (parts[2].rfind("cubic:", 0) == 0)
            {
                std::stringstream curve(parts[2].substr(6));
                Arr points;
                double point;
                while (curve >> point) points.push_back(Json(point));
                if (points.size() != 4) { result.errors.push_back(where + " track " + parts[0] + " needs four numbers after cubic:."); tracksOk = false; break; }
                track["ease"] = Obj{{"cubic_bezier", std::move(points)}};
            }
            else if (!parts[2].empty()) { result.errors.push_back(where + " track " + parts[0] + " has an unknown ease (use constant or cubic:a b c d)."); tracksOk = false; break; }
            timeline.tracks[trackName] = std::move(track);
        }
        if (!tracksOk) continue;
        timelines.push_back(std::move(timeline));
    }
    std::vector<DimensionDefinition> dimensions;
    for (const auto& block : workspace.Blocks())
    {
        if (block.type != "define.dimension") continue;
        DimensionDefinition dim;
        dim.id = Field(block, "id");
        const std::string where = "Dimension definition " + block.id + " (" + dim.id + ")";
        if (!ValidId(dim.id)) { result.errors.push_back(where + " needs an id of lowercase letters, digits and '_'."); continue; }
        if (!seen.insert("dimension:" + dim.id).second) { result.errors.push_back(where + " repeats an id already defined."); continue; }
        uint32_t ignored;
        dim.sky = Field(block, "sky_color", "9ca6ae");
        dim.fog = Field(block, "fog_color", "b8c0c6");
        dim.cloud = Field(block, "cloud_color", "ccc8d0d4");
        dim.ambient = Field(block, "ambient_color", "1c1f22");
        dim.water = Field(block, "water_color", "3a4a3e");
        if (!ParseColor(dim.sky, ignored) || !ParseColor(dim.fog, ignored) || !ParseColor(dim.cloud, ignored) ||
            !ParseColor(dim.ambient, ignored) || !ParseColor(dim.water, ignored))
        { result.errors.push_back(where + " has a colour that is not hex like b8c0c6."); continue; }
        dim.clock = Field(block, "clock");
        if (!dim.clock.empty() && !ValidId(dim.clock)) { result.errors.push_back(where + " has an invalid clock name."); continue; }
        {
            std::stringstream list(Field(block, "timelines"));
            std::string entry;
            bool good = true;
            while (std::getline(list, entry, ','))
            {
                entry = trimmed(entry);
                if (entry.empty()) continue;
                if (std::none_of(timelines.begin(), timelines.end(), [&](const TimelineDefinition& t) { return t.id == entry; }))
                { result.errors.push_back(where + " lists a timeline that is not defined (" + entry + ")."); good = false; break; }
                dim.timelines.push_back(entry);
            }
            if (!good) continue;
            if (!dim.timelines.empty() && dim.clock.empty()) { result.errors.push_back(where + " lists timelines, so it needs a clock."); continue; }
        }
        if (!Number(Field(block, "fog_start", "0"), dim.fogStart, 0.0, 4096.0) || !Number(Field(block, "fog_end", "100"), dim.fogEnd, 1.0, 4096.0) || dim.fogEnd <= dim.fogStart)
        { result.errors.push_back(where + " needs a fog start of 0-4096 that is below its fog end."); continue; }
        dimensions.push_back(std::move(dim));
    }
    std::vector<PatchDefinition> patches;
    const auto splitList = [](const std::string& text)
    {
        std::vector<std::string> out;
        std::stringstream stream(text);
        std::string item;
        while (std::getline(stream, item, ','))
        {
            const auto first = item.find_first_not_of(" \t");
            if (first == std::string::npos) continue;
            out.push_back(item.substr(first, item.find_last_not_of(" \t") - first + 1));
        }
        return out;
    };
    const auto namespacedResource = [](const std::string& id)
    {
        return !id.empty() && id.find(':') != std::string::npos && std::all_of(id.begin(), id.end(), [](unsigned char ch) { return std::islower(ch) || std::isdigit(ch) || ch == '_' || ch == ':' || ch == '/' || ch == '.' || ch == '-'; });
    };
    for (const auto& block : workspace.Blocks())
    {
        if (block.type != "define.patch") continue;
        PatchDefinition patch;
        patch.id = Field(block, "id");
        patch.block = Field(block, "block");
        patch.ground = splitList(Field(block, "ground"));
        const std::string where = "Plant patch " + block.id + " (" + patch.id + ")";
        double count = 0, rarity = 0, spread = 0;
        if (!ValidId(patch.id)) { result.errors.push_back(where + " needs an id of lowercase letters, digits and '_'."); continue; }
        if (!seen.insert("patch:" + patch.id).second) { result.errors.push_back(where + " repeats an id already defined."); continue; }
        if (!namespacedResource(patch.block)) { result.errors.push_back(where + " needs a namespaced block such as acpunk:ghost_fern."); continue; }
        if (patch.ground.empty() || !std::all_of(patch.ground.begin(), patch.ground.end(), namespacedResource)) { result.errors.push_back(where + " needs namespaced ground blocks it can grow on."); continue; }
        if (!Number(Field(block, "count", "16"), count, 1.0, 256.0) || !Number(Field(block, "rarity", "1"), rarity, 1.0, 1000.0) || !Number(Field(block, "spread", "5"), spread, 1.0, 16.0) ||
            count != static_cast<int>(count) || rarity != static_cast<int>(rarity) || spread != static_cast<int>(spread))
        { result.errors.push_back(where + " needs whole numbers: count 1-256, rarity 1-1000, spread 1-16."); continue; }
        patch.count = static_cast<int>(count);
        patch.rarity = static_cast<int>(rarity);
        patch.spread = static_cast<int>(spread);
        patches.push_back(std::move(patch));
    }
    for (const auto& block : workspace.Blocks())
    {
        if (block.type != "define.lake") continue;
        PatchDefinition lake;
        lake.lake = true;
        lake.step = 1;
        lake.id = Field(block, "id");
        lake.fluid = Field(block, "fluid", "minecraft:water");
        lake.barrier = Field(block, "barrier", "minecraft:stone");
        const std::string where = "Lake " + block.id + " (" + lake.id + ")";
        double rarity = 0;
        if (!ValidId(lake.id)) { result.errors.push_back(where + " needs an id of lowercase letters, digits and '_'."); continue; }
        if (!seen.insert("patch:" + lake.id).second) { result.errors.push_back(where + " repeats an id already defined."); continue; }
        if (!namespacedResource(lake.fluid) || !namespacedResource(lake.barrier)) { result.errors.push_back(where + " needs a namespaced fluid and rim block."); continue; }
        if (!Number(Field(block, "rarity", "8"), rarity, 1.0, 1000.0) || rarity != static_cast<int>(rarity)) { result.errors.push_back(where + " needs a whole rarity of 1-1000."); continue; }
        lake.rarity = static_cast<int>(rarity);
        patches.push_back(std::move(lake));
    }
    std::vector<BiomeDefinition> biomes;
    for (const auto& block : workspace.Blocks())
    {
        if (block.type != "define.biome") continue;
        BiomeDefinition biome;
        biome.id = Field(block, "id");
        biome.dimension = Field(block, "dimension");
        const std::string where = "Biome definition " + block.id + " (" + biome.id + ")";
        if (!ValidId(biome.id)) { result.errors.push_back(where + " needs an id of lowercase letters, digits and '_'."); continue; }
        if (!seen.insert("biome:" + biome.id).second) { result.errors.push_back(where + " repeats an id already defined."); continue; }
        if (std::none_of(dimensions.begin(), dimensions.end(), [&](const auto& dim) { return dim.id == biome.dimension; }))
        { result.errors.push_back(where + " names a dimension that is not defined (" + biome.dimension + ")."); continue; }
        biome.fog = Field(block, "fog_color", "b8c0c6");
        biome.water = Field(block, "water_color", "3a4a3e");
        uint32_t ignored;
        if (!ParseColor(biome.fog, ignored) || !ParseColor(biome.water, ignored)) { result.errors.push_back(where + " has a colour that is not hex like b8c0c6."); continue; }
        biome.top = Field(block, "top_block", "minecraft:grass_block");
        biome.filler = Field(block, "filler_block", "minecraft:dirt");
        const auto resource = [](const std::string& id) { return !id.empty() && id.find(':') != std::string::npos && std::all_of(id.begin(), id.end(), [](unsigned char ch) { return std::islower(ch) || std::isdigit(ch) || ch == '_' || ch == ':' || ch == '/' || ch == '.' || ch == '-'; }); };
        if (!resource(biome.top) || !resource(biome.filler)) { result.errors.push_back(where + " needs namespaced top and filler block ids like minecraft:dirt."); continue; }
        biome.road = Field(block, "road");
        if (!biome.road.empty() && !resource(biome.road)) { result.errors.push_back(where + " needs a namespaced road block id like acpunk:trodden_earth."); continue; }
        if (!Number(Field(block, "road_width", "0.045"), biome.roadWidth, 0.005, 0.3)) { result.errors.push_back(where + " needs a road width of 0.005 to 0.3."); continue; }
        if (!Number(Field(block, "continent_min", "-1.2"), biome.continentMin, -2.0, 2.0) || !Number(Field(block, "continent_max", "1.2"), biome.continentMax, -2.0, 2.0) ||
            !Number(Field(block, "erosion_min", "-1"), biome.erosionMin, -2.0, 2.0) || !Number(Field(block, "erosion_max", "1"), biome.erosionMax, -2.0, 2.0) ||
            biome.continentMin > biome.continentMax || biome.erosionMin > biome.erosionMax)
        { result.errors.push_back(where + " needs continentalness and erosion ranges between -2 and 2 with min at most max."); continue; }
        for (const std::string& feature : splitList(Field(block, "features")))
        {
            if (std::none_of(patches.begin(), patches.end(), [&](const PatchDefinition& patch) { return patch.id == feature; }))
            { result.errors.push_back(where + " lists a plant patch that is not defined (" + feature + ")."); break; }
            biome.features.push_back(modId + ":" + feature);
        }
        if (!result.errors.empty()) continue;
        // Minecraft needs one global feature order shared by every biome of a dimension (a "feature order cycle" otherwise),
        // so each biome's list is put in the order the patches were defined, whatever order the biome named them in.
        std::stable_sort(biome.features.begin(), biome.features.end(), [&](const std::string& a, const std::string& b)
        {
            const auto rank = [&](const std::string& full)
            {
                const std::string id = full.substr(modId.size() + 1);
                return std::find_if(patches.begin(), patches.end(), [&](const PatchDefinition& patch) { return patch.id == id; }) - patches.begin();
            };
            return rank(a) < rank(b);
        });
        biomes.push_back(std::move(biome));
    }
    if (!result.errors.empty()) return result;
    std::vector<StructureDefinition> structures;
    for (const auto& block : workspace.Blocks())
    {
        if (block.type != "define.structure") continue;
        StructureDefinition structure;
        structure.id = Field(block, "id");
        const std::string where = "Structure definition " + block.id + " (" + structure.id + ")";
        if (!ValidId(structure.id)) { result.errors.push_back(where + " needs an id of lowercase letters, digits and '_'."); continue; }
        if (!seen.insert("structure:" + structure.id).second) { result.errors.push_back(where + " repeats an id already defined."); continue; }
        const std::string modelPath = Field(block, "model");
        if (modelPath.empty()) { result.errors.push_back(where + " needs a voxel model file (.acvox)."); continue; }
        std::map<std::string, std::string> palette;
        if (!ParsePalette(Field(block, "palette"), palette)) { result.errors.push_back(where + " needs a palette like Stone=minecraft:stone_bricks, Wood=minecraft:oak_planks."); continue; }
        double spacing = 0, separation = 0;
        if (!Number(Field(block, "spacing", "0"), spacing, 0.0, 4096.0) || spacing != static_cast<int>(spacing) ||
            !Number(Field(block, "separation", "0"), separation, 0.0, 4096.0) || separation != static_cast<int>(separation))
        { result.errors.push_back(where + " needs whole-number spacing and separation."); continue; }
        structure.spacing = static_cast<int>(spacing);
        structure.separation = static_cast<int>(separation);
        double sink = 0;
        if (!Number(Field(block, "sink", "0"), sink, 0.0, 64.0) || sink != static_cast<int>(sink))
        { result.errors.push_back(where + " needs a whole-number sink of 0 to 64 (how far its foundation goes below the surface)."); continue; }
        structure.sink = static_cast<int>(sink);
        structure.adapt = Field(block, "adapt", "beard_thin");
        if (structure.adapt != "none" && structure.adapt != "beard_thin" && structure.adapt != "beard_box" && structure.adapt != "bury" && structure.adapt != "encapsulate")
        { result.errors.push_back(where + " has an unsupported terrain adaptation (use none, beard_thin, beard_box, bury or encapsulate)."); continue; }
        std::stringstream biomeList(Field(block, "biomes"));
        std::string biomeName;
        while (std::getline(biomeList, biomeName, ','))
        {
            const auto first = biomeName.find_first_not_of(" \t");
            if (first == std::string::npos) continue;
            biomeName = biomeName.substr(first, biomeName.find_last_not_of(" \t") - first + 1);
            structure.biomes.push_back(biomeName.find(':') == std::string::npos ? modId + ":" + biomeName : biomeName);
        }
        if (structure.spacing > 0 && (structure.biomes.empty() || structure.separation >= structure.spacing))
        { result.errors.push_back(where + " generates naturally, so it needs biomes and a separation smaller than its spacing."); continue; }
        try
        {
            const VoxelModel model = VoxelModel::Load(std::filesystem::u8path(modelPath));
            std::string error;
            if (!VoxelModelToStructure(model, palette, structure.nbt, error)) { result.errors.push_back(where + ": " + error + "."); continue; }
        }
        catch (const std::exception& error)
        {
            result.errors.push_back(where + " could not load its model: " + error.what());
            continue;
        }
        structure.heightmap = Field(block, "heightmap", "WORLD_SURFACE_WG");
        if (structure.heightmap != "WORLD_SURFACE_WG" && structure.heightmap != "OCEAN_FLOOR_WG")
        { result.errors.push_back(where + " has an unsupported heightmap (use WORLD_SURFACE_WG, or OCEAN_FLOOR_WG to root on the bed under water)."); continue; }
        structure.set = Field(block, "set");
        if (structure.set.empty()) structure.set = structure.id;
        if (!ValidId(structure.set)) { result.errors.push_back(where + " has an invalid set name."); continue; }
        double weight = 1;
        if (!Number(Field(block, "weight", "1"), weight, 1.0, 1000.0) || weight != static_cast<int>(weight))
        { result.errors.push_back(where + " needs a whole-number weight of 1 to 1000."); continue; }
        structure.weight = static_cast<int>(weight);
        structure.avoid = Field(block, "avoid");
        if (!structure.avoid.empty())
        {
            const auto colon = structure.avoid.find(':');
            double chunks = 0;
            if (colon == std::string::npos || !ValidId(structure.avoid.substr(0, colon)) || !Number(structure.avoid.substr(colon + 1), chunks, 1.0, 16.0) || chunks != static_cast<int>(chunks))
            { result.errors.push_back(where + " needs avoid like 'landmarks:3' (another set and a chunk distance of 1-16)."); continue; }
        }
        structures.push_back(std::move(structure));
    }
    if (!result.errors.empty()) return result;
    if (!biomes.empty() && vanillaNoiseSettings.empty())
    {
        result.errors.push_back("Biomes need the vanilla overworld noise settings text (vanillaNoiseSettings) to shape the terrain.");
        return result;
    }
    std::vector<CreatureRecord> creatures;
    for (const auto& block : workspace.Blocks())
    {
        if (block.type != "define.creature") continue;
        CreatureRecord record;
        const size_t before = result.errors.size();
        const ProcedureBlock* extras = nullptr;
        for (const auto& candidate : workspace.Blocks())
            if (candidate.type == "define.creature_extras" && Field(candidate, "creature") == Field(block, "id")) extras = &candidate;
        CompileCreature(block, modId, javaPackage, result, record, extras);
        if (result.errors.size() != before) continue;
        if (!seen.insert("creature:" + record.id).second) { result.errors.push_back("Creature " + record.id + " repeats an id already defined."); continue; }
        creatures.push_back(std::move(record));
    }
    for (const auto& creatureRecord : creatures)
        if (!creatureRecord.summonId.empty() && std::none_of(creatures.begin(), creatures.end(), [&](const CreatureRecord& other) { return other.id == creatureRecord.summonId; }))
            result.errors.push_back("Creature " + creatureRecord.id + " summons " + creatureRecord.summonId + " as its adds, but no define.creature defines that.");
    for (const auto& creatureRecord : creatures)
        if (!creatureRecord.onDeath.empty() && std::none_of(creatures.begin(), creatures.end(), [&](const CreatureRecord& other) { return other.id == creatureRecord.onDeath; }))
            result.errors.push_back("Creature " + creatureRecord.id + " spawns " + creatureRecord.onDeath + " when it dies, but no define.creature defines that.");
    for (const auto& block : workspace.Blocks())
    {
        if (block.type != "define.creature_extras") continue;
        const std::string target = Field(block, "creature");
        if (std::none_of(creatures.begin(), creatures.end(), [&](const CreatureRecord& c) { return c.id == target; }))
            result.errors.push_back("Creature extras " + block.id + " name a creature (" + target + ") that no define.creature defines.");
    }
    if (!result.errors.empty()) return result;
    std::vector<SpawnerRecord> spawners;
    for (const auto& block : workspace.Blocks())
    {
        if (block.type != "define.spawner") continue;
        SpawnerRecord record;
        const size_t before = result.errors.size();
        CompileSpawner(block, modId, result, record);
        if (result.errors.size() != before) continue;
        const std::string where = "Spawner " + block.id + " (" + record.creature + ")";
        if (std::none_of(creatures.begin(), creatures.end(), [&](const CreatureRecord& c) { return c.id == record.creature; }))
        { result.errors.push_back(where + " names a creature that no define.creature defines."); continue; }
        for (const std::string& triggerBlock : record.blocks)
        {
            if (triggerBlock.compare(0, modId.size() + 1, modId + ":") != 0) continue;
            const std::string local = triggerBlock.substr(modId.size() + 1);
            if (std::none_of(blocks.begin(), blocks.end(), [&](const BlockDefinition& def) { return def.id == local; }))
                result.errors.push_back(where + " is triggered by " + triggerBlock + ", which no define.block defines.");
        }
        spawners.push_back(std::move(record));
    }
    std::vector<RitualRecord> rituals;
    for (const auto& block : workspace.Blocks())
    {
        if (block.type != "define.ritual") continue;
        RitualRecord record;
        const size_t before = result.errors.size();
        CompileRitual(block, modId, result, record);
        if (result.errors.size() != before) continue;
        const std::string where = "Ritual " + block.id + " (" + (record.creature.empty() ? record.replace : record.creature) + ")";
        if (!record.creature.empty() && std::none_of(creatures.begin(), creatures.end(), [&](const CreatureRecord& c) { return c.id == record.creature; }))
        { result.errors.push_back(where + " summons a creature that no define.creature defines."); continue; }
        if (!record.replace.empty() && record.replace.compare(0, modId.size() + 1, modId + ":") == 0 &&
            std::none_of(blocks.begin(), blocks.end(), [&](const BlockDefinition& def) { return def.id == record.replace.substr(modId.size() + 1); }))
        { result.errors.push_back(where + " turns the block into " + record.replace + ", which no define.block defines."); continue; }
        if (record.item.compare(0, modId.size() + 1, modId + ":") == 0 &&
            std::none_of(items.begin(), items.end(), [&](const ItemDefinition& def) { return def.id == record.item.substr(modId.size() + 1); }))
            result.errors.push_back(where + " uses the item " + record.item + ", which no define.item defines.");
        for (const std::string& triggerBlock : record.blocks)
        {
            if (triggerBlock.compare(0, modId.size() + 1, modId + ":") != 0) continue;
            const std::string local = triggerBlock.substr(modId.size() + 1);
            if (std::none_of(blocks.begin(), blocks.end(), [&](const BlockDefinition& def) { return def.id == local; }))
                result.errors.push_back(where + " is used on " + triggerBlock + ", which no define.block defines.");
        }
        rituals.push_back(std::move(record));
    }
    std::vector<GateRecord> gates;
    for (const auto& block : workspace.Blocks())
    {
        if (block.type != "define.gate") continue;
        GateRecord record;
        const size_t before = result.errors.size();
        CompileGate(block, modId, result, record);
        if (result.errors.size() != before) continue;
        const std::string where = "Gate " + block.id + " (" + record.block + ")";
        if (record.block.compare(0, modId.size() + 1, modId + ":") == 0 &&
            std::none_of(blocks.begin(), blocks.end(), [&](const BlockDefinition& def) { return def.id == record.block.substr(modId.size() + 1); }))
            result.errors.push_back(where + " uses a block that no define.block defines.");
        if (record.realm.compare(0, modId.size() + 1, modId + ":") == 0 &&
            std::none_of(dimensions.begin(), dimensions.end(), [&](const DimensionDefinition& dim) { return dim.id == record.realm.substr(modId.size() + 1); }))
            result.errors.push_back(where + " leads to a realm that no define.dimension defines (" + record.realm + ").");
        if (!record.item.empty() && record.item.compare(0, modId.size() + 1, modId + ":") == 0 &&
            std::none_of(items.begin(), items.end(), [&](const ItemDefinition& def) { return def.id == record.item.substr(modId.size() + 1); }))
            result.errors.push_back(where + " needs the item " + record.item + ", which no define.item defines.");
        gates.push_back(std::move(record));
    }
    if (!result.errors.empty()) return result;
    if (!creatures.empty() && blocks.empty()) { result.errors.push_back("Creatures need at least one define.block in the same procedure (they share the mod entry point)."); return result; }
    if (blocks.empty() && items.empty() && dimensions.empty() && structures.empty() && patches.empty() && timelines.empty() && creatures.empty()) { result.errors.push_back("The procedure defines no blocks, dimensions or structures."); return result; }

    std::string packagePath = javaPackage;
    std::replace(packagePath.begin(), packagePath.end(), '.', '/');
    const std::string javaRoot = "src/main/java/" + packagePath + "/";
    const std::string assets = "src/main/resources/assets/" + modId + "/";
    const std::string data = "src/main/resources/data/" + modId + "/";

    if (!blocks.empty()) {
    // --- Java ---
    std::ostringstream java;
    java << "// Generated by AbsensCraft from define.block blocks. Edit the procedure, not this file.\n"
         << "package " << javaPackage << ";\n\n"
         << "import net.minecraft.world.item.BlockItem;\n"
         << "import java.util.List;\n"
         << "import net.minecraft.core.component.DataComponents;\n"
         << "import net.minecraft.network.chat.Component;\n"
         << "import net.minecraft.world.item.Item;\n"
         << "import net.minecraft.world.item.component.ItemLore;\n"
         << "import net.minecraft.world.item.CreativeModeTabs;\n"
         << "import net.minecraft.world.item.ItemStack;\n"
         << "import net.minecraft.world.level.block.Block;\n"
         << "import net.minecraft.world.level.block.FenceBlock;\n"
         << "import net.minecraft.world.level.block.RotatedPillarBlock;\n"
         << "import net.minecraft.world.level.block.SlabBlock;\n"
         << "import net.minecraft.world.level.block.StairBlock;\n"
         << "import net.minecraft.world.level.block.SoundType;\n"
         << "import net.neoforged.bus.api.IEventBus;\n"
         << "import net.neoforged.neoforge.event.BuildCreativeModeTabContentsEvent;\n"
         << "import net.neoforged.neoforge.registries.DeferredBlock;\n"
         << "import net.neoforged.neoforge.registries.DeferredItem;\n"
         << "import net.neoforged.neoforge.registries.DeferredRegister;\n\n"
         << "public final class GeneratedBlocks {\n"
         << "    private GeneratedBlocks() {}\n\n"
         << "    public static final String MOD_ID = " << Quoted(modId) << ";\n"
         << "    private static final DeferredRegister.Blocks BLOCKS = DeferredRegister.createBlocks(MOD_ID);\n"
         << "    private static final DeferredRegister.Items ITEMS = DeferredRegister.createItems(MOD_ID);\n\n";
    for (const auto& def : blocks)
    {
        const std::string type = def.shape == "stairs" ? "StairBlock" : def.shape == "slab" ? "SlabBlock" : def.shape == "fence" ? "FenceBlock" : def.shape == "log" ? "RotatedPillarBlock" : "Block";
        const std::string factory = def.shape == "stairs" ? "props -> new StairBlock(" + Upper(def.base) + ".get().defaultBlockState(), props)" : type + "::new";
        java << "    public static final DeferredBlock<" << type << "> " << Upper(def.id) << " = BLOCKS.registerBlock(" << Quoted(def.id)
             << ", " << factory << ", props -> props.strength(" << JavaFloat(def.strength) << ", " << JavaFloat(def.resistance) << ")"
             << ".sound(SoundType." << Upper(def.sound) << ")";
        if (def.shape == "plant") java << ".noOcclusion().noCollision()";
        if (def.light > 0) java << ".lightLevel(state -> " << def.light << ")";
        java << ");\n"
             << "    public static final DeferredItem<BlockItem> " << Upper(def.id) << "_ITEM = ITEMS.registerSimpleBlockItem(" << Upper(def.id) << ");\n";
    }
    for (const auto& item : items)
    {
        if (item.lore.empty())
        {
            java << "    public static final DeferredItem<Item> " << Upper(item.id) << " = ITEMS.registerSimpleItem(" << Quoted(item.id) << ");\n";
            continue;
        }
        std::string lines;
        std::stringstream loreStream(item.lore);
        std::string line;
        while (std::getline(loreStream, line, '|'))
        {
            const auto first = line.find_first_not_of(" \t");
            if (first == std::string::npos) continue;
            line = line.substr(first, line.find_last_not_of(" \t") - first + 1);
            lines += std::string(lines.empty() ? "" : ", ") + "Component.literal(" + Quoted(line) + ")";
        }
        java << "    public static final DeferredItem<Item> " << Upper(item.id) << " = ITEMS.registerSimpleItem(" << Quoted(item.id)
             << ", props -> props.component(DataComponents.LORE, new ItemLore(List.of(" << lines << "))));\n";
    }
    java << "\n    private static void onBuildTabs(BuildCreativeModeTabContentsEvent event) {\n"
         << "        if (event.getTabKey().equals(CreativeModeTabs.BUILDING_BLOCKS)) {\n";
    for (const auto& def : blocks)
        java << "            event.accept(new ItemStack(" << Upper(def.id) << "_ITEM.get()));\n";
    java << "        }\n";
    if (!items.empty())
    {
        java << "        if (event.getTabKey().equals(CreativeModeTabs.INGREDIENTS)) {\n";
        for (const auto& item : items) java << "            event.accept(new ItemStack(" << Upper(item.id) << ".get()));\n";
        java << "        }\n";
    }
    java << "    }\n\n"
         << "    public static void register(IEventBus modBus) {\n"
         << "        BLOCKS.register(modBus);\n"
         << "        ITEMS.register(modBus);\n"
         << "        modBus.addListener(GeneratedBlocks::onBuildTabs);\n"
         << "    }\n}\n";
    result.files.push_back({javaRoot + "GeneratedBlocks.java", java.str(), {}});

    std::ostringstream entry;
    entry << "// Generated by AbsensCraft. Mod entry point.\n"
          << "package " << javaPackage << ";\n\n"
          << "import net.neoforged.bus.api.IEventBus;\n"
          << "import net.neoforged.fml.common.Mod;\n"
          << "import net.neoforged.fml.loading.FMLEnvironment;\n\n"
          << "@Mod(GeneratedBlocks.MOD_ID)\n"
          << "public class GeneratedMod {\n"
          << "    public GeneratedMod(IEventBus modBus) {\n"
          << "        GeneratedBlocks.register(modBus);\n";
    if (!creatures.empty())
        entry << "        GeneratedCreatures.register(modBus);\n"
              << "        if (FMLEnvironment.getDist().isClient()) {\n"
              << "            GeneratedCreaturesClient.register(modBus);\n"
              << "        }\n";
    if (!spawners.empty()) entry << "        GeneratedSpawners.register();\n";
    if (!rituals.empty()) entry << "        GeneratedRituals.register();\n";
    if (!gates.empty()) entry << "        GeneratedGates.register();\n";
    entry << "    }\n}\n";
    EmitCreatureRegistry(creatures, modId, javaPackage, result);
    EmitSpawners(spawners, creatures, javaPackage, result);
    EmitRituals(rituals, creatures, javaPackage, result);
    EmitGates(gates, javaPackage, result);
    result.files.push_back({javaRoot + "GeneratedMod.java", entry.str(), {}});

    // --- assets and data ---
    std::ostringstream lang;
    lang << "{\n";
    uint32_t seed = 1;
    for (size_t i = 0; i < blocks.size(); ++i)
    {
        const auto& def = blocks[i];
        lang << "  \"block." << modId << "." << def.id << "\": " << Quoted(def.name) << (i + 1 < blocks.size() || !items.empty() || !creatures.empty() ? ",\n" : "\n");

        EmitBlockAssets(result, def, modId, assets, seed);
        AddFile(result, data + "loot_table/blocks/" + def.id + ".json", LootTable(modId, def.id, def.shape == "slab"));
    }
    for (size_t i = 0; i < items.size(); ++i)
    {
        const auto& item = items[i];
        lang << "  \"item." << modId << "." << item.id << "\": " << Quoted(item.name) << (i + 1 < items.size() || !creatures.empty() ? ",\n" : "\n");
        if (item.texture.empty()) result.files.push_back({assets + "textures/item/" + item.id + ".png", MakeGrainPng(item.color, seed++), {}});
        else result.files.push_back({assets + "textures/item/" + item.id + ".png", {}, item.texture});
        AddFile(result, assets + "models/item/" + item.id + ".json",
                WriteJson(Json(Obj{{"parent", "minecraft:item/generated"}, {"textures", Obj{{"layer0", modId + ":item/" + item.id}}}}), true) + "\n");
        AddFile(result, assets + "items/" + item.id + ".json",
                WriteJson(Json(Obj{{"model", Obj{{"type", "minecraft:model"}, {"model", modId + ":item/" + item.id}}}}), true) + "\n");
    }
    // Vanilla block/item tags so stairs connect, slabs combine and fences join their neighbours.
    const auto tagFile = [&](const std::string& tagName, const std::vector<std::string>& values)
    {
        if (values.empty()) return;
        Arr list;
        for (const auto& value : values) list.push_back(Json(modId + ":" + value));
        const std::string text = WriteJson(Json(Obj{{"values", std::move(list)}}), true) + "\n";
        AddFile(result, "src/main/resources/data/minecraft/tags/block/" + tagName + ".json", text);
        AddFile(result, "src/main/resources/data/minecraft/tags/item/" + tagName + ".json", text);
    };
    std::vector<std::string> stairIds, slabIds, fenceIds, woodenFenceIds;
    for (const auto& def : blocks)
    {
        if (def.shape == "stairs") stairIds.push_back(def.id);
        if (def.shape == "slab") slabIds.push_back(def.id);
        if (def.shape == "fence") { fenceIds.push_back(def.id); if (def.sound == "wood") woodenFenceIds.push_back(def.id); }
    }
    tagFile("stairs", stairIds);
    tagFile("slabs", slabIds);
    tagFile("fences", fenceIds);
    tagFile("wooden_fences", woodenFenceIds);
    for (size_t i = 0; i < creatures.size(); ++i)
    {
        const bool last = i + 1 == creatures.size();
        lang << "  \"entity." << modId << "." << creatures[i].id << "\": " << Quoted(creatures[i].name) << (last && !creatures[i].egg ? "\n" : ",\n");
        if (creatures[i].egg)
            lang << "  \"item." << modId << "." << creatures[i].id << "_spawn_egg\": " << Quoted(creatures[i].name + " Spawn Egg") << (last ? "\n" : ",\n");
    }
    lang << "}\n";
    result.files.push_back({assets + "lang/en_us.json", lang.str(), {}});
    }

    // --- dimensions: a dimension type with its own sky and fog, one matching biome, and a generator using vanilla overworld noise ---
    for (const auto& dim : dimensions)
    {
        const std::string name = modId + ":" + dim.id;
        std::string timelinesJson = "\"#minecraft:in_overworld\"";
        if (!dim.timelines.empty())
        {
            timelinesJson = "[";
            for (size_t i = 0; i < dim.timelines.size(); ++i) timelinesJson += (i ? ", \"" : "\"") + modId + ":" + dim.timelines[i] + "\"";
            timelinesJson += "]";
        }
        std::ostringstream type;
        type << "{\n"
             << "  \"ambient_light\": 0.0,\n"
             << "  \"attributes\": {\n"
             << "    \"minecraft:visual/sky_color\": \"" << HashColor(dim.sky) << "\",\n"
             << "    \"minecraft:visual/fog_color\": \"" << HashColor(dim.fog) << "\",\n"
             << "    \"minecraft:visual/cloud_color\": \"" << HashColor(dim.cloud) << "\",\n"
             << "    \"minecraft:visual/ambient_light_color\": \"" << HashColor(dim.ambient) << "\",\n"
             << "    \"minecraft:visual/fog_start_distance\": " << dim.fogStart << ",\n"
             << "    \"minecraft:visual/fog_end_distance\": " << dim.fogEnd << "\n"
             << "  },\n"
             << "  \"coordinate_scale\": 1.0,\n"
             << "  \"default_clock\": \"" << (dim.clock.empty() ? std::string("minecraft:overworld") : modId + ":" + dim.clock) << "\",\n"
             << "  \"has_ceiling\": false,\n"
             << "  \"has_ender_dragon_fight\": false,\n"
             << "  \"has_skylight\": true,\n"
             << "  \"height\": 384,\n"
             << "  \"infiniburn\": \"#minecraft:infiniburn_overworld\",\n"
             << "  \"logical_height\": 384,\n"
             << "  \"min_y\": -64,\n"
             << "  \"monster_spawn_block_light_limit\": 0,\n"
             << "  \"monster_spawn_light_level\": {\"type\": \"minecraft:uniform\", \"max_inclusive\": 7, \"min_inclusive\": 0},\n"
             << "  \"timelines\": " << timelinesJson << "\n"
             << "}\n";
        result.files.push_back({data + "dimension_type/" + dim.id + ".json", type.str(), {}});

        std::vector<BiomeDefinition> linked;
        for (const auto& candidate : biomes) if (candidate.dimension == dim.id) linked.push_back(candidate);
        if (!linked.empty())
        {
            Arr entries;
            for (const auto& biome : linked)
            {
                entries.push_back(Obj{{"biome", modId + ":" + biome.id}, {"parameters", Obj{
                    {"temperature", Range(-1.0, 1.0)}, {"humidity", Range(-1.0, 1.0)},
                    {"continentalness", Range(biome.continentMin, biome.continentMax)}, {"erosion", Range(biome.erosionMin, biome.erosionMax)},
                    {"depth", Range(-1.5, 1.5)}, {"weirdness", Range(-1.0, 1.0)}, {"offset", 0.0}}}});

                std::vector<std::vector<std::string>> perStep(11);
                for (const std::string& feature : biome.features)
                {
                    const std::string id = feature.substr(modId.size() + 1);
                    const auto found = std::find_if(patches.begin(), patches.end(), [&](const PatchDefinition& patch) { return patch.id == id; });
                    perStep[found == patches.end() ? 9 : found->step].push_back(feature);
                }
                std::string featuresJson = "[";
                for (size_t step = 0; step < perStep.size(); ++step)
                {
                    featuresJson += step ? ", [" : "[";
                    for (size_t f = 0; f < perStep[step].size(); ++f) featuresJson += (f ? ", \"" : "\"") + perStep[step][f] + "\"";
                    featuresJson += "]";
                }
                featuresJson += "]";
                std::ostringstream text;
                text << "{\n  \"attributes\": {\"minecraft:visual/sky_color\": \"" << HashColor(dim.sky) << "\", \"minecraft:visual/fog_color\": \"" << HashColor(biome.fog) << "\"},\n"
                     << "  \"carvers\": [\"minecraft:cave\", \"minecraft:cave_extra_underground\", \"minecraft:canyon\"],\n"
                     << "  \"downfall\": 0.5,\n  \"effects\": {\"water_color\": \"" << HashColor(biome.water) << "\"},\n"
                     << "  \"features\": " << featuresJson << ",\n  \"has_precipitation\": false,\n  \"spawn_costs\": {},\n"
                     << "  \"spawners\": {\"ambient\": [], \"axolotls\": [], \"creature\": [], \"misc\": [], \"monster\": [\n"
                     << "    {\"type\": \"minecraft:zombie\", \"maxCount\": 2, \"minCount\": 1, \"weight\": 10},\n"
                     << "    {\"type\": \"minecraft:skeleton\", \"maxCount\": 1, \"minCount\": 1, \"weight\": 5}],\n"
                     << "    \"underground_water_creature\": [], \"water_ambient\": [], \"water_creature\": []},\n  \"temperature\": 0.5\n}\n";
                result.files.push_back({data + "worldgen/biome/" + biome.id + ".json", text.str(), {}});
            }
            Json settings = ParseJson(vanillaNoiseSettings);
            Obj object = settings.AsObject() ? *settings.AsObject() : Obj{};
            if (std::any_of(linked.begin(), linked.end(), [](const BiomeDefinition& b) { return !b.road.empty(); }))
                result.files.push_back({data + "worldgen/noise/road.json", "{\n  \"firstOctave\": -6,\n  \"amplitudes\": [1.0, 0.7, 0.4]\n}\n", {}});     // roads follow the zero line of this noise
            object["surface_rule"] = SurfaceRule(modId, linked);
            result.files.push_back({data + "worldgen/noise_settings/" + dim.id + ".json", WriteJson(Json(object), true) + "\n", {}});
            result.files.push_back({data + "dimension/" + dim.id + ".json",
                WriteJson(Json(Obj{{"type", name}, {"generator", Obj{{"type", "minecraft:noise"}, {"settings", name},
                    {"biome_source", Obj{{"type", "minecraft:multi_noise"}, {"biomes", std::move(entries)}}}}}}), true) + "\n", {}});
            continue;
        }

        std::ostringstream biome;
        biome << "{\n"
              << "  \"attributes\": {\n"
              << "    \"minecraft:visual/sky_color\": \"" << HashColor(dim.sky) << "\",\n"
              << "    \"minecraft:visual/fog_color\": \"" << HashColor(dim.fog) << "\"\n"
              << "  },\n"
              << "  \"carvers\": [\"minecraft:cave\", \"minecraft:cave_extra_underground\", \"minecraft:canyon\"],\n"
              << "  \"downfall\": 0.5,\n"
              << "  \"effects\": {\"water_color\": \"" << HashColor(dim.water) << "\"},\n"
              << "  \"features\": [[], [], [], [], [], [], [], [], [], [], []],\n"
              << "  \"has_precipitation\": false,\n"
              << "  \"spawn_costs\": {},\n"
              << "  \"spawners\": {\n"
              << "    \"ambient\": [], \"axolotls\": [], \"creature\": [], \"misc\": [],\n"
              << "    \"monster\": [\n"
              << "      {\"type\": \"minecraft:zombie\", \"maxCount\": 2, \"minCount\": 1, \"weight\": 10},\n"
              << "      {\"type\": \"minecraft:skeleton\", \"maxCount\": 1, \"minCount\": 1, \"weight\": 5}\n"
              << "    ],\n"
              << "    \"underground_water_creature\": [], \"water_ambient\": [], \"water_creature\": []\n"
              << "  },\n"
              << "  \"temperature\": 0.5\n"
              << "}\n";
        result.files.push_back({data + "worldgen/biome/" + dim.id + ".json", biome.str(), {}});

        result.files.push_back({data + "dimension/" + dim.id + ".json",
            "{\"type\":\"" + name + "\",\"generator\":{\"type\":\"minecraft:noise\",\"settings\":\"minecraft:overworld\","
            "\"biome_source\":{\"type\":\"minecraft:fixed\",\"biome\":\"" + name + "\"}}}\n", {}});
    }
    // --- structures: the template itself, plus (when spacing is set) jigsaw generation so it appears in the world ---
    for (const auto& structure : structures)
    {
        const std::string name = modId + ":" + structure.id;
        result.files.push_back({data + "structure/" + structure.id + ".nbt", structure.nbt, {}});
        if (structure.spacing <= 0) continue;
        result.files.push_back({data + "worldgen/template_pool/" + structure.id + ".json",
            "{\"fallback\":\"minecraft:empty\",\"elements\":[{\"weight\":1,\"element\":{\"element_type\":\"minecraft:single_pool_element\","
            "\"location\":\"" + name + "\",\"projection\":\"rigid\",\"processors\":\"minecraft:empty\"}}]}\n", {}});
        Arr biomeIds;
        for (const auto& biome : structure.biomes) biomeIds.push_back(Json(biome));
        result.files.push_back({data + "worldgen/structure/" + structure.id + ".json",
            WriteJson(Json(Obj{{"type", "minecraft:jigsaw"}, {"biomes", std::move(biomeIds)}, {"step", "surface_structures"},
                {"spawn_overrides", Obj{}}, {"terrain_adaptation", structure.adapt}, {"start_pool", name}, {"size", 1},
                {"start_height", Obj{{"absolute", -structure.sink}}}, {"project_start_to_heightmap", structure.heightmap},
                {"max_distance_from_center", 80}, {"use_expansion_hack", false}}), true) + "\n", {}});
    }
    // Structure sets: structures that share a set are chosen between by weight at each placement point.
    std::map<std::string, std::vector<const StructureDefinition*>> groups;
    for (const auto& structure : structures)
        if (structure.spacing > 0) groups[structure.set].push_back(&structure);
    for (const auto& group : groups)
    {
        const StructureDefinition& first = *group.second.front();
        Arr members;
        for (const auto* member : group.second)
        {
            if (member->spacing != first.spacing || member->separation != first.separation)
            { result.errors.push_back("Structures in the set '" + group.first + "' must share the same spacing and separation."); return result; }
            if (member->avoid != first.avoid)
            { result.errors.push_back("Structures in the set '" + group.first + "' must share the same 'avoid' setting (" + first.avoid + " vs " + member->avoid + ")."); return result; }
            members.push_back(Json(Obj{{"structure", modId + ":" + member->id}, {"weight", member->weight}}));
        }
        uint32_t salt = 2166136261u;
        for (unsigned char ch : modId + ":" + group.first) salt = (salt ^ ch) * 16777619u;
        Obj placement{{"type", "minecraft:random_spread"}, {"spacing", first.spacing}, {"separation", first.separation}, {"salt", static_cast<double>(salt & 0x7fffffff)}};
        Obj set{{"structures", std::move(members)}, {"placement", std::move(placement)}};
        if (!first.avoid.empty())
        {
            const auto colon = first.avoid.find(':');
            set["placement"] = [&]
            {
                Obj withZone = *std::get_if<Obj>(&set["placement"].value);
                withZone["exclusion_zone"] = Obj{{"other_set", modId + ":" + first.avoid.substr(0, colon)}, {"chunk_count", std::atoi(first.avoid.c_str() + colon + 1)}};
                return Json(withZone);
            }();
        }
        result.files.push_back({data + "worldgen/structure_set/" + group.first + ".json", WriteJson(Json(set), true) + "\n", {}});
    }
    // --- timelines and the clocks they run on ---
    std::set<std::string> clocksWritten;
    for (const auto& timeline : timelines)
    {
        if (clocksWritten.insert(timeline.clock).second)
            result.files.push_back({data + "world_clock/" + timeline.clock + ".json", "{}\n", {}});
        Obj markers;
        for (const auto& marker : timeline.markers) markers[modId + ":" + marker.first] = Obj{{"ticks", marker.second}, {"show_in_commands", true}};
        Obj document{{"clock", modId + ":" + timeline.clock}, {"period_ticks", timeline.period}};
        if (!markers.empty()) document["time_markers"] = std::move(markers);
        document["tracks"] = timeline.tracks;
        result.files.push_back({data + "timeline/" + timeline.id + ".json", WriteJson(Json(document), true) + "\n", {}});
    }
    // --- plant patches: a simple_block configured feature and a placed feature that scatters it over suitable ground ---
    for (const auto& patch : patches)
    {
        if (patch.lake)
        {
            const auto state = [](const std::string& name, bool fluid)
            {
                Obj block{{"Name", name}};
                if (fluid) block["Properties"] = Obj{{"level", "0"}};
                return Json(Obj{{"type", "minecraft:simple_state_provider"}, {"state", block}});
            };
            const Json cannotReplace = Obj{{"type", "minecraft:not"}, {"predicate", Obj{{"type", "minecraft:matching_block_tag"}, {"tag", "minecraft:features_cannot_replace"}}}};
            result.files.push_back({data + "worldgen/configured_feature/" + patch.id + ".json",
                WriteJson(Json(Obj{{"type", "minecraft:lake"}, {"config", Obj{{"fluid", state(patch.fluid, true)}, {"barrier", state(patch.barrier, false)},
                    {"can_place_feature", Obj{{"type", "minecraft:true"}}}, {"can_replace_with_air_or_fluid", cannotReplace}, {"can_replace_with_barrier", cannotReplace}}}}), true) + "\n", {}});
            result.files.push_back({data + "worldgen/placed_feature/" + patch.id + ".json",
                WriteJson(Json(Obj{{"feature", modId + ":" + patch.id}, {"placement", Arr{
                    Json(Obj{{"type", "minecraft:rarity_filter"}, {"chance", patch.rarity}}), Json(Obj{{"type", "minecraft:in_square"}}),
                    Json(Obj{{"type", "minecraft:heightmap"}, {"heightmap", "WORLD_SURFACE_WG"}}), Json(Obj{{"type", "minecraft:biome"}})}}}), true) + "\n", {}});
            continue;
        }
        result.files.push_back({data + "worldgen/configured_feature/" + patch.id + ".json",
            WriteJson(Json(Obj{{"type", "minecraft:simple_block"}, {"config", Obj{{"to_place", Obj{{"type", "minecraft:simple_state_provider"}, {"state", Obj{{"Name", patch.block}}}}}}}}), true) + "\n", {}});
        Arr grounds;
        for (const auto& ground : patch.ground) grounds.push_back(Json(ground));
        const auto trapezoid = [](double bound) { return Json(Obj{{"type", "minecraft:trapezoid"}, {"min", -bound}, {"max", bound}, {"plateau", 0}}); };
        Arr placement;
        placement.push_back(patch.rarity > 1 ? Json(Obj{{"type", "minecraft:rarity_filter"}, {"chance", patch.rarity}}) : Json(Obj{{"type", "minecraft:count"}, {"count", 1}}));
        placement.push_back(Obj{{"type", "minecraft:in_square"}});
        placement.push_back(Obj{{"type", "minecraft:heightmap"}, {"heightmap", "WORLD_SURFACE_WG"}});
        placement.push_back(Obj{{"type", "minecraft:biome"}});
        placement.push_back(Obj{{"type", "minecraft:count"}, {"count", patch.count}});
        placement.push_back(Obj{{"type", "minecraft:random_offset"}, {"xz_spread", trapezoid(patch.spread)}, {"y_spread", trapezoid(3)}});
        const Json airAbove = Obj{{"type", "minecraft:matching_blocks"}, {"blocks", "minecraft:air"}};
        const Json groundBelow = Obj{{"type", "minecraft:matching_blocks"}, {"offset", Arr{Json(0), Json(-1), Json(0)}}, {"blocks", grounds}};
        const Json predicate = Obj{{"type", "minecraft:all_of"}, {"predicates", Arr{airAbove, groundBelow}}};
        placement.push_back(Obj{{"type", "minecraft:block_predicate_filter"}, {"predicate", predicate}});
        result.files.push_back({data + "worldgen/placed_feature/" + patch.id + ".json",
            WriteJson(Json(Obj{{"feature", modId + ":" + patch.id}, {"placement", std::move(placement)}}), true) + "\n", {}});
    }
    return result;
}
}
