# Build environment for Orbit Play LG. The webOS SDK (openlgtv/buildroot-nc4,
# aarch64-hosted) is mounted at /sdk from a Docker volume.
FROM debian:bookworm
RUN apt-get update && apt-get install -y --no-install-recommends \
    cmake ninja-build make pkg-config python3 python3-protobuf protobuf-compiler \
    file xz-utils ca-certificates binutils && rm -rf /var/lib/apt/lists/*
WORKDIR /work
