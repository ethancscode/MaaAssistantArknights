#pragma once

#include <iostream>

// For use in main() or any function returning int: on failure, report and return 1.
// A CHECK in a helper only leaves the helper, so the caller must pass the result on:
//     if (int r = helper()) return r;
#define CHECK(...)                                                                            \
    do {                                                                                      \
        if (!(__VA_ARGS__)) {                                                                 \
            std::cerr << __FILE__ << ':' << __LINE__ << ": CHECK failed: " #__VA_ARGS__ "\n"; \
            return 1;                                                                         \
        }                                                                                     \
    } while (false)
