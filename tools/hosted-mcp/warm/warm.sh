#!/bin/sh
# Image build only. The engine exits before the last shaders are written to the cache, so each patch
# is rendered more than once; without the cache every 3D picture spends seconds compiling.
set -e
export INFINITE_NO_SCREEN=1 LIBGL_ALWAYS_SOFTWARE=1 MESA_SHADER_CACHE_DIR=/opt/infinite/shader-cache
for round in 1 2 3; do
  for patch in "$(dirname "$0")"/*.inf; do
    /opt/infinite/Infinite --frame "$patch" 0 /tmp/warm.png > /tmp/warm.log || { tail -c 2000 /tmp/warm.log; exit 1; }
    test -s /tmp/warm.png
    rm /tmp/warm.png
  done
done
rm /tmp/warm.log
du -sh /opt/infinite/shader-cache
