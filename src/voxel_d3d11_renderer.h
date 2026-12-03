#pragma once

#include "engine_block_catalog.h"
#include "voxel_engine.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <vector>

namespace absenscraft
{
    class VoxelD3D11Renderer
    {
    public:
        bool Render(ID3D11Device* device, ID3D11DeviceContext* context,
                    const std::vector<VoxelChunkMesh>& meshes,
                    const EngineBlockCatalog& blocks,
                    WorldPosition origin, int32_t sizeX, int32_t sizeY, int32_t sizeZ,
                    float yaw, float pitch, float zoom, float panX, float panY,
                    float pixelWidth, float pixelHeight);
        // Eye, yaw, and pitch use PreviewLookFromEye. This path does not rebuild that frame.
        bool RenderFromEye(ID3D11Device* device, ID3D11DeviceContext* context,
                           const std::vector<VoxelChunkMesh>& meshes,
                           const EngineBlockCatalog& blocks,
                           float eyeX, float eyeY, float eyeZ, float yaw, float pitch,
                           float pixelWidth, float pixelHeight,
                           float clearR, float clearG, float clearB);

        ID3D11ShaderResourceView* Texture() const { return colorView_.Get(); }

    private:
        struct GpuVertex
        {
            float position[3];
            float normal[3];
            float color[4];
        };
        struct Constants
        {
            float viewProjection[16];
            float eyeFog[4];
            float fog[4];
        };

        bool Initialize(ID3D11Device* device);
        bool ResizeTarget(ID3D11Device* device, UINT width, UINT height);
        bool DrawMeshes(ID3D11Device* device, ID3D11DeviceContext* context,
                        const std::vector<VoxelChunkMesh>& meshes, const EngineBlockCatalog& blocks,
                        const float viewProjection[16], float clearR, float clearG, float clearB,
                        float pixelWidth, float pixelHeight,
                        float eyeX, float eyeY, float eyeZ, float fogStart, float fogEnd);

        Microsoft::WRL::ComPtr<ID3D11Device> device_;
        Microsoft::WRL::ComPtr<ID3D11VertexShader> vertexShader_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader> pixelShader_;
        Microsoft::WRL::ComPtr<ID3D11InputLayout> inputLayout_;
        Microsoft::WRL::ComPtr<ID3D11Buffer> constants_;
        Microsoft::WRL::ComPtr<ID3D11Buffer> vertexBuffer_;
        Microsoft::WRL::ComPtr<ID3D11Buffer> indexBuffer_;
        Microsoft::WRL::ComPtr<ID3D11RasterizerState> rasterizer_;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depthState_;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> colorTexture_;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> colorTarget_;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> colorView_;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> depthTexture_;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilView> depthView_;
        UINT width_ = 0;
        UINT height_ = 0;
        size_t vertexCapacity_ = 0;
        size_t indexCapacity_ = 0;
    };
}
