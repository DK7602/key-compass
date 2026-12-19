// Key Compass - where the cloud is.
#pragma once

// The Grabber Audio Cloud: the owner's own cloud for all five Grabber Audio apps (since Key Compass 1.6.0)
#ifndef KC_CLOUD_URL
 #define KC_CLOUD_URL "https://grabber-audio-cloud.dking7602.workers.dev"
#endif

// Key Compass's own cloud before 1.6.0 (cloud/ in this repository). Still up for older installs; 1.6.0 only reads it,
// once, when it moves a device's songs across.
#ifndef KC_OLD_SYNC_URL
 #define KC_OLD_SYNC_URL "https://keycompass-sync.dking7602.workers.dev"
#endif
