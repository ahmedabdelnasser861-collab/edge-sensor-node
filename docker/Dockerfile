# Development and CI image for the Edge Sensor Node project.
#
# The same image is used on the developer laptop (Docker Desktop on macOS)
# and in GitHub Actions, so "works locally" and "works in CI" mean the same
# thing.
#
# native_sim compiles Zephyr into a 32-bit Linux host executable, so we need
# the host gcc with multilib support. No Zephyr SDK is required for native_sim.
FROM ubuntu:24.04

ARG ZEPHYR_VERSION=v4.4.2
ARG DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
        git cmake ninja-build gperf ccache device-tree-compiler \
        wget curl ca-certificates file make xz-utils \
        python3 python3-dev python3-venv python3-pip \
        gcc gcc-multilib g++ g++-multilib \
        libmagic1 \
    && rm -rf /var/lib/apt/lists/*

# Python tooling (west + Zephyr's script requirements) in a venv that every
# user can read, so we can run the container as the host user's UID.
ENV VIRTUAL_ENV=/opt/venv
RUN python3 -m venv $VIRTUAL_ENV
ENV PATH="$VIRTUAL_ENV/bin:$PATH"

# Install the Python requirements that match the pinned Zephyr release.
RUN git clone --depth 1 --branch ${ZEPHYR_VERSION} \
        https://github.com/zephyrproject-rtos/zephyr.git /tmp/zephyr \
    && pip install --no-cache-dir west \
    && pip install --no-cache-dir -r /tmp/zephyr/scripts/requirements-base.txt \
                                  -r /tmp/zephyr/scripts/requirements-build-test.txt \
                                  -r /tmp/zephyr/scripts/requirements-run-test.txt \
    && rm -rf /tmp/zephyr

# native_sim is compiled by the host gcc, not by the Zephyr SDK. Without this,
# Zephyr's CMake searches for an SDK and fails.
ENV ZEPHYR_TOOLCHAIN_VARIANT=host

# Sanitizer builds (CONFIG_UBSAN/CONFIG_ASAN on native_sim): abort on the
# first finding so Twister reports a failure instead of a printed warning.
ENV UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1
ENV ASAN_OPTIONS=halt_on_error=1:detect_leaks=0

# Static analysis of our C code (scripts/static-analysis.sh).
RUN apt-get update && apt-get install -y --no-install-recommends \
        cppcheck clang-tidy \
    && rm -rf /var/lib/apt/lists/*

# Writable HOME for ccache / west when running as an arbitrary UID.
ENV HOME=/tmp/home
RUN mkdir -p /tmp/home && chmod 1777 /tmp/home

WORKDIR /work
