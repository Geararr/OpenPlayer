#include "utils.hpp"

#include <random>
#include <unordered_map>
#include <filesystem>
#include <slint.h>
#include <malloc.h>

#include <cstring>
#include <cpr/api.h>
#include <cpr/response.h>

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_RESIZE_IMPLEMENTATION
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image.h"
#include "stb_image_resize2.h"
#include "stb_image_write.h"

#include <turbojpeg.h>

// -----------------------------------------------------------------

void SoundData::setCacheManager(CacheManager *cacheManager) {
    cacheManager_ = cacheManager;
}
void SoundData::setConfigManager(ConfigManager *configManager) {
    configManager_ = configManager;
}

bool SoundData::LruImageCache::get(const std::string& key, slint::Image& outImage) {
    const auto it = map_.find(key);
    if (it == map_.end()) return false;

    items_.splice(items_.begin(), items_, it->second);
    outImage = it->second->image;
    return true;
}
slint::Image SoundData::LruImageCache::put(const std::string& key, slint::Image image) {
    const auto size = image.size();
    const size_t entryBytes = static_cast<size_t>(size.width) * size.height * sizeof(slint::Rgba8Pixel);

    if (const auto it = map_.find(key); it != map_.end()) {
        currentBytes_ -= it->second->bytes;
        items_.erase(it->second);
        map_.erase(it);
    }

    while (!items_.empty() && currentBytes_ + entryBytes > maxBytes_) {
        const auto& last = items_.back();
        currentBytes_ -= last.bytes;
        map_.erase(last.key);
        items_.pop_back();
    }

    items_.push_front(Entry{.key = key, .image = std::move(image), .bytes = entryBytes});
    map_[key] = items_.begin();
    currentBytes_ += entryBytes;

    return items_.front().image;
}

bool SoundData::LruByteCache::get(const std::string& key, TagLib::ByteVector& outBytes) {
    const auto it = map_.find(key);
    if (it == map_.end()) return false;

    items_.splice(items_.begin(), items_, it->second);
    outBytes = it->second->byteVector;
    return true;
}
TagLib::ByteVector SoundData::LruByteCache::put(const std::string& key, TagLib::ByteVector& inBytes) {
    const size_t entryBytes = inBytes.size();

    if (const auto it = map_.find(key); it != map_.end()) {
        currentBytes_ -= it->second->bytes;
        items_.erase(it->second);
        map_.erase(it);
    }

    while (!items_.empty() && currentBytes_ + entryBytes > maxBytes_) {
        const auto& last = items_.back();
        currentBytes_ -= last.bytes;
        map_.erase(last.key);
        items_.pop_back();
    }

    items_.push_front(Entry{
        .key = key,
        .byteVector = inBytes,
        .bytes = entryBytes
    });

    map_[key] = items_.begin();
    currentBytes_ += entryBytes;

    return items_.front().byteVector;
}

bool DecodeImageToRGBA(const uint8_t* data, size_t size, std::vector<uint8_t>& outRgba, int& outWidth, int& outHeight) {
    if (size >= 2 && data[0] == 0xFF && data[1] == 0xD8) {
        tjhandle handle = tjInitDecompress();
        if (!handle) return false;

        int subsamp = 0, colorspace = 0;
        if (tjDecompressHeader3(handle, data, static_cast<unsigned long>(size), &outWidth, &outHeight, &subsamp, &colorspace) != 0) {
            tjDestroy(handle);
            return false;
        }

        outRgba.resize(static_cast<size_t>(outWidth) * outHeight * 4);
        int status = tjDecompress2(
            handle,
            data,
            static_cast<unsigned long>(size),
            outRgba.data(),
            outWidth,
            outWidth * 4,
            outHeight,
            TJPF_RGBA,
            TJFLAG_FASTDCT
        );

        tjDestroy(handle);
        return status == 0;
    }

    int channels = 0;
    uint8_t* pixels = stbi_load_from_memory(data, static_cast<int>(size), &outWidth, &outHeight, &channels, 4);
    if (!pixels) return false;

    outRgba.assign(pixels, pixels + (static_cast<size_t>(outWidth) * outHeight * 4));
    stbi_image_free(pixels);
    return true;
}

static void fillRgbaNoise(void* dest, size_t pixelCount) {
    static thread_local std::minstd_rand gen{std::random_device{}()};
    auto* pixels = static_cast<uint32_t*>(dest);

    for (size_t i = 0; i < pixelCount; ++i) {
        const uint32_t r = gen();

        const uint32_t red   = (((r >> 23) & 0xFF) * 100 >> 8) + 1;
        const uint32_t green = (((r >> 15) & 0xFF) * 100 >> 8) + 1;
        const uint32_t blue  = (((r >> 7)  & 0xFF) * 100 >> 8) + 1;

        pixels[i] = (255u << 24) | (blue << 16) | (green << 8) | red;
    }
}

slint::Image CreateNoiseImage(const uint32_t width = 128, const uint32_t height = 128) {
    static SoundData::LruImageCache noiseCache(2 * 1024 * 1024);
    const std::string fullKey = std::string{"baseNoiseImg"} + '_' + std::to_string(width) + 'x' + std::to_string(height);

    slint::Image noiseImage;
    if (noiseCache.get(fullKey, noiseImage)) {
        return noiseImage;
    }

    slint::SharedPixelBuffer<slint::Rgba8Pixel> pixelBuffer(width, height);
    fillRgbaNoise(pixelBuffer.begin(), static_cast<size_t>(width) * height);

    return noiseCache.put(fullKey, slint::Image(pixelBuffer));
}
TagLib::ByteVector CreateNoiseBytes(const uint32_t width = 128, const uint32_t height = 128) {
    static SoundData::LruByteCache noiseBytesCache(2 * 1024 * 1024);
    const std::string fullKey = std::string{"baseNoiseImg"} + '_' + std::to_string(width) + 'x' + std::to_string(height);

    TagLib::ByteVector noiseBytes;
    if (noiseBytesCache.get(fullKey, noiseBytes)) {
        return noiseBytes;
    }

    const auto pixelCount = static_cast<size_t>(width) * height;
    noiseBytes.resize(static_cast<unsigned int>(pixelCount * 4));
    fillRgbaNoise(noiseBytes.data(), pixelCount);

    return noiseBytesCache.put(fullKey, noiseBytes);
}

TagLib::ByteVector getID3v2Image(const TagLib::ID3v2::Tag* tag) {
    if (!tag) return {};
    auto frames = tag->frameListMap()["APIC"];
    if (frames.isEmpty()) return {};

    auto* picFrame = dynamic_cast<TagLib::ID3v2::AttachedPictureFrame*>(frames.front());
    return picFrame ? picFrame->picture() : TagLib::ByteVector();
}

std::vector<uint8_t> SoundData::GetAudioCoverBytes(const std::string& assetKey,  const std::filesystem::path& filePath) {
    if (filePath.empty()) return {};

    const TagLib::FileRef f(filePath.c_str());
    if (f.isNull() || !f.file() || !f.file()->isValid()) {
        return {};
    }

    TagLib::ByteVector rawCover;
    TagLib::File* filePtr = f.file();

    std::string ext = filePath.extension().string();
    std::ranges::transform(ext, ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    if (ext == ".mp3") {
        if (auto* mp3File = dynamic_cast<TagLib::MPEG::File*>(filePtr)) {
            rawCover = getID3v2Image(mp3File->ID3v2Tag());
        }
    }
    else if (ext == ".wav") {
        if (const auto* wavFile = dynamic_cast<TagLib::RIFF::WAV::File*>(filePtr)) {
            rawCover = getID3v2Image(wavFile->ID3v2Tag());
        }
    }
    else if (ext == ".flac") {
        if (auto* flacFile = dynamic_cast<TagLib::FLAC::File*>(filePtr)) {
            if (const auto& picList = flacFile->pictureList(); !picList.isEmpty()) {
                rawCover = picList.front()->data();
            }
            if (rawCover.isEmpty()) {
                rawCover = getID3v2Image(flacFile->ID3v2Tag());
            }
        }
    }
    else if (ext == ".mp4" || ext == ".m4a") {
        if (const auto* mp4File = dynamic_cast<TagLib::MP4::File*>(filePtr)) {
            if (const auto* tag = mp4File->tag()) {
                if (tag->contains("covr")) {
                    const auto coverList = tag->item("covr").toCoverArtList();
                    if (!coverList.isEmpty()) {
                        rawCover = coverList.front().data();
                    }
                }
            }
        }
    }
    if (rawCover.isEmpty()) return {};

    return {
        reinterpret_cast<const uint8_t*>(rawCover.data()),
        reinterpret_cast<const uint8_t*>(rawCover.data()) + rawCover.size()
    };
}

slint::Image CreateSlintImageFromRGBA(const unsigned char* data, const int width, const int height) {
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buffer(width, height);
    std::memcpy(buffer.begin(), data, static_cast<size_t>(width) * height * 4);
    return slint::Image(buffer);
}

slint::Image SoundData::GetImageFromBytes(const std::string& assetKey, const int maxDimension, const std::filesystem::path& filePath)
{
    static LruImageCache imageCache(16 * 1024 * 1024);
    const std::string fullKey = assetKey + '_' + std::to_string(maxDimension);

    slint::Image cachedImg;
    if (imageCache.get(fullKey, cachedImg)) {
        return cachedImg;
    }

    std::error_code ec;
    const auto ftime = std::filesystem::last_write_time(filePath, ec);
    if (ec) {
        return CreateNoiseImage();
    }
    const std::string currentMtime = std::format("{}", ftime);

    std::filesystem::path thumbDir = getDataDir(DataType::Cache) / "cache";
    json entry = cacheManager_->getEntry(assetKey);
    if (!entry.is_object()) {
        entry = json::object();
    }

    if (entry.value("mtime", "") == currentMtime && entry.contains("coverHash")) {
        if (!entry["hasCover"].get<bool>()) {
            return CreateNoiseImage();
        }

        if (entry.contains("coverHash")) {
            const std::string coverHash = entry["coverHash"].get<std::string>();
            const std::string hashKey = coverHash + '_' + std::to_string(maxDimension);

            if (imageCache.get(hashKey, cachedImg)) {
                return imageCache.put(fullKey, cachedImg);
            }

            const std::filesystem::path thumbPath = thumbDir/ (coverHash + '_' + std::to_string(maxDimension) + ".jpg");
            if (std::filesystem::exists(thumbPath)) {
                slint::Image diskImg = slint::Image::load_from_path(
                    slint::SharedString(thumbPath.u8string())
                );
                if (diskImg.size().width > 0) {
                    imageCache.put(hashKey, diskImg);
                    return imageCache.put(fullKey, diskImg);
                }
            }
        }
    }

    const std::vector<uint8_t>& imageBytes = GetAudioCoverBytes(assetKey, filePath);
    if (imageBytes.empty()) {
        entry["hasCover"] = false;
        entry["mtime"] = std::format("{}" ,std::filesystem::last_write_time(filePath));
        entry.erase("coverHash");
        cacheManager_->setEntry(assetKey, entry);
        return CreateNoiseImage();
    }

    const std::string_view byteView(reinterpret_cast<const char*>(imageBytes.data()), imageBytes.size());
    const std::string coverHash = std::to_string(std::hash<std::string_view>{}(byteView));
    const std::string hashKey = coverHash + '_' + std::to_string(maxDimension);
    const std::filesystem::path thumbPath = thumbDir / (coverHash + '_' + std::to_string(maxDimension) + ".jpg");

    if (std::filesystem::exists(thumbPath, ec)) {
        slint::Image diskImg = slint::Image::load_from_path(
            slint::SharedString(thumbPath.u8string())
        );
        if (diskImg.size().width > 0) {
            entry["hasCover"] = true;
            entry["mtime"] = currentMtime;
            entry["coverHash"] = coverHash;
            cacheManager_->setEntry(assetKey, entry);

            imageCache.put(hashKey, diskImg);
            return imageCache.put(fullKey, diskImg);
        }
    }

    std::vector<uint8_t> rgba;
    int srcW = 0, srcH = 0;
    if (!DecodeImageToRGBA(imageBytes.data(), imageBytes.size(), rgba, srcW, srcH) || srcW <= 0 || srcH <= 0) {
        return CreateNoiseImage();
    }

    int dstW = srcW;
    int dstH = srcH;
    if (srcW > maxDimension || srcH > maxDimension) {
        if (srcW >= srcH) {
            dstW = maxDimension;
            dstH = std::max(1, static_cast<int>(std::round(srcH * (static_cast<double>(maxDimension) / srcW))));
        }
        else {
            dstH = maxDimension;
            dstW = std::max(1, static_cast<int>(std::round(srcW * (static_cast<double>(maxDimension) / srcH))));
        }
    }

    slint::SharedPixelBuffer<slint::Rgba8Pixel> pixelBuffer(dstW, dstH);
    if (dstW != srcW || dstH != srcH) {
        stbir_resize_uint8_linear(
            rgba.data(), srcW, srcH, 0,
            reinterpret_cast<uint8_t*>(pixelBuffer.begin()), dstW, dstH, 0,
            STBIR_RGBA
        );
    }
    else {
        std::memcpy(pixelBuffer.begin(), rgba.data(), rgba.size());
    }

    std::filesystem::create_directories(thumbDir, ec);
    const auto u8Path = thumbPath.u8string();
    stbi_write_jpg(
        reinterpret_cast<const char*>(u8Path.c_str()),
        dstW, dstH, 4,
        pixelBuffer.begin(),
        90
    );

    entry["hasCover"] = true;
    entry["mtime"] = currentMtime;
    entry["coverHash"] = coverHash;
    cacheManager_->setEntry(assetKey, entry);

    slint::Image slintImg(pixelBuffer);
    imageCache.put(hashKey, slintImg);
    return imageCache.put(fullKey, slintImg);
}

std::filesystem::path SoundData::getDataDir(const DataType type) { // 0 = config, 1 = cache
#ifdef _WIN32
    if (type != DataType::Music) {
        wchar_t path[MAX_PATH] = { 0 };
        GetModuleFileNameW(nullptr, path, MAX_PATH);
        return std::filesystem::path(path).parent_path();
    }
    else {
        return configManager_->getConfig().value("text/music-directory", "");
    }
#else
    const char* homeDir = std::getenv("HOME");
    if (homeDir) {
        if (type == DataType::Config) { // config
            std::filesystem::path configPath = std::filesystem::path(homeDir) / ".config" / "OpenPlayer_Config";
            std::filesystem::create_directories(configPath);
            return configPath;
        }
        else if (type == DataType::Cache) { // cache
            std::filesystem::path cachePath = std::filesystem::path(homeDir) / ".cache" / "OpenPlayer_Cache";
            std::filesystem::create_directories(cachePath);
            return cachePath;
        }
        else if (type == DataType::Music) { // music
            return configManager_->getConfig().value("text/music-directory", "");
        }
    }

    return std::filesystem::current_path();
#endif
}

// ColorUtils
slint::SharedString colorToHex(const slint::Color color) {
    char hex[10];
    std::snprintf(hex, sizeof(hex), "#%02x%02x%02x%02x", color.red(), color.green(), color.blue(), color.alpha());
    return {hex};
}

slint::Color hexToColor(std::string_view hex) {
    if (!hex.empty() && hex.front() == '#') {
        hex.remove_prefix(1);
    }

    auto parse_byte = [](const std::string_view pair) -> uint8_t {
        unsigned int val = 0;
        for (const char c : pair) {
            val <<= 4;
            if (c >= '0' && c <= '9') val |= static_cast<uint8_t>(c - '0');
            else if (c >= 'a' && c <= 'f') val |= static_cast<uint8_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') val |= static_cast<uint8_t>(c - 'A' + 10);
        }
        return static_cast<uint8_t>(val);
    };

    if (hex.size() == 6) {
        return slint::Color::from_rgb_uint8(
            parse_byte(hex.substr(0, 2)),
            parse_byte(hex.substr(2, 2)),
            parse_byte(hex.substr(4, 2))
        );
    }
    if (hex.size() == 8) {
        return slint::Color::from_argb_uint8(
            parse_byte(hex.substr(6, 2)),
            parse_byte(hex.substr(0, 2)),
            parse_byte(hex.substr(2, 2)),
            parse_byte(hex.substr(4, 2))
        );
    }

    std::cerr << "Invalid color type: " << hex << std::endl;
    return {};
}

// Download --------------------

Download::TempImage::TempImage(const std::string &url, const int maxDimension, const std::atomic<bool>* programEnd) {

    if (!programEnd->load()) {
        if (url.empty()) {
            image_ = CreateNoiseImage();
        }
        else {
            cpr::Response response = cpr::Get(cpr::Url{url}, cpr::Timeout{std::chrono::seconds{5}},
                cpr::ProgressCallback([programEnd](auto...) -> bool {
                    return !programEnd->load();
                })
            );
            if (!programEnd->load()) {
                if (response.status_code != 200) {
                    std::cout << "Failed to get file\n";
                    image_ = CreateNoiseImage();
                }
                else {
                    std::vector<uint8_t> rgba;
                    int srcW = 0, srcH = 0;

                    if (DecodeImageToRGBA(reinterpret_cast<const uint8_t*>(response.text.data()), response.text.size(), rgba, srcW, srcH) && srcW > 0 && srcH > 0) {
                        int dstW = srcW;
                        int dstH = srcH;
                        if (srcW > maxDimension || srcH > maxDimension) {
                            dstW = maxDimension;
                            dstH = std::max(1, static_cast<int>(std::round(srcH * (static_cast<double>(maxDimension) / srcW))));
                        }
                        else {
                            dstH = maxDimension;
                            dstW = std::max(1, static_cast<int>(std::round(srcW * (static_cast<double>(maxDimension) / srcH))));
                        }

                        slint::SharedPixelBuffer<slint::Rgba8Pixel> pixelBuffer(dstW, dstH);
                        if (dstW != srcW || dstH != srcH) {
                            stbir_resize_uint8_linear(
                                rgba.data(), srcW, srcH, 0,
                                reinterpret_cast<uint8_t*>(pixelBuffer.begin()), dstW, dstH, 0,
                                STBIR_RGBA
                            );
                        }
                        else {
                            std::memcpy(pixelBuffer.begin(), rgba.data(), rgba.size());
                        }

                        image_ = slint::Image(pixelBuffer);
                    }
                    else {
                        image_ = CreateNoiseImage();
                    }
                }
            }
        }
    }
}

slint::Image& Download::TempImage::get() {
    return image_;
}

void Download::DownloadSong(const std::string &url, const std::string &playlist, const std::string &songName, const std::vector<std::string> &coverArtUrls, const std::atomic<bool> *programEnd) {
    if (!programEnd->load()) {
        if (url.empty()) {
            return;
        }
        downloadTrackEvent.fireEvent("", 0, uiThreadId); // started download

        std::filesystem::path soundPath = SoundData::getDataDir(DataType::Music) / playlist / (songName + ".mp3");

        std::ofstream outFile(soundPath, std::ios::binary);
        const cpr::Response response = cpr::Download(
            outFile,
            cpr::Url{url},
            cpr::ConnectTimeout{std::chrono::seconds{5}},
            cpr::ProgressCallback([programEnd](auto...) -> bool {
                return !programEnd->load();
            })
        );
        if (programEnd->load()) {
            outFile.close();
            return;
        }

        outFile.close();

        if (programEnd->load() || response.status_code != 200) {
            std::error_code ec;
            std::filesystem::remove(soundPath, ec);
            if (!programEnd->load()) {
                std::cerr << "Failed to download song! -> " << response.status_code << '\n';
            }
            return;
        }

        if (!coverArtUrls[0].empty() || !coverArtUrls[1].empty()) {
            const cpr::Response imgResponse = cpr::Get(
                cpr::Url{coverArtUrls[0].empty() ? coverArtUrls[1] : coverArtUrls[0]},
                cpr::Header{{"Accept", "image/jpeg, image/png"}},
                cpr::ConnectTimeout{std::chrono::seconds{5}}
            );

            if (imgResponse.status_code == 200 && !imgResponse.text.empty()) {

                std::string mimeType;
                if (auto it = imgResponse.header.find("content-type"); it != imgResponse.header.end()) {
                    mimeType = it->second;
                }

                if (auto semicolon = mimeType.find(';'); semicolon != std::string::npos) {
                    mimeType = mimeType.substr(0, semicolon);
                }

                if (mimeType == "image/jpeg" || mimeType == "image/png") {
                    TagLib::ByteVector imgBytes(imgResponse.text.data(), static_cast<unsigned int>(imgResponse.text.size()));

                    TagLib::MPEG::File soundFile(soundPath.string().c_str());
                    if (soundFile.isValid()) {
                        TagLib::ID3v2::Tag* tag = soundFile.ID3v2Tag(true);
                        tag->removeFrames("APIC");

                        auto* frame = new TagLib::ID3v2::AttachedPictureFrame();
                        frame->setMimeType(mimeType);
                        frame->setType(TagLib::ID3v2::AttachedPictureFrame::FrontCover);
                        frame->setDescription("Front Cover");
                        frame->setPicture(imgBytes);

                        tag->addFrame(frame);
                        soundFile.save();
                    }

                    std::cout << "Image type is jpeg or png\n";
                }
            }
        }

        downloadTrackEvent.fireEvent("", 1, uiThreadId); // finished download
    }
}