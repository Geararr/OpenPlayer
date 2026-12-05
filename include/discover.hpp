#pragma once

#include <cpr/cpr.h>
#include "utils.hpp"
#include "soundManager.hpp"
#include "Extras.h"

namespace Discover {

    class DiscoverManager {
    private:
        ConfigManager* configManager_ = nullptr;
        SoundManager* soundManager_ = nullptr;

        std::string userApiKey;
        std::string userApiUrl;

        std::string lastSearch;

        static constexpr size_t TRACK_RETURN_LIMIT = 25;

        std::vector<TempTrack> tempTracks;

        ResponseData getTracks(const json& trackData, int queryOffset, const std::atomic<bool>* programEnd);

    public:
        void setManagers(ConfigManager* configManager, SoundManager* soundManager);
        void createUserApiUrl();

        static constexpr size_t getTrackReturnLimit() { return TRACK_RETURN_LIMIT; }

        bool executeTask(const cpr::Url& requestUrl,int queryOffset, const std::atomic<bool>* programEnd);
        std::vector<TempTrack>& getTempTracks();

        void setupEvents(const std::atomic<bool>* programEnd);
    };
}