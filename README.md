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
<!-- feral:capabilities:end -->
