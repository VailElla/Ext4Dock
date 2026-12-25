# Contributing to Ext4Dock

Contributions, bug reports, and pull requests are welcome.

## Getting Started

1. Fork and clone `https://github.com/VailElla/Ext4Dock.git` (`external/lwext4` is vendored directly — no submodules required).
2. Install [WinFsp](https://winfsp.dev/rel/) (2.1.25156+) and Visual Studio 2022 Build Tools ("Desktop development with C++").
3. Build and run the full Catch2 test suite from a **Developer Command Prompt for VS 2022**:

```bat
cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -B build -S .
cmake --build build --config Release
ctest --test-dir build/tests --output-on-failure
```

## Guidelines

- Keep `Ext4Dock` strictly **GPL-2.0** compliant; do not incorporate GPL-3.0-only code.
- Preserve all upstream copyright notices in modified files.
- Add regression tests in `tests/` for bug fixes in `lwext4`, block-device alignment, or WinFsp integration.
- By contributing, you agree that your contributions are licensed under the [GNU General Public License v2.0](LICENSE).
