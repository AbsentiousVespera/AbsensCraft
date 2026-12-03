#include "preview_project.h"

#include "json_value.h"
#include "preview_procedure.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <unordered_set>

namespace absenscraft
{
namespace
{
    constexpr int kMaxDepth = 8;
    constexpr size_t kMaxFunctionBytes = 1024 * 1024;
    constexpr size_t kMaxWarnings = 32;

    std::string Trim(std::string text)
    {
        const auto first = std::find_if_not(text.begin(), text.end(), [](unsigned char c) { return std::isspace(c); });
        const auto last = std::find_if_not(text.rbegin(), text.rend(), [](unsigned char c) { return std::isspace(c); }).base();
        if (first >= last) return {};
        return std::string(first, last);
    }

    void AddWarning(std::vector<std::string>& warnings, const std::string& message)
    {
        if (warnings.size() < kMaxWarnings) warnings.push_back(message);
        else if (warnings.size() == kMaxWarnings) warnings.push_back("Further preview warnings were omitted.");
    }

    bool SafeToken(const std::string& text)
    {
        if (text.empty()) return false;
        return std::all_of(text.begin(), text.end(), [](unsigned char c) {
            return std::islower(c) || std::isdigit(c) || c == '_' || c == '-' || c == '.' || c == ':' || c == '/';
        });
    }

    bool ParseInteger(const std::string& text, long long& value)
    {
        if (text.empty()) return false;
        char* end = nullptr;
        value = std::strtoll(text.c_str(), &end, 10);
        return end && *end == '\0' && value >= -2147483647LL - 1 && value <= 2147483647LL;
    }

    bool ParseRange(const std::string& text, long long& low, bool& hasLow, long long& high, bool& hasHigh)
    {
        const auto dots = text.find("..");
        if (dots == std::string::npos)
        {
            if (!ParseInteger(text, low)) return false;
            high = low;
            hasLow = hasHigh = true;
            return true;
        }
        if (text.find("..", dots + 2) != std::string::npos) return false;
        const std::string left = text.substr(0, dots);
        const std::string right = text.substr(dots + 2);
        hasLow = !left.empty();
        hasHigh = !right.empty();
        if (!hasLow && !hasHigh) return false;
        if (hasLow && !ParseInteger(left, low)) return false;
        if (hasHigh && !ParseInteger(right, high)) return false;
        if (hasLow && hasHigh && low > high) return false;
        return true;
    }

    bool InRange(long long value, long long low, bool hasLow, long long high, bool hasHigh)
    {
        if (hasLow && value < low) return false;
        if (hasHigh && value > high) return false;
        return true;
    }

    bool CompareScores(long long left, const std::string& op, long long right, bool& valid)
    {
        valid = true;
        if (op == "<") return left < right;
        if (op == ">") return left > right;
        if (op == "=" || op == "==") return left == right;
        if (op == "!=") return left != right;
        if (op == "<=") return left <= right;
        if (op == ">=") return left >= right;
        valid = false;
        return false;
    }

    std::string NextToken(const std::string& line, size_t& index)
    {
        while (index < line.size() && std::isspace(static_cast<unsigned char>(line[index]))) ++index;
        const size_t start = index;
        while (index < line.size() && !std::isspace(static_cast<unsigned char>(line[index]))) ++index;
        return line.substr(start, index - start);
    }

    long long Score(const PreviewWorld& world, const std::string& objective, bool& valid)
    {
        const double value = world.Variable(objective);
        long long integer = 0;
        valid = std::isfinite(value) && std::floor(value) == value && value >= -2147483648.0 && value <= 2147483647.0;
        if (valid) integer = static_cast<long long>(value);
        return integer;
    }

    void ApplyTime(PreviewWorld& world, const std::string& value, bool& ok)
    {
        ok = true;
        if (value == "day") world.SetTimeOfDay(PreviewTimeOfDay::Day);
        else if (value == "noon") world.SetTimeOfDay(PreviewTimeOfDay::Noon);
        else if (value == "sunset") world.SetTimeOfDay(PreviewTimeOfDay::Sunset);
        else if (value == "night" || value == "midnight") world.SetTimeOfDay(PreviewTimeOfDay::Night);
        else
        {
            long long ticks = 0;
            if (!ParseInteger(value, ticks)) { ok = false; return; }
            long long wrapped = ticks % 24000;
            if (wrapped < 0) wrapped += 24000;
            if (wrapped < 5000) world.SetTimeOfDay(PreviewTimeOfDay::Day);
            else if (wrapped < 10000) world.SetTimeOfDay(PreviewTimeOfDay::Noon);
            else if (wrapped < 13000) world.SetTimeOfDay(PreviewTimeOfDay::Sunset);
            else world.SetTimeOfDay(PreviewTimeOfDay::Night);
        }
    }

    void AddChatText(PreviewWorld& world, const JsonValue& value, bool& found)
    {
        if (const auto* text = std::get_if<std::string>(&value.value))
        {
            world.AddChat(*text);
            found = true;
            return;
        }
        if (value.AsObject())
        {
            const JsonValue* text = value.Find("text");
            if (text) if (const auto* string = std::get_if<std::string>(&text->value))
            {
                world.AddChat(*string);
                found = true;
            }
            return;
        }
        if (const auto* array = value.AsArray())
            for (const JsonValue& child : *array) AddChatText(world, child, found);
    }

    bool ApplyPlainCommand(PreviewWorld& world, const std::string& command, const std::string& where, std::vector<std::string>& warnings)
    {
        size_t index = 0;
        const std::string head = NextToken(command, index);
        if (head == "scoreboard")
        {
            const std::string group = NextToken(command, index);
            const std::string action = NextToken(command, index);
            if (group == "objectives" && action == "add") return true;
            if (group == "players" && action == "set")
            {
                const std::string target = NextToken(command, index);
                const std::string objective = NextToken(command, index);
                const std::string number = NextToken(command, index);
                long long value = 0;
                if (target.empty() || !SafeToken(objective) || !ParseInteger(number, value) || !NextToken(command, index).empty())
                {
                    AddWarning(warnings, where + ": scoreboard set needs a target, objective, and integer.");
                    return false;
                }
                world.SetVariable(objective, static_cast<double>(value));
                return true;
            }
            AddWarning(warnings, where + ": unsupported scoreboard command.");
            return false;
        }
        if (head == "tellraw")
        {
            const std::string target = NextToken(command, index);
            const std::string jsonText = Trim(command.substr(index));
            if (target.empty() || jsonText.empty())
            {
                AddWarning(warnings, where + ": tellraw needs a target and JSON text.");
                return false;
            }
            try
            {
                bool found = false;
                AddChatText(world, ParseJson(jsonText), found);
                if (!found) AddWarning(warnings, where + ": tellraw JSON has no text.");
                return found;
            }
            catch (const std::exception&)
            {
                AddWarning(warnings, where + ": tellraw JSON could not be read.");
                return false;
            }
        }
        if (head == "time")
        {
            const std::string action = NextToken(command, index);
            const std::string value = NextToken(command, index);
            const bool extra = !NextToken(command, index).empty();
            bool ok = false;
            if (action == "set" && !extra) ApplyTime(world, value, ok);
            if (!ok)
            {
                AddWarning(warnings, where + ": time set needs day, noon, sunset, night, midnight, or a tick number.");
                return false;
            }
            return true;
        }
        if (head == "weather")
        {
            const std::string value = NextToken(command, index);
            if (!NextToken(command, index).empty())
            {
                AddWarning(warnings, where + ": unsupported weather command.");
                return false;
            }
            if (value == "clear") world.SetWeather(PreviewWeather::Clear);
            else if (value == "rain") world.SetWeather(PreviewWeather::Rain);
            else if (value == "thunder") world.SetWeather(PreviewWeather::Thunder);
            else
            {
                AddWarning(warnings, where + ": weather must be clear, rain, or thunder.");
                return false;
            }
            return true;
        }
        if (head == "give")
        {
            const std::string target = NextToken(command, index);
            const std::string item = NextToken(command, index);
            const std::string countText = NextToken(command, index);
            long long count = 1;
            if (target.empty() || !SafeToken(item) || (!countText.empty() && !ParseInteger(countText, count)) || !NextToken(command, index).empty() || count < 1 || count > 64)
            {
                AddWarning(warnings, where + ": give needs an item id and an optional count from 1 to 64.");
                return false;
            }
            for (long long n = 0; n < count; ++n) world.GiveItem(item);
            return true;
        }
        AddWarning(warnings, where + ": unsupported command `" + head + "`.");
        return false;
    }

    bool ApplyCommandLine(PreviewWorld& world, const std::string& command, const std::string& where, std::vector<std::string>& warnings)
    {
        size_t index = 0;
        if (NextToken(command, index) != "execute") return ApplyPlainCommand(world, command, where, warnings);

        struct Condition
        {
            bool unless = false;
            bool matches = false;
            std::string objective;
            std::string op;
            std::string otherObjective;
            long long low = 0;
            long long high = 0;
            bool hasLow = false;
            bool hasHigh = false;
        };
        std::vector<Condition> conditions;
        while (true)
        {
            const std::string clause = NextToken(command, index);
            if (clause.empty())
            {
                AddWarning(warnings, where + ": execute command is missing run.");
                return false;
            }
            if (clause == "run")
            {
                const std::string rest = Trim(command.substr(index));
                if (rest.empty())
                {
                    AddWarning(warnings, where + ": execute run has no command.");
                    return false;
                }
                for (const Condition& condition : conditions)
                {
                    bool leftOk = false;
                    const long long left = Score(world, condition.objective, leftOk);
                    if (!leftOk) return false;
                    bool pass = false;
                    if (condition.matches) pass = InRange(left, condition.low, condition.hasLow, condition.high, condition.hasHigh);
                    else
                    {
                        bool rightOk = false;
                        bool opOk = false;
                        const long long right = Score(world, condition.otherObjective, rightOk);
                        if (!rightOk) return false;
                        pass = CompareScores(left, condition.op, right, opOk);
                        if (!opOk)
                        {
                            AddWarning(warnings, where + ": unsupported score comparison.");
                            return false;
                        }
                    }
                    if (condition.unless) pass = !pass;
                    if (!pass) return false;
                }
                return ApplyPlainCommand(world, rest, where, warnings);
            }
            if (clause == "as")
            {
                if (NextToken(command, index).empty())
                {
                    AddWarning(warnings, where + ": execute as needs a target.");
                    return false;
                }
                continue;
            }
            if (clause == "if" || clause == "unless")
            {
                if (NextToken(command, index) != "score")
                {
                    AddWarning(warnings, where + ": this preview executes score conditions only.");
                    return false;
                }
                const std::string target = NextToken(command, index);
                const std::string objective = NextToken(command, index);
                const std::string op = NextToken(command, index);
                if (target.empty() || !SafeToken(objective) || op.empty())
                {
                    AddWarning(warnings, where + ": incomplete score condition.");
                    return false;
                }
                Condition condition;
                condition.unless = clause == "unless";
                condition.objective = objective;
                if (op == "matches")
                {
                    const std::string range = NextToken(command, index);
                    if (!ParseRange(range, condition.low, condition.hasLow, condition.high, condition.hasHigh))
                    {
                        AddWarning(warnings, where + ": score range could not be read.");
                        return false;
                    }
                    condition.matches = true;
                }
                else
                {
                    const std::string otherTarget = NextToken(command, index);
                    const std::string otherObjective = NextToken(command, index);
                    if (otherTarget.empty() || !SafeToken(otherObjective))
                    {
                        AddWarning(warnings, where + ": incomplete score comparison.");
                        return false;
                    }
                    condition.op = op;
                    condition.otherObjective = otherObjective;
                }
                conditions.push_back(std::move(condition));
                continue;
            }
            AddWarning(warnings, where + ": unsupported execute clause `" + clause + "`.");
            return false;
        }
    }

    bool SkippedDirectory(const std::string& name)
    {
        if (name.empty() || name[0] == '.') return true;
        return name == "build" || name == "run" || name == "bin" || name == "out" || name == "node_modules" || name == "cmake-build";
    }

    std::string ReadText(const std::filesystem::path& path, size_t limit, std::string& error)
    {
        std::ifstream input(path, std::ios::binary);
        if (!input)
        {
            error = "Could not open " + path.filename().string() + ".";
            return {};
        }
        std::string contents((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        if (contents.size() > limit)
        {
            error = path.filename().string() + " exceeds the preview size limit.";
            return {};
        }
        return contents;
    }

    bool SplitId(const std::string& id, std::string& nameSpace, std::string& relative)
    {
        const auto colon = id.find(':');
        if (colon == std::string::npos || colon == 0 || colon + 1 >= id.size() || id.find(':', colon + 1) != std::string::npos) return false;
        nameSpace = id.substr(0, colon);
        relative = id.substr(colon + 1);
        if (!SafeToken(nameSpace) || relative.empty() || relative.front() == '/' || relative.back() == '/' || relative.find("//") != std::string::npos || relative.find("..") != std::string::npos)
            return false;
        return std::all_of(relative.begin(), relative.end(), [](unsigned char c) {
            return std::islower(c) || std::isdigit(c) || c == '_' || c == '-' || c == '.' || c == '/';
        });
    }

    std::filesystem::path AppendRelative(const std::filesystem::path& root, const std::string& relative, const char* extension)
    {
        std::filesystem::path result = root;
        size_t start = 0;
        while (start < relative.size())
        {
            const auto slash = relative.find('/', start);
            const std::string part = relative.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
            if (part.empty() || part == "." || part == "..") return {};
            result /= part;
            if (slash == std::string::npos) break;
            start = slash + 1;
        }
        result.replace_extension(extension);
        return result;
    }

    std::filesystem::path ExistingFile(const std::filesystem::path& dataRoot, const std::string& nameSpace, const std::string& relative,
                                      const char* firstFolder, const char* secondFolder, const char* extension)
    {
        const std::filesystem::path modern = AppendRelative(dataRoot / nameSpace / firstFolder, relative, extension);
        std::error_code error;
        if (!modern.empty() && std::filesystem::is_regular_file(modern, error)) return modern;
        const std::filesystem::path legacy = AppendRelative(dataRoot / nameSpace / secondFolder, relative, extension);
        if (!legacy.empty() && std::filesystem::is_regular_file(legacy, error)) return legacy;
        return {};
    }

    void ResolveLoadEntry(const std::filesystem::path& dataRoot, const std::string& id, bool required, int depth,
                          std::unordered_set<std::string>& seen, std::vector<std::pair<std::string, std::filesystem::path>>& functions,
                          std::vector<std::string>& warnings)
    {
        if (depth > 8 || id.empty()) return;
        if (!seen.insert(id).second)
        {
            AddWarning(warnings, "Datapack reference cycle at " + id + ".");
            return;
        }
        std::string nameSpace;
        std::string relative;
        const bool tag = id.front() == '#';
        if (!SplitId(tag ? id.substr(1) : id, nameSpace, relative))
        {
            AddWarning(warnings, "Skipped invalid datapack id " + id + ".");
            return;
        }
        if (tag)
        {
            const std::filesystem::path file = ExistingFile(dataRoot, nameSpace, relative, "tags/function", "tags/functions", ".json");
            if (file.empty())
            {
                if (required) AddWarning(warnings, "Missing function tag " + id + ".");
                return;
            }
            std::string error;
            const std::string text = ReadText(file, kMaxFunctionBytes, error);
            if (!error.empty())
            {
                AddWarning(warnings, error);
                return;
            }
            try
            {
                const JsonValue json = ParseJson(text);
                const JsonValue* values = json.Find("values");
                if (!values || !values->AsArray())
                {
                    AddWarning(warnings, id + " has no values array.");
                    return;
                }
                for (const JsonValue& entry : *values->AsArray())
                {
                    if (const auto* string = std::get_if<std::string>(&entry.value)) ResolveLoadEntry(dataRoot, *string, true, depth + 1, seen, functions, warnings);
                    else if (const auto* object = entry.AsObject())
                    {
                        const JsonValue* nested = entry.Find("id");
                        const std::string nestedId = nested ? nested->StringOr() : std::string{};
                        const bool nestedRequired = entry.Find("required") ? entry.Find("required")->BoolOr(true) : true;
                        if (nestedId.empty()) AddWarning(warnings, id + " contains a value without an id.");
                        else ResolveLoadEntry(dataRoot, nestedId, nestedRequired, depth + 1, seen, functions, warnings);
                    }
                }
            }
            catch (const std::exception&)
            {
                AddWarning(warnings, "Could not read function tag " + id + ".");
            }
            return;
        }

        const std::filesystem::path file = ExistingFile(dataRoot, nameSpace, relative, "function", "functions", ".mcfunction");
        if (file.empty())
        {
            if (required) AddWarning(warnings, "Missing function " + id + ".");
            return;
        }
        functions.emplace_back(id, file);
    }

    void CollectDataRoots(const std::filesystem::path& directory, int depth, std::vector<std::filesystem::path>& dataRoots, std::vector<std::filesystem::path>& procedures, std::vector<std::string>& warnings)
    {
        if (depth > kMaxDepth) return;
        std::error_code status;
        const std::string directoryName = directory.filename().string();
        if ((directoryName == "resources" && std::filesystem::is_directory(directory / "data", status)) ||
            (std::filesystem::is_regular_file(directory / "pack.mcmeta", status) && std::filesystem::is_directory(directory / "data", status)))
            dataRoots.push_back(directory / "data");
        std::error_code error;
        const std::filesystem::directory_iterator end;
        std::filesystem::directory_iterator children(directory, std::filesystem::directory_options::skip_permission_denied, error);
        if (error) return;
        for (; children != end; children.increment(error))
        {
            if (error) return;
            std::error_code status;
            if (children->is_regular_file(status))
            {
                if (children->path().extension() == ".acproc") procedures.push_back(children->path());
                continue;
            }
            if (!children->is_directory(status)) continue;
            const std::string name = children->path().filename().string();
            if (SkippedDirectory(name)) continue;
            if ((name == "resources" && std::filesystem::is_directory(children->path() / "data", status)) ||
                (std::filesystem::is_regular_file(children->path() / "pack.mcmeta", status) && std::filesystem::is_directory(children->path() / "data", status)))
                dataRoots.push_back(children->path() / "data");
            if (dataRoots.size() < 32 && procedures.size() < 200) CollectDataRoots(children->path(), depth + 1, dataRoots, procedures, warnings);
            else if (warnings.empty()) AddWarning(warnings, "The project scan stopped after the preview file limit.");
        }
    }
}

PreviewFunctionResult ApplyMinecraftFunctionText(PreviewWorld& world, const std::string& text, const std::string& sourceName)
{
    PreviewFunctionResult result;
    std::istringstream lines(text);
    std::string line;
    int number = 0;
    while (std::getline(lines, line))
    {
        ++number;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string trimmed = Trim(line);
        if (trimmed.empty() || trimmed.front() == '#') continue;
        const std::string where = sourceName + ":" + std::to_string(number);
        if (ApplyCommandLine(world, trimmed, where, result.warnings)) ++result.commandsRun;
    }
    return result;
}

PreviewProjectResult ApplyPreviewProject(PreviewWorld& world, const std::filesystem::path& projectRoot, const BlockWorkspace* editor, const std::filesystem::path& editorPath)
{
    PreviewProjectResult result;
    std::vector<std::filesystem::path> dataRoots;
    std::vector<std::filesystem::path> procedures;
    if (!projectRoot.empty())
    {
        std::error_code error;
        if (!std::filesystem::is_directory(projectRoot, error)) AddWarning(result.warnings, "The project folder could not be read.");
        else CollectDataRoots(projectRoot, 0, dataRoots, procedures, result.warnings);
    }
    std::sort(dataRoots.begin(), dataRoots.end());
    dataRoots.erase(std::unique(dataRoots.begin(), dataRoots.end()), dataRoots.end());
    std::sort(procedures.begin(), procedures.end());
    procedures.erase(std::unique(procedures.begin(), procedures.end()), procedures.end());

    for (const std::filesystem::path& dataRoot : dataRoots)
    {
        std::unordered_set<std::string> seen;
        std::vector<std::pair<std::string, std::filesystem::path>> functions;
        ResolveLoadEntry(dataRoot, "#minecraft:load", false, 0, seen, functions, result.warnings);
        for (const auto& function : functions)
        {
            std::string error;
            const std::string text = ReadText(function.second, kMaxFunctionBytes, error);
            if (!error.empty())
            {
                AddWarning(result.warnings, error);
                continue;
            }
            const PreviewFunctionResult applied = ApplyMinecraftFunctionText(world, text, function.first);
            result.commandsRun += applied.commandsRun;
            for (const std::string& warning : applied.warnings) AddWarning(result.warnings, warning);
            ++result.functionsRun;
        }
    }

    for (const std::filesystem::path& procedure : procedures)
    {
        std::error_code same;
        if (!editorPath.empty() && std::filesystem::equivalent(procedure, editorPath, same) && !same) continue;
        try
        {
            const BlockWorkspace workspace = BlockWorkspace::Load(procedure);
            const PreviewProcedureResult applied = ApplyPreviewEvent(world, workspace, "event.server_start");
            for (const std::string& warning : applied.warnings) AddWarning(result.warnings, procedure.filename().string() + ": " + warning);
            if (applied.hatsRun > 0) ++result.proceduresRun;
        }
        catch (const std::exception& error)
        {
            AddWarning(result.warnings, procedure.filename().string() + ": " + error.what());
        }
    }

    if (editor)
    {
        const PreviewProcedureResult applied = ApplyPreviewEvent(world, *editor, "event.server_start");
        for (const std::string& warning : applied.warnings) AddWarning(result.warnings, std::string("Open procedure: ") + warning);
        if (applied.hatsRun > 0) ++result.proceduresRun;
    }

    if (projectRoot.empty() && result.proceduresRun == 0)
        result.summary = "No project is open. The preview is a flat world until a project or a server start procedure is loaded.";
    else if (result.functionsRun == 0 && result.proceduresRun == 0)
        result.summary = "No datapack load functions or server start procedures were found.";
    else
    {
        result.summary = "Loaded " + std::to_string(result.functionsRun) + (result.functionsRun == 1 ? " load function" : " load functions")
            + " and " + std::to_string(result.proceduresRun) + (result.proceduresRun == 1 ? " procedure." : " procedures.");
        if (!result.warnings.empty()) result.summary += " " + result.warnings.front();
    }
    return result;
}

PreviewProcedureResult ApplyProjectEvent(PreviewWorld& world, const std::filesystem::path& projectRoot, const BlockWorkspace* editor,
                                         const std::filesystem::path& editorPath, const std::string& eventType, const std::string& action)
{
    PreviewProcedureResult result;
    std::vector<std::filesystem::path> dataRoots;
    std::vector<std::filesystem::path> procedures;
    std::vector<std::string> scanWarnings;
    if (!projectRoot.empty())
    {
        std::error_code error;
        if (std::filesystem::is_directory(projectRoot, error)) CollectDataRoots(projectRoot, 0, dataRoots, procedures, scanWarnings);
    }
    std::sort(procedures.begin(), procedures.end());
    procedures.erase(std::unique(procedures.begin(), procedures.end()), procedures.end());
    for (const std::filesystem::path& procedure : procedures)
    {
        std::error_code same;
        if (!editorPath.empty() && std::filesystem::equivalent(procedure, editorPath, same) && !same) continue;
        try
        {
            const BlockWorkspace workspace = BlockWorkspace::Load(procedure);
            const PreviewProcedureResult applied = ApplyPreviewEvent(world, workspace, eventType, action);
            result.hatsRun += applied.hatsRun;
            for (const std::string& warning : applied.warnings) result.warnings.push_back(procedure.filename().string() + ": " + warning);
        }
        catch (const std::exception& error)
        {
            result.warnings.push_back(procedure.filename().string() + ": " + error.what());
        }
    }
    if (editor)
    {
        const PreviewProcedureResult applied = ApplyPreviewEvent(world, *editor, eventType, action);
        result.hatsRun += applied.hatsRun;
        for (const std::string& warning : applied.warnings) result.warnings.push_back(std::string("Open procedure: ") + warning);
    }
    return result;
}

bool IsAbsensCraftWorld(const std::filesystem::path& root)
{
    std::error_code error;
    return std::filesystem::is_regular_file(root / "game.json", error) && std::filesystem::is_directory(root / "procedures", error);
}

std::filesystem::path BundledGhostPunkRoot()
{
#ifdef ABSENSCRAFT_GHOSTPUNK_ROOT
    return std::filesystem::path(ABSENSCRAFT_GHOSTPUNK_ROOT);
#else
    return {};
#endif
}
}
