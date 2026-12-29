/*
    This file is part of veilminer.

    veilminer is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.
*/

#pragma once

#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

// Looks for a newer release on GitHub at startup and once a day after that,
// and logs a note when there is one. Nothing is downloaded or installed, and
// any failure is silent.
class UpdateCheck
{
public:
    explicit UpdateCheck(std::string _currentVersion);
    ~UpdateCheck();

    // True when _candidate is a higher version than _current. Only the leading
    // numbers count, so v1.1.3-portable is not newer than 1.1.3
    static bool isNewer(std::string const& _candidate, std::string const& _current);

private:
    void run();

    std::string m_current;
    std::mutex m_mtx;
    std::condition_variable m_wake;
    bool m_stop = false;
    std::thread m_thread;
};
