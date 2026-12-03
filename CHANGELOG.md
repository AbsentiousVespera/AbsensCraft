# Changelog

All notable changes to AbsensCraft are recorded here. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions follow [Semantic Versioning](https://semver.org/). Until 1.0, minor versions may include breaking changes.

## [Unreleased]

## [0.1.0] - 2026-12-04

First public development release.

### Added
- Native Windows desktop app (C++17, Win32, Dear ImGui, Direct3D 11).
- Voxel model editor: materials, edits, undo/redo, `.acvox` save/load, OBJ export.
- Sparse 64³-chunk world runtime with a fixed-step system loop and D3D11 viewport.
- Procedure workspace with a typed block catalog, `.acproc` persistence, and an early `.mcfunction` exporter.
- Minecraft/NeoForge metadata refresh and user-directed downloads with hash verification.
- Gradle Minecraft project workspace (`build`, `test`, `runClient`) with captured output.
- JSON-lines agent mode (`AbsensCraft.exe --agent`).
- Version info embedded in the executable and shown in the window title.
- GitHub Actions build, test, and release packaging.

### Fixed
- Gradle task names are now converted from UTF-16 to UTF-8 properly in status messages, so non-ASCII text is no longer garbled.
- Removed a variable-shadowing warning in the voxel viewport.

### Changed
- Dear ImGui is now a git submodule pinned to the upstream `docking` branch instead of a vendored copy.

[Unreleased]: https://github.com/AbsentiousVespera/AbsensCraft/compare/v0.1.0...HEAD
[0.1.0]: https://github.com/AbsentiousVespera/AbsensCraft/releases/tag/v0.1.0
