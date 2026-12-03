#pragma once

#include "json_value.h"

#include <filesystem>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace absenscraft
{
    enum class ProcedureShape { Hat, Statement, Value, CWrap };
    enum class ProcedureArgKind { FieldNumber, FieldText, FieldDropdown, InputValue, InputStatement };

    struct ProcedureArgDefinition
    {
        ProcedureArgKind kind = ProcedureArgKind::FieldText;
        const char* name = nullptr;
        const char* check = nullptr;
        const char* const* options = nullptr;
        int optionCount = 0;
        const char* defaultValue = nullptr;
    };

    struct ProcedureBlockDefinition
    {
        const char* type;
        const char* label;
        const char* message;
        const char* category;
        ProcedureShape shape;
        uint32_t color;
        bool previous = false;
        bool next = false;
        const char* output = nullptr;
        int argumentCount = 0;
        ProcedureArgDefinition arguments[24]{};
    };

    const ProcedureBlockDefinition* ProcedureDefinitions(size_t& count);
    const ProcedureBlockDefinition* FindProcedureDefinition(const std::string& type);

    struct ProcedureBlock
    {
        std::string id;
        std::string type;
        std::string label;
        JsonValue::Object fields;
        std::string nextId;
        std::map<std::string, std::string> inputs;
        float x = 32.0f;
        float y = 32.0f;
    };

    class BlockWorkspace
    {
    public:
        BlockWorkspace();
        const std::vector<ProcedureBlock>& Blocks() const { return blocks_; }
        std::vector<ProcedureBlock>& Blocks() { return blocks_; }
        uint64_t Revision() const { return revision_; }
        float& PanX() { return panX_; }
        float& PanY() { return panY_; }
        float& Zoom() { return zoom_; }
        void Add(const std::string& type, const std::string& label, size_t position = static_cast<size_t>(-1), std::string parentId = {}, std::string input = {});
        bool Remove(const std::string& id);
        bool RemoveSubtree(const std::string& id);
        JsonValue CopySubtree(const std::string& id) const;
        std::string PasteSubtree(const JsonValue& clipboard, float x, float y);
        bool Detach(const std::string& id, float x, float y);
        bool ConnectNext(const std::string& sourceId, const std::string& targetId);
        bool ConnectInput(const std::string& parentId, const std::string& input, const std::string& childId);
        void Save(const std::filesystem::path& path) const;
        static BlockWorkspace Load(const std::filesystem::path& path);
        JsonValue ToJson() const;
        static BlockWorkspace FromJson(const JsonValue& json);
    private:
        std::vector<ProcedureBlock> blocks_;
        uint64_t nextId_ = 1;
        uint64_t revision_ = 0;
        float panX_ = 0.0f;
        float panY_ = 0.0f;
        float zoom_ = 1.0f;
    };
}
