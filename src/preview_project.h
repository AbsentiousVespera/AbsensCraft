#pragma once

#include "block_workspace.h"
#include "preview_procedure.h"
#include "world_preview.h"

#include <filesystem>
#include <string>
#include <vector>

namespace absenscraft
{
    struct PreviewProjectResult
    {
        int functionsRun = 0;
        int proceduresRun = 0;
        int commandsRun = 0;
        std::vector<std::string> warnings;
        std::string summary;
    };

    struct PreviewFunctionResult
    {
        int commandsRun = 0;
        std::vector<std::string> warnings;
    };

    // Applies the command subset the procedure exporter emits: time, weather,
    // tellraw, give, scoreboard set, and execute-as with score conditions.
    PreviewFunctionResult ApplyMinecraftFunctionText(PreviewWorld& world, const std::string& text, const std::string& sourceName);

    // Resets nothing by itself. Reads datapack #minecraft:load functions and
    // .acproc server-start graphs under projectRoot, skipping build output.
    // An editor workspace replaces the .acproc file it was loaded from.
    PreviewProjectResult ApplyPreviewProject(PreviewWorld& world, const std::filesystem::path& projectRoot,
                                             const BlockWorkspace* editor = nullptr,
                                             const std::filesystem::path& editorPath = {});

    // Runs one event across every project procedure. The open editor replaces the
    // file it was loaded from. event.action matches the action field.
    PreviewProcedureResult ApplyProjectEvent(PreviewWorld& world, const std::filesystem::path& projectRoot,
                                             const BlockWorkspace* editor, const std::filesystem::path& editorPath,
                                             const std::string& eventType, const std::string& action = {});

    bool IsAbsensCraftWorld(const std::filesystem::path& root);
    std::filesystem::path BundledGhostPunkRoot();
}
