#include "uiManager.hpp"
#include "IconsProto.h"

#include <slint.h>
#include <iostream>
#include <cstdio>

#include <thread>
#include <atomic>
#include <chrono>

void UiManager::applyTheme() {
    const auto& config = this->configManager->getConfig();
    const auto& theme = ui->global<Theme>();

    theme.set_background_main(hexToColor(config.value("color/background-main", "#20202b")));
    theme.set_background_panel(hexToColor(config.value("color/background-panel", "#11111bcc")));
    theme.set_border_sublte(hexToColor(config.value("color/border-color", "#9ab8ff")));
    theme.set_text_primary(hexToColor(config.value("color/text-primary", "#d7d7f7")));
    theme.set_button_normal(hexToColor(config.value("color/button-normal", "#24292C")));
}

void UiManager::reloadConfig() {
    const auto& config = this->configManager->getConfig();
    std::vector<ConfigProperty> properties;
    properties.reserve(config.size());

    for (const auto& [key, val] : config.items()) {
        std::string val_str = val.is_string() ? val.get<std::string>() : val.dump();

        const bool pType = key.starts_with("color/"); // 0 = color, 1 = text
        std::string displayName;
        const size_t pos = key.find('/');
        displayName = key.substr(pos + 1, key.length());

        properties.push_back(ConfigProperty{
            .display_name = slint::SharedString(displayName),
            .name = slint::SharedString(key),
            .value = slint::SharedString(val_str),
            .color_wheel = pType
        });
    }

    std::ranges::stable_partition(properties, [](const ConfigProperty& property) {
        return property.color_wheel;
    });

    ui->set_config_properties(
        std::make_shared<slint::VectorModel<ConfigProperty>>(std::move(properties))
    );

    applyTheme();
}
void UiManager::reloadPlaylists(SoundManager* soundManager) {
    const auto playlist_model = std::make_shared<slint::VectorModel<slint::SharedString>>();
    for (const auto& playlist : soundManager->getPlaylists()) {
        playlist_model->push_back(static_cast<slint::SharedString>(playlist.filename().string()));
    }

    ui->set_playlists(playlist_model);
}

UiManager::UiManager(SoundManager* soundManager, ConfigManager* configManager, Discover::DiscoverManager* discoverManager) : ui(OpenPlayerUI::create()) {

    // CONFIG SETUP
    this->configManager = configManager;
    this->configManager->loadConfig();
    this->discoverManager = discoverManager;

    reloadConfig();

    // Api setup
    discoverManager->createUserApiUrl();

    // SONGS SETUP
    ui->set_current_sound("No song selected...");
    ui->set_current_image(slint::Image{});
    ui->set_toggle_button(ICON_PLAY);

    ui->set_is_playing(false);

    reloadPlaylists(soundManager);
}

void UiManager::search(const slint::ComponentWeakHandle<OpenPlayerUI>& ui_weak, const slint::SharedString& text, const int type) {
    if (!text.empty()) {

        page = type == 0 ? 0 : (type == 1 ? page + 1 : page - 1); // search, next, previous

        if (const auto ui_strong = ui_weak.lock()) {
            const auto& ui = *ui_strong;

            ui->set_is_searching(true);
            const auto foundTracks = std::make_shared<slint::VectorModel<DiscoverSongStruct>>();
            ui->set_found_songs(foundTracks);
            const auto suggestions = std::make_shared<slint::VectorModel<slint::SharedString>>();
            ui->set_suggestions(suggestions);

            ui->set_page(page);
            ui->set_has_next_page(false);
        }

        searchEvent_Discover.fireEvent({
            .search = static_cast<std::string>(text),
            .offset = page
        }, webThreadId);
    }
}

void UiManager::setupUiEvents(SoundManager* soundManager) {

    auto ui_weak = slint::ComponentWeakHandle(ui);

    ui->on_toggle_music([soundManager, ui_weak]() {
        if (const auto ui_strong = ui_weak.lock()) {

            const auto& ui = *ui_strong;

            if (soundManager->getPlayingStatus()) { // playing
                toggleSoundEvent.fireEvent(PauseSound, soundThreadId);
                ui->set_toggle_button(ICON_PLAY);
                ui->set_is_playing(false);
            }
            else { // paused
                toggleSoundEvent.fireEvent(PlaySound_OP, soundThreadId);
                ui->set_toggle_button(ICON_PAUSE);
                ui->set_is_playing(true);
            }
        }
    });

    ui->on_playlist_set([ui_weak](const int index) {
        reloadPlaylistEvent.fireEvent(index, soundThreadId);
    });

    ui->on_song_set([ui_weak](const int index) {
        soundSetEvent.fireEvent(SelectSound, index, soundThreadId);
    });

    ui->on_next_song([ui_weak]() {
        soundSetEvent.fireEvent(NextSound, 0, soundThreadId);
    });
    ui->on_previous_song([ui_weak]() {
        soundSetEvent.fireEvent(PreviousSound, 0, soundThreadId);
    });

    // Volume
    ui->on_volume_changed([ui_weak](const float volume) {
        volumeEvent.fireEvent(volume, soundThreadId);
    });

    // CONFIG STUFF
    ui->on_config_changed([this](const slint::SharedString& name, const slint::SharedString& value) {

        json configCopy = this->configManager->copyConfig();
        configCopy[std::string(name)] = std::string(value);
        this->configManager->writeConfig(configCopy);

        this->discoverManager->createUserApiUrl();

        const auto propertiesModel = ui->get_config_properties();

        applyTheme();

        for (size_t i = 0; i < propertiesModel->row_count(); ++i) {
            if (auto row = propertiesModel->row_data(i); row && row->name == name) {
                row->value = value;
                propertiesModel->set_row_data(i, *row);
                break;
            }
        }
    });
    ui->on_reset_theme([this]() {
        this->configManager->resetConfig();

        const auto propertiesModel = ui->get_config_properties();

        reloadConfig();
    });
    ui->on_save_theme([this]() {
        this->configManager->saveConfig();
    });
    ui->on_reload([this, soundManager]() {
        reloadPlaylists(soundManager);
    });

    // ColorUtils
    ui->global<ColorUtils>().on_to_hex(colorToHex);
    ui->global<ColorUtils>().on_from_hex(hexToColor);

    // DISCOVER TAB
    ui->on_text_submitted([this, ui_weak](const slint::SharedString& text) {
        search(ui_weak, text, 0);
    });
    ui->on_next_page([this, ui_weak](const slint::SharedString& text) {
        search(ui_weak, text, 1);
    });
    ui->on_previous_page([this, ui_weak](const slint::SharedString& text) {
        search(ui_weak, text, 2);
    });

    ui->on_download_song([this, ui_weak](const slint::SharedString& trackId, const int playlistIndex) {
        downloadTrackEvent.fireEvent(static_cast<std::string>(trackId), playlistIndex);
    });
}

slint::ComponentWeakHandle<OpenPlayerUI> UiManager::getWeakHandle() {
    return slint::ComponentWeakHandle<OpenPlayerUI>(ui);
}

void UiManager::setupEvents(SoundManager* soundManager) {

    auto ui_weak = getWeakHandle();

    reloadPlaylistEvent.onEvent([ui_weak, soundManager](const int index) {
       struct TrackSnapshot {
           std::string name;
           slint::Image image;
       };

        std::vector<TrackSnapshot> tracks;
        const size_t count = soundManager->getPlaylistSize();
        tracks.reserve(count);

        for (int i = 0; i < count; ++i) {
            if (auto* s = soundManager->getSound(i)) {
                int imageType = 0;
                if (i == 0) imageType = 1;
                tracks.push_back({ .name = s->getSoundName(), .image = s->getCoverImage(imageType)});
            }
        }

        if (tracks.empty()) {
            std::cout << "Checked playlist as empty.\n";

            slint::invoke_from_event_loop([ui_weak]() {
                if (const auto ui_strong_opt = ui_weak.lock()) {
                    const auto& ui_strong = *ui_strong_opt;

                    ui_strong->set_current_sound("Playlist empty...");
                    ui_strong->set_current_image(slint::Image{});
                    ui_strong->set_toggle_button(ICON_PLAY);
                    ui_strong->set_is_playing(false);

                    ui_strong->set_pendingSongs(std::make_shared<slint::VectorModel<PendingSong>>());

                    ui_strong->set_current_time_text(slint::SharedString("0:00"));
                    ui_strong->set_total_time_text(slint::SharedString("0:00"));
                }
            });
        }
        else {
            const auto durationStr = soundManager->getSoundDurationString();

            slint::invoke_from_event_loop([ui_weak, tracks = std::move(tracks), durationStr]() {
                if (const auto ui_strong_opt = ui_weak.lock()) {
                    const auto& ui_strong = *ui_strong_opt;

                    // load current/first song in playlist
                    ui_strong->set_current_sound(slint::SharedString(tracks[0].name));
                    ui_strong->set_current_image(tracks[0].image);
                    ui_strong->set_toggle_button(ICON_PLAY);
                    ui_strong->set_is_playing(false);

                    // load all other songs (if any)
                    const auto pendingSongs = std::make_shared<slint::VectorModel<PendingSong>>();
                    for (const auto&[name, image] : tracks) {
                        pendingSongs->push_back(PendingSong{
                            .image = image,
                            .title = static_cast<slint::SharedString>(name)
                        });
                    }
                    ui_strong->set_pendingSongs(pendingSongs);

                    ui_strong->set_current_time_text(slint::SharedString("0:00"));
                    ui_strong->set_total_time_text(durationStr);
                }
            });
        }
    });
    soundSetEvent.onEvent([ui_weak, soundManager](const EventAction event, const int index) {
        switch (event) {
            case SelectSound: {
                auto *selectedSound = soundManager->getSound(index);
                if (selectedSound == nullptr) {
                    std::cerr << "Selected sound -> invalid index " << index << '\n';
                    break;
                }

                const std::string soundName = selectedSound->getSoundName();
                const slint::Image soundImage = selectedSound->getCoverImage(1);
                const auto durationStr = soundManager->getSoundDurationString();


                slint::invoke_from_event_loop([ui_weak, soundName, soundImage, durationStr]() {
                    if (const auto ui_strong_opt = ui_weak.lock()) {
                        const auto& ui_strong = *ui_strong_opt;

                        ui_strong->set_current_sound(slint::SharedString(soundName));
                        ui_strong->set_current_image(soundImage);

                        ui_strong->set_current_time_text(slint::SharedString("0:00"));
                        ui_strong->set_total_time_text(durationStr);
                    }
                });
            } break;

            default: break;
        }
    });
    progressTimerEvent.onEvent([this, ui_weak, soundManager](const EventAction event) {
        switch (event) {
            case StartProgressTimer: {

                slint::invoke_from_event_loop([this, ui_weak, soundManager]() {
                    progressCheckTimer.start(
                        slint::TimerMode::Repeated,
                        std::chrono::milliseconds(200),
                        [ui_weak, soundManager]() {
                            if (const auto ui_strong_opt = ui_weak.lock()) {
                                const auto& ui_strong = *ui_strong_opt;
                                ui_strong->set_current_time_text(soundManager->getSoundProgressString());
                            }
                        }
                    );
                });
            } break;

            case StopProgressTimer: {

                slint::invoke_from_event_loop([this, ui_weak]() {
                    progressCheckTimer.stop();
                });
            } break;

            default: break;
        }
    });
    searchEvent.onEvent([ui_weak](const ResponseData& responseData) {
        if (!responseData.tracks.empty()) {
            struct TrackSnapshot {
                std::string name;
                std::string id;
                slint::Image image;
            };

            std::vector<TrackSnapshot> trackObjs;
            trackObjs.reserve(responseData.tracks.size());

            for (const auto& track : responseData.tracks) {
                trackObjs.push_back({
                    .name = track.name,
                    .id = track.id,
                    .image = track.imageResult
                });
            }

            slint::invoke_from_event_loop([ui_weak, newPage = responseData.page, hasNextPage = responseData.hasNextPage, tracks = std::move(trackObjs)]() {
                if (const auto ui_strong_opt = ui_weak.lock()) {
                    const auto& ui_strong = *ui_strong_opt;

                    // load all song results
                    const auto foundTracks = std::make_shared<slint::VectorModel<DiscoverSongStruct>>();
                    for (const auto&[name, id, image] : tracks) {
                        foundTracks->push_back(DiscoverSongStruct{
                            .name = slint::SharedString(name),
                            .id = slint::SharedString(id),
                            .art = image
                        });
                    }
                    ui_strong->set_found_songs(foundTracks);

                    const auto suggestions = std::make_shared<slint::VectorModel<slint::SharedString>>();
                    ui_strong->set_suggestions(suggestions);

                    ui_strong->set_has_next_page(hasNextPage);
                    ui_strong->set_page(newPage);

                    ui_strong->set_is_searching(false);
                }
            });
        }
        else {
            slint::invoke_from_event_loop([ui_weak]() {
                if (const auto ui_strong_opt = ui_weak.lock()) {
                    const auto& ui_strong = *ui_strong_opt;

                    const auto foundTracks = std::make_shared<slint::VectorModel<DiscoverSongStruct>>();
                    ui_strong->set_found_songs(foundTracks);
                    const auto suggestions = std::make_shared<slint::VectorModel<slint::SharedString>>();
                    ui_strong->set_suggestions(suggestions);

                    ui_strong->set_has_next_page(false);

                    ui_strong->set_is_searching(false);
                }
            });
        }
    });
    downloadTrackEvent.onEvent([ui_weak](const std::string& songName, const int isDone) {
        slint::invoke_from_event_loop([ui_weak, songName, isDone]() {
            if (const auto ui_strong_opt = ui_weak.lock()) {
                const auto& ui_strong = *ui_strong_opt;

                ui_strong->set_is_done_downloading(isDone);
            }
        });
    });

    Events::EventLoop::run();
}

void UiManager::Run() {
    ui->run();
}
