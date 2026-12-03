#include "minecraft_dev_project.h"
#include "preview_project.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace absenscraft
{
namespace
{
    std::wstring EnvironmentValue(const wchar_t* name)
    {
        wchar_t buffer[2048];
        const DWORD length = GetEnvironmentVariableW(name, buffer, static_cast<DWORD>(std::size(buffer)));
        return length > 0 && length < std::size(buffer) ? std::wstring(buffer, length) : std::wstring();
    }

    // Converts UTF-16 to UTF-8; a per-character cast would garble anything outside ASCII.
    std::string Utf8FromWide(const std::wstring& text)
    {
        if (text.empty()) return {};
        const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
        if (size <= 0) return {};
        std::string result(static_cast<size_t>(size), '\0');
        WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size, nullptr, nullptr);
        return result;
    }

    // Gradle needs Java 17+, and the default Java on a Windows machine is often 8.
    // Reuse a JDK Gradle has already provisioned for the project; the newest folder name wins.
    std::filesystem::path FindProvisionedJdk()
    {
        const std::wstring home = EnvironmentValue(L"USERPROFILE");
        if (home.empty()) return {};
        std::error_code error;
        std::filesystem::path best;
        for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::path(home) / ".gradle" / "jdks", error))
        {
            if (!entry.is_directory(error) || !std::filesystem::is_regular_file(entry.path() / "bin" / "java.exe", error)) continue;
            if (best.empty() || entry.path().filename().wstring() > best.filename().wstring()) best = entry.path();
        }
        return best;
    }

    // Reads the major Java version from a JDK's `release` file (JAVA_VERSION="1.8.0_402" or "21.0.2"); 0 when it cannot be read.
    int JavaMajorVersion(const std::wstring& javaHome)
    {
        std::ifstream release(std::filesystem::path(javaHome) / "release");
        std::string line;
        while (std::getline(release, line))
        {
            if (line.rfind("JAVA_VERSION=", 0) != 0) continue;
            const auto quote = line.find('"');
            if (quote == std::string::npos) return 0;
            std::string version = line.substr(quote + 1);
            if (version.rfind("1.", 0) == 0) version.erase(0, 2);          // "1.8.0_402" means Java 8
            return std::atoi(version.c_str());
        }
        return 0;
    }

    // Visual Studio ships cmake and Ninja inside the IDE folder without putting them on PATH.
    std::filesystem::path FindVisualStudioRoot()
    {
        std::error_code error;
        for (const wchar_t* base : {L"C:\\Program Files\\Microsoft Visual Studio", L"C:\\Program Files (x86)\\Microsoft Visual Studio"})
        {
            for (const auto& version : std::filesystem::directory_iterator(base, error))
                for (const auto& edition : std::filesystem::directory_iterator(version.path(), error))
                    if (std::filesystem::is_regular_file(edition.path() / "VC" / "Auxiliary" / "Build" / "vcvars64.bat", error)) return edition.path();
        }
        return {};
    }

    // Builds "set ... & call vcvars & " so a Gradle child process can find a JDK, cmake and a C++ compiler.
    std::wstring ToolchainPrefix()
    {
        std::wstring prefix;
        std::wstring paths;
        std::wstring vcvars;
        const std::wstring javaHome = EnvironmentValue(L"JAVA_HOME");
        const std::filesystem::path jdk = FindProvisionedJdk();
        // Gradle needs Java 17+. A JAVA_HOME that is unset, or points at an older Java, is replaced by the provisioned JDK.
        if ((javaHome.empty() || JavaMajorVersion(javaHome) < 17) && !jdk.empty())
        {
            prefix += L"set \"JAVA_HOME=" + jdk.wstring() + L"\" & ";
            paths += (jdk / "bin").wstring() + L";";
        }
        const std::filesystem::path studio = FindVisualStudioRoot();
        if (!studio.empty())
        {
            const std::filesystem::path cmake = studio / "Common7" / "IDE" / "CommonExtensions" / "Microsoft" / "CMake";
            paths += (cmake / "CMake" / "bin").wstring() + L";" + (cmake / "Ninja").wstring() + L";";
            vcvars = L"call \"" + (studio / "VC" / "Auxiliary" / "Build" / "vcvars64.bat").wstring() + L"\" >nul 2>&1 & ";
        }
        // %PATH% expands when the whole line is parsed, so set PATH first and let vcvars append to it.
        if (!paths.empty()) prefix += L"set \"PATH=" + paths + L"%PATH%\" & ";
        return prefix + vcvars;
    }

    // runClient's argument list starts with NeoForge's main class, so --args would replace it.
    // An init script appends the quick-play arguments instead.
    std::filesystem::path WriteQuickPlayInitScript()
    {
        const std::filesystem::path path = std::filesystem::temp_directory_path() / "absenscraft_quickplay.init.gradle";
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << "gradle.projectsEvaluated {\n"
                  "    rootProject.tasks.matching { it.name == 'runClient' }.configureEach { t ->\n"
                  "        t.doFirst { t.args('--quickPlaySingleplayer', 'AbsensPlay') }\n"
                  "    }\n"
                  "}\n";
        return output ? path : std::filesystem::path();
    }
}

MinecraftDevProject::~MinecraftDevProject()
{
    if (process_) CloseHandle(static_cast<HANDLE>(process_));
    if (outputPipe_) CloseHandle(static_cast<HANDLE>(outputPipe_));
}

bool MinecraftDevProject::Open(const std::filesystem::path& directory, std::string& message)
{
    if (IsTaskRunning())
    {
        message = "Wait for the active Gradle task to finish before switching projects.";
        return false;
    }

    std::error_code error;
    const auto absolute = std::filesystem::weakly_canonical(directory, error);
    if (error || !std::filesystem::is_directory(absolute))
    {
        message = "The selected path is not an accessible project directory.";
        return false;
    }

    if (IsAbsensCraftWorld(absolute))
    {
        root_ = absolute;
        detectedTarget_ = "AbsensCraft";
        taskStatus_ = "This project runs in the World Preview. It has no Gradle tasks.";
        message = "GhostPunk project loaded. Open World Preview to walk it.";
        return true;
    }

    const bool hasWrapper = std::filesystem::is_regular_file(absolute / "gradlew.bat");
    const bool hasBuild = std::filesystem::is_regular_file(absolute / "build.gradle")
        || std::filesystem::is_regular_file(absolute / "build.gradle.kts");
    if (!hasWrapper || !hasBuild)
    {
        message = "This workflow requires a Gradle Minecraft project with gradlew.bat and build.gradle (or build.gradle.kts).";
        return false;
    }

    std::string buildContents;
    for (const auto* name : {"build.gradle", "build.gradle.kts", "settings.gradle", "settings.gradle.kts"})
    {
        std::ifstream input(absolute / name, std::ios::binary);
        if (input) buildContents.append(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    }
    std::string lowerBuild = buildContents;
    std::transform(lowerBuild.begin(), lowerBuild.end(), lowerBuild.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::string target;
    if (lowerBuild.find("net.neoforged.moddev") != std::string::npos || std::filesystem::exists(absolute / "src" / "main" / "templates" / "META-INF" / "neoforge.mods.toml"))
        target = "NeoForge";
    else if (lowerBuild.find("fabric-loom") != std::string::npos || std::filesystem::exists(absolute / "src" / "main" / "resources" / "fabric.mod.json"))
        target = "Fabric";
    else if (lowerBuild.find("net.minecraftforge.gradle") != std::string::npos || std::filesystem::exists(absolute / "src" / "main" / "resources" / "META-INF" / "mods.toml"))
        target = "Forge";
    else target = "Unknown Gradle Minecraft target";

    root_ = absolute;
    detectedTarget_ = std::move(target);
    taskStatus_ = "Project loaded. No Gradle task started.";
    message = "Minecraft development project loaded.";
    return true;
}

bool MinecraftDevProject::StartGradleTask(const std::wstring& task, std::string& message)
{
    if (!IsOpen())
    {
        message = "Open a Gradle Minecraft project first.";
        return false;
    }
    if (IsTaskRunning())
    {
        message = "A Gradle task is already running.";
        return false;
    }
    const bool freshPlay = task == L"playFresh";
    if (task != L"runClient" && task != L"build" && task != L"test" && !freshPlay)
    {
        message = "This task is not enabled in the project workspace.";
        return false;
    }
    if (!std::filesystem::is_regular_file(root_ / "gradlew.bat"))
    {
        message = "This project has no Gradle wrapper. GhostPunk runs in the World Preview.";
        return false;
    }

    SECURITY_ATTRIBUTES security{};
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;
    HANDLE outputRead = nullptr;
    HANDLE outputWrite = nullptr;
    if (!CreatePipe(&outputRead, &outputWrite, &security, 0))
    {
        message = "Could not create the in-app terminal pipe (Windows error " + std::to_string(GetLastError()) + ").";
        return false;
    }
    SetHandleInformation(outputRead, HANDLE_FLAG_INHERIT, 0);
    HANDLE input = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &security, OPEN_EXISTING, 0, nullptr);
    if (input == INVALID_HANDLE_VALUE)
    {
        CloseHandle(outputRead);
        CloseHandle(outputWrite);
        message = "Could not prepare Gradle task input (Windows error " + std::to_string(GetLastError()) + ").";
        return false;
    }

    std::wstring command = L"cmd.exe /d /s /c \"chcp 65001>nul & " + ToolchainPrefix() + L"gradlew.bat --no-daemon --console=plain ";
    if (freshPlay)
    {
        const std::filesystem::path initScript = WriteQuickPlayInitScript();
        if (initScript.empty())
        {
            CloseHandle(input);
            CloseHandle(outputRead);
            CloseHandle(outputWrite);
            message = "Could not write the quick-play Gradle init script.";
            return false;
        }
        command += L"-I \"" + initScript.wstring() + L"\" runClient";
    }
    else command += task;
    command += L"\"";
    std::vector<wchar_t> mutableCommand(command.begin(), command.end());
    mutableCommand.push_back(L'\0');

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = input;
    startup.hStdOutput = outputWrite;
    startup.hStdError = outputWrite;
    PROCESS_INFORMATION processInfo{};
    const BOOL created = CreateProcessW(
        nullptr,
        mutableCommand.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
        nullptr,
        root_.c_str(),
        &startup,
        &processInfo);
    if (!created)
    {
        CloseHandle(input);
        CloseHandle(outputRead);
        CloseHandle(outputWrite);
        message = "Could not start Gradle (Windows error " + std::to_string(GetLastError()) + ").";
        return false;
    }

    CloseHandle(input);
    CloseHandle(outputWrite);
    CloseHandle(processInfo.hThread);
    process_ = processInfo.hProcess;
    outputPipe_ = outputRead;
    taskOutput_.clear();
    taskStatus_ = "Running Gradle task: " + Utf8FromWide(task);
    message = taskStatus_ + ". Build and game output is captured in AbsensCraft's Output Log.";
    return true;
}

bool MinecraftDevProject::StartResumeWorldPlay(std::string& message)
{
    if (!IsOpen() || IsTaskRunning())
    {
        message = "Open a Gradle Minecraft project and wait for any running task first.";
        return false;
    }
    if (!std::filesystem::is_regular_file(root_ / "run" / "saves" / "AbsensPlay" / "level.dat"))
    {
        message = "There is no previous play world to resume. Use Play New World first.";
        return false;
    }
    return StartGradleTask(L"playFresh", message);
}

bool MinecraftDevProject::StartFreshWorldPlay(std::string& message)
{
    if (!IsOpen() || IsTaskRunning())
    {
        message = "Open a Gradle Minecraft project and wait for any running task first.";
        return false;
    }
    const std::filesystem::path saves = root_ / "run" / "saves";
    const std::filesystem::path templateWorld = saves / "AbsensTemplate";
    // Minecraft 26.2 keeps the world generation settings in their own file; without it the world fails to load.
    for (const char* required : {"level.dat", "data/minecraft/world_gen_settings.dat"})
    {
        if (!std::filesystem::is_regular_file(templateWorld / required))
        {
            message = std::string("The template world run/saves/AbsensTemplate is missing ") + required +
                ". Copy level.dat and data/minecraft/world_gen_settings.dat from one creative world into it.";
            return false;
        }
    }
    std::error_code error;
    const std::filesystem::path play = saves / "AbsensPlay";
    // Keep the previous play world as a dated archive (still openable from the game's world list)
    // instead of deleting it, so persistence across sessions can be checked later.
    if (std::filesystem::exists(play, error))
    {
        SYSTEMTIME now;
        GetLocalTime(&now);
        char stamp[40];
        std::snprintf(stamp, sizeof(stamp), "AbsensPlay_%04d%02d%02d-%02d%02d%02d", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
        std::filesystem::rename(play, saves / stamp, error);
        if (error)
        {
            message = "Could not archive the previous play world: " + error.message();
            return false;
        }
    }
    // Keep only the newest few archives so the saves folder stays small.
    std::vector<std::filesystem::path> archives;
    for (const auto& entry : std::filesystem::directory_iterator(saves, error))
        if (entry.is_directory() && entry.path().filename().string().rfind("AbsensPlay_", 0) == 0) archives.push_back(entry.path());
    std::sort(archives.begin(), archives.end());
    constexpr size_t KeepArchives = 5;
    for (size_t i = 0; archives.size() > KeepArchives && i < archives.size() - KeepArchives; ++i)
        std::filesystem::remove_all(archives[i], error);
    error.clear();
    std::filesystem::copy(templateWorld, play, std::filesystem::copy_options::recursive, error);
    if (error)
    {
        message = "Could not create the fresh world: " + error.message();
        return false;
    }
    return StartGradleTask(L"playFresh", message);
}

void MinecraftDevProject::RefreshTaskState()
{
    if (outputPipe_)
    {
        const HANDLE pipe = static_cast<HANDLE>(outputPipe_);
        DWORD available = 0;
        while (PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr) && available > 0)
        {
            char bytes[8192];
            DWORD received = 0;
            const DWORD requested = (std::min)(available, static_cast<DWORD>(sizeof(bytes)));
            if (!ReadFile(pipe, bytes, requested, &received, nullptr) || received == 0) break;
            taskOutput_.append(bytes, received);
            constexpr size_t MaxOutput = 512 * 1024;
            if (taskOutput_.size() > MaxOutput) taskOutput_.erase(0, taskOutput_.size() - MaxOutput);
        }
    }
    if (!process_) return;
    const HANDLE process = static_cast<HANDLE>(process_);
    if (WaitForSingleObject(process, 0) != WAIT_OBJECT_0) return;
    DWORD exitCode = 1;
    GetExitCodeProcess(process, &exitCode);
    CloseHandle(process);
    process_ = nullptr;
    if (outputPipe_)
    {
        CloseHandle(static_cast<HANDLE>(outputPipe_));
        outputPipe_ = nullptr;
    }
    taskStatus_ = exitCode == 0
        ? "Gradle task completed successfully."
        : "Gradle task failed with exit code " + std::to_string(exitCode) + ".";
}
}
