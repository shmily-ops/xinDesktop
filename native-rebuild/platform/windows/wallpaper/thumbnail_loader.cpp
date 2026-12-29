#include "platform/windows/wallpaper/thumbnail_loader.h"
#include "core/wallpaper/catalog.h"

#include <bcrypt.h>
#include <shobjidl.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <utility>
#include <vector>

namespace lume::platform::windows::wallpaper {
namespace {
using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

constexpr unsigned MaxWorkers = 6;
constexpr std::size_t CardPixels = 12u * 1024u * 1024u / sizeof(std::uint32_t);
constexpr std::size_t MaxCardPixels = 1024u * 640u;
constexpr std::size_t PreviewPixels = 1440u * 900u;
constexpr std::size_t OriginalPixels = 3840u * 2160u;

using Bytes = std::vector<unsigned char>;
// Different display sizes share a single source read, not a cropped bitmap.
// Only pending or decoding jobs retain these compressed bytes.
struct CoverRead {
    explicit CoverRead(std::string source) : url(std::move(source)) {}
    std::string url;
    std::once_flag once;
    std::atomic<bool> cancelled{false};
    Bytes bytes;
};

struct Request {
    std::string source;
    int width, height;
    bool preview;
    std::string cacheDirectory;
    ThumbnailLoader::Original openOriginal{};
    bool Matches(const std::string& path, int w, int h, bool large) const {
        return width == w && height == h && preview == large && source == path;
    }
};

struct Job {
    explicit Job(const Request& input) : request(input) {}
    Request request;
    int width = 0, height = 0;
    std::size_t pixelLimit = 0;
    std::atomic<bool> cancelled{false};
    bool visible = true, started = false, done = false;
    unsigned tabs = 0;
    std::shared_ptr<CoverRead> cover;
    std::shared_ptr<const StaticImage> image;
};

using Digest = std::array<unsigned char, 32>;
// Partition the 64 MiB compressed cache into 32 buckets. A new cover only
// needs to inspect its own bucket, with no startup scan or resident index.
constexpr std::uintmax_t BucketBytes = 2u * 1024u * 1024u;
constexpr auto CacheLifetime = std::chrono::hours(30 * 24);

bool Sha256(const void* data, std::size_t size, Digest& hash) {
    return BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, static_cast<PUCHAR>(const_cast<void*>(data)),
        static_cast<ULONG>(size), hash.data(), static_cast<ULONG>(hash.size())) >= 0;
}

fs::path CoverFile(const std::string& root, const std::string& url) noexcept {
    try {
        if (root.empty() || root.find('\0') != std::string::npos) return {};
        const auto directory = fs::u8path(root);
        Digest hash{};
        if (!directory.is_absolute() || !Sha256(url.data(), url.size(), hash)) return {};
        constexpr char hex[] = "0123456789abcdef";
        std::string name;
        for (const auto byte : hash) {
            name += hex[byte >> 4];
            name += hex[byte & 15];
        }
        return directory / std::to_string(hash.front() % 32) / (name + ".cover");
    } catch (...) { return {}; }
}

Bytes ReadCover(const fs::path& file) noexcept {
    try {
        std::error_code ec;
        const auto modified = fs::last_write_time(file, ec);
        const auto now = fs::file_time_type::clock::now();
        if (ec || modified > now || now - modified >= CacheLifetime) return {};
        std::ifstream input(file, std::ios::binary | std::ios::ate);
        const auto size = static_cast<std::streamoff>(input.tellg());
        Digest stored{}, actual{};
        if (size <= static_cast<std::streamoff>(stored.size()) ||
            size > static_cast<std::streamoff>(BucketBytes)) return {};
        Bytes data(static_cast<std::size_t>(size) - stored.size());
        input.seekg(0);
        if (!input.read(reinterpret_cast<char*>(stored.data()), stored.size()) ||
            !input.read(reinterpret_cast<char*>(data.data()), data.size()) ||
            !Sha256(data.data(), data.size(), actual) || actual != stored) return {};
        return data;
    } catch (...) { return {}; }
}

StaticImageSource ByteSource(const Bytes& bytes) {
    StaticImageSource data;
    data.bytes = bytes.size();
    data.read = [&bytes](std::uint64_t offset, char* destination, std::size_t length, std::size_t& count) {
        count = 0;
        if (offset > bytes.size()) return false;
        count = std::min(length, bytes.size() - static_cast<std::size_t>(offset));
        if (count) std::memcpy(destination, bytes.data() + offset, count);
        return true;
    };
    return data;
}

bool SourceSize(const std::wstring& path, const StaticImageSource* data, unsigned& width, unsigned& height) {
    struct Apartment {
        HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
    } apartment;
    if (FAILED(apartment.result) && apartment.result != RPC_E_CHANGED_MODE) return false;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IStream> stream;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&factory)))) return false;
    if (data) {
        stream.Attach(OpenMediaStream(*data));
        if (!stream || FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr,
            WICDecodeMetadataCacheOnDemand, &decoder))) return false;
    } else if (FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
        WICDecodeMetadataCacheOnDemand, &decoder))) return false;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&width, &height)) ||
        !width || !height || static_cast<std::uint64_t>(width)*height > 64u*1024u*1024u) return false;
    ComPtr<IWICMetadataQueryReader> metadata;
    if (SUCCEEDED(frame->GetMetadataQueryReader(&metadata))) {
        for (const auto* query : {L"/app1/ifd/{ushort=274}", L"/ifd/{ushort=274}"}) {
            PROPVARIANT value{};
            const auto result = metadata->GetMetadataByName(query, &value);
            unsigned orientation = 0;
            if (SUCCEEDED(result)) {
                if (value.vt == VT_UI2) orientation = value.uiVal;
                else if (value.vt == VT_UI4) orientation = value.ulVal;
            }
            PropVariantClear(&value);
            if (orientation < 1 || orientation > 8) continue;
            if (orientation >= 5) std::swap(width, height);
            break;
        }
    }
    return true;
}

std::pair<int,int> DecodeSize(int width, int height, unsigned sourceWidth, unsigned sourceHeight,
    std::size_t limit) {
    double x = width, y = height;
    if (sourceWidth && sourceHeight) {
        const auto scale = std::min(1.0, std::max(x/sourceWidth, y/sourceHeight));
        x = std::ceil(sourceWidth*scale);
        y = std::ceil(sourceHeight*scale);
    }
    const auto scale = std::min(1.0, std::sqrt(limit/(x*y)));
    int w = std::max(1,static_cast<int>(x*scale)), h = std::max(1,static_cast<int>(y*scale));
    if (static_cast<std::size_t>(w)*h > limit) {
        if (w > h) w = std::max(1,static_cast<int>(limit/h));
        else h = std::max(1,static_cast<int>(limit/w));
    }
    return {w,h};
}

std::pair<int,int> TargetSize(const Request& request) {
    // The local image is decoded to cover the physical viewport, including
    // high DPI. DecodeSize also caps it to the source and the pixel budget.
    if (request.preview && request.openOriginal) return {request.width,request.height};
    const auto scale = std::min({1.0, (request.preview ? 1440.0 : 1024.0)/request.width,
        (request.preview ? 900.0 : 640.0)/request.height});
    return {std::max(1,static_cast<int>(request.width*scale)),
        std::max(1,static_cast<int>(request.height*scale))};
}

std::size_t DesiredPixels(const Job& job) {
    const auto target = TargetSize(job.request);
    const auto image = job.image.get();
    const auto size = DecodeSize(target.first,target.second,image ? image->sourceWidth : 0,
        image ? image->sourceHeight : 0,job.request.preview && job.request.openOriginal ? OriginalPixels :
        job.request.preview ? PreviewPixels : MaxCardPixels);
    return static_cast<std::size_t>(size.first)*size.second;
}

StaticImageLoad DecodeStill(const std::wstring& path, const StaticImageSource* data, const Job& job,
    const std::atomic<bool>& cancelled, StaticImage& image, std::string& error) {
    unsigned sourceWidth = 0, sourceHeight = 0;
    if (!SourceSize(path,data,sourceWidth,sourceHeight)) sourceWidth = sourceHeight = 0;
    const auto size = DecodeSize(job.width,job.height,sourceWidth,sourceHeight,job.pixelLimit);
    return LoadStaticImage(path,data,size.first,size.second,false,&cancelled,image,error);
}

bool DecodeCover(const Bytes& bytes, const Job& job, const std::atomic<bool>& cancelled, StaticImage& image) {
    if (bytes.empty() || cancelled.load()) return false;
    const auto data = ByteSource(bytes);
    std::string error;
    return DecodeStill({},&data,job,cancelled,image,error) == StaticImageLoad::Loaded;
}

bool LoadCover(const Job& job, StaticImage& image) {
    auto& cover = *job.cover;
    if (cover.url.empty()) return false;
    bool decoded = false;
    std::call_once(cover.once, [&] {
        // The first size may leave the viewport while another still needs the
        // transfer. Cancel this read only when the whole URL is off screen.
        const auto file = CoverFile(job.request.cacheDirectory, cover.url);
        if (!file.empty()) {
            cover.bytes = ReadCover(file);
            if (DecodeCover(cover.bytes, job, cover.cancelled, image)) {
                decoded = true;
                return;
            }
        }
        // Official URLs are legacy cache keys, never network requests.
        cover.bytes.clear();
    });
    return decoded || DecodeCover(cover.bytes, job, job.cancelled, image);
}

// Local video and animated imports use the shell's still thumbnail. Do not
// start a media player or create a playback surface for each card.
bool ShellThumbnail(const std::wstring& path, const Job& job, StaticImage& output) {
    struct Apartment {
        HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
    } apartment;
    if (FAILED(apartment.result) && apartment.result != RPC_E_CHANGED_MODE) return false;
    struct Bitmap {
        HBITMAP value = nullptr;
        ~Bitmap() { if (value) DeleteObject(value); }
    } bitmap;
    ComPtr<IShellItemImageFactory> item;
    const auto size = DecodeSize(job.width,job.height,0,0,job.pixelLimit);
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item))) ||
        job.cancelled.load() ||
        FAILED(item->GetImage({size.first, size.second}, SIIGBF_THUMBNAILONLY, &bitmap.value)) ||
        !bitmap.value || job.cancelled.load()) return false;

    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmap> source;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateBitmapFromHBITMAP(bitmap.value, nullptr, WICBitmapIgnoreAlpha, &source)) ||
        FAILED(source->GetSize(&output.sourceWidth, &output.sourceHeight)) ||
        !output.sourceWidth || !output.sourceHeight ||
        output.sourceWidth > static_cast<unsigned>(size.first) ||
        output.sourceHeight > static_cast<unsigned>(size.second)) return false;
    const auto width = output.sourceWidth, height = output.sourceHeight;
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(source.Get(), GUID_WICPixelFormat32bppBGR,
            WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return false;
    output.width = width;
    output.height = height;
    output.canvasWidth = size.first;
    output.canvasHeight = size.second;
    output.pixels.resize(static_cast<std::size_t>(width) * height);
    if (FAILED(converter->CopyPixels(nullptr, width * 4, width * height * 4,
        reinterpret_cast<BYTE*>(output.pixels.data())))) return false;
    for (auto& pixel : output.pixels) pixel |= 0xff000000;
    return true;
}

std::shared_ptr<const StaticImage> Load(const Job& job) {
    if (job.cancelled.load()) return {};
    const auto& source = job.request.source;
    auto image = std::make_shared<StaticImage>();
    if (job.request.openOriginal) {
        const auto stream = job.request.openOriginal();
        std::string error;
        if (!stream.bytes || !stream.read || job.cancelled.load() ||
            DecodeStill({},&stream,job,job.cancelled,*image,error) != StaticImageLoad::Loaded) return {};
    } else if (job.cover) {
        if (!LoadCover(job, *image)) return {};
    } else {
        std::string error;
        const auto path = std::filesystem::u8path(source);
        if (!path.is_absolute() || path.root_name().native().size() != 2 ||
            source.find('\0') != std::string::npos || GetDriveTypeW(path.root_path().c_str()) == DRIVE_REMOTE)
            return {};
        const auto result = DecodeStill(path.native(), nullptr, job, job.cancelled, *image, error);
        if (result != StaticImageLoad::Loaded && (result != StaticImageLoad::Unsupported ||
            job.cancelled.load() || !ShellThumbnail(path.native(), job, *image))) return {};
    }
    return image;
}
} // namespace

// Jobs and owner are protected by the same lock. Workers never hold it during
// shell, HTTP or WIC work and retain no pointer to the window's UI state.
struct ThumbnailLoader::State {
    std::mutex mutex;
    std::string cacheDirectory;
    HWND owner = nullptr;
    UINT readyMessage = 0;
    std::vector<std::shared_ptr<Job>> jobs;
    std::deque<std::shared_ptr<Job>> pending;
    unsigned workers = 0;
    unsigned workerLimit = MaxWorkers;
    unsigned currentTab = 0;

    std::shared_ptr<Job> NewJob(const Request& request) {
        auto job = std::make_shared<Job>(request);
        if (request.openOriginal || request.source.find("://") == std::string::npos) return job;
        auto url = lume::wallpaper::NormalizeOfficialUrl(request.source);
        for (const auto& other : jobs) {
            if (other->cover && !other->cover->cancelled.load() && other->cover->url == url) {
                job->cover = other->cover;
                return job;
            }
        }
        job->cover = std::make_shared<CoverRead>(std::move(url));
        return job;
    }

    static void CALLBACK Run(PTP_CALLBACK_INSTANCE, void* context) {
        std::unique_ptr<std::shared_ptr<State>> holder(static_cast<std::shared_ptr<State>*>(context));
        auto& state = **holder;
        for (;;) {
            std::shared_ptr<Job> job;
            {
                std::lock_guard<std::mutex> lock(state.mutex);
                if (state.pending.empty() || state.workers > state.workerLimit) {
                    --state.workers;
                    return;
                }
                job = state.pending.front();
                state.pending.pop_front();
                job->started = true;
            }
            std::shared_ptr<const StaticImage> image;
            try { image = Load(*job); } catch (...) {}
            std::lock_guard<std::mutex> lock(state.mutex);
            if (job->cancelled.load()) continue;
            job->cover.reset();
            job->image = std::move(image);
            job->done = true;
            if (state.owner) PostMessageW(state.owner, state.readyMessage, 0, 0);
        }
    }
};

ThumbnailLoader::ThumbnailLoader() = default;
ThumbnailLoader::~ThumbnailLoader() { Clear(); }

void ThumbnailLoader::SetCacheDirectory(const std::string& path) {
    if (!state_) state_ = std::make_shared<State>();
    if (state_->cacheDirectory == path) return;
    Clear();
    state_->cacheDirectory = path;
}

void ThumbnailLoader::BeginFrame(HWND owner, UINT readyMessage, View view) {
    if (!state_) state_ = std::make_shared<State>();
    std::lock_guard<std::mutex> lock(state_->mutex);
    state_->owner = owner;
    state_->readyMessage = readyMessage;
    state_->currentTab = view==View::Library ? 1u : view==View::Mine ? 2u : 0u;
    for (const auto& job : state_->jobs) {
        job->tabs &= ~state_->currentTab;
        job->visible = job->tabs || (view==View::Preview && !job->request.preview && job->started);
    }
}

std::shared_ptr<const StaticImage> ThumbnailLoader::Get(const std::string& source, int width, int height,
    bool preview, bool allowLoad) {
    return Lookup(source,width,height,preview,allowLoad,true);
}

std::shared_ptr<const StaticImage> ThumbnailLoader::GetOriginal(const std::string& key, int width, int height,
    const Original& open, bool allowLoad, bool preview) {
    if (!open) return {};
    return Lookup(key,width,height,preview,allowLoad,true,open);
}

std::shared_ptr<const StaticImage> ThumbnailLoader::Preload(const std::string& source, int width, int height,
    bool allowLoad) {
    return Lookup(source,width,height,false,allowLoad,false);
}

std::shared_ptr<const StaticImage> ThumbnailLoader::Lookup(const std::string& source, int width, int height,
    bool preview, bool allowLoad, bool onScreen, const Original& open) {
    if (!state_ || source.empty() || width <= 0 || height <= 0) return {};
    std::lock_guard<std::mutex> lock(state_->mutex);
    // Reuse a card for the detail info panel, but allow the first read if
    // restoring a hidden window directly into the preview with an empty cache.
    const bool reuseCard = !state_->currentTab && !preview;
    const auto tab = onScreen && !preview ? state_->currentTab : 0u;
    Job* fallback = nullptr;
    for (const auto& job : state_->jobs) {
        if (job->request.Matches(source, width, height, preview)) {
            job->visible = true;
            job->tabs |= tab;
            return job->image;
        }
        if ((!allowLoad || reuseCard) && job->request.preview == preview && job->request.source == source &&
            (!fallback || (job->image && (!fallback->image ||
                job->image->pixels.size() > fallback->image->pixels.size())))) fallback = job.get();
    }
    // During a resize prefer the old image to a blank, but never let a strip
    // thumbnail hide an exact grid-sized match later in the same frame.
    if (fallback) {
        fallback->visible = true;
        return fallback->image;
    }
    if (allowLoad) {
        state_->jobs.push_back(state_->NewJob({source, width, height, preview, state_->cacheDirectory,open}));
        state_->jobs.back()->tabs = tab;
    }
    return {};
}

std::shared_ptr<const StaticImage> ThumbnailLoader::Peek(const std::string& source, bool preview) const {
    if (!state_ || source.empty()) return {};
    std::lock_guard<std::mutex> lock(state_->mutex);
    std::shared_ptr<const StaticImage> best;
    for (const auto& job : state_->jobs) {
        if (job->request.preview != preview || !job->image || job->request.source != source) continue;
        if (!best || job->image->pixels.size() > best->pixels.size()) best = job->image;
    }
    return best;
}

void ThumbnailLoader::RetryFailed(const std::string& source) {
    if (!state_) return;
    std::lock_guard<std::mutex> lock(state_->mutex);
    auto& jobs = state_->jobs;
    jobs.erase(std::remove_if(jobs.begin(), jobs.end(),
        [&](const auto& job) {
            return job->done && !job->image && (source.empty() || job->request.source == source);
        }), jobs.end());
}

bool ThumbnailLoader::Failed(const std::string& source, int width, int height, bool preview) const {
    if (source.empty() || width <= 0 || height <= 0) return true;
    if (!state_) return false;
    std::lock_guard<std::mutex> lock(state_->mutex);
    for (const auto& job : state_->jobs)
        if (job->request.Matches(source, width, height, preview)) return job->done && !job->image;
    return false;
}

void ThumbnailLoader::EndFrame(std::size_t expectedCardPixels, bool downloading) {
    if (!state_) return;
    auto& state = *state_;
    std::lock_guard<std::mutex> lock(state.mutex);
    state.pending.clear();
    std::size_t pixels = 0, previews = 0;
    for (const auto& job : state.jobs) {
        if (!job->visible) {
            job->cancelled = true;
            if (job->cover && std::none_of(state.jobs.begin(), state.jobs.end(),
                [&](const auto& other) { return other->visible && other->cover == job->cover; }))
                job->cover->cancelled = true;
        } else if (!job->done || job->image) {
            if (job->request.preview) ++previews;
            else pixels += DesiredPixels(*job);
        }
    }
    state.jobs.erase(std::remove_if(state.jobs.begin(), state.jobs.end(),
        [](const auto& job) { return !job->visible; }), state.jobs.end());

    // A small topic tile and a full grid card should not each consume
    // an equal part of the budget. Scale all cards by the same ratio.
    const auto requested = std::max({pixels,expectedCardPixels,std::size_t{1}});
    const auto previewCount = std::max<std::size_t>(1, previews);
    for (auto& job : state.jobs) {
        // Failed entries only record the miss for Failed()/RetryFailed().
        // A fallback image must not shrink or restart a failed preview.
        if (job->done && !job->image) continue;
        const auto& request = job->request;
        const auto wanted = DesiredPixels(*job);
        const auto limit = request.preview ? (request.openOriginal ? OriginalPixels : PreviewPixels) / previewCount :
            std::min(MaxCardPixels,
            std::max<std::size_t>(1,static_cast<std::size_t>(
                static_cast<double>(wanted)*CardPixels/requested)));
        if (job->started) {
            if (!job->done) {
                if (job->pixelLimit <= limit) continue;
            } else {
                const auto actual = job->image->pixels.size();
                const bool upgrade = limit > job->pixelLimit &&
                    static_cast<double>(actual)*1.02 < std::min(wanted,limit);
                if (actual <= limit && !upgrade) continue;
            }
            job->cancelled = true;
            const auto tabs = job->tabs;
            auto fallback = job->image;
            job = state.NewJob(request);
            job->tabs = tabs;
            job->image = std::move(fallback);
        }
        const auto target = TargetSize(job->request);
        job->width = target.first;
        job->height = target.second;
        job->pixelLimit = limit;
        if (job->request.preview) state.pending.push_front(job);
        else state.pending.push_back(job);
    }
    // A prefetch can become visible on the very next wheel tick. Reorder
    // pending work by the current viewport without interrupting active reads.
    const auto priority = [&](const auto& job) {
        if (job->request.preview) return 0;
        if (job->tabs & state.currentTab) return 1;
        return job->tabs ? 3 : 2;
    };
    std::stable_sort(state.pending.begin(),state.pending.end(),
        [&](const auto& a,const auto& b) { return priority(a) < priority(b); });
    // Let active reads finish, but keep the next visible covers from competing
    // with a user-initiated media transfer at full gallery concurrency.
    state.workerLimit = downloading ? 2u : MaxWorkers;
    const auto desired = std::min<std::size_t>(state.workerLimit, state.workers + state.pending.size());
    while (state.workers < desired) {
        auto context = std::make_unique<std::shared_ptr<State>>(state_);
        if (!TrySubmitThreadpoolCallback(State::Run, context.get(), nullptr)) {
            if (!state.workers) {
                for (const auto& job : state.pending) {
                    job->started = job->done = true;
                    job->cover.reset();
                }
                state.pending.clear();
                if (state.owner) PostMessageW(state.owner, state.readyMessage, 0, 0);
            }
            break;
        }
        context.release();
        ++state.workers;
    }
}

void ThumbnailLoader::Clear() {
    if (!state_) return;
    std::lock_guard<std::mutex> lock(state_->mutex);
    state_->owner = nullptr;
    for (const auto& job : state_->jobs) {
        job->cancelled = true;
        if (job->cover) job->cover->cancelled = true;
    }
    state_->jobs.clear();
    state_->pending.clear();
}

} // namespace lume::platform::windows::wallpaper
