#ifndef CORE_LIBS_PRX_LIBKERNEL_EQUEUE_ARRIVALCOUNT_HPP
#define CORE_LIBS_PRX_LIBKERNEL_EQUEUE_ARRIVALCOUNT_HPP

#include <atomic>
#include <cstdint>

class ArrivalCount {
public:
    class Transfer {
    public:
        explicit Transfer(ArrivalCount& count) : m_count(count) { m_count.m_started.fetch_add(1); }
        ~Transfer() { m_count.m_finished.fetch_add(1); }
        Transfer(const Transfer&) = delete;
        Transfer& operator=(const Transfer&) = delete;

        void Took(std::uint64_t units) { m_count.m_taken.fetch_add(units); }

    private:
        ArrivalCount& m_count;
    };

    std::uint64_t Taken() const { return m_taken.load(); }

    template <typename TQueued>
    bool Measure(TQueued queued, std::uint64_t& arrived) const {
        const auto finished = m_finished.load();
        const bool idle = m_started.load() == finished;
        arrived = m_taken.load();
        arrived += queued();
        return idle && m_started.load() == finished;
    }

private:
    std::atomic<std::uint64_t> m_started{0};
    std::atomic<std::uint64_t> m_finished{0};
    std::atomic<std::uint64_t> m_taken{0};
};

#endif
