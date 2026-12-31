#include "prx/libSceNKWebKit/src/PageFiles.hpp"

#include <algorithm>

namespace NKWebKit {

PageFiles::File PageFiles::Find(const std::string& address) const {
    const auto found = filesByAddress.find(address);
    return found == filesByAddress.end() ? nullptr : found->second;
}

PageFiles::File PageFiles::Add(DocumentFile request, std::string address) {
    const auto file = std::make_shared<PageFile>();
    file->identifier = ++lastIdentifier;
    file->holdsLoad = !request.isPreload;
    file->request = std::move(request);
    file->requestedAddress = std::move(address);
    files.push_back(file);
    filesByAddress[file->requestedAddress] = file;
    return file;
}

void PageFiles::End(const File& file) {
    constexpr int firstErrorStatus = 400;
    file->isDone = true;
    file->isTracked = false;
    file->transfer = nullptr;
    const bool isKept = !file->hasFailed && (file->request.kind == FileKind::Image || file->response.statusCode < firstErrorStatus);
    if (!isKept && Find(file->requestedAddress) == file) filesByAddress.erase(file->requestedAddress);
    std::erase(files, file);
    FileQueue::Shared().Remove(std::exchange(file->ticket, 0));
}

void PageFiles::Close() {
    const auto closed = std::exchange(files, {});
    filesByAddress.clear();
    for (const auto& file : closed) file->transfer = nullptr;
    for (const auto& file : closed) file->isDone = true;
    std::vector<FileQueue::Ticket> tickets;
    for (const auto& file : closed) tickets.push_back(std::exchange(file->ticket, 0));
    FileQueue::Shared().Remove(tickets);
}

std::size_t PageFiles::HeldBy() const {
    return static_cast<std::size_t>(std::ranges::count_if(files, &PageFile::holdsLoad));
}

bool PageFiles::HasOpenSheet() const {
    return std::ranges::any_of(files, [](const File& file) { return std::ranges::any_of(file->uses, [](const SheetUse& use) { return !use.isInactive; }); });
}

bool PageFiles::HasLoaded(const std::string& address) const {
    const auto file = Find(address.substr(0, address.find('#')));
    return file && file->isDone;
}

bool PageFiles::HasTrackedFile() const {
    return std::ranges::any_of(files, &PageFile::isTracked);
}

}  // namespace NKWebKit
