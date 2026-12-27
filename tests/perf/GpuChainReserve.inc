// SPDX-License-Identifier: GPL-2.0-or-later
    std::vector<DescriptorSegment> segments;
#if defined(UML_GPU_CHAIN_TRIAL) && UML_GPU_CHAIN_TRIAL
    // The GPU publishes figures for its control queue only.
    const auto sample = figures_ && !queues_.empty() && &queue == &queues_.front()
        ? gpuChainTrial.token() : 0;
    const auto chainStart = sample ? gpuChainTrial.now() : 0;
    unsigned growths = 0;
    if (sample & 1U)
        segments.reserve(3);
#endif
