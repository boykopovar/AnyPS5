#include "prx/libSceVideoOut/include/BufferReuseTracker.hpp"
#include <cstdlib>
static void Require(bool value) { if (!value) std::abort(); }
int main() {
    BufferReuseTracker buffer;
    Require(buffer.IsComplete(buffer.Capture()));
    const auto first = buffer.Reserve();
    const auto second = buffer.Reserve();
    const auto fence = buffer.Capture();
    const auto future = buffer.Reserve();
    Require(!buffer.IsComplete(fence));
    buffer.Complete(second); // Out-of-order retirement must not release first.
    Require(!buffer.IsComplete(fence));
    buffer.Complete(first);
    Require(buffer.IsComplete(fence)); // Later reservations do not block this wait.
    Require(!buffer.IsComplete(buffer.Capture()));
    buffer.Complete(future); // Cancellation uses the same retirement operation.
    Require(buffer.IsComplete(buffer.Capture()));
    const auto next = buffer.Reserve();
    Require(next > future && buffer.IsComplete(fence));
    buffer.Complete(next);
    bool rejected = false;
    try { buffer.IsComplete(next + 1); }
    catch (const std::invalid_argument&) { rejected = true; }
    Require(rejected);
    const auto shown = buffer.Reserve();
    const auto queued = buffer.Reserve();
    Require(buffer.Reached().empty() && buffer.AreComplete(buffer.Reached()));
    buffer.Reach(shown);
    const auto reached = buffer.Reached();
    Require(reached.size() == 1 && reached.front() == shown && !buffer.AreComplete(reached));
    buffer.Reach(queued);
    buffer.Complete(shown);
    Require(buffer.AreComplete(reached));
    Require(buffer.Reached().size() == 1 && buffer.Reached().front() == queued);
    buffer.Complete(queued);
    Require(buffer.Reached().empty());
    rejected = false;
    try { buffer.Reach(queued); }
    catch (const std::invalid_argument&) { rejected = true; }
    Require(rejected);
}
