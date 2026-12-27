// SPDX-License-Identifier: GPL-2.0-or-later
bool irqTrial(unsigned int ms, std::string &response) noexcept
{
	if (ms && ms != 10 && ms != 20)
		return false;
	try {
		std::unique_lock lock(consoleMutex, std::defer_lock);
		if (!lock.try_lock_for(std::chrono::milliseconds{250}))
			return false;
		const auto &location = guest_console_location();
		if (!location)
			return false;
		adoptConsolePath(location->console);
		const auto command = ms == 10 ? "irqtrial 10" :
			ms == 20 ? "irqtrial 20" : "irqtrial off";
		return exchange(*location, command, response,
			std::chrono::milliseconds{2000}) == ExchangeResult::accepted;
	} catch (...) {
		return false;
	}
}
