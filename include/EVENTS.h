#pragma once

// Event types and systems

enum EventTarget {
    SoundTarget,
    UiTarget,
    WebTarget
};
enum EventId {
    PlaySound_OP,
    PauseSound,
    SetVolume,
    SelectSound,
    NextSound,
    PreviousSound,
    ReloadPlaylist,
    StartProgressTimer,
    StopProgressTimer,
    // Web events
    Search,
    GetSuggestions
};

// Other structs
struct AudioTrack {
    std::string id;
    std::string name;
    int duration = 0;
    std::string downloadUrl;
    std::string imageResultUrl; // 150x150
    std::string imageUrl; // 480x480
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