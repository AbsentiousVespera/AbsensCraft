# Backlog

Starting list of known issues and planned work, ready to copy into GitHub Issues. Each heading is one issue title. The labels are suggestions.

## Bugs and polish

### Voxel viewport shows at most 30,000 voxels
`labels: bug, renderer`
`src/voxel_viewport.cpp` queries at most 30,000 voxels when it rebuilds the editor scene. Larger models show a warning, and the rest is not drawn. Saving and export are unaffected. Fix: build chunk meshes straight from the model (or stream the query in chunks) instead of capping the flat query.

### Editor scene is rebuilt from scratch on every edit
`labels: performance, renderer`
Any change to `model.Revision()` rebuilds the whole `EngineScene` and every chunk mesh. Rebuilding only the dirty chunks for the edited region would keep large models responsive.

### Test-only GhostPunk path is compiled in as an absolute source path
`labels: cleanup, tests`
`ABSENSCRAFT_GHOSTPUNK_ROOT` is set to `${CMAKE_SOURCE_DIR}/ghostpunk` on `absenscraft_preview`, but only the tests use it. Move the definition to the test target, or pass the path as a test argument, so library builds don't depend on the source location.

### Bundled GhostPunk port checks are always skipped
`labels: tests`
`AbsensCraftVoxelTests` prints "Skipping bundled GhostPunk port checks" because the repo has no `ghostpunk/` folder. Either add a small fixture project under `tests/fixtures/` or remove the dead check.

## Procedures → Minecraft

### Support `control.wait` and `control.repeat` in the `.mcfunction` exporter
`labels: enhancement, procedures`
Both blocks are refused today (`src/procedure_codegen.cpp`). Repeat can unroll or use a recursive function with a scoreboard counter. Wait needs `schedule function`.

### Wire procedure event hooks
`labels: enhancement, procedures`
Event blocks (on load, on tick, on player join, …) are in the catalog but don't produce anything. Generate `#minecraft:load` / `#minecraft:tick` function tags as a first step.

### Verify exported functions in a live client
`labels: testing, procedures`
No generated `.mcfunction` has been run in a real game yet. Add a manual test checklist, and if possible a GameTest-based automated check in the GhostPunk Gradle project.

## Runtime and renderer

### Texture pipeline for the voxel renderer
`labels: enhancement, renderer`
Blocks currently render as flat colors. Add a texture atlas and UVs to chunk meshes.

### Scene-driven camera
`labels: enhancement, runtime`
The runtime camera is driven by the viewport's orbit controls. Let a scene own and script a camera.

## Modpack workflow

These are tracked in detail in [FULL_MODPACK_REQUIREMENTS.md](FULL_MODPACK_REQUIREMENTS.md).

### Modpack manifest format and editor
`labels: enhancement, modpack`

### Mod catalog search and dependency resolution
`labels: enhancement, modpack`

### Isolated client/server instances with Java runtime management
`labels: enhancement, modpack`

### Pack import/export (e.g. `.mrpack`)
`labels: enhancement, modpack`

## Quality and release

### UI smoke tests
`labels: testing`
Only the core library is tested. A headless smoke test (create a window, run a few ImGui frames, exit) would catch startup crashes in CI.

### Code signing for release builds
`labels: release`
Unsigned executables trigger SmartScreen warnings. Look into a signing certificate, or document the warning in the README.
