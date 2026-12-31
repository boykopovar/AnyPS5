#include "prx/libSceNKWebKit/tests/PageLoadFormScene.hpp"
#include "tests/AppArchiveFixture.hpp"

#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <system_error>
#include <vector>

namespace {

using namespace PageLoadServer;

void TestPageInTheArchive() {
    ShortListScene scene("file:///app0/web/a.html");
    scene.Go(-1);
    RequireText(TitleOf(scene), "Archived");
    scene.Run("file:///app0/web/none.html");
    RequireText(TitleOf(scene), "Network Error");
}

void TestFileOfAFormInTheArchive() {
    FormScene scene("a.html", PostWith({DataOf("x"), {.kind = SessionFormElement::Kind::File, .filePath = SavedText("/app0/web/a.html")}, DataOf("y")}));
    RequireText(scene.Send(), PostTextWith("x<title>Archived</title>y"));
}

void TestModulesBesideArchivedFiles() {
    const auto titleOf = [](const std::string& path) {
        Scene scene;
        const auto events = scene.Run(("file://" + path).c_str(), nullptr);
        return TitleWithError(scene, events);
    };
    const std::string inside = "/app0/web/pair.html", behindALink = "/app0/link/pair.html";
    RequireText(titleOf(inside), "Module");
    RequireText(TitleOfEntry(inside), "Module");
    RequireText(BodyWith(inside), "x<title>Module</title>y");
    RequireText(titleOf(behindALink), "Network Error 37");
    RequireText(TitleOfEntry(behindALink), "Network Error 37");
    RequireText(BodyWith(behindALink), "42");
}

}  // namespace

int main() {
    const auto folder = std::filesystem::current_path(), root = AppArchiveFixture::EnterFreshRoot("nkwebkit-archive");
    const std::string page = "<title>Archived</title>";
    const std::vector<char> bytes(page.begin(), page.end());
    AppArchiveFixture::WriteArchive(root / "app0.zar", {{"web/a.html", bytes}, {"web/pair.html", bytes}, {"link/pair.html", bytes}});
    const auto link = root / "app0" / "link";
    for (const auto& path : {root / "app0" / "web", root / "other"}) {
        std::filesystem::create_directory(path);
        std::ofstream(path / "pair.html.guest.prx") << "<title>Module</title>";
    }
    Link(link, root / "other");
    RunNetworkTests({&TestPageInTheArchive, &TestFileOfAFormInTheArchive, &TestModulesBesideArchivedFiles});
    std::filesystem::current_path(folder);
    std::error_code error;
    std::filesystem::remove(link, error);
    std::filesystem::remove_all(root, error);
}
