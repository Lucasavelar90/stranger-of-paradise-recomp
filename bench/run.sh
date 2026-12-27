#!/system/bin/sh
set -eu
cd "$(dirname "$0")" || exit 1
root=$PWD/input
tag=$1
case "$tag" in ""|.*|*[!a-zA-Z0-9_-]*) exit 2;; esac
width=$2
height=$3
duration=$4
shift 4
mkdir "$tag"
cp -r seed "$tag/user"
cd "$tag"
dir=$PWD
: >pad
(for i in $(seq 1 55); do
  [ ! -e arena ] || break
  echo cross >pad; sleep 0.35; : >pad; sleep 1
done; : >pad) &
inp=$!
trap 'kill "$inp" 2>/dev/null || true' EXIT
export LD_LIBRARY_PATH=$dir/../lib LD_PRELOAD=$dir/../lib/libcap_hook_apk.so
export BB_VULKAN_DRIVER=$dir/../lib/libturnip_stablev2.so REAL_DRIVER=$dir/../lib/libturnip_stablev2.so
export BB_AOT=$root/lib/libbbaot-o2.so BB_AOT_SUPPLEMENT=$dir/../lib/libbbaot-sopfix.so:$dir/../lib/libbbaot-sopfix2.so:$dir/../lib/libbbaot-sopfix3.so:$dir/../lib/libbbaot-sopfix4.so
export BB_AOT_MISS_LOG=$dir/misses.log BB_SETPC_INLINE=$root/setpc-inline.bin
export BB_SCREEN_W=$width BB_SCREEN_H=$height BB_INTERNAL_WIDTH=$width BB_INTERNAL_HEIGHT=$height
export BB_PAD_FILE=$dir/pad BB_PAD_QUIET=1 HOME=$dir/user BB_AUDIO=none
export BB_FRAME_STATS=0 BB_FPS=1 BB_UPSCALER=off BB_TEXTURE_QUALITY=full BB_HONEST_FLIPS=1
export TU_DEBUG=sysmem,noubwc BB_DRIVER_PIPELINE_CACHE=1 BB_ASYNC_FENCES=1 BB_FAULT_SKIP_TEXTURES=0 BB_SUBMIT_AHEAD=1 BB_ASYNC_PIPELINES=0 BB_ASYNC_SUBMIT=0
export BB_DRAW_PIPE=1 BB_HOIST_COPIES=0 BB_PREP_WORKERS=2 BB_VK_RECORD_THREAD=1 BB_FAULT_DRAIN=0 BB_READBACKS=2 BB_HOT_PAGES_MB=32 BB_READBACK_QUEUE=1
for option in "$@"; do export "$option"; done
timeout -k 2 "$((duration+8))" "$dir/../arena" "$dir" "$dir/../lib/${PROBE:-libbb_probe.so}" "$root/boot-linked.bin" --sop --app0 "$root/app0" --content-profile "$root/content.bin" --user "$dir/user" --timeout "$duration" >bench.log 2>&1
