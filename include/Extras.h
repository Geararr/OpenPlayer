#pragma once
#include <slint.h>
#include <string>
#include <vector>
#include "Events.h"

// Event types and systems

enum EventAction {
    PlaySound_OP,
    PauseSound,

    SelectSound,
    NextSound,
    PreviousSound,

    StartProgressTimer,
    StopProgressTimer,
};

// Other structs
struct AudioTrack {
    std::string id;
    std::string name;
    int duration = 0;
    std::string downloadUrl;
    slint::Image imageResult; // 150x150
    std::string image; // 480x480
};
struct TempTrack {
    std::string id;
    std::string name;
    std::string downloadUrl;
    std::vector<std::string> images; // main and fallback
};

struct SearchData { // sent to search
    std::string search;
    int offset;
};
struct ResponseData { // sent to ui
    std::vector<AudioTrack> tracks;
    int page;
    bool hasNextPage;
};

inline std::thread::id webThreadId{};
inline std::thread::id uiThreadId{};
inline std::thread::id soundThreadId{};

inline void setupThreadIds(const std::thread::id webId, const std::thread::id uiId, const std::thread::id soundId) {
    webThreadId = webId;
    uiThreadId = uiId;
    soundThreadId = soundId;
}

inline Events::Event<EventAction> toggleSoundEvent; // play or pause
inline Events::Event<float> volumeEvent; // set volume
inline Events::Event<EventAction, int> soundSetEvent; // set song or use nextSound, previousSound, etc.
inline Events::Event<int> reloadPlaylistEvent; // reload playlist

inline Events::Event<EventAction> progressTimerEvent; // start & stop progress
inline Events::Event<ResponseData> searchEvent; // sent to ui
inline Events::Event<SearchData> searchEvent_Discover; // sent to discover

inline Events::Event<std::string, int> downloadTrackEvent;

inline static std::atomic<bool> programEnd(false);

