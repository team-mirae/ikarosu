# Reproducible firmware toolchain (arm-none-eabi-gcc + newlib, cmake, ninja, python).
FROM debian:trixie-slim
RUN apt-get update && apt-get install -y --no-install-recommends \
      gcc-arm-none-eabi libnewlib-arm-none-eabi libstdc++-arm-none-eabi-newlib binutils-arm-none-eabi \
      cmake ninja-build make python3 git ca-certificates bash \
    && rm -rf /var/lib/apt/lists/*
COPY --from=ghcr.io/astral-sh/uv:0.9.5 /uv /uvx /usr/local/bin/
ENV UV_CACHE_DIR=/tmp/uv-cache
WORKDIR /src
