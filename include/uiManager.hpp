#pragma once

#include "app_window.h"
#include <slint/slint.h>

#include "jsonManager.hpp"
#include "discover.hpp"

#include "soundManager.hpp"
#include "eventManager.hpp"
#include "EVENTS.h"

class UiManager {
    private:
        slint::ComponentHandle<OpenPlayerUI> ui;
        slint::Timer progressCheckTimer;

        ConfigManager* configManager;
        Discover::DiscoverManager* discoverManager;

        int page = 0; // start with first for discover

    public:
        void applyTheme();

        UiManager(SoundManager* soundManager, ConfigManager* configManager, Discover::DiscoverManager* discoverManager); // setup ui
        slint::ComponentWeakHandle<OpenPlayerUI> getWeakHandle();

        void search(const slint::ComponentWeakHandle<OpenPlayerUI>& ui_weak, const slint::SharedString& text, int type, EventManager* eventManager);

        void setupEvents(EventManager* eventManager, SoundManager* soundManager);
        void reloadConfig();

        void reloadPlaylists(SoundManager *soundManager);

        void pollEvents(Event event, EventManager* eventManager, SoundManager* soundManager);
        void Run();
};