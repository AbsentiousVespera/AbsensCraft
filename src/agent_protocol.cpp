#include "agent_protocol.h"
#include "json_value.h"
#include "voxel_model.h"
#include "block_workspace.h"
#include "procedure_codegen.h"
#include "mod_codegen.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>

namespace absenscraft
{
namespace
{
    int Integer(const JsonValue* value, const char* field, int fallback)
    {
        if (!value) return fallback;
        if (!std::holds_alternative<double>(value->value)) throw std::runtime_error(std::string("Field must be an integer: ") + field);
        const double number = value->NumberOr();
        if (number < std::numeric_limits<int>::min() || number > std::numeric_limits<int>::max() || number != std::floor(number))
            throw std::runtime_error(std::string("Field must be an integer: ") + field);
        return static_cast<int>(number);
    }

    uint32_t Unsigned(const JsonValue* value,const char* field,uint32_t fallback)
    {
        if(!value) return fallback;
        if(!std::holds_alternative<double>(value->value)) throw std::runtime_error(std::string("Field must be a non-negative integer: ")+field);
        const double number=value->NumberOr();
        if(number<0.0||number>std::numeric_limits<uint32_t>::max()||number!=std::floor(number))
            throw std::runtime_error(std::string("Field must be a non-negative 32-bit integer: ")+field);
        return static_cast<uint32_t>(number);
    }

    std::string String(const JsonValue* value, const char* field, const std::string& fallback = {})
    {
        if (!value) return fallback;
        if (!std::holds_alternative<std::string>(value->value)) throw std::runtime_error(std::string("Field must be a string: ") + field);
        return value->StringOr();
    }

    VoxelCoord Coord(const JsonValue* value, const char* field)
    {
        if (!value || !value->AsArray() || value->AsArray()->size() != 3)
            throw std::runtime_error(std::string("Field must be [x,y,z]: ") + field);
        const auto& array = *value->AsArray();
        return {Integer(&array[0], field, 0), Integer(&array[1], field, 0), Integer(&array[2], field, 0)};
    }

    JsonValue Coord(const VoxelCoord& coord) { return JsonValue::Array{coord.x, coord.y, coord.z}; }

    JsonValue BoundsJson(const VoxelBounds& bounds, const VoxelCoord& origin)
    {
        JsonValue::Object result{{"empty", bounds.empty}};
        if (!bounds.empty)
        {
            result["min"] = Coord(bounds.min);
            result["max"] = Coord(bounds.max);
            result["worldMin"] = Coord({bounds.min.x + origin.x, bounds.min.y + origin.y, bounds.min.z + origin.z});
            result["worldMax"] = Coord({bounds.max.x + origin.x, bounds.max.y + origin.y, bounds.max.z + origin.z});
        }
        return result;
    }

    JsonValue ModelInfo(const VoxelModel& model)
    {
        JsonValue::Array palette;
        for (const auto& material : model.Materials())
            palette.emplace_back(JsonValue::Object{{"id", static_cast<unsigned>(material.id)}, {"name", material.name}, {"rgba", material.rgba}});
        const auto& dimensions = model.Dimensions();
        return JsonValue::Object{
            {"id", model.Id()}, {"name", model.Name()},
            {"dimensions", JsonValue::Array{dimensions.x, dimensions.y, dimensions.z}},
            {"origin", Coord(model.Origin())}, {"voxelCount", static_cast<double>(model.VoxelCount())},
            {"cellCount", static_cast<double>(model.CellCount())}, {"bounds", BoundsJson(model.Bounds(), model.Origin())},
            {"palette", std::move(palette)}
        };
    }

    JsonValue Success(const JsonValue& id, JsonValue result)
    {
        return JsonValue::Object{{"id", id}, {"ok", true}, {"result", std::move(result)}};
    }

    JsonValue Failure(const JsonValue& id, const std::string& code, const std::string& message)
    {
        return JsonValue::Object{{"id", id}, {"ok", false}, {"error", JsonValue::Object{{"code", code}, {"message", message}}}};
    }

    JsonValue ResultFor(const VoxelResult& result)
    {
        if (!result.ok) throw std::runtime_error(result.code + ":" + result.message);
        return JsonValue::Object{{"message", result.message}};
    }

    JsonValue Handle(const JsonValue& request, std::optional<VoxelModel>& model, BlockWorkspace& workspace)
    {
        const JsonValue* id = request.Find("id");
        const JsonValue requestId = id ? *id : JsonValue(nullptr);
        try
        {
            if (!request.AsObject()) return Failure(requestId, "InvalidRequest", "Request must be a JSON object.");
            const std::string op = String(request.Find("op"), "op");
            if (op.empty()) return Failure(requestId, "InvalidRequest", "Missing operation field 'op'.");
            if (op == "GetWorkspace") return Success(requestId, workspace.ToJson());
            if (op == "LoadWorkspace")
            {
                workspace = BlockWorkspace::Load(std::filesystem::u8path(String(request.Find("path"), "path")));
                return Success(requestId, workspace.ToJson());
            }
            if (op == "SaveWorkspace")
            {
                const std::string path = String(request.Find("path"), "path");
                workspace.Save(std::filesystem::u8path(path));
                return Success(requestId, JsonValue::Object{{"path", path}, {"workspace", workspace.ToJson()}});
            }
            if (op == "ExportDatapack")
            {
                // Writes the compiled datapack files under <dataRoot>/ (a project's src/main/resources/data folder).
                const std::string ns = String(request.Find("namespace"), "namespace");
                const std::filesystem::path root = std::filesystem::u8path(String(request.Find("dataRoot"), "dataRoot"));
                const ProcedureDatapackResult compiled = CompileDatapack(workspace, ns);
                if (!compiled.Succeeded())
                {
                    std::string message;
                    for (const auto& error : compiled.errors) message += (message.empty() ? "" : " | ") + error;
                    return Failure(requestId, "CompileFailed", message.empty() ? "The procedure compiled to nothing." : message);
                }
                JsonValue::Array written;
                for (const auto& file : compiled.files)
                {
                    const std::filesystem::path target = root / std::filesystem::u8path(file.path);
                    std::filesystem::create_directories(target.parent_path());
                    std::ofstream output(target, std::ios::binary | std::ios::trunc);
                    output << file.content;
                    if (!output) throw std::runtime_error("Could not write " + target.string());
                    written.emplace_back(file.path);
                }
                return Success(requestId, JsonValue::Object{{"files", std::move(written)}});
            }
            if (op == "ExportMod")
            {
                // Writes block registration code, assets and loot tables for every define.block into a mod project.
                const std::string modId = String(request.Find("modId"), "modId");
                const std::string javaPackage = String(request.Find("package"), "package");
                const std::filesystem::path root = std::filesystem::u8path(String(request.Find("projectRoot"), "projectRoot"));
                std::string vanillaNoise;
                if (const JsonValue* noisePath = request.Find("noiseSettingsBase"))
                {
                    std::ifstream input(std::filesystem::u8path(String(noisePath, "noiseSettingsBase")), std::ios::binary);
                    if (!input) return Failure(requestId, "NoiseSettingsMissing", "Could not read the vanilla noise settings file.");
                    vanillaNoise.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
                }
                const ModCompileResult compiled = CompileModContent(workspace, modId, javaPackage, vanillaNoise);
                if (!compiled.Succeeded())
                {
                    std::string message;
                    for (const auto& error : compiled.errors) message += (message.empty() ? "" : " | ") + error;
                    return Failure(requestId, "CompileFailed", message.empty() ? "The procedure compiled to nothing." : message);
                }
                JsonValue::Array written;
                for (const auto& file : compiled.files)
                {
                    const std::filesystem::path target = root / std::filesystem::u8path(file.path);
                    std::filesystem::create_directories(target.parent_path());
                    if (!file.sourceFile.empty())
                    {
                        std::error_code copyError;
                        std::filesystem::copy_file(std::filesystem::u8path(file.sourceFile), target, std::filesystem::copy_options::overwrite_existing, copyError);
                        if (copyError) throw std::runtime_error("Could not copy texture " + file.sourceFile + ": " + copyError.message());
                    }
                    else
                    {
                        std::ofstream output(target, std::ios::binary | std::ios::trunc);
                        output << file.content;
                        if (!output) throw std::runtime_error("Could not write " + target.string());
                    }
                    written.emplace_back(file.path);
                }
                return Success(requestId, JsonValue::Object{{"files", std::move(written)}});
            }
            if (op == "AddBlock")
            {
                const std::string type = String(request.Find("type"), "type");
                const std::string label = String(request.Find("label"), "label");
                const int index = Integer(request.Find("index"), "index", static_cast<int>(workspace.Blocks().size()));
                if (index < 0 || static_cast<size_t>(index) > workspace.Blocks().size()) return Failure(requestId, "InvalidIndex", "Block insertion index is outside the procedure.");
                const std::string parentId = String(request.Find("parentId"), "parentId");
                const std::string input = String(request.Find("input"), "input");
                workspace.Add(type, label, static_cast<size_t>(index), parentId, input);
                return Success(requestId, workspace.ToJson());
            }
            if (op == "ConnectNext" || op == "ConnectInput")
            {
                const std::string sourceId = String(request.Find("sourceId"), "sourceId");
                const std::string targetId = String(request.Find("targetId"), "targetId");
                const bool connected = op == "ConnectNext"
                    ? workspace.ConnectNext(sourceId, targetId)
                    : workspace.ConnectInput(sourceId, String(request.Find("input"), "input"), targetId);
                if (!connected) return Failure(requestId, "InvalidConnection", "Both block IDs must exist and differ; ConnectInput also requires an input name.");
                return Success(requestId, workspace.ToJson());
            }
            if (op == "RemoveBlock")
            {
                if (!workspace.Remove(String(request.Find("blockId"), "blockId"))) return Failure(requestId, "UnknownBlock", "No block with that ID exists.");
                return Success(requestId, workspace.ToJson());
            }
            if (op == "SetBlockField")
            {
                const std::string blockId = String(request.Find("blockId"), "blockId");
                const std::string field = String(request.Find("field"), "field");
                const JsonValue* value = request.Find("value");
                if (field.empty() || !value) return Failure(requestId, "InvalidRequest", "SetBlockField requires a field name and JSON value.");
                auto& blocks = workspace.Blocks();
                auto block = std::find_if(blocks.begin(), blocks.end(), [&](const auto& candidate) { return candidate.id == blockId; });
                if (block == blocks.end()) return Failure(requestId, "UnknownBlock", "No block with that ID exists.");
                block->fields[field] = *value;
                return Success(requestId, workspace.ToJson());
            }
            if (op == "CreateModel")
            {
                const std::string modelId = String(request.Find("modelId"), "modelId", "voxel-model-1");
                const std::string name = String(request.Find("name"), "name", "Untitled Voxel Model");
                const VoxelDimensions dimensions{Integer(request.Find("width"), "width", 32), Integer(request.Find("height"), "height", 32), Integer(request.Find("depth"), "depth", 32)};
                VoxelModel created = VoxelModel::Create(modelId, name, dimensions);
                if (request.Find("origin"))
                {
                    const VoxelResult originResult=created.SetOrigin(Coord(request.Find("origin"), "origin"));
                    if(!originResult.ok) return Failure(requestId,originResult.code,originResult.message);
                    created.ClearHistory();
                }
                model=std::move(created);
                return Success(requestId, ModelInfo(*model));
            }
            if (op == "LoadModel")
            {
                VoxelModel loaded = VoxelModel::Load(std::filesystem::u8path(String(request.Find("path"), "path")));
                model = std::move(loaded);
                return Success(requestId, ModelInfo(*model));
            }
            if (!model) return Failure(requestId, "NoModel", "CreateModel or LoadModel before issuing model operations.");

            if (op == "GetModelInfo") return Success(requestId, ModelInfo(*model));
            if (op == "GetVoxel")
            {
                const VoxelCoord position = Coord(request.Find("position"), "position");
                if (!model->Contains(position)) return Failure(requestId, "OutOfBounds", "Voxel coordinate is outside the grid.");
                return Success(requestId, JsonValue::Object{{"position", Coord(position)}, {"material", static_cast<unsigned>(model->GetVoxel(position))}, {"occupied", model->GetVoxel(position) != 0}});
            }
            if (op == "SetVoxel" || op == "RemoveVoxel" || op == "SetVoxelMaterial")
            {
                const VoxelCoord position = Coord(request.Find("position"), "position");
                VoxelResult result;
                if (op == "RemoveVoxel") result = model->RemoveVoxel(position);
                else
                {
                    const int material = Integer(request.Find("material"), "material", -1);
                    if (material <= 0 || material > std::numeric_limits<uint16_t>::max()) return Failure(requestId, "InvalidMaterial", "Material must be an existing palette ID from 1 to 65535.");
                    result = op == "SetVoxel" ? model->SetVoxel(position, static_cast<uint16_t>(material)) : model->SetVoxelMaterial(position, static_cast<uint16_t>(material));
                }
                if (!result.ok) return Failure(requestId, result.code, result.message);
                return Success(requestId, ResultFor(result));
            }
            if (op == "BatchEdit")
            {
                const JsonValue* editsValue = request.Find("edits");
                const auto* editsJson = editsValue ? editsValue->AsArray() : nullptr;
                if (!editsJson) return Failure(requestId, "InvalidRequest", "edits must be an array of {position, material} objects.");
                std::vector<VoxelEdit> edits;
                edits.reserve(editsJson->size());
                for (const auto& item : *editsJson)
                {
                    const int material = Integer(item.Find("material"), "material", -1);
                    if (material < 0 || material > std::numeric_limits<uint16_t>::max()) return Failure(requestId, "InvalidMaterial", "Batch material IDs must be between 0 and 65535; 0 removes a voxel.");
                    edits.push_back({Coord(item.Find("position"), "position"), static_cast<uint16_t>(material)});
                }
                const VoxelResult result = model->ApplyBatch(edits);
                if (!result.ok) return Failure(requestId, result.code, result.message);
                return Success(requestId, JsonValue::Object{{"message", result.message}, {"affected", static_cast<double>(result.affected)}});
            }
            if (op == "ResizeGrid")
            {
                const VoxelDimensions dimensions{Integer(request.Find("width"), "width", 0), Integer(request.Find("height"), "height", 0), Integer(request.Find("depth"), "depth", 0)};
                const VoxelResult result = model->Resize(dimensions);
                if (!result.ok) return Failure(requestId, result.code, result.message);
                return Success(requestId, ModelInfo(*model));
            }
            if (op == "SetOrigin")
            {
                const VoxelResult result = model->SetOrigin(Coord(request.Find("origin"), "origin"));
                if (!result.ok) return Failure(requestId, result.code, result.message);
                return Success(requestId, ModelInfo(*model));
            }
            if (op == "AddMaterial")
            {
                const int materialId = Integer(request.Find("material"), "material", -1);
                const uint32_t color = Unsigned(request.Find("rgba"), "rgba", 0x62bfa0ff);
                if (materialId <= 0 || materialId > std::numeric_limits<uint16_t>::max()) return Failure(requestId, "InvalidMaterial", "Material ID must be between 1 and 65535.");
                const VoxelResult result=model->AddMaterial({static_cast<uint16_t>(materialId),String(request.Find("name"),"name"),color});
                if(!result.ok) return Failure(requestId,result.code,result.message);
                return Success(requestId,ModelInfo(*model));
            }
            if (op == "GetModelBounds") return Success(requestId, BoundsJson(model->Bounds(), model->Origin()));
            if (op == "QueryVoxels")
            {
                const auto& d = model->Dimensions();
                const VoxelCoord min = request.Find("min") ? Coord(request.Find("min"), "min") : VoxelCoord{0,0,0};
                const VoxelCoord max = request.Find("max") ? Coord(request.Find("max"), "max") : VoxelCoord{d.x - 1, d.y - 1, d.z - 1};
                const int limitValue = Integer(request.Find("limit"), "limit", 10000);
                if (limitValue < 0 || limitValue > 1'000'000) return Failure(requestId, "InvalidLimit", "limit must be between 0 and 1,000,000.");
                bool truncated = false;
                const auto voxels = model->QueryVoxels(min, max, static_cast<size_t>(limitValue), truncated);
                JsonValue::Array entries;
                for (const auto& voxel : voxels)
                    entries.emplace_back(JsonValue::Object{{"position", Coord(voxel.position)}, {"material", static_cast<unsigned>(voxel.material)}});
                return Success(requestId, JsonValue::Object{{"voxels", std::move(entries)}, {"truncated", truncated}, {"returned", static_cast<double>(voxels.size())}});
            }
            if (op == "Undo" || op == "Redo")
            {
                const VoxelResult result = op == "Undo" ? model->Undo() : model->Redo();
                if (!result.ok) return Failure(requestId, result.code, result.message);
                return Success(requestId, ModelInfo(*model));
            }
            if (op == "ValidateModel")
            {
                const VoxelResult result = model->Validate();
                return Success(requestId, JsonValue::Object{{"valid", result.ok}, {"code", result.code}, {"message", result.message}});
            }
            if (op == "SaveModel")
            {
                const std::string path = String(request.Find("path"), "path");
                model->Save(std::filesystem::u8path(path));
                return Success(requestId, JsonValue::Object{{"path", path}, {"voxelCount", static_cast<double>(model->VoxelCount())}});
            }
            if (op == "ExportModel")
            {
                const std::string path = String(request.Find("path"), "path");
                ExportVoxelObj(*model, std::filesystem::u8path(path));
                return Success(requestId, JsonValue::Object{{"path", path}, {"format", "obj"}});
            }
            return Failure(requestId, "UnknownOperation", "Unknown operation. Supported operations: CreateModel, GetModelInfo, GetVoxel, SetVoxel, RemoveVoxel, SetVoxelMaterial, AddMaterial, ResizeGrid, SetOrigin, GetModelBounds, QueryVoxels, BatchEdit, Undo, Redo, ValidateModel, SaveModel, LoadModel, ExportModel.");
        }
        catch (const std::exception& error)
        {
            const std::string message = error.what();
            const size_t separator = message.find(':');
            if (separator != std::string::npos) return Failure(requestId, message.substr(0, separator), message.substr(separator + 1));
            return Failure(requestId, "CommandFailed", message);
        }
    }
}

int RunAgentProtocol(std::istream& input, std::ostream& output)
{
    std::optional<VoxelModel> model;
    BlockWorkspace workspace;
    std::string line;
    while (std::getline(input, line))
    {
        if (line.empty()) continue;
        JsonValue response;
        try { response = Handle(ParseJson(line), model, workspace); }
        catch (const std::exception& error) { response = JsonValue::Object{{"id", nullptr}, {"ok", false}, {"error", JsonValue::Object{{"code", "InvalidJson"}, {"message", error.what()}}}}; }
        output << WriteJson(response) << '\n';
        output.flush();
        if (!output) return 1;
    }
    return 0;
}
}
