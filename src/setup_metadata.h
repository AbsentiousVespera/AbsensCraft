#pragma once

#include <string>
#include <vector>
#include <atomic>
#include <filesystem>

namespace absenscraft
{
    enum class LoaderKind
    {
        Vanilla,
        Fabric,
        Forge,
        NeoForge
    };

    struct GameVersion
    {
        std::string id;
        std::string type;
        std::string metadataUrl;
    };

    struct LoaderVersion
    {
        std::string version;
        std::string channel;
        std::string source;
        bool stable = false;
    };

    struct MetadataSnapshot
    {
        std::vector<GameVersion> gameVersions;
        std::vector<LoaderVersion> loaderVersions;
        std::string latestRelease;
        std::string source;
        std::string error;
    };

    struct PlannedArtifact
    {
        std::string name;
        std::string purpose;
        std::string url;
        std::string sha1;
        unsigned long long size = 0;
        bool platformSpecific = false;
    };

    struct InstallPlan
    {
        std::string gameVersion;
        std::string gameType;
        std::string loaderName;
        std::string loaderVersion;
        std::string loaderArtifact;
        std::string loaderArtifactUrl;
        std::string javaMajor;
        std::string clientUrl;
        std::string clientSha1;
        std::string source;
        unsigned long long clientSize = 0;
        size_t libraryCount = 0;
        std::vector<PlannedArtifact> artifacts;
        std::string error;
    };

    struct DownloadResult
    {
        std::filesystem::path directory;
        size_t downloaded = 0;
        size_t alreadyCached = 0;
        std::string error;
    };

    const char* LoaderName(LoaderKind loader);
    MetadataSnapshot FetchMetadata(const std::string& selectedGameVersion, LoaderKind loader);
    InstallPlan CreateInstallPlan(const GameVersion& game, LoaderKind loader, const std::string& loaderVersion);
    DownloadResult DownloadPlannedArtifacts(const InstallPlan& plan, const std::filesystem::path& root,
        std::atomic_size_t& completedArtifacts);
}
