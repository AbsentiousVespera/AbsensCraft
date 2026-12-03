# Full modpack development requirements

This document distinguishes a **modpack editor** (curating and validating a collection of existing mods and assets) from a **mod development environment** (writing and building new Java mods). AbsensCraft should target the first as its core product and offer the second as an optional, explicit workflow.

## Product requirements

### 1. Project and target definition

- A project needs a stable identity, display name, version, author, description, game version, loader family, and exact loader version.
- Record client, dedicated-server, and shared content separately. Classify each selected mod for client/server compatibility and surface unknown compatibility for review.
- Keep edits in a project workspace with a manifest and user-owned configuration/override files. Never silently change a user's existing Minecraft installation.
- Persist a reproducible lock of every resolved mod version, source, filename, size, and cryptographic hash. Reopening a project should reproduce the same selection unless the user explicitly updates it.

### 2. Mod discovery and dependency resolution

- Search and resolve versions against a selected Minecraft version and loader. Show release channel, supported game versions/loaders, environment side, required/optional/incompatible dependencies, file details, and source before selection.
- Resolve required dependencies recursively; report conflicts, missing dependencies, incompatible versions, and cycles. Optional dependencies require an explicit policy or user choice.
- Validate files using publisher-provided hashes where available; retain provenance and the source page/URL in the project lock.
- Modrinth's official version API provides game/loader filters, dependency types, side/environment information, direct file URLs, and SHA-1/SHA-512 values. CurseForge access is a separate integration and its documentation says third-party mod managers must apply for an API key. Do not scrape either service as an undocumented substitute.
- Show licensing and distribution restrictions. A pack export must not bundle a mod file unless the source's permission and the selected export format allow it; prefer manifests that point to original downloads.

### 3. Pack content and output

- Manage mods, resource packs, shader packs, datapacks, configs, scripts, and other overrides as distinct content types, each with enablement, provenance, and client/server applicability.
- Import and export a documented pack format, initially Modrinth `.mrpack` plus a project-native manifest. Add CurseForge export only through its supported API/format and access terms.
- Produce a server pack separately from a client pack, excluding client-only files and including required server configuration. Include a clear manifest, version, loader installer/setup steps, and launch instructions.
- Validate archive paths, duplicate names, missing override files, hashes, manifest schema, and unresolved dependencies before export.

### 4. Instances, setup, and safe downloading

- Create isolated client and server test instances per project. Each instance needs its own game directory, loader/runtime files, Java executable selection, memory and JVM options, logs, and launch configuration.
- Keep downloads user-directed and scoped to a selected pack/instance. Show destinations, total known size, sources, hashes, progress, retries, cancellation, and cache status before and during transfer.
- Fetch authoritative game and loader metadata; never infer a compatible loader version from a version number. Cache metadata with timestamps and report when the app is using stale/offline data.
- Inspect installed Java runtimes and explain which one the selected target needs. Java requirements vary by Minecraft version; use the version metadata and the loader's official docs rather than hard-coding one global JDK.
- Treat credentials and API keys as secrets stored through Windows credential protection or requested per session; do not commit them or write them to project manifests/logs.

### 5. Validation and diagnostics

- Run the selected client and a dedicated server in separate, isolated directories with explicit launch arguments and a visible process state.
- Capture stdout/stderr, Minecraft logs, crash reports, exit code, and the exact pack/loader/Java versions used. Make paths openable from the UI.
- Offer staged validation: manifest/schema check, dependency and hash check, client launch, dedicated-server launch, and optional user-defined smoke-test checklist.
- A “ready” state must mean those checks passed for the selected target, not simply that downloads completed.

## Development tooling requirements (optional mod authoring)

The desktop application can remain native C++/Win32/Direct3D 11/ImGui. Building Java mods still requires the Java and Gradle toolchains used by the official mod loaders; native UI code cannot replace those ecosystems. To keep the language/tool cocktail controlled, AbsensCraft should invoke pinned Gradle wrappers and JDKs as external tools, while all product UI, project orchestration, validation, and diagnostics remain in C++.

- **Fabric:** Gradle wrapper, a compatible JDK, Fabric Loom, mappings, Fabric Loader/API and per-mod dependencies. Loom provisions Minecraft jars/mappings, mod dependencies, and run configurations. Split client/common source sets where appropriate to catch dedicated-server mistakes.
- **Forge:** the target-specific Forge MDK, its Gradle wrapper/plugin, and the JDK required by that Minecraft/Forge line. The official getting-started guide currently documents JDK 21 for its latest path; older game lines may differ.
- **NeoForge:** the target-specific MDK plus NeoGradle or ModDevGradle and a compatible JDK. Official docs describe Java 21 for the documented 1.21.11 setup; version-specific requirements must be resolved per target.
- Pin tool/plugin/mapping versions, verify downloaded artifacts, preserve the wrapper files, and provide isolated `build`, `runClient`, and `runServer` actions. Do not install toolchains until the user selects a development workflow and approves the requested downloads.
- A native code editor is not a prerequisite for pack curation. For mod source authoring, users may choose an external IDE; an editor integration is a later optional feature.

## Current implementation versus the target

Already present: native desktop shell, loader/game metadata refresh for supported sources, Windows-targeted artifact plan preview, explicit artifact download, SHA-1 verification, and a local cache.

Still required for a usable full pack workflow: project persistence, Modrinth catalog and dependency resolution, CurseForge integration/access decision, pack formats, config/override management, Java/runtime handling, isolated client/server instances, launcher and log capture, diagnostics/validation gates, and export/package generation. Actual mod authoring adds the optional Gradle/JDK/loader toolchains above.

The current artifact downloader is a cache step only. It does not install a loader, assemble a runnable instance, create a pack manifest, or prove that a pack works.

## Official references

- [Fabric Loom documentation](https://docs.fabricmc.net/develop/loom/)
- [Fabric development environment setup](https://docs.fabricmc.net/develop/getting-started/setting-up)
- [Forge getting started](https://docs.minecraftforge.net/en/latest/gettingstarted/)
- [NeoForge getting started for 1.21.11](https://docs.neoforged.net/docs/1.21.11/gettingstarted/)
- [NeoGradle](https://docs.neoforged.net/toolchain/docs/plugins/ng/)
- [NeoForge ModDevGradle](https://docs.neoforged.net/toolchain/docs/plugins/mdg/)
- [Modrinth list project versions API](https://docs.modrinth.com/api/operations/getprojectversions/)
- [Modrinth `.mrpack` format](https://support.modrinth.com/en/articles/8802351-modrinth-modpack-format-mrpack)
- [CurseForge REST API](https://docs.curseforge.com/rest-api/)
- [NeoForge modpack development guide](https://docs.neoforged.net/modpack/docs/)
