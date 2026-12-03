#include "voxel_d3d11_renderer.h"

#include "preview_camera.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_map>

namespace absenscraft
{
namespace
{
    struct Vec3 { float x, y, z; };
    Vec3 Add(Vec3 a, Vec3 b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
    Vec3 Sub(Vec3 a, Vec3 b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
    Vec3 Scale(Vec3 a, float scale) { return {a.x*scale,a.y*scale,a.z*scale}; }
    float Dot(Vec3 a, Vec3 b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
    Vec3 Cross(Vec3 a, Vec3 b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
    Vec3 Normalize(Vec3 a)
    {
        const float length=std::sqrt(Dot(a,a));
        return length>1e-6f?Scale(a,1.0f/length):Vec3{0,0,1};
    }

    struct Matrix4 { float m[16]{}; };

    Matrix4 Multiply(const Matrix4& a, const Matrix4& b)
    {
        Matrix4 result{};
        for(int row=0;row<4;++row)
            for(int column=0;column<4;++column)
                for(int k=0;k<4;++k)
                    result.m[row*4+column]+=a.m[row*4+k]*b.m[k*4+column];
        return result;
    }

    Matrix4 LookAtRightHanded(Vec3 eye, Vec3 target, Vec3 up)
    {
        const Vec3 z=Normalize(Sub(eye,target));
        const Vec3 x=Normalize(Cross(up,z));
        const Vec3 y=Cross(z,x);
        Matrix4 result{};
        result.m[0]=x.x; result.m[1]=y.x; result.m[2]=z.x;
        result.m[4]=x.y; result.m[5]=y.y; result.m[6]=z.y;
        result.m[8]=x.z; result.m[9]=y.z; result.m[10]=z.z;
        result.m[12]=-Dot(x,eye); result.m[13]=-Dot(y,eye); result.m[14]=-Dot(z,eye); result.m[15]=1.0f;
        return result;
    }

    Matrix4 PerspectiveRightHanded(float fov, float aspect, float nearPlane, float farPlane)
    {
        const float yScale=1.0f/std::tan(fov*0.5f);
        const float xScale=yScale/aspect;
        Matrix4 result{};
        result.m[0]=xScale; result.m[5]=yScale;
        result.m[10]=farPlane/(nearPlane-farPlane); result.m[11]=-1.0f;
        result.m[14]=(nearPlane*farPlane)/(nearPlane-farPlane);
        return result;
    }

    constexpr char ShaderSource[] = R"(
cbuffer SceneConstants : register(b0) { row_major float4x4 ViewProjection; float4 EyeFog; float4 Fog; };
struct VSInput { float3 Position : POSITION; float3 Normal : NORMAL; float4 Color : COLOR0; };
struct VSOutput { float4 Position : SV_POSITION; float3 Normal : NORMAL; float4 Color : COLOR0; float3 World : TEXCOORD0; };
VSOutput VSMain(VSInput input)
{
    VSOutput output;
    output.Position = mul(float4(input.Position, 1.0), ViewProjection);
    output.Normal = input.Normal;
    output.Color = input.Color;
    output.World = input.Position;
    return output;
}
float4 PSMain(VSOutput input) : SV_TARGET
{
    float3 lightDirection = normalize(float3(-0.45, 0.82, -0.36));
    float lighting = 0.32 + 0.68 * saturate(dot(normalize(input.Normal), lightDirection));
    float fogAmount = saturate((distance(input.World, EyeFog.xyz) - EyeFog.w) / max(Fog.w - EyeFog.w, 0.001));
    return float4(lerp(input.Color.rgb * lighting, Fog.rgb, fogAmount), input.Color.a);
}
)";

    bool CompileShader(const char* entry, const char* target, Microsoft::WRL::ComPtr<ID3DBlob>& bytecode)
    {
        Microsoft::WRL::ComPtr<ID3DBlob> errors;
        const HRESULT result = D3DCompile(ShaderSource, sizeof(ShaderSource) - 1, "AbsensCraftVoxelShader",
            nullptr, nullptr, entry, target, D3DCOMPILE_ENABLE_STRICTNESS, 0, &bytecode, &errors);
        return SUCCEEDED(result);
    }

    UINT GrowCapacity(size_t required)
    {
        size_t capacity = 1024;
        while (capacity < required && capacity <= static_cast<size_t>(std::numeric_limits<UINT>::max()) / 2) capacity *= 2;
        if (required > static_cast<size_t>(std::numeric_limits<UINT>::max())) return 0;
        return static_cast<UINT>(std::max(capacity, required));
    }
}

bool VoxelD3D11Renderer::Initialize(ID3D11Device* device)
{
    if (!device) return false;
    if (device_.Get() == device && vertexShader_ && pixelShader_) return true;
    device_ = device;

    Microsoft::WRL::ComPtr<ID3DBlob> vertexBytecode, pixelBytecode;
    if (!CompileShader("VSMain", "vs_4_0", vertexBytecode) || !CompileShader("PSMain", "ps_4_0", pixelBytecode)) return false;
    if (FAILED(device->CreateVertexShader(vertexBytecode->GetBufferPointer(), vertexBytecode->GetBufferSize(), nullptr, &vertexShader_)) ||
        FAILED(device->CreatePixelShader(pixelBytecode->GetBufferPointer(), pixelBytecode->GetBufferSize(), nullptr, &pixelShader_))) return false;

    const D3D11_INPUT_ELEMENT_DESC elements[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, static_cast<UINT>(offsetof(GpuVertex, position)), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, static_cast<UINT>(offsetof(GpuVertex, normal)), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, static_cast<UINT>(offsetof(GpuVertex, color)), D3D11_INPUT_PER_VERTEX_DATA, 0}
    };
    if (FAILED(device->CreateInputLayout(elements, static_cast<UINT>(std::size(elements)), vertexBytecode->GetBufferPointer(), vertexBytecode->GetBufferSize(), &inputLayout_))) return false;

    D3D11_BUFFER_DESC buffer{};
    buffer.ByteWidth = sizeof(Constants);
    buffer.Usage = D3D11_USAGE_DYNAMIC;
    buffer.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    buffer.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device->CreateBuffer(&buffer, nullptr, &constants_))) return false;

    D3D11_RASTERIZER_DESC rasterizer{};
    rasterizer.FillMode = D3D11_FILL_SOLID;
    rasterizer.CullMode = D3D11_CULL_NONE;
    rasterizer.DepthClipEnable = TRUE;
    if (FAILED(device->CreateRasterizerState(&rasterizer, &rasterizer_))) return false;

    D3D11_DEPTH_STENCIL_DESC depth{};
    depth.DepthEnable = TRUE;
    depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    depth.DepthFunc = D3D11_COMPARISON_LESS;
    if (FAILED(device->CreateDepthStencilState(&depth, &depthState_))) return false;
    return true;
}

bool VoxelD3D11Renderer::ResizeTarget(ID3D11Device* device, UINT width, UINT height)
{
    if (width == width_ && height == height_ && colorTarget_ && depthView_) return true;
    colorView_.Reset(); colorTarget_.Reset(); colorTexture_.Reset(); depthView_.Reset(); depthTexture_.Reset();
    D3D11_TEXTURE2D_DESC color{};
    color.Width = width; color.Height = height; color.MipLevels = 1; color.ArraySize = 1;
    color.Format = DXGI_FORMAT_R8G8B8A8_UNORM; color.SampleDesc.Count = 1;
    color.Usage = D3D11_USAGE_DEFAULT; color.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(device->CreateTexture2D(&color, nullptr, &colorTexture_)) ||
        FAILED(device->CreateRenderTargetView(colorTexture_.Get(), nullptr, &colorTarget_)) ||
        FAILED(device->CreateShaderResourceView(colorTexture_.Get(), nullptr, &colorView_))) return false;

    D3D11_TEXTURE2D_DESC depth{};
    depth.Width = width; depth.Height = height; depth.MipLevels = 1; depth.ArraySize = 1;
    depth.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; depth.SampleDesc.Count = 1;
    depth.Usage = D3D11_USAGE_DEFAULT; depth.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    if (FAILED(device->CreateTexture2D(&depth, nullptr, &depthTexture_)) ||
        FAILED(device->CreateDepthStencilView(depthTexture_.Get(), nullptr, &depthView_))) return false;
    width_ = width; height_ = height;
    return true;
}

bool VoxelD3D11Renderer::DrawMeshes(ID3D11Device* device, ID3D11DeviceContext* context,
    const std::vector<VoxelChunkMesh>& meshes, const EngineBlockCatalog& blocks,
    const float viewProjection[16], float clearR, float clearG, float clearB,
    float pixelWidth, float pixelHeight,
    float eyeX, float eyeY, float eyeZ, float fogStart, float fogEnd)
{
    if (!device || !context || pixelWidth < 2.0f || pixelHeight < 2.0f || !Initialize(device)) return false;
    const UINT width = static_cast<UINT>(std::clamp(pixelWidth, 2.0f, 8192.0f));
    const UINT height = static_cast<UINT>(std::clamp(pixelHeight, 2.0f, 8192.0f));
    if (!ResizeTarget(device, width, height)) return false;

    std::vector<GpuVertex> vertices;
    std::vector<uint32_t> indices;
    std::unordered_map<BlockId,uint32_t> materialColors;
    materialColors.reserve(blocks.Definitions().size());
    for(const EngineBlockDefinition& definition:blocks.Definitions()) materialColors.emplace(definition.id,definition.rgba);
    for (const VoxelChunkMesh& mesh : meshes)
    {
        if (mesh.vertices.empty() || mesh.indices.empty()) continue;
        if (vertices.size() + mesh.vertices.size() > std::numeric_limits<uint32_t>::max() ||
            indices.size() + mesh.indices.size() > std::numeric_limits<uint32_t>::max()) return false;
        const uint32_t baseVertex = static_cast<uint32_t>(vertices.size());
        const float chunkX = static_cast<float>(static_cast<int64_t>(mesh.chunk.x) * VoxelWorld::ChunkSize);
        const float chunkY = static_cast<float>(static_cast<int64_t>(mesh.chunk.y) * VoxelWorld::ChunkSize);
        const float chunkZ = static_cast<float>(static_cast<int64_t>(mesh.chunk.z) * VoxelWorld::ChunkSize);
        for (const VoxelMeshVertex& vertex : mesh.vertices)
        {
            const auto material=materialColors.find(vertex.material);
            const uint32_t rgba=material==materialColors.end()?0x8a929dff:material->second;
            vertices.push_back({
                {chunkX + vertex.x, chunkY + vertex.y, chunkZ + vertex.z},
                {vertex.nx, vertex.ny, vertex.nz},
                {static_cast<float>((rgba >> 24) & 0xff) / 255.0f, static_cast<float>((rgba >> 16) & 0xff) / 255.0f,
                 static_cast<float>((rgba >> 8) & 0xff) / 255.0f, 1.0f}
            });
        }
        for (uint32_t index : mesh.indices) indices.push_back(baseVertex + index);
    }

    const UINT vertexBytes = GrowCapacity(vertices.size() * sizeof(GpuVertex));
    const UINT indexBytes = GrowCapacity(indices.size() * sizeof(uint32_t));
    if(vertexBytes==0||indexBytes==0) return false;
    if (vertexBytes > vertexCapacity_)
    {
        vertexBuffer_.Reset();
        D3D11_BUFFER_DESC desc{}; desc.ByteWidth = vertexBytes; desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = D3D11_BIND_VERTEX_BUFFER; desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(device->CreateBuffer(&desc, nullptr, &vertexBuffer_))) return false;
        vertexCapacity_ = vertexBytes;
    }
    if (indexBytes > indexCapacity_)
    {
        indexBuffer_.Reset();
        D3D11_BUFFER_DESC desc{}; desc.ByteWidth = indexBytes; desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = D3D11_BIND_INDEX_BUFFER; desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(device->CreateBuffer(&desc, nullptr, &indexBuffer_))) return false;
        indexCapacity_ = indexBytes;
    }
    if (!vertices.empty())
    {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context->Map(vertexBuffer_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
        std::memcpy(mapped.pData, vertices.data(), vertices.size() * sizeof(GpuVertex));
        context->Unmap(vertexBuffer_.Get(), 0);
        if (FAILED(context->Map(indexBuffer_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
        std::memcpy(mapped.pData, indices.data(), indices.size() * sizeof(uint32_t));
        context->Unmap(indexBuffer_.Get(), 0);
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(constants_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
    Constants constantsData{};
    std::memcpy(constantsData.viewProjection, viewProjection, sizeof(float) * 16);
    constantsData.eyeFog[0] = eyeX; constantsData.eyeFog[1] = eyeY; constantsData.eyeFog[2] = eyeZ; constantsData.eyeFog[3] = fogStart;
    constantsData.fog[0] = clearR; constantsData.fog[1] = clearG; constantsData.fog[2] = clearB; constantsData.fog[3] = fogEnd;
    std::memcpy(mapped.pData, &constantsData, sizeof(Constants));
    context->Unmap(constants_.Get(), 0);

    ID3D11RenderTargetView* targetView = colorTarget_.Get();
    context->OMSetRenderTargets(1, &targetView, depthView_.Get());
    const float clear[4] = {clearR, clearG, clearB, 1.0f};
    context->ClearRenderTargetView(colorTarget_.Get(), clear);
    context->ClearDepthStencilView(depthView_.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
    const D3D11_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
    context->RSSetViewports(1, &viewport);
    context->RSSetState(rasterizer_.Get());
    context->OMSetDepthStencilState(depthState_.Get(), 0);
    context->IASetInputLayout(inputLayout_.Get());
    const UINT stride = sizeof(GpuVertex), offset = 0;
    ID3D11Buffer* vertexBuffer = vertexBuffer_.Get();
    context->IASetVertexBuffers(0, 1, &vertexBuffer, &stride, &offset);
    context->IASetIndexBuffer(indexBuffer_.Get(), DXGI_FORMAT_R32_UINT, 0);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(vertexShader_.Get(), nullptr, 0);
    ID3D11Buffer* constants = constants_.Get();
    context->VSSetConstantBuffers(0, 1, &constants);
    context->PSSetShader(pixelShader_.Get(), nullptr, 0);
    if (!indices.empty()) context->DrawIndexed(static_cast<UINT>(indices.size()), 0, 0);
    context->OMSetRenderTargets(0,nullptr,nullptr);
    return true;
}

bool VoxelD3D11Renderer::Render(ID3D11Device* device, ID3D11DeviceContext* context,
    const std::vector<VoxelChunkMesh>& meshes, const EngineBlockCatalog& blocks,
    WorldPosition origin, int32_t sizeX, int32_t sizeY, int32_t sizeZ, float yaw, float pitch, float zoom,
    float panX, float panY, float pixelWidth, float pixelHeight)
{
    if (pixelWidth < 2.0f || pixelHeight < 2.0f) return false;
    const float height = std::clamp(pixelHeight, 2.0f, 8192.0f);
    const float width = std::clamp(pixelWidth, 2.0f, 8192.0f);
    const float centerX = static_cast<float>(origin.x) + static_cast<float>(sizeX) * 0.5f;
    const float centerY = static_cast<float>(origin.y) + static_cast<float>(sizeY) * 0.5f;
    const float centerZ = static_cast<float>(origin.z) + static_cast<float>(sizeZ) * 0.5f;
    const Vec3 target{centerX,centerY,centerZ};
    const float cp = std::cos(pitch), sp = std::sin(pitch);
    const Vec3 outward=Normalize({std::sin(yaw)*cp,sp,std::cos(yaw)*cp});
    const float radius = static_cast<float>(std::max({sizeX, sizeY, sizeZ, 1})) * 2.7f / std::max(0.08f, zoom);
    const float focal = static_cast<float>(height) * 0.90f;
    const Vec3 right=Normalize({std::cos(yaw),0.0f,-std::sin(yaw)});
    const Vec3 up=Normalize({-std::sin(yaw)*sp,cp,-std::cos(yaw)*sp});
    const Vec3 pan=Add(Scale(right,-panX*radius/focal),Scale(up,panY*radius/focal));
    const Vec3 eye=Add(Add(target,Scale(outward,radius)),pan);
    const Vec3 shiftedTarget=Add(target,pan);
    const float fov = 2.0f * std::atan2(height * 0.5f, focal);
    const Matrix4 viewProjection=Multiply(LookAtRightHanded(eye,shiftedTarget,up),
        PerspectiveRightHanded(fov,width/height,0.05f,std::max(10000.0f,radius*20.0f)));
    return DrawMeshes(device, context, meshes, blocks, viewProjection.m, 0.055f, 0.071f, 0.090f, pixelWidth, pixelHeight,
        eye.x, eye.y, eye.z, 1.0e9f, 2.0e9f);
}

bool VoxelD3D11Renderer::RenderFromEye(ID3D11Device* device, ID3D11DeviceContext* context,
    const std::vector<VoxelChunkMesh>& meshes, const EngineBlockCatalog& blocks,
    float eyeX, float eyeY, float eyeZ, float yaw, float pitch,
    float pixelWidth, float pixelHeight, float clearR, float clearG, float clearB)
{
    if (pixelWidth < 2.0f || pixelHeight < 2.0f) return false;
    const PreviewLook look = PreviewLookFromEye(eyeX, eyeY, eyeZ, yaw, pitch);
    const float width = std::clamp(pixelWidth, 2.0f, 8192.0f);
    const float height = std::clamp(pixelHeight, 2.0f, 8192.0f);
    constexpr float kFov = 70.0f * 3.14159265f / 180.0f;
    const Matrix4 viewProjection = Multiply(
        LookAtRightHanded({look.eyeX, look.eyeY, look.eyeZ}, {look.targetX, look.targetY, look.targetZ}, {look.upX, look.upY, look.upZ}),
        PerspectiveRightHanded(kFov, width / height, 0.05f, 4000.0f));
    return DrawMeshes(device, context, meshes, blocks, viewProjection.m, clearR, clearG, clearB, pixelWidth, pixelHeight,
        look.eyeX, look.eyeY, look.eyeZ, 96.0f, 192.0f);
}
}
