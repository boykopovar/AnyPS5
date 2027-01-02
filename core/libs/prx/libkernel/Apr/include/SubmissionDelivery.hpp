#ifndef PRX_LIBKERNEL_APR_SUBMISSIONDELIVERY_HPP
#define PRX_LIBKERNEL_APR_SUBMISSIONDELIVERY_HPP

#include "prx/libkernel/Time/include/TimedWait.hpp"

class SubmissionDelivery {
public:
    SubmissionDelivery() {}
    SubmissionDelivery(const SubmissionDelivery&) = delete;
    SubmissionDelivery& operator=(const SubmissionDelivery&) = delete;

#ifndef _WIN32
private:
    struct Deliver {
        ~Deliver() { TimedWait::DeliverDeferred(); }
    };

    Deliver deliver;
    TimedWait::DeliveryDeferral deferral;
#endif
};

#endif
