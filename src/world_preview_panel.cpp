#include "world_preview_panel.h"

#include "imgui.h"
#include "preview_procedure.h"
#include "preview_project.h"

#include <algorithm>
#include <string>

namespace absenscraft
{
void DrawWorldPreview(WorldPreviewPanelState& state, const std::filesystem::path& projectRoot,
                      const BlockWorkspace& procedures, const std::filesystem::path& procedurePath, bool& open,
                      ID3D11Device* device, ID3D11DeviceContext* context)
{
    const auto loadProject = [&]()
    {
        state.world = PreviewWorld{};
        const PreviewProjectResult loaded = ApplyPreviewProject(state.world, projectRoot, &procedures, procedurePath);
        state.message = loaded.summary;
        state.loadWarnings = loaded.warnings;
        state.boundProject = projectRoot;
        state.boundProcedure = procedurePath;
        state.projectApplied = true;
        state.lookCaptured = false;
    };
    if (state.boundProject != projectRoot || state.boundProcedure != procedurePath) state.projectApplied = false;
    if (!state.projectApplied) loadProject();

    if (!ImGui::Begin("World Preview", &open))
    {
        ImGui::End();
        return;
    }

    if (state.lookCaptured && ImGui::IsKeyPressed(ImGuiKey_Escape)) state.lookCaptured = false;

    float forward = 0.0f;
    float strafe = 0.0f;
    const bool readingLook = state.lookCaptured && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput;
    if (readingLook)
    {
        if (ImGui::IsKeyDown(ImGuiKey_W)) forward += 1.0f;
        if (ImGui::IsKeyDown(ImGuiKey_S)) forward -= 1.0f;
        if (ImGui::IsKeyDown(ImGuiKey_D)) strafe += 1.0f;
        if (ImGui::IsKeyDown(ImGuiKey_A)) strafe -= 1.0f;
        if (ImGui::IsKeyPressed(ImGuiKey_Space)) state.world.RequestJump();
        const ImVec2 delta = ImGui::GetIO().MouseDelta;
        state.world.SetYawPitch(state.world.Yaw() - delta.x * 0.003f, state.world.Pitch() + delta.y * 0.003f);
        ImGui::SetMouseCursor(ImGuiMouseCursor_None);
    }
    state.world.SetMoveInput(forward, strafe);
    state.world.Tick(static_cast<double>(ImGui::GetIO().DeltaTime));

    const auto runAction = [&](const char* eventType, const char* action, const char* emptyMessage, const char* doneMessage)
    {
        const PreviewProcedureResult result = ApplyProjectEvent(state.world, projectRoot, &procedures, procedurePath, eventType, action);
        if (result.hatsRun == 0) state.message = emptyMessage;
        else if (!result.warnings.empty()) state.message = result.warnings.front();
        else state.message = doneMessage;
    };
    if (ImGui::Button("Run server start"))
        runAction("event.server_start", "", "The open procedure has no server start event.", "Server start ran in the preview.");
    ImGui::SameLine();
    if (ImGui::Button("Reload project")) loadProject();
    if (IsAbsensCraftWorld(projectRoot))
    {
        ImGui::SameLine();
        if (ImGui::Button("Use sigil")) runAction("event.action", "use_sigil", "The procedure has no use sigil action.", "The sigil ran.");
        ImGui::SameLine();
        if (ImGui::Button("Use gate stone")) runAction("event.action", "use_gate_stone", "The procedure has no gate stone action.", "The gate stone ran.");
        ImGui::SameLine();
        if (ImGui::Button("Bind stone")) runAction("event.action", "bind_stone", "The procedure has no bind stone action.", "The gate stone binding ran.");
        if (ImGui::Button("Sigil: Dead Country")) runAction("event.action", "write_sigil_dead_country", "The procedure has no Dead Country sigil.", "The sigil was written.");
        ImGui::SameLine();
        if (ImGui::Button("Waking World")) runAction("event.action", "write_sigil_waking_world", "The procedure has no Waking World sigil.", "The sigil was written.");
        ImGui::SameLine();
        if (ImGui::Button("Embers")) runAction("event.action", "write_sigil_embers", "The procedure has no Embers sigil.", "The sigil was written.");
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%s", state.lookCaptured ? "Looking  |  Esc releases" : "Click the world to look");

    const float stripWidth = 250.0f;
    const ImVec2 available = ImGui::GetContentRegionAvail();
    const float viewWidth = std::max(20.0f, available.x - stripWidth - 8.0f);
    ImGui::BeginChild("WorldPreviewView", ImVec2(viewWidth, available.y), false, ImGuiWindowFlags_NoScrollbar);
    const ImVec2 canvasSize = ImGui::GetContentRegionAvail();
    const ImVec2 canvasMin = ImGui::GetCursorScreenPos();
    const ImVec2 canvasMax(canvasMin.x + canvasSize.x, canvasMin.y + canvasSize.y);
    ImGui::InvisibleButton("WorldPreviewCanvas", canvasSize, ImGuiButtonFlags_MouseButtonLeft);
    const bool hovered = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) state.lookCaptured = true;
    if (state.lookCaptured && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !hovered) state.lookCaptured = false;

    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(canvasMin, canvasMax, true);
    const PreviewSkyColor sky = PreviewSkyColorFor(state.world.TimeOfDay(), state.world.Weather());
    const bool rendered = canvasSize.x >= 20.0f && canvasSize.y >= 20.0f &&
        state.renderer.RenderFromEye(device, context, state.world.Meshes(), state.world.Blocks(),
            state.world.EyeX(), state.world.EyeY(), state.world.EyeZ(), state.world.Yaw(), state.world.Pitch(),
            canvasSize.x, canvasSize.y, sky.r, sky.g, sky.b);
    if (rendered) draw->AddImage((ImTextureID)(intptr_t)state.renderer.Texture(), canvasMin, canvasMax);
    else draw->AddRectFilled(canvasMin, canvasMax, IM_COL32(14, 18, 24, 255));
    if (!rendered) draw->AddText(ImVec2(canvasMin.x + 12.0f, canvasMin.y + 12.0f), IM_COL32(255, 150, 130, 255), "Direct3D world preview is unavailable.");
    draw->AddText(ImVec2(canvasMin.x + 12.0f, canvasMax.y - 28.0f), IM_COL32(230, 236, 242, 230),
        state.lookCaptured ? "WASD move    Space jump    Esc release" : "Click to look around");
    draw->PopClipRect();
    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("WorldPreviewState", ImVec2(stripWidth, available.y), true);
    ImGui::TextUnformatted("Preview world");
    ImGui::TextDisabled("%s", projectRoot.empty() ? "No project open" : projectRoot.filename().string().c_str());
    ImGui::Separator();
    ImGui::Text("Time");
    ImGui::TextUnformatted(PreviewTimeName(state.world.TimeOfDay()));
    ImGui::Text("Weather");
    ImGui::TextUnformatted(PreviewWeatherName(state.world.Weather()));
    ImGui::Text("Feet  %.1f, %.1f, %.1f", state.world.FeetX(), state.world.FeetY(), state.world.FeetZ());
    if (IsAbsensCraftWorld(projectRoot))
    {
        const auto realmName = [](double id) {
            if (id == 1.0) return "Dead Country";
            if (id == 2.0) return "Waking World";
            if (id == 3.0) return "Embers";
            return "Overworld";
        };
        const auto sigilName = [](double id) {
            if (id == 1.0) return "Dead Country";
            if (id == 2.0) return "Waking World";
            if (id == 3.0) return "Embers";
            return "blank";
        };
        ImGui::Separator();
        ImGui::Text("Realm");
        ImGui::TextUnformatted(realmName(state.world.Variable("Realm")));
        if (state.world.SanityArmed()) ImGui::Text("Sanity  %.1f  %s", state.world.Sanity(), state.world.SanityStage());
        ImGui::Text("Sigil  %s", sigilName(state.world.Variable("Sigil")));
        ImGui::Text("Gate stone  %s", state.world.Variable("Stone") == 0.0 ? "unbound" : realmName(state.world.Variable("Stone")));
        const char* stage = state.world.SanityStage();
        if (std::string(stage) == "Frayed") ImGui::BulletText("minecraft:mining_fatigue");
        else if (std::string(stage) == "Broken")
        {
            ImGui::BulletText("minecraft:weakness");
            ImGui::BulletText("minecraft:slowness");
        }
        else if (state.world.SanityArmed()) ImGui::TextDisabled("No stage effects");
    }
    ImGui::Separator();
    ImGui::TextUnformatted("Chat");
    if (state.world.Chat().empty()) ImGui::TextDisabled("No messages");
    else
    {
        const auto& chat = state.world.Chat();
        const size_t first = chat.size() > 8 ? chat.size() - 8 : 0;
        for (size_t i = first; i < chat.size(); ++i) ImGui::TextWrapped("%s", chat[i].c_str());
    }
    ImGui::Separator();
    ImGui::TextUnformatted("Inventory");
    if (state.world.Inventory().empty()) ImGui::TextDisabled("Empty");
    for (const PreviewItemStack& stack : state.world.Inventory())
        ImGui::BulletText("%s  x%d", stack.id.c_str(), stack.count);
    ImGui::Separator();
    ImGui::TextWrapped("%s", state.message.c_str());
    for (size_t warning = 0; warning < state.loadWarnings.size() && warning < 4; ++warning)
        ImGui::TextWrapped("%s", state.loadWarnings[warning].c_str());
    ImGui::EndChild();
    ImGui::End();
}
}
