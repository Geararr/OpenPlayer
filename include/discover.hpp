#pragma once

#include <cpr/cpr.h>
#include "utils.hpp"
#include "soundManager.hpp"
#include "Extras.h"

namespace Discover {

    inline void initSession(cpr::Session &discoverSession, const std::string& url, const int timeOut = 2000) {
        discoverSession.SetUrl(url);
        discoverSession.SetTimeout(cpr::Timeout{timeOut});
        discoverSession.SetConnectTimeout(cpr::ConnectTimeout{1000});

        discoverSession.SetProgressCallback(cpr::ProgressCallback([](auto...) {
            return !programEnd.load(std::memory_order_relaxed);
        }));

        #ifdef _WIN32
                curl_easy_setopt(discoverSession.GetCurlHolder()->handle, CURLOPT_SSL_OPTIONS, CURLSSLOPT_NATIVE_CA);
        #endif
    }

    class DiscoverManager {
    private:
        ConfigManager* configManager_ = nullptr;
        SoundManager* soundManager_ = nullptr;

        std::string userApiKey;
        std::string userApiUrl;

        std::string lastSearch;

        static constexpr size_t TRACK_RETURN_LIMIT = 25;

        std::vector<TempTrack> tempTracks;

        std::string getBestNode();

        ResponseData getTracks(const json& trackData, int queryOffset);

    public:
        void setManagers(ConfigManager* configManager, SoundManager* soundManager);
        void createUserApiUrl();

        static constexpr size_t getTrackReturnLimit() { return TRACK_RETURN_LIMIT; }

        bool executeTask(cpr::Session &discoverSession, int queryOffset);
        std::vector<TempTrack>& getTempTracks();

        void setupEvents();
    };
}