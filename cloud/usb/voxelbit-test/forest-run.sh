#!/usr/bin/env bash
# One --vulkan --no-sl pass using the Windows test recipe (real Tahoe ground + forest).
W=$HOME/vb-proton; OUT=$W/forest-$(date +%H%M%S); mkdir -p $OUT
export PROTONPATH=$(ls -d $W/proton/*/ | head -1); PROTONPATH=${PROTONPATH%/}
export GAMEID=umu-0 WINEPREFIX=$W/prefix PROTON_ENABLE_NVAPI=1 DXVK_ENABLE_NVAPI=1 PROTON_NVIDIA_NVCUDA=1
export V2_SHADER_CACHE_DIR="Z:$(printf '%s' "$W/shadercache" | tr '/' '\\')"
UMU=$(find $W/umu -name umu-run -type f | head -1)
G=$WINEPREFIX/drive_c/voxelbit/engine/build/bin/Release; rm -f $G/proton-forest.png
cd $G && timeout -k 30 600 $UMU ./v1.exe --vulkan --no-sl --no-sound --windowed --loading-window --width 1280 --height 720 \
  --clip-dem C:/voxelbit/engine/assets/dem/tahoe40.vbdem --no-dome --granite --cam-x -7651 --cam-z 13491 --pitch -15 \
  --cmd-at 5 "world trees shrubs boulders flowers grass water life mushrooms" --shot proton-forest.png --shot-frame 240 >$OUT/game.log 2>&1
echo "exit $?" | tee $OUT/exit.txt; cp $G/proton-forest.png $OUT/ 2>/dev/null; ls -t $G/v1.exe.*.log | head -1 | xargs -I{} cp {} $OUT/
"$PROTONPATH/files/bin/wineserver" -k 2>/dev/null; echo $OUT
