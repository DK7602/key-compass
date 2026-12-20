# Grabber Audio Cloud: step 6 (Key Compass) progress

The plan is `docs/CLOUD-PLAN.md` in Song Savant (https://github.com/DK7602/Song-Savant, Part 1 and Part 2 "Key
Compass"). The cloud and the shared module live in https://github.com/DK7602/Grabber-Audio-Cloud. Each piece here is
committed and pushed as soon as it works, and ticked, so a session that stops (a usage limit, a container reset)
carries on from the first unticked item.

Release: Key Compass 1.6.0 (PC and Android), CI green, the download links to the owner, a short note to the Song
Savant session.

- [x] 1. The module in the PC build: a copy of `grabber_cloud` in `ThirdParty/grabber_cloud` (README: change it there
        first), `juce_add_module` + linked; the tests use a made-up shared folder (`GRABBER_AUDIO_TEST_FOLDER` +
        `ga::setSharedFolderForTests`), never the real `Grabber Audio` folder
- [x] 2. "Only what you have": `ga::markInstalled ("kc", ...)` when the app or the plug-in starts
- [x] 3. The sync engine (`Source/Sync/CloudSync.*`, PC and Android) talks to grabber-audio-cloud: kinds `kc.song` and
        `kc.favourites`, only Key Compass's things (`apps: ["kc"]`)
- [x] 4. The move: on the first run of 1.6.0 a device with sync on reads what's new on keycompass-sync one last time
        (read only), then puts its songs and stars into the new cloud with the same code. Nothing new to type.
        A song that's the same on two devices stays one song; one changed on a moved device before the other device
        moved is kept both ways (the usual "(phone copy)"), so nothing is ever lost. A code only the old cloud knows
        (typed on a new device) brings its songs over too
- [x] 5. One code on the PC: the shared settings (`ga::loadSettings`). Key Compass's code becomes the shared one if
        there's none; otherwise Key Compass follows the shared one. Turning on / joining / turning off in Key Compass
        changes it for every Grabber Audio app on the computer
- [x] 6. "Delete the songs in the cloud" can't wipe the other apps' things: only when the account holds nothing but
        Key Compass's songs
- [x] 7. Tests (`Tests/SyncChecks.cpp`, both servers on this machine: the old one in `cloud/`, the new one copied in
        `ThirdParty/grabber_cloud_server`): the move (two devices, nothing lost, no copies), shared settings, the
        delete rule; a Linux test job in CI
- [x] 8. Release 1.6.0: version, the manual (PDF + HOW TO INSTALL AND USE.txt "Working away from home"), README,
        release notes, CI green (Android, Windows, tests), links to the owner, message to the Song Savant session

## Rules kept
- `cloud/` (keycompass-sync) is not changed: pushing to it on `main` would redeploy it. It stays up for older
  installs; retiring it later is the owner's call.
- The songs stay in `AppData/Roaming/KeyCompass/Songs` (Song Savant and Groove Grabber read them there).
- The sync code is a password: never logged, never in a file name.

## Notes for whoever carries on
- Step 6 is released: Key Compass 1.6.0, all green on 7d3a99c (Tests, Windows app, Android app with the emulator
  test, which turned sync on against the live grabber-audio-cloud: "Up to date", then deleted its test account).
  Downloads: https://github.com/DK7602/key-compass/releases/tag/android-latest (KeyCompass.apk,
  KeyCompass-Windows.zip). Not yet tried on the owner's own PC and phone.
- Later, with the owner's OK: retire keycompass-sync (`cloud/`) once every device is on 1.6.0 (a few months), and
  maybe a `device` item from Key Compass.
- The screen checks (`KeyCompassMobileShots <out> checks`) crash under this container's virtual display (X BadAtom),
  the unchanged 1.5.2 too: a container issue, not the code.
- Tests: `Scripts/run-tests.sh` (both local clouds + `KeyCompassMobileShots <out> sync <new port> <old port>`), 59
  sync checks, 19 of them the move; `.github/workflows/tests.yml` runs it on every push.
- Key Compass keeps its own sync engine (`CloudSync`) rather than `ga::Sync`: the Android app is built from the same
  C++ (JUCE), and needs the Android header fix in `CloudSync::webTransport` that `ga::Connection` doesn't have. The PC
  uses the module for the shared settings (`SyncHub::computerSharedCode`) and `ga::markInstalled`. No `device` item yet.
- The module's network code isn't used by Key Compass, so the PC build keeps `JUCE_USE_CURL=0` (no curl needed).
