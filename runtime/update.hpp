// Newer versions of this program, from its releases on GitHub.
#pragma once
#include "guest.hpp"
#include <atomic>
#include <functional>
#include <vector>
struct Release {
    std::string version;                        // "" when there is nothing newer
    std::string file, sum, page; u64 size = 0;  // the package for this system: address, SHA-256, and the page to read
    std::vector<std::string> news;
};
bool update_allowed();                          // not when another launcher takes care of it
bool update_can_install();                      // only the packages can replace themselves, where they can be written
// Both give "" or what went wrong
std::string update_look(Release &found, const std::atomic<bool> &cancel);
std::string update_install(const Release &r, const std::function<void(int)> &percent, const std::atomic<bool> &cancel);
bool update_restart();                          // opens the new version in place of this one; if it comes back it did not work, and the old one is there again
void update_clean();                            // at the start: ends or takes back what an update left
