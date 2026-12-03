#pragma once

#include "imgui.h"
#include "voxel_d3d11_renderer.h"
#include "engine_scene.h"
#include "engine_runtime.h"
#include "voxel_model.h"

#include <string>
#include <vector>

namespace absenscraft
{
    struct VoxelViewportState
    {
        float yaw = 0.12f;
        float pitch = 0.30f;
        float zoom = 1.45f;
        ImVec2 pan = ImVec2(0, 0);
        bool showGrid = true;
        bool hasSelection = false;
        VoxelCoord selected{0, 0, 0};
        VoxelCoord placement{0, 0, 0};
        int placementInput[3]{0,0,0};
        bool hasPlacement = false;
        uint16_t activeMaterial = 1;
        uint64_t cachedRevision = UINT64_MAX;
        bool cachedTruncated = false;
        std::vector<VoxelValue> cachedVoxels;
        EngineScene runtimeScene{"Voxel Editor Scene"};
        EngineRuntime runtime;
        bool playgroundSystemRegistered = false;
        std::vector<VoxelChunkMesh> cachedMeshes;
        std::vector<VoxelChunkMesh> runtimeMeshes;
        WorldPosition runtimeOrigin{};
        int32_t runtimeSizeX = 1, runtimeSizeY = 1, runtimeSizeZ = 1;
        VoxelD3D11Renderer renderer;
    };

    void DrawVoxelViewport(VoxelModel& model, VoxelViewportState& state, bool& open, bool& dirty, std::string& status,
                           ID3D11Device* device, ID3D11DeviceContext* context);
}
