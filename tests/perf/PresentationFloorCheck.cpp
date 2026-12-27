// SPDX-License-Identifier: GPL-2.0-or-later
#include "PresentationFloor.hpp.inc"

#include <cassert>
#include <iostream>
#include <map>
#include <string>

int main(int argc, char** argv) {
    using uml::gpu::PresentationFloor;
    for (bool target : {false, true}) {
        for (bool pending : {false, true}) {
            PresentationFloor trial;
            const auto serial = trial.start(target);
            assert(serial && !trial.start(!target));
            constexpr auto step = 16'670'000ULL;
            constexpr auto origin = 60'000'000'000ULL;
            auto send = [&](unsigned i, bool allowed = true) {
                const auto arrival = origin + step * i;
                return trial.prepare(1, i, arrival, arrival + 100'000, allowed);
            };
            auto stale = send(1);
            for (unsigned i = 2; i < 130; ++i) {
                auto ticket = send(i);
                assert(ticket.cookie && !ticket.floor);
                if (i != 129 || !pending) {
                    auto age = pending ? 14'000'000 : (i == 129 ? 15'500'000 : 11'330'000);
                    trial.complete(ticket, (origin + i * step + age) * 1e-9);
                }
            }
            trial.complete(stale, 60.04);
            assert(send(130).floor == target);
            assert(!send(131).floor && !send(132).floor);
            assert(!send(133, false).cookie);
            assert(!send(134).floor);
            assert(!trial.stop("timeout", serial + 1));
            assert(trial.stop("direct", serial));
            assert(!send(135).cookie);
            assert(trial.start(target) && !trial.stop("timeout", serial));
            assert(!send(136).floor && trial.stop("inactive"));
        }
    }
    if (argc == 1) return 0;
    if (argc != 2 || std::string(argv[1]) != "--replay") return 1;
    PresentationFloor trial;
    std::map<unsigned long long, PresentationFloor::Ticket> tickets;
    trial.start(true);
    unsigned long long frame, arrival, submit;
    char kind;
    while (std::cin >> kind >> frame >> arrival >> submit) {
        if (kind == 'S') {
            auto t = trial.prepare(1, frame, arrival, submit, true);
            tickets.emplace(frame, t);
            if (t.floor) std::cout << frame << '\n';
        } else if (kind == 'P' && tickets.contains(frame)) {
            trial.complete(tickets.at(frame), arrival * 1e-9);
        } else {
            return 1;
        }
    }
    trial.stop("direct");
    return std::cin.eof() ? 0 : 1;
}
