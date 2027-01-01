# The hosted MCP server: a headless Linux build of Infinite (no plugins, no GPL codecs, software
# graphics) behind tools/hosted-mcp. Build from the repo root:
#   docker build -f tools/hosted-mcp/Dockerfile -t infinite-hosted-mcp .
# Behind a TLS-inspecting proxy add: --secret id=ca,src=<ca bundle> --build-arg HTTPS_PROXY=...
# syntax=docker/dockerfile:1

FROM ubuntu:24.04 AS build
RUN --mount=type=secret,id=ca,required=false \
    export DEBIAN_FRONTEND=noninteractive \
 && apt-get -o Acquire::Retries=5 update \
 && apt-get -o Acquire::Retries=5 install -y --no-install-recommends \
      build-essential cmake ninja-build pkg-config git curl ca-certificates unzip python3 xz-utils binutils \
      libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libxkbcommon-dev libwayland-dev wayland-protocols \
      libgl-dev libegl-dev libfontconfig-dev libfreetype-dev libasound2-dev \
 && if [ -s /run/secrets/ca ]; then cp /run/secrets/ca /usr/local/share/ca-certificates/build.crt && update-ca-certificates; fi
WORKDIR /src
COPY . .
# ONNX Runtime from NuGet's API host, checked against the same hash CMakeLists.txt pins.
ARG ORT_VERSION=1.20.1
ARG ORT_SHA256=9c32108e9a1c78b090a95c2a219f244dd5f067d4caf68fb0f967103f3f20839c
RUN curl -sSfL -o /tmp/ort.nupkg https://api.nuget.org/v3-flatcontainer/microsoft.ml.onnxruntime/${ORT_VERSION}/microsoft.ml.onnxruntime.${ORT_VERSION}.nupkg \
 && echo "${ORT_SHA256}  /tmp/ort.nupkg" | sha256sum -c - \
 && mkdir /ort && unzip -q /tmp/ort.nupkg -d /ort
ARG JOBS=4
RUN cmake -S . -B /build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DINFINITE_ENABLE_GPL_CODECS=OFF -DINFINITE_ENABLE_VST3=OFF \
      -DFETCHCONTENT_SOURCE_DIR_ONNXRUNTIME_LINUX=/ort \
 && ninja -C /build -j ${JOBS} Infinite
RUN /src/tools/hosted-mcp/collect.sh /build /out \
 && gcc -O2 -Wall -Wextra -o /out/jail tools/hosted-mcp/jail/jail.c

FROM node:22-bookworm-slim AS deps
WORKDIR /app
COPY tools/hosted-mcp/package.json tools/hosted-mcp/package-lock.json ./
RUN --mount=type=secret,id=ca,required=false \
    if [ -s /run/secrets/ca ]; then export NODE_EXTRA_CA_CERTS=/run/secrets/ca npm_config_cafile=/run/secrets/ca; fi \
 && npm ci --omit=dev --no-audit --no-fund

FROM ubuntu:24.04
RUN --mount=type=secret,id=ca,required=false \
    export DEBIAN_FRONTEND=noninteractive \
 && apt-get -o Acquire::Retries=5 update \
 && apt-get -o Acquire::Retries=5 install -y --no-install-recommends \
      libgl1 libegl1 libgl1-mesa-dri libfontconfig1 libfreetype6 libasound2t64 fontconfig fonts-dejavu-core ca-certificates lame \
 && fc-cache -f \
 && rm -rf /var/lib/apt/lists/* /var/cache/apt /usr/share/doc/* /usr/share/man/* /var/log/*.log
COPY --from=build /out/ /opt/infinite/
COPY --from=build /src/LICENSE /src/THIRD_PARTY_NOTICES /opt/infinite/
COPY --from=deps /usr/local/bin/node /usr/local/bin/node
COPY --from=deps /app/node_modules /opt/mcp/hosted-mcp/node_modules
COPY tools/hosted-mcp/package.json tools/hosted-mcp/PRIVACY.md /opt/mcp/hosted-mcp/
COPY tools/hosted-mcp/src /opt/mcp/hosted-mcp/src
COPY tools/npm/infinite-engine/package.json /opt/mcp/npm/infinite-engine/
COPY tools/npm/infinite-engine/lib /opt/mcp/npm/infinite-engine/lib
ENV LD_LIBRARY_PATH=/opt/infinite/lib
# The node list the tools answer from, written by this very binary (no window, GPU or audio needed).
COPY tools/hosted-mcp/warm /tmp/warm
# And the common shaders, compiled now into a cache every job gets its own copy of.
RUN /opt/infinite/Infinite --describe --json /opt/infinite/nodes.json > /dev/null \
 && test -s /opt/infinite/nodes.json \
 && sh /tmp/warm/warm.sh && rm -rf /tmp/warm /root/.config /root/.cache /root/.local
# Nothing here needs a shell, and a patch must never find one.
RUN ["/bin/rm", "-f", "/usr/bin/apt", "/usr/bin/apt-get", "/usr/bin/dpkg", "/usr/bin/perl", "/usr/bin/bash", "/usr/bin/dash", "/usr/bin/sh"]
ENV PORT=8080 NODE_ENV=production
EXPOSE 8080
ENTRYPOINT ["/usr/local/bin/node", "/opt/mcp/hosted-mcp/src/server.js"]
