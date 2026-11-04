#!/usr/bin/env bash
# Play voxelbit under Proton (Vulkan, as a player) -- stays open until you close the window.
W=$HOME/vb-proton
export PROTONPATH=$(ls -d $W/proton/*/ | head -1); PROTONPATH=${PROTONPATH%/}
export GAMEID=umu-0 WINEPREFIX=$W/prefix PROTON_ENABLE_NVAPI=1 DXVK_ENABLE_NVAPI=1 PROTON_NVIDIA_NVCUDA=1
# Reflex on Vulkan for frame generation (--sl): Release/NvLowLatencyVk.dll -> nvapi -> dxvk-nvapi (round 6)
export DXVK_NVAPI_VKREFLEX=1
export V2_SHADER_CACHE_DIR="Z:$(printf '%s' "$W/shadercache" | tr '/' '\\')"
export V2_STDOUT_FILE="Z:$(printf '%s' "$W/play-v2.log" | tr '/' '\\')"
# Z/typing showed a black box: ibus's text-entry popup under Wine -- the game never types text, so no input method
export XMODIFIERS=@im=none GTK_IM_MODULE= QT_IM_MODULE=
# Windows' cross cursor inverts what is under it; Linux can't, and Wine used Pop's black one -> a light cross theme
export XCURSOR_THEME=vbcross XCURSOR_SIZE=64 XCURSOR_PATH="$HOME/.icons:/run/host/usr/share/icons:/usr/share/icons"
UMU=$(find $W/umu -name umu-run -type f | head -1)
cd $WINEPREFIX/drive_c/voxelbit/engine/build/bin/Release && "$UMU" ./v1.exe --vulkan --player \
  --clip-dem C:/voxelbit/engine/assets/dem/tahoe40.vbdem --no-dome --granite --cam-x -7651 --cam-z 13491 --pitch -15 \
  --windowed --loading-window --no-dynres --stats "$@"
