#include "voxel_viewport.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace absenscraft
{
namespace
{
    class VoxelPlaygroundSystem final : public EngineSystem
    {
    public:
        explicit VoxelPlaygroundSystem(EngineInputState& input,WorldPosition spawn):input_(input),spawn_(spawn),cursor_(spawn) {}
        const char* Name() const override { return "Voxel Playground"; }
        void OnStart(EngineScene&) override { cursor_=spawn_; }
        void FixedUpdate(EngineScene& scene,double) override
        {
            Move('A',-1,0,0); Move('D',1,0,0); Move('Q',0,-1,0); Move('E',0,1,0); Move('W',0,0,-1); Move('S',0,0,1);
            if(input_.ConsumeKeyPressed(VK_SPACE_PLACE))
            {
                BlockId material=1;
                if(!scene.Blocks().Find(material)&&!scene.Blocks().Definitions().empty()) material=scene.Blocks().Definitions().front().id;
                scene.World().SetBlock(cursor_,material);
            }
            if(input_.ConsumeKeyPressed('X')) scene.World().SetBlock(cursor_,0);
        }
        WorldPosition Cursor() const { return cursor_; }
    private:
        static constexpr int VK_SPACE_PLACE=32;
        void Move(int key,int dx,int dy,int dz)
        {
            if(!input_.ConsumeKeyPressed(key)) return;
            const int64_t x=static_cast<int64_t>(cursor_.x)+dx;
            const int64_t y=static_cast<int64_t>(cursor_.y)+dy;
            const int64_t z=static_cast<int64_t>(cursor_.z)+dz;
            if(x>=INT32_MIN&&x<=INT32_MAX&&y>=INT32_MIN&&y<=INT32_MAX&&z>=INT32_MIN&&z<=INT32_MAX)
                cursor_={static_cast<int32_t>(x),static_cast<int32_t>(y),static_cast<int32_t>(z)};
        }
        EngineInputState& input_;
        WorldPosition spawn_;
        WorldPosition cursor_;
    };

    bool SameChunk(ChunkPosition a,ChunkPosition b)
    {
        return a.x==b.x&&a.y==b.y&&a.z==b.z;
    }

    void UpdateRuntimeBounds(VoxelViewportState& state)
    {
        const auto blocks=state.runtime.Scene().World().OccupiedBlocks();
        if(blocks.empty())
        {
            state.runtimeOrigin={0,0,0};
            state.runtimeSizeX=state.runtimeSizeY=state.runtimeSizeZ=1;
            return;
        }
        int64_t minimum[3]={blocks[0].position.x,blocks[0].position.y,blocks[0].position.z};
        int64_t maximum[3]={minimum[0],minimum[1],minimum[2]};
        for(const WorldBlock& block:blocks)
        {
            const int32_t p[3]={block.position.x,block.position.y,block.position.z};
            for(int axis=0;axis<3;++axis)
            {
                minimum[axis]=std::min<int64_t>(minimum[axis],p[axis]);
                maximum[axis]=std::max<int64_t>(maximum[axis],p[axis]);
            }
        }
        state.runtimeOrigin={static_cast<int32_t>(minimum[0]),static_cast<int32_t>(minimum[1]),static_cast<int32_t>(minimum[2])};
        state.runtimeSizeX=static_cast<int32_t>(std::min<int64_t>(INT32_MAX,maximum[0]-minimum[0]+1));
        state.runtimeSizeY=static_cast<int32_t>(std::min<int64_t>(INT32_MAX,maximum[1]-minimum[1]+1));
        state.runtimeSizeZ=static_cast<int32_t>(std::min<int64_t>(INT32_MAX,maximum[2]-minimum[2]+1));
    }

    struct Vec3 { float x, y, z; };
    Vec3 operator+(Vec3 a, Vec3 b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
    Vec3 operator-(Vec3 a, Vec3 b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
    Vec3 operator*(Vec3 a, float b) { return {a.x*b,a.y*b,a.z*b}; }
    float Dot(Vec3 a, Vec3 b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
    float Length(Vec3 a) { return std::sqrt(Dot(a,a)); }
    Vec3 Normalize(Vec3 a) { const float length=Length(a); return length > 1e-6f ? a*(1.0f/length) : Vec3{0,0,1}; }

    struct Camera
    {
        Vec3 target, eye, right, up, forward;
        float focal = 500.0f;
        ImVec2 center;
        ImVec2 pan;
    };
    struct Projected { ImVec2 point; float depth = 0; bool valid = false; };
    Camera MakeCamera(const VoxelModel& model, const VoxelViewportState& state, ImVec2 center, float height)
    {
        const auto& d=model.Dimensions();
        const auto& o=model.Origin();
        const Vec3 target{o.x+d.x*0.5f,o.y+d.y*0.5f,o.z+d.z*0.5f};
        const float cp=std::cos(state.pitch), sp=std::sin(state.pitch);
        const Vec3 outward{std::sin(state.yaw)*cp,sp,std::cos(state.yaw)*cp};
        const float radius=std::max({d.x,d.y,d.z,1})*2.7f/std::max(0.08f,state.zoom);
        Camera camera;
        camera.target=target;
        camera.eye=target+outward*radius;
        camera.right=Normalize({std::cos(state.yaw),0,-std::sin(state.yaw)});
        camera.up=Normalize({-std::sin(state.yaw)*sp,cp,-std::cos(state.yaw)*sp});
        camera.forward=outward*-1.0f;
        camera.center=center;
        camera.pan=state.pan;
        camera.focal=height*0.90f;
        return camera;
    }

    Projected Project(const Camera& camera, Vec3 point)
    {
        const Vec3 relative=point-camera.eye;
        const float depth=Dot(relative,camera.forward);
        if (depth<=0.05f) return {};
        const float x=Dot(relative,camera.right)*camera.focal/depth;
        const float y=Dot(relative,camera.up)*camera.focal/depth;
        return {{camera.center.x+x+camera.pan.x,camera.center.y-y+camera.pan.y},depth,true};
    }

    bool Raycast(const VoxelModel& model, const Camera& camera, ImVec2 mouse, VoxelCoord& hit, VoxelCoord& previous)
    {
        const auto& d=model.Dimensions();
        const auto& o=model.Origin();
        const float heightFocal=std::max(1.0f,camera.focal);
        const float nx=(mouse.x-camera.center.x-camera.pan.x)/heightFocal;
        const float ny=-(mouse.y-camera.center.y-camera.pan.y)/heightFocal;
        Vec3 direction=Normalize(camera.forward+camera.right*nx+camera.up*ny);

        float tEnter=0.0f, tExit=std::numeric_limits<float>::max();
        const float minBounds[3]={static_cast<float>(o.x),static_cast<float>(o.y),static_cast<float>(o.z)};
        const float maxBounds[3]={static_cast<float>(o.x+d.x),static_cast<float>(o.y+d.y),static_cast<float>(o.z+d.z)};
        const float rayOrigin[3]={camera.eye.x,camera.eye.y,camera.eye.z};
        const float rayDirection[3]={direction.x,direction.y,direction.z};
        for(int axis=0;axis<3;++axis)
        {
            if(std::abs(rayDirection[axis])<1e-8f)
            {
                if(rayOrigin[axis]<minBounds[axis]||rayOrigin[axis]>maxBounds[axis]) return false;
                continue;
            }
            float a=(minBounds[axis]-rayOrigin[axis])/rayDirection[axis];
            float b=(maxBounds[axis]-rayOrigin[axis])/rayDirection[axis];
            if(a>b) std::swap(a,b);
            tEnter=std::max(tEnter,a); tExit=std::min(tExit,b);
            if(tEnter>tExit) return false;
        }
        float t=tEnter+0.0001f;
        Vec3 start=camera.eye+direction*t;
        int cell[3]={static_cast<int>(std::floor(start.x-o.x)),static_cast<int>(std::floor(start.y-o.y)),static_cast<int>(std::floor(start.z-o.z))};
        for(int axis=0;axis<3;++axis)
            if(cell[axis]==(axis==0?d.x:axis==1?d.y:d.z) && rayDirection[axis]<0) --cell[axis];
        const int step[3]={direction.x>0?1:-1,direction.y>0?1:-1,direction.z>0?1:-1};
        float tMax[3],tDelta[3];
        const float dir[3]={direction.x,direction.y,direction.z};
        const float origin[3]={static_cast<float>(o.x),static_cast<float>(o.y),static_cast<float>(o.z)};
        for(int axis=0;axis<3;++axis)
        {
            if(std::abs(dir[axis])<1e-8f) { tMax[axis]=tDelta[axis]=std::numeric_limits<float>::max(); continue; }
            const float boundary=origin[axis]+cell[axis]+(step[axis]>0?1.0f:0.0f);
            tMax[axis]=(boundary-rayOrigin[axis])/dir[axis];
            tDelta[axis]=std::abs(1.0f/dir[axis]);
        }
        bool hasPrevious=false;
        VoxelCoord lastEmpty{};
        for(size_t iteration=0;iteration<static_cast<size_t>(d.x+d.y+d.z+4) && t<=tExit;++iteration)
        {
            if(cell[0]<0||cell[1]<0||cell[2]<0||cell[0]>=d.x||cell[1]>=d.y||cell[2]>=d.z) break;
            const VoxelCoord current{cell[0],cell[1],cell[2]};
            if(model.GetVoxel(current)!=0) { hit=current; previous=hasPrevious?lastEmpty:VoxelCoord{-1,-1,-1}; return true; }
            lastEmpty=current; hasPrevious=true;
            int axis=0;
            if(tMax[1]<tMax[axis]) axis=1;
            if(tMax[2]<tMax[axis]) axis=2;
            t=tMax[axis]; tMax[axis]+=tDelta[axis]; cell[axis]+=step[axis];
        }
        return false;
    }

}

void DrawVoxelViewport(VoxelModel& model,VoxelViewportState& state,bool& open,bool& dirty,std::string& status,
                       ID3D11Device* device,ID3D11DeviceContext* context)
{
    if(!ImGui::Begin("Voxel Viewport",&open)) { ImGui::End(); return; }
    if(ImGui::Button("Undo")) { const auto result=model.Undo(); status=result.message; dirty=dirty||result.ok; }
    ImGui::SameLine();
    if(ImGui::Button("Redo")) { const auto result=model.Redo(); status=result.message; dirty=dirty||result.ok; }
    ImGui::SameLine();
    if(state.runtime.IsRunning())
    {
        if(ImGui::Button("Stop")) { state.runtime.Stop(); status="Runtime stopped."; }
        ImGui::SameLine();
        ImGui::TextDisabled("Running - tick %llu",static_cast<unsigned long long>(state.runtime.TickCount()));
    }
    else if(ImGui::Button("Play"))
    {
        state.runtime.Scene()=state.runtimeScene;
        state.runtimeMeshes=state.cachedMeshes;
        UpdateRuntimeBounds(state);
        if(!state.playgroundSystemRegistered)
        {
            state.runtime.AddSystem(std::make_unique<VoxelPlaygroundSystem>(state.runtime.Input(),state.runtimeOrigin));
            state.playgroundSystemRegistered=true;
        }
        state.runtime.Start();
        status="Runtime started. WASD moves the voxel cursor; Q/E changes height; Space places; X removes.";
    }
    if(state.runtime.IsRunning())
    {
        const auto dirtyChunks=state.runtime.Scene().World().ConsumeDirtyChunks();
        if(!dirtyChunks.empty())
        {
            for(const ChunkPosition& chunk:dirtyChunks)
            {
                state.runtimeMeshes.erase(std::remove_if(state.runtimeMeshes.begin(),state.runtimeMeshes.end(),
                    [&](const VoxelChunkMesh& mesh){return SameChunk(mesh.chunk,chunk);}),state.runtimeMeshes.end());
                if(state.runtime.Scene().World().HasChunk(chunk))
                {
                    auto mesh=state.runtime.Scene().World().BuildChunkMesh(chunk);
                    if(!mesh.indices.empty()) state.runtimeMeshes.push_back(std::move(mesh));
                }
            }
            UpdateRuntimeBounds(state);
        }
    }
    ImGui::SameLine();
    if(ImGui::Button("Place adjacent") && state.hasPlacement)
    {
        const auto result=model.SetVoxel(state.placement,state.activeMaterial);
        status=result.ok?"Voxel placed.":result.message; dirty=dirty||result.ok;
    }
    ImGui::SameLine();
    if(ImGui::Button("Remove selected") && state.hasSelection)
    {
        const auto result=model.RemoveVoxel(state.selected);
        if(result.ok) state.hasSelection=false;
        status=result.ok?"Voxel removed.":result.message; dirty=dirty||result.ok;
    }
    ImGui::SameLine(); ImGui::Checkbox("Grid",&state.showGrid);
    ImGui::SetNextItemWidth(230.0f);
    ImGui::InputInt3("Place at grid coordinate",state.placementInput);
    ImGui::SameLine();
    if(ImGui::Button("Place at coordinate"))
    {
        const VoxelCoord position{state.placementInput[0],state.placementInput[1],state.placementInput[2]};
        const auto result=model.SetVoxel(position,state.activeMaterial);
        status=result.ok?"Voxel placed at grid coordinate.":result.message;
        dirty=dirty||result.ok;
        if(result.ok){state.selected=position;state.hasSelection=true;}
    }
    if(!state.hasSelection) ImGui::TextDisabled("No voxel selected");
    else ImGui::Text("Selected: (%d, %d, %d)  material %u",state.selected.x,state.selected.y,state.selected.z,model.GetVoxel(state.selected));
    ImGui::TextDisabled("Right-drag orbit  |  Middle-drag pan  |  Wheel zoom  |  Click select  |  Ctrl+click place  |  Shift+click remove");
    const ImVec2 available=ImGui::GetContentRegionAvail();
    if(available.x<20||available.y<20) { ImGui::End(); return; }
    const ImVec2 canvasMin=ImGui::GetCursorScreenPos();
    const ImVec2 canvasSize=available;
    const ImVec2 canvasMax(canvasMin.x+canvasSize.x,canvasMin.y+canvasSize.y);
    ImGui::InvisibleButton("VoxelCanvas",canvasSize,ImGuiButtonFlags_MouseButtonLeft|ImGuiButtonFlags_MouseButtonRight|ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered=ImGui::IsItemHovered();
    const ImVec2 mouse=ImGui::GetIO().MousePos;
    ImDrawList* draw=ImGui::GetWindowDrawList();
    draw->PushClipRect(canvasMin,canvasMax,true);
    draw->AddRectFilled(canvasMin,canvasMax,IM_COL32(14,18,24,255));
    draw->AddRect(canvasMin,canvasMax,IM_COL32(47,57,68,255));
    const ImVec2 center((canvasMin.x+canvasMax.x)*0.5f,(canvasMin.y+canvasMax.y)*0.5f);
    const Camera camera=MakeCamera(model,state,center,canvasSize.y);
    if(state.cachedRevision!=model.Revision())
    {
        state.cachedVoxels.clear();state.cachedTruncated=false;
        if(model.VoxelCount()!=0)
            state.cachedVoxels=model.QueryVoxels({0,0,0},{model.Dimensions().x-1,model.Dimensions().y-1,model.Dimensions().z-1},30000,state.cachedTruncated);
        state.runtimeScene=EngineScene("Voxel Editor Scene");
        for(const VoxelMaterial& material:model.Materials())
            state.runtimeScene.Blocks().Set({material.id,material.name,material.rgba,true,false});
        const auto& modelOrigin=model.Origin();
        for(const VoxelValue& voxel:state.cachedVoxels)
            state.runtimeScene.World().SetBlock({modelOrigin.x+voxel.position.x,modelOrigin.y+voxel.position.y,modelOrigin.z+voxel.position.z},voxel.material);
        state.cachedMeshes.clear();
        for(const ChunkPosition& dirtyChunk:state.runtimeScene.World().ConsumeDirtyChunks())
            if(state.runtimeScene.World().HasChunk(dirtyChunk)) state.cachedMeshes.push_back(state.runtimeScene.World().BuildChunkMesh(dirtyChunk));
        state.cachedRevision=model.Revision();
    }
    const auto& renderDimensions=model.Dimensions();
    const auto& renderOrigin=model.Origin();
    const auto& visibleMeshes=state.runtime.IsRunning()?state.runtimeMeshes:state.cachedMeshes;
    const auto& visibleScene=state.runtime.IsRunning()?state.runtime.Scene():state.runtimeScene;
    const WorldPosition visibleOrigin=state.runtime.IsRunning()?state.runtimeOrigin:WorldPosition{renderOrigin.x,renderOrigin.y,renderOrigin.z};
    const int32_t visibleSizeX=state.runtime.IsRunning()?state.runtimeSizeX:renderDimensions.x;
    const int32_t visibleSizeY=state.runtime.IsRunning()?state.runtimeSizeY:renderDimensions.y;
    const int32_t visibleSizeZ=state.runtime.IsRunning()?state.runtimeSizeZ:renderDimensions.z;
    const bool rendered=state.renderer.Render(device,context,visibleMeshes,visibleScene.Blocks(),
        visibleOrigin,visibleSizeX,visibleSizeY,visibleSizeZ,
        state.yaw,state.pitch,state.zoom,state.pan.x,state.pan.y,canvasSize.x,canvasSize.y);
    if(rendered) draw->AddImage((ImTextureID)(intptr_t)state.renderer.Texture(),canvasMin,canvasMax);
    else draw->AddText(ImVec2(canvasMin.x+12,canvasMin.y+12),IM_COL32(255,150,130,255),"Direct3D voxel renderer is unavailable.");
    if(state.showGrid&&!state.runtime.IsRunning())
    {
        const auto& d=model.Dimensions(); const auto& o=model.Origin();
        const int step=std::max(1,(std::max({d.x,d.z})+30)/31);
        auto gridLine=[&](Vec3 a,Vec3 b,ImU32 color,float thickness=1.0f)
        {
            const auto pa=Project(camera,a),pb=Project(camera,b);
            if(pa.valid&&pb.valid) draw->AddLine(pa.point,pb.point,color,thickness);
        };
        for(int x=0;x<=d.x;x+=step) gridLine({static_cast<float>(o.x+x),static_cast<float>(o.y),static_cast<float>(o.z)},{static_cast<float>(o.x+x),static_cast<float>(o.y),static_cast<float>(o.z+d.z)},IM_COL32(67,79,91,90));
        for(int z=0;z<=d.z;z+=step) gridLine({static_cast<float>(o.x),static_cast<float>(o.y),static_cast<float>(o.z+z)},{static_cast<float>(o.x+d.x),static_cast<float>(o.y),static_cast<float>(o.z+z)},IM_COL32(67,79,91,90));
        const float axisLen=static_cast<float>(std::max({d.x,d.y,d.z,1}))*0.45f;
        gridLine({static_cast<float>(o.x),static_cast<float>(o.y),static_cast<float>(o.z)},{o.x+axisLen,static_cast<float>(o.y),static_cast<float>(o.z)},IM_COL32(235,92,83,255),2.0f);
        gridLine({static_cast<float>(o.x),static_cast<float>(o.y),static_cast<float>(o.z)},{static_cast<float>(o.x),o.y+axisLen,static_cast<float>(o.z)},IM_COL32(90,205,125,255),2.0f);
        gridLine({static_cast<float>(o.x),static_cast<float>(o.y),static_cast<float>(o.z)},{static_cast<float>(o.x),static_cast<float>(o.y),o.z+axisLen},IM_COL32(88,155,245,255),2.0f);
        draw->AddText(ImVec2(canvasMin.x+12,canvasMin.y+10),IM_COL32(185,195,205,220),"X red   Y green   Z blue");
    }
    if(model.VoxelCount()==0) draw->AddText(ImVec2(center.x-68,center.y-8),IM_COL32(180,190,200,220),"Empty voxel model");
    if(state.cachedTruncated) draw->AddText(ImVec2(canvasMin.x+12,canvasMin.y+30),IM_COL32(245,190,95,255),"Viewport capped at 30,000 voxels; geometry query/export remains complete.");
    draw->PopClipRect();

    if(hovered)
    {
        if(ImGui::GetIO().MouseWheel!=0.0f) state.zoom=std::clamp(state.zoom*std::exp(ImGui::GetIO().MouseWheel*0.12f),0.08f,12.0f);
        if(ImGui::IsMouseDragging(ImGuiMouseButton_Right))
        {
            const ImVec2 delta=ImGui::GetMouseDragDelta(ImGuiMouseButton_Right);
            state.yaw-=delta.x*0.008f;
            state.pitch=std::clamp(state.pitch+delta.y*0.008f,-1.40f,1.40f);
            ImGui::ResetMouseDragDelta(ImGuiMouseButton_Right);
        }
        if(ImGui::IsMouseDragging(ImGuiMouseButton_Middle))
        {
            const ImVec2 delta=ImGui::GetMouseDragDelta(ImGuiMouseButton_Middle);
            state.pan.x+=delta.x; state.pan.y+=delta.y;
            ImGui::ResetMouseDragDelta(ImGuiMouseButton_Middle);
        }
        if(ImGui::IsMouseClicked(ImGuiMouseButton_Left))
        {
            VoxelCoord hit{},previous{};
            if(Raycast(model,camera,mouse,hit,previous))
            {
                if(ImGui::GetIO().KeyShift)
                {
                    const auto result=model.RemoveVoxel(hit); state.hasSelection=false; status=result.ok?"Voxel removed.":result.message; dirty=dirty||result.ok;
                }
                else if(ImGui::GetIO().KeyCtrl && model.Contains(previous))
                {
                    const auto result=model.SetVoxel(previous,state.activeMaterial); status=result.ok?"Voxel placed beside selected surface.":result.message; dirty=dirty||result.ok;
                    state.selected=previous; state.hasSelection=result.ok;
                }
                else
                {
                    state.selected=hit;state.hasSelection=true;state.placement=previous;state.hasPlacement=model.Contains(previous);
                    state.placementInput[0]=hit.x;state.placementInput[1]=hit.y;state.placementInput[2]=hit.z;status="Voxel selected.";
                }
            }
            else { state.hasSelection=false;state.hasPlacement=false; }
        }
    }
    ImGui::End();
}
}
