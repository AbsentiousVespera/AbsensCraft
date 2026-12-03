#pragma once

#include <filesystem>
#include <string>

namespace absenscraft
{
    class MinecraftDevProject
    {
    public:
        ~MinecraftDevProject();

        bool Open(const std::filesystem::path& directory, std::string& message);
        bool StartGradleTask(const std::wstring& task, std::string& message);
        // Archives run/saves/AbsensPlay as AbsensPlay_<timestamp> (newest 5 kept), creates a new one from
        // run/saves/AbsensTemplate, then launches runClient straight into it.
        bool StartFreshWorldPlay(std::string& message);
        // Launches runClient into the existing run/saves/AbsensPlay world without touching it.
        bool StartResumeWorldPlay(std::string& message);
        void RefreshTaskState();
        const std::string& TaskOutput() const { return taskOutput_; }

        bool IsOpen() const { return !root_.empty(); }
        bool IsTaskRunning() const { return process_ != nullptr; }
        const std::filesystem::path& Root() const { return root_; }
        const std::string& DetectedTarget() const { return detectedTarget_; }
        const std::string& TaskStatus() const { return taskStatus_; }

    private:
        std::filesystem::path root_;
        std::string detectedTarget_ = "Unknown Gradle Minecraft target";
        void* process_ = nullptr;
        void* outputPipe_ = nullptr;
        std::string taskOutput_;
        std::string taskStatus_ = "No Gradle task started.";
    };
}
