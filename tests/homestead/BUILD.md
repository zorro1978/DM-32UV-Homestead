# Homestead host tests

Run from the repository root after `make` has created `build/`.

```sh
mkdir -p build/host build/host/panels
T=tests/homestead
gcc -O1 -g -Isrc -o build/host/test_h14 $T/test_j14.c src/farm.c src/geo.c src/fmath.c src/contacts.c $T/contacts_stub.c && ./build/host/test_h14
gcc -O1 -g -Isrc -o build/host/test_j13 $T/test_j13.c $T/legacy_stubs.c src/farm.c src/geo.c src/fmath.c src/contacts.c $T/contacts_stub.c src/crypt.c -lm && ./build/host/test_j13
gcc -O1 -g -Isrc -o build/host/test_j12 $T/test_j12.c $T/legacy_stubs.c src/farm.c src/geo.c src/fmath.c src/contacts.c $T/contacts_stub.c -lm && ./build/host/test_j12
gcc -O1 -g -Isrc -o build/host/test_j11_dmr $T/test_j11_dmr.c $T/legacy_stubs.c src/farm.c src/geo.c src/fmath.c src/contacts.c $T/contacts_stub.c -lm && ./build/host/test_j11_dmr
gcc -O1 -g -Isrc -o build/host/test_j13_aes $T/test_j13_aes.c src/crypt.c -lm && ./build/host/test_j13_aes

UI=$(make -s ui-sources)
BASE="src/rds.c src/gfx.c $UI src/gps.c src/geo.c src/region.c src/bandplan.c src/tonefind.c src/radio.c src/farm.c src/ssdv.c src/rs8.c src/chans.c src/chmode.c src/track.c src/settings.c src/repeaters.c src/contacts.c src/waypts.c src/aprs.c src/m17meta.c src/afsk.c src/ax25.c src/fx25.c src/il2p.c src/aprs_fmt.c src/pocsag.c src/flex.c src/same.c src/sstv.c src/sstvtx.c src/sats.c src/sgp4.c src/fmath.c src/mini.c src/analog.c src/wxtext.c src/crypt.c src/t3.c src/boot.c src/iddb.c src/pcread.c src/inbox.c"
gcc -O1 -Isrc -o build/host/test_j14_ui $T/test_j14_ui.c $T/sim_hw_rec.c $T/ui_stubs.c $BASE -lm && ./build/host/test_j14_ui
gcc -O1 -Isrc -o build/host/test_j11_ui $T/test_j11_ui.c $T/sim_hw_rec.c $T/ui_stubs.c $BASE -lm && ./build/host/test_j11_ui
```

The test sources use example radio IDs 1000001 to 1000005 and a generic test position.
