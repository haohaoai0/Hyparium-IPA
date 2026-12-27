// SPDX-License-Identifier: GPL-2.0-or-later
// Run before the existing driver with a controlled clock and fresh counters.
{
    constexpr unsigned long long ms = 1000000ULL;
    unsigned long long values[17] {};
    trialClock = ms;
    assert(os_trial_irq(11, values) != 0);
    assert(os_trial_irq(10, values) == 0);
    assert(os_trial_irq(20, values) != 0);
    assert(darwin_irq_dispatch(0, ms, nullptr) == 1);
    assert(darwin_irq_dispatch(1, 10 * ms, nullptr) == 0);
    assert(darwin_irq_dispatch(1, 11 * ms, nullptr) == 1);
    os_trial_gpu_fd(3, 1);
    os_trial_gpu_read(4);
    os_trial_gpu_read(3);
    os_trial_gpu_fd(3, 0);
    os_trial_gpu_read(3);
    assert(os_trial_irq(0, values) == 0);
    assert(values[0] == 10 && values[7] == 1 && values[10] == 1 && values[16] == 1);
    assert(os_trial_irq(0, values) != 0);
    assert(darwin_irq_dispatch(1, 30 * ms, nullptr) == 0);
    assert(darwin_irq_dispatch(1, 31 * ms, nullptr) == 1);
    trialClock = 32 * ms;
    assert(os_trial_irq(10, values) == 0);
    trialClock += 180000 * ms;
    assert(darwin_irq_dispatch(0, trialClock, nullptr) == 1);
    assert(darwin_irq_dispatch(1, trialClock + 19 * ms, nullptr) == 0);
    assert(darwin_irq_dispatch(1, trialClock + 20 * ms, nullptr) == 1);
    assert(os_trial_irq(20, values) == 0);
    assert(os_trial_irq(0, values) == 0 && values[0] == 20 && values[16] == 3);
    for (unsigned n = 4; n <= 32; ++n) {
        assert(os_trial_irq(10, values) == 0);
        assert(os_trial_irq(0, values) == 0 && values[16] == n);
    }
    assert(os_trial_irq(10, values) != 0);
    return 0;
}
