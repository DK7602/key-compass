# Grabber Audio Cloud: step 6 (Key Compass) progress

The plan is `docs/CLOUD-PLAN.md` in Song Savant (https://github.com/DK7602/Song-Savant, Part 1 and Part 2 "Key
Compass"). The cloud and the shared module live in https://github.com/DK7602/Grabber-Audio-Cloud. Each piece here is
committed and pushed as soon as it works, and ticked, so a session that stops (a usage limit, a container reset)
carries on from the first unticked item.

Release: Key Compass 1.6.0 (PC and Android), CI green, the download links to the owner, a short note to the Song
Savant session.

- [ ] 1. The module in the PC build: a copy of `grabber_cloud` in `ThirdParty/grabber_cloud` (README: change it there
        first), `juce_add_module` + linked; the tests use a made-up shared folder (`GRABBER_AUDIO_TEST_FOLDER` +
        `ga::setSharedFolderForTests`), never the real `Grabber Audio` folder
- [ ] 2. "Only what you have": `ga::markInstalled ("kc", ...)` when the app or the plug-in starts
- [ ] 3. The sync engine (`Source/Sync/CloudSync.*`, PC and Android) talks to grabber-audio-cloud: kinds `kc.song` and
        `kc.favourites`, only Key Compass's things (`apps: ["kc"]`)
- [ ] 4. The move: on the first run of 1.6.0 a device with sync on reads what's new on keycompass-sync one last time
        (read only), then puts its songs and stars into the new cloud with the same code. Nothing new to type.
        A song moved by two devices doesn't turn into a copy (the newer one wins, only during the move)
- [ ] 5. One code on the PC: the shared settings (`ga::loadSettings`). Key Compass's code becomes the shared one if
        there's none; otherwise Key Compass follows the shared one. Turning on / joining / turning off in Key Compass
        changes it for every Grabber Audio app on the computer
- [ ] 6. "Delete the songs in the cloud" can't wipe the other apps' things: only when the account holds nothing but
        Key Compass's songs
- [ ] 7. Tests (`Tests/SyncChecks.cpp`, both servers on this machine: the old one in `cloud/`, the new one copied in
        `ThirdParty/grabber_cloud_server`): the move (two devices, nothing lost, no copies), shared settings, the
        delete rule; a Linux test job in CI
- [ ] 8. Release 1.6.0: version, the manual (PDF + HOW TO INSTALL AND USE.txt "Working away from home"), README,
        release notes, CI green (Android, Windows, tests), links to the owner, message to the Song Savant session

## Rules kept
- `cloud/` (keycompass-sync) is not changed: pushing to it on `main` would redeploy it. It stays up for older
  installs; retiring it later is the owner's call.
- The songs stay in `AppData/Roaming/KeyCompass/Songs` (Song Savant and Groove Grabber read them there).
- The sync code is a password: never logged, never in a file name.

## Notes for whoever carries on
