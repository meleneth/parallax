FROM ruby:4.0.10-trixie
RUN apt-get update && apt-get upgrade -y && apt-get install -y --no-install-recommends ca-certificates git cmake ninja-build g++ clang-tidy clang-format gcovr python3 llvm pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libwayland-dev libxkbcommon-dev libgl1-mesa-dev libegl1-mesa-dev libasound2-dev libvulkan-dev glslang-tools mesa-vulkan-drivers && apt-get clean && rm -rf /var/lib/apt/lists/*
WORKDIR /workspace
COPY . .
RUN cmake -S . -B build/container -G Ninja -DCMAKE_BUILD_TYPE=Debug && cmake --build build/container && ctest --test-dir build/container --output-on-failure --no-tests=error
CMD ["ctest","--test-dir","build/container","--output-on-failure","--no-tests=error"]
