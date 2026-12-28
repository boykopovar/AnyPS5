#!/bin/bash
set -euo pipefail

version=26.2.6
manifest=share/vulkan/icd.d/lvp_icd.x86_64.json
if [[ ${1:-} == --build ]]; then
  sudo apt-get install -y --no-install-recommends vulkan-tools llvm-20-dev glslang-tools bison flex python3-venv python3-mako python3-packaging python3-ply python3-yaml \
    libdrm-dev libelf-dev libexpat1-dev libunwind-dev libzstd-dev zlib1g-dev libx11-xcb-dev \
    libxcb-dri3-dev libxcb-present-dev libxcb-randr0-dev libxcb-shm0-dev libxcb-sync-dev libxcb-xfixes0-dev libxshmfence-dev
  cd "$RUNNER_TEMP"
  archive="mesa-$version.tar.xz"
  curl -fsSL --retry 3 -o "$archive" "https://archive.mesa3d.org/$archive"
  echo "b9436b3e1a8be76fbd4823dc884f90596ab7c6ac5e1867a305e66ffccfb31a92  $archive" | sha256sum -c -
  tar -xf "$archive"
  /usr/bin/python3 -m venv --system-site-packages mesa-env
  echo 'meson==1.8.5 --hash=sha256:15ab2cca08271bc055bc33a4929b7c58f15ad67df4c1fa65dc223e822b882bef' > mesa-requirements.txt
  mesa-env/bin/pip install --ignore-installed --only-binary=:all: --require-hashes -r mesa-requirements.txt
  export PATH="$PWD/mesa-env/bin:/usr/lib/llvm-20/bin:/usr/bin:$PATH"
  meson setup mesa-build "mesa-$version" --prefix "$PWD/lavapipe" --buildtype release \
    -Dvulkan-drivers=swrast -Dgallium-drivers=llvmpipe -Dplatforms=x11 \
    -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dgles1=disabled -Dgles2=disabled \
    -Dopengl=false -Dllvm=enabled -Dshared-llvm=enabled -Dvideo-codecs= -Dgallium-va=disabled
  meson compile -C mesa-build -j 4
  meson install -C mesa-build --no-rebuild
  export VK_DRIVER_FILES="$PWD/lavapipe/$manifest"
elif [[ -s /opt/anyps5-mesa-$version/install/$manifest ]]; then
  export VK_DRIVER_FILES="/opt/anyps5-mesa-$version/install/$manifest"
fi

if [[ ! -s ${VK_DRIVER_FILES:-} ]]; then
  echo "::error::Set VK_DRIVER_FILES to the Mesa $version lavapipe ICD manifest"
  exit 1
fi
info=$(vulkaninfo --summary)
echo "$info"
if ! awk -v version="$version" '
  $1 == "driverVersion" { count++; valid = $3 == version }
  $1 == "driverID" { lavapipe = $3 == "DRIVER_ID_MESA_LLVMPIPE" }
  END { exit !(count == 1 && valid && lavapipe) }
' <<< "$info"; then
  echo "::error::Expected Mesa $version lavapipe from $VK_DRIVER_FILES"
  exit 1
fi
echo "VK_DRIVER_FILES=$VK_DRIVER_FILES" >> "$GITHUB_ENV"
