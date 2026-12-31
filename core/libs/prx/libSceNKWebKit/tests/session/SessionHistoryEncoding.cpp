#include "prx/libSceNKWebKit/src/SessionHistoryEncoding.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <optional>
#include <source_location>
#include <span>
#include <string_view>

namespace {

using NKWebKit::WebKitVersion;

WebKitVersion currentVersion;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Session history encoding check failed at line %u for version %d\n", static_cast<unsigned>(location.line()), static_cast<int>(currentVersion));
    std::abort();
}

class ExpectedBytes {
public:
    ExpectedBytes() {
        const std::uint16_t message = currentVersion == WebKitVersion::V610 ? 2013 : currentVersion == WebKitVersion::V613 ? 2206 : 1922;
        Byte(0).Padding(1).Number(message).Padding(4).Number(std::uint64_t{0});
    }

    ExpectedBytes& Padding(std::size_t count) {
        bytes.insert(bytes.end(), count, 0);
        return *this;
    }

    ExpectedBytes& Byte(std::uint8_t value) {
        bytes.push_back(value);
        return *this;
    }

    template<typename TNumber>
    ExpectedBytes& Number(TNumber value) {
        std::uint8_t copy[sizeof(value)];
        std::memcpy(copy, &value, sizeof(value));
        bytes.insert(bytes.end(), copy, copy + sizeof(copy));
        return *this;
    }

    ExpectedBytes& Count(std::uint64_t value) { return Number(value); }
    ExpectedBytes& NullText() { return Number(0xffffffffu); }

    ExpectedBytes& Latin1Text(std::string_view text) {
        Number(static_cast<std::uint32_t>(text.size())).Byte(1);
        bytes.insert(bytes.end(), text.begin(), text.end());
        return *this;
    }

    void RequireEqual(const NKWebKit::SessionHistory& history, std::source_location location = std::source_location::current()) const {
        const auto encoded = NKWebKit::EncodeSessionHistory(history, currentVersion);
        for (std::size_t i = 0; i < encoded.size() && i < bytes.size(); ++i) {
            if (encoded[i] != bytes[i]) std::fprintf(stderr, "byte %zu is %02x instead of %02x\n", i, encoded[i], bytes[i]);
        }
        Require(encoded == bytes, location);
    }

private:
    NKWebKit::SessionBytes bytes;
};

ExpectedBytes ExpectedWithoutItems() {
    ExpectedBytes expected;
    expected.Count(0).Byte(0).Padding(7).Number(std::uint64_t{0x1122334455667788});
    return expected;
}

void TestTexts() {
    NKWebKit::SessionHistory history;
    history.renderTreeSize = 0x1122334455667788;
    ExpectedWithoutItems().NullText().RequireEqual(history);
    history.provisionalURL = std::string();
    ExpectedWithoutItems().Latin1Text("").RequireEqual(history);
    history.provisionalURL = std::u16string();
    ExpectedWithoutItems().Latin1Text("").RequireEqual(history);
    history.provisionalURL = std::string("caf\xe9");
    ExpectedWithoutItems().Latin1Text("caf\xe9").RequireEqual(history);
    history.provisionalURL = std::u16string(u"ab");
    ExpectedWithoutItems().Number(2u).Byte(0).Padding(1).Number(u'a').Number(u'b').RequireEqual(history);
}

NKWebKit::SessionHistory TwoItems() {
    using Kind = NKWebKit::SessionFormElement::Kind;
    NKWebKit::SessionForm form;
    form.contentType = "t";
    form.elements.resize(3);
    form.elements[0].data = {'x'};
    form.elements[1].kind = Kind::Blob;
    form.elements[1].blobURL = "b";
    form.elements[2].kind = Kind::File;
    form.elements[2].filePath = "p";
    form.elements[2].fileStart = 5;
    form.elements[2].fileLength = 6;
    form.elements[2].fileModificationTime = 1.5;
    NKWebKit::SessionItem item;
    item.processIdentifier = 7;
    item.itemIdentifier = 9;
    item.title = "T";
    item.externalURLsPolicy = 2;
    item.stateObject = {4, 5};
    item.createdByScriptWithoutUserInteraction = true;
    auto& frame = item.mainFrame;
    frame.url = "u";
    frame.referrer = "";
    frame.target = u"\u3042";
    frame.documentState = {"v", {}};
    frame.stateObject = {1, 2, 3};
    frame.documentSequenceNumber = 0x0102030405060708;
    frame.itemSequenceNumber = -2;
    frame.scrollX = 3;
    frame.scrollY = -4;
    frame.shouldRestoreScrollPosition = false;
    frame.pageScaleFactor = 1.5f;
    frame.form = std::move(form);
    frame.children.resize(1);
    NKWebKit::SessionHistory history;
    history.items.resize(2);
    history.items[0] = std::move(item);
    history.items[1].hasCachedPage = true;
    history.currentIndex = 1;
    history.renderTreeSize = 11;
    return history;
}

void TestItemsBeforeSdk900() {
    ExpectedBytes expected;
    expected.Count(2);

    expected.Number(std::uint64_t{7}).Number(std::uint64_t{9}).Latin1Text("T");
    expected.Padding(2).Latin1Text("u").Padding(2).NullText().Latin1Text("").Padding(3).Number(1u).Byte(0).Padding(1).Number(u'\u3042');
    expected.Padding(4).Count(2).Latin1Text("v").Padding(2).NullText();
    expected.Byte(1).Padding(3).Count(3).Byte(1).Byte(2).Byte(3);
    expected.Padding(5).Number(std::int64_t{0x0102030405060708}).Number(std::int64_t{-2}).Number(3).Number(-4).Byte(0).Padding(3).Number(1.5f);
    expected.Byte(1).Padding(3).Latin1Text("t").Padding(6).Count(3);
    expected.Number(0).Padding(4).Count(1).Byte('x').Padding(3).NullText().Number(std::int64_t{0}).Byte(0).Byte(0).Padding(2).NullText();
    expected.Number(2).Padding(4).Count(0).NullText().Padding(4).Number(std::int64_t{0}).Byte(0).Byte(0).Padding(2).Latin1Text("b");
    expected.Padding(2).Number(1).Count(0).Latin1Text("p").Padding(2).Number(std::int64_t{5}).Byte(1).Padding(7).Number(std::int64_t{6}).Byte(1).Padding(7).Number(1.5).NullText();
    expected.Padding(4).Count(1);
    expected.NullText().NullText().NullText().NullText().Count(0).Byte(0).Padding(7).Number(std::int64_t{0}).Number(std::int64_t{0}).Number(0).Number(0).Byte(1).Padding(3).Number(0.0f).Byte(0).Padding(7).Count(0);
    expected.Byte(1).Padding(7).Count(2).Byte(4).Byte(5).Byte(2).Byte(0);

    expected.Padding(4).Number(std::uint64_t{0}).Number(std::uint64_t{0}).NullText();
    expected.NullText().NullText().NullText().NullText().Padding(4).Count(0).Byte(0).Padding(7).Number(std::int64_t{0}).Number(std::int64_t{0}).Number(0).Number(0).Byte(1).Padding(3).Number(0.0f).Byte(0).Padding(7).Count(0);
    expected.Byte(0).Byte(0).Byte(1);

    expected.Byte(1).Number(1u).Number(std::uint64_t{11}).NullText().RequireEqual(TwoItems());
}

void TestItemsFromSdk900() {
    ExpectedBytes expected;
    expected.Count(2);

    expected.Number(std::uint64_t{9}).Number(std::uint64_t{7}).Latin1Text("T");
    expected.Padding(2).Latin1Text("u").Padding(2).NullText().Latin1Text("").Padding(3).Number(1u).Byte(0).Padding(1).Number(u'\u3042');
    expected.Byte(1).Padding(3).Count(3).Byte(1).Byte(2).Byte(3);
    expected.Padding(5).Number(std::int64_t{0x0102030405060708}).Number(std::int64_t{-2}).Number(3).Number(-4).Byte(0).Padding(3).Number(1.5f);
    expected.Byte(1).Padding(3).Latin1Text("t").Padding(6).Count(3);
    expected.Byte(0).Padding(7).Count(1).Byte('x');
    expected.Byte(2).Padding(2).Latin1Text("b");
    expected.Byte(1).Padding(1).Latin1Text("p").Padding(6).Number(std::int64_t{5}).Byte(1).Padding(7).Number(std::int64_t{6}).Byte(1).Padding(7).Number(1.5);
    expected.Count(1);
    expected.NullText().NullText().NullText().NullText().Byte(0).Padding(7).Number(std::int64_t{0}).Number(std::int64_t{0}).Number(0).Number(0).Byte(1).Padding(3).Number(0.0f).Byte(0).Padding(7).Count(0).Count(0);
    expected.Count(2).Latin1Text("v").Padding(2).NullText();
    expected.Byte(2).Byte(1).Padding(2).Count(2).Byte(4).Byte(5).Byte(0).Byte(1).Byte(0);

    expected.Padding(3).Number(std::uint64_t{0}).Number(std::uint64_t{0}).NullText();
    expected.NullText().NullText().NullText().NullText().Byte(0).Padding(3).Number(std::int64_t{0}).Number(std::int64_t{0}).Number(0).Number(0).Byte(1).Padding(3).Number(0.0f).Byte(0).Padding(7).Count(0).Count(0);
    expected.Byte(0).Byte(0).Byte(0).Byte(1);

    expected.Byte(1).Padding(3).Number(1u).Padding(4).Number(std::uint64_t{11}).NullText().RequireEqual(TwoItems());
}

std::optional<NKWebKit::SessionHistory> Decode(std::span<const std::uint8_t> bytes) {
    return NKWebKit::DecodeSessionHistory(bytes, currentVersion);
}

NKWebKit::SessionBytes EncodeAgain(std::span<const std::uint8_t> bytes) {
    const auto history = Decode(bytes);
    return history ? NKWebKit::EncodeSessionHistory(*history, currentVersion) : NKWebKit::SessionBytes();
}

void TestDecodedBytesAreTheSameAgain() {
    auto history = TwoItems();
    history.provisionalURL = std::u16string(u"ab");
    if (currentVersion == WebKitVersion::V616) history.items[0].stateObjectBuffers = {{6}, {}};
    const auto bytes = NKWebKit::EncodeSessionHistory(history, currentVersion);
    Require(!Decode(bytes));

    history.items[1].processIdentifier = history.items[1].itemIdentifier = 1;
    auto complete = NKWebKit::EncodeSessionHistory(history, currentVersion);
    Require(EncodeAgain(complete) == complete);
    for (std::size_t size = 0; size < complete.size(); ++size) Require(!Decode(std::span(complete).first(size)));
    complete.push_back(7);
    Require(EncodeAgain(complete).size() == complete.size() - 1);
}

void TestDecodedTexts() {
    const auto empty = NKWebKit::EncodeSessionHistory({}, currentVersion);
    Require(std::holds_alternative<std::monostate>(Decode(empty).value().provisionalURL));
    auto emptyWideText = empty;
    std::memset(emptyWideText.data() + emptyWideText.size() - sizeof(std::uint32_t), 0, sizeof(std::uint32_t));
    emptyWideText.insert(emptyWideText.end(), 2, 0);
    Require(Decode(emptyWideText).value().provisionalURL == NKWebKit::SessionText(std::string()));
    auto longText = emptyWideText;
    longText[longText.size() - 3] = 0x7f;
    Require(!Decode(longText));
}

void TestDamagedHeader() {
    const auto bytes = NKWebKit::EncodeSessionHistory({}, currentVersion);
    auto withFlags = bytes;
    withFlags[0] = 0xff;
    Require(EncodeAgain(withFlags) == bytes);
    auto withDestination = bytes;
    withDestination[8] = 1;
    Require(EncodeAgain(withDestination) == bytes);

    const std::uint16_t numbers[] = {0, 1922, 2013, 2206, 2280, 2281, 65535};
    for (const auto number : numbers) {
        auto withNumber = bytes;
        std::memcpy(&withNumber[2], &number, sizeof(number));
        const bool isKnown = currentVersion == WebKitVersion::V616 ? number <= 2280 : number == (currentVersion == WebKitVersion::V610 ? 2013 : 2206);
        if (currentVersion != WebKitVersion::V610) Require(Decode(withNumber).has_value() == isKnown);
        if (isKnown) Require(EncodeAgain(withNumber) == bytes);
    }

    const std::uint8_t otherMessage[] = {0, 0, 0xff, 0xff, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 5, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 0xff, 0xff};
    const auto history = Decode(otherMessage);
    Require(history.has_value() == (currentVersion == WebKitVersion::V610));
    Require(!history || history->renderTreeSize == 5);
}

void TestDamagedItems() {
    NKWebKit::SessionHistory history;
    history.items.resize(1);
    auto& item = history.items[0];
    item.processIdentifier = item.itemIdentifier = 1;
    const auto isRead = [&history] { return Decode(NKWebKit::EncodeSessionHistory(history, currentVersion)).has_value(); };
    Require(isRead());

    for (auto* const identifier : {&item.processIdentifier, &item.itemIdentifier}) {
        for (const auto value : {std::uint64_t{0}, std::numeric_limits<std::uint64_t>::max()}) {
            *identifier = value;
            Require(!isRead());
        }
        *identifier = 1;
    }

    item.externalURLsPolicy = 3;
    Require(!isRead());
    item.externalURLsPolicy = 2;
    item.hasCachedPage = 2;
    item.mainFrame.shouldRestoreScrollPosition = 0xff;
    const auto read = Decode(NKWebKit::EncodeSessionHistory(history, currentVersion));
    Require(read.has_value() == (currentVersion != WebKitVersion::V616));
    Require(!read || (read->items[0].hasCachedPage == 2 && read->items[0].mainFrame.shouldRestoreScrollPosition == 0xff));
    item.hasCachedPage = item.mainFrame.shouldRestoreScrollPosition = 0;

    item.mainFrame.form.emplace().elements.resize(1);
    Require(isRead());
    auto& kind = item.mainFrame.form->elements[0].kind;
    for (const auto value : {-1, 3}) {
        kind = static_cast<NKWebKit::SessionFormElement::Kind>(value);
        Require(!isRead());
    }
}

void TestCountsPastTheEnd() {
    auto bytes = NKWebKit::EncodeSessionHistory({}, currentVersion);
    constexpr std::size_t kItemCount = 16;
    std::memset(bytes.data() + kItemCount, 0xff, sizeof(std::uint64_t));
    Require(!Decode(bytes));

    NKWebKit::SessionHistory history;
    history.items.resize(1);
    history.items[0].processIdentifier = history.items[0].itemIdentifier = 1;
    history.items[0].mainFrame.stateObject = NKWebKit::SessionBytes(8, 0xee);
    bytes = NKWebKit::EncodeSessionHistory(history, currentVersion);
    constexpr std::uint8_t kData[] = {0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee, 0xee};
    const auto data = std::ranges::search(bytes, kData).begin();
    std::fill(data - sizeof(std::uint64_t), data, 0xff);
    Require(!Decode(bytes));
}

NKWebKit::SessionHistory WithNestedFrames(int depth) {
    NKWebKit::SessionFrame frame;
    for (int i = 0; i < depth; ++i) {
        NKWebKit::SessionFrame parent;
        parent.children.push_back(std::move(frame));
        frame = std::move(parent);
    }
    NKWebKit::SessionHistory history;
    history.items.resize(1);
    history.items[0].processIdentifier = history.items[0].itemIdentifier = 1;
    history.items[0].mainFrame = std::move(frame);
    return history;
}

void TestNestedFrames() {
    constexpr int kDeepest = 4095;
    Require(Decode(NKWebKit::EncodeSessionHistory(WithNestedFrames(kDeepest), currentVersion)).has_value());
    const auto tooDeep = NKWebKit::EncodeSessionHistory(WithNestedFrames(kDeepest + 1), currentVersion);
    std::string reason;
    try {
        Decode(tooDeep);
    } catch (const std::runtime_error& error) {
        reason = error.what();
    }
    Require(reason.find("more than 4096 nested frames") != std::string::npos);
}

}  // namespace

int main() {
    for (const auto version : {WebKitVersion::V610, WebKitVersion::V613, WebKitVersion::V616}) {
        currentVersion = version;
        TestTexts();
        if (version == WebKitVersion::V616) TestItemsFromSdk900();
        else TestItemsBeforeSdk900();
        TestDecodedBytesAreTheSameAgain();
        TestDecodedTexts();
        TestDamagedHeader();
        TestDamagedItems();
        TestCountsPastTheEnd();
        TestNestedFrames();
    }
    return 0;
}
