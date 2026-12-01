# Image for the Embedded Linux gateway (Phase 2): Buildroot host tools,
# QEMU for 64-bit ARM, and a pinned Rust toolchain with the aarch64 target.
#
# Kept separate from docker/Dockerfile (Zephyr) so the Zephyr CI image stays
# small. Used locally via scripts/linux-dev.sh and in CI.
FROM ubuntu:24.04

ARG DEBIAN_FRONTEND=noninteractive
ARG RUST_VERSION=1.100.1

# Buildroot "mandatory packages" (manual, section 2.1) plus git, ncurses for
# menuconfig, and QEMU (qemu-system-arm provides qemu-system-aarch64).
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential gcc g++ make binutils patch perl python3 \
        bash sed gawk diffutils findutils debianutils file which \
        tar gzip bzip2 xz-utils unzip cpio rsync bc wget curl ca-certificates \
        git libncurses-dev \
        qemu-system-arm \
        netcat-openbsd \
    && rm -rf /var/lib/apt/lists/*

# Rust, pinned. Installed system-wide and made writable so the container can
# run as the host user's UID (cargo writes its registry cache to CARGO_HOME).
ENV RUSTUP_HOME=/opt/rustup \
    CARGO_HOME=/opt/cargo \
    PATH=/opt/cargo/bin:$PATH
RUN curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs \
        | sh -s -- -y --no-modify-path --profile minimal \
             --default-toolchain ${RUST_VERSION} \
             --component clippy,rustfmt \
             --target aarch64-unknown-linux-gnu \
    && chmod -R a+rwX /opt/rustup /opt/cargo \
    && rustc --version && cargo --version

# 32-bit C runtime, so the end-to-end test can run the Zephyr node binary
# (native_sim builds a 32-bit executable) next to QEMU in this container:
# the e2e test then uses exactly the binary that Twister tested.
# lib32gcc-s1: glibc dlopen()s libgcc_s for pthread_exit (native_sim runs
# each Zephyr thread on a host pthread); ldd does not show it.
RUN apt-get update && apt-get install -y --no-install-recommends libc6-i386 lib32gcc-s1 \
    && rm -rf /var/lib/apt/lists/*

# MSRV toolchain: Buildroot 2026.02.3 builds the gateway with Rust 1.88.0,
# so CI also tests with it (cargo +1.88.0 test). Kept in the image so CI does
# not download it on every run.
ARG RUST_MSRV=1.88.0
RUN rustup toolchain install ${RUST_MSRV} --profile minimal \
    && chmod -R a+rwX /opt/rustup /opt/cargo

# Writable HOME when running as an arbitrary UID.
ENV HOME=/tmp/home
RUN mkdir -p /tmp/home && chmod 1777 /tmp/home

WORKDIR /work
