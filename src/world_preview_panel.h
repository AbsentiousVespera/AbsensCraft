#pragma once

#include "block_workspace.h"
#include "voxel_d3d11_renderer.h"
#include "world_preview.h"

#include <filesystem>
#include <string>
#include <vector>

struct ID3D11Device;
struct ID3D11DeviceContext;

namespace absenscraft
{
    struct WorldPreviewPanelState
    {
        PreviewWorld world;
        bool lookCaptured = false;
        VoxelD3D11Renderer renderer;
        std::string message = "Click the world to look around. Esc releases the mouse.";
        std::filesystem::path boundProject;
        std::filesystem::path boundProcedure;
        bool projectApplied = false;
        std::vector<std::string> loadWarnings;
    };

    void DrawWorldPreview(WorldPreviewPanelState& state, const std::filesystem::path& projectRoot,
                          const BlockWorkspace& procedures, const std::filesystem::path& procedurePath, bool& open,
                          ID3D11Device* device, ID3D11DeviceContext* context);
}
