#include "prx/libSceVorbisDec/include/Api.hpp"
#include "prx/libSceVorbisDec/include/GuestVorbisFile.hpp"
#include "prx/libc/include/General.hpp"

#include <vorbis/vorbisfile.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

using namespace VorbisDec;

extern "C" {
int anyps5_ov_test_open64(OggVorbis_File* vf, ogg_int64_t (*tell64)(void*));
ogg_int64_t anyps5_ov_bitrate64(OggVorbis_File* vf, int link);
ogg_int64_t anyps5_ov_bitrate_instant64(OggVorbis_File* vf);
}

static_assert(sizeof(vorbis_comment) == sizeof(GuestComment));
static_assert(offsetof(vorbis_comment, user_comments) == offsetof(GuestComment, user_comments));
static_assert(offsetof(vorbis_comment, comment_lengths) == offsetof(GuestComment, comment_lengths));
static_assert(offsetof(vorbis_comment, comments) == offsetof(GuestComment, comments));
static_assert(offsetof(vorbis_comment, vendor) == offsetof(GuestComment, vendor));
static_assert(SEEK_SET == 0 && SEEK_CUR == 1 && SEEK_END == 2);

namespace {

struct Handle {
    std::recursive_mutex mutex;
    bool cleared = false;
    OggVorbis_File file{};
    void* datasource = nullptr;
    GuestCallbacks callbacks{};
    std::vector<GuestInfo> infos;

    ~Handle() {
        if (!cleared) {
            file.datasource = nullptr;
            ov_clear(&file);
        }
    }
};

struct Table {
    std::mutex mutex;
    std::unordered_map<const void*, std::shared_ptr<Handle>> handles;
};

Table& Handles() {
    static auto* table = new Table;
    return *table;
}

std::shared_ptr<Handle> Find(const void* vf) {
    auto& table = Handles();
    const std::lock_guard lock(table.mutex);
    const auto found = table.handles.find(vf);
    return found == table.handles.end() ? nullptr : found->second;
}

std::shared_ptr<Handle> Take(const void* vf) {
    auto& table = Handles();
    const std::lock_guard lock(table.mutex);
    const auto found = table.handles.find(vf);
    if (found == table.handles.end()) return nullptr;
    auto handle = std::move(found->second);
    table.handles.erase(found);
    return handle;
}

void Store(const void* vf, std::shared_ptr<Handle> handle) {
    auto& table = Handles();
    const std::lock_guard lock(table.mutex);
    table.handles[vf] = std::move(handle);
}

void SyncInfos(Handle& handle) {
    for (std::size_t link = 0; link < handle.infos.size(); ++link) {
        const vorbis_info& info = handle.file.vi[link];
        handle.infos[link] = {info.version, info.channels, info.rate, info.bitrate_upper, info.bitrate_nominal, info.bitrate_lower, info.bitrate_window, info.codec_setup};
    }
}

void RequireFile(const void* vf, const char* function) {
    if (!vf) throw std::invalid_argument(std::string(function) + ": a null OggVorbis_File is not implemented");
}

template <typename TCall>
auto WithHandle(const void* vf, const char* function, TCall call) {
    RequireFile(vf, function);
    if (const std::shared_ptr<Handle> handle = Find(vf)) {
        const std::lock_guard handleLock(handle->mutex);
        if (!handle->cleared) {
            const auto result = call(*handle);
            SyncInfos(*handle);
            return result;
        }
    }
    Handle closed;
    return call(closed);
}

std::size_t ReadSource(void* buffer, std::size_t size, std::size_t count, void* source) {
    const auto* handle = static_cast<const Handle*>(source);
    return handle->callbacks.read_func(buffer, size, count, handle->datasource);
}

int SeekSource(void* source, ogg_int64_t offset, int whence) {
    const auto* handle = static_cast<const Handle*>(source);
    return handle->callbacks.seek_func(handle->datasource, offset, whence);
}

int CloseSource(void* source) {
    const auto* handle = static_cast<const Handle*>(source);
    return handle->callbacks.close_func(handle->datasource);
}

ogg_int64_t TellSource(void* source) {
    const auto* handle = static_cast<const Handle*>(source);
    return handle->callbacks.tell_func(handle->datasource);
}

struct FilterContext {
    GuestFilter filter;
    void* param;
};

void RunFilter(float** pcm, long channels, long samples, void* context) {
    const auto* filter = static_cast<const FilterContext*>(context);
    filter->filter(pcm, channels, samples, filter->param);
}

}

extern "C" {

int APS5_VABI sceVorbisDecOpenCallbacks(void* datasource, void* vf, const char* initial, std::int64_t ibytes, GuestCallbacks callbacks) {
    RequireFile(vf, __func__);
    if (initial && (ibytes < std::numeric_limits<long>::min() || ibytes > std::numeric_limits<long>::max())) {
        throw std::runtime_error(std::string(__func__) + ": an initial byte count outside the host long range is not implemented");
    }
    Take(vf).reset();
    auto handle = std::make_shared<Handle>();
    handle->datasource = datasource;
    handle->callbacks = callbacks;
    const ov_callbacks host{
        callbacks.read_func ? ReadSource : nullptr,
        callbacks.seek_func ? SeekSource : nullptr,
        callbacks.close_func ? CloseSource : nullptr,
        nullptr,
    };
    const int headers = ov_test_callbacks(datasource ? handle.get() : nullptr, &handle->file, initial, initial ? static_cast<long>(ibytes) : 0, host);
    if (headers != 0) return headers;
    const int result = anyps5_ov_test_open64(&handle->file, callbacks.tell_func ? TellSource : nullptr);
    if (result != 0) return result;
    handle->infos.resize(static_cast<std::size_t>(handle->file.links));
    SyncInfos(*handle);
    Store(vf, std::move(handle));
    return 0;
}

int APS5_VABI sceVorbisDecClear(void* vf) {
    const std::shared_ptr<Handle> handle = Take(vf);
    if (!handle) {
        Handle closed;
        return ov_clear(&closed.file);
    }
    const std::lock_guard handleLock(handle->mutex);
    if (handle->cleared) {
        Handle closed;
        return ov_clear(&closed.file);
    }
    handle->cleared = true;
    void* const source = handle->file.datasource;
    handle->file.datasource = nullptr;
    const int result = ov_clear(&handle->file);
    if (source && handle->callbacks.close_func) handle->callbacks.close_func(handle->datasource);
    return result;
}

std::int64_t APS5_VABI sceVorbisDecBitrate(void* vf, int link) {
    return WithHandle(vf, __func__, [&](Handle& handle) -> std::int64_t { return anyps5_ov_bitrate64(&handle.file, link); });
}

std::int64_t APS5_VABI sceVorbisDecBitrateInstant(void* vf) {
    return WithHandle(vf, __func__, [](Handle& handle) -> std::int64_t { return anyps5_ov_bitrate_instant64(&handle.file); });
}

GuestComment* APS5_VABI sceVorbisDecComment(void* vf, int link) {
    return WithHandle(vf, __func__, [&](Handle& handle) { return reinterpret_cast<GuestComment*>(ov_comment(&handle.file, link)); });
}

int APS5_VABI sceVorbisDecCrossLap(void* first, void* second) {
    if (first != second) RequireFile(first, __func__);
    const std::shared_ptr<Handle> from = Find(first);
    if (first != second && from) RequireFile(second, __func__);
    const std::shared_ptr<Handle> to = second == first ? from : Find(second);
    std::unique_lock<std::recursive_mutex> fromLock;
    std::unique_lock<std::recursive_mutex> toLock;
    if (from && to && from.get() != to.get()) {
        fromLock = std::unique_lock<std::recursive_mutex>(from->mutex, std::defer_lock);
        toLock = std::unique_lock<std::recursive_mutex>(to->mutex, std::defer_lock);
        std::lock(fromLock, toLock);
    } else if (from) {
        fromLock = std::unique_lock<std::recursive_mutex>(from->mutex);
    } else if (to) {
        toLock = std::unique_lock<std::recursive_mutex>(to->mutex);
    }
    Handle* const activeFrom = from && !from->cleared ? from.get() : nullptr;
    Handle* const activeTo = to && !to->cleared ? to.get() : nullptr;
    Handle closedFrom;
    Handle closedTo;
    OggVorbis_File* fromFile = activeFrom ? &activeFrom->file : &closedFrom.file;
    OggVorbis_File* toFile = second == first ? fromFile : activeTo ? &activeTo->file : &closedTo.file;
    const int result = ov_crosslap(fromFile, toFile);
    if (activeFrom) SyncInfos(*activeFrom);
    if (activeTo && activeTo != activeFrom) SyncInfos(*activeTo);
    return result;
}

int APS5_VABI sceVorbisDecGetDecodePriority(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceVorbisDecGetLastDecodeError(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceVorbisDecHalfrate(void* vf, int flag) {
    return WithHandle(vf, __func__, [&](Handle& handle) { return ov_halfrate(&handle.file, flag); });
}

int APS5_VABI sceVorbisDecHalfrateP(void* vf) {
    return WithHandle(vf, __func__, [](Handle& handle) { return ov_halfrate_p(&handle.file); });
}

GuestInfo* APS5_VABI sceVorbisDecInfo(void* vf, int link) {
    return WithHandle(vf, __func__, [&](Handle& handle) -> GuestInfo* {
        const vorbis_info* info = ov_info(&handle.file, link);
        return info ? &handle.infos.at(static_cast<std::size_t>(info - handle.file.vi)) : nullptr;
    });
}

int APS5_VABI sceVorbisDecPcmSeek(void* vf, std::int64_t position) {
    return WithHandle(vf, __func__, [&](Handle& handle) { return ov_pcm_seek(&handle.file, position); });
}

int APS5_VABI sceVorbisDecPcmSeekLap(void* vf, std::int64_t position) {
    return WithHandle(vf, __func__, [&](Handle& handle) { return ov_pcm_seek_lap(&handle.file, position); });
}

int APS5_VABI sceVorbisDecPcmSeekPage(void* vf, std::int64_t position) {
    return WithHandle(vf, __func__, [&](Handle& handle) { return ov_pcm_seek_page(&handle.file, position); });
}

int APS5_VABI sceVorbisDecPcmSeekPageLap(void* vf, std::int64_t position) {
    return WithHandle(vf, __func__, [&](Handle& handle) { return ov_pcm_seek_page_lap(&handle.file, position); });
}

std::int64_t APS5_VABI sceVorbisDecPcmTell(void* vf) {
    return WithHandle(vf, __func__, [](Handle& handle) -> std::int64_t { return ov_pcm_tell(&handle.file); });
}

std::int64_t APS5_VABI sceVorbisDecPcmTotal(void* vf, int link) {
    return WithHandle(vf, __func__, [&](Handle& handle) -> std::int64_t { return ov_pcm_total(&handle.file, link); });
}

int APS5_VABI sceVorbisDecRawSeek(void* vf, std::int64_t position) {
    return WithHandle(vf, __func__, [&](Handle& handle) { return ov_raw_seek(&handle.file, position); });
}

int APS5_VABI sceVorbisDecRawSeekLap(void* vf, std::int64_t position) {
    return WithHandle(vf, __func__, [&](Handle& handle) { return ov_raw_seek_lap(&handle.file, position); });
}

std::int64_t APS5_VABI sceVorbisDecRawTell(void* vf) {
    return WithHandle(vf, __func__, [](Handle& handle) -> std::int64_t { return ov_raw_tell(&handle.file); });
}

std::int64_t APS5_VABI sceVorbisDecRawTotal(void* vf, int link) {
    return WithHandle(vf, __func__, [&](Handle& handle) -> std::int64_t { return ov_raw_total(&handle.file, link); });
}

std::int64_t APS5_VABI sceVorbisDecRead(void* vf, char* buffer, int length, int bigEndian, int word, int isSigned, int* bitstream) {
    return WithHandle(vf, __func__, [&](Handle& handle) -> std::int64_t {
        return ov_read(&handle.file, buffer, length, bigEndian, word, isSigned, bitstream);
    });
}

std::int64_t APS5_VABI sceVorbisDecReadFilter(void* vf, char* buffer, int length, int bigEndian, int word, int isSigned, int* bitstream, GuestFilter filter, void* filterParam) {
    FilterContext context{filter, filterParam};
    return WithHandle(vf, __func__, [&](Handle& handle) -> std::int64_t {
        return ov_read_filter(&handle.file, buffer, length, bigEndian, word, isSigned, bitstream, filter ? RunFilter : nullptr, &context);
    });
}

std::int64_t APS5_VABI sceVorbisDecReadFloat(void* vf, float*** pcmChannels, int samples, int* bitstream) {
    return WithHandle(vf, __func__, [&](Handle& handle) -> std::int64_t { return ov_read_float(&handle.file, pcmChannels, samples, bitstream); });
}

std::int64_t APS5_VABI sceVorbisDecSeekable(void* vf) {
    return WithHandle(vf, __func__, [](Handle& handle) -> std::int64_t { return ov_seekable(&handle.file); });
}

std::int64_t APS5_VABI sceVorbisDecSerialNumber(void* vf, int link) {
    return WithHandle(vf, __func__, [&](Handle& handle) -> std::int64_t { return ov_serialnumber(&handle.file, link); });
}

int APS5_VABI sceVorbisDecSetDecodePriority(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

std::int64_t APS5_VABI sceVorbisDecStreams(void* vf) {
    return WithHandle(vf, __func__, [](Handle& handle) -> std::int64_t { return ov_streams(&handle.file); });
}

int APS5_VABI sceVorbisDecTimeSeek(void* vf, double position) {
    return WithHandle(vf, __func__, [&](Handle& handle) { return ov_time_seek(&handle.file, position); });
}

int APS5_VABI sceVorbisDecTimeSeekLap(void* vf, double position) {
    return WithHandle(vf, __func__, [&](Handle& handle) { return ov_time_seek_lap(&handle.file, position); });
}

int APS5_VABI sceVorbisDecTimeSeekPage(void* vf, double position) {
    return WithHandle(vf, __func__, [&](Handle& handle) { return ov_time_seek_page(&handle.file, position); });
}

int APS5_VABI sceVorbisDecTimeSeekPageLap(void* vf, double position) {
    return WithHandle(vf, __func__, [&](Handle& handle) { return ov_time_seek_page_lap(&handle.file, position); });
}

double APS5_VABI sceVorbisDecTimeTell(void* vf) {
    return WithHandle(vf, __func__, [](Handle& handle) { return ov_time_tell(&handle.file); });
}

double APS5_VABI sceVorbisDecTimeTotal(void* vf, int link) {
    return WithHandle(vf, __func__, [&](Handle& handle) { return ov_time_total(&handle.file, link); });
}

}
