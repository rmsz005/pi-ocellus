# Cross-compiler for ocellus: clang targeting the Pi Zero (ARMv6, hard float),
# linking against headers/libraries copied from the Pi (the "ocellus-sysroot" volume).
FROM debian:trixie-slim
RUN apt-get update && apt-get install -y --no-install-recommends clang lld make pkgconf \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
