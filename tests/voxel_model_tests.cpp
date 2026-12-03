#include "agent_protocol.h"
#include "block_workspace.h"
#include "json_value.h"
#include "engine_sanity.h"
#include "preview_camera.h"
#include "preview_procedure.h"
#include "preview_project.h"
#include "procedure_codegen.h"
#include "mod_codegen.h"
#include "voxel_model.h"
#include "world_preview.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace
{
    void Check(bool condition, const char* message)
    {
        if (!condition) throw std::runtime_error(message);
    }

    void TestJson()
    {
        const auto parsed = absenscraft::ParseJson(R"({"a":[1,true,"hello\nworld"],"unicode":"\ud83d\ude80"})");
        Check(parsed.Find("a") && parsed.Find("a")->AsArray()->size() == 3, "JSON array parsing");
        const auto roundTrip = absenscraft::ParseJson(absenscraft::WriteJson(parsed));
        Check(roundTrip.Find("unicode")->StringOr() == "🚀", "JSON surrogate pair round trip");
        bool rejected = false;
        try { (void)absenscraft::ParseJson("{\"x\":1,\"x\":2}"); } catch (...) { rejected = true; }
        Check(rejected, "JSON duplicate keys must be rejected");
    }

    void TestEditingAndHistory()
    {
        using namespace absenscraft;
        VoxelModel model = VoxelModel::Create("test-model", "Test", {4,4,4});
        Check(model.SetVoxel({1,1,1}, 1).ok, "place voxel");
        Check(model.GetVoxel({1,1,1}) == 1 && model.VoxelCount() == 1, "get placed voxel");
        Check(model.SetVoxelMaterial({1,1,1}, 9).code == "UnknownMaterial", "unknown palette material rejected");
        Check(model.AddMaterial({9, "Copper", 0xd87945ff}).ok, "add palette material");
        Check(model.SetVoxelMaterial({1,1,1}, 9).ok && model.GetVoxel({1,1,1}) == 9, "paint voxel");
        Check(model.Undo().ok && model.GetVoxel({1,1,1}) == 1, "undo paint");
        Check(model.Redo().ok && model.GetVoxel({1,1,1}) == 9, "redo paint");
        Check(model.SetVoxel({4,0,0}, 1).code == "OutOfBounds", "out-of-bounds placement rejected");
        Check(model.SetOrigin({2147483647,0,0}).code == "InvalidOrigin", "world coordinate overflow rejected");
        Check(model.Resize({2049,1,1}).code == "InvalidDimensions", "oversized grid rejected");
        Check(model.SetVoxel({0,0,0}, 0).code == "InvalidMaterial", "empty material cannot be placed");
        const auto failedBatch = model.ApplyBatch({{{0,0,0},1}, {{99,0,0},1}});
        Check(!failedBatch.ok && model.VoxelCount() == 1 && model.GetVoxel({0,0,0}) == 0, "invalid batch is atomic");
        Check(model.ApplyBatch({{{0,0,0},1}, {{2,2,2},9}, {{0,0,0},0}}).ok, "batch editing");
        Check(model.VoxelCount() == 2 && model.GetVoxel({0,0,0}) == 0, "batch repeated coordinate resolves sequentially");
        Check(model.Undo().ok && model.VoxelCount() == 1, "batch undo");
        Check(model.Redo().ok && model.VoxelCount() == 2, "batch redo");
        Check(model.SetOrigin({-4,10,2}).ok, "set origin");
        const auto bounds = model.Bounds();
        Check(!bounds.empty && bounds.min == VoxelCoord{1,1,1}, "occupied model bounds");
        Check(model.Undo().ok && model.Origin() == VoxelCoord{}, "origin participates in history");
        Check(model.Resize({2,2,2}).ok && model.Dimensions().x == 2, "resize grid");
        Check(model.Undo().ok && model.Dimensions().x == 4, "resize undo");
        Check(model.Validate().ok, "model remains valid");
        Check(model.Undo().ok && model.Redo().ok, "history remains usable after resize/origin edits");
        Check(model.Undo().ok, "undo before branch");
        Check(model.SetVoxel({3,3,3},1).ok && model.Redo().code == "NothingToRedo", "new edit invalidates the redo branch");
        bool truncated = false;
        const auto queried = model.QueryVoxels({0,0,0}, {3,3,3}, 1, truncated);
        Check(queried.size() == 1 && truncated, "bounded query limit");
        for (int i = 0; i < 2000; ++i)
        {
            const VoxelCoord point{i % 4, (i / 4) % 4, (i / 16) % 4};
            Check(model.SetVoxel(point, 1).ok, "repeated mutation");
            Check(model.RemoveVoxel(point).ok, "repeated removal");
        }
        Check(model.Validate().ok, "integrity after repeated modifications");
    }

    void TestPersistenceAndExport()
    {
        using namespace absenscraft;
        const auto directory = std::filesystem::temp_directory_path() / "AbsensCraftVoxelTests";
        std::filesystem::create_directories(directory);
        const auto modelPath = directory / "round-trip.acvox";
        const auto objPath = directory / "round-trip.obj";
        VoxelModel model = VoxelModel::Create("round-trip", "Round Trip", {3,2,2});
        Check(model.AddMaterial({2, "Blue", 0x4477ccff}).ok, "create second material");
        Check(model.ApplyBatch({{{0,0,0},1}, {{1,0,0},2}, {{2,1,1},1}}).ok, "populate persistence model");
        Check(model.SetOrigin({-10,5,2}).ok, "set persistence origin");
        const std::string serialized = model.Serialize();
        VoxelModel fromText = VoxelModel::Deserialize(serialized);
        Check(fromText.Serialize(false) == model.Serialize(false), "serialization round trip is deterministic");
        model.Save(modelPath);
        VoxelModel loaded = VoxelModel::Load(modelPath);
        Check(loaded.Serialize(false) == model.Serialize(false), "file persistence round trip");
        ExportVoxelObj(loaded, objPath);
        std::ifstream obj(objPath);
        const std::string content((std::istreambuf_iterator<char>(obj)), std::istreambuf_iterator<char>());
        Check(content.find("v ") != std::string::npos && content.find("f ") != std::string::npos, "OBJ contains actual mesh geometry");
        obj.close();
        std::filesystem::remove_all(directory);
    }

    void TestAgentWorkflow()
    {
        using namespace absenscraft;
        const auto directory = std::filesystem::temp_directory_path() / "AbsensCraftVoxelAgentTests";
        std::filesystem::create_directories(directory);
        const auto modelPath = (directory / "agent.acvox").u8string();
        const auto objPath = (directory / "agent.obj").u8string();
        std::ostringstream commands;
        auto add = [&](JsonValue::Object object) { commands << WriteJson(object) << '\n'; };
        add({{"id",1},{"op","CreateModel"},{"modelId","agent-demo"},{"name","Agent Demo"},{"width",8},{"height",8},{"depth",8},{"origin",JsonValue::Array{-2,0,3}}});
        add({{"id",2},{"op","AddMaterial"},{"material",2},{"name","Copper"},{"rgba",0xd87945ffu}});
        add({{"id",3},{"op","BatchEdit"},{"edits",JsonValue::Array{
            JsonValue::Object{{"position",JsonValue::Array{1,1,1}},{"material",1}},
            JsonValue::Object{{"position",JsonValue::Array{2,1,1}},{"material",2}},
            JsonValue::Object{{"position",JsonValue::Array{2,2,1}},{"material",1}}}}});
        add({{"id",4},{"op","QueryVoxels"},{"limit",20}});
        add({{"id",5},{"op","ValidateModel"}});
        add({{"id",6},{"op","SaveModel"},{"path",modelPath}});
        add({{"id",7},{"op","LoadModel"},{"path",modelPath}});
        add({{"id",8},{"op","ExportModel"},{"path",objPath}});
        add({{"id",9},{"op","SetVoxel"},{"position",JsonValue::Array{99,0,0}},{"material",1}});
        add({{"id",10},{"op","BatchEdit"},{"edits",JsonValue::Array{
            JsonValue::Object{{"position",JsonValue::Array{0,0,0}},{"material",1}},
            JsonValue::Object{{"position",JsonValue::Array{88,0,0}},{"material",1}}}}});
        add({{"id",11},{"op","GetVoxel"},{"position",JsonValue::Array{0,0,0}}});
        add({{"id",12},{"op","ValidateModel"}});
        std::istringstream input(commands.str());
        std::ostringstream output;
        Check(RunAgentProtocol(input, output) == 0, "agent protocol returns successfully");
        std::istringstream responses(output.str());
        std::string line;
        size_t count = 0;
        while (std::getline(responses, line))
        {
            const auto response = ParseJson(line);
            const int responseId=static_cast<int>(response.Find("id")->NumberOr());
            const bool succeeds=response.Find("ok")&&response.Find("ok")->BoolOr();
            Check(succeeds==(responseId!=9&&responseId!=10), "agent workflow returns the expected command status");
            if(responseId==9) Check(response.Find("error")->Find("code")->StringOr()=="OutOfBounds","agent coordinate error code");
            if(responseId==11) Check(response.Find("result")->Find("occupied")->BoolOr()==false,"failed batch left the model unchanged");
            ++count;
        }
        Check(count == 12, "one response per agent request");
        VoxelModel loaded = VoxelModel::Load(std::filesystem::u8path(modelPath));
        Check(loaded.VoxelCount() == 3 && loaded.Origin() == VoxelCoord{-2,0,3}, "agent model state persisted");
        Check(std::filesystem::exists(std::filesystem::u8path(objPath)), "agent export created OBJ");
        std::filesystem::remove_all(directory);
    }

    void TestMinecraftFunctionCompiler()
    {
        using namespace absenscraft;
        BlockWorkspace workspace;
        const auto result = CompileMinecraftFunction(workspace);
        Check(result.Succeeded(), "default procedure compiles to a Minecraft function");
        Check(result.output.find("scoreboard objectives add ac_count dummy") != std::string::npos, "compiler initializes score objectives");
        Check(result.output.find("if score @s ac_count matches 257.. run scoreboard players set @s ac_count 0") != std::string::npos,
            "compiler preserves comparison and nested variable action");
        Check(result.output.find("tellraw @s {\"text\":\"Game Over\"}") != std::string::npos, "compiler emits tellraw output");

        BlockWorkspace unsupported;
        unsupported.Blocks().clear();
        unsupported.Add("control.wait", "Wait for ticks");
        const auto rejected = CompileMinecraftFunction(unsupported);
        Check(!rejected.Succeeded() && !rejected.errors.empty(), "unsupported blocks fail with a visible diagnostic");
    }

    // A blank 64x64 skin: the exporter takes a box-rig creature's texture size from its skin file.
    std::string Blank64Png()
    {
        std::string raw;
        for (int y = 0; y < 64; ++y)
        {
            raw.push_back(0);
            raw.append(64 * 4, static_cast<char>(0x80));
        }
        return absenscraft::EncodeRgbaPng(64, 64, raw);
    }

    std::string AddProcedureBlock(absenscraft::BlockWorkspace& workspace, const char* type, const char* label)
    {
        workspace.Add(type, label);
        return workspace.Blocks().back().id;
    }

    void SetProcedureText(absenscraft::BlockWorkspace& workspace, const std::string& id, const char* field, const char* value)
    {
        for (auto& block : workspace.Blocks())
            if (block.id == id) block.fields[field] = value;
    }

    void SetProcedureNumber(absenscraft::BlockWorkspace& workspace, const std::string& id, const char* field, double value)
    {
        for (auto& block : workspace.Blocks())
            if (block.id == id) block.fields[field] = value;
    }

    void TestWorldPreview()
    {
        using namespace absenscraft;
        const PreviewCameraBasis basis = PreviewCameraBasisFromYawPitch(0.0f, 0.0f);
        Check(std::fabs(basis.flatForwardX) < 1.0e-5f && std::fabs(basis.flatForwardZ + 1.0f) < 1.0e-5f, "yaw 0 looks toward -Z");
        Check(std::fabs(basis.rightX - 1.0f) < 1.0e-5f && std::fabs(basis.rightZ) < 1.0e-5f, "yaw 0 right is +X");
        Check(std::fabs(basis.rightX - (-basis.flatForwardZ)) < 1.0e-5f && std::fabs(basis.rightZ - basis.flatForwardX) < 1.0e-5f,
            "right is flatForward cross up");
        const PreviewLook look = PreviewLookFromEye(4.0f, 5.0f, 6.0f, 0.0f, 0.0f);
        Check(std::fabs(look.targetX - 4.0f) < 1.0e-5f && std::fabs(look.targetY - 5.0f) < 1.0e-5f && std::fabs(look.targetZ - 5.0f) < 1.0e-5f,
            "eye look target is one block toward -Z");
        Check(std::fabs(look.upX) < 1.0e-5f && std::fabs(look.upY - 1.0f) < 1.0e-5f && std::fabs(look.upZ) < 1.0e-5f, "eye look up is +Y");
        const PreviewSkyColor day = PreviewSkyColorFor(PreviewTimeOfDay::Day, PreviewWeather::Clear);
        const PreviewSkyColor night = PreviewSkyColorFor(PreviewTimeOfDay::Night, PreviewWeather::Clear);
        Check(night.r < day.r && night.g < day.g && night.b < day.b, "night sky is darker than day");

        PreviewWorld landed;
        Check(landed.GetBlock(16, 0, 16) == 1 && landed.GetBlock(16, 1, 16) == 2 && landed.GetBlock(16, 2, 16) == 3, "flat plot is stone, dirt, and grass");
        Check(landed.GetBlock(16, 3, 16) == 0, "air sits above the grass");
        landed.Tick(2.0);
        Check(landed.OnGround() && std::fabs(landed.FeetY() - 3.0f) < 0.001f, "dropped player feet rest on the grass");

        const float originX = landed.FeetX();
        const float originZ = landed.FeetZ();
        landed.SetYawPitch(0.0f, 0.0f);
        landed.SetMoveInput(1.0f, 0.0f);
        landed.Tick(0.5);
        Check(landed.FeetZ() < originZ - 1.0f, "W at yaw 0 moves toward -Z");
        Check(std::fabs(landed.FeetX() - originX) < 0.05f, "W at yaw 0 does not change X");
        const float strafedZ = landed.FeetZ();
        landed.SetMoveInput(0.0f, 1.0f);
        landed.Tick(0.5);
        Check(landed.FeetX() > originX + 1.0f, "D at yaw 0 moves toward +X");
        Check(std::fabs(landed.FeetZ() - strafedZ) < 0.05f, "D at yaw 0 does not change Z");

        PreviewWorld turned;
        turned.Tick(2.0);
        const float turnedX = turned.FeetX();
        turned.SetYawPitch(1.5707963f, 0.0f);
        turned.SetMoveInput(1.0f, 0.0f);
        turned.Tick(0.5);
        Check(turned.FeetX() < turnedX - 1.0f, "W at yaw 90 degrees moves toward -X");

        PreviewWorld blocked;
        blocked.Tick(2.0);
        const float blockedX = blocked.FeetX();
        Check(blocked.SetBlock(16, 3, 14, 1) && blocked.SetBlock(16, 4, 14, 1), "place a wall in front of the player");
        blocked.SetYawPitch(0.0f, 0.0f);
        blocked.SetMoveInput(1.0f, 0.0f);
        blocked.Tick(1.0);
        Check(blocked.FeetZ() > 15.2f && blocked.FeetZ() < 15.45f, "player stops against the wall");
        Check(std::fabs(blocked.FeetX() - blockedX) < 0.05f && std::fabs(blocked.FeetY() - 3.0f) < 0.001f, "wall contact keeps the player on the ground");

        BlockWorkspace workspace;
        workspace.Blocks().clear();
        const std::string start = AddProcedureBlock(workspace, "event.server_start", "When the server starts");
        const std::string time = AddProcedureBlock(workspace, "action.set_time", "Set the world time");
        const std::string weather = AddProcedureBlock(workspace, "action.set_weather", "Set the world weather");
        const std::string hello = AddProcedureBlock(workspace, "action.print", "Print text");
        const std::string setCount = AddProcedureBlock(workspace, "variable.set", "Set a variable");
        const std::string hiddenIf = AddProcedureBlock(workspace, "logic.if", "If a condition is true");
        const std::string hiddenCompare = AddProcedureBlock(workspace, "math.compare", "Compare two values");
        const std::string hiddenVariable = AddProcedureBlock(workspace, "variable.get", "Variable value");
        const std::string hiddenNumber = AddProcedureBlock(workspace, "math.number", "Number");
        const std::string hiddenPrint = AddProcedureBlock(workspace, "action.print", "Print text");
        const std::string shownIf = AddProcedureBlock(workspace, "logic.if", "If a condition is true");
        const std::string shownCompare = AddProcedureBlock(workspace, "math.compare", "Compare two values");
        const std::string shownVariable = AddProcedureBlock(workspace, "variable.get", "Variable value");
        const std::string shownNumber = AddProcedureBlock(workspace, "math.number", "Number");
        const std::string shownPrint = AddProcedureBlock(workspace, "action.print", "Print text");
        const std::string gift = AddProcedureBlock(workspace, "action.give_item", "Give an item to the player");
        const std::string joined = AddProcedureBlock(workspace, "event.player_join", "When a player joins");
        const std::string thunder = AddProcedureBlock(workspace, "action.set_weather", "Set the world weather");
        SetProcedureText(workspace, time, "time", "night");
        SetProcedureText(workspace, weather, "weather", "rain");
        SetProcedureText(workspace, hello, "text", "hello");
        SetProcedureText(workspace, setCount, "variable", "Count");
        SetProcedureNumber(workspace, setCount, "value", 10.0);
        SetProcedureText(workspace, hiddenVariable, "variable", "Count");
        SetProcedureNumber(workspace, hiddenNumber, "number", 100.0);
        SetProcedureText(workspace, hiddenPrint, "text", "nope");
        SetProcedureText(workspace, shownVariable, "variable", "Count");
        SetProcedureNumber(workspace, shownNumber, "number", 5.0);
        SetProcedureText(workspace, shownPrint, "text", "yes");
        SetProcedureText(workspace, gift, "item", "minecraft:stone");
        SetProcedureText(workspace, thunder, "weather", "thunder");
        Check(workspace.ConnectNext(start, time) && workspace.ConnectNext(time, weather) && workspace.ConnectNext(weather, hello) &&
            workspace.ConnectNext(hello, setCount) && workspace.ConnectNext(setCount, hiddenIf) && workspace.ConnectNext(hiddenIf, shownIf) &&
            workspace.ConnectNext(shownIf, gift), "server start chain connects");
        Check(workspace.ConnectInput(hiddenIf, "COND", hiddenCompare) && workspace.ConnectInput(hiddenCompare, "A", hiddenVariable) &&
            workspace.ConnectInput(hiddenCompare, "B", hiddenNumber) && workspace.ConnectInput(hiddenIf, "DO", hiddenPrint), "hidden comparison connects");
        Check(workspace.ConnectInput(shownIf, "COND", shownCompare) && workspace.ConnectInput(shownCompare, "A", shownVariable) &&
            workspace.ConnectInput(shownCompare, "B", shownNumber) && workspace.ConnectInput(shownIf, "DO", shownPrint), "visible comparison connects");
        Check(workspace.ConnectNext(joined, thunder), "player join stays on its own hat");

        PreviewWorld simulated;
        simulated.Tick(0.1);
        const PreviewProcedureResult started = ApplyPreviewEvent(simulated, workspace, "event.server_start");
        Check(started.hatsRun == 1 && started.warnings.empty(), "server start runs without warnings");
        Check(simulated.TimeOfDay() == PreviewTimeOfDay::Night, "server start sets night");
        Check(simulated.Weather() == PreviewWeather::Rain, "server start sets rain and does not run player join");
        Check(simulated.Chat().size() == 2 && simulated.Chat()[0] == "hello" && simulated.Chat()[1] == "yes", "server start prints the passing message");
        Check(simulated.Inventory().size() == 1 && simulated.Inventory()[0].id == "minecraft:stone" && simulated.Inventory()[0].count == 1, "server start gives one stone");

        BlockWorkspace waiting;
        waiting.Blocks().clear();
        const std::string waitHat = AddProcedureBlock(waiting, "event.server_start", "When the server starts");
        const std::string wait = AddProcedureBlock(waiting, "control.wait", "Wait for ticks");
        const std::string afterWait = AddProcedureBlock(waiting, "action.set_weather", "Set the world weather");
        SetProcedureText(waiting, afterWait, "weather", "rain");
        Check(waiting.ConnectNext(waitHat, wait) && waiting.ConnectNext(wait, afterWait), "wait stays in the chain");
        PreviewWorld unchanged;
        const PreviewTimeOfDay timeBefore = unchanged.TimeOfDay();
        const PreviewProcedureResult waited = ApplyPreviewEvent(unchanged, waiting, "event.server_start");
        Check(waited.warnings.size() == 1 && waited.warnings[0].find("control.wait") != std::string::npos, "wait reports a warning");
        Check(unchanged.TimeOfDay() == timeBefore && unchanged.Chat().empty() && unchanged.Inventory().empty(), "wait does not change the preview");
        Check(unchanged.Weather() == PreviewWeather::Rain, "commands after wait still run");

        BlockWorkspace repeating;
        repeating.Blocks().clear();
        const std::string repeatHat = AddProcedureBlock(repeating, "event.server_start", "When the server starts");
        const std::string repeat = AddProcedureBlock(repeating, "control.repeat", "Repeat actions");
        const std::string repeatTime = AddProcedureBlock(repeating, "action.set_time", "Set the world time");
        SetProcedureText(repeating, repeatTime, "time", "night");
        Check(repeating.ConnectNext(repeatHat, repeat) && repeating.ConnectInput(repeat, "DO", repeatTime), "repeat body connects");
        PreviewWorld skipped;
        const PreviewProcedureResult repeated = ApplyPreviewEvent(skipped, repeating, "event.server_start");
        Check(repeated.warnings.empty(), "repeat runs its body");
        Check(skipped.TimeOfDay() == PreviewTimeOfDay::Night && skipped.Chat().empty(), "repeat applies the nested time change");

        BlockWorkspace invalidGift;
        invalidGift.Blocks().clear();
        const std::string giftHat = AddProcedureBlock(invalidGift, "event.server_start", "When the server starts");
        const std::string badGift = AddProcedureBlock(invalidGift, "action.give_item", "Give an item to the player");
        SetProcedureText(invalidGift, badGift, "item", "Not An Item");
        Check(invalidGift.ConnectNext(giftHat, badGift), "invalid give connects");
        PreviewWorld refused;
        const PreviewProcedureResult refusedGift = ApplyPreviewEvent(refused, invalidGift, "event.server_start");
        Check(!refusedGift.warnings.empty() && refused.Inventory().empty(), "invalid item id does not enter the inventory");
    }

    void WriteTextFile(const std::filesystem::path& path, const std::string& text)
    {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        if (!output) throw std::runtime_error("Could not write test file.");
        output << text;
    }

    void TestPreviewProject()
    {
        using namespace absenscraft;
        PreviewWorld commands;
        const PreviewFunctionResult applied = ApplyMinecraftFunctionText(commands, R"(
# comment
scoreboard objectives add ac_count dummy
scoreboard players set @s ac_count 10
execute as @a if score @s ac_count matches 257.. run time set night
execute as @a if score @s ac_count matches ..10 run weather rain
scoreboard players set @s ac_left 2
scoreboard players set @s ac_right 2
execute as @a if score @s ac_left = @s ac_right run time set 6000
tellraw @s {"text":"from datapack"}
give @s minecraft:stone 1
setblock ~ ~ ~ stone
)", "demo:start");
        Check(applied.commandsRun == 8, "supported function commands run");
        Check(commands.Weather() == PreviewWeather::Rain, "matching score condition sets rain");
        Check(commands.TimeOfDay() == PreviewTimeOfDay::Noon, "tick time 6000 is noon and the failing range does not set night");
        Check(commands.Chat().size() == 1 && commands.Chat()[0] == "from datapack", "tellraw reaches chat");
        Check(commands.Inventory().size() == 1 && commands.Inventory()[0].count == 1, "give adds the item");
        Check(applied.warnings.size() == 1 && applied.warnings[0].find("setblock") != std::string::npos, "unsupported commands warn");

        const auto root = std::filesystem::temp_directory_path() / "AbsensCraftPreviewProject";
        std::filesystem::remove_all(root);
        WriteTextFile(root / "build" / "src" / "main" / "resources" / "data" / "minecraft" / "tags" / "function" / "load.json", R"({"values":["bad:noise"]})");
        WriteTextFile(root / "build" / "src" / "main" / "resources" / "data" / "bad" / "function" / "noise.mcfunction", "weather thunder\n");
        WriteTextFile(root / "src" / "main" / "resources" / "data" / "minecraft" / "tags" / "function" / "load.json", R"({"values":["demo:start"]})");
        WriteTextFile(root / "src" / "main" / "resources" / "data" / "demo" / "function" / "start.mcfunction", "time set night\nweather rain\ntellraw @s {\"text\":\"from datapack\"}\n");
        WriteTextFile(root / "src" / "main" / "resources" / "data" / "demo" / "function" / "ignored.mcfunction", "weather thunder\n");
        WriteTextFile(root / "datapacks" / "extra" / "pack.mcmeta", "{\"pack\":{}}\n");
        WriteTextFile(root / "datapacks" / "extra" / "data" / "minecraft" / "tags" / "function" / "load.json", R"({"values":["extra:boot"]})");
        WriteTextFile(root / "datapacks" / "extra" / "data" / "extra" / "function" / "boot.mcfunction", "give @s minecraft:dirt 2\n");
        WriteTextFile(root / "src" / "main" / "resources" / "data" / "old" / "functions" / "legacy.mcfunction", "time set sunset\n");
        WriteTextFile(root / "legacy" / "pack.mcmeta", "{\"pack\":{}}\n");
        WriteTextFile(root / "legacy" / "data" / "minecraft" / "tags" / "functions" / "load.json", R"({"values":["old:legacy"]})");
        WriteTextFile(root / "legacy" / "data" / "old" / "functions" / "legacy.mcfunction", "time set sunset\n");

        BlockWorkspace disk;
        disk.Blocks().clear();
        const std::string hat = AddProcedureBlock(disk, "event.server_start", "When the server starts");
        const std::string printed = AddProcedureBlock(disk, "action.print", "Print text");
        SetProcedureText(disk, printed, "text", "from procedure");
        Check(disk.ConnectNext(hat, printed), "disk procedure connects");
        const auto procedurePath = root / "procedures" / "boot.acproc";
        std::filesystem::create_directories(procedurePath.parent_path());
        disk.Save(procedurePath);

        BlockWorkspace editor;
        editor.Blocks().clear();
        const std::string editorHat = AddProcedureBlock(editor, "event.server_start", "When the server starts");
        const std::string editorPrint = AddProcedureBlock(editor, "action.print", "Print text");
        SetProcedureText(editor, editorPrint, "text", "from editor");
        Check(editor.ConnectNext(editorHat, editorPrint), "editor procedure connects");

        PreviewWorld loaded;
        const PreviewProjectResult project = ApplyPreviewProject(loaded, root, &editor, procedurePath);
        Check(project.functionsRun == 3 && project.proceduresRun == 1 && project.warnings.empty(), "project load runs tagged functions and the open procedure");
        Check(loaded.Weather() == PreviewWeather::Rain, "build output and untagged functions do not change weather");
        Check(loaded.TimeOfDay() == PreviewTimeOfDay::Night, "the resources datapack runs after the legacy pack and sets night");
        Check(loaded.Inventory().size() == 1 && loaded.Inventory()[0].id == "minecraft:dirt" && loaded.Inventory()[0].count == 2, "pack.mcmeta datapack give runs");
        bool sawDatapack = false;
        bool sawEditor = false;
        bool sawDisk = false;
        for (const std::string& line : loaded.Chat())
        {
            if (line == "from datapack") sawDatapack = true;
            if (line == "from editor") sawEditor = true;
            if (line == "from procedure") sawDisk = true;
        }
        Check(sawDatapack && sawEditor && !sawDisk, "the open procedure replaces its saved file");
        std::filesystem::remove_all(root);
    }

    bool ChatHas(const absenscraft::PreviewWorld& world, const std::string& line)
    {
        for (const std::string& chat : world.Chat()) if (chat == line) return true;
        return false;
    }

    absenscraft::PreviewProcedureResult RunGhostPunk(absenscraft::PreviewWorld& world, const std::filesystem::path& root, const char* action)
    {
        return absenscraft::ApplyProjectEvent(world, root, nullptr, {}, "event.action", action);
    }

    void TestSanityStages()
    {
        absenscraft::PreviewWorld hurt;
        absenscraft::BlockWorkspace harm;
        harm.Blocks().clear();
        const std::string harmHat = AddProcedureBlock(harm, "event.server_start", "When the server starts");
        const std::string fray = AddProcedureBlock(harm, "action.lose_sanity", "Lose sanity");
        const std::string breakMind = AddProcedureBlock(harm, "action.lose_sanity", "Lose sanity");
        SetProcedureNumber(harm, fray, "amount", 70.0);
        SetProcedureNumber(harm, breakMind, "amount", 20.0);
        Check(harm.ConnectNext(harmHat, fray), "sanity loss connects");
        absenscraft::ApplyPreviewEvent(hurt, harm, "event.server_start");
        Check(std::string(hurt.SanityStage()) == "Frayed", "frayed sanity is the stage after a heavy loss");
        Check(harm.ConnectNext(fray, breakMind), "the second loss connects");
        absenscraft::ApplyPreviewEvent(hurt, harm, "event.server_start");
        Check(std::string(hurt.SanityStage()) == "Broken", "broken sanity follows a further loss");
    }

    const absenscraft::DatapackFile* FindDatapackFile(const absenscraft::ProcedureDatapackResult& result, const std::string& path)
    {
        for (const auto& file : result.files) if (file.path == path) return &file;
        return nullptr;
    }

    void TestDatapackExport()
    {
        absenscraft::BlockWorkspace workspace;
        workspace.Blocks().clear();
        const std::string start = AddProcedureBlock(workspace, "event.server_start", "When the server starts");
        const std::string say = AddProcedureBlock(workspace, "action.send_message", "Send a message");
        const std::string run = AddProcedureBlock(workspace, "action.run_event", "Run an action");
        const std::string join = AddProcedureBlock(workspace, "event.player_join", "When a player joins");
        const std::string place = AddProcedureBlock(workspace, "action.set_block", "Set a block");
        const std::string action = AddProcedureBlock(workspace, "event.action", "When an action runs");
        const std::string give = AddProcedureBlock(workspace, "action.give_item", "Give an item");
        SetProcedureText(workspace, say, "message", "Hello from AbsensCraft");
        SetProcedureText(workspace, run, "action", "Open Gate");
        SetProcedureText(workspace, action, "action", "open_gate");
        Check(workspace.ConnectNext(start, say) && workspace.ConnectNext(say, run), "server start stack connects");
        Check(workspace.ConnectNext(join, place), "join stack connects");
        Check(workspace.ConnectNext(action, give), "action stack connects");

        const auto result = absenscraft::CompileDatapack(workspace, "acpunk");
        Check(result.Succeeded(), "a procedure with event hats compiles to a datapack");
        const auto* load = FindDatapackFile(result, "minecraft/tags/function/load.json");
        Check(load && load->content.find("acpunk:setup") != std::string::npos && load->content.find("acpunk:server_start") != std::string::npos, "server start is hooked into minecraft:load");
        const auto* tick = FindDatapackFile(result, "minecraft/tags/function/tick.json");
        Check(tick && tick->content.find("acpunk:join_check") != std::string::npos, "player join is hooked into minecraft:tick");
        const auto* start_fn = FindDatapackFile(result, "acpunk/function/server_start.mcfunction");
        Check(start_fn && start_fn->content.find("tellraw @s") != std::string::npos && start_fn->content.find("function acpunk:action_open_gate") != std::string::npos, "server start function sends the message and runs the action");
        Check(FindDatapackFile(result, "acpunk/function/action_open_gate.mcfunction") != nullptr, "the named action becomes its own function");
        const auto* join_fn = FindDatapackFile(result, "acpunk/function/player_join.mcfunction");
        Check(join_fn && join_fn->content.find("setblock") != std::string::npos, "player join function places the block");
        const auto* give_fn = FindDatapackFile(result, "acpunk/function/action_open_gate.mcfunction");
        Check(give_fn && give_fn->content.find("execute as @a") == std::string::npos && give_fn->content.find("give @s") != std::string::npos, "a player-context function gives only to the running player");
        Check(!absenscraft::CompileDatapack(workspace, "Bad Namespace").Succeeded(), "an invalid namespace is refused");
        absenscraft::BlockWorkspace travel;
        travel.Blocks().clear();
        const std::string travelHat = AddProcedureBlock(travel, "event.action", "When an action runs");
        const std::string go = AddProcedureBlock(travel, "action.enter_dimension", "Go");
        SetProcedureText(travel, travelHat, "action", "enter");
        SetProcedureText(travel, go, "dimension", "acpunk:dead_country");
        SetProcedureNumber(travel, go, "y", 120.0);
        Check(travel.ConnectNext(travelHat, go), "the travel stack connects");
        const auto travelResult = absenscraft::CompileDatapack(travel, "acpunk");
        const auto* enter = FindDatapackFile(travelResult, "acpunk/function/action_enter.mcfunction");
        Check(enter && enter->content.find("execute in acpunk:dead_country run tp @s 0 120 0") != std::string::npos, "going to a dimension compiles to execute in ... tp");
    }

    void TestSanitySliceBlocks()
    {
        absenscraft::BlockWorkspace workspace;
        workspace.Blocks().clear();
        const std::string tick = AddProcedureBlock(workspace, "event.every_second", "Every second");
        const std::string guard = AddProcedureBlock(workspace, "logic.if", "If");
        const std::string realm = AddProcedureBlock(workspace, "condition.in_dimension", "In dimension");
        const std::string change = AddProcedureBlock(workspace, "variable.change", "Change");
        const std::string effect = AddProcedureBlock(workspace, "action.effect", "Effect");
        const std::string divide = AddProcedureBlock(workspace, "variable.divide", "Divide");
        const std::string show = AddProcedureBlock(workspace, "action.show_variable", "Show");
        SetProcedureText(workspace, realm, "dimension", "minecraft:the_nether");
        SetProcedureText(workspace, change, "variable", "Sanity");
        SetProcedureNumber(workspace, change, "amount", -83.0);
        SetProcedureText(workspace, divide, "variable", "SanityPct");
        SetProcedureText(workspace, divide, "source", "Sanity");
        SetProcedureNumber(workspace, divide, "divisor", 10000.0);
        SetProcedureText(workspace, show, "variable", "SanityPct");
        SetProcedureText(workspace, show, "label", "Sanity");
        Check(workspace.ConnectNext(tick, guard), "every-second stack connects");
        Check(workspace.ConnectInput(guard, "COND", realm), "the dimension condition connects");
        Check(workspace.ConnectInput(guard, "DO", change), "the guarded body connects");
        Check(workspace.ConnectNext(change, effect) && workspace.ConnectNext(effect, divide) && workspace.ConnectNext(divide, show), "the body chain connects");
        const auto result = absenscraft::CompileDatapack(workspace, "acpunk");
        Check(result.Succeeded(), "the sanity-slice blocks compile");
        const auto* every = FindDatapackFile(result, "acpunk/function/every_second.mcfunction");
        Check(every && every->content.find("execute if dimension minecraft:the_nether run scoreboard players remove @s ac_sanity 83") != std::string::npos, "a guarded variable change compiles to a dimension-checked score command");
        Check(every && every->content.find("effect give @s minecraft:slowness") != std::string::npos && every->content.find("actionbar") != std::string::npos, "effects and the on-screen value compile");
        const auto* clock = FindDatapackFile(result, "acpunk/function/second_all.mcfunction");
        Check(clock && clock->content.find("execute as @a at @s run function acpunk:every_second") != std::string::npos, "the once-per-second clock runs the function as every player at their position");
        const auto* tickTag = FindDatapackFile(result, "minecraft/tags/function/tick.json");
        Check(tickTag && tickTag->content.find("acpunk:second_tick") != std::string::npos, "the clock is hooked into minecraft:tick");
        const auto* setup = FindDatapackFile(result, "acpunk/function/setup.mcfunction");
        Check(setup && setup->content.find("ac_sanity dummy") != std::string::npos && setup->content.find("ac_const dummy") != std::string::npos, "setup creates the score objectives");
    }

    const absenscraft::ModFile* FindModFile(const absenscraft::ModCompileResult& result, const std::string& path)
    {
        for (const auto& file : result.files) if (file.path == path) return &file;
        return nullptr;
    }

    void TestModBlockExport()
    {
        absenscraft::BlockWorkspace workspace;
        workspace.Blocks().clear();
        const std::string brick = AddProcedureBlock(workspace, "define.block", "Define a block");
        SetProcedureText(workspace, brick, "id", "church_brick");
        SetProcedureText(workspace, brick, "name", "Church Brick");
        SetProcedureNumber(workspace, brick, "strength", 2.0);
        SetProcedureNumber(workspace, brick, "resistance", 6.0);
        SetProcedureText(workspace, brick, "color", "7a7f88");
        const std::string fern = AddProcedureBlock(workspace, "define.block", "Define a block");
        SetProcedureText(workspace, fern, "id", "ghost_fern");
        SetProcedureText(workspace, fern, "name", "Ghost Fern");
        SetProcedureText(workspace, fern, "shape", "plant");
        SetProcedureText(workspace, fern, "sound", "grass");
        SetProcedureNumber(workspace, fern, "strength", 0.0);
        SetProcedureNumber(workspace, fern, "resistance", 0.0);
        SetProcedureNumber(workspace, fern, "light", 4.0);

        const auto result = absenscraft::CompileModContent(workspace, "acpunk", "com.absenscraft.ghostpunk");
        Check(result.Succeeded(), "block definitions compile to mod content");
        const auto* java = FindModFile(result, "src/main/java/com/absenscraft/ghostpunk/GeneratedBlocks.java");
        Check(java && java->content.find("registerBlock(\"church_brick\", Block::new, props -> props.strength(2.0F, 6.0F).sound(SoundType.STONE))") != std::string::npos, "a cube block registers with its strength and sound");
        Check(java && java->content.find("noOcclusion().noCollision().lightLevel(state -> 4)") != std::string::npos, "a plant block is non-solid and glows");
        Check(java && java->content.find("CHURCH_BRICK_ITEM") != std::string::npos, "each block registers a block item");
        Check(FindModFile(result, "src/main/java/com/absenscraft/ghostpunk/GeneratedMod.java") != nullptr, "the @Mod entry class is generated");
        const auto* model = FindModFile(result, "src/main/resources/assets/acpunk/models/block/church_brick.json");
        Check(model && model->content.find("minecraft:block/cube_all") != std::string::npos, "cube blocks use cube_all");
        const auto* plant = FindModFile(result, "src/main/resources/assets/acpunk/models/block/ghost_fern.json");
        Check(plant && plant->content.find("minecraft:block/cross") != std::string::npos, "plant blocks use the cross model");
        const auto* lang = FindModFile(result, "src/main/resources/assets/acpunk/lang/en_us.json");
        Check(lang && lang->content.find("\"block.acpunk.church_brick\": \"Church Brick\"") != std::string::npos, "display names go into the language file");
        const auto* texture = FindModFile(result, "src/main/resources/assets/acpunk/textures/block/church_brick.png");
        Check(texture && texture->content.size() > 100 && texture->content.compare(1, 3, "PNG") == 0, "a grain texture PNG is generated");
        Check(FindModFile(result, "src/main/resources/data/acpunk/loot_table/blocks/church_brick.json") != nullptr, "each block drops itself");

        SetProcedureText(workspace, fern, "id", "church_brick");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.absenscraft.ghostpunk").Succeeded(), "duplicate block ids are refused");
        SetProcedureText(workspace, fern, "id", "Bad Id");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.absenscraft.ghostpunk").Succeeded(), "an invalid block id is refused");
    }

    void TestModDimensionExport()
    {
        absenscraft::BlockWorkspace workspace;
        workspace.Blocks().clear();
        const std::string realm = AddProcedureBlock(workspace, "define.dimension", "Define a dimension");
        SetProcedureText(workspace, realm, "id", "dead_country");
        SetProcedureText(workspace, realm, "fog_color", "b8c0c6");
        SetProcedureNumber(workspace, realm, "fog_end", 100.0);
        const auto result = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk");
        Check(result.Succeeded(), "a dimension-only procedure compiles");
        const auto* dimension = FindModFile(result, "src/main/resources/data/acpunk/dimension/dead_country.json");
        Check(dimension && dimension->content.find("\"type\":\"acpunk:dead_country\"") != std::string::npos && dimension->content.find("minecraft:fixed") != std::string::npos, "the dimension names its own type and a fixed biome");
        const auto* type = FindModFile(result, "src/main/resources/data/acpunk/dimension_type/dead_country.json");
        Check(type && type->content.find("\"minecraft:visual/fog_color\": \"#b8c0c6\"") != std::string::npos && type->content.find("fog_end_distance\": 100") != std::string::npos, "the dimension type carries the fog colour and distance");
        Check(FindModFile(result, "src/main/resources/data/acpunk/worldgen/biome/dead_country.json") != nullptr, "a matching biome is generated");
        Check(FindModFile(result, "src/main/java/com/example/acpunk/GeneratedBlocks.java") == nullptr, "a dimension-only procedure writes no Java");
        SetProcedureText(workspace, realm, "fog_color", "not a colour");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a bad fog colour is refused");
    }

    void TestModBiomeExport()
    {
        absenscraft::BlockWorkspace workspace;
        workspace.Blocks().clear();
        const std::string realm = AddProcedureBlock(workspace, "define.dimension", "Define a dimension");
        SetProcedureText(workspace, realm, "id", "dead_country");
        const std::string marsh = AddProcedureBlock(workspace, "define.biome", "Define a biome");
        SetProcedureText(workspace, marsh, "id", "marshland");
        SetProcedureText(workspace, marsh, "dimension", "dead_country");
        SetProcedureText(workspace, marsh, "top_block", "acpunk:mire_mud");
        SetProcedureNumber(workspace, marsh, "continent_min", -1.2);
        SetProcedureNumber(workspace, marsh, "continent_max", -0.24);
        const std::string moor = AddProcedureBlock(workspace, "define.biome", "Define a biome");
        SetProcedureText(workspace, moor, "id", "gravemoor");
        SetProcedureText(workspace, moor, "dimension", "dead_country");
        SetProcedureText(workspace, moor, "top_block", "acpunk:dead_grass_block");
        SetProcedureNumber(workspace, moor, "continent_min", -0.24);

        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "biomes without vanilla noise settings are refused");
        const std::string noise = "{\"sea_level\":63,\"noise_router\":{\"barrier\":0.0},\"surface_rule\":{\"type\":\"minecraft:block\"}}";
        const auto result = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk", noise);
        Check(result.Succeeded(), "a dimension with biomes compiles");
        const auto* dimension = FindModFile(result, "src/main/resources/data/acpunk/dimension/dead_country.json");
        Check(dimension && dimension->content.find("minecraft:multi_noise") != std::string::npos && dimension->content.find("acpunk:marshland") != std::string::npos && dimension->content.find("acpunk:gravemoor") != std::string::npos, "the dimension places both biomes by climate");
        const auto* settings = FindModFile(result, "src/main/resources/data/acpunk/worldgen/noise_settings/dead_country.json");
        Check(settings && settings->content.find("acpunk:mire_mud") != std::string::npos && settings->content.find("acpunk:dead_grass_block") != std::string::npos, "the surface rule lays each biome's top block");
        Check(settings && settings->content.find("\"sea_level\": 63") != std::string::npos && settings->content.find("noise_router") != std::string::npos, "vanilla noise settings are kept apart from the surface rule");
        Check(FindModFile(result, "src/main/resources/data/acpunk/worldgen/biome/marshland.json") != nullptr, "each biome gets a biome file");
        Check(FindModFile(result, "src/main/resources/data/acpunk/worldgen/noise/road.json") == nullptr, "no road noise is written when no biome has a road");
        SetProcedureText(workspace, moor, "road", "acpunk:trodden_earth");
        SetProcedureNumber(workspace, moor, "road_width", 0.06);
        const auto withRoad = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk", noise);
        Check(withRoad.Succeeded() && FindModFile(withRoad, "src/main/resources/data/acpunk/worldgen/noise/road.json") != nullptr, "a biome with a road writes the road noise");
        const auto* roadSettings = FindModFile(withRoad, "src/main/resources/data/acpunk/worldgen/noise_settings/dead_country.json");
        Check(roadSettings && roadSettings->content.find("minecraft:noise_threshold") != std::string::npos && roadSettings->content.find("acpunk:trodden_earth") != std::string::npos
              && roadSettings->content.find("acpunk:road") != std::string::npos, "the surface rule lays the road block inside the noise band");
        SetProcedureText(workspace, moor, "road", "");
        SetProcedureText(workspace, moor, "dimension", "nowhere");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk", noise).Succeeded(), "a biome naming an undefined dimension is refused");
    }

    void TestModCreatureExport()
    {
        auto model = absenscraft::VoxelModel::Create("imp", "Imp", {8, 8, 8});
        model.SetOrigin({4, 0, 4});
        model.AddMaterial({2, "body|char", 0x452c26ff});
        model.AddMaterial({3, "head|skull", 0xb8ad9aff});
        model.SetVoxel({3, 0, 3}, 2);
        model.SetVoxel({3, 1, 3}, 2);
        model.SetVoxel({3, 2, 3}, 3);
        const auto path = std::filesystem::temp_directory_path() / "absenscraft_imp.acvox";
        model.Save(path);

        absenscraft::BlockWorkspace workspace;
        workspace.Blocks().clear();
        const std::string block = AddProcedureBlock(workspace, "define.block", "Define a block");
        SetProcedureText(workspace, block, "id", "grave_dust");
        SetProcedureText(workspace, block, "name", "Grave Dust");
        const std::string creature = AddProcedureBlock(workspace, "define.creature", "Define a creature");
        SetProcedureText(workspace, creature, "id", "imp");
        SetProcedureText(workspace, creature, "name", "Imp");
        SetProcedureText(workspace, creature, "model", path.string().c_str());
        SetProcedureText(workspace, creature, "rig", "body|-|0,1,0|body|body; head|body|0,2,0|head|head");
        SetProcedureText(workspace, creature, "behavior", "stalk");

        const auto result = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk");
        Check(result.Succeeded(), "a creature definition compiles");
        const auto* csv = FindModFile(result, "src/main/resources/assets/acpunk/models/entity/imp_voxels.csv");
        Check(csv && csv->content.find("head,-1,2,-1,skull") != std::string::npos, "voxel coordinates are written relative to the model origin");
        Check(FindModFile(result, "src/main/resources/assets/acpunk/textures/entity/imp.png") != nullptr, "the creature gets a palette atlas");
        const auto* entity = FindModFile(result, "src/main/java/com/example/acpunk/Imp.java");
        Check(entity && entity->content.find("StalkUnseenGoal") != std::string::npos, "the stalk behaviour is generated");
        const auto* model_java = FindModFile(result, "src/main/java/com/example/acpunk/ImpModel.java");
        Check(model_java && model_java->content.find("PartPose.offset(0.0F, 23.0F, 0.0F)") != std::string::npos, "the root part sits at 24 minus its pivot height");
        Check(model_java && model_java->content.find("PartPose.offset(0.0F, -1.0F, 0.0F)") != std::string::npos, "a child part sits at its pivot relative to its parent");
        const auto* lang = FindModFile(result, "src/main/resources/assets/acpunk/lang/en_us.json");
        Check(lang && lang->content.find("entity.acpunk.imp") != std::string::npos, "the creature is named in the language file");

        SetProcedureText(workspace, creature, "rig", "body|-|0,1,0|body|body");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a voxel group no rig part draws is refused");
        SetProcedureText(workspace, creature, "rig", "body|-|0,1,0|body|body; head|body|0,2,0|head+horns|head");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a rig part naming a group the model lacks is refused");
    }

    void TestModBoxCreatureExport()
    {
        const auto skin = std::filesystem::temp_directory_path() / "absenscraft_box_skin.png";
        {
            std::ofstream out(skin, std::ios::binary);
            const std::string png = Blank64Png();
            out.write(png.data(), static_cast<std::streamsize>(png.size()));
        }
        absenscraft::BlockWorkspace workspace;
        workspace.Blocks().clear();
        const std::string block = AddProcedureBlock(workspace, "define.block", "Define a block");
        SetProcedureText(workspace, block, "id", "grave_dust");
        SetProcedureText(workspace, block, "name", "Grave Dust");
        const std::string creature = AddProcedureBlock(workspace, "define.creature", "Define a creature");
        SetProcedureText(workspace, creature, "id", "wight");
        SetProcedureText(workspace, creature, "name", "Wight");
        SetProcedureText(workspace, creature, "skin", skin.string().c_str());
        SetProcedureText(workspace, creature, "parts", "body|-|0,12,0|20,0,0|0,16:-4,-12,-2,8,12,4|body; head|body|0,-12,0|-10,0,0|0,0:-4,-8,-4,8,8,8|head");
        const auto result = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk");
        Check(result.Succeeded(), "a box-rig creature compiles");
        const auto* model = FindModFile(result, "src/main/java/com/example/acpunk/WightModel.java");
        Check(model && model->content.find("PartPose.offsetAndRotation(0.0F, 12.0F, 0.0F, 0.349") != std::string::npos, "a part keeps its rest rotation");
        Check(model && model->content.find("addBox(-4.0F, -8.0F, -4.0F, 8.0F, 8.0F, 8.0F)") != std::string::npos, "cubes are written in model coordinates");
        const auto* skinFile = FindModFile(result, "src/main/resources/assets/acpunk/textures/entity/wight.png");
        Check(skinFile && !skinFile->sourceFile.empty(), "the painted skin is copied, not regenerated");
        SetProcedureText(workspace, creature, "parts", "body|-|0,12,0|0,0,0|60,0:-4,-12,-2,8,12,4|body");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a cube whose texture layout leaves the texture is refused");
        SetProcedureText(workspace, creature, "parts", "body|-|0,12,0|0,0,0|0,0:-4,-12,-2,8,12,4|body; head|torso|0,0,0|0,0,0|0,16:-4,-8,-4,8,8,8|head");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a part whose parent is not listed before it is refused");
    }

    void TestModSpawnerExport()
    {
        const auto skin = std::filesystem::temp_directory_path() / "absenscraft_spawner_skin.png";
        {
            std::ofstream out(skin, std::ios::binary);
            const std::string png = Blank64Png();
            out.write(png.data(), static_cast<std::streamsize>(png.size()));
        }
        absenscraft::BlockWorkspace workspace;
        workspace.Blocks().clear();
        const std::string block = AddProcedureBlock(workspace, "define.block", "Define a block");
        SetProcedureText(workspace, block, "id", "grave_mound");
        SetProcedureText(workspace, block, "name", "Grave Mound");
        const std::string creature = AddProcedureBlock(workspace, "define.creature", "Define a creature");
        SetProcedureText(workspace, creature, "id", "wight");
        SetProcedureText(workspace, creature, "name", "Wight");
        SetProcedureText(workspace, creature, "skin", skin.string().c_str());
        SetProcedureText(workspace, creature, "parts", "body|-|0,12,0|0,0,0|0,16:-4,-12,-2,8,12,4|body");
        const std::string spawner = AddProcedureBlock(workspace, "define.spawner", "Define a spawner");
        SetProcedureText(workspace, spawner, "creature", "wight");
        SetProcedureText(workspace, spawner, "blocks", "grave_mound, minecraft:dirt");
        SetProcedureText(workspace, spawner, "place", "at");
        const auto result = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk");
        Check(result.Succeeded(), "a spawner rule compiles");
        const auto* java = FindModFile(result, "src/main/java/com/example/acpunk/GeneratedSpawners.java");
        Check(java && java->content.find("\"acpunk:grave_mound\", \"minecraft:dirt\"") != std::string::npos && java->content.find("GeneratedCreatures.WIGHT.get()") != std::string::npos,
              "the rule lists its trigger blocks and its creature");
        const auto* entry = FindModFile(result, "src/main/java/com/example/acpunk/GeneratedMod.java");
        Check(entry && entry->content.find("GeneratedSpawners.register()") != std::string::npos, "the mod entry registers the spawner listener");
        const std::string extras = AddProcedureBlock(workspace, "define.creature_extras", "Define extras");
        SetProcedureText(workspace, extras, "creature", "wight");
        SetProcedureText(workspace, extras, "drops", "minecraft:bone:1-3");
        SetProcedureText(workspace, extras, "hurt", "minecraft:entity.skeleton.hurt");
        SetProcedureText(workspace, extras, "egg", "5a3b2a,3fbfb5");
        const auto withExtras = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk");
        Check(withExtras.Succeeded(), "creature extras compile");
        Check(FindModFile(withExtras, "src/main/resources/data/acpunk/loot_table/entities/wight.json") != nullptr, "drops write a loot table");
        Check(FindModFile(withExtras, "src/main/resources/assets/acpunk/items/wight_spawn_egg.json") != nullptr, "an egg gets an item definition");
        const auto* wight = FindModFile(withExtras, "src/main/java/com/example/acpunk/Wight.java");
        Check(wight && wight->content.find("getHurtSound") != std::string::npos, "a hurt sound overrides the entity's");
        const auto* registry = FindModFile(withExtras, "src/main/java/com/example/acpunk/GeneratedCreatures.java");
        Check(registry && registry->content.find("noLootTable") == std::string::npos && registry->content.find("WIGHT_SPAWN_EGG") != std::string::npos, "dropping creatures keep their loot table and get an egg");
        SetProcedureText(workspace, extras, "drops", "minecraft:bone");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a drop without a count range is refused");
        SetProcedureText(workspace, extras, "drops", "");
        SetProcedureText(workspace, extras, "creature", "nobody");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "extras for an undefined creature are refused");
        SetProcedureText(workspace, extras, "creature", "wight");
        SetProcedureText(workspace, extras, "egg", "");
        SetProcedureText(workspace, spawner, "creature", "ghost");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a spawner for an undefined creature is refused");
        SetProcedureText(workspace, spawner, "creature", "wight");
        SetProcedureText(workspace, spawner, "blocks", "headstone");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a spawner triggered by an undefined mod block is refused");
    }

    void TestModDriftCreatureExport()
    {
        const auto skin = std::filesystem::temp_directory_path() / "absenscraft_drift_skin.png";
        {
            std::ofstream out(skin, std::ios::binary);
            const std::string png = Blank64Png();
            out.write(png.data(), static_cast<std::streamsize>(png.size()));
        }
        absenscraft::BlockWorkspace workspace;
        workspace.Blocks().clear();
        const std::string block = AddProcedureBlock(workspace, "define.block", "Define a block");
        SetProcedureText(workspace, block, "id", "grave_dust");
        SetProcedureText(workspace, block, "name", "Grave Dust");
        const std::string creature = AddProcedureBlock(workspace, "define.creature", "Define a creature");
        SetProcedureText(workspace, creature, "id", "shade");
        SetProcedureText(workspace, creature, "name", "Shade");
        SetProcedureText(workspace, creature, "skin", skin.string().c_str());
        SetProcedureText(workspace, creature, "behavior", "drift");
        SetProcedureText(workspace, creature, "parts", "body|-|0,9,0|10,0,0|0,16:-4,-14,-3,8,14,6|bob; lamp|body|-4,-4,-3|0,0,0|46,53:-0.5,0,-0.5,1,4,1|lantern");
        const std::string extras = AddProcedureBlock(workspace, "define.creature_extras", "Define extras");
        SetProcedureText(workspace, extras, "creature", "shade");
        SetProcedureText(workspace, extras, "drops", "minecraft:lantern:1-1@0.1");
        SetProcedureNumber(workspace, extras, "avoid_light", 12.0);
        SetProcedureText(workspace, extras, "touch_score", "ac_sanity:-50000");
        SetProcedureText(workspace, extras, "touch_effect", "minecraft:slowness:4:0");
        const auto result = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk");
        Check(result.Succeeded(), "a drifting creature compiles");
        const auto* java = FindModFile(result, "src/main/java/com/example/acpunk/Shade.java");
        Check(java && java->content.find("FlyingMoveControl") != std::string::npos && java->content.find("LIGHT_LIMIT = 12") != std::string::npos, "it flies and keeps its light limit");
        Check(java && java->content.find("Attributes.FLYING_SPEED") != std::string::npos, "a flying creature has the flying speed attribute the flying move control reads");
        Check(java && java->content.find("getObjective(\"ac_sanity\")") != std::string::npos && java->content.find("add(-50000)") != std::string::npos, "its touch changes the sanity score");
        Check(java && java->content.find("minecraft:slowness") != std::string::npos, "its touch applies the effect");
        const auto* model = FindModFile(result, "src/main/java/com/example/acpunk/ShadeModel.java");
        Check(model && model->content.find(".y = 9.0F + Mth.sin(state.ageInTicks") != std::string::npos, "the bob role moves the body vertically from its rest height");
        const auto* loot = FindModFile(result, "src/main/resources/data/acpunk/loot_table/entities/shade.json");
        Check(loot && loot->content.find("random_chance") != std::string::npos, "a drop with a chance gets a condition");
        SetProcedureText(workspace, extras, "touch_effect", "minecraft:slowness");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a malformed touch effect is refused");
    }

    void TestModItemExport()
    {
        absenscraft::BlockWorkspace workspace;
        workspace.Blocks().clear();
        const std::string block = AddProcedureBlock(workspace, "define.block", "Define a block");
        SetProcedureText(workspace, block, "id", "grave_dust");
        SetProcedureText(workspace, block, "name", "Grave Dust");
        const std::string item = AddProcedureBlock(workspace, "define.item", "Define an item");
        SetProcedureText(workspace, item, "id", "ash");
        SetProcedureText(workspace, item, "name", "Ash");
        SetProcedureText(workspace, item, "color", "8a8a90");
        const auto result = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk");
        Check(result.Succeeded(), "an item definition compiles");
        const auto* java = FindModFile(result, "src/main/java/com/example/acpunk/GeneratedBlocks.java");
        Check(java && java->content.find("ITEMS.registerSimpleItem(\"ash\")") != std::string::npos, "the item is registered");
        Check(FindModFile(result, "src/main/resources/assets/acpunk/items/ash.json") != nullptr && FindModFile(result, "src/main/resources/assets/acpunk/models/item/ash.json") != nullptr
              && FindModFile(result, "src/main/resources/assets/acpunk/textures/item/ash.png") != nullptr, "the item gets its definition, model and texture");
        const auto* lang = FindModFile(result, "src/main/resources/assets/acpunk/lang/en_us.json");
        Check(lang && lang->content.find("item.acpunk.ash") != std::string::npos && lang->content.find(",\n}") == std::string::npos, "the item is named in the language file without a trailing comma");
        const std::string clash = AddProcedureBlock(workspace, "define.item", "Define an item");
        SetProcedureText(workspace, clash, "id", "grave_dust");
        SetProcedureText(workspace, clash, "name", "Dust");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "an item cannot reuse a block's id");
    }

    void TestModChargeCreatureExport()
    {
        const auto skin = std::filesystem::temp_directory_path() / "absenscraft_charge_skin.png";
        {
            std::ofstream out(skin, std::ios::binary);
            const std::string png = Blank64Png();
            out.write(png.data(), static_cast<std::streamsize>(png.size()));
        }
        absenscraft::BlockWorkspace workspace;
        workspace.Blocks().clear();
        const std::string block = AddProcedureBlock(workspace, "define.block", "Define a block");
        SetProcedureText(workspace, block, "id", "grave_dust");
        SetProcedureText(workspace, block, "name", "Grave Dust");
        const auto addCreature = [&](const char* id, const char* behavior)
        {
            const std::string creature = AddProcedureBlock(workspace, "define.creature", "Define a creature");
            SetProcedureText(workspace, creature, "id", id);
            SetProcedureText(workspace, creature, "name", id);
            SetProcedureText(workspace, creature, "skin", skin.string().c_str());
            SetProcedureText(workspace, creature, "behavior", behavior);
            SetProcedureText(workspace, creature, "parts", "body|-|0,12,0|0,0,0|0,16:-4,-12,-2,8,12,4|body");
            return creature;
        };
        addCreature("knight", "charge");
        addCreature("squire", "chase");
        const std::string extras = AddProcedureBlock(workspace, "define.creature_extras", "Define extras");
        SetProcedureText(workspace, extras, "creature", "knight");
        SetProcedureText(workspace, extras, "trail", "minecraft:ash, minecraft:flame");
        SetProcedureText(workspace, extras, "on_death", "squire");
        const auto result = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk");
        Check(result.Succeeded(), "a charging creature with a trail and a successor compiles");
        const auto* java = FindModFile(result, "src/main/java/com/example/acpunk/Knight.java");
        Check(java && java->content.find("ChargeGoal") != std::string::npos && java->content.find("isRainingAt") != std::string::npos, "the charge behaviour slows in rain and water");
        Check(java && java->content.find("trail(\"minecraft:ash\"") != std::string::npos && java->content.find("trail(\"minecraft:flame\"") != std::string::npos, "each trail particle is emitted");
        Check(java && java->content.find("GeneratedCreatures.SQUIRE.get().spawn") != std::string::npos, "its successor spawns where it dies");
        SetProcedureText(workspace, extras, "on_death", "ghost");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a successor that no creature defines is refused");
    }

    void TestModNeutralCreatureExport()
    {
        const auto skin = std::filesystem::temp_directory_path() / "absenscraft_neutral_skin.png";
        {
            std::ofstream out(skin, std::ios::binary);
            const std::string png = Blank64Png();
            out.write(png.data(), static_cast<std::streamsize>(png.size()));
        }
        absenscraft::BlockWorkspace workspace;
        workspace.Blocks().clear();
        for (const char* id : {"grave_mound", "headstone", "headstone_slab"})
        {
            const std::string block = AddProcedureBlock(workspace, "define.block", "Define a block");
            SetProcedureText(workspace, block, "id", id);
            SetProcedureText(workspace, block, "name", id);
        }
        const std::string creature = AddProcedureBlock(workspace, "define.creature", "Define a creature");
        SetProcedureText(workspace, creature, "id", "sexton");
        SetProcedureText(workspace, creature, "name", "Sexton");
        SetProcedureText(workspace, creature, "skin", skin.string().c_str());
        SetProcedureText(workspace, creature, "behavior", "neutral");
        SetProcedureText(workspace, creature, "parts", "body|-|0,12,0|0,0,0|0,16:-4,-12,-2,8,12,4|body");
        const std::string extras = AddProcedureBlock(workspace, "define.creature_extras", "Define extras");
        SetProcedureText(workspace, extras, "creature", "sexton");
        SetProcedureText(workspace, extras, "dig", "acpunk:grave_mound, acpunk:headstone, acpunk:headstone_slab, 4");
        SetProcedureText(workspace, extras, "provoke_blocks", "grave_mound, headstone");
        const auto result = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk");
        Check(result.Succeeded(), "a neutral creature that digs graves compiles");
        const auto* java = FindModFile(result, "src/main/java/com/example/acpunk/Sexton.java");
        Check(java && java->content.find("DigGraveGoal") != std::string::npos && java->content.find("HurtByTargetGoal") != std::string::npos
              && java->content.find("NearestAttackableTargetGoal<>(this, Player") == std::string::npos, "it digs and retaliates but never hunts on its own");
        Check(java && java->content.find("\"acpunk:grave_mound\", \"acpunk:headstone\"") != std::string::npos, "breaking its blocks provokes it");
        const auto* registry = FindModFile(result, "src/main/java/com/example/acpunk/GeneratedCreatures.java");
        Check(registry && registry->content.find("Sexton::onBreak") != std::string::npos, "the provoke listener is registered");
        SetProcedureText(workspace, extras, "dig", "acpunk:grave_mound, acpunk:headstone, acpunk:headstone_slab");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a dig rule without a grave count is refused");
    }

    void TestModRitualAndLoreExport()
    {
        const auto skin = std::filesystem::temp_directory_path() / "absenscraft_ritual_skin.png";
        {
            std::ofstream out(skin, std::ios::binary);
            const std::string png = Blank64Png();
            out.write(png.data(), static_cast<std::streamsize>(png.size()));
        }
        absenscraft::BlockWorkspace workspace;
        workspace.Blocks().clear();
        const std::string block = AddProcedureBlock(workspace, "define.block", "Define a block");
        SetProcedureText(workspace, block, "id", "grave_mound");
        SetProcedureText(workspace, block, "name", "Grave Mound");
        const std::string item = AddProcedureBlock(workspace, "define.item", "Define an item");
        SetProcedureText(workspace, item, "id", "old_key");
        SetProcedureText(workspace, item, "name", "Old Key");
        SetProcedureText(workspace, item, "lore", "Cut for a gate never locked.|It fits one door: a grave.");
        const std::string creature = AddProcedureBlock(workspace, "define.creature", "Define a creature");
        SetProcedureText(workspace, creature, "id", "sexton");
        SetProcedureText(workspace, creature, "name", "Sexton");
        SetProcedureText(workspace, creature, "skin", skin.string().c_str());
        SetProcedureText(workspace, creature, "parts", "body|-|0,12,0|0,0,0|0,16:-4,-12,-2,8,12,4|body");
        const std::string ritual = AddProcedureBlock(workspace, "define.ritual", "Define a ritual");
        SetProcedureText(workspace, ritual, "item", "old_key");
        SetProcedureText(workspace, ritual, "blocks", "grave_mound");
        SetProcedureText(workspace, ritual, "creature", "sexton");
        SetProcedureText(workspace, ritual, "message", "The mound shifts.");
        const auto result = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk");
        Check(result.Succeeded(), "a ritual and an item with lore compile");
        const auto* blocksJava = FindModFile(result, "src/main/java/com/example/acpunk/GeneratedBlocks.java");
        Check(blocksJava && blocksJava->content.find("DataComponents.LORE") != std::string::npos && blocksJava->content.find("It fits one door: a grave.") != std::string::npos, "an item's lore becomes tooltip lines");
        const auto* rituals = FindModFile(result, "src/main/java/com/example/acpunk/GeneratedRituals.java");
        Check(rituals && rituals->content.find("itemId.equals(\"acpunk:old_key\")") != std::string::npos && rituals->content.find("GeneratedCreatures.SEXTON.get()") != std::string::npos, "the ritual names its item, block and creature");
        const auto* entry = FindModFile(result, "src/main/java/com/example/acpunk/GeneratedMod.java");
        Check(entry && entry->content.find("GeneratedRituals.register()") != std::string::npos, "the mod entry registers the ritual listener");
        SetProcedureText(workspace, ritual, "item", "lost_key");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a ritual using an undefined mod item is refused");
        SetProcedureText(workspace, ritual, "item", "old_key");
        SetProcedureText(workspace, ritual, "creature", "nobody");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a ritual summoning an undefined creature is refused");
    }

    void TestModGateExport()
    {
        absenscraft::BlockWorkspace workspace;
        workspace.Blocks().clear();
        const std::string realm = AddProcedureBlock(workspace, "define.dimension", "Define a dimension");
        SetProcedureText(workspace, realm, "id", "dead_country");
        const std::string block = AddProcedureBlock(workspace, "define.block", "Define a block");
        SetProcedureText(workspace, block, "id", "gate_stone");
        SetProcedureText(workspace, block, "name", "Gate Stone");
        const std::string gate = AddProcedureBlock(workspace, "define.gate", "Define a gate");
        SetProcedureText(workspace, gate, "block", "gate_stone");
        SetProcedureText(workspace, gate, "realm", "dead_country");
        const auto result = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk");
        Check(result.Succeeded(), "a gate to a defined realm compiles");
        const auto* java = FindModFile(result, "src/main/java/com/example/acpunk/GeneratedGates.java");
        Check(java && java->content.find("blockId.equals(\"acpunk:gate_stone\")") != std::string::npos && java->content.find("spreadplayers") != std::string::npos, "the gate names its block and lands on the surface");
        const auto* entry = FindModFile(result, "src/main/java/com/example/acpunk/GeneratedMod.java");
        Check(entry && entry->content.find("GeneratedGates.register()") != std::string::npos, "the mod entry registers the gate listener");
        SetProcedureText(workspace, gate, "realm", "nowhere");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a gate to an undefined realm is refused");
        SetProcedureText(workspace, gate, "realm", "dead_country");
        SetProcedureText(workspace, gate, "block", "lost_stone");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a gate using an undefined block is refused");
    }

    void TestModRitualReplaceAndTitle()
    {
        absenscraft::BlockWorkspace workspace;
        workspace.Blocks().clear();
        for (const char* id : {"grave_mound", "sealed_grave"})
        {
            const std::string block = AddProcedureBlock(workspace, "define.block", "Define a block");
            SetProcedureText(workspace, block, "id", id);
            SetProcedureText(workspace, block, "name", id);
        }
        const std::string item = AddProcedureBlock(workspace, "define.item", "Define an item");
        SetProcedureText(workspace, item, "id", "ash");
        SetProcedureText(workspace, item, "name", "Ash");
        const std::string ritual = AddProcedureBlock(workspace, "define.ritual", "Define a ritual");
        SetProcedureText(workspace, ritual, "item", "ash");
        SetProcedureText(workspace, ritual, "blocks", "grave_mound");
        SetProcedureText(workspace, ritual, "creature", "");
        SetProcedureText(workspace, ritual, "replace", "sealed_grave");
        SetProcedureNumber(workspace, ritual, "consume", 1.0);
        const auto result = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk");
        Check(result.Succeeded(), "a ritual that only replaces a block compiles");
        const auto* java = FindModFile(result, "src/main/java/com/example/acpunk/GeneratedRituals.java");
        Check(java && java->content.find("transform(level, player, stack, pos") != std::string::npos && java->content.find("acpunk:sealed_grave") != std::string::npos, "the ritual transforms the block");
        SetProcedureText(workspace, ritual, "replace", "");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a ritual with neither a creature nor a replacement is refused");
        SetProcedureText(workspace, ritual, "replace", "lost_block");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a ritual replacing with an undefined block is refused");

        // the title action fades slowly in and out
        absenscraft::BlockWorkspace titled;
        titled.Blocks().clear();
        const std::string start = AddProcedureBlock(titled, "event.player_join", "When a player joins");
        const std::string title = AddProcedureBlock(titled, "action.title", "Show a title");
        SetProcedureText(titled, title, "title", "Dead Country");
        SetProcedureText(titled, title, "subtitle", "Sleepy Hollow");
        Check(titled.ConnectNext(start, title), "the title connects to the join event");
        const auto titleResult = absenscraft::CompileDatapack(titled, "acpunk");
        Check(titleResult.Succeeded(), "a title compiles");
        const auto* join = FindDatapackFile(titleResult, "acpunk/function/player_join.mcfunction");
        Check(join && join->content.find("title @s times 30 90 40") != std::string::npos && join->content.find("Dead Country") != std::string::npos
              && join->content.find("Sleepy Hollow") != std::string::npos, "the title fades in and out slowly with its subtitle");
    }

    void TestModNewBehaviours()
    {
        const auto skin = std::filesystem::temp_directory_path() / "absenscraft_behaviours_skin.png";
        {
            std::ofstream out(skin, std::ios::binary);
            const std::string png = Blank64Png();
            out.write(png.data(), static_cast<std::streamsize>(png.size()));
        }
        absenscraft::BlockWorkspace workspace;
        workspace.Blocks().clear();
        const std::string block = AddProcedureBlock(workspace, "define.block", "Define a block");
        SetProcedureText(workspace, block, "id", "grave_dust");
        SetProcedureText(workspace, block, "name", "Grave Dust");
        const char* behaviours[][2] = {{"drowner", "lurk"}, {"warden", "guard"}, {"hound", "hunt"}, {"crow", "perch"}};
        for (const auto& pair : behaviours)
        {
            const std::string creature = AddProcedureBlock(workspace, "define.creature", "Define a creature");
            SetProcedureText(workspace, creature, "id", pair[0]);
            SetProcedureText(workspace, creature, "name", pair[0]);
            SetProcedureText(workspace, creature, "skin", skin.string().c_str());
            SetProcedureText(workspace, creature, "behavior", pair[1]);
            SetProcedureText(workspace, creature, "parts", "body|-|0,12,0|0,0,0|0,16:-4,-12,-2,8,12,4|body");
            const std::string extras = AddProcedureBlock(workspace, "define.creature_extras", "Define extras");
            SetProcedureText(workspace, extras, "creature", pair[0]);
            SetProcedureNumber(workspace, extras, "trigger_radius", 5.0);
            SetProcedureNumber(workspace, extras, "avoid_light", 12.0);
        }
        const auto result = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk");
        Check(result.Succeeded(), "lurk, guard, hunt and perch creatures compile");
        const auto has = [&](const char* file, const char* text)
        {
            const auto* found = FindModFile(result, std::string("src/main/java/com/example/acpunk/") + file);
            return found && found->content.find(text) != std::string::npos;
        };
        Check(has("Drowner.java", "LurkGoal") && has("Drowner.java", "setInvisible(true)"), "a lurker hides invisible until a player is near");
        Check(has("Warden.java", "GuardPostGoal") && has("Warden.java", "RADIUS = 5"), "a guard wakes at its trigger radius");
        Check(has("Hound.java", "HuntGoal") && has("Hound.java", "LIGHT_LIMIT = 12"), "a hunter keeps away from light");
        Check(has("Crow.java", "PerchGoal") && has("Crow.java", "FlyingMoveControl") && has("Crow.java", "Attributes.FLYING_SPEED"), "a perched bird flies and has a flying speed");
        SetProcedureText(workspace, workspace.Blocks().back().id.c_str(), "trigger_radius", "99");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a trigger radius beyond 64 blocks is refused");
    }

    void TestModBossExtras()
    {
        const auto skin = std::filesystem::temp_directory_path() / "absenscraft_boss_skin.png";
        {
            std::ofstream out(skin, std::ios::binary);
            const std::string png = Blank64Png();
            out.write(png.data(), static_cast<std::streamsize>(png.size()));
        }
        absenscraft::BlockWorkspace workspace;
        workspace.Blocks().clear();
        const std::string block = AddProcedureBlock(workspace, "define.block", "Define a block");
        SetProcedureText(workspace, block, "id", "grave_dust");
        SetProcedureText(workspace, block, "name", "Grave Dust");
        for (const char* id : {"king", "minion"})
        {
            const std::string creature = AddProcedureBlock(workspace, "define.creature", "Define a creature");
            SetProcedureText(workspace, creature, "id", id);
            SetProcedureText(workspace, creature, "name", id);
            SetProcedureText(workspace, creature, "skin", skin.string().c_str());
            SetProcedureText(workspace, creature, "behavior", "guard");
            SetProcedureText(workspace, creature, "parts", "body|-|0,12,0|0,0,0|0,16:-4,-12,-2,8,12,4|body");
        }
        const std::string extras = AddProcedureBlock(workspace, "define.creature_extras", "Define extras");
        SetProcedureText(workspace, extras, "creature", "king");
        SetProcedureText(workspace, extras, "boss", "purple");
        SetProcedureNumber(workspace, extras, "phase2", 50.0);
        SetProcedureText(workspace, extras, "summon", "minion:3:20");
        SetProcedureText(workspace, extras, "slam", "7:8:12");
        const auto result = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk");
        Check(result.Succeeded(), "a boss with a bar, a second phase, adds and a slam compiles");
        const auto* java = FindModFile(result, "src/main/java/com/example/acpunk/King.java");
        const auto has = [&](const char* text) { return java && java->content.find(text) != std::string::npos; };
        Check(has("ServerBossEvent") && has("BossBarColor.PURPLE") && has("startSeenByPlayer") && has("stopSeenByPlayer"), "the boss shows a boss bar to players who see it");
        Check(has("this.enraged = true") && has("getMaxHealth() * 0.5"), "the boss enrages below half health");
        Check(has("GeneratedCreatures.MINION.get().spawn") && has("hurtServer(level"), "the boss summons its adds and slams the ground");
        SetProcedureText(workspace, extras, "summon", "ghost:3:20");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a boss whose adds are not defined is refused");
        SetProcedureText(workspace, extras, "summon", "minion:3:20");
        SetProcedureText(workspace, extras, "boss", "orange");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "an unknown boss bar colour is refused");
    }

    void TestModStructureExport()
    {
        auto model = absenscraft::VoxelModel::Create("tiny", "Tiny", {8, 8, 8});
        model.AddMaterial({2, "Wood", 0x986b42ff});
        model.SetVoxel({1, 0, 1}, 1);
        model.SetVoxel({2, 0, 1}, 1);
        model.SetVoxel({1, 1, 1}, 2);
        const auto path = std::filesystem::temp_directory_path() / "absenscraft_tiny_structure.acvox";
        model.Save(path);

        absenscraft::BlockWorkspace workspace;
        workspace.Blocks().clear();
        const std::string structure = AddProcedureBlock(workspace, "define.structure", "Define a structure");
        SetProcedureText(workspace, structure, "id", "tiny_ruin");
        SetProcedureText(workspace, structure, "model", path.string().c_str());
        SetProcedureText(workspace, structure, "palette", "Stone=minecraft:stone_bricks, Wood=acpunk:rotten_planks");
        SetProcedureText(workspace, structure, "biomes", "gravemoor, minecraft:plains");
        SetProcedureNumber(workspace, structure, "spacing", 24.0);
        SetProcedureNumber(workspace, structure, "separation", 8.0);
        SetProcedureNumber(workspace, structure, "sink", 5.0);

        const auto result = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk");
        Check(result.Succeeded(), "a structure definition compiles");
        const auto* nbt = FindModFile(result, "src/main/resources/data/acpunk/structure/tiny_ruin.nbt");
        Check(nbt && nbt->content.size() > 40 && static_cast<unsigned char>(nbt->content[0]) == 0x1f && static_cast<unsigned char>(nbt->content[1]) == 0x8b, "the structure is a gzip-wrapped NBT file");
        const auto* set = FindModFile(result, "src/main/resources/data/acpunk/worldgen/structure_set/tiny_ruin.json");
        Check(set && set->content.find("random_spread") != std::string::npos && set->content.find("\"spacing\": 24") != std::string::npos, "natural generation uses random_spread");
        const auto* generated = FindModFile(result, "src/main/resources/data/acpunk/worldgen/structure/tiny_ruin.json");
        Check(generated && generated->content.find("acpunk:gravemoor") != std::string::npos && generated->content.find("minecraft:plains") != std::string::npos, "biome names default to the mod namespace");
        Check(FindModFile(result, "src/main/resources/data/acpunk/worldgen/template_pool/tiny_ruin.json") != nullptr, "a template pool points at the structure");
        Check(generated && generated->content.find("\"absolute\": -5") != std::string::npos, "a sunk structure starts below the surface");

        const std::string second = AddProcedureBlock(workspace, "define.structure", "Define a structure");
        SetProcedureText(workspace, second, "id", "small_ruin");
        SetProcedureText(workspace, second, "model", path.string().c_str());
        SetProcedureText(workspace, second, "palette", "Stone=minecraft:stone_bricks, Wood=acpunk:rotten_planks");
        SetProcedureText(workspace, second, "biomes", "gravemoor");
        SetProcedureNumber(workspace, second, "spacing", 24.0);
        SetProcedureNumber(workspace, second, "separation", 8.0);
        SetProcedureText(workspace, structure, "set", "landmarks");
        SetProcedureText(workspace, second, "set", "landmarks");
        SetProcedureNumber(workspace, second, "weight", 3.0);
        const std::string tree = AddProcedureBlock(workspace, "define.structure", "Define a structure");
        SetProcedureText(workspace, tree, "id", "old_tree");
        SetProcedureText(workspace, tree, "model", path.string().c_str());
        SetProcedureText(workspace, tree, "palette", "Stone=minecraft:stone_bricks, Wood=acpunk:rotten_planks");
        SetProcedureText(workspace, tree, "biomes", "gravemoor");
        SetProcedureNumber(workspace, tree, "spacing", 2.0);
        SetProcedureNumber(workspace, tree, "separation", 0.0);
        SetProcedureText(workspace, tree, "adapt", "none");
        SetProcedureText(workspace, tree, "avoid", "landmarks:3");
        const auto grouped = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk");
        Check(grouped.Succeeded(), "grouped structures compile");
        const auto* landmarks = FindModFile(grouped, "src/main/resources/data/acpunk/worldgen/structure_set/landmarks.json");
        Check(landmarks && landmarks->content.find("acpunk:tiny_ruin") != std::string::npos && landmarks->content.find("acpunk:small_ruin") != std::string::npos && landmarks->content.find("\"weight\": 3") != std::string::npos,
              "structures that share a set are weighted choices in one structure set");
        Check(FindModFile(grouped, "src/main/resources/data/acpunk/worldgen/structure_set/tiny_ruin.json") == nullptr, "a grouped structure has no set of its own");
        const auto* forest = FindModFile(grouped, "src/main/resources/data/acpunk/worldgen/structure_set/old_tree.json");
        Check(forest && forest->content.find("exclusion_zone") != std::string::npos && forest->content.find("acpunk:landmarks") != std::string::npos, "a set can keep its distance from another set");
        const auto* treeStructure = FindModFile(grouped, "src/main/resources/data/acpunk/worldgen/structure/old_tree.json");
        Check(treeStructure && treeStructure->content.find("\"terrain_adaptation\": \"none\"") != std::string::npos, "terrain adaptation can be turned off");
        SetProcedureNumber(workspace, second, "spacing", 12.0);
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "members of one set must share spacing");
        SetProcedureNumber(workspace, second, "spacing", 24.0);
        SetProcedureText(workspace, second, "avoid", "crypts:2");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "members of one set must agree on what they avoid");
        SetProcedureText(workspace, second, "avoid", "");
        SetProcedureText(workspace, second, "palette", "Stone=minecraft:stone_bricks, Stone=minecraft:stone");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a palette that repeats a material name is refused");
        SetProcedureText(workspace, second, "palette", "Stone=minecraft:stone_bricks, Wood=acpunk:rotten_planks");
        SetProcedureNumber(workspace, second, "spacing", 24.0);
        workspace.Remove(second);
        workspace.Remove(tree);
        SetProcedureText(workspace, structure, "set", "");
        SetProcedureText(workspace, structure, "palette", "Stone=minecraft:stone_bricks");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a material without a palette entry is refused");
        SetProcedureText(workspace, structure, "palette", "Stone=minecraft:stone_bricks, Wood=acpunk:rotten_planks");
        SetProcedureNumber(workspace, structure, "separation", 24.0);
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "separation must be smaller than spacing");
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
    }

    void TestModBlockShapes()
    {
        absenscraft::BlockWorkspace workspace;
        workspace.Blocks().clear();
        const auto define = [&](const char* id, const char* shape, const char* base, const char* sound)
        {
            const std::string block = AddProcedureBlock(workspace, "define.block", "Define a block");
            SetProcedureText(workspace, block, "id", id);
            SetProcedureText(workspace, block, "name", id);
            SetProcedureText(workspace, block, "shape", shape);
            SetProcedureText(workspace, block, "sound", sound);
            SetProcedureText(workspace, block, "base", base);
            return block;
        };
        define("brick", "cube", "", "stone");
        define("brick_stairs", "stairs", "brick", "stone");
        define("brick_slab", "slab", "brick", "stone");
        define("oak_fence", "fence", "", "wood");
        define("old_log", "log", "", "wood");

        const auto result = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk");
        Check(result.Succeeded(), "stairs, slab, fence and log definitions compile");
        const auto* java = FindModFile(result, "src/main/java/com/example/acpunk/GeneratedBlocks.java");
        Check(java && java->content.find("DeferredBlock<StairBlock> BRICK_STAIRS = BLOCKS.registerBlock(\"brick_stairs\", props -> new StairBlock(BRICK.get().defaultBlockState(), props)") != std::string::npos, "stairs register with their base block's state");
        Check(java && java->content.find("DeferredBlock<SlabBlock> BRICK_SLAB") != std::string::npos && java->content.find("DeferredBlock<FenceBlock> OAK_FENCE") != std::string::npos && java->content.find("DeferredBlock<RotatedPillarBlock> OLD_LOG") != std::string::npos, "slab, fence and log use their block classes");
        const auto* stairs = FindModFile(result, "src/main/resources/assets/acpunk/blockstates/brick_stairs.json");
        Check(stairs && stairs->content.find("facing=north,half=top,shape=inner_right") != std::string::npos && stairs->content.find("brick_stairs_outer") != std::string::npos, "stairs have every facing, half and shape variant");
        const auto* stairModel = FindModFile(result, "src/main/resources/assets/acpunk/models/block/brick_stairs.json");
        Check(stairModel && stairModel->content.find("acpunk:block/brick") != std::string::npos, "stairs wear their base block's texture");
        const auto* slab = FindModFile(result, "src/main/resources/assets/acpunk/blockstates/brick_slab.json");
        Check(slab && slab->content.find("\"type=double\":{\"model\":\"acpunk:block/brick\"}") != std::string::npos, "a double slab shows the full base block");
        const auto* slabLoot = FindModFile(result, "src/main/resources/data/acpunk/loot_table/blocks/brick_slab.json");
        Check(slabLoot && slabLoot->content.find("minecraft:set_count") != std::string::npos, "a double slab drops two");
        const auto* fence = FindModFile(result, "src/main/resources/assets/acpunk/blockstates/oak_fence.json");
        Check(fence && fence->content.find("multipart") != std::string::npos && fence->content.find("\"west\":\"true\"") != std::string::npos, "a fence connects on four sides");
        const auto* log = FindModFile(result, "src/main/resources/assets/acpunk/blockstates/old_log.json");
        Check(log && log->content.find("axis=x") != std::string::npos, "a log has three axes");
        Check(FindModFile(result, "src/main/resources/assets/acpunk/textures/block/old_log_top.png") != nullptr, "a log gets an end texture");
        Check(FindModFile(result, "src/main/resources/assets/acpunk/textures/block/brick_stairs.png") == nullptr, "stairs add no texture of their own");
        const auto* stairTag = FindModFile(result, "src/main/resources/data/minecraft/tags/block/stairs.json");
        Check(stairTag && stairTag->content.find("acpunk:brick_stairs") != std::string::npos, "stairs join the vanilla stairs tag");
        const auto* woodFence = FindModFile(result, "src/main/resources/data/minecraft/tags/block/wooden_fences.json");
        Check(woodFence && woodFence->content.find("acpunk:oak_fence") != std::string::npos, "wood fences join the wooden fences tag");

        const std::string orphan = define("lonely_stairs", "stairs", "missing", "stone");
        (void)orphan;
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "stairs without a defined base block are refused");

        absenscraft::BlockWorkspace state;
        state.Blocks().clear();
        const std::string hat = AddProcedureBlock(state, "event.action", "When an action runs");
        const std::string place = AddProcedureBlock(state, "action.set_block", "Set a block");
        SetProcedureText(state, hat, "action", "stairs");
        SetProcedureText(state, place, "block", "acpunk:brick_stairs[facing=north,half=top]");
        Check(state.ConnectNext(hat, place), "the state stack connects");
        const auto stateResult = absenscraft::CompileDatapack(state, "acpunk");
        const auto* function = FindDatapackFile(stateResult, "acpunk/function/action_stairs.mcfunction");
        Check(function && function->content.find("setblock 0 0 0 acpunk:brick_stairs[facing=north,half=top]") != std::string::npos, "set block accepts block-state properties");
        SetProcedureText(state, place, "x", "~2");
        SetProcedureText(state, place, "y", "~");
        SetProcedureText(state, place, "z", "~-1");
        const auto relative = absenscraft::CompileDatapack(state, "acpunk");
        const auto* relativeFunction = FindDatapackFile(relative, "acpunk/function/action_stairs.mcfunction");
        Check(relativeFunction && relativeFunction->content.find("setblock ~2 ~ ~-1 acpunk:brick_stairs[facing=north,half=top]") != std::string::npos, "set block accepts relative coordinates");
        SetProcedureText(state, place, "block", "acpunk:brick_stairs[facing=north half=top]");
        Check(!absenscraft::CompileDatapack(state, "acpunk").Succeeded(), "a malformed state is refused");
    }

    void TestModPlantPatches()
    {
        absenscraft::BlockWorkspace workspace;
        workspace.Blocks().clear();
        const std::string realm = AddProcedureBlock(workspace, "define.dimension", "Define a dimension");
        SetProcedureText(workspace, realm, "id", "dead_country");
        const std::string patch = AddProcedureBlock(workspace, "define.patch", "Define a plant patch");
        SetProcedureText(workspace, patch, "id", "foliage_ghost_fern");
        SetProcedureText(workspace, patch, "block", "acpunk:ghost_fern");
        SetProcedureNumber(workspace, patch, "count", 24.0);
        SetProcedureNumber(workspace, patch, "rarity", 3.0);
        SetProcedureText(workspace, patch, "ground", "acpunk:grave_soil, acpunk:dead_grass_block");
        const std::string biome = AddProcedureBlock(workspace, "define.biome", "Define a biome");
        SetProcedureText(workspace, biome, "id", "hollow_ground");
        SetProcedureText(workspace, biome, "dimension", "dead_country");
        SetProcedureText(workspace, biome, "features", "foliage_ghost_fern");

        const std::string noise = "{\"sea_level\":63,\"noise_router\":{},\"surface_rule\":{}}";
        const auto result = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk", noise);
        Check(result.Succeeded(), "a plant patch and a biome that lists it compile");
        const auto* configured = FindModFile(result, "src/main/resources/data/acpunk/worldgen/configured_feature/foliage_ghost_fern.json");
        Check(configured && configured->content.find("minecraft:simple_block") != std::string::npos && configured->content.find("acpunk:ghost_fern") != std::string::npos, "the configured feature places the plant block");
        const auto* placed = FindModFile(result, "src/main/resources/data/acpunk/worldgen/placed_feature/foliage_ghost_fern.json");
        Check(placed && placed->content.find("minecraft:rarity_filter") != std::string::npos && placed->content.find("acpunk:dead_grass_block") != std::string::npos && placed->content.find("WORLD_SURFACE_WG") != std::string::npos,
              "the placed feature scatters it over the listed ground");
        const auto* biomeFile = FindModFile(result, "src/main/resources/data/acpunk/worldgen/biome/hollow_ground.json");
        Check(biomeFile && biomeFile->content.find("\"acpunk:foliage_ghost_fern\"") != std::string::npos, "the biome puts the patch in its vegetal decoration step");
        const std::string moor = AddProcedureBlock(workspace, "define.patch", "Define a plant patch");
        SetProcedureText(workspace, moor, "id", "foliage_moor_grass");
        SetProcedureText(workspace, moor, "block", "acpunk:moor_grass");
        SetProcedureText(workspace, moor, "ground", "acpunk:grave_soil");
        const std::string second = AddProcedureBlock(workspace, "define.biome", "Define a biome");
        SetProcedureText(workspace, second, "id", "gravemoor");
        SetProcedureText(workspace, second, "dimension", "dead_country");
        SetProcedureText(workspace, second, "features", "foliage_moor_grass, foliage_ghost_fern");   // opposite order to hollow_ground's
        SetProcedureText(workspace, biome, "features", "foliage_moor_grass, foliage_ghost_fern");
        const auto ordered = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk", noise);
        Check(ordered.Succeeded(), "two biomes naming the same patches compile");
        const auto* orderedBiome = FindModFile(ordered, "src/main/resources/data/acpunk/worldgen/biome/gravemoor.json");
        const auto firstFern = orderedBiome ? orderedBiome->content.find("acpunk:foliage_ghost_fern") : std::string::npos;
        const auto firstMoor = orderedBiome ? orderedBiome->content.find("acpunk:foliage_moor_grass") : std::string::npos;
        Check(firstFern != std::string::npos && firstMoor != std::string::npos && firstFern < firstMoor, "every biome lists plants in the order the patches were defined, so feature order cannot cycle");
        const std::string lake = AddProcedureBlock(workspace, "define.lake", "Define a lake");
        SetProcedureText(workspace, lake, "id", "mere_pool");
        SetProcedureText(workspace, lake, "barrier", "acpunk:mire_mud");
        SetProcedureNumber(workspace, lake, "rarity", 6.0);
        SetProcedureText(workspace, biome, "features", "foliage_ghost_fern, mere_pool");
        const auto withLake = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk", noise);
        Check(withLake.Succeeded(), "a lake and a biome that lists it compile");
        const auto* lakeFeature = FindModFile(withLake, "src/main/resources/data/acpunk/worldgen/configured_feature/mere_pool.json");
        Check(lakeFeature && lakeFeature->content.find("minecraft:lake") != std::string::npos && lakeFeature->content.find("acpunk:mire_mud") != std::string::npos && lakeFeature->content.find("minecraft:water") != std::string::npos, "the lake feature holds water inside a mud rim");
        const auto* lakeBiome = FindModFile(withLake, "src/main/resources/data/acpunk/worldgen/biome/hollow_ground.json");
        const auto lakeAt = lakeBiome ? lakeBiome->content.find("acpunk:mere_pool") : std::string::npos;
        const auto fernAt = lakeBiome ? lakeBiome->content.find("acpunk:foliage_ghost_fern") : std::string::npos;
        Check(lakeAt != std::string::npos && fernAt != std::string::npos && lakeAt < fernAt, "lakes go in an earlier generation step than plants");
        SetProcedureText(workspace, biome, "features", "no_such_patch");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk", noise).Succeeded(), "a biome naming an undefined patch is refused");
    }

    void TestModTimelines()
    {
        absenscraft::BlockWorkspace workspace;
        workspace.Blocks().clear();
        const std::string timeline = AddProcedureBlock(workspace, "define.timeline", "Define a timeline");
        SetProcedureText(workspace, timeline, "id", "dead_country_day");
        SetProcedureText(workspace, timeline, "clock", "dead_country");
        SetProcedureNumber(workspace, timeline, "period", 48000.0);
        SetProcedureText(workspace, timeline, "markers", "foggy_dawn=500, moonlit_night=36000");
        SetProcedureText(workspace, timeline, "tracks",
            "fog_color|multiply||0=#ffffff, 8000=#c4c8cc, 47000=#b4bccb; "
            "minecraft:visual/fog_end_distance|multiply||0=0.85, 8000=1.6; "
            "minecraft:visual/sun_angle||cubic:0.362 0.241 0.638 0.759|12000=360.0, 12000=0.0");
        const std::string realm = AddProcedureBlock(workspace, "define.dimension", "Define a dimension");
        SetProcedureText(workspace, realm, "id", "dead_country");
        SetProcedureText(workspace, realm, "clock", "dead_country");
        SetProcedureText(workspace, realm, "timelines", "dead_country_day");

        const auto result = absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk");
        Check(result.Succeeded(), "a timeline and a dimension that follows it compile");
        const auto* file = FindModFile(result, "src/main/resources/data/acpunk/timeline/dead_country_day.json");
        Check(file && file->content.find("\"clock\": \"acpunk:dead_country\"") != std::string::npos && file->content.find("\"period_ticks\": 48000") != std::string::npos, "the timeline names its own clock and period");
        Check(file && file->content.find("acpunk:foggy_dawn") != std::string::npos && file->content.find("minecraft:visual/fog_color") != std::string::npos && file->content.find("alpha") == std::string::npos, "markers and short track names are written in full");
        Check(file && file->content.find("\"#c4c8cc\"") != std::string::npos && file->content.find("0.85") != std::string::npos, "colours stay text and numbers stay numbers");
        Check(file && file->content.find("cubic_bezier") != std::string::npos, "a cubic ease is written as a bezier curve");
        Check(FindModFile(result, "src/main/resources/data/acpunk/world_clock/dead_country.json") != nullptr, "the clock itself is written");
        const auto* type = FindModFile(result, "src/main/resources/data/acpunk/dimension_type/dead_country.json");
        Check(type && type->content.find("\"default_clock\": \"acpunk:dead_country\"") != std::string::npos && type->content.find("acpunk:dead_country_day") != std::string::npos, "the dimension type follows the clock and timeline");
        SetProcedureText(workspace, timeline, "tracks", "fog_color|multiply||9000=#ffffff, 8000=#c4c8cc");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "keyframes must be in tick order");
        SetProcedureText(workspace, timeline, "tracks", "fog_color|multiply||0=#ffffff");
        SetProcedureText(workspace, realm, "timelines", "no_such_timeline");
        Check(!absenscraft::CompileModContent(workspace, "acpunk", "com.example.acpunk").Succeeded(), "a dimension naming an undefined timeline is refused");
    }

    // The bundled ghostpunk/ procedure port was removed; its realm-travel checks only run if the folder is restored.
    void TestGhostPunkPort()
    {
        const std::filesystem::path root = absenscraft::BundledGhostPunkRoot();
        if (!absenscraft::IsAbsensCraftWorld(root))
        {
            std::cout << "Skipping bundled GhostPunk port checks: the ghostpunk folder is not present.\n";
            return;
        }
        absenscraft::PreviewWorld world;
        const absenscraft::PreviewProjectResult loaded = absenscraft::ApplyPreviewProject(world, root, nullptr, {});
        Check(loaded.proceduresRun == 1 && loaded.warnings.empty(), "server start runs the GhostPunk procedure");
        Check(std::abs(world.FeetX() - 32.5f) < 0.01f && std::abs(world.FeetY() - 3.0f) < 0.01f && std::abs(world.FeetZ() - 32.5f) < 0.01f, "server start stands the player on the plot");
        Check(world.GetBlock(63, 2, 63) == 3 && world.GetBlock(64, 2, 64) == 0 && world.GetBlock(30, 3, 26) == 10, "the outside world is a 64x64 plot with a gate stone");
        Check(world.Variable("Sigil") == 1.0 && ChatHas(world, "The sigil names Dead Country."), "the sigil starts naming Dead Country");

        world.SetPose(4.0f, 5.0f, 6.0f, 0.0f, 0.0f);
        absenscraft::PreviewProcedureResult entered = RunGhostPunk(world, root, "use_sigil");
        Check(entered.warnings.empty() && world.Variable("Realm") == 1.0 && world.Variable("HasExit") == 1.0 && world.Variable("ExitX") == 4.0, "the sigil enters Dead Country and saves the exit");
        Check(ChatHas(world, "You step through."), "entering says you step through");
        Check(world.GetBlock(0, 2, 0) == 6 && world.GetBlock(24, 3, 10) == 7 && world.GetBlock(31, 3, 26) == 0 && world.GetBlock(8, 3, 30) == 11, "Dead Country builds the church, its door, and a grave");

        Check(RunGhostPunk(world, root, "write_sigil_waking_world").warnings.empty(), "the sigil can name Waking World");
        Check(RunGhostPunk(world, root, "use_sigil").warnings.empty() && world.Variable("Realm") == 2.0 && world.Variable("ExitX") == 4.0, "moving between realms keeps the original exit");
        Check(world.GetBlock(0, 2, 0) == 3 && world.GetBlock(24, 3, 10) == 0, "Waking World clears the church");
        Check(RunGhostPunk(world, root, "use_gate_stone").warnings.empty() && world.Variable("Realm") == 0.0 && !world.Variable("HasExit") && std::abs(world.FeetX() - 4.0f) < 0.01f && std::abs(world.FeetZ() - 6.0f) < 0.01f, "the gate stone restores the saved place");
        Check(ChatHas(world, "You return.") && world.GetBlock(30, 3, 26) == 10, "returning rebuilds the overworld gate");

        Check(RunGhostPunk(world, root, "write_sigil_dead_country").warnings.empty(), "the sigil names Dead Country again");
        Check(RunGhostPunk(world, root, "use_sigil").warnings.empty() && world.Variable("HasExit") == 1.0, "a later entry saves the current place");
        world.SetVariable("HasExit", 0.0);
        Check(RunGhostPunk(world, root, "exit_realm").warnings.empty() && world.Variable("Realm") == 0.0 && std::abs(world.FeetX() - 32.5f) < 0.01f && std::abs(world.FeetZ() - 32.5f) < 0.01f, "exit without memory uses the respawn");

        world.SetVariable("Sigil", 0.0);
        Check(RunGhostPunk(world, root, "use_sigil").warnings.empty() && ChatHas(world, "This sigil is blank.") && world.Variable("Realm") == 0.0, "a blank sigil does nothing");
        world.SetVariable("Sigil", 9.0);
        Check(RunGhostPunk(world, root, "use_sigil").warnings.empty() && ChatHas(world, "That realm does not exist."), "an unknown sigil is refused");
        world.SetVariable("Sigil", 0.0);
        Check(RunGhostPunk(world, root, "bind_stone").warnings.empty() && ChatHas(world, "This sigil is blank."), "a blank sigil cannot bind the stone");
        Check(RunGhostPunk(world, root, "write_sigil_dead_country").warnings.empty() && RunGhostPunk(world, root, "bind_stone").warnings.empty() && world.Variable("Stone") == 1.0, "the sigil binds the stone");
        Check(ChatHas(world, "The Gate Stone is bound."), "binding says the stone is bound");
        world.SetVariable("Stone", 0.0);
        world.SetVariable("Realm", 0.0);
        Check(RunGhostPunk(world, root, "use_gate_stone").warnings.empty() && ChatHas(world, "This Gate Stone is not bound. Use a sigil on it.") && world.Variable("Realm") == 0.0, "an unbound stone needs a sigil");
        Check(RunGhostPunk(world, root, "bind_stone").warnings.empty() && RunGhostPunk(world, root, "use_gate_stone").warnings.empty() && world.Variable("Realm") == 1.0, "the bound stone opens Dead Country");

        Check(RunGhostPunk(world, root, "write_sigil_embers").warnings.empty() && RunGhostPunk(world, root, "use_sigil").warnings.empty() && world.Variable("Realm") == 3.0, "the sigil enters Embers");
        Check(world.GetBlock(0, 2, 0) == 9 && world.GetBlock(5, 3, 7) == 0, "Embers replaces the Dead Country ground");
        Check(RunGhostPunk(world, root, "write_sigil_dead_country").warnings.empty() && RunGhostPunk(world, root, "use_sigil").warnings.empty() && world.Variable("Realm") == 1.0, "Dead Country can be entered again");
        absenscraft::sanity::Environment environment;
        environment.inRealm = true;
        environment.drainPerMinute = 0.5;
        environment.blockLight = 4;
        world.SetTimeOfDay(absenscraft::PreviewTimeOfDay::Night);
        const double before = world.Sanity();
        world.Tick(10.0);
        Check(std::abs(world.Sanity() - absenscraft::sanity::Step(before, environment, 5)) < 1e-9, "night in Dead Country drains through the engine");

        world.SetVariable("HasExit", 1.0);
        world.SetVariable("Realm", 1.0);
        Check(RunGhostPunk(world, root, "respawn").warnings.empty() && world.Variable("HasExit") == 1.0, "respawning inside a realm keeps the exit");
        world.SetVariable("Realm", 0.0);
        Check(RunGhostPunk(world, root, "respawn").warnings.empty() && world.Variable("HasExit") == 0.0, "respawning outside a realm clears the exit");

    }
}

int main()
{
    try
    {
        TestJson();
        TestEditingAndHistory();
        TestPersistenceAndExport();
        TestAgentWorkflow();
        TestMinecraftFunctionCompiler();
        TestWorldPreview();
        TestPreviewProject();
        TestDatapackExport();
        TestSanitySliceBlocks();
        TestModBlockExport();
        TestModDimensionExport();
        TestModBiomeExport();
        TestModStructureExport();
        TestModCreatureExport();
        TestModBoxCreatureExport();
        TestModSpawnerExport();
        TestModDriftCreatureExport();
        TestModItemExport();
        TestModChargeCreatureExport();
        TestModNeutralCreatureExport();
        TestModRitualAndLoreExport();
        TestModGateExport();
        TestModRitualReplaceAndTitle();
        TestModNewBehaviours();
        TestModBossExtras();
        TestModBlockShapes();
        TestModPlantPatches();
        TestModTimelines();
        TestSanityStages();
        TestGhostPunkPort();
        std::cout << "All AbsensCraft voxel tests passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Voxel test failed: " << error.what() << '\n';
        return 1;
    }
}
