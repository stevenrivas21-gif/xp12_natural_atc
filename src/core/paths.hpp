/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#ifndef CORE_PATHS_HPP
#define CORE_PATHS_HPP

#include <string>

// Resolves the handful of on-disk locations the plugin cares about.
// Everything is computed once in init(), from the XPLM SDK, so the rest
// of the plugin never has to think about HFS paths or trailing slashes.
namespace paths {

void init();

// "<X-Plane 12>/" — always with exactly one trailing separator.
const std::string &xplane_root();

// "<X-Plane 12>/Resources/plugins/NaturalATC" — no trailing separator.
const std::string &plugin_dir();

// "<plugin_dir>/config" — created on first init(). Holds settings.json,
// imgui.ini, the last SimBrief OFP and the transcript log.
const std::string &config_dir();

// "<X-Plane 12>/Custom Data/CIFP" when it exists, else the equivalent
// path under Resources/default data. Empty when neither is present.
const std::string &cifp_dir();

// "<X-Plane 12>/Custom Data/1200 atc data/Earth nav data/atc.dat", or
// empty when the file is not installed.
const std::string &atc_dat();

// True when `p` names an existing file or directory.
bool exists(const std::string &p);

} // namespace paths

#endif // CORE_PATHS_HPP
