#include "procedure_codegen.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <unordered_set>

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

std::string ScoreName(std::string value)
{
    std::string result = "ac_";
    for (unsigned char c : value)
        if (std::isalnum(c) || c == '_') result.push_back(static_cast<char>(std::tolower(c)));
    if (result == "ac_") result += "value";
    if (result.size() > 16) result.resize(16);
    return result;
}

bool SafeResourceId(const std::string& id)
{
    if (id.empty()) return false;
    return std::all_of(id.begin(), id.end(), [](unsigned char c) {
        return std::islower(c) || std::isdigit(c) || c == '_' || c == '-' || c == '.' || c == ':' || c == '/';
    });
}

// A whole-number coordinate, absolute (12) or relative to where the command runs (~ or ~-3).
struct BlockCoordinate
{
    bool relative = false;
    long long value = 0;
    std::string Text(long long offset = 0) const
    {
        const long long total = value + offset;
        if (relative) return total == 0 ? "~" : "~" + std::to_string(total);
        return std::to_string(total);
    }
};

bool ParseBlockCoordinate(const std::string& raw, BlockCoordinate& out)
{
    out = {};
    std::string text = raw;
    if (!text.empty() && text.front() == '~')
    {
        out.relative = true;
        text.erase(0, 1);
        if (text.empty()) return true;
    }
    char* end = nullptr;
    out.value = std::strtoll(text.c_str(), &end, 10);
    return end && *end == '\0' && !text.empty() && out.value >= -30000000LL && out.value <= 30000000LL;
}

// A block id with optional state properties, as setblock/fill accept: ns:id or ns:id[facing=north,half=bottom].
bool SafeBlockState(const std::string& state)
{
    const auto open = state.find('[');
    if (open == std::string::npos) return SafeResourceId(state);
    if (state.back() != ']' || open + 2 >= state.size()) return false;
    if (!SafeResourceId(state.substr(0, open))) return false;
    for (size_t i = open + 1; i + 1 < state.size(); ++i)
    {
        const unsigned char ch = static_cast<unsigned char>(state[i]);
        if (!(std::islower(ch) || std::isdigit(ch) || ch == '_' || ch == '=' || ch == ',')) return false;
    }
    return true;
}

std::string JsonText(const std::string& text)
{
    return "{\"text\":" + WriteJson(JsonValue(text)) + "}";
}

class Compiler
{
public:
    explicit Compiler(const BlockWorkspace& workspace) : workspace_(workspace) {}
    Compiler(const BlockWorkspace& workspace, std::string namespaceId) : workspace_(workspace), namespace_(std::move(namespaceId)), datapack_(true) {}

    ProcedureDatapackResult RunDatapack()
    {
        ProcedureDatapackResult result;
        if (!SafeResourceId(namespace_) || namespace_.find(':') != std::string::npos || namespace_.find('/') != std::string::npos)
        {
            result.errors.push_back("The datapack namespace must be lowercase letters, digits, '_', '-' or '.'.");
            return result;
        }
        std::unordered_set<std::string> connected;
        for (const auto& block : workspace_.Blocks())
        {
            if (!block.nextId.empty()) connected.insert(block.nextId);
            for (const auto& input : block.inputs) if (!input.second.empty()) connected.insert(input.second);
        }
        std::vector<std::string> setup;
        std::unordered_set<std::string> objectives;
        for (const auto& block : workspace_.Blocks())
            if (block.type == "variable.set" || block.type == "variable.get" || block.type == "variable.change" ||
                block.type == "action.show_variable")
                objectives.insert(ScoreName(Field(block, "variable", "Count")));
        std::vector<std::string> loadCalls, tickCalls;
        bool usesJoin = false;
        bool usesSecond = false;
        std::vector<DatapackFile> files;
        for (const auto& block : workspace_.Blocks())
        {
            if (connected.count(block.id) || block.type.rfind("define.", 0) == 0) continue;
            std::string name;
            if (block.type == "event.server_start") { name = "server_start"; loadCalls.push_back(namespace_ + ":server_start"); }
            else if (block.type == "event.player_join") { name = "player_join"; usesJoin = true; }
            else if (block.type == "event.every_second") { name = "every_second"; usesSecond = true; }
            else if (block.type == "event.action")
            {
                const std::string action = ActionName(Field(block, "action", ""));
                if (action.empty()) { Error("When-action block " + block.id + " needs a name."); continue; }
                name = "action_" + action;
            }
            else name = "main";
            playerContext_ = block.type == "event.player_join" || block.type == "event.action" || block.type == "event.every_second";
            lines_.clear();
            lines_.push_back("# Generated by AbsensCraft from block " + block.id + " (" + block.type + ")");
            if (IsHat(block.type)) CompileStack(block.nextId, {}, 0); else CompileStack(block.id, {}, 0);
            std::string text;
            for (const auto& line : lines_) text += line + "\n";
            files.push_back({namespace_ + "/function/" + name + ".mcfunction", text});
        }
        playerContext_ = false;
        if (usesJoin)
        {
            setup.push_back("scoreboard objectives add ac_left minecraft.custom:minecraft.leave_game");
            files.push_back({namespace_ + "/function/join_check.mcfunction",
                "# A player has joined if they never got the tag, or they left the game since last tick.\n"
                "execute as @a[tag=!ac_seen] at @s run function " + namespace_ + ":player_join_once\n"
                "execute as @a[tag=ac_seen,scores={ac_left=1..}] at @s run function " + namespace_ + ":player_join_once\n"});
            files.push_back({namespace_ + "/function/player_join_once.mcfunction",
                "tag @s add ac_seen\nscoreboard players set @s ac_left 0\nfunction " + namespace_ + ":player_join\n"});
            tickCalls.push_back(namespace_ + ":join_check");
        }
        if (usesSecond)
        {
            needsConstants_ = true;
            files.push_back({namespace_ + "/function/second_tick.mcfunction",
                "scoreboard players add #ac_clock ac_const 1\n"
                "execute if score #ac_clock ac_const matches 20.. run function " + namespace_ + ":second_all\n"});
            files.push_back({namespace_ + "/function/second_all.mcfunction",
                "scoreboard players set #ac_clock ac_const 0\n"
                "execute as @a at @s run function " + namespace_ + ":every_second\n"});
            tickCalls.push_back(namespace_ + ":second_tick");
        }
        for (const auto& objective : objectives_) objectives.insert(objective);
        for (const auto& objective : objectives) setup.insert(setup.begin(), "scoreboard objectives add " + objective + " dummy");
        if (needsConstants_) setup.push_back("scoreboard objectives add ac_const dummy");
        if (!setup.empty() || !loadCalls.empty())
        {
            std::string text = "# Generated by AbsensCraft.\n";
            for (const auto& line : setup) text += line + "\n";
            files.push_back({namespace_ + "/function/setup.mcfunction", text});
            loadCalls.insert(loadCalls.begin(), namespace_ + ":setup");
        }
        const auto tag = [](const std::vector<std::string>& values)
        {
            std::string text = "{\"values\":[";
            for (size_t i = 0; i < values.size(); ++i) text += (i ? ",\"" : "\"") + values[i] + "\"";
            return text + "]}\n";
        };
        if (!loadCalls.empty()) files.push_back({"minecraft/tags/function/load.json", tag(loadCalls)});
        if (!tickCalls.empty()) files.push_back({"minecraft/tags/function/tick.json", tag(tickCalls)});
        if (files.empty()) Error("The procedure has no compilable top-level blocks.");
        result.errors = std::move(errors_);
        result.warnings = std::move(warnings_);
        if (result.errors.empty()) result.files = std::move(files);
        return result;
    }

    ProcedureCompileResult Run()
    {
        std::unordered_set<std::string> connected;
        for (const auto& block : workspace_.Blocks())
        {
            if (!block.nextId.empty()) connected.insert(block.nextId);
            for (const auto& input : block.inputs) if (!input.second.empty()) connected.insert(input.second);
        }
        lines_.push_back("# Generated by AbsensCraft. Place in a datapack and run with /function <namespace>:<name>.");
        lines_.push_back("# This file has no automatic event hook; commands requiring a player use @a.");
        std::unordered_set<std::string> objectives;
        for (const auto& block : workspace_.Blocks())
            if (block.type == "variable.set" || block.type == "variable.get")
                objectives.insert(ScoreName(Field(block, "variable", "Count")));
        for (const auto& objective : objectives) lines_.push_back("scoreboard objectives add " + objective + " dummy");
        for (const auto& block : workspace_.Blocks())
            if (!connected.count(block.id) && block.type.rfind("define.", 0) != 0) CompileStack(block.id, {}, 0);

        if (errors_.empty() && lines_.size() <= 2) Error("The procedure has no compilable top-level blocks.");
        ProcedureCompileResult result;
        result.errors = std::move(errors_);
        result.warnings = std::move(warnings_);
        if (result.errors.empty())
        {
            for (const auto& line : lines_) result.output += line + "\n";
        }
        return result;
    }

private:
    const ProcedureBlock* Find(const std::string& id) const
    {
        const auto& blocks = workspace_.Blocks();
        const auto it = std::find_if(blocks.begin(), blocks.end(), [&](const auto& block) { return block.id == id; });
        return it == blocks.end() ? nullptr : &*it;
    }

    void Error(const std::string& message) { errors_.push_back(message); }

    static bool IsHat(const std::string& type)
    {
        return type == "event.server_start" || type == "event.player_join" || type == "event.action" || type == "event.every_second";
    }

    static std::string ActionName(const std::string& raw)
    {
        // "Open Gate", "open-gate" and "open_gate" all name the same action.
        std::string name;
        for (unsigned char ch : raw)
        {
            if (std::isalnum(ch)) name.push_back(static_cast<char>(std::tolower(ch)));
            else if (!name.empty() && name.back() != '_') name.push_back('_');
        }
        while (!name.empty() && name.back() == '_') name.pop_back();
        return name;
    }

    static bool Integer(const std::string& raw, long long& value)
    {
        char* end = nullptr;
        value = std::strtoll(raw.c_str(), &end, 10);
        return end && *end == '\0' && !raw.empty() && value >= -30000000LL && value <= 30000000LL;
    }

    bool Decimal(const std::string& raw, double& value, double low, double high)
    {
        char* end = nullptr;
        value = std::strtod(raw.c_str(), &end);
        return end && *end == '\0' && !raw.empty() && std::isfinite(value) && value >= low && value <= high;
    }

    bool Condition(const ProcedureBlock* block, std::string& output, int depth)
    {
        if (!block || depth > 64) return false;
        if (block->type == "logic.boolean")
        {
            output = Field(*block, "value", "true") == "true" ? "if entity @a" : "unless entity @a";
            return true;
        }
        if (block->type == "condition.in_dimension")
        {
            const std::string dimension = Field(*block, "dimension", "minecraft:overworld");
            if (!SafeResourceId(dimension)) return false;
            output = std::string(Field(*block, "negate", "false") == "true" ? "unless" : "if") + " dimension " + dimension;
            return true;
        }
        if (block->type == "condition.light_at_most")
        {
            long long level;
            if (!Integer(Field(*block, "level", "4"), level) || level < 0 || level > 15) return false;
            output = "if predicate {\"condition\":\"minecraft:location_check\",\"predicate\":{\"light\":{\"light\":{\"max\":" + std::to_string(level) + "}}}}";
            return true;
        }
        if (block->type == "condition.chance")
        {
            long long percent;
            if (!Integer(Field(*block, "percent", "10"), percent) || percent < 1 || percent > 100) return false;
            std::ostringstream chance;
            chance << (static_cast<double>(percent) / 100.0);
            output = "if predicate {\"condition\":\"minecraft:random_chance\",\"chance\":" + chance.str() + "}";
            return true;
        }
        if (block->type == "condition.light_at_least")
        {
            long long level;
            if (!Integer(Field(*block, "level", "12"), level) || level < 0 || level > 15) return false;
            output = "if predicate {\"condition\":\"minecraft:location_check\",\"predicate\":{\"light\":{\"light\":{\"min\":" + std::to_string(level) + "}}}}";
            return true;
        }
        if (block->type != "math.compare") return false;
        const auto leftIt = block->inputs.find("A");
        const auto rightIt = block->inputs.find("B");
        if (leftIt == block->inputs.end() || rightIt == block->inputs.end()) return false;
        const auto* left = Find(leftIt->second);
        const auto* right = Find(rightIt->second);
        if (!left || !right) return false;
        const std::string op = Field(*block, "operator", ">");
        const bool leftVariable = left->type == "variable.get";
        const bool rightVariable = right->type == "variable.get";
        const bool leftNumber = left->type == "math.number";
        const bool rightNumber = right->type == "math.number";
        const std::string scoreOps[] = {"<", ">", "=", "!=", "<=", ">="};
        const std::string rangeOps[] = {"<", ">", "=", "!", "<=", ">="};
        int opIndex = 1;
        const char* choices[] = {"<", ">", "==", "!=", "<=", ">="};
        for (int i = 0; i < 6; ++i) if (op == choices[i]) opIndex = i;
        if (leftVariable && rightVariable)
        {
            output = "if score @s " + ScoreName(Field(*left, "variable", "Count")) + " " + scoreOps[opIndex]
                + " @s " + ScoreName(Field(*right, "variable", "Count"));
            return true;
        }
        const ProcedureBlock* variable = leftVariable ? left : rightVariable ? right : nullptr;
        const ProcedureBlock* number = leftNumber ? left : rightNumber ? right : nullptr;
        if (!variable || !number) return false;
        std::string effective = op;
        if (rightVariable) effective = op == "<" ? ">" : op == ">" ? "<" : op == "<=" ? ">=" : op == ">=" ? "<=" : op;
        const double value = std::strtod(Field(*number, "number", "0").c_str(), nullptr);
        if (!std::isfinite(value) || std::floor(value) != value || value < -2147483648.0 || value > 2147483647.0) return false;
        const auto integer = static_cast<long long>(value);
        const std::string score = ScoreName(Field(*variable, "variable", "Count"));
        if (effective == "==") output = "if score @s " + score + " matches " + std::to_string(integer);
        else if (effective == "!=") output = "unless score @s " + score + " matches " + std::to_string(integer);
        else if (effective == ">") output = "if score @s " + score + " matches " + std::to_string(integer + 1) + "..";
        else if (effective == ">=") output = "if score @s " + score + " matches " + std::to_string(integer) + "..";
        else if (effective == "<") output = "if score @s " + score + " matches .." + std::to_string(integer - 1);
        else if (effective == "<=") output = "if score @s " + score + " matches .." + std::to_string(integer);
        else return false;
        return true;
    }

    void Emit(const std::vector<std::string>& conditions, const std::string& command)
    {
        // Player-context functions (joined player, named action) already run as the right player.
        if (playerContext_)
        {
            if (conditions.empty()) { lines_.push_back(command); return; }
            std::string line = "execute";
            for (const auto& condition : conditions) line += " " + condition;
            lines_.push_back(line + " run " + command);
            return;
        }
        std::string line = datapack_ ? "execute as @a at @s" : "execute as @a";
        for (const auto& condition : conditions) line += " " + condition;
        line += " run " + command;
        lines_.push_back(std::move(line));
    }

    void EmitWorld(const std::vector<std::string>& conditions, const std::string& command)
    {
        if (conditions.empty()) lines_.push_back(command);
        else Emit(conditions, command);
    }

    void CompileStack(std::string id, const std::vector<std::string>& conditions, int depth)
    {
        if (depth > 128) { Error("Procedure nesting exceeds the 128-block compile limit."); return; }
        std::unordered_set<std::string> visited;
        while (!id.empty())
        {
            if (!visited.insert(id).second) { Error("The procedure contains a cycle in its statement chain."); return; }
            const auto* block = Find(id);
            if (!block) { Error("A block connection points to a missing block."); return; }
            if (block->type == "logic.if")
            {
                const auto input = block->inputs.find("COND");
                std::string condition;
                if (input == block->inputs.end() || !Condition(Find(input->second), condition, depth + 1))
                    Error("If block " + block->id + " needs a supported Boolean or number comparison.");
                else
                {
                    auto nested = conditions;
                    nested.push_back(std::move(condition));
                    const auto body = block->inputs.find("DO");
                    if (body != block->inputs.end()) CompileStack(body->second, nested, depth + 1);
                }
            }
            else if (block->type == "variable.set")
            {
                const std::string raw = Field(*block, "value", "0");
                char* end = nullptr;
                const long long value = std::strtoll(raw.c_str(), &end, 10);
                if (!end || *end != '\0' || value < -2147483647LL - 1 || value > 2147483647LL)
                    Error("Set variable block " + block->id + " requires a 32-bit integer.");
                else Emit(conditions, "scoreboard players set @s " + ScoreName(Field(*block, "variable", "Count")) + " " + std::to_string(value));
            }
            else if (block->type == "action.print" || block->type == "action.send_message")
                Emit(conditions, "tellraw @s " + JsonText(Field(*block, block->type == "action.print" ? "text" : "message", "")));
            else if (block->type == "action.give_item")
            {
                const auto item = Field(*block, "item", "minecraft:stone");
                if (!SafeResourceId(item)) Error("Give item block " + block->id + " has an invalid item identifier.");
                else Emit(conditions, "give @s " + item + " 1");
            }
            else if (block->type == "action.set_time")
            {
                const auto time = Field(*block, "time", "day");
                if (time != "day" && time != "noon" && time != "sunset" && time != "night") Error("Set time block has an unsupported time value.");
                else EmitWorld(conditions, "time set " + time);
            }
            else if (block->type == "action.set_weather")
            {
                const auto weather = Field(*block, "weather", "clear");
                if (weather != "clear" && weather != "rain" && weather != "thunder") Error("Set weather block has an unsupported weather value.");
                else EmitWorld(conditions, "weather " + weather);
            }
            else if (block->type == "variable.change")
            {
                long long amount;
                const std::string raw = Field(*block, "amount", "1");
                char* end = nullptr;
                amount = std::strtoll(raw.c_str(), &end, 10);
                if (!end || *end != '\0' || raw.empty() || amount < -2147483647LL || amount > 2147483647LL)
                    Error("Change variable " + block->id + " requires a 32-bit integer amount.");
                else Emit(conditions, std::string("scoreboard players ") + (amount < 0 ? "remove @s " : "add @s ") +
                    ScoreName(Field(*block, "variable", "Count")) + " " + std::to_string(amount < 0 ? -amount : amount));
            }
            else if (block->type == "variable.divide")
            {
                long long divisor;
                const std::string raw = Field(*block, "divisor", "10");
                char* end = nullptr;
                divisor = std::strtoll(raw.c_str(), &end, 10);
                if (!end || *end != '\0' || raw.empty() || divisor < 1 || divisor > 2147483647LL)
                    Error("Divide " + block->id + " requires a whole divisor of at least 1.");
                else
                {
                    needsConstants_ = true;
                    const std::string target = ScoreName(Field(*block, "variable", "Percent"));
                    objectives_.insert(target);
                    objectives_.insert(ScoreName(Field(*block, "source", "Count")));
                    Emit(conditions, "scoreboard players operation @s " + target + " = @s " + ScoreName(Field(*block, "source", "Count")));
                    Emit(conditions, "scoreboard players set #ac_div ac_const " + std::to_string(divisor));
                    Emit(conditions, "scoreboard players operation @s " + target + " /= #ac_div ac_const");
                }
            }
            else if (block->type == "action.effect")
            {
                const std::string effect = Field(*block, "effect", "minecraft:slowness");
                long long seconds, amplifier;
                if (!SafeResourceId(effect)) Error("Effect " + block->id + " has an invalid effect identifier.");
                else if (!Integer(Field(*block, "seconds", "5"), seconds) || seconds < 1 || seconds > 1000000 ||
                         !Integer(Field(*block, "amplifier", "0"), amplifier) || amplifier < 0 || amplifier > 255)
                    Error("Effect " + block->id + " needs 1-1000000 seconds and a level of 0-255.");
                else Emit(conditions, "effect give @s " + effect + " " + std::to_string(seconds) + " " + std::to_string(amplifier) + " true");
            }
            else if (block->type == "action.title")
            {
                const std::string title = Field(*block, "title", "Title"), subtitle = Field(*block, "subtitle", "");
                if (title.empty() || title.size() > 80 || subtitle.size() > 120) Error("Title " + block->id + " needs a title of 1-80 characters and a subtitle of up to 120.");
                else
                {
                    Emit(conditions, "title @s times 30 90 40");                    // a slow fade in and out: no flashing
                    if (!subtitle.empty()) Emit(conditions, "title @s subtitle " + JsonText(subtitle));
                    Emit(conditions, "title @s title " + JsonText(title));
                }
            }
            else if (block->type == "action.play_sound")
            {
                const std::string sound = Field(*block, "sound", "minecraft:ambient.cave");
                double volume = 1, pitch = 1;
                if (!SafeResourceId(sound)) Error("Play sound " + block->id + " has an invalid sound identifier.");
                else if (!Decimal(Field(*block, "volume", "1"), volume, 0.0, 10.0) || !Decimal(Field(*block, "pitch", "1"), pitch, 0.5, 2.0))
                    Error("Play sound " + block->id + " needs a volume of 0-10 and a pitch of 0.5-2.");
                else
                {
                    std::ostringstream command;
                    command << "playsound " << sound << " master @s ~ ~ ~ " << volume << " " << pitch;
                    Emit(conditions, command.str());
                }
            }
            else if (block->type == "action.particle")
            {
                const std::string particle = Field(*block, "particle", "minecraft:ash");
                long long count;
                double spread = 3;
                if (!SafeResourceId(particle)) Error("Particles " + block->id + " has an invalid particle identifier.");
                else if (!Integer(Field(*block, "count", "10"), count) || count < 1 || count > 500 || !Decimal(Field(*block, "spread", "3"), spread, 0.0, 16.0))
                    Error("Particles " + block->id + " needs a count of 1-500 and a spread of 0-16.");
                else
                {
                    std::ostringstream command;
                    command << "particle " << particle << " ~ ~1 ~ " << spread << " " << spread / 2 << " " << spread << " 0.02 " << count << " normal @s";
                    Emit(conditions, command.str());
                }
            }
            else if (block->type == "action.summon_nearby")
            {
                const std::string entity = Field(*block, "entity", "minecraft:zombie");
                long long distance, clear;
                if (!SafeResourceId(entity)) Error("Summon " + block->id + " has an invalid entity identifier.");
                else if (!Integer(Field(*block, "distance", "12"), distance) || distance < 3 || distance > 48 || !Integer(Field(*block, "clear", "64"), clear) || clear < 1 || clear > 128)
                    Error("Summon " + block->id + " needs a distance of 3-48 and a clear radius of 1-128.");
                else
                {
                    // Anywhere (caves, ruins, churches): behind the player, only where there are two free blocks, and only if none is already near.
                    std::string target = entity;
                    if (target.find(':') == std::string::npos && datapack_) target = namespace_ + ":" + target;
                    Emit(conditions, "execute unless entity @e[type=" + target + ",distance=.." + std::to_string(clear) + "] rotated ~ 0 positioned ^ ^1 ^-" +
                        std::to_string(distance) + " if block ~ ~ ~ minecraft:air if block ~ ~1 ~ minecraft:air run summon " + target + " ~ ~ ~");
                    // A group: the first member needs the area to be clear; the others follow it, spread out to the side, once it stands there.
                    long long count = 1;
                    if (Integer(Field(*block, "count", "1"), count) && count > 1 && count <= 8)
                        for (long long i = 1; i < count; ++i)
                            Emit(conditions, "execute if entity @e[type=" + target + ",distance=.." + std::to_string(distance + 8) + "] rotated ~ 0 positioned ^" + std::to_string((i % 2 ? 1 : -1) * ((i + 1) / 2) * 2) +
                                " ^1 ^-" + std::to_string(distance) + " if block ~ ~ ~ minecraft:air if block ~ ~1 ~ minecraft:air run summon " + target + " ~ ~ ~");
                }
            }
            else if (block->type == "action.summon_behind")
            {
                const std::string entity = Field(*block, "entity", "minecraft:zombie");
                long long distance, clear;
                if (!SafeResourceId(entity)) Error("Summon " + block->id + " has an invalid entity identifier.");
                else if (!Integer(Field(*block, "distance", "14"), distance) || distance < 3 || distance > 48 || !Integer(Field(*block, "clear", "40"), clear) || clear < 1 || clear > 128)
                    Error("Summon " + block->id + " needs a distance of 3-48 and a clear radius of 1-128.");
                else
                {
                    // Only under open sky (a sighting, not an ambush in a cave), on the surface behind the player, and only if none is already near.
                    std::string target = entity;
                    if (target.find(':') == std::string::npos && datapack_) target = namespace_ + ":" + target;
                    Emit(conditions, "execute unless entity @e[type=" + target + ",distance=.." + std::to_string(clear) +
                        "] if predicate {\"condition\":\"minecraft:location_check\",\"predicate\":{\"can_see_sky\":true}} rotated ~ 0 positioned ^ ^ ^-" +
                        std::to_string(distance) + " positioned over motion_blocking_no_leaves run summon " + target + " ~ ~ ~");
                }
            }
            else if (block->type == "action.show_variable")
            {
                const std::string variable = ScoreName(Field(*block, "variable", "Count"));
                Emit(conditions, "title @s actionbar [{\"text\":" + WriteJson(JsonValue(Field(*block, "label", "Count") + " ")) +
                    "},{\"score\":{\"name\":\"@s\",\"objective\":\"" + variable + "\"}}]");
            }
            else if (block->type == "action.enter_dimension")
            {
                long long x, y, z;
                const std::string dimension = Field(*block, "dimension", "minecraft:overworld");
                if (!SafeResourceId(dimension)) Error("Go to dimension " + block->id + " has an invalid dimension identifier.");
                else if (!Integer(Field(*block, "x", "0"), x) || !Integer(Field(*block, "y", "100"), y) || !Integer(Field(*block, "z", "0"), z))
                    Error("Go to dimension " + block->id + " needs whole-number coordinates.");
                else Emit(conditions, "execute in " + dimension + " run tp @s " + std::to_string(x) + " " + std::to_string(y) + " " + std::to_string(z));
            }
            else if (block->type == "action.place_structure")
            {
                std::string structure = Field(*block, "structure", "");
                if (structure.find(':') == std::string::npos && datapack_) structure = namespace_ + ":" + structure;
                const auto coordinate = [](const std::string& text)
                {
                    if (text == "~") return true;
                    char* end = nullptr;
                    const char* start = text.c_str() + (!text.empty() && text[0] == '~' ? 1 : 0);
                    if (*start == '\0') return false;
                    const double value = std::strtod(start, &end);
                    return end && *end == '\0' && std::isfinite(value) && std::fabs(value) <= 30000000.0;
                };
                const std::string x = Field(*block, "x", "~"), y = Field(*block, "y", "~"), z = Field(*block, "z", "~");
                if (!SafeResourceId(structure) || structure.find(':') == std::string::npos) Error("Place structure " + block->id + " has an invalid structure identifier.");
                else if (!coordinate(x) || !coordinate(y) || !coordinate(z)) Error("Place structure " + block->id + " needs coordinates like 10, ~ or ~5.");
                else EmitWorld(conditions, "place template " + structure + " " + x + " " + y + " " + z);
            }
            else if (block->type == "action.set_block")
            {
                BlockCoordinate x, y, z;
                const auto id = Field(*block, "block", "minecraft:stone");
                if (!ParseBlockCoordinate(Field(*block, "x", "0"), x) || !ParseBlockCoordinate(Field(*block, "y", "0"), y) || !ParseBlockCoordinate(Field(*block, "z", "0"), z))
                    Error("Set block " + block->id + " needs whole-number coordinates (or ~ relative ones).");
                else if (!SafeBlockState(id)) Error("Set block " + block->id + " has an invalid block identifier.");
                else EmitWorld(conditions, "setblock " + x.Text() + " " + y.Text() + " " + z.Text() + " " + id);
            }
            else if (block->type == "action.fill")
            {
                BlockCoordinate x, y, z;
                long long sx, sy, sz;
                const auto id = Field(*block, "block", "minecraft:stone");
                if (!ParseBlockCoordinate(Field(*block, "x", "0"), x) || !ParseBlockCoordinate(Field(*block, "y", "0"), y) || !ParseBlockCoordinate(Field(*block, "z", "0"), z) ||
                    !Integer(Field(*block, "sx", "1"), sx) || !Integer(Field(*block, "sy", "1"), sy) || !Integer(Field(*block, "sz", "1"), sz) ||
                    sx < 1 || sy < 1 || sz < 1 || sx * sy * sz > 32768)
                    Error("Fill " + block->id + " needs whole-number coordinates (or ~ relative ones) and a size of 1 to 32768 blocks.");
                else if (!SafeBlockState(id)) Error("Fill " + block->id + " has an invalid block identifier.");
                else EmitWorld(conditions, "fill " + x.Text() + " " + y.Text() + " " + z.Text() + " " +
                    x.Text(sx - 1) + " " + y.Text(sy - 1) + " " + z.Text(sz - 1) + " " + id);
            }
            else if (block->type == "action.move_player")
            {
                const double yaw = std::strtod(Field(*block, "yaw", "0").c_str(), nullptr);
                const double pitch = std::strtod(Field(*block, "pitch", "0").c_str(), nullptr);
                long long x, y, z;
                if (!Integer(Field(*block, "x", "0"), x) || !Integer(Field(*block, "y", "0"), y) || !Integer(Field(*block, "z", "0"), z) || !std::isfinite(yaw) || !std::isfinite(pitch))
                    Error("Move player " + block->id + " needs whole-number coordinates.");
                else Emit(conditions, "tp @s " + std::to_string(x) + " " + std::to_string(y) + " " + std::to_string(z) + " " + Field(*block, "yaw", "0") + " " + Field(*block, "pitch", "0"));
            }
            else if (block->type == "action.run_event" && datapack_)
            {
                const std::string action = ActionName(Field(*block, "action", ""));
                if (action.empty()) Error("Run action " + block->id + " needs an action name.");
                else EmitWorld(conditions, "function " + namespace_ + ":action_" + action);
            }
            else if (block->type == "event.server_start" || block->type == "event.player_join")
                Error("Event block " + block->type + " needs a datapack event hook; this export currently makes a manually run function.");
            else if (block->type == "control.repeat" || block->type == "control.wait")
                Error("Control block " + block->type + " is not supported by the first Minecraft function exporter.");
            else
                Error("Block " + block->type + " is a value or unsupported statement and cannot be exported here.");
            id = block->nextId;
        }
    }

    const BlockWorkspace& workspace_;
    std::string namespace_;
    bool datapack_ = false;
    bool playerContext_ = false;
    bool needsConstants_ = false;
    std::unordered_set<std::string> objectives_;
    std::vector<std::string> lines_;
    std::vector<std::string> warnings_;
    std::vector<std::string> errors_;
};
}

ProcedureDatapackResult CompileDatapack(const BlockWorkspace& workspace, const std::string& namespaceId)
{
    return Compiler(workspace, namespaceId).RunDatapack();
}

ProcedureCompileResult CompileMinecraftFunction(const BlockWorkspace& workspace)
{
    return Compiler(workspace).Run();
}
}
