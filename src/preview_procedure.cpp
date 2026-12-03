#include "preview_procedure.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <sstream>
#include <unordered_set>

namespace absenscraft
{
namespace
{
    std::string FieldText(const ProcedureBlock& block, const char* name, const std::string& fallback = {})
    {
        const auto found = block.fields.find(name);
        if (found == block.fields.end()) return fallback;
        if (const auto* value = std::get_if<std::string>(&found->second.value)) return *value;
        if (const auto* value = std::get_if<double>(&found->second.value))
        {
            std::ostringstream text;
            text.precision(15);
            text << *value;
            return text.str();
        }
        if (const auto* value = std::get_if<bool>(&found->second.value)) return *value ? "true" : "false";
        return fallback;
    }

    bool AsPreviewInteger(double value, long long& integer)
    {
        if (!std::isfinite(value) || std::floor(value) != value || value < -2147483648.0 || value > 2147483647.0) return false;
        integer = static_cast<long long>(value);
        return true;
    }

    bool SafeItemId(const std::string& id)
    {
        if (id.empty()) return false;
        return std::all_of(id.begin(), id.end(), [](unsigned char character) {
            return std::islower(character) || std::isdigit(character) || character == '_' || character == '-' || character == '.' || character == ':' || character == '/';
        });
    }

    const ProcedureBlock* FindBlock(const BlockWorkspace& workspace, const std::string& id)
    {
        const auto& blocks = workspace.Blocks();
        const auto found = std::find_if(blocks.begin(), blocks.end(), [&](const ProcedureBlock& block) { return block.id == id; });
        return found == blocks.end() ? nullptr : &*found;
    }

    class PreviewRunner
    {
    public:
        PreviewRunner(PreviewWorld& world, const BlockWorkspace& workspace)
            : world_(world), workspace_(workspace) {}

        PreviewProcedureResult Run(const std::string& eventType, const std::string& action)
        {
            world_.BeginWorldEdit();
            RunMatching(eventType, action, 0);
            world_.EndWorldEdit();
            return result_;
        }

    private:
        void Warn(const std::string& message) { result_.warnings.push_back(message); }

        bool Matches(const ProcedureBlock& block, const std::string& eventType, const std::string& action) const
        {
            if (block.type != eventType) return false;
            if (eventType == "event.action") return FieldText(block, "action", "") == action;
            return true;
        }

        void RunMatching(const std::string& eventType, const std::string& action, int depth)
        {
            const std::string key = eventType + "\n" + action;
            if (!running_.insert(key).second)
            {
                Warn("Action " + (action.empty() ? eventType : action) + " is already running.");
                return;
            }
            int found = 0;
            for (const ProcedureBlock& block : workspace_.Blocks())
            {
                if (!Matches(block, eventType, action)) continue;
                ++found;
                ++result_.hatsRun;
                RunChain(block.nextId, depth);
            }
            running_.erase(key);
            if (found == 0 && depth > 0) Warn("Action " + (action.empty() ? eventType : action) + " has no hat.");
        }

        void RunChain(const std::string& startId, int depth)
        {
            std::unordered_set<std::string> visited;
            std::string id = startId;
            while (!id.empty())
            {
                if (depth > 128)
                {
                    Warn("Procedure nesting exceeds the 128-block preview limit.");
                    return;
                }
                if (!visited.insert(id).second)
                {
                    Warn("The procedure contains a cycle and the repeated block was skipped.");
                    return;
                }
                const ProcedureBlock* block = FindBlock(workspace_, id);
                if (!block)
                {
                    Warn("A block connection points to a missing block.");
                    return;
                }
                Apply(*block, depth);
                id = block->nextId;
            }
        }

        void Apply(const ProcedureBlock& block, int depth)
        {
            if (block.type == "variable.set")
            {
                long long value = 0;
                if (!AsPreviewInteger(std::strtod(FieldText(block, "value", "0").c_str(), nullptr), value))
                    Warn("Set variable block " + block.id + " requires a 32-bit integer.");
                else world_.SetVariable(FieldText(block, "variable", "Count"), static_cast<double>(value));
            }
            else if (block.type == "action.print") world_.AddChat(FieldText(block, "text", ""));
            else if (block.type == "action.send_message") world_.AddChat(FieldText(block, "message", ""));
            else if (block.type == "action.give_item")
            {
                const std::string item = FieldText(block, "item", "minecraft:stone");
                if (!SafeItemId(item)) Warn("Give item block " + block.id + " has an invalid item identifier.");
                else world_.GiveItem(item);
            }
            else if (block.type == "action.set_time")
            {
                const std::string time = FieldText(block, "time", "day");
                if (time == "day") world_.SetTimeOfDay(PreviewTimeOfDay::Day);
                else if (time == "noon") world_.SetTimeOfDay(PreviewTimeOfDay::Noon);
                else if (time == "sunset") world_.SetTimeOfDay(PreviewTimeOfDay::Sunset);
                else if (time == "night") world_.SetTimeOfDay(PreviewTimeOfDay::Night);
                else Warn("Set time block has an unsupported time value.");
            }
            else if (block.type == "action.set_weather")
            {
                const std::string weather = FieldText(block, "weather", "clear");
                if (weather == "clear") world_.SetWeather(PreviewWeather::Clear);
                else if (weather == "rain") world_.SetWeather(PreviewWeather::Rain);
                else if (weather == "thunder") world_.SetWeather(PreviewWeather::Thunder);
                else Warn("Set weather block has an unsupported weather value.");
            }
            else if (block.type == "logic.if")
            {
                bool passed = false;
                if (!Condition(block, passed)) Warn("If block " + block.id + " needs a supported Boolean or number comparison.");
                else if (passed)
                {
                    const auto body = block.inputs.find("DO");
                    if (body != block.inputs.end()) RunChain(body->second, depth + 1);
                }
            }
            else if (block.type == "control.wait")
                Warn("control.wait is not simulated in the world preview.");
            else if (block.type == "control.repeat")
            {
                long long times = 0;
                if (!AsPreviewInteger(std::strtod(FieldText(block, "times", "10").c_str(), nullptr), times) || times < 0 || times > 256)
                    Warn("Repeat block " + block.id + " needs a repeat count from 0 to 256.");
                else
                {
                    const auto body = block.inputs.find("DO");
                    if (body != block.inputs.end())
                        for (long long step = 0; step < times; ++step) RunChain(body->second, depth + 1);
                }
            }
            else if (block.type == "action.set_block")
            {
                long long x = 0;
                long long y = 0;
                long long z = 0;
                const std::string name = FieldText(block, "block", "minecraft:stone");
                if (!AsPreviewInteger(std::strtod(FieldText(block, "x", "0").c_str(), nullptr), x) ||
                    !AsPreviewInteger(std::strtod(FieldText(block, "y", "0").c_str(), nullptr), y) ||
                    !AsPreviewInteger(std::strtod(FieldText(block, "z", "0").c_str(), nullptr), z))
                    Warn("Set block " + block.id + " needs whole coordinates.");
                else if (!world_.SetNamedBlock(static_cast<int>(x), static_cast<int>(y), static_cast<int>(z), name))
                    Warn("Set block " + block.id + " has an unknown block.");
            }
            else if (block.type == "action.fill")
            {
                long long x = 0;
                long long y = 0;
                long long z = 0;
                long long sx = 0;
                long long sy = 0;
                long long sz = 0;
                const std::string name = FieldText(block, "block", "minecraft:stone");
                if (!AsPreviewInteger(std::strtod(FieldText(block, "x", "0").c_str(), nullptr), x) ||
                    !AsPreviewInteger(std::strtod(FieldText(block, "y", "0").c_str(), nullptr), y) ||
                    !AsPreviewInteger(std::strtod(FieldText(block, "z", "0").c_str(), nullptr), z) ||
                    !AsPreviewInteger(std::strtod(FieldText(block, "sx", "1").c_str(), nullptr), sx) ||
                    !AsPreviewInteger(std::strtod(FieldText(block, "sy", "1").c_str(), nullptr), sy) ||
                    !AsPreviewInteger(std::strtod(FieldText(block, "sz", "1").c_str(), nullptr), sz))
                    Warn("Fill block " + block.id + " needs whole coordinates and sizes.");
                else if (!world_.FillNamed(static_cast<int>(x), static_cast<int>(y), static_cast<int>(z), static_cast<int>(sx), static_cast<int>(sy), static_cast<int>(sz), name))
                    Warn("Fill block " + block.id + " has an unknown block or a size the preview will not place.");
            }
            else if (block.type == "action.move_player")
            {
                const float x = static_cast<float>(std::strtod(FieldText(block, "x", "0").c_str(), nullptr));
                const float y = static_cast<float>(std::strtod(FieldText(block, "y", "0").c_str(), nullptr));
                const float z = static_cast<float>(std::strtod(FieldText(block, "z", "0").c_str(), nullptr));
                const float yaw = static_cast<float>(std::strtod(FieldText(block, "yaw", "0").c_str(), nullptr));
                const float pitch = static_cast<float>(std::strtod(FieldText(block, "pitch", "0").c_str(), nullptr));
                world_.SetPose(x, y, z, yaw, pitch);
            }
            else if (block.type == "action.save_place") world_.SavePlace(FieldText(block, "name", "Exit"));
            else if (block.type == "action.go_to_place")
            {
                const std::string name = FieldText(block, "name", "Exit");
                if (!world_.GoToPlace(name)) Warn("Saved place " + name + " has not been written.");
            }
            else if (block.type == "action.run_event")
            {
                const std::string action = FieldText(block, "action", "");
                if (action.empty()) Warn("Run action block " + block.id + " needs an action name.");
                else if (action == "server_start") RunMatching("event.server_start", "", depth + 1);
                else RunMatching("event.action", action, depth + 1);
            }
            else if (block.type == "action.set_sanity")
            {
                const bool inRealm = FieldText(block, "in_realm", "false") == "true";
                const double drain = std::strtod(FieldText(block, "drain", "0").c_str(), nullptr);
                world_.SetSanityRule(inRealm, drain);
            }
            else if (block.type == "action.lose_sanity")
            {
                const double amount = std::strtod(FieldText(block, "amount", "0").c_str(), nullptr);
                world_.LoseSanity(amount);
            }
            else if (block.type.rfind("event.", 0) != 0)
                Warn("Block " + block.type + " is not simulated in the world preview.");
        }

        bool Condition(const ProcedureBlock& block, bool& passed) const
        {
            const auto input = block.inputs.find("COND");
            if (input == block.inputs.end()) return false;
            const ProcedureBlock* value = FindBlock(workspace_, input->second);
            if (!value) return false;
            if (value->type == "logic.boolean")
            {
                passed = FieldText(*value, "value", "true") == "true";
                return true;
            }
            if (value->type != "math.compare") return false;
            const auto leftInput = value->inputs.find("A");
            const auto rightInput = value->inputs.find("B");
            if (leftInput == value->inputs.end() || rightInput == value->inputs.end()) return false;
            const ProcedureBlock* left = FindBlock(workspace_, leftInput->second);
            const ProcedureBlock* right = FindBlock(workspace_, rightInput->second);
            if (!left || !right) return false;
            long long leftValue = 0;
            long long rightValue = 0;
            if (!Operand(*left, leftValue) || !Operand(*right, rightValue)) return false;
            const std::string op = FieldText(*value, "operator", ">");
            if (op == "<") passed = leftValue < rightValue;
            else if (op == ">") passed = leftValue > rightValue;
            else if (op == "==") passed = leftValue == rightValue;
            else if (op == "!=") passed = leftValue != rightValue;
            else if (op == "<=") passed = leftValue <= rightValue;
            else if (op == ">=") passed = leftValue >= rightValue;
            else return false;
            return true;
        }

        bool Operand(const ProcedureBlock& block, long long& value) const
        {
            if (block.type == "variable.get") return AsPreviewInteger(world_.Variable(FieldText(block, "variable", "Count")), value);
            if (block.type == "math.number") return AsPreviewInteger(std::strtod(FieldText(block, "number", "0").c_str(), nullptr), value);
            return false;
        }

        PreviewWorld& world_;
        const BlockWorkspace& workspace_;
        PreviewProcedureResult result_;
        std::unordered_set<std::string> running_;
    };
}

PreviewProcedureResult ApplyPreviewEvent(PreviewWorld& world, const BlockWorkspace& workspace, const std::string& eventType, const std::string& action)
{
    return PreviewRunner(world, workspace).Run(eventType, action);
}
}
