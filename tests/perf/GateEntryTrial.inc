// SPDX-License-Identifier: GPL-2.0-or-later
		if (context == nullptr || context->entered)
			return -1;
		auto *trial = platform::syncTrial.current();
		const bool defer_check = trial && trial->paired;
		if (trial) {
			auto &counts = trial->local();
			auto &entries = defer_check ? counts.secondary : counts.primary;
			entries.fetch_add(1, std::memory_order_relaxed);
		}
		if (!defer_check && context->state->retired.load(std::memory_order_acquire))
			return -1;

		/* Read before admission. The gate checks retirement before any
		 * wait or CAS, including after each wake. A failed admission
		 * must never publish a snapshot obtained from a retired state. */
		const auto snapshot = context->state->execution_interrupts.load(
			std::memory_order_acquire);
		if (!execution_reader_begin(*context->state, context->generation,
					    guest_pc)) {
			if (trial)
				trial->local().slow.fetch_add(1, std::memory_order_relaxed);
			return -1;
		}
		context->execution_interrupts = snapshot;
