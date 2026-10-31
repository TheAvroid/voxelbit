@echo off
REM THE BOT'S LANGUAGE MODEL RUNTIME (2026-10-30): builds llama.cpp (engine\external\llama.cpp, MIT) as DLLs into
REM engine\external\llama.cpp\build-v1 -- CPU only, AVX2, no OpenMP. Afterwards run engine\build.bat (and build.bat live)
REM so CMakeLists finds it: the game then links llama.dll (delay-loaded) and /bot <words> talks to the model in
REM engine\assets\llm. See engine\src\player\botbrain.h.
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set SRC=C:\voxelbit\engine\external\llama.cpp
set OUT=C:\voxelbit\engine\external\llama.cpp\build-v1
set NINJA=C:\voxelbit\engine\external\falcor\tools\.packman\ninja\ninja.exe
cmake -S "%SRC%" -B "%OUT%" -G Ninja -DCMAKE_MAKE_PROGRAM="%NINJA%" -DCMAKE_BUILD_TYPE=Release ^
  -DBUILD_SHARED_LIBS=ON -DLLAMA_BUILD_TESTS=OFF -DLLAMA_BUILD_EXAMPLES=OFF -DLLAMA_BUILD_SERVER=OFF ^
  -DLLAMA_BUILD_TOOLS=OFF -DLLAMA_BUILD_COMMON=OFF -DLLAMA_CURL=OFF -DLLAMA_OPENSSL=OFF ^
  -DGGML_NATIVE=OFF -DGGML_AVX=ON -DGGML_AVX2=ON -DGGML_FMA=ON -DGGML_F16C=ON -DGGML_OPENMP=OFF || exit /b 2
REM (the library alone: its own apps want build-info.h, which LLAMA_BUILD_COMMON OFF leaves out)
cmake --build "%OUT%" --config Release --target llama -j 8 || exit /b 3
echo LLAMA BUILD OK
