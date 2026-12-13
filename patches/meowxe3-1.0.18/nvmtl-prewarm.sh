#!/bin/sh
# nvmtl-prewarm.sh - snapshot / seed a process's NVMTL shader caches (spvcache: fc1 function-constant
# variants, refl1 reflection, stage SPIR-V; aircache: AIR->LLVM text).
#
# Every process has its OWN cache (nvmtl_aircache_dir(): NVMTL_AIRCACHE, /Library/GPUBundles/nvmtl/aircache if
# writable, ~/Library/Caches/nvmtl, then DARWIN_USER_CACHE_DIR/nvmtl, then TMPDIR; spvcache sits beside aircache).
# WindowServer (user _windowserver) uses its DARWIN_USER_CACHE_DIR/WindowServer/nvmtl
#   = /private/var/folders/zz/zyxvpxvq6csfxvn_n00000b000002r/C/WindowServer/nvmtl  on X2.
# File names are sha256(AIR/LLVM text [+ stage/entry/constants JSON]) + the translator tag, so a snapshot is
# valid on any machine with the same macOS shaders AND the same libnvmtl_translate build; stale files are
# simply never hit (and the trimmer ages them out).
#
#   nvmtl-prewarm.sh find                        list nvmtl cache roots
#   nvmtl-prewarm.sh snapshot SRC_NVMTL OUT.tgz  pack SRC_NVMTL/{spvcache,aircache} (read-only)
#   nvmtl-prewarm.sh seed OUT.tgz DST_NVMTL      add files missing in DST_NVMTL, keeping DST's owner (needs sudo)
set -eu
cmd=
[ $# -gt 0 ] && cmd=$1
case "$cmd" in
find)
  sudo -n find /private/var/folders -maxdepth 6 -type d -name nvmtl -path "*/C/*" 2>/dev/null || true
  for h in /Users/*/Library/Caches/nvmtl /Users/*/Library/Containers/*/Data/Library/Caches/nvmtl; do [ -d "$h" ] && echo "$h"; done; true
  ;;
snapshot)
  src=$2; out=$3
  sudo -n tar -C "$src" -czf "$out" spvcache aircache
  sudo -n chown "$(id -u)" "$out"
  echo "snapshot: $(tar -tzf "$out" | grep -c '\.fc1\.') fc1, $(tar -tzf "$out" | grep -c '\.refl1\.') refl1, $(tar -tzf "$out" | wc -l | tr -d ' ') entries -> $out"
  ;;
seed)
  in=$2; dst=$3
  owner=$(sudo -n stat -f %u:%g "$dst")
  tmp=$(mktemp -d /tmp/nvmtl-seed.XXXXXX)
  tar -C "$tmp" -xzf "$in"
  n=0
  for f in $(cd "$tmp" && find spvcache aircache -type f); do
    if ! sudo -n test -e "$dst/$f"; then
      sudo -n mkdir -p "$dst/$(dirname "$f")"
      sudo -n cp "$tmp/$f" "$dst/$f"; sudo -n chown "$owner" "$dst/$f"; n=$((n+1))
    fi
  done
  rm -rf "$tmp"; echo "seeded $n new files into $dst (owner $owner)"
  ;;
*) sed -n 2,15p "$0"; exit 2 ;;
esac
