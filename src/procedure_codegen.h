#pragma once

#include "block_workspace.h"

#include <string>
#include <vector>

namespace absenscraft
{
    struct ProcedureCompileResult
    {
        std::string output;
        std::vector<std::string> warnings;
        std::vector<std::string> errors;
        bool Succeeded() const { return errors.empty() && !output.empty(); }
    };

    struct DatapackFile
    {
        std::string path;    // relative to the datapack's data/ folder, forward slashes
        std::string content;
    };

    struct ProcedureDatapackResult
    {
        std::vector<DatapackFile> files;
        std::vector<std::string> warnings;
        std::vector<std::string> errors;
        bool Succeeded() const { return errors.empty() && !files.empty(); }
    };

    // Compiles the procedure into datapack functions with real hooks:
    //   event.server_start -> <ns>:server_start, run from minecraft:load
    //   event.player_join  -> <ns>:player_join, run from minecraft:tick (first join, and every rejoin)
    //   event.action NAME  -> <ns>:action_<name>, callable with action.run_event
    //   unconnected statements -> <ns>:main
    ProcedureDatapackResult CompileDatapack(const BlockWorkspace& workspace, const std::string& namespaceId);

    // Compiles the supported command-oriented subset into one Minecraft .mcfunction file.
    // This does not install a datapack or register event hooks.
    ProcedureCompileResult CompileMinecraftFunction(const BlockWorkspace& workspace);
}
