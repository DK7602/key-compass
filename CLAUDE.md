# Key Compass: notes for Claude

- The owner is a musician, not a programmer (Windows 11, Cubase, an Android phone): explain things in plain words.
- **Grabber Audio Cloud work (step 6 of the plan): read `docs/CLOUD-PROGRESS.md` first** and carry on from the first
  unticked item, ticking it and committing and pushing after each piece.
- PC: `CMakeLists.txt` (VST3 + standalone; Windows built by `.github/workflows/windows.yml`). Android:
  `Android/make_jucer.py` -> Projucer -> Gradle (`.github/workflows/android.yml`, plus an emulator test).
  Both publish to the `android-latest` release page. The version is in `CMakeLists.txt` (twice) and `Source/Version.h`.
- Linux test build: `cmake -B build -G Ninja -DKC_LINUX_TEST=ON -DKC_FORMATS=Standalone` then
  `build/KeyCompassMobileShots_artefacts/Release/KeyCompassMobileShots <out> checks` and
  `... <out> sync <old port> <new port>` with both local servers running (see `Scripts/run-tests.sh`).
- `cloud/` is the old sync server (keycompass-sync). Don't change it: a push to `main` that touches it redeploys it.
- `ThirdParty/grabber_cloud` is a copy of the shared module from Grabber-Audio-Cloud: change it there first.
- Never commit secrets or anything from the owner's devices. The sync code is a password: never log it.
