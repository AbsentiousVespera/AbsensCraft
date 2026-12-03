// AbsensCraft: native Windows application using Dear ImGui and Direct3D 11.

// Learn about Dear ImGui:
// - FAQ                  https://dearimgui.com/faq
// - Getting Started      https://dearimgui.com/getting-started
// - Documentation        https://dearimgui.com/docs (same as your local docs/ folder).
// - Introduction, links and more at the top of imgui.cpp

#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "setup_metadata.h"
#include "agent_protocol.h"
#include "voxel_model.h"
#include "voxel_viewport.h"
#include "world_preview_panel.h"
#include "block_workspace.h"
#include "procedure_codegen.h"
#include "minecraft_dev_project.h"
#include <d3d11.h>
#include <tchar.h>
#include <commdlg.h>
#include <shellapi.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <future>
#include <functional>
#include <memory>
#include <string>
#include <array>
#include <cctype>
#include <cstring>
#include <iostream>
#include <fstream>
#include <vector>
#include <unordered_set>

namespace
{
    absenscraft::EngineInputState* g_runtimeInput = nullptr;
    std::filesystem::path ChooseVoxelFile(HWND owner, bool save, const wchar_t* filter, const wchar_t* defaultExtension);
    bool ChooseMinecraftProject(HWND owner, absenscraft::MinecraftDevProject& project, std::string& message);

    struct SetupUiState
    {
        absenscraft::LoaderKind loader = absenscraft::LoaderKind::Fabric;
        std::string gameVersion;
        std::string loaderVersion;
        char manualNeoForgeVersion[128]{};
        absenscraft::MetadataSnapshot metadata;
        absenscraft::InstallPlan plan;
        std::future<absenscraft::MetadataSnapshot> metadataJob;
        std::future<absenscraft::InstallPlan> planJob;
        std::future<absenscraft::DownloadResult> downloadJob;
        std::shared_ptr<std::atomic_size_t> completedArtifacts = std::make_shared<std::atomic_size_t>(0);
        absenscraft::DownloadResult downloadResult;
        bool metadataLoading = false;
        bool planLoading = false;
        bool downloadLoading = false;
        bool hasMetadata = false;
        bool hasPlan = false;
        bool hasDownloadResult = false;
        bool selectedOptionsAreCurrent = false;
    };

    struct EditorUiState
    {
        bool workspace = true;
        bool outliner = true;
        bool inspector = true;
        bool contentBrowser = true;
        bool modRegistry = true;
        bool outputLog = true;
        bool diagnostics = true;
        bool buildPackage = true;
        bool instances = true;
        bool projectSettings = true;
        bool packageSetup = true;
        bool voxelViewport = true;
        bool worldPreview = false;
        bool voxelDockPlacementChecked = false;
        bool worldPreviewDockPlacementChecked = false;
        bool procedureDockPlacementChecked = false;
        bool status = true;
        bool resetLayout = false;
        std::string message = "Ready";
    };

    struct ProcedureUiState
    {
        absenscraft::BlockWorkspace workspace;
        std::filesystem::path path;
        std::string message = "Native procedure editor ready. Right-click the canvas to find and place blocks.";
        char search[128]{};
        int quickSelection = 0;
        ImVec2 quickAddPosition = ImVec2(32.0f,32.0f);
        absenscraft::JsonValue clipboard;
        bool clipboardValid = false;
        int selected = -1;
        bool dirty = true;
        std::string draggingBlock;
        std::string contextBlock;
        ImVec2 dragOffset = ImVec2(0, 0);
    };

    void DrawProcedurePanel(ProcedureUiState& state, bool& open)
    {
        if (!ImGui::Begin("Procedure Editor", &open)) { ImGui::End(); return; }
        float& canvasPanX = state.workspace.PanX();
        float& canvasPanY = state.workspace.PanY();
        float& canvasZoom = state.workspace.Zoom();
        ImGui::TextDisabled("NATIVE BLOCK WORKSPACE  /  .ACPROC JSON GRAPH");
        if (ImGui::Button("New")) { state.workspace = absenscraft::BlockWorkspace{}; state.path.clear(); state.dirty = true; state.selected = -1; state.draggingBlock.clear(); }
        ImGui::SameLine();
        if (ImGui::Button("Open JSON..."))
        {
            const auto path = ChooseVoxelFile(nullptr, false, L"AbsensCraft Procedure (*.acproc;*.json)\0*.acproc;*.json\0All Files\0*.*\0\0", L"acproc");
            if (!path.empty()) try { state.workspace = absenscraft::BlockWorkspace::Load(path); state.path = path; state.dirty = false; state.selected = -1; state.message = "Procedure JSON loaded."; }
            catch (const std::exception& error) { state.message = error.what(); }
        }
        ImGui::SameLine();
        if (ImGui::Button("Save JSON"))
        {
            auto path = state.path;
            if (path.empty()) path = ChooseVoxelFile(nullptr, true, L"AbsensCraft Procedure (*.acproc)\0*.acproc\0JSON (*.json)\0*.json\0All Files\0*.*\0\0", L"acproc");
            if (!path.empty()) try { state.workspace.Save(path); state.path = path; state.dirty = false; state.message = "Procedure JSON saved."; }
            catch (const std::exception& error) { state.message = error.what(); }
        }
        ImGui::SameLine();
        if (ImGui::Button("Export Minecraft Function..."))
        {
            const auto path = ChooseVoxelFile(nullptr, true, L"Minecraft Function (*.mcfunction)\0*.mcfunction\0All Files\0*.*\0\0", L"mcfunction");
            if (!path.empty())
            {
                const auto result = absenscraft::CompileMinecraftFunction(state.workspace);
                if (!result.Succeeded())
                {
                    state.message = result.errors.empty() ? "The procedure produced no compilable commands." : result.errors.front();
                    for (size_t i = 1; i < result.errors.size(); ++i) state.message += " | " + result.errors[i];
                }
                else
                {
                    std::ofstream output(path, std::ios::binary | std::ios::trunc);
                    if (!output) state.message = "Could not open the Minecraft function output path.";
                    else
                    {
                        output.write(result.output.data(), static_cast<std::streamsize>(result.output.size()));
                        state.message = output ? "Minecraft function exported. Put it in a datapack and run /function <namespace>:<name>." : "Could not write the Minecraft function.";
                    }
                }
            }
        }
        ImGui::SameLine(); ImGui::TextDisabled("%s%s", state.path.empty() ? "Unsaved" : state.path.filename().string().c_str(), state.dirty ? " *" : "");
        ImGui::SameLine(); ImGui::TextDisabled("   Right-click canvas to add blocks");
        ImGui::Separator();

        ImGui::BeginChild("ProcedureCanvas", ImVec2(0, 0), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 canvasEnd(origin.x + avail.x, origin.y + avail.y);
        dl->AddRectFilled(origin, canvasEnd, IM_COL32(24, 27, 32, 255));
        const float gridStep = 28.0f * canvasZoom;
        const float gridX = std::fmod(canvasPanX * canvasZoom, gridStep);
        const float gridY = std::fmod(canvasPanY * canvasZoom, gridStep);
        for (float x = gridX; x < avail.x; x += gridStep)
            for (float y = gridY; y < avail.y; y += gridStep)
                dl->AddCircleFilled(ImVec2(origin.x + x, origin.y + y), 1.0f, IM_COL32(51, 57, 64, 255));
        auto toScreen = [&](ImVec2 p) { return ImVec2(origin.x + (p.x + canvasPanX) * canvasZoom, origin.y + (p.y + canvasPanY) * canvasZoom); };
        auto toModel = [&](ImVec2 p) { return ImVec2((p.x - origin.x) / canvasZoom - canvasPanX, (p.y - origin.y) / canvasZoom - canvasPanY); };

        auto findBlock = [&](const std::string& id) -> absenscraft::ProcedureBlock* {
            auto& blocks = state.workspace.Blocks();
            const auto it = std::find_if(blocks.begin(), blocks.end(), [&](const auto& item) { return item.id == id; });
            return it == blocks.end() ? nullptr : &*it;
        };
        std::unordered_set<std::string> connected;
        for (const auto& block : state.workspace.Blocks()) {
            if (!block.nextId.empty()) connected.insert(block.nextId);
            for (const auto& input : block.inputs) if (!input.second.empty()) connected.insert(input.second);
        }
        std::vector<std::string> roots;
        for (const auto& block : state.workspace.Blocks()) if (!connected.count(block.id)) roots.push_back(block.id);
        std::stable_sort(roots.begin(), roots.end(), [&](const auto& a, const auto& b) { return findBlock(a)->y < findBlock(b)->y; });

        struct BlockHit { std::string id; ImVec2 p; ImVec2 s; bool cwrap; };
        struct InlineField { std::string id; const char* key; ImVec2 p; float w; float h; bool number; bool dropdown; const char* const* options; int optionCount; const char* defaultValue; };
        struct ValueSocket { std::string block; std::string input; ImVec2 anchor; ImVec2 landing; ImVec2 size; const char* check; };
        struct StatementSocket { std::string block; std::string input; ImVec2 anchor; ImVec2 landing; };
        struct RowItem { int kind; std::string text; int arg; float x, w, h; };
        std::vector<BlockHit> hits;
        std::vector<InlineField> inlineFields;
        std::vector<ValueSocket> valueSockets;
        std::vector<StatementSocket> statementSockets;
        std::function<ImVec2(const std::string&, int)> measureBlock;
        std::function<float(const std::string&, int)> measureStack;
        std::function<std::vector<RowItem>(const absenscraft::ProcedureBlock&)> buildRow;
        auto fieldText = [](const absenscraft::ProcedureBlock& block, const absenscraft::ProcedureArgDefinition& arg) {
            const auto it=block.fields.find(arg.name ? arg.name : "");
            if (it==block.fields.end()) return std::string(arg.defaultValue ? arg.defaultValue : "");
            if (const auto* text=std::get_if<std::string>(&it->second.value)) return *text;
            if (const auto* number = std::get_if<double>(&it->second.value))
            {
                if (std::floor(*number) == *number && std::abs(*number) < 1000000000.0) return std::to_string(static_cast<long long>(*number));
                char formatted[32]{};
                std::snprintf(formatted, sizeof(formatted), "%.4g", *number);
                return std::string(formatted);
            }
            return std::string(arg.defaultValue ? arg.defaultValue : "");
        };
        buildRow = [&](const absenscraft::ProcedureBlock& block) {
            std::vector<RowItem> items; const auto* def=absenscraft::FindProcedureDefinition(block.type);
            if (!def || !def->message) return items;
            std::string span;
            auto flush=[&]() { while(!span.empty()&&span.front()==' ')span.erase(span.begin()); while(!span.empty()&&span.back()==' ')span.pop_back(); if(!span.empty())items.push_back({0,span,-1,0,0,0}); span.clear(); };
            const char* p=def->message;
            while(*p) {
                if(*p=='%'&&p[1]>='1'&&p[1]<='9') {
                    const int arg=p[1]-'1';p+=2;if(arg>=def->argumentCount)continue;
                    const auto& a=def->arguments[arg];if(a.kind==absenscraft::ProcedureArgKind::InputStatement){flush();continue;}flush();
                    RowItem item{a.kind==absenscraft::ProcedureArgKind::InputValue?2:1,{},arg,0,0,0};
                    if(item.kind==1)item.text=fieldText(block,a);
                    items.push_back(std::move(item));
                } else span+=*p++;
            }
            flush(); float x=10.0f; bool first=true;
            for(auto& item:items) {
                if(!first)x+=6.0f;
                first=false;
                if(item.kind==0)item.w=ImGui::CalcTextSize(item.text.c_str()).x;
                else if(item.kind==1){const auto& a=def->arguments[item.arg];item.w=std::max(34.0f,ImGui::CalcTextSize(item.text.c_str()).x+14.0f);item.h=19.0f;if(a.kind==absenscraft::ProcedureArgKind::FieldDropdown){for(int o=0;o<a.optionCount;++o)item.w=std::max(item.w,ImGui::CalcTextSize(a.options[o]).x+22.0f);}}
                else {
                    const auto& a=def->arguments[item.arg];const auto child=block.inputs.find(a.name ? a.name : "");
                    if(child!=block.inputs.end())item.w=measureBlock(child->second,0).x;else item.w=38.0f;
                    item.h=20.0f;
                }
                item.x=x;x+=item.w;
            }
            return items;
        };
        measureBlock = [&](const std::string& id, int depth)->ImVec2 {
            if(depth>static_cast<int>(state.workspace.Blocks().size()))return ImVec2(80,30);
            auto* block=findBlock(id);if(!block)return ImVec2(80,30);
            const auto* def=absenscraft::FindProcedureDefinition(block->type);
            auto row=buildRow(*block);float width=104.0f;for(const auto& item:row)width=std::max(width,item.x+item.w+10.0f);
            const float rowH=def&&def->shape==absenscraft::ProcedureShape::Value?24.0f:30.0f;
            float height=rowH;
            if(def&&def->shape==absenscraft::ProcedureShape::CWrap){float mouth=26.0f;for(int i=0;i<def->argumentCount;++i)if(def->arguments[i].kind==absenscraft::ProcedureArgKind::InputStatement){auto c=block->inputs.find(def->arguments[i].name);if(c!=block->inputs.end())mouth=std::max(mouth,measureStack(c->second,depth+1));}height+=mouth+12.0f;}
            return ImVec2(width,height);
        };
        measureStack = [&](const std::string& first,int depth)->float {if(depth>static_cast<int>(state.workspace.Blocks().size()))return 0;float h=0;std::string id=first;size_t guard=0;while(!id.empty()&&guard++<state.workspace.Blocks().size()){auto* b=findBlock(id);if(!b)break;h+=measureBlock(id,depth).y;id=b->nextId;}return h;};
        std::function<void(const std::string&, float, float, int)> drawBlock;
        std::function<float(const std::string&, float, float, int)> drawStack;
        auto drawTopNotch = [&](ImVec2 p) { dl->AddQuadFilled(ImVec2(p.x+14*canvasZoom,p.y),ImVec2(p.x+36*canvasZoom,p.y),ImVec2(p.x+31*canvasZoom,p.y+5*canvasZoom),ImVec2(p.x+19*canvasZoom,p.y+5*canvasZoom),IM_COL32(24,27,32,255)); };
        auto drawBottomTab = [&](ImVec2 p, ImU32 color) { dl->AddQuadFilled(ImVec2(p.x+14*canvasZoom,p.y),ImVec2(p.x+36*canvasZoom,p.y),ImVec2(p.x+31*canvasZoom,p.y+5*canvasZoom),ImVec2(p.x+19*canvasZoom,p.y+5*canvasZoom),color); };
        drawBlock = [&](const std::string& id,float x,float y,int depth) {
            auto* b=findBlock(id);if(!b)return;const auto* def=absenscraft::FindProcedureDefinition(b->type);const float z=canvasZoom;
            auto size=measureBlock(id,depth);const float rowH=def&&def->shape==absenscraft::ProcedureShape::Value?24.0f:30.0f;
            const ImVec2 p=toScreen(ImVec2(x,y));const ImVec2 end(p.x+size.x*z,p.y+size.y*z);const ImU32 color=def?static_cast<ImU32>(def->color):IM_COL32(120,124,134,255);
            const bool selected=b->id==(state.selected>=0&&static_cast<size_t>(state.selected)<state.workspace.Blocks().size()?state.workspace.Blocks()[state.selected].id:std::string{});
            const bool value=def&&def->shape==absenscraft::ProcedureShape::Value;const bool hat=def&&def->shape==absenscraft::ProcedureShape::Hat;const bool wrap=def&&def->shape==absenscraft::ProcedureShape::CWrap;
            if(value){dl->AddRectFilled(p,end,color,rowH*0.5f*z);dl->AddRect(p,end,selected?IM_COL32(74,144,217,255):IM_COL32(0,0,0,80),rowH*0.5f*z,0,selected?2.0f:1.0f);}
            else if(hat){const ImVec2 headerEnd(end.x,p.y+rowH*z);dl->PathArcTo(ImVec2(p.x+32*z,p.y+z),18*z,3.14159265f,2*3.14159265f,24);dl->PathFillConvex(color);dl->AddRectFilled(p,headerEnd,color,4*z,ImDrawFlags_RoundCornersTop);dl->AddRect(p,headerEnd,selected?IM_COL32(74,144,217,255):IM_COL32(0,0,0,80),4*z,0,selected?2.0f:1.0f);if(b->nextId.empty())drawBottomTab(ImVec2(p.x,headerEnd.y),color);}
            else if(wrap){const ImVec2 headerEnd(end.x,p.y+rowH*z),footStart(p.x,end.y-12*z);dl->AddRectFilled(p,headerEnd,color,4*z,ImDrawFlags_RoundCornersTop);dl->AddRectFilled(ImVec2(p.x,headerEnd.y),ImVec2(p.x+16*z,footStart.y),color);dl->AddRectFilled(footStart,end,color,4*z,ImDrawFlags_RoundCornersBottom);if(!connected.count(id))drawTopNotch(p);if(b->nextId.empty())drawBottomTab(ImVec2(p.x,end.y-z),color);bool mouthFilled=false;for(int i=0;i<def->argumentCount;++i)if(def->arguments[i].kind==absenscraft::ProcedureArgKind::InputStatement){const auto input=b->inputs.find(def->arguments[i].name);if(input!=b->inputs.end()&&!input->second.empty())mouthFilled=true;}if(!mouthFilled)drawBottomTab(ImVec2(p.x+16*z,headerEnd.y),color);if(selected)dl->AddRect(p,end,IM_COL32(74,144,217,255),4*z,0,1.0f);}
            else {dl->AddRectFilled(p,end,color,4.0f*z);dl->AddRect(p,end,selected?IM_COL32(74,144,217,255):IM_COL32(0,0,0,80),4.0f*z,0,selected?2.0f:1.0f);if(!connected.count(id))drawTopNotch(p);if(b->nextId.empty())drawBottomTab(ImVec2(p.x,end.y-z),color);}
            auto row=buildRow(*b);
            for(const auto& item:row){ImVec2 itemPos=toScreen(ImVec2(x+item.x,y+(rowH-item.h)*0.5f));
                if(item.kind==0)dl->AddText(ImGui::GetFont(),ImGui::GetFontSize()*z,ImVec2(toScreen(ImVec2(x+item.x,y)).x,toScreen(ImVec2(x,y)).y+(rowH-ImGui::GetFontSize())*0.5f*z),IM_COL32(245,246,248,255),item.text.c_str());
                else if(item.kind==1){const auto& arg=def->arguments[item.arg];dl->AddRectFilled(itemPos,ImVec2(itemPos.x+item.w*z,itemPos.y+item.h*z),IM_COL32(245,246,248,255),item.h*0.5f*z);inlineFields.push_back({id,arg.name,itemPos,item.w*z,item.h*z,arg.kind==absenscraft::ProcedureArgKind::FieldNumber,arg.kind==absenscraft::ProcedureArgKind::FieldDropdown,arg.options,arg.optionCount,arg.defaultValue});}
                else {const auto& arg=def->arguments[item.arg];const auto child=b->inputs.find(arg.name);ImVec2 socketPos(x+item.x,y+(rowH-item.h)*0.5f);ImVec2 anchor=toScreen(ImVec2(socketPos.x,socketPos.y+item.h*0.5f));
                    if(child!=b->inputs.end())drawBlock(child->second,socketPos.x,socketPos.y,depth+1);else{ImVec2 sp=toScreen(socketPos);dl->AddRectFilled(sp,ImVec2(sp.x+item.w*z,sp.y+item.h*z),IM_COL32(20,23,27,255),item.h*0.5f*z);}
                    valueSockets.push_back({id,arg.name,anchor,toScreen(socketPos),ImVec2(item.w*z,item.h*z),arg.check});}
            }
            if(wrap){for(int i=0;i<def->argumentCount;++i)if(def->arguments[i].kind==absenscraft::ProcedureArgKind::InputStatement){const auto& arg=def->arguments[i];const auto child=b->inputs.find(arg.name);const ImVec2 socket=toScreen(ImVec2(x+16,y+rowH));statementSockets.push_back({id,arg.name,ImVec2(socket.x+11*z,socket.y),socket});if(child!=b->inputs.end())drawStack(child->second,x+16,y+rowH,depth+1);}}
            hits.push_back({id,p,ImVec2(size.x*z,size.y*z),wrap});
        };
        drawStack = [&](const std::string& first,float x,float y,int depth)->float {std::string id=first;size_t guard=0;while(!id.empty()&&guard++<state.workspace.Blocks().size()){auto* b=findBlock(id);if(!b)break;const float h=measureBlock(id,depth).y;drawBlock(id,x,y,depth);y+=h;id=b->nextId;}return y;};
        for (const auto& root : roots) {
            auto* b = findBlock(root);
            if (b) drawStack(root, b->x, b->y, 0);
        }
        auto removeBlockPreservingInputs = [&](const std::string& id) {
            auto* parent=findBlock(id); if(!parent)return;
            std::string selectedId;
            if(state.selected>=0&&static_cast<size_t>(state.selected)<state.workspace.Blocks().size())selectedId=state.workspace.Blocks()[state.selected].id;
            for(const auto& input:parent->inputs) {
                auto* child=findBlock(input.second); if(!child)continue;
                const auto hit=std::find_if(hits.begin(),hits.end(),[&](const auto& item){return item.id==child->id;});
                if(hit!=hits.end()){const ImVec2 position=toModel(hit->p);child->x=position.x;child->y=position.y;}
            }
            if(state.workspace.Remove(id)) {
                state.dirty=true;
                if(selectedId==id)state.selected=-1;
                else if(!selectedId.empty()) {
                    const auto& blocks=state.workspace.Blocks();
                    const auto selected=std::find_if(blocks.begin(),blocks.end(),[&](const auto& block){return block.id==selectedId;});
                    state.selected=selected==blocks.end()?-1:static_cast<int>(selected-blocks.begin());
                }
            }
        };

        const bool hovered = ImGui::IsWindowHovered();
        const bool rightClickCanvas = hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && ImGui::GetIO().MouseDragMaxDistanceSqr[ImGuiMouseButton_Right] < 16.0f;
        const bool quickSearch = hovered && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Space, false);
        if (rightClickCanvas || quickSearch) {
            state.contextBlock.clear();
            float bestArea = FLT_MAX;
            for (const auto& hit : hits) if (mouse.x >= hit.p.x && mouse.x <= hit.p.x + hit.s.x && mouse.y >= hit.p.y && mouse.y <= hit.p.y + hit.s.y) {
                const float area = hit.s.x * hit.s.y;
                if (area < bestArea) { bestArea = area; state.contextBlock = hit.id; }
            }
            if (state.contextBlock.empty() || quickSearch) { ImGui::OpenPopup("Find and place block"); state.search[0] = '\0'; state.quickSelection = 0; state.quickAddPosition=toModel(mouse); }
            else ImGui::OpenPopup("Block options");
        }
        if (hovered && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) || ImGui::IsMouseDragging(ImGuiMouseButton_Right))) {
            canvasPanX += ImGui::GetIO().MouseDelta.x / canvasZoom;
            canvasPanY += ImGui::GetIO().MouseDelta.y / canvasZoom;
        }
        if (hovered && ImGui::GetIO().MouseWheel != 0.0f) {
            const ImVec2 anchor = toModel(mouse);
            canvasZoom = std::clamp(canvasZoom + ImGui::GetIO().MouseWheel * 0.1f * canvasZoom, 0.4f, 2.5f);
            canvasPanX = (mouse.x-origin.x)/canvasZoom-anchor.x;
            canvasPanY = (mouse.y-origin.y)/canvasZoom-anchor.y;
        }
        if (ImGui::BeginPopup("Block options")) {
            auto* block = findBlock(state.contextBlock);
            if (block) {
                ImGui::TextUnformatted(block->type.c_str()); ImGui::Separator();
                if (ImGui::MenuItem("Delete block")) { removeBlockPreservingInputs(state.contextBlock); state.contextBlock.clear(); }
            }
            ImGui::EndPopup();
        }
        if (ImGui::BeginPopup("Find and place block")) {
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            ImGui::SetNextItemWidth(360.0f);
            ImGui::InputTextWithHint("##BlockSearch", "Search all blocks...", state.search, sizeof(state.search));
            size_t definitionCount = 0;
            const auto* definitions = absenscraft::ProcedureDefinitions(definitionCount);
            auto lower=[](std::string value){for(char& c:value)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return value;};
            const std::string filter=lower(state.search);
            std::vector<size_t> matches, tail;
            for(size_t i=0;i<definitionCount;++i) {
                if(filter.empty()){matches.push_back(i);continue;}
                const auto& d=definitions[i];const std::string label=lower(d.label),type=lower(d.type),category=lower(d.category);
                const size_t l=label.find(filter),t=type.find(filter),c=category.find(filter);
                if(l==std::string::npos&&t==std::string::npos&&c==std::string::npos)continue;
                if(l==0||t==0)matches.push_back(i);else tail.push_back(i);
            }
            matches.insert(matches.end(),tail.begin(),tail.end());
            if(!matches.empty()) {
                if(ImGui::IsKeyPressed(ImGuiKey_DownArrow,true))++state.quickSelection;
                if(ImGui::IsKeyPressed(ImGuiKey_UpArrow,true))--state.quickSelection;
                if(state.quickSelection<0)state.quickSelection=static_cast<int>(matches.size())-1;
                if(state.quickSelection>=static_cast<int>(matches.size()))state.quickSelection=0;
            }
            ImGui::Separator(); ImGui::BeginChild("##BlockResults",ImVec2(380.0f,400.0f));
            bool didPlace=false;
            auto place=[&](size_t index){const auto& def=definitions[index];const size_t at=state.workspace.Blocks().size();state.workspace.Add(def.type,def.label,at);auto& b=state.workspace.Blocks().back();b.x=state.quickAddPosition.x;b.y=state.quickAddPosition.y;state.selected=static_cast<int>(at);state.dirty=true;didPlace=true;};
            if(filter.empty()) {
                for(size_t i=0;i<definitionCount;++i) {
                    const auto& def=definitions[i];bool first=true;
                    for(size_t j=0;j<i;++j)if(std::string(definitions[j].category)==def.category){first=false;break;}
                    if(!first)continue;
                    ImGui::PushStyleColor(ImGuiCol_Text,static_cast<ImU32>(def.color));
                    const bool expanded=ImGui::TreeNodeEx(def.category,ImGuiTreeNodeFlags_SpanAvailWidth);
                    ImGui::PopStyleColor(); if(!expanded)continue;
                    for(size_t j=0;j<definitionCount;++j)if(std::string(definitions[j].category)==def.category){ImGui::PushID(static_cast<int>(j));if(ImGui::Selectable(definitions[j].label))place(j);ImGui::PopID();}
                    ImGui::TreePop();
                }
            } else if(matches.empty()) ImGui::TextDisabled("No matching blocks");
            else for(size_t row=0;row<matches.size();++row){const size_t i=matches[row];ImGui::PushID(static_cast<int>(i));if(ImGui::Selectable(definitions[i].label,row==static_cast<size_t>(state.quickSelection)))place(i);ImGui::SameLine();ImGui::TextDisabled("(%s)",definitions[i].category);if(row==static_cast<size_t>(state.quickSelection))ImGui::SetScrollHereY(0.5f);ImGui::PopID();}
            if(!matches.empty()&&ImGui::IsKeyPressed(ImGuiKey_Enter,false))place(matches[static_cast<size_t>(state.quickSelection)]);
            ImGui::EndChild(); ImGui::Separator();
            if(filter.empty()) ImGui::TextDisabled("%llu blocks   type to search   Enter place   Esc cancel",static_cast<unsigned long long>(definitionCount));
            else ImGui::TextDisabled("%llu match(es)   Up/Down choose   Enter place   Esc cancel",static_cast<unsigned long long>(matches.size()));
            if(didPlace)ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }

        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            float bestArea = FLT_MAX;
            const BlockHit* hit = nullptr;
            for (const auto& candidate : hits) if (mouse.x >= candidate.p.x && mouse.x <= candidate.p.x + candidate.s.x && mouse.y >= candidate.p.y && mouse.y <= candidate.p.y + candidate.s.y) {
                const float area = candidate.s.x*candidate.s.y;
                if (area < bestArea) { bestArea = area; hit = &candidate; }
            }
            if (hit) {
                bool overField = false;
                for (const auto& field : inlineFields)
                    if (mouse.x >= field.p.x && mouse.x <= field.p.x+field.w && mouse.y >= field.p.y && mouse.y <= field.p.y+field.h) { overField = true; break; }
                auto* b = findBlock(hit->id);
                if (b) {
                    state.selected = static_cast<int>(b - state.workspace.Blocks().data());
                    if (!overField) {
                        const ImVec2 model = toModel(mouse);
                        if (connected.count(b->id)) state.workspace.Detach(b->id, model.x, model.y);
                        state.draggingBlock = b->id;
                        state.dragOffset = ImVec2(mouse.x - hit->p.x, mouse.y - hit->p.y);
                    }
                }
            }
        }
        if (!state.draggingBlock.empty() && ImGui::IsMouseDown(ImGuiMouseButton_Left) && hovered) {
            auto* dragged = findBlock(state.draggingBlock);
            if (dragged) { const ImVec2 m = toModel(ImVec2(mouse.x-state.dragOffset.x,mouse.y-state.dragOffset.y)); dragged->x = m.x; dragged->y = m.y; state.dirty = true; }
        }
        const BlockHit* snapTarget = nullptr;
        std::string snapInput;
        bool snapIntoBody = false;
        bool snapIntoValue = false;
        ImVec2 snapAnchor(0, 0), snapLanding(0, 0);
        float snapDistance = 30.0f * canvasZoom;
        if (!state.draggingBlock.empty()) {
            auto* source = findBlock(state.draggingBlock);
            std::unordered_set<std::string> assembly;
            std::function<void(const std::string&)> collect = [&](const std::string& id) {
                if (id.empty() || !assembly.insert(id).second) return;
                auto* node = findBlock(id); if (!node) return;
                collect(node->nextId); for (const auto& input : node->inputs) collect(input.second);
            };
            collect(state.draggingBlock);
            const auto* sourceDef=source?absenscraft::FindProcedureDefinition(source->type):nullptr;
            if (source) for (const auto& hit : hits) {
                if (assembly.count(hit.id)) continue;
                auto* candidate = findBlock(hit.id); if (!candidate) continue;
                const auto* candidateDef=absenscraft::FindProcedureDefinition(candidate->type); if(!candidateDef)continue;
                const ImVec2 sourceTop = toScreen(ImVec2(source->x, source->y));
                auto consider = [&](ImVec2 anchor, ImVec2 landing, bool body, bool value, const std::string& input) {
                    const float dx=anchor.x-(sourceTop.x+22.0f*canvasZoom), dy=anchor.y-sourceTop.y;
                    const float distance=std::sqrt(dx*dx+dy*dy);
                    if (distance < snapDistance) { snapDistance=distance; snapTarget=&hit; snapIntoBody=body; snapIntoValue=value; snapInput=input; snapAnchor=anchor; snapLanding=landing; }
                };
                if(sourceDef&&sourceDef->previous&&candidateDef->next&&candidate->nextId.empty())
                    consider(ImVec2(hit.p.x+25.0f*canvasZoom,hit.p.y+hit.s.y),ImVec2(hit.p.x,hit.p.y+hit.s.y),false,false,{});
                for(const auto& socket:valueSockets) if(socket.block==hit.id){
                    const auto occupied=candidate->inputs.find(socket.input);if(occupied!=candidate->inputs.end()&&!occupied->second.empty())continue;
                    if(!sourceDef||!sourceDef->output||!socket.check||std::string(sourceDef->output)=="Any"||std::string(sourceDef->output)==socket.check)
                        consider(socket.anchor,socket.landing,false,true,socket.input);
                }
                if(sourceDef&&sourceDef->previous) for(const auto& socket:statementSockets) if(socket.block==hit.id){const auto body=candidate->inputs.find(socket.input);if(body!=candidate->inputs.end()&&!body->second.empty())continue;consider(socket.anchor,socket.landing,true,false,socket.input);}
            }
            if (snapTarget) {
                dl->AddCircleFilled(snapAnchor,5.0f*canvasZoom,IM_COL32(74,144,217,255));
                dl->AddCircle(snapAnchor,9.0f*canvasZoom,IM_COL32(74,144,217,255),0,2.0f*canvasZoom);
                const auto preview=measureBlock(state.draggingBlock,0);
                dl->AddRectFilled(snapLanding,ImVec2(snapLanding.x+preview.x*canvasZoom,snapLanding.y+preview.y*canvasZoom),IM_COL32(74,144,217,40),4.0f*canvasZoom);
                dl->AddRect(snapLanding,ImVec2(snapLanding.x+preview.x*canvasZoom,snapLanding.y+preview.y*canvasZoom),IM_COL32(74,144,217,180),4.0f*canvasZoom,0,1.5f);
            }
        }
        if (!state.draggingBlock.empty() && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            const std::string sourceId = state.draggingBlock;
            if (snapTarget) {
                if (snapIntoBody || snapIntoValue) state.workspace.ConnectInput(snapTarget->id, snapInput, sourceId);
                else state.workspace.ConnectNext(snapTarget->id, sourceId);
                state.dirty = true;
            }
            state.draggingBlock.clear();
        }
        if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            bool onInlineField = false;
            for (const auto& field : inlineFields)
                if (mouse.x >= field.p.x && mouse.x <= field.p.x+field.w && mouse.y >= field.p.y && mouse.y <= field.p.y+field.h) { onInlineField = true; break; }
            const BlockHit* hit = nullptr; float bestArea = FLT_MAX;
            for (const auto& candidate : hits) if (mouse.x >= candidate.p.x && mouse.x <= candidate.p.x + candidate.s.x && mouse.y >= candidate.p.y && mouse.y <= candidate.p.y + candidate.s.y) {
                const float area = candidate.s.x*candidate.s.y; if (area < bestArea) { bestArea = area; hit = &candidate; }
            }
            if (hit && !onInlineField) removeBlockPreservingInputs(hit->id);
        }
        if(hovered&&!ImGui::GetIO().WantTextInput&&ImGui::GetIO().KeyCtrl&&state.selected>=0&&static_cast<size_t>(state.selected)<state.workspace.Blocks().size()) {
            const std::string selectedId=state.workspace.Blocks()[state.selected].id;
            if(ImGui::IsKeyPressed(ImGuiKey_C,false)){state.clipboard=state.workspace.CopySubtree(selectedId);state.clipboardValid=true;}
            if(ImGui::IsKeyPressed(ImGuiKey_X,false)){state.clipboard=state.workspace.CopySubtree(selectedId);state.clipboardValid=true;state.workspace.RemoveSubtree(selectedId);state.selected=-1;state.draggingBlock.clear();state.dirty=true;}
            if(ImGui::IsKeyPressed(ImGuiKey_D,false)){const auto* selected=findBlock(selectedId);const ImVec2 at=selected?ImVec2(selected->x+28.0f,selected->y+28.0f):toModel(mouse);state.clipboard=state.workspace.CopySubtree(selectedId);state.clipboardValid=true;const std::string duplicate=state.workspace.PasteSubtree(state.clipboard,at.x,at.y);if(!duplicate.empty()){const auto& blocks=state.workspace.Blocks();const auto it=std::find_if(blocks.begin(),blocks.end(),[&](const auto& b){return b.id==duplicate;});state.selected=static_cast<int>(it-blocks.begin());state.dirty=true;}}
            if(ImGui::IsKeyPressed(ImGuiKey_V,false)&&state.clipboardValid){const ImVec2 at=toModel(mouse);const std::string pasted=state.workspace.PasteSubtree(state.clipboard,at.x,at.y);if(!pasted.empty()){const auto& blocks=state.workspace.Blocks();const auto it=std::find_if(blocks.begin(),blocks.end(),[&](const auto& b){return b.id==pasted;});state.selected=static_cast<int>(it-blocks.begin());state.dirty=true;}}
            if(ImGui::IsKeyPressed(ImGuiKey_Delete,false)){removeBlockPreservingInputs(selectedId);state.selected=-1;}
        }
        ImGui::SetWindowFontScale(canvasZoom);
        for (const auto& field : inlineFields) {
            auto* block = findBlock(field.id); if (!block) continue;
            ImGui::SetCursorScreenPos(field.p); ImGui::SetNextItemWidth(field.w);
            ImGui::PushID(field.id.c_str()); ImGui::PushID(field.key);
            const float verticalPadding=std::max(0.0f,(field.h-ImGui::GetFontSize())*0.5f);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(5.0f*canvasZoom,verticalPadding));
            ImGui::PushStyleColor(ImGuiCol_FrameBg,IM_COL32(245,246,248,255));
            ImGui::PushStyleColor(ImGuiCol_FrameBgHovered,IM_COL32(255,255,255,255));
            ImGui::PushStyleColor(ImGuiCol_FrameBgActive,IM_COL32(255,255,255,255));
            ImGui::PushStyleColor(ImGuiCol_Text,IM_COL32(30,32,36,255));
            if (field.dropdown) {
                std::string op = block->fields[field.key].StringOr(field.defaultValue ? field.defaultValue : "");
                if (ImGui::BeginCombo("##inline",op.c_str(),ImGuiComboFlags_NoArrowButton)) {
                    for (int i=0;i<field.optionCount;++i) { const char* choice=field.options[i]; if (ImGui::Selectable(choice,op==choice)) { block->fields[field.key]=choice; state.dirty=true; } }
                    ImGui::EndCombo();
                }
            } else if (field.number) {
                double fallback=0.0;if(field.defaultValue){try{fallback=std::stod(field.defaultValue);}catch(...){}}
                double value=block->fields[field.key].NumberOr(fallback);
                if (ImGui::InputDouble("##inline",&value,0.0,0.0,"%.4g")) { block->fields[field.key]=value; state.dirty=true; }
            } else {
                std::string value=block->fields[field.key].StringOr(field.defaultValue ? field.defaultValue : "");
                char text[256]{}; std::snprintf(text,sizeof(text),"%s",value.c_str());
                if (ImGui::InputText("##inline",text,sizeof(text))) { block->fields[field.key]=std::string(text); state.dirty=true; }
            }
            ImGui::PopStyleColor(4); ImGui::PopStyleVar();
            ImGui::PopID(); ImGui::PopID();
        }
        ImGui::SetWindowFontScale(1.0f);
        if (state.workspace.Blocks().empty()) dl->AddText(ImVec2(origin.x + 25, origin.y + 25), IM_COL32(178, 190, 200, 255), "Right-click the canvas to find and place your first block.");
        ImGui::SetCursorScreenPos(origin); ImGui::Dummy(avail);
        ImGui::EndChild();
        ImGui::Separator(); ImGui::TextDisabled("%s   ·   %llu blocks   ·   Ctrl+C/X/V/D copy/cut/paste/duplicate   ·   Delete or double-click to remove", state.message.c_str(), static_cast<unsigned long long>(state.workspace.Blocks().size()));
        ImGui::End();
    }

    struct VoxelEditorState
    {
        absenscraft::VoxelModel model;
        absenscraft::VoxelViewportState viewport;
        std::filesystem::path path;
        std::string message = "Starter voxel model loaded.";
        bool dirty = false;
        char materialName[96] = "New Material";
        int gridInput[3]{16,16,16};
        int originInput[3]{-8,0,-8};
        uint64_t boundsRevision = UINT64_MAX;
        absenscraft::VoxelBounds cachedBounds;

        VoxelEditorState() : model(absenscraft::VoxelModel::Create("starter-model", "Starter Model", {16,16,16}))
        {
            std::vector<absenscraft::VoxelEdit> edits;
            for(int z=4;z<12;++z) for(int x=4;x<12;++x) for(int y=0;y<2;++y) edits.push_back({{x,y,z},1});
            for(int y=2;y<7;++y) for(int x=6;x<10;++x) for(int z=6;z<10;++z) edits.push_back({{x,y,z},1});
            model.ApplyBatch(edits);
            model.SetOrigin({-8,0,-8});
            model.ClearHistory();
        }
    };

    std::filesystem::path ChooseVoxelFile(HWND owner, bool save, const wchar_t* filter, const wchar_t* defaultExtension)
    {
        wchar_t fileName[32768]{};
        OPENFILENAMEW dialog{};
        dialog.lStructSize = sizeof(dialog);
        dialog.hwndOwner = owner;
        dialog.lpstrFilter = filter;
        dialog.lpstrFile = fileName;
        dialog.nMaxFile = static_cast<DWORD>(sizeof(fileName) / sizeof(fileName[0]));
        dialog.lpstrDefExt = defaultExtension;
        dialog.Flags = OFN_EXPLORER | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
        const BOOL chosen = save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog);
        // The modal dialog eats the key-up for Ctrl/O, so ImGui would still see them held and reopen the dialog every frame.
        ImGui::GetIO().ClearInputKeys();
        return chosen ? std::filesystem::path(fileName) : std::filesystem::path{};
    }

    bool ChooseMinecraftProject(HWND owner, absenscraft::MinecraftDevProject& project, std::string& message)
    {
        const auto buildFile = ChooseVoxelFile(owner, false,
            L"Project file (build.gradle;build.gradle.kts;game.json)\0build.gradle;build.gradle.kts;game.json\0All Files\0*.*\0\0", L"gradle");
        return !buildFile.empty() && project.Open(buildFile.parent_path(), message);
    }

    bool ConfirmDiscard(HWND owner, VoxelEditorState& editor)
    {
        if(!editor.dirty) return true;
        const int answer=MessageBoxW(owner,L"This model has unsaved changes. Save them before continuing?",L"Unsaved voxel model",MB_YESNOCANCEL|MB_ICONWARNING);
        if(answer==IDCANCEL) return false;
        if(answer==IDNO) return true;
        std::filesystem::path path=editor.path;
        if(path.empty()) path=ChooseVoxelFile(owner,true,L"AbsensCraft Voxel Model (*.acvox)\0*.acvox\0All Files\0*.*\0\0",L"acvox");
        if(path.empty()) return false;
        try { editor.model.Save(path);editor.path=path;editor.dirty=false;editor.message="Model saved.";return true; }
        catch(const std::exception& error) { editor.message=error.what();return false; }
    }

    // Lazy, shallow file tree for the Content Browser. Skips build output and tool folders.
    void DrawProjectTree(const std::filesystem::path& directory, int depth)
    {
        std::error_code error;
        std::vector<std::filesystem::directory_entry> entries;
        for (const auto& entry : std::filesystem::directory_iterator(directory, error)) entries.push_back(entry);
        std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b)
        {
            const bool aDir = a.is_directory(), bDir = b.is_directory();
            return aDir != bDir ? aDir : a.path().filename() < b.path().filename();
        });
        for (const auto& entry : entries)
        {
            const std::string name = entry.path().filename().string();
            if (entry.is_directory())
            {
                if (name == "build" || name == ".git" || name == ".gradle" || name == "run" || name == ".idea" || depth > 8) continue;
                const bool open = ImGui::TreeNodeEx(name.c_str(), depth == 0 ? ImGuiTreeNodeFlags_DefaultOpen : 0);
                if (open) { DrawProjectTree(entry.path(), depth + 1); ImGui::TreePop(); }
            }
            else
            {
                ImGui::TreeNodeEx(name.c_str(), ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
            }
        }
    }

    void BuildDefaultDockLayout(ImGuiID dockspaceId, const ImVec2& size)
    {
        ImGui::DockBuilderRemoveNode(dockspaceId);
        ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dockspaceId, size);
        ImGuiID centerId = dockspaceId;
        ImGuiID rightId = 0, bottomId = 0, rightTopId = 0, rightBottomId = 0;
        ImGui::DockBuilderSplitNode(centerId, ImGuiDir_Right, 0.25f, &rightId, &centerId);
        ImGui::DockBuilderSplitNode(centerId, ImGuiDir_Down, 0.26f, &bottomId, &centerId);
        ImGui::DockBuilderSplitNode(rightId, ImGuiDir_Down, 0.50f, &rightBottomId, &rightTopId);
        ImGui::DockBuilderDockWindow("Content Browser", centerId);
        ImGui::DockBuilderDockWindow("Procedure Editor", centerId);
        ImGui::DockBuilderDockWindow("Voxel Viewport", centerId);
        ImGui::DockBuilderDockWindow("Package Setup", centerId);
        ImGui::DockBuilderDockWindow("Details / Inspector", rightTopId);
        ImGui::DockBuilderDockWindow("Project Settings", rightBottomId);
        ImGui::DockBuilderDockWindow("Output Log", bottomId);
        ImGui::DockBuilderDockWindow("Diagnostics", bottomId);
        ImGui::DockBuilderDockWindow("Build / Package", bottomId);
        ImGui::DockBuilderFinish(dockspaceId);
    }

    void StartMetadataRefresh(SetupUiState& state)
    {
        if (state.metadataLoading || state.planLoading || state.downloadLoading) return;
        const std::string requestedGame = state.gameVersion;
        const auto requestedLoader = state.loader;
        state.metadataLoading = true;
        state.selectedOptionsAreCurrent = false;
        state.hasPlan = false;
        state.metadataJob = std::async(std::launch::async, [requestedGame, requestedLoader]
        {
            return absenscraft::FetchMetadata(requestedGame, requestedLoader);
        });
    }

    const absenscraft::GameVersion* FindSelectedGame(const SetupUiState& state)
    {
        for (const auto& game : state.metadata.gameVersions)
            if (game.id == state.gameVersion) return &game;
        return nullptr;
    }

    const absenscraft::LoaderVersion* FindSelectedLoaderVersion(const SetupUiState& state)
    {
        for (const auto& version : state.metadata.loaderVersions)
            if (version.version == state.loaderVersion) return &version;
        return nullptr;
    }

    void PollSetupJobs(SetupUiState& state)
    {
        using namespace std::chrono_literals;
        if (state.metadataLoading && state.metadataJob.valid() && state.metadataJob.wait_for(0ms) == std::future_status::ready)
        {
            state.metadata = state.metadataJob.get();
            state.metadataLoading = false;
            state.hasMetadata = true;
            if (!FindSelectedGame(state))
                state.gameVersion = state.metadata.latestRelease;
            state.loaderVersion.clear();
            if (!state.metadata.loaderVersions.empty())
            {
                const auto stable = std::find_if(state.metadata.loaderVersions.begin(), state.metadata.loaderVersions.end(),
                    [](const auto& version) { return version.stable; });
                state.loaderVersion = stable != state.metadata.loaderVersions.end()
                    ? stable->version : state.metadata.loaderVersions.front().version;
                state.selectedOptionsAreCurrent = true;
            }
        }
        if (state.planLoading && state.planJob.valid() && state.planJob.wait_for(0ms) == std::future_status::ready)
        {
            state.plan = state.planJob.get();
            state.planLoading = false;
            state.hasPlan = true;
        }
        if (state.downloadLoading && state.downloadJob.valid() && state.downloadJob.wait_for(0ms) == std::future_status::ready)
        {
            state.downloadResult = state.downloadJob.get();
            state.downloadLoading = false;
            state.hasDownloadResult = true;
        }
    }

    void DrawSetupPanel(SetupUiState& state, bool& open)
    {
        PollSetupJobs(state);
        if (!ImGui::Begin("Package Setup", &open))
        {
            ImGui::End();
            return;
        }

        ImGui::TextUnformatted("Choose the exact game and loader target for this setup workflow.");
        ImGui::TextDisabled("This separate setup choice does not change the loader of the open Gradle project.");
        ImGui::TextDisabled("Metadata refresh and plan preview are explicit. Files download only after you approve the reviewed list.");
        ImGui::Separator();

        ImGui::BeginDisabled(state.metadataLoading || state.planLoading || state.downloadLoading);
        static const char* loaderNames[] = {"Vanilla", "Fabric", "Forge", "NeoForge"};
        int loaderIndex = static_cast<int>(state.loader);
        if (ImGui::BeginCombo("Loader", loaderNames[loaderIndex]))
        {
            for (int i = 0; i < IM_ARRAYSIZE(loaderNames); ++i)
            {
                const bool selected = loaderIndex == i;
                if (ImGui::Selectable(loaderNames[i], selected))
                {
                    state.loader = static_cast<absenscraft::LoaderKind>(i);
                    state.selectedOptionsAreCurrent = false;
                    state.loaderVersion.clear();
                    state.hasPlan = false;
                }
                if (selected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }

        const char* selectedGameLabel = state.gameVersion.empty() ? "Select a Minecraft version" : state.gameVersion.c_str();
        if (ImGui::BeginCombo("Minecraft", selectedGameLabel))
        {
            for (const auto& game : state.metadata.gameVersions)
            {
                const bool selected = state.gameVersion == game.id;
                const std::string label = game.id + (game.type == "snapshot" ? "  [Snapshot]" : "  [Release]");
                if (ImGui::Selectable(label.c_str(), selected))
                {
                    state.gameVersion = game.id;
                    state.selectedOptionsAreCurrent = false;
                    state.loaderVersion.clear();
                    state.hasPlan = false;
                }
                if (selected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        if (!state.metadata.latestRelease.empty())
            ImGui::TextDisabled("Latest Minecraft release: %s", state.metadata.latestRelease.c_str());

        ImGui::BeginDisabled(state.metadataLoading || state.planLoading || state.downloadLoading);
        if (ImGui::Button("Refresh live versions and loader options"))
            StartMetadataRefresh(state);
        ImGui::EndDisabled();

        if (state.metadataLoading)
            ImGui::Text("Fetching official metadata...");
        else if (!state.hasMetadata)
            ImGui::TextDisabled("No metadata fetched yet.");
        else
        {
            if (!state.metadata.source.empty())
                ImGui::Text("Metadata source: %s", state.metadata.source.c_str());
            if (!state.metadata.error.empty())
                ImGui::TextWrapped("Metadata note: %s", state.metadata.error.c_str());

            if (state.loader == absenscraft::LoaderKind::NeoForge)
            {
                ImGui::Separator();
                ImGui::TextUnformatted("Choose a NeoForge version manually");
                ImGui::TextWrapped("Compatibility metadata may be unavailable. Enter the version you want from NeoForge's download page; AbsensCraft will prepare the official installer download without blocking your choice or claiming compatibility.");
                if (ImGui::InputText("NeoForge version", state.manualNeoForgeVersion, sizeof(state.manualNeoForgeVersion)))
                    state.hasPlan = false;
            }

            if (state.selectedOptionsAreCurrent && !state.metadata.loaderVersions.empty())
            {
                const char* selectedLoaderLabel = state.loaderVersion.empty() ? "Select a loader version" : state.loaderVersion.c_str();
                if (ImGui::BeginCombo("Loader version", selectedLoaderLabel))
                {
                    for (const auto& version : state.metadata.loaderVersions)
                    {
                        const bool selected = state.loaderVersion == version.version;
                        const std::string label = version.version + "  [" + version.channel + "]";
                        if (ImGui::Selectable(label.c_str(), selected))
                        {
                            state.loaderVersion = version.version;
                            state.hasPlan = false;
                        }
                        if (selected) ImGui::SetItemDefaultFocus();
                    }
                    ImGui::EndCombo();
                }
            }
            else if (!state.gameVersion.empty() && state.loader != absenscraft::LoaderKind::NeoForge)
                ImGui::TextDisabled("Refresh after changing the game or loader to check compatible versions.");
            else if (state.loader == absenscraft::LoaderKind::NeoForge)
                ImGui::TextDisabled("No verified compatibility list is available. Your manual version choice remains available.");

            const auto* game = FindSelectedGame(state);
            const auto* selectedLoader = FindSelectedLoaderVersion(state);
            const bool manualNeoForgeVersionValid = state.loader == absenscraft::LoaderKind::NeoForge &&
                state.manualNeoForgeVersion[0] != '\0' &&
                std::isalnum(static_cast<unsigned char>(state.manualNeoForgeVersion[0])) &&
                std::all_of(state.manualNeoForgeVersion, state.manualNeoForgeVersion + std::strlen(state.manualNeoForgeVersion),
                    [](unsigned char ch) { return std::isalnum(ch) || ch == '.' || ch == '-' || ch == '+' || ch == '_'; });
            const bool missingLoaderChoice = state.loader == absenscraft::LoaderKind::NeoForge
                ? !manualNeoForgeVersionValid : (!state.selectedOptionsAreCurrent || !selectedLoader);
            ImGui::BeginDisabled(state.metadataLoading || state.planLoading || state.downloadLoading || !game || missingLoaderChoice);
            if (ImGui::Button("Build download plan preview"))
            {
                const auto gameCopy = *game;
                const auto loader = state.loader;
                const std::string version = state.loader == absenscraft::LoaderKind::NeoForge
                    ? state.manualNeoForgeVersion : state.loaderVersion;
                state.planLoading = true;
                state.hasPlan = false;
                state.planJob = std::async(std::launch::async, [gameCopy, loader, version]
                {
                    return absenscraft::CreateInstallPlan(gameCopy, loader, version);
                });
            }
            ImGui::EndDisabled();
        }

        if (state.planLoading)
            ImGui::Text("Preparing the download plan...");
        else if (state.hasPlan)
        {
            ImGui::Separator();
            ImGui::TextUnformatted("Download plan preview");
            if (!state.plan.error.empty())
                ImGui::TextWrapped("Plan unavailable: %s", state.plan.error.c_str());
            else
            {
                ImGui::BulletText("Minecraft Java %s (%s)", state.plan.gameVersion.c_str(), state.plan.gameType.c_str());
                ImGui::BulletText("Loader: %s %s", state.plan.loaderName.c_str(), state.plan.loaderVersion.c_str());
                if (state.loader == absenscraft::LoaderKind::NeoForge)
                    ImGui::TextColored(ImVec4(0.92f, 0.70f, 0.30f, 1.0f), "Manually selected version. Minecraft compatibility was not verified by metadata.");
                if (!state.plan.loaderArtifact.empty())
                    ImGui::TextWrapped("Loader artifact: %s", state.plan.loaderArtifact.c_str());
                if (!state.plan.loaderArtifactUrl.empty())
                    ImGui::TextWrapped("Loader metadata/artifact source: %s", state.plan.loaderArtifactUrl.c_str());
                if (!state.plan.javaMajor.empty())
                    ImGui::BulletText("Required Java major version: %s", state.plan.javaMajor.c_str());
                unsigned long long knownBytes = 0;
                for (const auto& artifact : state.plan.artifacts) knownBytes += artifact.size;
                ImGui::BulletText("Planned artifact files: %llu", static_cast<unsigned long long>(state.plan.artifacts.size()));
                ImGui::BulletText("Known download size: %.1f MiB", static_cast<double>(knownBytes) / (1024.0 * 1024.0));
                ImGui::BulletText("Mojang library entries before platform filtering: %llu", static_cast<unsigned long long>(state.plan.libraryCount));
                if (ImGui::BeginTable("PlannedArtifacts", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 240)))
                {
                    ImGui::TableSetupColumn("Artifact", ImGuiTableColumnFlags_WidthFixed, 260.0f);
                    ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 80.0f);
                    ImGui::TableSetupColumn("SHA-1", ImGuiTableColumnFlags_WidthFixed, 150.0f);
                    ImGui::TableSetupColumn("Source", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableHeadersRow();
                    ImGuiListClipper clipper;
                    clipper.Begin(static_cast<int>(state.plan.artifacts.size()), ImGui::GetTextLineHeightWithSpacing());
                    while (clipper.Step())
                    {
                        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row)
                        {
                            const auto& artifact = state.plan.artifacts[static_cast<size_t>(row)];
                            ImGui::TableNextRow();
                            ImGui::TableSetColumnIndex(0);
                            ImGui::TextUnformatted(artifact.name.c_str());
                            if (ImGui::IsItemHovered())
                                ImGui::SetTooltip("%s%s", artifact.purpose.c_str(), artifact.platformSpecific ? " (Windows)" : "");
                            ImGui::TableSetColumnIndex(1);
                            if (artifact.size > 0)
                                ImGui::Text("%.1f MiB", static_cast<double>(artifact.size) / (1024.0 * 1024.0));
                            else
                                ImGui::TextDisabled("unknown");
                            ImGui::TableSetColumnIndex(2);
                            ImGui::TextUnformatted(artifact.sha1.empty() ? "Resolved before download" : artifact.sha1.c_str());
                            ImGui::TableSetColumnIndex(3);
                            ImGui::TextUnformatted(artifact.url.c_str());
                            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", artifact.url.c_str());
                        }
                    }
                    ImGui::EndTable();
                }
                ImGui::TextWrapped("Metadata sources: %s", state.plan.source.c_str());
                ImGui::TextColored(ImVec4(0.45f, 0.82f, 0.58f, 1.0f), "Preview only. Downloads start only when you click the button below.");
                ImGui::TextDisabled("Files are SHA-1 checked before saving. This downloads the listed files and resolved game assets to the AbsensCraft cache; it does not install them.");
                ImGui::BeginDisabled(state.downloadLoading || state.plan.artifacts.empty() || !state.plan.error.empty());
                if (ImGui::Button("Download reviewed artifacts"))
                {
                    wchar_t localAppData[MAX_PATH]{};
                    const DWORD chars = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH);
                    if (chars == 0 || chars >= MAX_PATH)
                    {
                        state.downloadResult.error = "Windows did not provide a usable Local AppData path.";
                        state.hasDownloadResult = true;
                    }
                    else
                    {
                        const auto planCopy = state.plan;
                        const std::filesystem::path root = std::filesystem::path(localAppData) / L"AbsensCraft" / L"downloads";
                        const auto progress = state.completedArtifacts;
                        state.completedArtifacts->store(0);
                        state.downloadLoading = true;
                        state.hasDownloadResult = false;
                        state.downloadJob = std::async(std::launch::async, [planCopy, root, progress]
                        {
                            return absenscraft::DownloadPlannedArtifacts(planCopy, root, *progress);
                        });
                    }
                }
                ImGui::EndDisabled();
                if (state.downloadLoading)
                    ImGui::Text("Resolving hashes and downloading: %llu / %llu",
                        static_cast<unsigned long long>(state.completedArtifacts->load()),
                        static_cast<unsigned long long>(state.plan.artifacts.size()));
                if (state.hasDownloadResult)
                {
                    if (!state.downloadResult.error.empty())
                        ImGui::TextWrapped("Download stopped: %s", state.downloadResult.error.c_str());
                    else
                        ImGui::TextWrapped("Verified files: %llu downloaded, %llu already cached. Location: %s",
                            static_cast<unsigned long long>(state.downloadResult.downloaded),
                            static_cast<unsigned long long>(state.downloadResult.alreadyCached),
                            state.downloadResult.directory.string().c_str());
                }
            }
        }
        ImGui::End();
    }
}

// Data
static ID3D11Device*            g_pd3dDevice = nullptr;
static ID3D11DeviceContext*     g_pd3dDeviceContext = nullptr;
static IDXGISwapChain*          g_pSwapChain = nullptr;
static bool                     g_SwapChainOccluded = false;
static UINT                     g_ResizeWidth = 0, g_ResizeHeight = 0;
static ID3D11RenderTargetView*  g_mainRenderTargetView = nullptr;
// Forward declarations of helper functions
bool CreateDeviceD3D(HWND hWnd);
void CleanupDeviceD3D();
void CreateRenderTarget();
void CleanupRenderTarget();
LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

// Main code
int main(int argc, char** argv)
{
    if(argc>1 && std::string(argv[1])=="--agent")
        return absenscraft::RunAgentProtocol(std::cin,std::cout);
    std::filesystem::path startupProject;
    int wideArgc = 0;
    LPWSTR* wideArgv = CommandLineToArgvW(GetCommandLineW(), &wideArgc);
    if (wideArgv)
    {
        for (int i = 1; i + 1 < wideArgc; ++i)
            if (std::wstring(wideArgv[i]) == L"--project") startupProject = wideArgv[++i];
        LocalFree(wideArgv);
    }
    // Make process DPI aware and obtain main monitor scale
    ImGui_ImplWin32_EnableDpiAwareness();
    float main_scale = ImGui_ImplWin32_GetDpiScaleForMonitor(::MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY));

    // Create application window
    WNDCLASSEXW wc = { sizeof(wc), CS_CLASSDC, WndProc, 0L, 0L, GetModuleHandle(nullptr), nullptr, nullptr, nullptr, nullptr, L"AbsensCraftWindow", nullptr };
    wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(101));
    wc.hIconSm = wc.hIcon;
    ::RegisterClassExW(&wc);
    HWND hwnd = ::CreateWindowW(wc.lpszClassName, L"AbsensCraft " ABSENSCRAFT_VERSION, WS_OVERLAPPEDWINDOW, 100, 100, (int)(1440 * main_scale), (int)(900 * main_scale), nullptr, nullptr, wc.hInstance, nullptr);

    // Initialize Direct3D
    if (!CreateDeviceD3D(hwnd))
    {
        CleanupDeviceD3D();
        ::UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 1;
    }

    // Show the window
    ::ShowWindow(hwnd, SW_SHOWDEFAULT);
    ::UpdateWindow(hwnd);

    // Setup Dear ImGui context
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); (void)io;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;     // Enable Keyboard Controls
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;      // Enable Gamepad Controls
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;         // Enable Docking
    io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;       // Enable Multi-Viewport / Platform Windows
    //io.ConfigViewportsNoAutoMerge = true;
    //io.ConfigViewportsNoTaskBarIcon = true;
    //io.ConfigDockingAlwaysTabBar = true;
    //io.ConfigDockingTransparentPayload = true;

    // Setup Dear ImGui style
    ImGui::StyleColorsDark();
    {
        ImGuiStyle& customStyle = ImGui::GetStyle();
        customStyle.WindowRounding = 6.0f;
        customStyle.FrameRounding = 4.0f;
        customStyle.PopupRounding = 4.0f;
        customStyle.ScrollbarRounding = 6.0f;
        customStyle.GrabRounding = 4.0f;
        customStyle.FrameBorderSize = 1.0f;
        ImVec4* colors = customStyle.Colors;
        colors[ImGuiCol_WindowBg] = ImVec4(0.075f, 0.084f, 0.102f, 1.00f);
        colors[ImGuiCol_ChildBg] = ImVec4(0.060f, 0.068f, 0.084f, 1.00f);
        colors[ImGuiCol_FrameBg] = ImVec4(0.13f, 0.15f, 0.18f, 1.00f);
        colors[ImGuiCol_FrameBgHovered] = ImVec4(0.18f, 0.23f, 0.27f, 1.00f);
        colors[ImGuiCol_FrameBgActive] = ImVec4(0.20f, 0.28f, 0.31f, 1.00f);
        colors[ImGuiCol_TitleBg] = ImVec4(0.055f, 0.063f, 0.078f, 1.00f);
        colors[ImGuiCol_TitleBgActive] = ImVec4(0.085f, 0.12f, 0.14f, 1.00f);
        colors[ImGuiCol_MenuBarBg] = ImVec4(0.055f, 0.063f, 0.078f, 1.00f);
        colors[ImGuiCol_Header] = ImVec4(0.13f, 0.25f, 0.24f, 1.00f);
        colors[ImGuiCol_HeaderHovered] = ImVec4(0.16f, 0.36f, 0.32f, 1.00f);
        colors[ImGuiCol_HeaderActive] = ImVec4(0.18f, 0.42f, 0.36f, 1.00f);
        colors[ImGuiCol_Button] = ImVec4(0.13f, 0.25f, 0.24f, 1.00f);
        colors[ImGuiCol_ButtonHovered] = ImVec4(0.16f, 0.36f, 0.32f, 1.00f);
        colors[ImGuiCol_ButtonActive] = ImVec4(0.18f, 0.42f, 0.36f, 1.00f);
        colors[ImGuiCol_CheckMark] = ImVec4(0.40f, 0.80f, 0.64f, 1.00f);
        colors[ImGuiCol_SliderGrab] = ImVec4(0.31f, 0.68f, 0.53f, 1.00f);
        colors[ImGuiCol_SliderGrabActive] = ImVec4(0.40f, 0.80f, 0.64f, 1.00f);
        colors[ImGuiCol_Tab] = ImVec4(0.08f, 0.12f, 0.14f, 1.00f);
        colors[ImGuiCol_TabHovered] = ImVec4(0.17f, 0.34f, 0.30f, 1.00f);
        colors[ImGuiCol_TabSelected] = ImVec4(0.12f, 0.22f, 0.22f, 1.00f);
        colors[ImGuiCol_DockingPreview] = ImVec4(0.28f, 0.70f, 0.56f, 0.55f);
        colors[ImGuiCol_DockingEmptyBg] = ImVec4(0.055f, 0.063f, 0.078f, 1.00f);
    }
    //ImGui::StyleColorsLight();

    // Setup scaling
    ImGuiStyle& style = ImGui::GetStyle();
    style.ScaleAllSizes(main_scale);        // Bake a fixed style scale. (until we have a solution for dynamic style scaling, changing this requires resetting Style + calling this again)
    style.FontScaleDpi = main_scale;        // Set initial font scale. (in docking branch: using io.ConfigDpiScaleFonts=true automatically overrides this for every window depending on the current monitor)
    io.ConfigDpiScaleFonts = true;          // [Experimental] Automatically overwrite style.FontScaleDpi in Begin() when Monitor DPI changes. This will scale fonts but _NOT_ scale sizes/padding for now.
    io.ConfigDpiScaleViewports = true;      // [Experimental] Scale Dear ImGui and Platform Windows when Monitor DPI changes.

    // When viewports are enabled we tweak WindowRounding/WindowBg so platform windows can look identical to regular ones.
    if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
    {
        style.WindowRounding = 0.0f;
        style.Colors[ImGuiCol_WindowBg].w = 1.0f;
    }

    // Setup Platform/Renderer backends
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);

    // Load Fonts
    // - If fonts are not explicitly loaded, Dear ImGui will select an embedded font: either AddFontDefaultVector() or AddFontDefaultBitmap().
    //   This selection is based on (style.FontSizeBase * style.FontScaleMain * style.FontScaleDpi) reaching a small threshold.
    // - You can load multiple fonts and use ImGui::PushFont()/PopFont() to select them.
    // - If a file cannot be loaded, AddFont functions will return a nullptr. Please handle those errors in your code (e.g. use an assertion, display an error and quit).
    // - Read 'docs/FONTS.md' for more instructions and details.
    // - Use '#define IMGUI_ENABLE_FREETYPE' in your imconfig file to use FreeType for higher quality font rendering.
    // - Remember that in C/C++ if you want to include a backslash \ in a string literal you need to write a double backslash \\ !
    //style.FontSizeBase = 20.0f;
    //io.Fonts->AddFontDefaultVector();
    //io.Fonts->AddFontDefaultBitmap();
    //io.Fonts->AddFontFromFileTTF("c:\\Windows\\Fonts\\segoeui.ttf");
    //io.Fonts->AddFontFromFileTTF("../../misc/fonts/DroidSans.ttf");
    //io.Fonts->AddFontFromFileTTF("../../misc/fonts/Roboto-Medium.ttf");
    //io.Fonts->AddFontFromFileTTF("../../misc/fonts/Cousine-Regular.ttf");
    //ImFont* font = io.Fonts->AddFontFromFileTTF("c:\\Windows\\Fonts\\ArialUni.ttf");
    //IM_ASSERT(font != nullptr);

    // Our state
    SetupUiState setupState;
    EditorUiState editorState;
    ProcedureUiState procedureState;
    absenscraft::WorldPreviewPanelState worldPreviewState;
    VoxelEditorState voxelState;
    absenscraft::MinecraftDevProject minecraftProject;
    auto loadWorldProcedure = [&]()
    {
        if (!minecraftProject.IsOpen() || minecraftProject.DetectedTarget() != "AbsensCraft") return;
        const auto path = minecraftProject.Root() / "procedures" / "ghostpunk.acproc";
        std::error_code error;
        if (!std::filesystem::is_regular_file(path, error)) return;
        try
        {
            procedureState.workspace = absenscraft::BlockWorkspace::Load(path);
            procedureState.path = path;
            procedureState.dirty = false;
            procedureState.selected = -1;
            procedureState.message = "GhostPunk procedure loaded.";
            editorState.workspace = true;
        }
        catch (const std::exception& error)
        {
            editorState.message += std::string(" ") + error.what();
        }
    };
    if (!startupProject.empty())
    {
        std::string message;
        if (!minecraftProject.Open(startupProject, message))
            editorState.message = message;
        else
        {
            editorState.projectSettings = true;
            editorState.buildPackage = true;
            editorState.message = message;
            loadWorldProcedure();
        }
    }
    g_runtimeInput = &voxelState.viewport.runtime.Input();
    bool show_demo_window = false;
    bool show_about = false;
    bool requestNewModel = false, requestOpenModel = false, requestSaveModel = false, requestSaveAs = false, requestExportObj = false;
    ImVec4 clear_color = ImVec4(0.075f, 0.082f, 0.095f, 1.00f);

    // Main loop
    bool done = false;
    auto openMinecraftProject = [&]()
    {
        std::string message;
        if (ChooseMinecraftProject(hwnd, minecraftProject, message))
        {
            editorState.projectSettings = true;
            editorState.buildPackage = true;
            editorState.message = message;
            loadWorldProcedure();
        }
        else if (!message.empty()) editorState.message = message;
    };
    while (!done)
    {
        minecraftProject.RefreshTaskState();
        // Poll and handle messages (inputs, window resize, etc.)
        // See the WndProc() function below for our to dispatch events to the Win32 backend.
        MSG msg;
        while (::PeekMessage(&msg, nullptr, 0U, 0U, PM_REMOVE))
        {
            if(msg.message==WM_CLOSE && !ConfirmDiscard(hwnd,voxelState)) continue;
            ::TranslateMessage(&msg);
            ::DispatchMessage(&msg);
            if (msg.message == WM_QUIT)
                done = true;
        }
        if (done)
            break;

        // Handle window being minimized or screen locked
        if (g_SwapChainOccluded && g_pSwapChain->Present(0, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED)
        {
            ::Sleep(10);
            continue;
        }
        g_SwapChainOccluded = false;

        // Handle window resize (we don't resize directly in the WM_SIZE handler)
        if (g_ResizeWidth != 0 && g_ResizeHeight != 0)
        {
            CleanupRenderTarget();
            g_pSwapChain->ResizeBuffers(0, g_ResizeWidth, g_ResizeHeight, DXGI_FORMAT_UNKNOWN, 0);
            g_ResizeWidth = g_ResizeHeight = 0;
            CreateRenderTarget();
        }

        // Start the Dear ImGui frame
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        voxelState.viewport.runtime.Advance(ImGui::GetIO().DeltaTime);
        voxelState.viewport.runtime.Input().EndFrame();

        if (show_demo_window)
            ImGui::ShowDemoWindow(&show_demo_window);

        if (ImGui::BeginMainMenuBar())
        {
            if (ImGui::BeginMenu("File"))
            {
                if(ImGui::MenuItem("New Voxel Model...","Ctrl+N")) requestNewModel=true;
                if(ImGui::MenuItem("Open Voxel Model...","Ctrl+O")) requestOpenModel=true;
                if(ImGui::MenuItem("Open Minecraft Project...","Ctrl+Shift+O")) openMinecraftProject();
                ImGui::Separator();
                if(ImGui::MenuItem("Save","Ctrl+S")) requestSaveModel=true;
                if(ImGui::MenuItem("Save As...")) requestSaveAs=true;
                if(ImGui::MenuItem("Export OBJ...")) requestExportObj=true;
                ImGui::Separator();
                if (ImGui::MenuItem("Exit")) ::PostMessageW(hwnd, WM_CLOSE, 0, 0);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Window"))
            {
                if (ImGui::BeginMenu("Panels"))
                {
                    ImGui::MenuItem("Procedure Editor", nullptr, &editorState.workspace);
                    ImGui::MenuItem("Voxel Viewport", nullptr, &editorState.voxelViewport);
                    ImGui::MenuItem("Package Setup", nullptr, &editorState.packageSetup);
                    ImGui::MenuItem("Details / Inspector", nullptr, &editorState.inspector);
                    ImGui::MenuItem("Content Browser", nullptr, &editorState.contentBrowser);
                    ImGui::MenuItem("Project Settings", nullptr, &editorState.projectSettings);
                    ImGui::MenuItem("Output Log", nullptr, &editorState.outputLog);
                    ImGui::MenuItem("Diagnostics", nullptr, &editorState.diagnostics);
                    ImGui::MenuItem("Build / Package", nullptr, &editorState.buildPackage);
                    ImGui::MenuItem("Status", nullptr, &editorState.status);
                    ImGui::EndMenu();
                }
                if (ImGui::MenuItem("Restore Default Layout")) editorState.resetLayout = true;
                ImGui::Separator();
                ImGui::MenuItem("ImGui Demo", nullptr, &show_demo_window);
                ImGui::MenuItem("About AbsensCraft", nullptr, &show_about);
                ImGui::EndMenu();
            }
            ImGui::Separator();
            ImGui::TextDisabled("ABSENSCRAFT");
            ImGui::Separator();
            if (ImGui::Button("Package Setup")) editorState.packageSetup = true;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Show the explicit Minecraft package setup workflow.");
        ImGui::SameLine();
        const std::string projectButton = minecraftProject.IsOpen()
            ? minecraftProject.Root().filename().string() + " Project"
            : "Open Minecraft Project";
        if (ImGui::Button(projectButton.c_str()))
        {
            if (minecraftProject.IsOpen()) editorState.projectSettings = true;
            else openMinecraftProject();
        }
            ImGui::SameLine();
            if (ImGui::Button("Refresh Metadata"))
            {
                editorState.packageSetup = true;
                StartMetadataRefresh(setupState);
                editorState.message = "Refreshing official version metadata...";
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Fetch official game and selected loader versions. This does not download game files.");
            ImGui::SameLine();
            ImGui::BeginDisabled(!setupState.hasPlan || setupState.downloadLoading || setupState.planLoading || setupState.metadataLoading);
            if (ImGui::Button("Review Downloads"))
            {
                editorState.packageSetup = true;
                editorState.message = "Review the artifact list in Package Setup before downloading.";
            }
            ImGui::EndDisabled();
            ImGui::EndMainMenuBar();
        }

        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        const float toolbarHeight = 38.0f * main_scale;
        const float statusHeight = editorState.status ? 25.0f * main_scale : 0.0f;
        ImGui::SetNextWindowPos(viewport->WorkPos);
        ImGui::SetNextWindowSize(ImVec2(viewport->WorkSize.x, toolbarHeight));
        ImGui::SetNextWindowViewport(viewport->ID);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f * main_scale, 5.0f * main_scale));
        ImGui::Begin("##EditorToolbar", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize);
        ImGui::TextDisabled("MODEL"); ImGui::SameLine(); ImGui::Text("%s%s",voxelState.model.Name().c_str(),voxelState.dirty?" *":"");
        ImGui::SameLine(); ImGui::TextDisabled("%s",voxelState.path.empty()?"Unsaved":voxelState.path.filename().string().c_str());
        ImGui::SameLine(0.0f, 24.0f);
        if (ImGui::Button("New Model")) requestNewModel=true;
        ImGui::SameLine();
        if (ImGui::Button("Open")) requestOpenModel=true;
        ImGui::SameLine();
        if (ImGui::Button("Save")) requestSaveModel=true;
        ImGui::SameLine(0.0f, 28.0f);
        ImGui::TextDisabled("PROJECT"); ImGui::SameLine();
        const bool gradleProject = minecraftProject.IsOpen() && minecraftProject.DetectedTarget() != "AbsensCraft";
        if (minecraftProject.IsOpen()) ImGui::Text("%s", minecraftProject.Root().filename().string().c_str());
        else ImGui::TextDisabled("none open");
        ImGui::SameLine();
        if (ImGui::Button(minecraftProject.IsOpen() ? "Switch" : "Open Project")) openMinecraftProject();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Open a Gradle Minecraft mod folder (Ctrl+Shift+O).");
        ImGui::SameLine();
        ImGui::BeginDisabled(!gradleProject || minecraftProject.IsTaskRunning());
        if (ImGui::Button("Build"))
        {
            std::string message;
            minecraftProject.StartGradleTask(L"build", message);
            editorState.message = message; voxelState.message = message;
            editorState.outputLog = true; ImGui::SetWindowFocus("Output Log");
        }
        ImGui::SameLine();
        if (ImGui::Button("Play New World"))
        {
            std::string message;
            minecraftProject.StartFreshWorldPlay(message);
            editorState.message = message; voxelState.message = message;
            editorState.outputLog = true; ImGui::SetWindowFocus("Output Log");
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Archive the last play world, create a fresh creative one, and launch into it.");
        ImGui::SameLine();
        if (ImGui::Button("Resume World"))
        {
            std::string message;
            minecraftProject.StartResumeWorldPlay(message);
            editorState.message = message; voxelState.message = message;
            editorState.outputLog = true; ImGui::SetWindowFocus("Output Log");
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Launch into the last play world unchanged, to check what persists between sessions.");
        ImGui::EndDisabled();
        if (!gradleProject && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Open a Gradle Minecraft project first.");
        if (minecraftProject.IsTaskRunning()) { ImGui::SameLine(); ImGui::TextColored(ImVec4(0.95f, 0.78f, 0.35f, 1.0f), "%s", minecraftProject.TaskStatus().c_str()); }
        ImGui::End();
        ImGui::PopStyleVar();

        if (editorState.status)
        {
            ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x, viewport->WorkPos.y + viewport->WorkSize.y - statusHeight));
            ImGui::SetNextWindowSize(ImVec2(viewport->WorkSize.x, statusHeight));
            ImGui::SetNextWindowViewport(viewport->ID);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f * main_scale, 4.0f * main_scale));
            ImGui::Begin("##EditorStatusBar", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize);
            ImGui::TextColored(ImVec4(0.42f, 0.82f, 0.58f, 1.0f), "%s", setupState.downloadLoading ? "● Downloading" : setupState.metadataLoading ? "● Refreshing" : "● Ready");
            ImGui::SameLine(0.0f, 14.0f);
            ImGui::TextDisabled("%s", voxelState.message.c_str());
            ImGui::SameLine();
            ImGui::SetCursorPosX(ImGui::GetWindowWidth() - 205.0f * main_scale);
            ImGui::TextDisabled("Win32  |  Direct3D 11  |  C++");
            ImGui::End();
            ImGui::PopStyleVar();
        }

        const float dockY = viewport->WorkPos.y + toolbarHeight;
        const float dockHeight = std::max(1.0f, viewport->WorkSize.y - toolbarHeight - statusHeight);
        ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x, dockY));
        ImGui::SetNextWindowSize(ImVec2(viewport->WorkSize.x, dockHeight));
        ImGui::SetNextWindowViewport(viewport->ID);
        ImGui::Begin("##EditorDockHost", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoBringToFrontOnFocus);
        const ImGuiID dockspace_id = ImGui::GetID("AbsensCraftDockspace");
        if (editorState.resetLayout || ImGui::DockBuilderGetNode(dockspace_id) == nullptr)
        {
            BuildDefaultDockLayout(dockspace_id, ImGui::GetWindowSize());
            editorState.resetLayout = false;
        }
        ImGui::DockSpace(dockspace_id, ImVec2(0, 0), ImGuiDockNodeFlags_PassthruCentralNode);
        ImGui::End();
        if(!editorState.voxelDockPlacementChecked)
        {
            editorState.voxelDockPlacementChecked=true;
            if(ImGui::FindWindowSettingsByID(ImHashStr("Voxel Viewport"))==nullptr)
                if(ImGuiDockNode* central=ImGui::DockBuilderGetCentralNode(dockspace_id))
                    ImGui::DockBuilderDockWindow("Voxel Viewport",central->ID);
        }
        if(!editorState.procedureDockPlacementChecked)
        {
            editorState.procedureDockPlacementChecked=true;
            if(ImGui::FindWindowSettingsByID(ImHashStr("Procedure Editor"))==nullptr)
                if(ImGuiDockNode* central=ImGui::DockBuilderGetCentralNode(dockspace_id))
                    ImGui::DockBuilderDockWindow("Procedure Editor",central->ID);
        }
        // Shortcuts fire once per press (no key repeat); Ctrl+Shift+O opens a Minecraft project, Ctrl+O a voxel model.
        const bool plainCtrl = ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyShift && !ImGui::GetIO().WantTextInput;
        if(ImGui::IsKeyPressed(ImGuiKey_S,false) && plainCtrl) requestSaveModel=true;
        if(ImGui::IsKeyPressed(ImGuiKey_N,false) && plainCtrl) requestNewModel=true;
        if(ImGui::IsKeyPressed(ImGuiKey_O,false) && plainCtrl) requestOpenModel=true;
        if(ImGui::IsKeyPressed(ImGuiKey_O,false) && ImGui::GetIO().KeyCtrl && ImGui::GetIO().KeyShift && !ImGui::GetIO().WantTextInput) openMinecraftProject();
        if(ImGui::IsKeyPressed(ImGuiKey_Z) && ImGui::GetIO().KeyCtrl && !ImGui::GetIO().WantTextInput) { const auto result=voxelState.model.Undo();voxelState.message=result.message;voxelState.dirty=voxelState.dirty||result.ok; }
        if(ImGui::IsKeyPressed(ImGuiKey_Y) && ImGui::GetIO().KeyCtrl && !ImGui::GetIO().WantTextInput) { const auto result=voxelState.model.Redo();voxelState.message=result.message;voxelState.dirty=voxelState.dirty||result.ok; }
        if(requestNewModel)
        {
            if(ConfirmDiscard(hwnd,voxelState))
            {
                voxelState.model=absenscraft::VoxelModel::Create("voxel-model","Untitled Voxel Model",{32,32,32});
                voxelState.model.SetOrigin({-16,0,-16});voxelState.model.ClearHistory();
                voxelState.gridInput[0]=voxelState.gridInput[1]=voxelState.gridInput[2]=32;voxelState.originInput[0]=-16;voxelState.originInput[1]=0;voxelState.originInput[2]=-16;
                voxelState.path.clear();voxelState.dirty=false;voxelState.viewport.hasSelection=false;voxelState.viewport.hasPlacement=false;voxelState.viewport.cachedRevision=UINT64_MAX;voxelState.viewport.cachedVoxels.clear();
                voxelState.message="New empty voxel model created.";
            }
            requestNewModel=false;
        }
        if(requestOpenModel)
        {
            if(ConfirmDiscard(hwnd,voxelState))
            {
                const auto path=ChooseVoxelFile(hwnd,false,L"AbsensCraft Voxel Model (*.acvox)\0*.acvox\0All Files\0*.*\0\0",L"acvox");
                if(!path.empty()) try { voxelState.model=absenscraft::VoxelModel::Load(path);voxelState.path=path;voxelState.dirty=false;voxelState.viewport.hasSelection=false;voxelState.viewport.hasPlacement=false;voxelState.viewport.cachedRevision=UINT64_MAX;voxelState.viewport.cachedVoxels.clear();voxelState.gridInput[0]=voxelState.model.Dimensions().x;voxelState.gridInput[1]=voxelState.model.Dimensions().y;voxelState.gridInput[2]=voxelState.model.Dimensions().z;voxelState.originInput[0]=voxelState.model.Origin().x;voxelState.originInput[1]=voxelState.model.Origin().y;voxelState.originInput[2]=voxelState.model.Origin().z;voxelState.message="Voxel model loaded."; }
                catch(const std::exception& error) { voxelState.message=error.what(); }
            }
            requestOpenModel=false;
        }
        if(requestSaveModel||requestSaveAs)
        {
            auto path=requestSaveAs?std::filesystem::path{}:voxelState.path;
            if(path.empty()) path=ChooseVoxelFile(hwnd,true,L"AbsensCraft Voxel Model (*.acvox)\0*.acvox\0All Files\0*.*\0\0",L"acvox");
            if(!path.empty()) try { voxelState.model.Save(path);voxelState.path=path;voxelState.dirty=false;voxelState.message="Voxel model saved."; }
            catch(const std::exception& error) { voxelState.message=error.what(); }
            requestSaveModel=requestSaveAs=false;
        }
        if(requestExportObj)
        {
            const auto path=ChooseVoxelFile(hwnd,true,L"Wavefront OBJ (*.obj)\0*.obj\0All Files\0*.*\0\0",L"obj");
            if(!path.empty()) try { absenscraft::ExportVoxelObj(voxelState.model,path);voxelState.message="Voxel mesh exported as OBJ."; }
            catch(const std::exception& error) { voxelState.message=error.what(); }
            requestExportObj=false;
        }
        DrawSetupPanel(setupState, editorState.packageSetup);
        if(editorState.voxelViewport) absenscraft::DrawVoxelViewport(voxelState.model,voxelState.viewport,editorState.voxelViewport,voxelState.dirty,voxelState.message,g_pd3dDevice,g_pd3dDeviceContext);

        if (editorState.workspace) DrawProcedurePanel(procedureState, editorState.workspace);

        if (ImGui::Begin("Details / Inspector", &editorState.inspector))
        {
            ImGui::TextUnformatted("Voxel Model");
            ImGui::Text("ID: %s",voxelState.model.Id().c_str());
            ImGui::Text("Voxels: %llu",static_cast<unsigned long long>(voxelState.model.VoxelCount()));
            ImGui::Text("Occupied bounds: ");
            if(voxelState.boundsRevision!=voxelState.model.Revision())
            {
                voxelState.cachedBounds=voxelState.model.Bounds();
                voxelState.boundsRevision=voxelState.model.Revision();
            }
            const auto& bounds=voxelState.cachedBounds;
            if(bounds.empty) ImGui::SameLine(),ImGui::TextDisabled("empty");
            else ImGui::SameLine(),ImGui::Text("(%d,%d,%d) to (%d,%d,%d)",bounds.min.x,bounds.min.y,bounds.min.z,bounds.max.x,bounds.max.y,bounds.max.z);
            ImGui::Separator();
            ImGui::TextUnformatted("Grid dimensions");
            ImGui::InputInt3("Width / Height / Depth",voxelState.gridInput);
            if(ImGui::Button("Resize Grid"))
            {
                const auto before=voxelState.model.Dimensions();
                const auto result=voxelState.model.Resize({voxelState.gridInput[0],voxelState.gridInput[1],voxelState.gridInput[2]});
                voxelState.message=result.message;voxelState.dirty=voxelState.dirty||(result.ok&&(before.x!=voxelState.model.Dimensions().x||before.y!=voxelState.model.Dimensions().y||before.z!=voxelState.model.Dimensions().z));
                if(!voxelState.model.Contains(voxelState.viewport.selected)) voxelState.viewport.hasSelection=false;
                if(!voxelState.model.Contains(voxelState.viewport.placement)) voxelState.viewport.hasPlacement=false;
            }
            ImGui::TextUnformatted("Model origin");
            ImGui::InputInt3("Origin X / Y / Z",voxelState.originInput);
            if(ImGui::Button("Apply Origin"))
            {
                const auto before=voxelState.model.Origin();
                const auto result=voxelState.model.SetOrigin({voxelState.originInput[0],voxelState.originInput[1],voxelState.originInput[2]});
                voxelState.message=result.message;voxelState.dirty=voxelState.dirty||(result.ok&&!(before==voxelState.model.Origin()));
            }
            ImGui::Separator();
            ImGui::TextUnformatted("Material palette");
            const auto active=std::find_if(voxelState.model.Materials().begin(),voxelState.model.Materials().end(),[&](const auto& material){return material.id==voxelState.viewport.activeMaterial;});
            if(active==voxelState.model.Materials().end()&&!voxelState.model.Materials().empty()) voxelState.viewport.activeMaterial=voxelState.model.Materials().front().id;
            const char* activeName="Choose material";
            for(const auto& material:voxelState.model.Materials()) if(material.id==voxelState.viewport.activeMaterial) activeName=material.name.c_str();
            if(ImGui::BeginCombo("Paint material",activeName))
            {
                for(const auto& material:voxelState.model.Materials())
                {
                    const bool selected=material.id==voxelState.viewport.activeMaterial;
                    if(ImGui::Selectable(material.name.c_str(),selected)) voxelState.viewport.activeMaterial=material.id;
                    if(selected) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
            ImGui::InputText("New material name",voxelState.materialName,sizeof(voxelState.materialName));
            if(ImGui::Button("Add Material"))
            {
                uint32_t next=1;for(const auto& material:voxelState.model.Materials()) next=std::max<uint32_t>(next,static_cast<uint32_t>(material.id)+1);
                const auto result=next>UINT16_MAX?absenscraft::VoxelResult{false,"PaletteFull","No material IDs remain in the palette."}:voxelState.model.AddMaterial({static_cast<uint16_t>(next),voxelState.materialName,0x62bfa0ff});
                voxelState.message=result.message;if(result.ok){voxelState.viewport.activeMaterial=static_cast<uint16_t>(next);voxelState.dirty=true;}
            }
            if(voxelState.viewport.hasSelection)
            {
                ImGui::Separator();ImGui::Text("Selected voxel (%d, %d, %d)",voxelState.viewport.selected.x,voxelState.viewport.selected.y,voxelState.viewport.selected.z);
                if(ImGui::Button("Paint selected"))
                {
                    const auto result=voxelState.model.SetVoxelMaterial(voxelState.viewport.selected,voxelState.viewport.activeMaterial);
                    voxelState.message=result.message;voxelState.dirty=voxelState.dirty||result.ok;
                }
            }
        }
        ImGui::End();

        if (ImGui::Begin("Content Browser", &editorState.contentBrowser))
        {
            if (!minecraftProject.IsOpen())
            {
                ImGui::TextWrapped("Open a Minecraft project to browse its files here.");
                if (ImGui::Button("Open Minecraft Project...")) openMinecraftProject();
            }
            else
            {
                ImGui::TextDisabled("%s", minecraftProject.Root().string().c_str());
                ImGui::Separator();
                DrawProjectTree(minecraftProject.Root(), 0);
            }
        }
        ImGui::End();

        if (ImGui::Begin("Output Log", &editorState.outputLog))
        {
            ImGui::Text("AbsensCraft started with Win32 + Direct3D 11.");
            if (setupState.hasMetadata && !setupState.metadata.source.empty()) ImGui::Text("Metadata source: %s", setupState.metadata.source.c_str());
            if (setupState.hasDownloadResult && setupState.downloadResult.error.empty()) ImGui::Text("Artifact download completed: %llu new, %llu cached.", static_cast<unsigned long long>(setupState.downloadResult.downloaded), static_cast<unsigned long long>(setupState.downloadResult.alreadyCached));
            if (minecraftProject.IsOpen())
            {
                ImGui::Separator();
                ImGui::Text("%s", minecraftProject.TaskStatus().c_str());
                ImGui::BeginChild("GradleTaskOutput", ImVec2(0, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
                const auto& output = minecraftProject.TaskOutput();
                if (!output.empty())
                {
                    ImGui::TextUnformatted(output.data(), output.data() + output.size());
                    if (minecraftProject.IsTaskRunning() && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 8.0f)
                        ImGui::SetScrollHereY(1.0f);
                }
                else ImGui::TextDisabled("Gradle output will appear here when a task starts.");
                ImGui::EndChild();
            }
        }
        ImGui::End();

        if (ImGui::Begin("Diagnostics", &editorState.diagnostics))
        {
            ImGui::TextUnformatted("Voxel model validation");
            if(ImGui::Button("Validate voxel model"))
            {
                const auto result=voxelState.model.Validate();
                voxelState.message=result.ok?"Voxel model is valid.":result.message;
            }
            ImGui::SameLine();
            ImGui::TextDisabled("Validation checks dimensions, palette references, and stored voxel data.");
        }
        ImGui::End();

        if (ImGui::Begin("Build / Package", &editorState.buildPackage))
        {
            if (!minecraftProject.IsOpen())
            {
                ImGui::TextWrapped("Open a Gradle Minecraft development project to build its mod or launch its development client.");
                if (ImGui::Button("Open Minecraft Project...")) openMinecraftProject();
            }
            else if (minecraftProject.DetectedTarget() == "AbsensCraft")
            {
                ImGui::Text("Project: %s", minecraftProject.Root().filename().string().c_str());
                ImGui::TextWrapped("%s", minecraftProject.Root().string().c_str());
                ImGui::TextWrapped("This folder is an AbsensCraft world. It has no Gradle wrapper. Use World Preview to walk it.");
                if (ImGui::Button("Switch Project...")) openMinecraftProject();
            }
            else
            {
                ImGui::Text("Project: %s", minecraftProject.Root().filename().string().c_str());
                ImGui::Text("Detected project loader: %s", minecraftProject.DetectedTarget().c_str());
                ImGui::TextWrapped("%s", minecraftProject.Root().string().c_str());
                ImGui::TextWrapped("Gradle task output appears in the Output Log. Test Run launches the project's configured Minecraft development client. The project's configured AbsensCraft JNI task builds and packages its native runtime library.");
                ImGui::TextWrapped("Procedure export currently produces a limited Minecraft function for datapack resources; it is loader-independent. Events, wait, and repeat are not supported yet. Test Run launches this project's detected target as it exists on disk.");
                ImGui::Separator();
                ImGui::TextWrapped("Task status: %s", minecraftProject.TaskStatus().c_str());
                ImGui::BeginDisabled(minecraftProject.IsTaskRunning());
                if (ImGui::Button("Build Mod"))
                {
                    std::string message;
                    minecraftProject.StartGradleTask(L"build", message);
                    editorState.message = message;
                }
                ImGui::SameLine();
                if (ImGui::Button("Test Run"))
                {
                    std::string message;
                    minecraftProject.StartGradleTask(L"runClient", message);
                    editorState.message = message;
                    editorState.outputLog = true;
                }
                ImGui::SameLine();
                if (ImGui::Button("Play Fresh World"))
                {
                    std::string message;
                    minecraftProject.StartFreshWorldPlay(message);
                    editorState.message = message;
                    editorState.outputLog = true;
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Archives the last AbsensPlay world and launches Minecraft into a fresh creative copy.");
                ImGui::SameLine();
                if (ImGui::Button("Run Tests"))
                {
                    std::string message;
                    minecraftProject.StartGradleTask(L"test", message);
                    editorState.message = message;
                }
                ImGui::EndDisabled();
                ImGui::BeginDisabled(minecraftProject.IsTaskRunning());
                if (ImGui::Button("Install Current Procedure in Project"))
                {
                    const auto compiled = absenscraft::CompileMinecraftFunction(procedureState.workspace);
                    if (!compiled.Succeeded())
                    {
                        editorState.message = compiled.errors.empty() ? "The procedure has no compilable commands." : compiled.errors.front();
                        for (size_t i = 1; i < compiled.errors.size(); ++i) editorState.message += " | " + compiled.errors[i];
                    }
                    else
                    {
                        try
                        {
                            const auto functionDirectory = minecraftProject.Root() / "src" / "main" / "resources" / "data" / "absenscraft_generated" / "function";
                            std::filesystem::create_directories(functionDirectory);
                            unsigned index = 1;
                            std::filesystem::path functionPath;
                            do { functionPath = functionDirectory / ("procedure_" + std::to_string(index++) + ".mcfunction"); }
                            while (std::filesystem::exists(functionPath) && index < 10000);
                            if (std::filesystem::exists(functionPath)) editorState.message = "Could not find an unused generated-function filename.";
                            else
                            {
                                std::ofstream output(functionPath, std::ios::binary | std::ios::trunc);
                                if (!output) editorState.message = "Could not write generated function into the loaded project.";
                                else
                                {
                                    output.write(compiled.output.data(), static_cast<std::streamsize>(compiled.output.size()));
                                    if (!output) editorState.message = "Writing the generated function failed.";
                                    else editorState.message = "Installed " + functionPath.filename().string() + ". Run /function absenscraft_generated:procedure_" + std::to_string(index - 1) + " in the development client after reloading resources.";
                                }
                            }
                        }
                        catch (const std::exception& error) { editorState.message = std::string("Could not install generated function: ") + error.what(); }
                    }
                }
                ImGui::EndDisabled();
                if (ImGui::Button("Switch Project...")) openMinecraftProject();
            }
        }
        ImGui::End();

        if (ImGui::Begin("Project Settings", &editorState.projectSettings))
        {
            ImGui::TextUnformatted("Minecraft Development Project");
            ImGui::Separator();
            if (!minecraftProject.IsOpen())
            {
                ImGui::TextWrapped("Open a Gradle folder that contains gradlew.bat and build.gradle, or choose game.json to open an AbsensCraft world folder such as GhostPunk.");
                if (ImGui::Button("Open Minecraft Project...")) openMinecraftProject();
            }
            else
            {
                ImGui::Text("Name: %s", minecraftProject.Root().filename().string().c_str());
                ImGui::Text("Detected project loader: %s", minecraftProject.DetectedTarget().c_str());
                ImGui::TextWrapped("Root: %s", minecraftProject.Root().string().c_str());
                if (minecraftProject.DetectedTarget() == "AbsensCraft")
                    ImGui::TextWrapped("AbsensCraft world project (no Gradle tasks).");
                else
                    ImGui::TextWrapped("Loaded project. Use Build / Package to build the mod or run its development client.");
                if (ImGui::Button("Switch Project...")) openMinecraftProject();
            }
            ImGui::TextDisabled("Startup option: AbsensCraft.exe --project <project-folder>");
        }
        ImGui::End();

        if (show_about)
        {
            ImGui::Begin("About AbsensCraft", &show_about);
            ImGui::TextUnformatted("AbsensCraft");
            ImGui::TextWrapped("A native Windows modpack development workspace. Built with C++, Win32, Direct3D 11 and Dear ImGui.");
            ImGui::TextDisabled("Project creation, mod discovery, instance management and build workflows are planned, not available yet.");
            ImGui::End();
        }
        // Rendering
        ImGui::Render();
        const float clear_color_with_alpha[4] = { clear_color.x * clear_color.w, clear_color.y * clear_color.w, clear_color.z * clear_color.w, clear_color.w };
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
        g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clear_color_with_alpha);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        // Update and Render additional Platform Windows
        if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
        {
            ImGui::UpdatePlatformWindows();
            ImGui::RenderPlatformWindowsDefault();
        }

        // Present
        HRESULT hr = g_pSwapChain->Present(1, 0);   // Present with vsync
        //HRESULT hr = g_pSwapChain->Present(0, 0); // Present without vsync
        g_SwapChainOccluded = (hr == DXGI_STATUS_OCCLUDED);
    }

    // Cleanup
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();


    CleanupDeviceD3D();
    ::DestroyWindow(hwnd);
    ::UnregisterClassW(wc.lpszClassName, wc.hInstance);

    return 0;
}

// Helper functions
bool CreateDeviceD3D(HWND hWnd)
{
    // Setup swap chain
    // This is a basic setup. Optimally could use e.g. DXGI_SWAP_EFFECT_FLIP_DISCARD and handle fullscreen mode differently. See #8979 for suggestions.
    DXGI_SWAP_CHAIN_DESC sd;
    ZeroMemory(&sd, sizeof(sd));
    sd.BufferCount = 2;
    sd.BufferDesc.Width = 0;
    sd.BufferDesc.Height = 0;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    UINT createDeviceFlags = 0;
    //createDeviceFlags |= D3D11_CREATE_DEVICE_DEBUG;
    D3D_FEATURE_LEVEL featureLevel;
    const D3D_FEATURE_LEVEL featureLevelArray[2] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0, };
    HRESULT res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, createDeviceFlags, featureLevelArray, 2, D3D11_SDK_VERSION, &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (res == DXGI_ERROR_UNSUPPORTED) // Try high-performance WARP software driver if hardware is not available.
        res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, createDeviceFlags, featureLevelArray, 2, D3D11_SDK_VERSION, &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (res != S_OK)
        return false;

    // Disable DXGI's default Alt+Enter fullscreen behavior.
    // - You are free to leave this enabled, but it will not work properly with multiple viewports.
    // - This must be done for all windows associated to the device. Our DX11 backend does this automatically for secondary viewports that it creates.
    IDXGIFactory* pSwapChainFactory;
    if (SUCCEEDED(g_pSwapChain->GetParent(IID_PPV_ARGS(&pSwapChainFactory))))
    {
        pSwapChainFactory->MakeWindowAssociation(hWnd, DXGI_MWA_NO_ALT_ENTER);
        pSwapChainFactory->Release();
    }

    CreateRenderTarget();
    return true;
}

void CleanupDeviceD3D()
{
    CleanupRenderTarget();
    if (g_pSwapChain) { g_pSwapChain->Release(); g_pSwapChain = nullptr; }
    if (g_pd3dDeviceContext) { g_pd3dDeviceContext->Release(); g_pd3dDeviceContext = nullptr; }
    if (g_pd3dDevice) { g_pd3dDevice->Release(); g_pd3dDevice = nullptr; }
}

void CreateRenderTarget()
{
    ID3D11Texture2D* pBackBuffer;
    g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer));
    g_pd3dDevice->CreateRenderTargetView(pBackBuffer, nullptr, &g_mainRenderTargetView);
    pBackBuffer->Release();
}

void CleanupRenderTarget()
{
    if (g_mainRenderTargetView) { g_mainRenderTargetView->Release(); g_mainRenderTargetView = nullptr; }
}

// Forward declare message handler from imgui_impl_win32.cpp
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

// Win32 message handler
// You can read the io.WantCaptureMouse, io.WantCaptureKeyboard flags to tell if dear imgui wants to use your inputs.
// - When io.WantCaptureMouse is true, do not dispatch mouse input data to your main application, or clear/overwrite your copy of the mouse data.
// - When io.WantCaptureKeyboard is true, do not dispatch keyboard input data to your main application, or clear/overwrite your copy of the keyboard data.
// Generally you may always pass all inputs to dear imgui, and hide them from your application based on those two flags.
LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if(g_runtimeInput)
    {
        switch(msg)
        {
        case WM_KEYDOWN: case WM_SYSKEYDOWN:
            if((lParam&(1LL<<30))==0) g_runtimeInput->SetKey(static_cast<int>(wParam),true);
            break;
        case WM_KEYUP: case WM_SYSKEYUP:
            g_runtimeInput->SetKey(static_cast<int>(wParam),false); break;
        case WM_LBUTTONDOWN: g_runtimeInput->SetMouseButton(0,true); break;
        case WM_LBUTTONUP: g_runtimeInput->SetMouseButton(0,false); break;
        case WM_RBUTTONDOWN: g_runtimeInput->SetMouseButton(1,true); break;
        case WM_RBUTTONUP: g_runtimeInput->SetMouseButton(1,false); break;
        case WM_MBUTTONDOWN: g_runtimeInput->SetMouseButton(2,true); break;
        case WM_MBUTTONUP: g_runtimeInput->SetMouseButton(2,false); break;
        case WM_MOUSEMOVE:
            g_runtimeInput->SetMousePosition(static_cast<float>(static_cast<short>(LOWORD(lParam))),static_cast<float>(static_cast<short>(HIWORD(lParam)))); break;
        case WM_MOUSEWHEEL: g_runtimeInput->AddWheelDelta(static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam))/WHEEL_DELTA); break;
        case WM_KILLFOCUS: g_runtimeInput->Clear(); break;
        }
    }
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
        return true;

    switch (msg)
    {
    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED)
            return 0;
        g_ResizeWidth = (UINT)LOWORD(lParam); // Queue resize
        g_ResizeHeight = (UINT)HIWORD(lParam);
        return 0;
    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0) == SC_KEYMENU) // Disable ALT application menu
            return 0;
        break;
    case WM_DESTROY:
        ::PostQuitMessage(0);
        return 0;
    }
    return ::DefWindowProcW(hWnd, msg, wParam, lParam);
}
