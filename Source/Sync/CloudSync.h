// Key Compass - cloud sync: keeps My Songs (and the starred progressions) the same on every device that
// has the same sync code. Works in the background; the songs always live on the device first, so it is
// fine to be offline - it catches up when the connection comes back.
//
// The cloud is the Grabber Audio Cloud (the owner's own, shared by all five Grabber Audio apps): Key Compass's
// things are the kinds "kc.song" and "kc.favourites". Before 1.6.0 Key Compass had a cloud of its own
// (keycompass-sync); the first time 1.6.0 runs on a device with sync on, it reads what's new there one last time
// (read only) and puts its songs into the new cloud with the same code ("the move"). Nothing new to type.
// On the PC the code is the one every Grabber Audio app on the computer shares (SharedCode).
//
// Each round: download what other devices changed since last time, then upload what changed here.
// When the same song was changed in two places before they could sync, nothing is lost: the version
// already in the cloud keeps the song's name and place, and this device's edits become a copy
// ("Verse idea (PC copy)").
#pragma once

#include "SongLibrary.h"
#include <atomic>
#include <deque>
#include <functional>
#include "../SongMapper/SongModel.h"

namespace kcsync
{
    class CloudSync : private juce::Thread, public juce::ChangeBroadcaster
    {
    public:
        // One request to the server: POST <op> with a JSON body. 'reached' = the server answered with JSON.
        struct Reply { bool reached = false; juce::var json; };
        using Transport = std::function<Reply (const juce::String& op, const juce::String& code, const juce::String& body)>;
        static Transport webTransport (const juce::String& baseUrl);     // the real thing (https)

        // The code every Grabber Audio app on this computer shares (the PC; empty functions: just this app's own).
        // read: "" when the cloud is off. write: "" turns it off. Called on the sync thread.
        struct SharedCode
        {
            std::function<juce::String()> read;
            std::function<void (const juce::String&)> write;
        };

        // cloud: the Grabber Audio Cloud. oldCloud: keycompass-sync, read once for the move (none: no move from there).
        CloudSync (SongLibrary&, sm::FavouritesStore&, Transport cloud, const juce::File& stateFile, const juce::String& device,
                   Transport oldCloud = {}, SharedCode shared = {});
        ~CloudSync() override;

        enum class Status { off, working, upToDate, offline, badCode, problem };
        Status getStatus() const;
        juce::String describe() const;                 // "Up to date - synced 2 min ago", "Offline - will catch up"...
        bool isOn() const;
        bool isMoving() const;                         // songs still to move from the old Key Compass cloud
        juce::String getCode() const;                  // "7H3Q-M9XD-2PLA-W6RT-K4NE", empty when off
        const juce::String& getDevice() const noexcept { return device; }

        static juce::String newCode();
        static juce::String normaliseCode (const juce::String& typed);   // "" if it can't be a code
        static juce::String formatCode (const juce::String& code);

        // setting up (call on the message thread; 'done' comes back on the message thread)
        using Done = std::function<void (bool ok, const juce::String& message)>;
        void turnOnNew (Done done);                                       // a new code for this device
        void join (const juce::String& typedCode, Done done);             // the code from another device
        // deleteCloudCopy: only when the code holds nothing but Key Compass's things (it never wipes the other apps')
        void turnOff (bool deleteCloudCopy, Done done);

        void syncNow();                    // after an edit, on opening My Songs, coming back to the app...
        void setForeground (bool);         // someone is looking: check for changes more often
        void setPaused (bool);             // the phone app is in the background
        void waitUntilIdleForTests (int timeoutMs);

    private:
        void run() override;
        void syncRound();
        bool pull();
        bool push();
        bool moveAcross();
        void readOldCloud();
        void followSharedCode();
        void shareCode (const juce::String&);
        void startOver (const juce::String& newCode);     // a different code (or off): everything here goes up again
        void applyItem (const juce::var& item);
        void applyFavourites (const juce::var& item);
        void keepBoth (const Entry& local, const juce::var& remote);
        Reply call (const juce::String& op, const juce::var& body);
        Reply send (const juce::String& op, const juce::String& code, const juce::var& body, const Transport* via = nullptr);
        bool handleRefusal (const Reply&);
        void setStatus (Status, const juce::String& detail = {});
        void loadState();
        void saveState();
        void post (std::function<void()> task);

        SongLibrary& library;
        sm::FavouritesStore& favourites;
        Transport transport, oldTransport;
        SharedCode shared;
        juce::File stateFile;
        juce::String device;

        mutable juce::CriticalSection lock;
        juce::String code;                 // normalised, "" = off
        juce::int64 seq = 0;               // the last change downloaded
        juce::String moveFrom;             // the code to move from keycompass-sync ("" = nothing to move)
        juce::int64 oldSeq = 0;            // ... the last change read there
        bool offerCode = false;            // the first run of 1.6.0: this code becomes the computer's shared code if it has none
        int favouritesRev = 0;
        bool favouritesDirty = false;
        Status status = Status::off;
        juce::String detail;
        juce::int64 lastSynced = 0;
        std::deque<std::function<void()>> tasks;
        std::atomic<bool> foreground { true }, paused { false }, wanted { true }, busy { false };
        std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    };
}
