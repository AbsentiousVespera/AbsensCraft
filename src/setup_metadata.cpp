#include "setup_metadata.h"

#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <map>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace absenscraft
{
namespace
{
    struct Json
    {
        enum class Type { Null, Boolean, Number, String, Array, Object } type = Type::Null;
        bool boolean = false;
        std::string string;
        std::vector<Json> array;
        std::map<std::string, Json> object;

        const Json* Get(const std::string& key) const
        {
            const auto it = object.find(key);
            return it == object.end() ? nullptr : &it->second;
        }

        std::string StringOrEmpty() const
        {
            return (type == Type::String || type == Type::Number) ? string : std::string{};
        }
    };

    class JsonParser
    {
    public:
        explicit JsonParser(const std::string& input) : input_(input) {}

        Json Parse()
        {
            Json result = ParseValue();
            SkipSpace();
            if (position_ != input_.size())
                throw std::runtime_error("Unexpected data after JSON document.");
            return result;
        }

    private:
        const std::string& input_;
        size_t position_ = 0;

        void SkipSpace()
        {
            while (position_ < input_.size() && std::isspace(static_cast<unsigned char>(input_[position_])))
                ++position_;
        }

        char Take()
        {
            if (position_ >= input_.size())
                throw std::runtime_error("Unexpected end of JSON document.");
            return input_[position_++];
        }

        bool Consume(char expected)
        {
            SkipSpace();
            if (position_ < input_.size() && input_[position_] == expected)
            {
                ++position_;
                return true;
            }
            return false;
        }

        void Expect(char expected)
        {
            if (!Consume(expected))
                throw std::runtime_error("Malformed JSON document.");
        }

        std::string ParseString()
        {
            Expect('"');
            std::string value;
            while (true)
            {
                const char ch = Take();
                if (ch == '"')
                    return value;
                if (ch != '\\')
                {
                    value.push_back(ch);
                    continue;
                }

                const char escaped = Take();
                switch (escaped)
                {
                case '"': value.push_back('"'); break;
                case '\\': value.push_back('\\'); break;
                case '/': value.push_back('/'); break;
                case 'b': value.push_back('\b'); break;
                case 'f': value.push_back('\f'); break;
                case 'n': value.push_back('\n'); break;
                case 'r': value.push_back('\r'); break;
                case 't': value.push_back('\t'); break;
                case 'u':
                    // Metadata strings used as IDs and URLs are ASCII. Preserve a safe placeholder
                    // for other escaped Unicode rather than mis-decoding UTF-16 surrogate pairs.
                    for (int i = 0; i < 4; ++i)
                        (void)Take();
                    value.push_back('?');
                    break;
                default: throw std::runtime_error("Invalid JSON string escape.");
                }
            }
        }

        Json ParseValue()
        {
            SkipSpace();
            if (position_ >= input_.size())
                throw std::runtime_error("Missing JSON value.");

            const char ch = input_[position_];
            if (ch == '{')
            {
                ++position_;
                Json value;
                value.type = Json::Type::Object;
                if (Consume('}')) return value;
                do
                {
                    SkipSpace();
                    std::string key = ParseString();
                    Expect(':');
                    value.object.emplace(std::move(key), ParseValue());
                } while (Consume(','));
                Expect('}');
                return value;
            }
            if (ch == '[')
            {
                ++position_;
                Json value;
                value.type = Json::Type::Array;
                if (Consume(']')) return value;
                do { value.array.push_back(ParseValue()); } while (Consume(','));
                Expect(']');
                return value;
            }
            if (ch == '"')
            {
                Json value;
                value.type = Json::Type::String;
                value.string = ParseString();
                return value;
            }
            if (input_.compare(position_, 4, "true") == 0)
            {
                position_ += 4;
                Json value; value.type = Json::Type::Boolean; value.boolean = true; return value;
            }
            if (input_.compare(position_, 5, "false") == 0)
            {
                position_ += 5;
                Json value; value.type = Json::Type::Boolean; return value;
            }
            if (input_.compare(position_, 4, "null") == 0)
            {
                position_ += 4;
                return {};
            }

            Json value;
            value.type = Json::Type::Number;
            const size_t start = position_;
            while (position_ < input_.size())
            {
                const char numberCh = input_[position_];
                if (!(std::isdigit(static_cast<unsigned char>(numberCh)) || numberCh == '-' || numberCh == '+' || numberCh == '.' || numberCh == 'e' || numberCh == 'E'))
                    break;
                ++position_;
            }
            if (start == position_)
                throw std::runtime_error("Malformed JSON value.");
            value.string = input_.substr(start, position_ - start);
            return value;
        }
    };

    std::wstring Widen(const std::string& value)
    {
        if (value.empty()) return {};
        const int length = MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0);
        if (length <= 0) throw std::runtime_error("Could not encode request URL.");
        std::wstring result(static_cast<size_t>(length), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), result.data(), length);
        return result;
    }

    std::string HttpGet(const std::string& url)
    {
        const std::wstring wideUrl = Widen(url);
        URL_COMPONENTS parts{};
        parts.dwStructSize = sizeof(parts);
        parts.dwSchemeLength = static_cast<DWORD>(-1);
        parts.dwHostNameLength = static_cast<DWORD>(-1);
        parts.dwUrlPathLength = static_cast<DWORD>(-1);
        parts.dwExtraInfoLength = static_cast<DWORD>(-1);
        if (!WinHttpCrackUrl(wideUrl.c_str(), 0, 0, &parts))
            throw std::runtime_error("Could not parse metadata URL.");

        const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
        std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);
        if (parts.dwExtraInfoLength > 0)
            path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);

        HINTERNET session = WinHttpOpen(L"AbsensCraft/0.1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session) throw std::runtime_error("Could not start the Windows HTTP client.");
        WinHttpSetTimeouts(session, 5000, 5000, 10000, 10000);

        const INTERNET_PORT port = parts.nPort;
        HINTERNET connection = WinHttpConnect(session, host.c_str(), port, 0);
        if (!connection)
        {
            WinHttpCloseHandle(session);
            throw std::runtime_error("Could not connect to metadata host.");
        }

        const DWORD flags = parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET request = WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr,
            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
        if (!request)
        {
            WinHttpCloseHandle(connection);
            WinHttpCloseHandle(session);
            throw std::runtime_error("Could not create metadata request.");
        }

        std::string body;
        if (WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(request, nullptr))
        {
            DWORD status = 0;
            DWORD statusSize = sizeof(status);
            WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX);
            if (status < 200 || status >= 300)
            {
                WinHttpCloseHandle(request);
                WinHttpCloseHandle(connection);
                WinHttpCloseHandle(session);
                throw std::runtime_error("Metadata source returned HTTP " + std::to_string(status) + ".");
            }

            DWORD available = 0;
            do
            {
                available = 0;
                if (!WinHttpQueryDataAvailable(request, &available)) break;
                if (available == 0) break;
                std::string chunk(available, '\0');
                DWORD received = 0;
                if (!WinHttpReadData(request, chunk.data(), available, &received)) break;
                chunk.resize(received);
                body += chunk;
            } while (available > 0);
        }
        else
        {
            WinHttpCloseHandle(request);
            WinHttpCloseHandle(connection);
            WinHttpCloseHandle(session);
            throw std::runtime_error("Could not download metadata. Check the network connection and try again.");
        }

        WinHttpCloseHandle(request);
        WinHttpCloseHandle(connection);
        WinHttpCloseHandle(session);
        if (body.empty()) throw std::runtime_error("Metadata response was empty.");
        return body;
    }

    class Sha1
    {
    public:
        Sha1()
        {
            if (BCryptOpenAlgorithmProvider(&algorithm_, BCRYPT_SHA1_ALGORITHM, nullptr, 0) < 0)
                throw std::runtime_error("Windows SHA-1 provider is unavailable.");
            DWORD objectLength = 0;
            DWORD resultLength = 0;
            if (BCryptGetProperty(algorithm_, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objectLength), sizeof(objectLength), &resultLength, 0) < 0)
                throw std::runtime_error("Could not initialize SHA-1 hashing.");
            object_.resize(objectLength);
            if (BCryptCreateHash(algorithm_, &hash_, object_.data(), objectLength, nullptr, 0, 0) < 0)
                throw std::runtime_error("Could not initialize SHA-1 hashing.");
        }

        ~Sha1()
        {
            if (hash_) BCryptDestroyHash(hash_);
            if (algorithm_) BCryptCloseAlgorithmProvider(algorithm_, 0);
        }

        void Update(const unsigned char* data, size_t size)
        {
            if (BCryptHashData(hash_, const_cast<PUCHAR>(data), static_cast<ULONG>(size), 0) < 0)
                throw std::runtime_error("Could not calculate SHA-1 hash.");
        }

        std::string Finish()
        {
            std::array<unsigned char, 20> digest{};
            if (BCryptFinishHash(hash_, digest.data(), static_cast<ULONG>(digest.size()), 0) < 0)
                throw std::runtime_error("Could not finish SHA-1 hash.");
            std::ostringstream text;
            text << std::hex << std::setfill('0');
            for (const unsigned char byte : digest) text << std::setw(2) << static_cast<unsigned int>(byte);
            return text.str();
        }

    private:
        BCRYPT_ALG_HANDLE algorithm_ = nullptr;
        BCRYPT_HASH_HANDLE hash_ = nullptr;
        std::vector<unsigned char> object_;
    };

    std::string HashFile(const std::filesystem::path& path)
    {
        std::ifstream input(path, std::ios::binary);
        if (!input) throw std::runtime_error("Could not read an existing cached artifact.");
        Sha1 hash;
        std::array<unsigned char, 64 * 1024> buffer{};
        while (input)
        {
            input.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
            const auto count = input.gcount();
            if (count > 0) hash.Update(buffer.data(), static_cast<size_t>(count));
        }
        return hash.Finish();
    }

    std::string NormalizeSha1(std::string value)
    {
        while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) value.pop_back();
        const size_t separator = value.find_first_of(" \t\r\n");
        if (separator != std::string::npos) value.resize(separator);
        for (char& ch : value) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (value.size() != 40) return {};
        for (const char ch : value)
            if (!std::isxdigit(static_cast<unsigned char>(ch))) return {};
        return value;
    }

    void DownloadAndHash(const std::string& url, const std::filesystem::path& destination,
        const std::string& expectedSha1, unsigned long long expectedSize)
    {
        const std::wstring wideUrl = Widen(url);
        URL_COMPONENTS parts{};
        parts.dwStructSize = sizeof(parts);
        parts.dwSchemeLength = static_cast<DWORD>(-1);
        parts.dwHostNameLength = static_cast<DWORD>(-1);
        parts.dwUrlPathLength = static_cast<DWORD>(-1);
        parts.dwExtraInfoLength = static_cast<DWORD>(-1);
        if (!WinHttpCrackUrl(wideUrl.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS)
            throw std::runtime_error("Artifact source is not a valid HTTPS URL.");

        const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
        std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);
        if (parts.dwExtraInfoLength > 0) path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
        HINTERNET session = WinHttpOpen(L"AbsensCraft/0.1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session) throw std::runtime_error("Could not start the Windows HTTP client.");
        WinHttpSetTimeouts(session, 5000, 5000, 15000, 30000);
        HINTERNET connection = WinHttpConnect(session, host.c_str(), parts.nPort, 0);
        if (!connection)
        {
            WinHttpCloseHandle(session);
            throw std::runtime_error("Could not connect to artifact host.");
        }
        HINTERNET request = WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr,
            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (!request)
        {
            WinHttpCloseHandle(connection);
            WinHttpCloseHandle(session);
            throw std::runtime_error("Could not create artifact request.");
        }

        const auto cleanup = [&]
        {
            WinHttpCloseHandle(request);
            WinHttpCloseHandle(connection);
            WinHttpCloseHandle(session);
        };
        if (!WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !WinHttpReceiveResponse(request, nullptr))
        {
            cleanup();
            throw std::runtime_error("Could not download artifact. Check the network connection and try again.");
        }
        DWORD status = 0;
        DWORD statusSize = sizeof(status);
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX);
        if (status < 200 || status >= 300)
        {
            cleanup();
            throw std::runtime_error("Artifact source returned HTTP " + std::to_string(status) + ".");
        }

        std::ofstream output(destination, std::ios::binary | std::ios::trunc);
        if (!output)
        {
            cleanup();
            throw std::runtime_error("Could not create the artifact file in the download cache.");
        }
        Sha1 hash;
        unsigned long long totalBytes = 0;
        std::array<unsigned char, 64 * 1024> buffer{};
        bool readOkay = true;
        while (true)
        {
            DWORD received = 0;
            if (!WinHttpReadData(request, buffer.data(), static_cast<DWORD>(buffer.size()), &received))
            {
                readOkay = false;
                break;
            }
            if (received == 0) break;
            output.write(reinterpret_cast<const char*>(buffer.data()), received);
            if (!output)
            {
                readOkay = false;
                break;
            }
            hash.Update(buffer.data(), received);
            totalBytes += received;
        }
        cleanup();
        output.close();
        if (!readOkay)
        {
            std::filesystem::remove(destination);
            throw std::runtime_error("Artifact download was interrupted.");
        }
        if (expectedSize != 0 && expectedSize != totalBytes)
        {
            std::filesystem::remove(destination);
            throw std::runtime_error("Artifact size did not match its metadata.");
        }
        if (hash.Finish() != expectedSha1)
        {
            std::filesystem::remove(destination);
            throw std::runtime_error("Artifact SHA-1 did not match its verified metadata.");
        }
    }

    std::string FilenameFromUrl(const std::string& url)
    {
        size_t end = url.find_first_of("?#");
        if (end == std::string::npos) end = url.size();
        const size_t slash = url.rfind('/', end);
        std::string name = slash == std::string::npos ? "artifact.bin" : url.substr(slash + 1, end - slash - 1);
        if (name.empty() || name == "." || name == "..") name = "artifact.bin";
        for (char& ch : name)
            if (!(std::isalnum(static_cast<unsigned char>(ch)) || ch == '.' || ch == '-' || ch == '_' || ch == '+')) ch = '_';
        return name;
    }

    std::string GetString(const Json& object, const std::string& key)
    {
        const Json* value = object.Get(key);
        return value ? value->StringOrEmpty() : std::string{};
    }

    unsigned long long GetSize(const Json& object, const std::string& key)
    {
        const Json* value = object.Get(key);
        if (!value || value->type != Json::Type::Number) return 0;
        try { return std::stoull(value->string); } catch (...) { return 0; }
    }

    bool RuleMatches(const Json& rule)
    {
        const Json* os = rule.Get("os");
        if (os)
        {
            const std::string name = GetString(*os, "name");
            if (!name.empty() && name != "windows") return false;
            const std::string arch = GetString(*os, "arch");
            if (!arch.empty())
            {
                try
                {
                    if (!std::regex_search("x86_64", std::regex(arch))) return false;
                }
                catch (...) { return false; }
            }
            const std::string version = GetString(*os, "version");
            if (!version.empty())
            {
                try
                {
                    if (!std::regex_search("10.0", std::regex(version))) return false;
                }
                catch (...) { return false; }
            }
        }

        const Json* features = rule.Get("features");
        if (features && features->type == Json::Type::Object)
        {
            for (const auto& feature : features->object)
                if (feature.second.type == Json::Type::Boolean && feature.second.boolean)
                    return false;
        }
        return true;
    }

    bool LibraryAllowed(const Json& library)
    {
        const Json* rules = library.Get("rules");
        if (!rules || rules->type != Json::Type::Array) return true;
        bool allowed = false;
        for (const Json& rule : rules->array)
            if (RuleMatches(rule))
                allowed = GetString(rule, "action") == "allow";
        return allowed;
    }

    void AddArtifact(InstallPlan& plan, PlannedArtifact artifact)
    {
        if (artifact.url.empty()) return;
        for (const auto& existing : plan.artifacts)
            if (existing.url == artifact.url) return;
        plan.artifacts.push_back(std::move(artifact));
    }

    void AddDownloadArtifact(InstallPlan& plan, const Json& download, const std::string& name,
        const std::string& purpose, bool platformSpecific)
    {
        PlannedArtifact artifact;
        artifact.name = name;
        artifact.purpose = purpose;
        artifact.url = GetString(download, "url");
        artifact.sha1 = GetString(download, "sha1");
        artifact.size = GetSize(download, "size");
        artifact.platformSpecific = platformSpecific;
        AddArtifact(plan, std::move(artifact));
    }

    bool AddMavenArtifact(InstallPlan& plan, const std::string& coordinate, const std::string& repository,
        const std::string& purpose, bool platformSpecific)
    {
        const size_t extensionPosition = coordinate.find('@');
        const std::string body = coordinate.substr(0, extensionPosition);
        const std::string extension = extensionPosition == std::string::npos ? "jar" : coordinate.substr(extensionPosition + 1);
        std::vector<std::string> fields;
        size_t start = 0;
        while (start <= body.size())
        {
            const size_t colon = body.find(':', start);
            fields.push_back(body.substr(start, colon == std::string::npos ? colon : colon - start));
            if (colon == std::string::npos) break;
            start = colon + 1;
        }
        if (fields.size() < 3 || fields.size() > 4) return false;

        std::string groupPath = fields[0];
        for (char& ch : groupPath) if (ch == '.') ch = '/';
        const std::string file = fields[1] + "-" + fields[2] +
            (fields.size() == 4 ? "-" + fields[3] : std::string{}) + "." + extension;
        PlannedArtifact artifact;
        artifact.name = file;
        artifact.purpose = purpose;
        artifact.url = repository + groupPath + "/" + fields[1] + "/" + fields[2] + "/" + file;
        artifact.platformSpecific = platformSpecific;
        AddArtifact(plan, std::move(artifact));
        return true;
    }

    void AddGameLibraries(InstallPlan& plan, const Json& libraries)
    {
        if (libraries.type != Json::Type::Array) return;
        for (const Json& library : libraries.array)
        {
            ++plan.libraryCount;
            if (!LibraryAllowed(library)) continue;
            const std::string name = GetString(library, "name");
            const Json* downloads = library.Get("downloads");
            const Json* artifact = downloads ? downloads->Get("artifact") : nullptr;
            if (artifact)
                AddDownloadArtifact(plan, *artifact, name, "Minecraft library", false);
            else
            {
                std::string repository = GetString(library, "url");
                if (repository.empty()) repository = "https://libraries.minecraft.net/";
                AddMavenArtifact(plan, name, repository, "Minecraft library", false);
            }

            const Json* natives = library.Get("natives");
            const Json* classifiers = downloads ? downloads->Get("classifiers") : nullptr;
            if (natives && classifiers)
            {
                std::string classifier = GetString(*natives, "windows");
                if (!classifier.empty())
                {
                    const size_t arch = classifier.find("${arch}");
                    if (arch != std::string::npos) classifier.replace(arch, 7, "64");
                    const Json* nativeArtifact = classifiers->Get(classifier);
                    if (nativeArtifact)
                        AddDownloadArtifact(plan, *nativeArtifact, name + " (Windows native)", "Windows native library", true);
                }
            }
        }
    }

    std::string UrlSafe(const std::string& value)
    {
        std::string result;
        for (const unsigned char ch : value)
        {
            if (std::isalnum(ch) || ch == '.' || ch == '_' || ch == '-')
                result.push_back(static_cast<char>(ch));
            else
            {
                static const char hex[] = "0123456789ABCDEF";
                result.push_back('%');
                result.push_back(hex[ch >> 4]);
                result.push_back(hex[ch & 0x0f]);
            }
        }
        return result;
    }

    void ReadGameVersions(MetadataSnapshot& result)
    {
        const Json manifest = JsonParser(HttpGet("https://piston-meta.mojang.com/mc/game/version_manifest_v2.json")).Parse();
        const Json* latest = manifest.Get("latest");
        if (latest) result.latestRelease = GetString(*latest, "release");
        const Json* versions = manifest.Get("versions");
        if (!versions || versions->type != Json::Type::Array)
            throw std::runtime_error("Mojang version manifest did not contain a version list.");

        for (const Json& entry : versions->array)
        {
            const std::string type = GetString(entry, "type");
            if (type != "release" && type != "snapshot") continue;
            GameVersion version;
            version.id = GetString(entry, "id");
            version.type = type;
            version.metadataUrl = GetString(entry, "url");
            if (!version.id.empty() && !version.metadataUrl.empty())
                result.gameVersions.push_back(std::move(version));
        }
        if (result.gameVersions.empty())
            throw std::runtime_error("Mojang did not return any usable game versions.");
    }

    void ReadFabricVersions(MetadataSnapshot& result, const std::string& gameVersion)
    {
        result.source = "Fabric Meta API";
        const std::string url = "https://meta.fabricmc.net/v2/versions/loader/" + UrlSafe(gameVersion);
        const Json response = JsonParser(HttpGet(url)).Parse();
        if (response.type != Json::Type::Array)
            throw std::runtime_error("Fabric metadata did not contain a loader list.");

        for (const Json& entry : response.array)
        {
            const Json* loader = entry.Get("loader");
            if (!loader) continue;
            LoaderVersion version;
            version.version = GetString(*loader, "version");
            version.source = url;
            const Json* stable = loader->Get("stable");
            version.stable = stable && stable->type == Json::Type::Boolean && stable->boolean;
            version.channel = version.stable ? "Stable" : "Preview";
            if (!version.version.empty()) result.loaderVersions.push_back(std::move(version));
        }
    }

    void ReadForgePromotions(MetadataSnapshot& result, const std::string& gameVersion)
    {
        result.source = "MinecraftForge promotions";
        const std::string url = "https://files.minecraftforge.net/net/minecraftforge/forge/promotions_slim.json";
        const Json response = JsonParser(HttpGet(url)).Parse();
        const Json* promotions = response.Get("promos");
        if (!promotions || promotions->type != Json::Type::Object)
            throw std::runtime_error("Forge promotions metadata did not contain a promotions map.");

        for (const std::string channel : {"recommended", "latest"})
        {
            const Json* value = promotions->Get(gameVersion + "-" + channel);
            if (!value || value->type != Json::Type::String) continue;
            LoaderVersion version;
            version.version = value->string;
            version.channel = channel == "recommended" ? "Recommended" : "Latest";
            version.stable = channel == "recommended";
            version.source = url;
            result.loaderVersions.push_back(std::move(version));
        }
        if (result.loaderVersions.empty())
            throw std::runtime_error("Forge has no recommended or latest promotion for this Minecraft version.");
    }

}

const char* LoaderName(LoaderKind loader)
{
    switch (loader)
    {
    case LoaderKind::Vanilla: return "Vanilla";
    case LoaderKind::Fabric: return "Fabric";
    case LoaderKind::Forge: return "Forge";
    case LoaderKind::NeoForge: return "NeoForge";
    }
    return "Unknown";
}

MetadataSnapshot FetchMetadata(const std::string& selectedGameVersion, LoaderKind loader)
{
    MetadataSnapshot result;
    try
    {
        ReadGameVersions(result);
        const std::string effectiveGameVersion = selectedGameVersion.empty() ? result.latestRelease : selectedGameVersion;
        switch (loader)
        {
        case LoaderKind::Vanilla:
            result.source = "Mojang launcher metadata";
            result.loaderVersions.push_back({"Vanilla", "Built-in", "https://piston-meta.mojang.com/mc/game/version_manifest_v2.json", true});
            break;
        case LoaderKind::Fabric:
            ReadFabricVersions(result, effectiveGameVersion);
            break;
        case LoaderKind::Forge:
            ReadForgePromotions(result, effectiveGameVersion);
            break;
        case LoaderKind::NeoForge:
            result.source = "NeoForged metadata API";
            result.error = "Automatic NeoForge version metadata is unavailable. Enter an exact version manually; compatibility will not be inferred.";
            break;
        }
    }
    catch (const std::exception& exception)
    {
        result.error = exception.what();
    }
    return result;
}

InstallPlan CreateInstallPlan(const GameVersion& game, LoaderKind loader, const std::string& loaderVersion)
{
    InstallPlan plan;
    plan.gameVersion = game.id;
    plan.gameType = game.type;
    plan.loaderName = LoaderName(loader);
    plan.loaderVersion = loaderVersion;
    plan.source = game.metadataUrl;
    try
    {
        const Json version = JsonParser(HttpGet(game.metadataUrl)).Parse();
        const Json* javaVersion = version.Get("javaVersion");
        if (javaVersion) plan.javaMajor = GetString(*javaVersion, "majorVersion");

        const Json* downloads = version.Get("downloads");
        const Json* client = downloads ? downloads->Get("client") : nullptr;
        if (client)
        {
            plan.clientUrl = GetString(*client, "url");
            plan.clientSha1 = GetString(*client, "sha1");
            plan.clientSize = GetSize(*client, "size");
            AddDownloadArtifact(plan, *client, "minecraft-" + game.id + "-client.jar", "Minecraft client", false);
        }

        const Json* libraries = version.Get("libraries");
        if (libraries && libraries->type == Json::Type::Array)
            AddGameLibraries(plan, *libraries);

        const Json* assetIndex = version.Get("assetIndex");
        if (assetIndex)
        {
            PlannedArtifact assetArtifact;
            assetArtifact.name = "asset-index-" + GetString(*assetIndex, "id") + ".json";
            assetArtifact.purpose = "Minecraft asset index";
            assetArtifact.url = GetString(*assetIndex, "url");
            assetArtifact.sha1 = GetString(*assetIndex, "sha1");
            assetArtifact.size = GetSize(*assetIndex, "size");
            AddArtifact(plan, std::move(assetArtifact));

            const std::string assetIndexUrl = GetString(*assetIndex, "url");
            if (!assetIndexUrl.empty())
            {
                const Json index = JsonParser(HttpGet(assetIndexUrl)).Parse();
                const Json* objects = index.Get("objects");
                if (!objects || objects->type != Json::Type::Object)
                    throw std::runtime_error("Minecraft asset index did not contain an object map.");
                for (const auto& object : objects->object)
                {
                    const std::string hash = GetString(object.second, "hash");
                    if (hash.size() != 40) continue;
                    PlannedArtifact asset;
                    asset.name = object.first;
                    asset.purpose = "Minecraft game asset";
                    asset.url = "https://resources.download.minecraft.net/" + hash.substr(0, 2) + "/" + hash;
                    asset.sha1 = hash;
                    asset.size = GetSize(object.second, "size");
                    AddArtifact(plan, std::move(asset));
                }
            }
        }

        const Json* logging = version.Get("logging");
        const Json* clientLogging = logging ? logging->Get("client") : nullptr;
        const Json* loggingFile = clientLogging ? clientLogging->Get("file") : nullptr;
        if (loggingFile)
            AddDownloadArtifact(plan, *loggingFile, GetString(*loggingFile, "id"), "Minecraft logging configuration", false);

        if (loader == LoaderKind::Fabric && loaderVersion != "Vanilla")
        {
            const std::string url = "https://meta.fabricmc.net/v2/versions/loader/" + UrlSafe(game.id) + "/" + UrlSafe(loaderVersion);
            const Json fabric = JsonParser(HttpGet(url)).Parse();
            const Json* loaderInfo = fabric.Get("loader");
            if (loaderInfo)
            {
                plan.loaderArtifact = GetString(*loaderInfo, "maven");
                AddMavenArtifact(plan, plan.loaderArtifact, "https://maven.fabricmc.net/", "Fabric Loader", false);
            }
            plan.loaderArtifactUrl = url;
            const Json* launcherMeta = fabric.Get("launcherMeta");
            const Json* fabricLibraries = launcherMeta ? launcherMeta->Get("libraries") : nullptr;
            if (fabricLibraries)
            {
                for (const char* key : {"common", "client"})
                {
                    const Json* list = fabricLibraries->Get(key);
                    if (list && list->type == Json::Type::Array)
                    {
                        for (const Json& library : list->array)
                        {
                            ++plan.libraryCount;
                            const std::string coordinate = GetString(library, "name");
                            std::string repository = GetString(library, "url");
                            if (repository.empty()) repository = "https://maven.fabricmc.net/";
                            if (!repository.empty() && repository.back() != '/') repository.push_back('/');
                            AddMavenArtifact(plan, coordinate, repository, "Fabric Loader dependency", false);
                        }
                    }
                }
            }
        }
        else if (loader == LoaderKind::NeoForge)
        {
            if (loaderVersion.empty() || !std::isalnum(static_cast<unsigned char>(loaderVersion.front())) ||
                !std::all_of(loaderVersion.begin(), loaderVersion.end(), [](unsigned char ch)
                    { return std::isalnum(ch) || ch == '.' || ch == '-' || ch == '+' || ch == '_'; }))
                throw std::runtime_error("Enter a NeoForge version using letters, numbers, dots, hyphens, plus signs, or underscores.");

            const std::string repository = "https://maven.neoforged.net/releases/";
            const std::string artifactVersion = loaderVersion;
            const std::string fileName = "neoforge-" + artifactVersion + "-installer.jar";
            plan.loaderArtifact = "net.neoforged:neoforge:" + artifactVersion + ":installer";
            plan.loaderArtifactUrl = repository + "net/neoforged/neoforge/" + artifactVersion + "/" + fileName;
            PlannedArtifact neoForgeInstaller;
            neoForgeInstaller.name = fileName;
            neoForgeInstaller.purpose = "Manually selected NeoForge installer (SHA-1 resolved from official Maven before download)";
            neoForgeInstaller.url = plan.loaderArtifactUrl;
            AddArtifact(plan, std::move(neoForgeInstaller));
        }
        else if (loader == LoaderKind::Forge)
        {
            const std::string coordinateVersion = game.id + "-" + loaderVersion;
            plan.loaderArtifact = "net.minecraftforge:forge:" + coordinateVersion + ":installer";
            plan.loaderArtifactUrl = "https://maven.minecraftforge.net/net/minecraftforge/forge/" + coordinateVersion +
                "/forge-" + coordinateVersion + "-installer.jar";
            PlannedArtifact forgeInstaller;
            forgeInstaller.name = "forge-" + coordinateVersion + "-installer.jar";
            forgeInstaller.purpose = "Forge installer (SHA-1 will be resolved from Maven before download)";
            forgeInstaller.url = plan.loaderArtifactUrl;
            AddArtifact(plan, std::move(forgeInstaller));
        }
        else
        {
            plan.loaderArtifact = "Vanilla (no mod loader)";
        }

        if (plan.clientUrl.empty())
            throw std::runtime_error("Mojang metadata did not provide a client download for this version.");
        if (loader == LoaderKind::Forge)
            plan.source += " | Forge promotions: https://files.minecraftforge.net/net/minecraftforge/forge/promotions_slim.json";
        else if (loader == LoaderKind::Fabric)
            plan.source += " | Fabric Meta API: https://meta.fabricmc.net/";
        else if (loader == LoaderKind::NeoForge)
            plan.source += " | NeoForge official Maven: https://maven.neoforged.net/releases/ (manual version; compatibility not verified)";
    }
    catch (const std::exception& exception)
    {
        plan.error = exception.what();
    }
    return plan;
}

DownloadResult DownloadPlannedArtifacts(const InstallPlan& plan, const std::filesystem::path& root,
    std::atomic_size_t& completedArtifacts)
{
    DownloadResult result;
    try
    {
        if (!plan.error.empty()) throw std::runtime_error("The plan contains an error and cannot be downloaded.");
        if (plan.artifacts.empty()) throw std::runtime_error("The plan has no artifacts to download.");

        std::vector<std::string> expectedHashes;
        expectedHashes.reserve(plan.artifacts.size());
        for (const PlannedArtifact& artifact : plan.artifacts)
        {
            std::string expected = NormalizeSha1(artifact.sha1);
            if (expected.empty())
            {
                const std::string sidecar = HttpGet(artifact.url + ".sha1");
                expected = NormalizeSha1(sidecar);
                if (expected.empty())
                    throw std::runtime_error("Could not resolve a valid SHA-1 for " + artifact.name + ". No files were downloaded.");
            }
            expectedHashes.push_back(std::move(expected));
        }

        result.directory = root / plan.gameVersion / (plan.loaderName + "-" + plan.loaderVersion);
        std::filesystem::create_directories(result.directory);
        completedArtifacts.store(0);
        for (size_t i = 0; i < plan.artifacts.size(); ++i)
        {
            const PlannedArtifact& artifact = plan.artifacts[i];
            const std::string& expected = expectedHashes[i];
            const std::filesystem::path destination = result.directory / (expected + "-" + FilenameFromUrl(artifact.url));
            if (std::filesystem::exists(destination))
            {
                bool valid = false;
                try
                {
                    const bool sizeMatches = artifact.size == 0 || std::filesystem::file_size(destination) == artifact.size;
                    valid = sizeMatches && HashFile(destination) == expected;
                }
                catch (...) { valid = false; }
                if (valid)
                {
                    ++result.alreadyCached;
                    completedArtifacts.fetch_add(1);
                    continue;
                }
                std::filesystem::remove(destination);
            }

            std::filesystem::path temporary = destination;
            temporary += L".part";
            if (std::filesystem::exists(temporary)) std::filesystem::remove(temporary);
            try
            {
                DownloadAndHash(artifact.url, temporary, expected, artifact.size);
                std::filesystem::rename(temporary, destination);
            }
            catch (...)
            {
                if (std::filesystem::exists(temporary)) std::filesystem::remove(temporary);
                throw;
            }
            ++result.downloaded;
            completedArtifacts.fetch_add(1);
        }
    }
    catch (const std::exception& exception)
    {
        result.error = exception.what();
    }
    return result;
}
}
