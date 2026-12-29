#!/bin/sh
# Fabrique out/ra-sync.cia, après build.sh. Se lance sur l'hôte.
# MAKEROM et BANNERTOOL : chemins des deux outils.
set -e
cd "$(dirname "$0")"
MAKEROM=${MAKEROM:?chemin de makerom}
BANNERTOOL=${BANNERTOOL:?chemin de bannertool}
# bannertool s'exécute dans l'image devkitARM, sans réseau.
bt() {
    podman --cgroup-manager=cgroupfs run --rm --cgroups=disabled --network=none \
        -v "$PWD:/w:Z" -v "$BANNERTOOL:/bannertool:ro" -w /w docker.io/devkitpro/devkitarm:latest /bannertool "$@"
}
bt makebanner -i cia/banner.png -a cia/banner.wav -o out/banner.bnr
bt makesmdh -s "RA Sync" -l "Envoie les succes DS" -p "nds-bootstrap-ra" -i cia/icon.png -o out/cia.smdh
"$MAKEROM" -f cia -o out/ra-sync.cia -rsf cia/app.rsf -target t -exefslogo \
    -elf out/ra-sync.elf -icon out/cia.smdh -banner out/banner.bnr
ls -l out/ra-sync.cia
