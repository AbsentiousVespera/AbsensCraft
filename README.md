<p align="center"><img src="resources/absenscraft_logo.png" alt="AbsensCraft logo" width="160"></p>

# AbsensCraft

[![Build](https://github.com/AbsentiousVespera/AbsensCraft/actions/workflows/build.yml/badge.svg)](https://github.com/AbsentiousVespera/AbsensCraft/actions/workflows/build.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

AbsensCraft is an experimental native Windows application for Minecraft project setup and voxel-based creation. The current repository combines a C++ desktop shell, an editable voxel model, an early sparse-world runtime, and a native procedure editor. It is a development build, not a complete modpack manager or Java mod development environment.

## Current status

The project has working foundations and an automated core test target, but several product workflows remain incomplete. “Verified” below means the code path is covered by the listed build or tests; it does not mean every interaction has been manually tested on every Windows version.

### Implemented and verified

- **Native Windows app:** C++17, Win32, Dear ImGui, and Direct3D 11. The application and its Windows UI target compile with the build steps below.
- **Voxel model core:** bounded voxel grids, materials, edits, undo/redo, validation, `.acvox` persistence, OBJ export, and the JSON-lines agent protocol. The `AbsensCraftVoxelTests` CTest target exercises the model and protocol-related core; run it as shown below.
- **Voxel editor and runtime foundation:** native viewport, editor-to-runtime scene snapshot, sparse 64×64×64 world chunks, scene data/persistence, and a fixed-step C++ system loop. The native renderer is Windows/Direct3D 11-specific. The runtime is an early engine foundation, not a finished general-purpose game engine.
- **Procedure workspace:** a project-authored native block editor with a typed block catalog and `.acproc` JSON graph persistence. Its file format and agent operations are documented in [docs/BLOCK_PROCEDURE_PROTOCOL.md](docs/BLOCK_PROCEDURE_PROTOCOL.md). A limited exporter writes Minecraft `.mcfunction` commands and can install a function in an open Gradle project's resources. Event hooks and several control blocks are not implemented, and this output has not yet been verified in a running game.
- **User-directed setup downloads:** refreshable game/loader metadata, artifact planning, and explicit downloads to a local cache with available hash verification. Supported metadata sources and limits are described in the UI and source. A successful download is not a loader installation or runnable Minecraft instance.
- **Gradle Minecraft project workspace:** opens an existing Windows Gradle project by selecting its `build.gradle` or passing `--project <project-folder>`. It validates the wrapper and build file, then offers `build`, `test`, and `runClient`, capturing task output in AbsensCraft's Output Log. GhostPunk's configured Gradle task builds and packages its AbsensCraft C++ JNI runtime as part of that project workflow.
- **Voxel agent mode:** `AbsensCraft.exe --agent` accepts one JSON request per line and returns one response per line. See [docs/VOXEL_AGENT_PROTOCOL.md](docs/VOXEL_AGENT_PROTOCOL.md).

### Incomplete or not verified as a complete workflow

- No complete modpack manifest workflow, mod catalog and dependency resolution, pack import/export, Java runtime management, isolated client/server instances, or end-to-end Minecraft modpack validation. The project workspace runs the selected Gradle development task; it is not a general instance manager.
- Procedure-to-game support is an early `.mcfunction` exporter for a limited command subset. It does not generate loader-specific Java, automatically wire procedure events, or support wait/repeat blocks. Generated functions have not yet been tested in a live Minecraft client.
- No live in-process agent control, Blockly integration, or general Java source/build pipeline.
- The runtime has no texture pipeline or scene-driven camera and has only an initial playable voxel loop. General engine completeness and broad runtime behavior have not been established.
- The optional GhostPunk JNI adapter is off by default and requires a JDK. It is separate from the normal application build and is not a full Minecraft runtime integration.
- Manual NeoForge version entry does not establish compatibility. Metadata-dependent options should be treated as verified only when supported by their official metadata source.
- Only the automated core test target is covered by the documented test command. UI behavior, downloads against live services, packaging, and full game workflows require additional testing.

The longer-term pack and mod-development gaps are tracked in [docs/FULL_MODPACK_REQUIREMENTS.md](docs/FULL_MODPACK_REQUIREMENTS.md).

## Download

Prebuilt Windows builds are on the [Releases](https://github.com/AbsentiousVespera/AbsensCraft/releases) page. Unzip and run `AbsensCraft.exe`. No installer is needed. Each zip ships with a `.sha256` checksum.

The executable is not code-signed yet, so Windows SmartScreen may show "Windows protected your PC" on first launch. Choose **More info → Run anyway**, or build from source.

## Build requirements

- Windows 10 or later (the desktop application is only defined on `WIN32` in CMake).
- CMake 3.24 or newer.
- A C++17 compiler and Windows SDK with Win32, Direct3D 11, DXGI, D3DCompiler, DWM, WinHTTP, and BCrypt development libraries. MSVC with the Visual Studio C++ workload is the recommended toolchain; MinGW-w64 may work where its Windows SDK headers and libraries are available.
- Ninja is optional but used in the commands below. A generator supported by your compiler can be substituted.
- To build the optional JNI adapter: a JDK with JNI headers and `JAVA_HOME` set.

The standard application uses Windows system APIs and does not need Java. Setup/download features require network access when the user requests live metadata or downloads.

## Build and test

Clone with submodules (Dear ImGui is a git submodule):

```powershell
git clone --recursive https://github.com/AbsentiousVespera/AbsensCraft.git
```

If you already cloned without `--recursive`, run `git submodule update --init`.

Then, from a Visual Studio Developer PowerShell at the repository root:

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target AbsensCraft AbsensCraftVoxelTests
ctest --test-dir build --output-on-failure
```

On success, the desktop executable is `build/bin/AbsensCraft.exe`. The voxel core test is also available in non-Windows builds that have a supported C++ compiler; the desktop app and Direct3D renderer are Windows-only.

To produce a release zip in `dist/` (build, test, package, checksum), run `./tools/package-release.ps1`.

To build the optional JNI adapter, configure with `-DABSENSCRAFT_BUILD_GHOSTPUNK_RUNTIME=ON` and `JAVA_HOME` pointing at a JDK. This option is not needed for the regular app.

## Repository layout

| Path | Contents |
|---|---|
| `src/` | Native app, metadata/download workflow, voxel model, sparse runtime, renderer, procedure workspace, JSON support, and agent protocol |
| `tests/` | CTest executable for voxel-model and core behavior |
| `docs/` | Agent/procedure protocols and modpack requirements |
| `imgui/` | Dear ImGui, as a git submodule pinned to the upstream `docking` branch |
| `resources/` | Application icon, logo, and Windows version-resource template |
| `tools/` | Release packaging script and doc generators |
| `CMakeLists.txt` | CMake targets, compiler settings, and optional JNI adapter |

## License

AbsensCraft is © 2026 AbsentiousVespera, released under the [MIT License](LICENSE).

The only third-party code compiled in is [Dear ImGui](https://github.com/ocornut/imgui) (MIT, by Omar Cornut and contributors). It is included as a submodule and its license ships with every release. See [ACKNOWLEDGEMENTS.md](ACKNOWLEDGEMENTS.md) for full notices and asset provenance.

AbsensCraft is an unofficial tool. It is not affiliated with Mojang Studios or Microsoft. "Minecraft" is a trademark of Mojang Synergies AB.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) for build, test, and third-party licensing expectations. Please do not submit secrets, machine-specific paths, or unlicensed third-party material.
