FROM ubuntu:24.04
ARG WILD_VERSION
ARG WILD_SHA256
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      binutils ca-certificates ccache cmake curl file g++ gcc git libasound2-dev libdecor-0-dev libegl-dev \
      libpipewire-0.3-dev libpulse-dev libudev-dev libvulkan1 libwayland-dev libx11-dev libxext-dev \
      libxkbcommon-dev libxrandr-dev locales ninja-build nodejs pkg-config python3 sudo time tzdata unzip \
      util-linux vulkan-tools xz-utils \
 && localedef -i en_US -f ISO-8859-1 en_US.ISO-8859-1
COPY ci_lavapipe.sh /opt/ci_lavapipe.sh
RUN mkdir /opt/mesa && cd /opt/mesa \
 && RUNNER_TEMP=/opt/mesa GITHUB_ENV=/opt/mesa/env bash /opt/ci_lavapipe.sh --build \
 && find /opt/mesa -mindepth 1 -maxdepth 1 ! -name lavapipe -exec rm -rf {} + \
 && chmod -R a+rX /opt/mesa
ENV VK_DRIVER_FILES=/opt/mesa/lavapipe/share/vulkan/icd.d/lvp_icd.x86_64.json
RUN name=wild-linker-$WILD_VERSION-x86_64-unknown-linux-gnu \
 && curl -fsSL --retry 3 -o /tmp/wild.tar.gz "https://github.com/davidlattimore/wild/releases/download/$WILD_VERSION/$name.tar.gz" \
 && echo "$WILD_SHA256  /tmp/wild.tar.gz" | sha256sum -c - \
 && mkdir -p /opt/wild/bin && tar -xzf /tmp/wild.tar.gz -C /tmp \
 && mv "/tmp/$name/wild" /opt/wild/bin/wild && ln -s wild /opt/wild/bin/ld && rm -rf /tmp/wild.tar.gz "/tmp/$name"
RUN git config --system --add safe.directory '*' \
 && useradd --create-home --shell /bin/bash tester \
 && mkdir /work /ccache && chown tester:tester /work /ccache
USER tester
WORKDIR /work
VOLUME /work
