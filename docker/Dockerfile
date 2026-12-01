# Build environment for the Zephyr app (used locally and in CI).
# native_sim builds a 32-bit Linux program, so we need gcc-multilib.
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

# Python tools (west + Zephyr requirements) for the pinned Zephyr version
ENV VIRTUAL_ENV=/opt/venv
RUN python3 -m venv $VIRTUAL_ENV
ENV PATH="$VIRTUAL_ENV/bin:$PATH"
RUN git clone --depth 1 --branch ${ZEPHYR_VERSION} \
        https://github.com/zephyrproject-rtos/zephyr.git /tmp/zephyr \
    && pip install --no-cache-dir west \
    && pip install --no-cache-dir -r /tmp/zephyr/scripts/requirements-base.txt \
                                  -r /tmp/zephyr/scripts/requirements-build-test.txt \
                                  -r /tmp/zephyr/scripts/requirements-run-test.txt \
    && rm -rf /tmp/zephyr

# Use the host gcc for native_sim (no Zephyr SDK needed)
ENV ZEPHYR_TOOLCHAIN_VARIANT=host

ENV HOME=/tmp/home
RUN mkdir -p /tmp/home && chmod 1777 /tmp/home

WORKDIR /work
