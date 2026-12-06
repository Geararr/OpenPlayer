#pragma once

#include <taglib/fileref.h>
#include <taglib/mpegfile.h>
#include <taglib/wavfile.h>
#include <taglib/flacfile.h>
#include <taglib/mp4file.h>
#include <taglib/id3v2tag.h>
#include <taglib/attachedpictureframe.h>
#include <algorithm>
#include <cctype>

#include <slint.h>

#include <vector>
#include <cstdint>
#include <iostream>

#include "jsonManager.hpp"

#include <filesystem>

#include <cpr/cpr.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <unistd.h>
#include <climits>
#endif

enum class DataType {
    Cache,
    Config,
    Music
};

namespace SoundData {
    inline CacheManager* cacheManager_;
    inline ConfigManager* configManager_;

    void setCacheManager(CacheManager* cacheManager);
    void setConfigManager(ConfigManager* configManager);

    class LruImageCache {
    private:
        struct Entry {
            std::string key;
            slint::Image image;
            size_t bytes;
        };

        size_t maxBytes_;
        size_t currentBytes_ = 0;
        std::list<Entry> items_;
        std::unordered_map<std::string, std::list<Entry>::iterator> map_;

    public:
        explicit LruImageCache(const size_t maxBytes) : maxBytes_(maxBytes) {}

        bool get(const std::string& key, slint::Image& outImage);
        slint::Image put(const std::string& key, slint::Image image);
    };

    class LruByteCache {
    private:
        struct Entry {
            std::string key;
            TagLib::ByteVector byteVector;
            size_t bytes;
        };

        size_t maxBytes_;
        size_t currentBytes_ = 0;
        std::list<Entry> items_;
        std::unordered_map<std::string, std::list<Entry>::iterator> map_;

    public:
        explicit LruByteCache(const size_t maxBytes) : maxBytes_(maxBytes) {}

        bool get(const std::string& key, TagLib::ByteVector& outBytes);
        TagLib::ByteVector put(const std::string& key, TagLib::ByteVector& inBytes);
    };

    std::vector<uint8_t> GetAudioCoverBytes(const std::string& assetKey, const std::filesystem::path& filePath);
    slint::Image GetImageFromBytes(const std::string& assetKey, int maxDimension, const std::filesystem::path& filePath);
    std::filesystem::path getDataDir(DataType type);
}

namespace Download {

    class TempImage {
    public:
        TempImage(cpr::Session &discoverSession, int maxDimension, const std::atomic<bool>* programEnd);
        slint::Image& get();

    private:
        slint::Image image_;
    };

    void DownloadSong(const std::string& url, const std::string& playlist, const std::string& songName, const std::vector<std::string>& coverArtUrls, const std::atomic<bool>* programEnd);
}

slint::SharedString colorToHex(slint::Color color);
slint::Color hexToColor(std::string_view hex);