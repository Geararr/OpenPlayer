#include "discover.hpp"

void Discover::DiscoverManager::setManagers(ConfigManager *configManager, SoundManager* soundManager) {
    configManager_ = configManager;
    soundManager_ = soundManager;
}

std::string Discover::DiscoverManager::getBestNode() {
    auto result = cpr::Get(cpr::Url{"https://api.audius.co"});
    if (result.status_code != 200) return "https://api.audius.co";


    try {
        auto json = json::parse(result.text);
        std::vector<std::string> nodes = json["data"];

        size_t count = std::min<size_t>(6, nodes.size());
        std::vector<std::future<std::pair<long, std::string>>> futures;

        for (size_t i = 0; i < count; ++i) {
            std::string host = nodes[i];
            futures.push_back(std::async(std::launch::async, [host]() {
                auto r = cpr::Get(
                    cpr::Url{host + "/v1/tracks/trending"},
                    cpr::Parameters{{"limit", "1"}, {"app_name", "OpenPlayer"}},
                    cpr::Timeout{2000}
                );
                long latency = (r.status_code == 200) ? static_cast<long>(r.elapsed * 1000) : 999999;
                return std::make_pair(latency, host);
            }));
        }

        std::string bestNode = "https://api.audius.co";
        long bestTime = 999999;

        for (auto& f : futures) {
            auto [latency, host] = f.get();
            if (latency < bestTime) {
                bestTime = latency;
                bestNode = host;
            }
        }
        return bestNode;
    }
    catch (const json::exception& e) {
        std::cerr << "json error -> " << e.what() << '\n';
        return "https://api.audius.co";
    }
}

void Discover::DiscoverManager::createUserApiUrl() {
    // api = https://bestNode/v1

    userApiUrl = getBestNode();
    if (!userApiUrl.empty() && userApiUrl.back() == '/') {
        userApiUrl.pop_back();
    }
    userApiUrl += "/v1";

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

    std::chrono::time_point<std::chrono::steady_clock> start_time = std::chrono::steady_clock::now();

    ResponseData response{.tracks = {}, .page = 0, .hasNextPage = false};

    struct imgToDownload {
        std::string downloadUrl;
        int index;
    };

    std::vector<imgToDownload> imgsToDownload;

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

                imgsToDownload.push_back({
                    .downloadUrl = item["artwork"].value("150x150", ""),
                    .index = i
                });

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

    std::vector<std::future<void>> futures;
    futures.reserve(tracks.size());

    for (size_t x = 0; x < tracks.size(); ++x) {
        futures.push_back(std::async(std::launch::async, [&, x]() {
            cpr::Session session;
            session.SetTimeout(cpr::Timeout{2000});
            session.SetConnectTimeout(cpr::ConnectTimeout{1000});

            if (!programEnd->load() && !imgsToDownload[x].downloadUrl.empty()) {

                session.SetUrl(imgsToDownload[x].downloadUrl);

                tracks[x].imageResult = Download::TempImage{session, 64, programEnd}.get();
            }
        }));
    }

    for (auto& f : futures) {
        f.get();
    }

    response.tracks = std::move(tracks);

    response.page = queryOffset;

    const auto end_time = std::chrono::steady_clock::now();
    std::cout << "Finnished processing -> " << response.tracks.size() << " tracks in  -> " << std::chrono::duration_cast<std::chrono::milliseconds>(end_time - start_time).count() << "ms\n";

    return response;
}

std::vector<TempTrack>& Discover::DiscoverManager::getTempTracks() {
    return tempTracks;
}

bool Discover::DiscoverManager::executeTask(cpr::Session &discoverSession, const int queryOffset, const std::atomic<bool>* programEnd) { // execute a task and send responding event

    if (programEnd->load()) {
        return false;
    }

    std::chrono::time_point<std::chrono::steady_clock> start_time = std::chrono::steady_clock::now();

    cpr::Response response = discoverSession.Get();

    const auto end_time = std::chrono::steady_clock::now();
    std::cout << "Finnished getting -> " << TRACK_RETURN_LIMIT << " tracks in  -> " << std::chrono::duration_cast<std::chrono::milliseconds>(end_time - start_time).count() << "ms\n";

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

    cpr::Header headers{{"Accept", "application/json"}};

    cpr::Session discoverSession;

    if (!userApiKey.empty()) {
        headers["x-api-key"] = userApiKey;
    }
    discoverSession.SetHeader(headers);

    searchEvent_Discover.onEvent([this, &discoverSession, programEnd](const SearchData& searchData) {
        if (!userApiUrl.empty() && !programEnd->load()) {
            if (!searchData.search.empty()) {
                const cpr::Parameters parameters{
                    {"app_name", "OpenPlayer"},
                    {"query", searchData.search},
                    {"only_downloadable", "true"},
                    {"limit", std::to_string(TRACK_RETURN_LIMIT + 1)},
                    {"offset", std::to_string(searchData.offset * TRACK_RETURN_LIMIT)},
                };

                discoverSession.SetUrl(cpr::Url{userApiUrl + "/tracks/search"});
                discoverSession.SetParameters(parameters);

                if (!executeTask(discoverSession, searchData.offset, programEnd)) {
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
