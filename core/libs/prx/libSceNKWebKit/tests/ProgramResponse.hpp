#pragma once

#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <array>
#include <cstddef>
#include <memory>

struct ProgramResponse {
    alignas(NKWebKit::WebCoreAbi::ResourceResponseBase) std::array<std::byte, 280> bytes{};

    ProgramResponse() {
        _ZN7WebCore20ResourceResponseBaseC1Ev(bytes.data());
    }
    ProgramResponse(const ProgramResponse&) = delete;
    ProgramResponse& operator=(const ProgramResponse&) = delete;
    ~ProgramResponse() {
        Release(Head().httpHeaderFields.common);
        Release(Head().httpHeaderFields.uncommon);
        NKWebKit::WtfAbi::Release(Head().url.impl);
    }

    NKWebKit::WebCoreAbi::ResourceResponseBase& Head() {
        return *reinterpret_cast<NKWebKit::WebCoreAbi::ResourceResponseBase*>(bytes.data());
    }
    const NKWebKit::WebCoreAbi::ResourceResponseBase& Head() const {
        return *reinterpret_cast<const NKWebKit::WebCoreAbi::ResourceResponseBase*>(bytes.data());
    }
    void SetStatus(int status) {
        _ZN7WebCore20ResourceResponseBase17setHTTPStatusCodeEi(bytes.data(), status);
    }

private:
    static void Release(auto& headers) {
        if (!headers.buffer) return;
        std::destroy_n(headers.buffer, headers.size);
        _ZN3WTF8fastFreeEPv(headers.buffer);
    }
};
