voxelbit Linux test, round 4 -- VULKAN, confirm DLSS + fps on Linux (one pass, ~10 min)

Pop!_OS runs from the stick and RAM. It reads the game from C:\voxelbit and
writes its results into C:\voxelbit\cloud\usb. Nothing else on C: changes.

0. From Windows use RESTART (not Shut down) -- after a Shut down Linux can
   only read C:, and the results could not be saved back.

1. Boot the stick
   - Restart -> tap Del -> F7 -> Boot -> Secure Boot -> OS Type: Other OS
     -> Boot Override: UEFI SanDisk.
   - In Pop!_OS choose "Try Demo Mode" (NOT install). Connect to the internet.

2. Open the C: drive
   - Open Files, click the 2 TB drive in the left sidebar.

3. Run the test (Terminal: Super key, type "terminal"). Type exactly:

       cp -r /media/pop-os/*/voxelbit/cloud/usb/voxelbit-test ~ && cd ~/voxelbit-test
       bash proton-test.sh --dev-root "$(ls -d /media/pop-os/*/voxelbit | head -1)"

   - If it asks for a password, just press Enter.
   - It downloads Proton, then runs the game 4 ways. The first run
     compiles shaders and can take 10+ minutes. A small game window
     (1280x720) will appear -- leave it alone.

4. Save the results back to C:

       cp ~/vb-proton/results-*.tar.gz /media/pop-os/*/voxelbit/cloud/usb/

   - Also take a phone photo of the report on screen.

5. Restart -> Del -> OS Type back to "Windows UEFI mode" -> F10 -> Windows.
   Tell Claude "the test is done".

Using Claude on Linux: start it INSIDE ~/voxelbit-test (after step 3's cp)
-- the CLAUDE.md there tells it everything (the goal, what changed, where to
save results, and how to update the Windows memory).
