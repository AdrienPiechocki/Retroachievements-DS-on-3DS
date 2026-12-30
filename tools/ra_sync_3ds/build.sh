#!/bin/sh
# A lancer dans l'image devkitpro/devkitarm, depuis la racine du depot : sh tools/ra_sync_3ds/build.sh
set -e
cd "$(dirname "$0")"
P=/opt/devkitpro
R=../../retail
RC=$R/cardenginei/arm9_ra/rcheevos
mkdir -p out
$P/devkitARM/bin/arm-none-eabi-gcc -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft -O2 -Wall \
  -D__3DS__ -DRA_LAUNCHER_WIFI=2 -DRA_NET_HOST_TEST -DRA_PATCH_MEMADDR_MAX=32768 \
  -Ishim -I$R/common/include -I$RC/src -I$P/libctru/include -I$P/portlibs/3ds/include \
  -DRC_DISABLE_LUA -I$RC/include \
  $(ls $RC/src/rcheevos/*.c | grep -v rc_validate) $RC/src/rc_util.c $RC/src/rc_compat.c \
  main.c $R/arm9/source/ra_queue.c $R/arm9/source/ra_patch.c $R/arm9/source/ra_hash.c \
  $R/arm9/source/ra_cfg.c $R/arm9/source/ra_net.c $RC/src/rhash/md5.c \
  -specs=3dsx.specs -L$P/portlibs/3ds/lib -L$P/libctru/lib \
  -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lz -lctru -lm -o out/ra-sync.elf
$P/tools/bin/smdhtool --create "RA Sync" "Envoie les succes DS" "nds-bootstrap-ra" $P/libctru/default_icon.png out/ra-sync.smdh
$P/tools/bin/3dsxtool out/ra-sync.elf out/ra-sync.3dsx --smdh=out/ra-sync.smdh
ls -l out/ra-sync.3dsx
