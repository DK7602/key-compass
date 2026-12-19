// Cloud sync checks (Linux test build): two devices syncing through the Grabber Audio Cloud running on this machine
// (node ThirdParty/grabber_cloud_server/test/local-server.mjs <port>). The "phone" is this program's own My Songs and
// open song (SyncHub / SongLink, as the app uses them); the "PC" is a second library with its own sync engine.
// With the old Key Compass cloud running too (node cloud/test/local-server.mjs <old port>): the move from it.
//   KeyCompassMobileShots <out> sync <port> [<old port>]
// Scripts/run-tests.sh starts both servers and runs everything.
#include "../Source/PluginProcessor.h"
#include "../Source/Sync/SongLink.h"
#include <grabber_cloud/grabber_cloud.h>
#include <iostream>

#pragma GCC diagnostic ignored "-Wfloat-equal"     // the tempos compared are whole numbers

using namespace juce;
using namespace kcsync;

namespace synctest
{
    std::atomic<bool> online { true };

    // a bare-bones HTTP client for 127.0.0.1 (the test build has no web library)
    CloudSync::Transport localTransport (int port)
    {
        return [port] (const String& op, const String& code, const String& body) -> CloudSync::Reply
        {
            if (! online) return {};
            StreamingSocket s;
            if (! s.connect ("127.0.0.1", port, 3000)) return {};
            const auto bytes = body.toRawUTF8();
            const auto length = (int) body.getNumBytesAsUTF8();
            const String head = "POST /v1/" + op + " HTTP/1.0\r\nHost: 127.0.0.1\r\nContent-Type: application/json\r\n"
                                "Authorization: Bearer " + code + "\r\nContent-Length: " + String (length) + "\r\nConnection: close\r\n\r\n";
            s.write (head.toRawUTF8(), (int) head.getNumBytesAsUTF8());
            s.write (bytes, length);
            MemoryBlock reply;
            char buffer[8192];
            for (;;)
            {
                const int n = s.read (buffer, (int) sizeof (buffer), true);
                if (n <= 0) break;
                reply.append (buffer, (size_t) n);
            }
            const auto text = reply.toString();
            const auto json = JSON::parse (text.fromFirstOccurrenceOf ("\r\n\r\n", false, false));
            if (! json.isObject()) return {};
            return { true, json };
        };
    }

    // before the first Key Compass is made: My Songs in a test folder, the local server, called "phone"
    void prepare (int port, const File& root)
    {
        root.deleteRecursively();
        root.createDirectory();
        SyncHub::folderOverride() = root.getChildFile ("phone").getChildFile ("Songs");
        SyncHub::deviceOverride() = "phone";
        SyncHub::transportOverride() = port > 0 ? localTransport (port)
                                                : CloudSync::Transport ([] (const String&, const String&, const String&) { return CloudSync::Reply(); });
    }

    void pump (int ms)    { MessageManager::getInstance()->runDispatchLoopUntil (ms); }

    bool waitFor (std::function<bool()> condition, int timeoutMs = 15000)
    {
        const auto end = Time::getMillisecondCounter() + (uint32) timeoutMs;
        while (! condition())
        {
            if (Time::getMillisecondCounter() > end) return false;
            pump (20);
        }
        return true;
    }

    ValueTree songTree (const String& name, double bpm)
    {
        sm::SongMap m;
        m.resetSections ({ { "Verse", 8 }, { "Chorus", 8 } });
        m.songName = name;
        m.manualBpm = bpm;
        return m.toValueTree();
    }

    double bpmOf (const ValueTree& t)      { return (double) t.getProperty ("bpm", 0.0); }

    int runMove (int port, int oldPort, const File& root);

    int run (KeyCompassProcessor& proc, int port, int oldPort, const File& root)
    {
        int failed = 0;
        auto check = [&] (const String& what, bool ok)
        {
            std::cout << (ok ? "  ok   " : "FAILED ") << what << std::endl;
            if (! ok) ++failed;
        };

        auto& link = proc.getSongLink();
        auto& hub = link.getHub();
        auto& phoneLib = hub.getLibrary();
        auto& phoneCloud = hub.getCloud();
        auto& song = proc.getSongMap();
        SharedResourcePointer<sm::FavouritesStore> phoneFavs;
        phoneFavs->replaceAll ({});
        String lastNotice;
        link.onNotice = [&] (const String& t) { lastNotice = t; };

        sm::FavouritesStore pcFavs (root.getChildFile ("pc").getChildFile ("favourites.json"));
        SongLibrary pcLib (root.getChildFile ("pc").getChildFile ("Songs"));
        CloudSync pcCloud (pcLib, pcFavs, localTransport (port), root.getChildFile ("pc").getChildFile ("sync.json"), "PC");

        auto settle = [&]
        {
            phoneCloud.waitUntilIdleForTests (15000);
            pcCloud.waitUntilIdleForTests (15000);
            pump (250);
        };
        auto syncBoth = [&] (bool pcFirst)
        {
            if (pcFirst) { pcCloud.syncNow(); pcCloud.waitUntilIdleForTests (15000); pump (150); }
            phoneCloud.syncNow(); phoneCloud.waitUntilIdleForTests (15000); pump (150);
            if (! pcFirst) { pcCloud.syncNow(); pcCloud.waitUntilIdleForTests (15000); }
            pump (250);
        };

        // ---- My Songs on one device ----
        song.songName = "Phone Song";
        song.manualBpm = 97.0;
        song.changed();
        pump (1800);
        const auto phoneSongId = song.songId;
        check ("the open song saves itself into My Songs", phoneSongId.isNotEmpty() && phoneLib.find (phoneSongId).name == "Phone Song"
                                                          && bpmOf (phoneLib.load (phoneSongId)) == 97.0);
        const auto stamp = phoneLib.find (phoneSongId).modified;
        song.auditionVolume = 0.21f;
        song.genre = 3;
        song.changed();
        pump (1800);
        check ("the volume and the genre shown aren't changes to the song", phoneLib.find (phoneSongId).modified == stamp);

        // ---- turning sync on, and a second device joining ----
        bool done = false, ok = false;
        String message;
        auto finished = [&] (bool o, const String& m) { done = true; ok = o; message = m; };
        check ("sync starts off", ! phoneCloud.isOn() && phoneCloud.getStatus() == CloudSync::Status::off);
        phoneCloud.turnOnNew (finished);
        waitFor ([&] { return done; });
        settle();
        check ("turn sync on (a new code)", ok && phoneCloud.isOn() && CloudSync::normaliseCode (phoneCloud.getCode()).length() == 20);
        check ("the phone is up to date", phoneCloud.getStatus() == CloudSync::Status::upToDate);
        check ("the phone's song went up", phoneLib.find (phoneSongId).rev > 0 && ! phoneLib.find (phoneSongId).dirty);

        done = false;
        pcCloud.join ("not a code", finished);
        check ("a mistyped code is refused straight away", done && ! ok && message.contains ("20 letters"));
        done = false;
        pcCloud.join ("2222-3333-4444-5555-6666", finished);
        waitFor ([&] { return done; });
        check ("a code nobody has is refused", ! ok && message.contains ("isn't right"));

        const auto pcSongId = SongLibrary::newId();
        pcLib.save (pcSongId, songTree ("PC Song", 120.0), "PC");
        pcFavs.add ({ "Four chords", "I V vi IV", "Pop" });
        done = false;
        pcCloud.join (phoneCloud.getCode().toLowerCase().replace ("-", " "), finished);
        waitFor ([&] { return done; });
        settle();
        check ("the PC joins with the code (typed in lower case, with spaces)", ok && pcCloud.isOn());
        check ("the PC gets the phone's song", SongLibrary::sameSong (pcLib.load (phoneSongId), phoneLib.load (phoneSongId)));
        syncBoth (false);
        check ("the phone gets the PC's song", phoneLib.find (pcSongId).isValid() && bpmOf (phoneLib.load (pcSongId)) == 120.0);
        check ("and the PC's starred progression", phoneFavs->contains ("I V vi IV"));
        check ("both have the same songs", phoneLib.list().size() == 2 && pcLib.list().size() == 2);

        // ---- a change on one device reaches the song open on the other ----
        auto t = pcLib.load (phoneSongId);
        t.setProperty ("bpm", 140.0, nullptr);
        pcLib.save (phoneSongId, t, "PC");
        syncBoth (true);
        check ("a change made on the PC reaches the song open on the phone", song.songId == phoneSongId && song.manualBpm == 140.0);
        check ("the phone says where it came from", lastNotice.contains ("your PC"));
        check ("the phone's own volume setting stays", std::abs (song.auditionVolume - 0.21f) < 0.001f);

        // ---- changed in both places while offline: nothing is lost ----
        online = false;
        song.manualBpm = 150.0;
        song.changed();
        pump (1800);
        phoneCloud.syncNow();
        phoneCloud.waitUntilIdleForTests (15000);
        pump (150);
        check ("offline: the status says so", phoneCloud.getStatus() == CloudSync::Status::offline);
        check ("offline: the change is kept, waiting", phoneLib.find (phoneSongId).dirty && bpmOf (phoneLib.load (phoneSongId)) == 150.0);
        t = pcLib.load (phoneSongId);
        t.setProperty ("bpm", 160.0, nullptr);
        pcLib.save (phoneSongId, t, "PC");
        online = true;
        lastNotice = {};
        syncBoth (true);
        check ("both changed: the version that reached the cloud first keeps the song", bpmOf (phoneLib.load (phoneSongId)) == 160.0);
        String copyId;
        for (const auto& e : phoneLib.list())
            if (e.name == "Phone Song (phone copy)") copyId = e.id;
        check ("and the phone's edits became a copy", copyId.isNotEmpty() && bpmOf (phoneLib.load (copyId)) == 150.0);
        check ("which is what stays open on the phone", song.songId == copyId && song.manualBpm == 150.0 && song.songName == "Phone Song (phone copy)");
        check ("the phone explains", lastNotice.contains ("also changed"));
        syncBoth (false);
        check ("the PC gets the copy too", pcLib.find (copyId).isValid() && pcLib.list().size() == 3);

        // ---- deleting ----
        pcLib.remove (pcSongId, "PC");
        syncBoth (true);
        check ("a song deleted on the PC goes from the phone", ! phoneLib.find (pcSongId).isValid());
        check ("and from the PC's folder once the cloud knows", ! pcLib.find (pcSongId).isValid());

        // ---- starred progressions changed on both while offline: merged ----
        online = false;
        phoneFavs->add ({ "Sensitive", "vi IV I V", "Pop" });
        pcFavs.add ({ "Lift", "IV I V vi", "Pop" });
        online = true;
        syncBoth (true);
        syncBoth (true);
        check ("stars added on both devices end up on both", phoneFavs->contains ("IV I V vi") && phoneFavs->contains ("vi IV I V")
                                                             && pcFavs.contains ("IV I V vi") && pcFavs.contains ("vi IV I V"));
        pcFavs.remove ("I V vi IV");
        syncBoth (true);
        check ("unstarring reaches the other device", ! phoneFavs->contains ("I V vi IV"));

        // ---- opening an older copy (the app restarted with an old save; a DAW project from last week) ----
        MemoryBlock oldState;
        proc.getStateInformation (oldState);
        const auto openId = song.songId;
        t = pcLib.load (openId);
        t.setProperty ("bpm", 171.0, nullptr);
        pcLib.save (openId, t, "PC");
        syncBoth (true);
        proc.setStateInformation (oldState.getData(), (int) oldState.getSize());
        pump (300);
        check ("the phone app opening an older copy takes the newer version", song.songId == openId && song.manualBpm == 171.0);

        song.fromValueTree (ValueTree::fromXml (*AudioProcessor::getXmlFromBinary (oldState.getData(), (int) oldState.getSize()))
                                .getChildWithName ("SongMap"));
        song.manualBpm = 150.0;
        link.loadedFromState (true);
        check ("in a DAW project it asks first", link.hasNewerVersion() && link.newerDescription() == "your PC");
        link.keepThis();
        pump (300);
        String fromPc;
        for (const auto& e : phoneLib.list())
            if (e.name.contains ("(from PC)")) fromPc = e.id;
        check ("keep this one: it stays, and the newer one is kept as a copy", ! link.hasNewerVersion() && song.manualBpm == 150.0
                                                                             && bpmOf (phoneLib.load (openId)) == 150.0
                                                                             && fromPc.isNotEmpty() && bpmOf (phoneLib.load (fromPc)) == 171.0);
        settle();

        // ---- My Songs actions ----
        const auto before = song.songId;
        link.newSong ({ { "Intro", 4 }, { "Verse", 8 } });
        pump (300);
        check ("a new song gets its own place in My Songs", song.songId != before && phoneLib.find (song.songId).name.startsWith ("New song")
                                                            && phoneLib.find (before).isValid());
        link.openSong (before);
        check ("open a song from My Songs", song.songId == before && song.manualBpm == 150.0);
        link.rename (before, "Renamed");
        check ("rename the open song", song.songName == "Renamed" && phoneLib.find (before).name == "Renamed");

        // ---- turned on separately on both devices: the PC then uses the phone's code instead ----
        {
            done = false;
            pcCloud.turnOnNew (finished);                    // the PC makes a second, different code
            waitFor ([&] { return done; });
            settle();
            check ("turned on separately, the PC has a code of its own", ok && pcCloud.isOn() && pcCloud.getCode() != phoneCloud.getCode());
            const auto lonely = SongLibrary::newId();
            pcLib.save (lonely, songTree ("Only On The PC", 101.0), "PC");
            syncBoth (true);
            check ("which the phone doesn't see", ! phoneLib.find (lonely).isValid());
            done = false;
            pcCloud.join (phoneCloud.getCode(), finished);    // "ANOTHER DEVICE SHOWS A DIFFERENT CODE?"
            waitFor ([&] { return done; });
            settle();
            syncBoth (true);
            check ("the PC switches to the phone's code", ok && pcCloud.getCode() == phoneCloud.getCode());
            check ("the PC's songs are added to it", phoneLib.find (lonely).isValid() && bpmOf (phoneLib.load (lonely)) == 101.0);
            check ("and both have the same songs", phoneLib.list().size() == pcLib.list().size());
        }

        // ---- turning sync off ----
        done = false;
        pcCloud.turnOff (false, finished);
        waitFor ([&] { return done; });
        check ("turn sync off on the PC", ok && ! pcCloud.isOn() && pcLib.pending().size() == pcLib.list().size());
        const auto code = phoneCloud.getCode();
        done = false;
        phoneCloud.turnOff (true, finished);
        waitFor ([&] { return done; });
        const auto gone = localTransport (port) ("join", CloudSync::normaliseCode (code), "{}");
        check ("turn off and delete the cloud copy", ok && ! phoneCloud.isOn() && gone.reached && gone.json["error"].toString() == "unknown-code");

        link.onNotice = nullptr;
        if (oldPort > 0)
            failed += runMove (port, oldPort, root);
        else
            std::cout << "(the move from the old cloud isn't checked: no old cloud's port)" << std::endl;
        std::cout << (failed == 0 ? "all sync checks passed" : String (failed) + " sync checks FAILED") << std::endl;
        return failed;
    }

    //==============================================================================
    // Key Compass 1.6.0 moves from its own cloud (keycompass-sync) to the Grabber Audio Cloud
    int runMove (int port, int oldPort, const File& root)
    {
        int failed = 0;
        auto check = [&] (const String& what, bool ok)
        {
            std::cout << (ok ? "  ok   " : "FAILED ") << what << std::endl;
            if (! ok) ++failed;
        };
        std::cout << "-- the move to the Grabber Audio Cloud" << std::endl;
        const auto newCloud = localTransport (port);
        const auto oldCloud = localTransport (oldPort);
        auto body = [] (std::initializer_list<std::pair<const char*, var>> props)
        {
            auto* o = new DynamicObject();
            for (const auto& [name, value] : props) o->setProperty (name, value);
            return JSON::toString (var (o), true);
        };
        // what a cloud has for a code: kind -> how many (not deleted)
        auto contents = [&] (const CloudSync::Transport& t, const String& code)
        {
            std::map<String, int> n;
            const auto r = t ("changes", code, body ({ { "since", 0 } }));
            if (auto* items = r.json["items"].getArray())
                for (const auto& item : *items)
                    if (! (bool) item["deleted"]) ++n[item["kind"].toString()];
            return n;
        };
        auto oldPut = [&] (const String& code, const String& kind, const String& id, int baseRev, const String& data)
        {
            const auto r = oldCloud ("put", code, body ({ { "kind", kind }, { "id", id }, { "baseRev", baseRev }, { "name", id },
                                                          { "modified", Time::currentTimeMillis() }, { "device", "phone" },
                                                          { "deleted", false }, { "data", data } }));
            return (int) r.json["rev"];
        };
        auto oldState = [] (const File& f, const String& code, int64 seq, int favRev)
        {
            // sync.json as Key Compass 1.5 left it
            auto* o = new DynamicObject();
            o->setProperty ("code", code);
            o->setProperty ("seq", seq);
            o->setProperty ("favouritesRev", favRev);
            o->setProperty ("favouritesDirty", false);
            f.getParentDirectory().createDirectory();
            f.replaceWithText (JSON::toString (var (o)));
        };
        auto syncOne = [] (CloudSync& c)
        {
            c.syncNow();
            c.waitUntilIdleForTests (15000);
            pump (250);
        };
        auto clean = [] (SongLibrary& lib, const String& id, int rev) { lib.uploaded (id, rev, lib.find (id).modified); };

        // ---- 1.5 on both: the songs in the old cloud ----
        const auto C = CloudSync::newCode();
        check ("the old cloud is there", (bool) oldCloud ("create", C, "{}").json["ok"]);
        const auto pcDir = root.getChildFile ("move-pc"), phoneDir = root.getChildFile ("move-phone");
        SongLibrary pcLib (pcDir.getChildFile ("Songs"));
        sm::FavouritesStore pcFavs (pcDir.getChildFile ("favourites.json"));
        const auto s1 = SongLibrary::newId(), s2 = SongLibrary::newId(), s3 = SongLibrary::newId();
        pcLib.save (s1, songTree ("First", 100.0), "PC");
        pcLib.save (s2, songTree ("Second", 110.0), "PC");
        clean (pcLib, s1, oldPut (C, "song", s1, 0, pcLib.dataFor (s1)));
        clean (pcLib, s2, oldPut (C, "song", s2, 0, pcLib.dataFor (s2)));
        pcFavs.add ({ "Four chords", "I V vi IV", "Pop" });
        oldPut (C, "favourites", "favourites", 0, pcFavs.toJson());
        oldState (pcDir.getChildFile ("sync.json"), C, 3, 1);

        // the phone (still on 1.5) changes "Second" and adds "Third" after the PC last synced
        SongLibrary phoneLib (phoneDir.getChildFile ("Songs"));
        sm::FavouritesStore phoneFavs (phoneDir.getChildFile ("favourites.json"));
        phoneLib.save (s1, pcLib.load (s1), "phone");
        clean (phoneLib, s1, 1);
        phoneLib.save (s2, songTree ("Second", 133.0), "phone");
        clean (phoneLib, s2, oldPut (C, "song", s2, 1, phoneLib.dataFor (s2)));
        phoneLib.save (s3, songTree ("Third", 90.0), "phone");
        clean (phoneLib, s3, oldPut (C, "song", s3, 0, phoneLib.dataFor (s3)));
        phoneFavs.replaceAll (pcFavs.all());
        oldState (phoneDir.getChildFile ("sync.json"), C, 5, 1);
        phoneFavs.add ({ "Sensitive", "vi IV I V", "Pop" });      // starred before updating

        // ... and the PC changed "First" while it was offline
        auto t = pcLib.load (s1);
        t.setProperty ("bpm", 125.0, nullptr);
        pcLib.save (s1, t, "PC");

        // ---- the PC updates to 1.6.0 (the computer's shared settings have no code yet) ----
        {
            auto settings = ga::loadSettings();
            settings.code = {};
            ga::saveSettings (settings);
        }
        CloudSync pc (pcLib, pcFavs, newCloud, pcDir.getChildFile ("sync.json"), "PC", oldCloud, SyncHub::computerSharedCode());
        syncOne (pc);
        check ("the PC moves with the same code: nothing new to type", pc.isOn() && CloudSync::normaliseCode (pc.getCode()) == C
                                                                       && ! pc.isMoving() && pc.getStatus() == CloudSync::Status::upToDate);
        check ("Key Compass's code becomes the computer's shared code", ga::loadSettings().code == C);
        check ("what the phone did on the old cloud comes over first", bpmOf (pcLib.load (s2)) == 133.0 && pcLib.find (s3).isValid());
        check ("and the PC's own unsent change is kept", bpmOf (pcLib.load (s1)) == 125.0);
        auto there = contents (newCloud, C);
        check ("the new cloud has the songs and the stars", there["kc.song"] == 3 && there["kc.favourites"] == 1);
        const auto oldAfter = oldCloud ("changes", C, body ({ { "since", 5 } }));
        check ("nothing was written to the old cloud", (int) oldAfter.json["seq"] == 5 && oldAfter.json["items"].size() == 0);

        // ---- the phone updates later (no shared settings on a phone) ----
        CloudSync phone (phoneLib, phoneFavs, newCloud, phoneDir.getChildFile ("sync.json"), "phone", oldCloud, {});
        syncOne (phone);
        syncOne (pc);
        check ("the phone moves with the same code", phone.isOn() && CloudSync::normaliseCode (phone.getCode()) == C && ! phone.isMoving());
        check ("the PC's change reaches the phone", bpmOf (phoneLib.load (s1)) == 125.0);
        String copy;
        for (const auto& e : phoneLib.list())
            if (e.name == "First (phone copy)") copy = e.id;
        check ("nothing lost: the phone's older \"First\" stays as a copy", copy.isNotEmpty() && bpmOf (phoneLib.load (copy)) == 100.0);
        check ("the same song on both is one song (no copies)", phoneLib.list().size() == 4 && pcLib.list().size() == 4);
        check ("stars from both", pcFavs.contains ("vi IV I V") && phoneFavs.contains ("I V vi IV"));

        // ---- one code on the computer: Key Compass follows the other Grabber Audio apps ----
        const auto D = CloudSync::newCode();
        newCloud ("create", D, "{}");
        {
            auto settings = ga::loadSettings();             // (as if Song Savant switched the computer to another code)
            settings.code = D;
            ga::saveSettings (settings);
        }
        syncOne (pc);
        syncOne (pc);
        check ("another app changes the computer's code: Key Compass follows", CloudSync::normaliseCode (pc.getCode()) == D);
        check ("and its songs go there", contents (newCloud, D)["kc.song"] == 4);

        // ---- "delete the songs in the cloud" never wipes the other apps' things ----
        newCloud ("put", D, body ({ { "kind", "ss.song" }, { "id", "a-song-savant-song" }, { "baseRev", 0 }, { "name", "x" },
                                    { "modified", Time::currentTimeMillis() }, { "device", "PC" }, { "deleted", false }, { "data", "{}" } }));
        bool done = false, ok = false;
        String message;
        auto finished = [&] (bool o, const String& m) { done = true; ok = o; message = m; };
        pc.turnOff (true, finished);
        waitFor ([&] { return done; });
        check ("with other apps' things on the code, the cloud copy stays", ! ok && message.contains ("other Grabber Audio apps")
                                                                           && pc.isOn() && (bool) newCloud ("join", D, "{}").json["ok"]);
        done = false;
        pc.turnOff (false, finished);
        waitFor ([&] { return done; });
        check ("turning off on the PC turns the computer's code off", ok && ! pc.isOn() && ga::loadSettings().code.isEmpty());
        {
            auto settings = ga::loadSettings();
            settings.code = D;
            ga::saveSettings (settings);
        }
        syncOne (pc);
        check ("another app turning the cloud on turns Key Compass on", CloudSync::normaliseCode (pc.getCode()) == D);
        {
            auto settings = ga::loadSettings();
            settings.code = {};
            ga::saveSettings (settings);
        }
        syncOne (pc);
        check ("... and off (the songs stay)", ! pc.isOn() && pcLib.list().size() == 4);

        // ---- a code only the old cloud knows (typed into a new device before any other device updated) ----
        const auto C2 = CloudSync::newCode();
        oldCloud ("create", C2, "{}");
        const auto t1 = SongLibrary::newId();
        oldPut (C2, "song", t1, 0, pcLib.dataFor (s3));
        const auto tabDir = root.getChildFile ("move-tablet");
        SongLibrary tabLib (tabDir.getChildFile ("Songs"));
        sm::FavouritesStore tabFavs (tabDir.getChildFile ("favourites.json"));
        CloudSync tab (tabLib, tabFavs, newCloud, tabDir.getChildFile ("sync.json"), "tablet", oldCloud, {});
        done = false;
        tab.join (CloudSync::formatCode (C2), finished);
        waitFor ([&] { return done; });
        syncOne (tab);
        check ("a code from a device still on 1.5 works: its songs come over", ok && tabLib.find (t1).isValid()
                                                                             && contents (newCloud, C2)["kc.song"] == 1);
        return failed;
    }
}
