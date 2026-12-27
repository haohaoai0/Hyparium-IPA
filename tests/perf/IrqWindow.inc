// SPDX-License-Identifier: GPL-2.0-or-later
#include <string>

namespace uml::device {
bool irqTrial(unsigned int, std::string&) noexcept;
}

namespace {
std::atomic<unsigned> irqWindow {};

void setIrqWindow(unsigned ms, const char* reason) {
    static dispatch_queue_t queue = dispatch_queue_create("irq.window", DISPATCH_QUEUE_SERIAL);
    unsigned previous = 0;
    if (ms) {
        if (!irqWindow.compare_exchange_strong(previous, ms)) return;
    } else {
        previous = irqWindow.exchange(0);
        if (!previous) return;
    }
    dispatch_async(queue, ^{
        const char* name = (ms ? ms : previous) == 10 ? "irqEarly" : "irqMeasure";
        std::string reply;
        if (!uml::device::irqTrial(ms, reply)) return;
        if (ms) {
            if (reply == (ms == 10 ? "10" : "20"))
                std::fprintf(stderr, "Transition minimum=%s grant=60\n", name);
        } else if (!reply.empty() && reply.find_first_not_of("0123456789 ") == std::string::npos) {
            std::fprintf(stderr, "Transition hits=%s %s reason=%s\n", name, reply.c_str(), reason);
            std::fprintf(stderr, "Transition minimum=0 grant=60\n");
        }
    });
}
} // namespace
