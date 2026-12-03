#pragma once

#include "block_workspace.h"
#include "world_preview.h"

#include <string>
#include <vector>

namespace absenscraft
{
    struct PreviewProcedureResult
    {
        int hatsRun = 0;
        std::vector<std::string> warnings;
    };

    // Runs every matching hat in workspace order. event.server_start matches that
    // hat. event.action matches hats whose action field equals action.
    // Repeat runs its body. Wait warns and continues. Block placement, movement,
    // saved places, and sanity rules run in the preview.
    PreviewProcedureResult ApplyPreviewEvent(PreviewWorld& world, const BlockWorkspace& workspace, const std::string& eventType, const std::string& action = {});
}
