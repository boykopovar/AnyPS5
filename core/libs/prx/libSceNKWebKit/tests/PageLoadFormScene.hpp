#pragma once

#include "prx/libSceNKWebKit/tests/PageLoadRestoredScene.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace PageLoadServer {

using NKWebKit::ProgramWebKitVersion;
using NKWebKit::SessionForm;
using NKWebKit::SessionFormElement;
using NKWebKit::SessionText;
using NKWebKit::WebKitVersion;

inline const std::string kFormType = "application/x-www-form-urlencoded";

inline SessionFormElement DataOf(std::string_view text) { return {.data = {text.begin(), text.end()}}; }

inline SessionItem EntryOf(SessionText referrer, std::optional<SessionForm> form) {
    SessionItem entry;
    entry.mainFrame.referrer = std::move(referrer);
    entry.mainFrame.form = std::move(form);
    return entry;
}

inline SessionItem PostOf(SessionText referrer = {}) { return EntryOf(std::move(referrer), SessionForm{SavedText(kFormType), {DataOf("a=1")}}); }

inline std::string FormOf(const SessionItem& item) {
    const auto& form = item.mainFrame.form;
    if (!form) return "no form";
    std::string text = TextOf(form->contentType);
    for (const auto& element : form->elements) text += " [" + std::string(element.data.begin(), element.data.end()) + "]";
    return text;
}

inline std::string TakeText() {
    std::string text;
    for (const auto& request : server->TakeRequests()) {
        std::string_view rest = request;
        const auto headers = rest.find("\r\n\r\n");
        for (std::string_view lines = rest.substr(0, headers + 2); !lines.empty();) {
            const auto end = lines.find("\r\n");
            const auto line = lines.substr(0, end);
            const auto name = line.substr(0, line.find(':'));
            const bool isSameForAll = name == "Host" || name == "Accept-Encoding" || name == "Accept" || name == "Upgrade-Insecure-Requests" || name.starts_with("Sec-Fetch-");
            if (name == "User-Agent") text += "User-Agent\n";
            else if (!isSameForAll) text += std::string(line) + "\n";
            lines.remove_prefix(end + 2);
        }
        text += "[" + std::string(rest.substr(headers + 4)) + "]\n";
    }
    return text;
}

inline std::string PostText(const std::string& path, const std::string& headers, const std::string& lastHeaders = "") {
    return "POST /" + path + " HTTP/1.1\n" + headers + "User-Agent\n" + lastHeaders + "Content-Length: 3\n[a=1]\n";
}

inline std::string GetText(const std::string& path, const std::string& headers = "") {
    return "GET /" + path + " HTTP/1.1\n" + headers + "User-Agent\n[]\n";
}

inline std::string OriginAfterAForm(const std::string& origin) { return ProgramWebKitVersion() == WebKitVersion::V610 ? "Origin: " + origin + "\n" : ""; }

inline std::string TypeAndOrigin(const std::string& origin) { return "Content-Type: " + kFormType + "\nOrigin: " + origin + "\n"; }

struct FormScene : ShortListScene {
    FormScene(const std::string& path, SessionItem entry) : ShortListScene(server->root + path, std::move(entry)) { TakeText(); }

    std::string Send() {
        Go(-1);
        return TakeText();
    }

    std::string ReloadAgain() {
        Reload();
        return TakeText();
    }

    SessionItem SavedEntry() const { return SavedListOf(*this).items[0]; }
};

inline SessionFormElement FileOf(const std::string& name, std::int64_t start = 0, std::optional<std::int64_t> length = std::nullopt) {
    return {.kind = SessionFormElement::Kind::File, .filePath = SavedText("/page/" + name), .fileStart = start, .fileLength = length, .fileModificationTime = 1.5};
}

inline SessionItem PostWith(std::vector<SessionFormElement> elements) { return EntryOf({}, SessionForm{SavedText(kFormType), std::move(elements)}); }

inline std::string PostTextWith(const std::string& body) {
    return "POST /a.html HTTP/1.1\n" + TypeAndOrigin("null") + "User-Agent\nContent-Length: " + std::to_string(body.size()) + "\n[" + body + "]\n";
}

inline SessionFormElement FileAt(const std::string& path) { return {.kind = SessionFormElement::Kind::File, .filePath = SavedText(path)}; }

inline std::string BodyWith(const std::string& path) {
    FormScene scene("a.html", PostWith({DataOf("x"), FileAt(path), DataOf("y")}));
    WKPageGoToBackForwardListItem(scene.page, WKBackForwardListGetItemAtIndex(WKPageGetBackForwardList(scene.page), -1));
    scene.RunUntil({"\nfail CurlErrorDomain ", "\nfinish"});
    const auto events = scene.Take();
    const auto requests = server->TakeRequests();
    if (events.find("\nfail CurlErrorDomain 42 ") != std::string::npos) return "42";
    RequirePart(events, "\nfinish");
    return requests.at(0).substr(requests[0].find("\r\n\r\n") + 4);
}

inline std::string TitleWithError(const Scene& scene, const std::string& events) {
    return TitleOf(scene) + (events.find("\nfail CurlErrorDomain 37 ") == std::string::npos ? "" : " 37");
}

inline std::string TitleOfEntry(const std::string& path) {
    ShortListScene scene("file://" + path);
    const auto events = scene.Go(-1);
    return TitleWithError(scene, events);
}

inline int CountOf(std::string_view text, std::string_view part) {
    int count = 0;
    for (auto start = text.find(part); start != std::string_view::npos; start = text.find(part, start + 1)) ++count;
    return count;
}

inline Reply MovedTo(const std::string& address, int status) { return PageOf("", "Location: " + address + "\r\n", std::to_string(status) + " Moved"); }

}  // namespace PageLoadServer
