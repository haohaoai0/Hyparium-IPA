// SPDX-License-Identifier: GPL-2.0-or-later
		/* These are the normalized page ranges the commit will use. A sorted
		 * disjoint batch cannot name a page twice, including in a sparse
		 * scan (FillIndex visits each published page once). Never reorder. */
		auto *const trial = platform::syncTrial.current();
		bool ordered = trial != nullptr;
		std::uint64_t previous_end = 0;
		for (const auto &operation : operations) {
			if (ordered) {
				if (operation.length == 0 ||
				    (operation.address | operation.length) % page_size != 0 ||
				    operation.address < previous_end ||
				    operation.length > std::numeric_limits<std::uint64_t>::max() -
					operation.address)
					ordered = false;
				else
					previous_end = operation.address + operation.length;
			}
