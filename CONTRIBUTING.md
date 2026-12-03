# Contributing

AbsensCraft is an experimental native C++17 application. Keep changes focused and describe any user-visible behavior, platform assumptions, and known limitations.

## Build and test

Clone with `--recursive` (or run `git submodule update --init`) so the Dear ImGui submodule is present. Use CMake 3.24 or newer and a C++17 toolchain. On Windows, build the app and core tests with:

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target AbsensCraft AbsensCraftVoxelTests
ctest --test-dir build --output-on-failure
```

The desktop app and Direct3D 11 renderer are Windows-only. Keep documentation clear about which platforms and behaviors were actually tested.

## Source and licensing

Do not commit credentials, private keys, personal machine paths, generated build output, or user-specific IDE state. Preserve existing copyright and license notices. Contributions and bundled assets must have clear redistribution rights; third-party code, fonts, icons, and other assets must retain all required licenses, attributions, and notices. Record new dependencies and their licenses in `ACKNOWLEDGEMENTS.md`. By submitting a contribution you agree it is licensed under the project's [MIT License](LICENSE).

## Change review

Include a concise summary, the commands used to build/test, and any checks that could not be run. Avoid claiming that untested workflows work.

## Releases

1. Bump `VERSION` in the `project()` line of `CMakeLists.txt`.
2. Move the `Unreleased` notes in `CHANGELOG.md` under the new version and date.
3. Commit, then tag and push: `git tag v0.1.0` and `git push origin v0.1.0`.
4. The Build workflow builds, tests, and attaches the zip and checksum to a GitHub release.
