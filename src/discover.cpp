#include "discover.hpp"

void Discover::DiscoverManager::setManagers(ConfigManager *configManager, EventManager* eventManager) {
    configManager_ = configManager;
    eventManager_ = eventManager;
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

void Discover::DiscoverManager::addTask(const Event event) {
    std::lock_guard<std::mutex> lock(mtx);

    currentTasks.push(event);
    cv.notify_one();
}
Event Discover::DiscoverManager::getTask() {
    auto token = std::unique_lock<std::mutex>(mtx);

    cv.wait(token, [this] { return !currentTasks.empty(); });

    const Event event = currentTasks.front();
    currentTasks.pop();
    return event;
}

ResponseData Discover::DiscoverManager::getTracks(const json& trackData, const int queryOffset) {

    ResponseData response;

    std::vector<AudioTrack> tracks;
    tracks.reserve(trackData.size());

    if (trackData.size() > TRACK_RETURN_LIMIT) {
        response.hasNextPage = true;
    }
    else {
        response.hasNextPage = false;
    }

    for (const auto& item : trackData) {
        if (item.value("is_streamable", false) && item.contains("artwork") && item["artwork"].is_object()) {
            AudioTrack track;

            track.id = item.value("id", "");
            track.name = item.value("title", "");
            track.duration = item.value("duration", 0);
            track.downloadUrl = userApiUrl + "/tracks/" + track.id + "/stream";
            track.imageResultUrl = item["artwork"].value("150x150", "");
            track.imageUrl = item["artwork"].value("480x480", "");

            tracks.push_back(track);
        }
    }

    if (tracks.size() > TRACK_RETURN_LIMIT) {
        tracks.erase(std::next(tracks.begin(), TRACK_RETURN_LIMIT), tracks.end());
    }

    response.tracks = std::move(tracks);
    response.page = queryOffset;

    return response;
}
std::vector<std::string> Discover::DiscoverManager::getSuggestions(const json& suggestedTracks) {
    std::vector<std::string> suggestions;
    suggestions.reserve(suggestedTracks.size());

    for (const auto& track : suggestedTracks) {
        if (track.is_object() && track.contains("title") && track["title"].is_string()) {
            suggestions.push_back(track["title"].get<std::string>());
        }
    }

    return suggestions;
}

bool Discover::DiscoverManager::executeTask(const cpr::Url& requestUrl, const bool isSuggestion, const int queryOffset) { // execute a task and send responding event

    cpr::Header headers{{"Accept", "application/json"}};

    if (!userApiKey.empty()) {
        headers["x-api-key"] = userApiKey;
    }
    cpr::Response response = cpr::Get(requestUrl, headers);

    if (response.status_code != 200) {
        std::cerr << "HTTP Error -> " << response.status_code << " (" << response.error.message << ")\n";
        return false;
    }

    try {
        auto data = nlohmann::json::parse(response.text);
        if (data.contains("data")) {
            const auto& requestData = data["data"];

            if (isSuggestion && requestData.is_object() && requestData.contains("tracks") && requestData["tracks"].is_array()) {
                eventManager_->fireEvent({
                    .eventData = getSuggestions(requestData["tracks"]),
                    .eventTarget = UiTarget,
                    .eventId = GetSuggestions
                });
                return true;
            }
            else if (!isSuggestion && requestData.is_array()) {
                eventManager_->fireEvent({
                    .eventData = getTracks(requestData, queryOffset),
                    .eventTarget = UiTarget,
                    .eventId = Search
                });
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

void Discover::DiscoverManager::discoverThreadUpdate(const std::atomic<bool>* programEnd) {
    // runs when an event needs to be executed

    if (!userApiUrl.empty()) {
        const Event task = getTask(); // wait for task
        cpr::Url requestUrl = userApiUrl;

        switch (task.eventId) {
            case Search: {
                if (std::holds_alternative<SearchData>(task.eventData)) {
                    const auto& query = std::get<SearchData>(task.eventData);
                    if (!query.search.empty()) {
                        const auto encodedSearch = static_cast<std::string>(
                            cpr::util::urlEncode(query.search)
                        );

                        requestUrl = userApiUrl + "/tracks/search?query=" + encodedSearch + "&limit=" + std::to_string(TRACK_RETURN_LIMIT + 1) + "&offset=" + std::to_string(query.offset * TRACK_RETURN_LIMIT);

                        if (!executeTask(requestUrl, false, query.offset)) {
                            eventManager_->fireEvent({
                                .eventData = 0,
                                .eventTarget = UiTarget,
                                .eventId = Search
                            });
                        }
                    }
                }
            } break;

            case GetSuggestions: {
                if (std::holds_alternative<std::string>(task.eventData)) {
                    if (std::get<std::string>(task.eventData).length() >= 2) {
                        const auto encodedText = static_cast<std::string>(
                            cpr::util::urlEncode(std::get<std::string>(task.eventData))
                        );

                        requestUrl = userApiUrl + "/search/autocomplete?query=" + encodedText + "&limit=5&kind=tracks";

                        if (!executeTask(requestUrl, true, 0)) {
                            eventManager_->fireEvent({
                                .eventData = 0,
                                .eventTarget = UiTarget,
                                .eventId = GetSuggestions
                            });
                        }
                    }
                    else {
                        eventManager_->fireEvent({
                            .eventData = 0,
                            .eventTarget = UiTarget,
                            .eventId = GetSuggestions
                        });
                    }
                }
            } break;
        }
    }
}

void Discover::DiscoverManager::END() {
    const Event endEvent{ .eventData = std::string{"die"}, .eventTarget = 0, .eventId = 0 };

    addTask(endEvent);
}
