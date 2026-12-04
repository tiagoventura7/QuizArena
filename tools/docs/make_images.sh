#!/bin/sh
# Regenerates docs/images (Linux, after building with -DQZ_BUILD_TESTS=ON).
# Needs python3 with pillow + playwright and Google Chrome (or Chromium) for the web page shots.
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
WORK=$(mktemp -d)
cp "$ROOT"/tools/docs/shots.txt "$ROOT"/tools/docs/populate.py "$WORK"
mkdir -p "$WORK/data"
cd "$WORK"
# stand-in for cloudflared: the shots show the public link without going on the internet
printf '#!/bin/sh\necho "INF |  https://quiet-river-blue-fox.trycloudflare.com  |" >&2\nexec sleep 3600\n' > fake-cloudflared
chmod +x fake-cloudflared
echo 1 > data/tunnel.txt
QZ_CLOUDFLARED="$WORK/fake-cloudflared" QZ_DATA_DIR="$WORK/data" QZ_SAMPLE_LANG=pt QZ_FRAME_DT=0.0333333 EGL_PLATFORM=surfaceless \
  "$ROOT/build/test_host" "$ROOT/build/QuizArena-PT.so" 1920 1080 shots.txt
python3 "$ROOT/tools/docs/compose.py" "$WORK" "$ROOT/docs/images"
rm -rf "$WORK"
