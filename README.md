# parallax

## Development

CMake 3.24+, C++20 compiler, Git.

Run from the project root:

~~~sh
feral configure
feral build
feral test
feral run
~~~

Feral actions require a clean Git working tree. Generators commit each logical change; status and explain are read-only exceptions.

## Installed capabilities

<!-- feral:capabilities:start -->
<!-- feral:entry:6c6962726172793a706172616c6c61785f72656e6465726572 -->
- Static library `parallax_renderer`; implementation in `src/parallax_renderer/`. Link with `feral link TARGET parallax_renderer`.
<!-- feral:entry:6c696e6b3a706172616c6c61783a706172616c6c61785f72656e6465726572 -->
- `parallax` privately links `parallax_renderer`.
<!-- feral:entry:7573653a73646c333a706172616c6c6178 -->
- Recipe `sdl3` (`release-3.4.0`) links `SDL3::SDL3` to `parallax`.
<!-- feral:entry:636174636832 -->
- Catch2 v3.5.2; run `feral test` or CTest. Tests live in `tests/`.
<!-- feral:entry:7573653a6d616e79666f6c64 -->
- Recipe `manyfold` (`c1ead808f74c7180ff69e959b85bfe284a98d231`) provides build-time functions.
<!-- feral:entry:6173736574733a66697874757265733a706172616c6c6178 -->
- Manyfold cooks `assets/fixtures/` and embeds the bundle in `parallax`. Native Linux/Android only.
<!-- feral:entry:74726163793a706172616c6c61785f72656e6465726572 -->
- Tracy v0.13.1 for `parallax_renderer`; include `feral/profile.hpp`, activate `desktop-tracy`, then run and attach the profiler.
<!-- feral:entry:74726163793a706172616c6c6178 -->
- Tracy v0.13.1 for `parallax`; include `feral/profile.hpp`, activate `desktop-tracy`, then run and attach the profiler.
<!-- feral:entry:7175616c697479 -->
- Strict compiler warnings, clang-tidy and isolated sanitizer profiles (`desktop-asan`, `desktop-ubsan`, `desktop-tsan`, `desktop-lint`).
<!-- feral:entry:6d6f64756c653a636f766572616765 -->
- Run `feral coverage` for native GCC/gcovr HTML and Cobertura reports in the desktop-coverage build.
<!-- feral:entry:6d6f64756c653a636c616e672d666f726d6174 -->
- Run `feral format` to rewrite first-party sources or `feral format-check` to verify them.
<!-- feral:entry:6d6f64756c653a636c616e672d74696479 -->
- Run `feral lint` for compilation-database-based first-party analysis.
<!-- feral:entry:646f636b6572 -->
- Build and test in Docker with `docker build -t project .`.
<!-- feral:entry:6769746c6162 -->
- GitLab CI runs debug, release, sanitizer and clang-tidy jobs. No GitHub Actions.
<!-- feral:capabilities:end -->
