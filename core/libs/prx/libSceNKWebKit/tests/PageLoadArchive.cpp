#include "prx/libSceNKWebKit/tests/PageLoadFormScene.hpp"
#include "tests/AppArchiveFixture.hpp"

#include <filesystem>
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

}  // namespace

int main() {
    const auto folder = std::filesystem::current_path(), root = AppArchiveFixture::EnterFreshRoot("nkwebkit-archive");
    const std::string page = "<title>Archived</title>";
    AppArchiveFixture::WriteArchive(root / "app0.zar", {{"web/a.html", {page.begin(), page.end()}}});
    RunNetworkTests({&TestPageInTheArchive, &TestFileOfAFormInTheArchive});
    std::filesystem::current_path(folder);
    std::error_code error;
    std::filesystem::remove_all(root, error);
}
