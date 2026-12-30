# Test both directions of the optional OpenJKDF2 provider

The [game integration in PR #586](https://github.com/shinyquagsire23/OpenJKDF2/pull/586) can be tested without a game installation. This C program links the complete `sith_engine` and uses its public connection functions. The second peer uses the OpenDPlay API directly. This exercises the two sides of the packet conversion separately. The reference byte strings are synthetic.

- Check that GNS remains first, select retail TCP/IP, host on loopback, update the map and accept a password-protected join. Verify the app GUID, session fields, real player IDs and the departure event.
- Exchange a team roster with a negative score, both forms of the saber status packet with signed powerups and a message acknowledgment. Compare the expected bytes on each side.
- Kill a second process in the middle of the game and start it again. The game sees the old player leave and the new one arrive on the same address.
- Reverse the roles. Check the game’s session listing, negotiated seed, player count and reply. Exchange a roster with three identical names, including a departed player with a negative score and an active ID not yet in the transport roster. The conversion must preserve all four slots, including the empty one. Return to GNS and check that MotS still lists just GNS.

## Run on Linux or macOS

Use an OpenJKDF2 source checkout with its normal dependencies and submodules. Install OpenDPlay as in [BUILDING.md](https://github.com/CodaLilitari/OpenJedaii/blob/8c12d55cf6c9a5d906cdba72463097735d4a662a/BUILDING.md). From the OpenJKDF2 source directory, set `test_dir` to the absolute path containing this file. The test can live outside the checkout.

```sh
test_dir="$PWD/tests/retail-directplay"
build="$PWD/../jk-interop-build"
CC=clang CXX=clang++ cmake -S . -B "$build" \
    -DOPENJKDF2_ENABLE_DIRECTPLAY=ON -DCMAKE_PREFIX_PATH="$PWD/../odp-prefix" \
    -DCMAKE_PROJECT_OpenJKDF2_INCLUDE="$test_dir/check.cmake"
cmake --build "$build" --target directplay_test --parallel 4
export LD_LIBRARY_PATH="$build/GameNetworkingSockets/lib:$build/GameNetworkingSockets/bin:$build"
export DYLD_LIBRARY_PATH="$build/GameNetworkingSockets/bin:$build/GameNetworkingSockets/lib:$build/openal/Darwin:$build/openal:$build"
ctest --test-dir "$build" --no-tests=error -R '^directplay_test$' -V --repeat until-fail:5
```

The test requires the standard DirectPlay ports to be available. It addresses only `127.0.0.1` but the library also listens on local network interfaces while hosting. Run on a trusted or isolated machine. No retail files, recorded network traffic, Wine, game display or privileged listener is required. Each side in this automated test uses OpenDPlay. The [separate native game procedure](https://github.com/CodaLilitari/OpenDPlay/blob/49c74fe7d2f16958e0a235d40e6a31cef29db21f/docs/JEDI_KNIGHT.md) checks the independent Microsoft implementation and real scores.

The verification workflow checks out the test and game separately and pins both production revisions. The game branch does not acquire a CI workflow or a test dependency. The [CD restart procedure](https://github.com/CodaLilitari/OpenDPlay/blob/49c74fe7d2f16958e0a235d40e6a31cef29db21f/docs/CD_RECOVERY.md) checks both Linux guests while a retail host still marks the superseded ID as active. The separate [library test](https://github.com/CodaLilitari/OpenDPlay/blob/49c74fe7d2f16958e0a235d40e6a31cef29db21f/tests/recovery.c) covers the introduction that lets the connected guest recognize a replacement.
