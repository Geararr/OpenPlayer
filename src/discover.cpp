#include "discover.hpp"

void Discover::DiscoverManager::setManagers(ConfigManager *configManager, SoundManager* soundManager) {
    configManager_ = configManager;
    soundManager_ = soundManager;
}

void Discover::DiscoverManager::createUserApiUrl() {
    userApiUrl = "https://api.audius.co/v1";

    const std::string apiKey = configManager_->getConfig().value("text/audius-api-key", "");
    if (apiKey.empty()) {
        std::cerr << "No user api key found" << std::endl;
        userApiKey = "";
    }
    else {
        userApiKey = apiKey;
    }
}

ResponseData Discover::DiscoverManager::getTracks(const json& trackData, const int queryOffset, const std::atomic<bool>* programEnd) {

    ResponseData response{.tracks = {}, .page = 0, .hasNextPage = false};

    std::vector<AudioTrack> tracks; // has image data
    tracks.reserve(trackData.size());

    tempTracks.clear(); // only has id, name, and downloadUrl
    tempTracks.reserve(trackData.size());

    if (trackData.size() > TRACK_RETURN_LIMIT) {
        response.hasNextPage = true;
    }
    else {
        response.hasNextPage = false;
    }

    int i = 0;
    for (const auto& item : trackData) {

        if (!programEnd->load()) {
            AudioTrack track;

            if (i < TRACK_RETURN_LIMIT) {
                track.id = item.value("id", "");
                track.name = item.value("title", "");
                track.duration = item.value("duration", 0);
                track.downloadUrl = userApiUrl + "/tracks/" + track.id + "/stream";

                track.imageResult = Download::TempImage{item["artwork"].value("150x150", ""), 64, programEnd}.get();
                track.image = item["artwork"].value("480x480", "");

                tempTracks.push_back({
                    .id = track.id,
                    .name = track.name,
                    .downloadUrl = track.downloadUrl,
                    .images = {track.image, item["artwork"].value("150x150", "")}
                });
            }
            else {
                break;
            }


            tracks.push_back(track);
            ++i;
        }
        else {
            return response;
        }
    }

    response.tracks = std::move(tracks);

    response.page = queryOffset;

    return response;
}

std::vector<TempTrack>& Discover::DiscoverManager::getTempTracks() {
    return tempTracks;
}

bool Discover::DiscoverManager::executeTask(const cpr::Url& requestUrl, const int queryOffset, const std::atomic<bool>* programEnd) { // execute a task and send responding event

    cpr::Header headers{{"Accept", "application/json"}};

    if (!userApiKey.empty()) {
        headers["x-api-key"] = userApiKey;
    }
    cpr::Response response = cpr::Get(requestUrl, headers,
        cpr::ProgressCallback([programEnd](auto...) -> bool {
            return !programEnd->load();
        })
    );
    if (programEnd->load()) {
        return false;
    }

    if (response.status_code != 200) {
        std::cerr << "HTTP Error -> " << response.status_code << " (" << response.error.message << ")\n";
        return false;
    }

    try {
        auto data = nlohmann::json::parse(response.text);
        if (data.contains("data")) {
            const auto& requestData = data["data"];

            if (requestData.is_array()) {
                searchEvent.fireEvent(getTracks(requestData, queryOffset, programEnd), uiThreadId);
                return true;
            }
        }
        else {
            std::cerr << "Api Request Failed -> " << data.value("message", "Missing 'data' field in response") << '\n';
        }

    } catch (const nlohmann::json::exception& e) {
        std::cerr << "JSON Parse Error -> " << e.what() << '\n';
    }

    return false; // request failed
}

void Discover::DiscoverManager::setupEvents(const std::atomic<bool>* programEnd) {
    // runs when an event needs to be executed

    searchEvent_Discover.onEvent([this, programEnd](const SearchData& searchData) {
        if (!userApiUrl.empty() && !programEnd->load()) {
            if (!searchData.search.empty()) {
                const auto encodedSearch = static_cast<std::string>(
                    cpr::util::urlEncode(searchData.search)
                );

                cpr::Url requestUrl = userApiUrl + "/tracks/search?query=" + encodedSearch + "&only_downloadable=true&limit=" + std::to_string(TRACK_RETURN_LIMIT + 1) + "&offset=" + std::to_string(searchData.offset * TRACK_RETURN_LIMIT);

                if (!executeTask(requestUrl, searchData.offset, programEnd)) {
                    if (!programEnd->load()) {
                        searchEvent.fireEvent({.tracks = {}, .page = 0, .hasNextPage = false}, uiThreadId);
                    }
                }
            }
            else {
                searchEvent.fireEvent({.tracks = {}, .page = 0, .hasNextPage = false}, uiThreadId);
            }
        }
    });

    downloadTrackEvent.onEvent([this, programEnd](const std::string& songId, const int playlistIndex) {
        for (const auto&[id, name, downloadUrl, images] : tempTracks) {
            if (id == songId) {
                std::cout << "DOWNLOADING COVER IMAGE FOR -> " << name << '\n';
                std::string playlistName = soundManager_->getPlaylists().at(playlistIndex).filename().string();
                Download::DownloadSong(downloadUrl, playlistName, name, images, programEnd);
            }
        }
    });

    Events::EventLoop::run();
}
